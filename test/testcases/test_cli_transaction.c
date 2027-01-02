/*
 * Copyright (C) 2027 The pgagroal community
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

#include <ev.h>
#include <memory.h>
#include <pipeline.h>
#include <tsclient.h>
#include <utils.h>
#include <mctf.h>

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/*
 * Regression test for issue #946: in pipeline = transaction, a pgagroal-cli
 * management command failed with "Connection reset by peer" whenever a client
 * was connected, because the transaction worker bound MAIN_UDS and stole the
 * management socket (introduced by #824 / 9dd22c7, fixed in #947).
 *
 * The test keeps one client connected through a held transaction and runs a
 * `pgagroal-cli status` while it is connected; the command must succeed. This
 * runs against every test configuration; under the transaction-pipeline
 * configs (test/conf/01, test/conf/02) it exercises the regression, and under
 * the session/performance configs it is a benign smoke check.
 */
MCTF_TEST(test_pgagroal_cli_transaction_client_connected)
{
   int rc = 0;

   rc = pgagroal_tsclient_cli_during_hold(user, database, "status", 3);
   MCTF_ASSERT(rc == 0, cleanup,
               "pgagroal-cli failed while a client was connected (transaction-mode #946 regression)");
cleanup:
   MCTF_FINISH();
}

struct tx_slot_test_ctx
{
   int client_peer_fd;
   int server_peer_fd;
   struct main_configuration* config;
   struct worker_io* client_io;
   int slot_after_rfq;
};

static void*
tx_slot_peer_thread(void* arg)
{
   struct tx_slot_test_ctx* ctx = (struct tx_slot_test_ctx*)arg;
   char query[7];
   char rfq[6];
   char term[5];
   char buf[64];

   /* Send Query ('Q', "1") from simulated client */
   pgagroal_write_byte(query, 'Q');
   pgagroal_write_int32(query + 1, 6);
   query[5] = '1';
   query[6] = '\0';
   if (write(ctx->client_peer_fd, query, sizeof(query)) != (ssize_t)sizeof(query))
   {
      return NULL;
   }

   /* Wait for transaction_client() to forward Query to backend slot */
   if (read(ctx->server_peer_fd, buf, sizeof(buf)) <= 0)
   {
      return NULL;
   }

   /* Reply with ReadyForQuery ('Z', 'I') from simulated backend */
   pgagroal_write_byte(rfq, 'Z');
   pgagroal_write_int32(rfq + 1, 5);
   rfq[5] = 'I';
   if (write(ctx->server_peer_fd, rfq, sizeof(rfq)) != (ssize_t)sizeof(rfq))
   {
      return NULL;
   }

   /* Wait for transaction_server() to forward ReadyForQuery ('Z', 'I') to client */
   if (read(ctx->client_peer_fd, buf, sizeof(buf)) <= 0)
   {
      return NULL;
   }
   for (int i = 0; i < 50 && __atomic_load_n(&ctx->client_io->slot, __ATOMIC_RELAXED) != -1; i++)
   {
      usleep(1000);
   }
   ctx->slot_after_rfq = __atomic_load_n(&ctx->client_io->slot, __ATOMIC_RELAXED);

   /* Send Terminate ('X') so transaction_client() breaks the event loop */
   pgagroal_write_byte(term, 'X');
   pgagroal_write_int32(term + 1, 4);
   if (write(ctx->client_peer_fd, term, sizeof(term)) != (ssize_t)sizeof(term))
   {
      return NULL;
   }

   return NULL;
}

/*
 * Regression test for issue #1253: in pipeline = transaction, returning a
 * backend slot in transaction_server() must clear client_io.slot back to -1
 * (not just server_io.slot / static slot), so a subsequent worker failure
 * (e.g. WORKER_SERVER_FAILURE on pool-full) never kills an already-returned
 * or reassigned slot.
 */
