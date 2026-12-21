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
 *
 */
#include <pgagroal.h>
#include <message.h>
#include <queries.h>
#include <utils.h>
#include <mctf.h>

#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/*
 * Regression tests for issue #1240: a read with a timeout must stop when the
 * timeout expires, also on a plain socket. read_message() set SO_RCVTIMEO,
 * but read() then returned EAGAIN and the loop read again, so the timeout
 * was never applied.
 */

/* DataRow with one column "t", then ReadyForQuery (idle) */
static ssize_t
build_reply(char* buffer)
{
   ssize_t n = 0;

   buffer[n++] = 'D';
   pgagroal_write_int32(buffer + n, 4 + 2 + 4 + 1);
   n += 4;
   /* int16 column count 1, network byte order */
   buffer[n++] = 0;
   buffer[n++] = 1;
   pgagroal_write_int32(buffer + n, 1);
   n += 4;
   buffer[n++] = 't';

   buffer[n++] = 'Z';
   pgagroal_write_int32(buffer + n, 5);
   n += 4;
   buffer[n++] = 'I';

   return n;
}

/* Fork a peer that sends the reply on sv[1] after delay seconds */
static pid_t
start_peer(int sv[2], unsigned int delay)
{
   char buffer[64];
   ssize_t total;
   pid_t pid;

   pid = fork();
   if (pid == 0)
   {
      close(sv[0]);
      total = build_reply(buffer);
      sleep(delay);
      (void)write(sv[1], buffer, total);
      close(sv[1]);
      _exit(0);
   }

   close(sv[1]);
   sv[1] = -1;

   return pid;
}

static double
seconds_since(struct timespec* start)
{
   struct timespec now;

   clock_gettime(CLOCK_MONOTONIC, &now);

   return (double)(now.tv_sec - start->tv_sec) + (double)(now.tv_nsec - start->tv_nsec) / 1e9;
}

static void
stop_peer(int sv[2], pid_t pid)
{
   if (sv[0] >= 0)
   {
      close(sv[0]);
      sv[0] = -1;
   }
   if (sv[1] >= 0)
   {
      close(sv[1]);
      sv[1] = -1;
   }
   if (pid > 0)
   {
      waitpid(pid, NULL, 0);
   }
}

/* The peer answers after 3 seconds, the timeout is 1 second */
MCTF_TEST(test_read_timeout_expires)
{
   int sv[2] = {-1, -1};
   int status;
   double elapsed;
   pid_t pid = -1;
   struct timespec start;
   struct message* msg = NULL;

   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0, cleanup, "socketpair failed");
   pid = start_peer(sv, 3);
   MCTF_ASSERT(pid > 0, cleanup, "fork failed");

   clock_gettime(CLOCK_MONOTONIC, &start);
   status = pgagroal_read_timeout_message(NULL, sv[0], 1, &msg);
   elapsed = seconds_since(&start);

   MCTF_ASSERT_INT_EQ(status, MESSAGE_STATUS_ERROR, cleanup, "read must fail when the timeout expires");
   MCTF_ASSERT(elapsed < 2.5, cleanup, "read must return after the timeout, not when the peer answers");

cleanup:
   stop_peer(sv, pid);
   MCTF_FINISH();
}

/* The peer answers after 1 second, the timeout is 3 seconds */
MCTF_TEST(test_read_timeout_in_time)
{
   int sv[2] = {-1, -1};
   int status;
   pid_t pid = -1;
   struct message* msg = NULL;

   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0, cleanup, "socketpair failed");
   pid = start_peer(sv, 1);
   MCTF_ASSERT(pid > 0, cleanup, "fork failed");

   status = pgagroal_read_timeout_message(NULL, sv[0], 3, &msg);

   MCTF_ASSERT_INT_EQ(status, MESSAGE_STATUS_OK, cleanup, "read must succeed before the timeout");
   MCTF_ASSERT(msg != NULL && msg->kind == 'D', cleanup, "the reply must be returned");

cleanup:
   stop_peer(sv, pid);
   MCTF_FINISH();
}

/* The query reader uses the timeout of the caller: 1 second, answer after 3 */
MCTF_TEST(test_read_timeout_query_expires)
{
   int sv[2] = {-1, -1};
   char value[16];
   int ret;
   double elapsed;
   pid_t pid = -1;
   struct timespec start;

   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0, cleanup, "socketpair failed");
   pid = start_peer(sv, 3);
   MCTF_ASSERT(pid > 0, cleanup, "fork failed");

   clock_gettime(CLOCK_MONOTONIC, &start);
   ret = pgagroal_read_query_first_column_text(sv[0], value, sizeof(value), 1);
   elapsed = seconds_since(&start);

   MCTF_ASSERT_INT_EQ(ret, 1, cleanup, "query read must fail when the timeout expires");
   MCTF_ASSERT(elapsed < 2.5, cleanup, "query read must return after the timeout");

cleanup:
   stop_peer(sv, pid);
   MCTF_FINISH();
}

/* The query reader waits up to the timeout of the caller: 3 seconds, answer after 1 */
MCTF_TEST(test_read_timeout_query_in_time)
{
   int sv[2] = {-1, -1};
   char value[16];
   int ret;
   pid_t pid = -1;

   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0, cleanup, "socketpair failed");
   pid = start_peer(sv, 1);
   MCTF_ASSERT(pid > 0, cleanup, "fork failed");

   ret = pgagroal_read_query_first_column_text(sv[0], value, sizeof(value), 3);

   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "query read must succeed before the timeout");
   MCTF_ASSERT(strcmp(value, "t") == 0, cleanup, "the first column must be read");

cleanup:
   stop_peer(sv, pid);
   MCTF_FINISH();
}
