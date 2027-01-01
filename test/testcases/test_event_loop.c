/*
 * Copyright (C) 2026 The pgagroal community
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list
 * of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this
 * list of conditions and the following disclaimer in the documentation and/or other
 * materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may
 * be used to endorse or promote products derived from this software without specific
 * prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
 * THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
 * OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR
 * TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include <pgagroal.h>
#include <configuration.h>
#include <ev.h>
#include <mctf.h>

#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ROUNDS        5
#define CHILD_WAIT_MS 3000
#define POLL_MS       10
#define HOLD_MS       20

static struct signal_watcher noise_watcher;
static struct signal_watcher stop_watcher;
static struct periodic_watcher first_timer;
static struct periodic_watcher second_timer;

static void
sleep_ms(long ms)
{
   struct timespec ts = {.tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000L};

   nanosleep(&ts, NULL);
}

static void
noise_cb(void)
{
}

static void
stop_cb(void)
{
   pgagroal_event_loop_break();
}

/* Hold the loop until the second timer is due, then raise a signal that
 * doesn't stop the loop. The backends return events in the order they became
 * ready, so the next wait returns the second timer and then the wakeup pipe */
static void
first_timer_cb(void)
{
   sleep_ms(HOLD_MS);
   raise(SIGUSR1);
}

/* Like SIGTERM to main: the callback stops the loop. The wakeup pipe is
 * drained after this in the same batch, so nothing is left to wake the
 * loop: it has to see that it was stopped before it waits again */
static void
second_timer_cb(void)
{
   raise(SIGUSR2);
}

static void
run_loop(void)
{
   if (pgagroal_event_loop_init() == NULL)
   {
      _exit(2);
   }

   pgagroal_signal_init(&noise_watcher, noise_cb, SIGUSR1);
   pgagroal_signal_init(&stop_watcher, stop_cb, SIGUSR2);
   if (pgagroal_signal_start(&noise_watcher) || pgagroal_signal_start(&stop_watcher))
   {
      _exit(2);
   }

   pgagroal_periodic_init(&first_timer, first_timer_cb, 1, 0);
   pgagroal_periodic_init(&second_timer, second_timer_cb, 10, 0);
   pgagroal_periodic_start(&first_timer);
   pgagroal_periodic_start(&second_timer);

   pgagroal_event_loop_run();
   pgagroal_event_loop_destroy();

   _exit(0);
}

/*
 * #1256: the loops wait without a timeout and are woken by a pipe the signal
 * handler writes to. A signal callback that stops the loop must not leave it
 * waiting forever when its wakeup byte has already been drained.
 */
MCTF_TEST(test_event_loop_stops_after_signal_callback, 120)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   ev_backend_t backend = PGAGROAL_EVENT_BACKEND_AUTO;
   bool saved = false;
   int hung = 0;
   int failed = 0;

   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "shmem is not initialized");

   /* pgagroal replaces a backend the platform doesn't have when it validates
    * its configuration; the test configurations choose epoll or io_uring */
   backend = config->ev_backend;
   saved = true;
#if !defined(__linux__)
   config->ev_backend = PGAGROAL_EVENT_BACKEND_AUTO;
#endif

   for (int round = 0; round < ROUNDS; round++)
   {
      pid_t pid;
      int status = 0;
      int waited = 0;
      pid_t r = 0;

      pid = fork();
      MCTF_ASSERT(pid >= 0, cleanup, "fork failed");

      if (pid == 0)
      {
         run_loop();
      }

      while ((r = waitpid(pid, &status, WNOHANG)) == 0 && waited < CHILD_WAIT_MS)
      {
         sleep_ms(POLL_MS);
         waited += POLL_MS;
      }

      if (r == 0)
      {
         hung++;
         kill(pid, SIGKILL);
         waitpid(pid, &status, 0);
      }
      else if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
      {
         failed++;
      }
   }

   MCTF_ASSERT_INT_EQ(failed, 0, cleanup, "event loop child failed to start in %d of %d rounds", failed, ROUNDS);
   MCTF_ASSERT_INT_EQ(hung, 0, cleanup, "event loop kept waiting after a signal callback stopped it in %d of %d rounds", hung, ROUNDS);

cleanup:
   if (saved)
   {
      config->ev_backend = backend;
   }
   MCTF_FINISH();
}