MCTF_TEST(test_pgagroal_transaction_slot_cleanup)
{
   struct main_configuration* saved_config = (struct main_configuration*)shmem;
   struct main_configuration* config = NULL;
   struct pipeline p;
   struct event_loop* loop = NULL;
   struct worker_io client_io;
   int client_fds[2] = {-1, -1};
   int server_fds[2] = {-1, -1};
   struct tx_slot_test_ctx ctx;
   pthread_t tid;
   bool thread_started = false;
   bool loop_initialized = false;
   bool pipeline_started = false;
   bool memory_initialized = false;

   if (saved_config == NULL)
   {
      MCTF_SKIP("configuration not available");
   }

   pgagroal_memory_init();
   memory_initialized = true;

   config = calloc(1, sizeof(struct main_configuration) + sizeof(struct connection));
   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "calloc main_configuration failed");
   memcpy(config, saved_config, sizeof(struct main_configuration));
   config->max_connections = 1;
   config->number_of_limits = 0;
   config->common.metrics = 0;
#ifdef __linux__
   config->ev_backend = PGAGROAL_EVENT_BACKEND_EPOLL;
#endif
   shmem = config;

   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, client_fds), 0, cleanup, "client socketpair failed");
   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, server_fds), 0, cleanup, "server socketpair failed");

   snprintf(config->connections[0].username, sizeof(config->connections[0].username), "%s", user);
   snprintf(config->connections[0].database, sizeof(config->connections[0].database), "%s", database);
   config->connections[0].fd = server_fds[0];
   config->connections[0].has_security = SECURITY_TRUST;
   config->connections[0].limit_rule = -1;
   config->states[0] = STATE_IN_USE;
   config->active_connections = 1;

   memset(&client_io, 0, sizeof(client_io));
   client_io.client_fd = client_fds[0];
   client_io.server_fd = server_fds[0];
   client_io.slot = 0;

   p = transaction_pipeline();
   loop = pgagroal_event_loop_init();
   MCTF_ASSERT_PTR_NONNULL(loop, cleanup, "pgagroal_event_loop_init failed");
   loop_initialized = true;

   pgagroal_event_worker_init(&client_io.io, client_fds[0], server_fds[0], p.client);
   p.start(loop, &client_io);
   pipeline_started = true;
   MCTF_ASSERT_INT_EQ(client_io.slot, -1, cleanup, "transaction_start must clear client_io.slot");

   pgagroal_io_start(&client_io.io);

   ctx.client_peer_fd = client_fds[1];
   ctx.server_peer_fd = server_fds[1];
   ctx.config = config;
   ctx.client_io = &client_io;
   ctx.slot_after_rfq = 0;
   MCTF_ASSERT_INT_EQ(pthread_create(&tid, NULL, tx_slot_peer_thread, &ctx), 0, cleanup, "pthread_create failed");
   thread_started = true;

   pgagroal_event_loop_run();

   MCTF_ASSERT_INT_EQ(ctx.slot_after_rfq, -1, cleanup,
                      "client_io.slot must be -1 after transaction_server returns slot");

cleanup:
   for (int i = 0; i < 2; i++)
   {
      if (client_fds[i] >= 0)
      {
         shutdown(client_fds[i], SHUT_RDWR);
      }
      if (server_fds[i] >= 0)
      {
         shutdown(server_fds[i], SHUT_RDWR);
      }
   }
   if (thread_started)
   {
      pthread_join(tid, NULL);
   }
   if (pipeline_started)
   {
      p.stop(loop, &client_io);
   }
   if (loop_initialized)
   {
      pgagroal_event_loop_destroy();
   }
   if (memory_initialized)
   {
      pgagroal_memory_free();
   }
   shmem = saved_config;
   free(config);
   for (int i = 0; i < 2; i++)
   {
      if (client_fds[i] >= 0)
      {
         close(client_fds[i]);
      }
      if (server_fds[i] >= 0)
      {
         close(server_fds[i]);
      }
   }
   MCTF_FINISH();
}
