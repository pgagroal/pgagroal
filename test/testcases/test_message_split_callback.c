/*
 * Copyright (C) 2027 The pgagroal community
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list
 *    of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this
 *    list of conditions and the following disclaimer in the documentation and/or other
 *    materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may
 *    be used to endorse or promote products derived from this software without specific
 *    prior written permission.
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
#include <logging.h>
#include <message.h>
#include <pipeline.h>
#include <shmem.h>
#include <utils.h>
#include <worker.h>
#include <mctf.h>

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static int
append_message(char* buffer, int offset, char kind, const char* payload, int payload_len)
{
   pgagroal_write_byte(buffer + offset, kind);
   pgagroal_write_int32(buffer + offset + 1, payload_len + 4);

   if (payload_len > 0)
   {
      memcpy(buffer + offset + 5, payload, payload_len);
   }

   return offset + 5 + payload_len;
}

/* Build a Parse ('P') message: statement name + query + zero parameters. */
static int
build_parse_message(char* buffer, const char* statement_name, const char* query)
{
   char payload[1024];
   int payload_len = 0;
   int name_len = (int)strlen(statement_name);
   int query_len = (int)strlen(query);

   memcpy(payload + payload_len, statement_name, name_len + 1);
   payload_len += name_len + 1;

   memcpy(payload + payload_len, query, query_len + 1);
   payload_len += query_len + 1;

   /* No parameter types */
   payload[payload_len++] = 0;
   payload[payload_len++] = 0;

   return append_message(buffer, 0, 'P', payload, payload_len);
}

/* Build a minimal ErrorResponse ('E') message with severity FATAL. */
static int
build_fatal_error_message(char* buffer)
{
   char payload[7];

   payload[0] = 'S';
   memcpy(payload + 1, "FATAL", 5);
   payload[6] = '\0';

   return append_message(buffer, 0, 'E', payload, sizeof(payload));
}

/* Build a ReadyForQuery ('Z') message. */
static int
build_z_message(char* buffer, char tx_state)
{
   return append_message(buffer, 0, 'Z', &tx_state, 1);
}

/* ------------------------------------------------------------------ */
/* P message: split header must not truncate the statement name       */
/* ------------------------------------------------------------------ */

struct parse_result
{
   int called;
   char name[64];
};

static void
parse_message_cb(char kind, char* msg, int msglen __attribute__((unused)), void* arg)
{
   struct parse_result* result = (struct parse_result*)arg;

   if (kind != 'P')
   {
      return;
   }

   result->called++;

   /*
    * This mimics transaction_client_message():
    *
    *    char* ps = pgagroal_read_string(msg + 5);
    *
    * The callback expects to be able to read the prepared statement name.
    */
   char* ps = pgagroal_read_string(msg + 5);

   if (ps != NULL)
   {
      strncpy(result->name, ps, sizeof(result->name) - 1);
      result->name[sizeof(result->name) - 1] = '\0';
   }
}

MCTF_TEST(test_message_split_parse_statement_name)
{
   char buffer[1024];
   struct pgagroal_message_state state;
   struct parse_result result;
   int length;

   length = build_parse_message(buffer, "S1", "SELECT 1");

   memset(&state, 0, sizeof(state));
   memset(&result, 0, sizeof(result));

   /*
    * Split the message header after 3 bytes.
    *
    * The second read contains the remaining header bytes and the full payload.
    * The callback should still be able to see the full statement name "S1".
    */
   pgagroal_parse_message(&state, buffer, 3, parse_message_cb, &result);
   pgagroal_parse_message(&state, buffer + 3, length - 3, parse_message_cb, &result);

   MCTF_ASSERT(result.called == 1, cleanup,
               "Parse callback must be invoked exactly once");

   MCTF_ASSERT(pgagroal_strcmp(result.name, "S1"), cleanup,
               "split Parse message must not truncate the prepared statement name");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_message_split_fatal_error_detection)
{
   char buffer[1024];
   char chunk1[32];
   char chunk2[1024];
   struct pgagroal_message_state state;
   struct pipeline_server_state pipeline_state;
   bool in_tx = false;
   bool fatal = false;
   int length;

   length = build_fatal_error_message(buffer);

   memset(&state, 0, sizeof(state));
   memset(&pipeline_state, 0, sizeof(pipeline_state));

   pipeline_state.in_tx = &in_tx;
   pipeline_state.saw_rfq = NULL;
   pipeline_state.fatal = &fatal;

   /*
    * chunk1 contains:
    *
    *   'E' + 4-byte length + first payload byte 'S'
    *
    * The callback fires only once the complete message has been received
    * and buffered, so the severity is checked when chunk2 completes the
    * message.
    */
   memset(chunk1, 0, sizeof(chunk1));
   memcpy(chunk1, buffer, 6);

   memcpy(chunk2, buffer + 6, length - 6);

   pgagroal_parse_message(&state, chunk1, 6, pgagroal_pipeline_server_rfq, &pipeline_state);
   pgagroal_parse_message(&state, chunk2, length - 6, pgagroal_pipeline_server_rfq, &pipeline_state);

   MCTF_ASSERT(fatal == true, cleanup,
               "FATAL ErrorResponse split after first payload byte must still be detected");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_message_aligned_fatal_error_detection)
{
   char buffer[1024];
   struct pgagroal_message_state state;
   struct pipeline_server_state pipeline_state;
   bool in_tx = false;
   bool fatal = false;
   int length;

   length = build_fatal_error_message(buffer);

   memset(&state, 0, sizeof(state));
   memset(&pipeline_state, 0, sizeof(pipeline_state));

   pipeline_state.in_tx = &in_tx;
   pipeline_state.saw_rfq = NULL;
   pipeline_state.fatal = &fatal;

   pgagroal_parse_message(&state, buffer, length, pgagroal_pipeline_server_rfq, &pipeline_state);

   MCTF_ASSERT(fatal == true, cleanup,
               "aligned FATAL ErrorResponse must be detected");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_message_split_z_state)
{
   char buffer[16];
   struct pgagroal_message_state state;
   struct pipeline_server_state pipeline_state;
   bool in_tx = true;
   bool saw_rfq = false;
   bool fatal = false;
   int length;

   length = build_z_message(buffer, 'I');

   memset(&state, 0, sizeof(state));
   memset(&pipeline_state, 0, sizeof(pipeline_state));

   pipeline_state.in_tx = &in_tx;
   pipeline_state.saw_rfq = &saw_rfq;
   pipeline_state.fatal = &fatal;

   /* Split between header and the transaction-state byte */
   pgagroal_parse_message(&state, buffer, 5, pgagroal_pipeline_server_rfq, &pipeline_state);
   pgagroal_parse_message(&state, buffer + 5, length - 5, pgagroal_pipeline_server_rfq, &pipeline_state);

   MCTF_ASSERT(in_tx == false, cleanup,
               "split idle ReadyForQuery must clear in_tx");

   MCTF_ASSERT(saw_rfq == true, cleanup,
               "split idle ReadyForQuery must set saw_rfq");

   MCTF_ASSERT(fatal == false, cleanup,
               "split ReadyForQuery must not set fatal");

cleanup:
   MCTF_FINISH();
}

/* Build an ErrorResponse ('E') carrying FATAL, padded with filler so that
 * the message is larger than PARSE_BUFFER_LIMIT. */
static int
build_large_fatal_error_message(char* buffer)
{
   static char payload[PARSE_BUFFER_LIMIT + 1024];

   memset(payload, 'x', sizeof(payload));
   payload[0] = 'S';
   memcpy(payload + 1, "FATAL", 5);
   payload[6] = '\0';

   return append_message(buffer, 0, 'E', payload, sizeof(payload));
}

/* A FATAL ErrorResponse larger than PARSE_BUFFER_LIMIT must still set the
 * fatal flag: the callback must fire for large messages too, at least with
 * the leading payload fields buffered. */
MCTF_TEST(test_message_large_fatal_error_detection)
{
   static char buffer[PARSE_BUFFER_LIMIT + 2048];
   struct pgagroal_message_state state;
   struct pipeline_server_state pipeline_state;
   bool in_tx = false;
   bool fatal = false;
   int length;

   length = build_large_fatal_error_message(buffer);

   memset(&pipeline_state, 0, sizeof(pipeline_state));
   pipeline_state.in_tx = &in_tx;
   pipeline_state.saw_rfq = NULL;
   pipeline_state.fatal = &fatal;

   /* Aligned */
   memset(&state, 0, sizeof(state));
   pgagroal_parse_message(&state, buffer, length, pgagroal_pipeline_server_rfq, &pipeline_state);

   MCTF_ASSERT(fatal == true, cleanup,
               "a large FATAL ErrorResponse must still be detected");

   /* Split between the header and the bulk of the payload */
   fatal = false;
   memset(&state, 0, sizeof(state));
   pgagroal_parse_message(&state, buffer, 6, pgagroal_pipeline_server_rfq, &pipeline_state);
   pgagroal_parse_message(&state, buffer + 6, length - 6, pgagroal_pipeline_server_rfq, &pipeline_state);

   MCTF_ASSERT(fatal == true, cleanup,
               "a split large FATAL ErrorResponse must still be detected");

cleanup:
   MCTF_FINISH();
}

/* pgagroal_pipeline_server_rfq must tolerate a state with a NULL in_tx,
 * and a NULL arg, for any message kind. */
MCTF_TEST(test_message_rfq_null_guards)
{
   char buffer[16];
   struct pipeline_server_state pipeline_state;
   bool saw_rfq = false;
   bool fatal = false;
   int length;

   length = build_z_message(buffer, 'I');

   memset(&pipeline_state, 0, sizeof(pipeline_state));
   pipeline_state.in_tx = NULL;
   pipeline_state.saw_rfq = &saw_rfq;
   pipeline_state.fatal = &fatal;

   pgagroal_pipeline_server_rfq('Z', buffer, length, &pipeline_state);
   pgagroal_pipeline_server_rfq('E', buffer, length, NULL);

   MCTF_ASSERT(fatal == false, cleanup,
               "a NULL in_tx must be handled without setting any flag");

   MCTF_ASSERT(saw_rfq == false, cleanup,
               "a NULL in_tx must be handled without setting saw_rfq");

cleanup:
   MCTF_FINISH();
}

static int
write_all_bytes(int fd, const void* buf, size_t len)
{
   size_t written = 0;

   while (written < len)
   {
      ssize_t n = write(fd, (const char*)buf + written, len - written);
      if (n <= 0)
      {
         return 1;
      }
      written += (size_t)n;
   }

   return 0;
}

static int
read_exact_bytes(int fd, void* buf, size_t len)
{
   size_t total = 0;

   while (total < len)
   {
      ssize_t n = read(fd, (char*)buf + total, len - total);
      if (n <= 0)
      {
         return 1;
      }
      total += (size_t)n;
   }

   return 0;
}

static int
run_transaction_parse_case(const char* stmt_name, bool* saw_deallocate)
{
   int client_sv[2] = {-1, -1};
   int server_sv[2] = {-1, -1};
   pid_t child = -1;
   int status = 0;
   char parse_buf[256];
   char z_buf[16];
   char sink[256];
   char tail[256];
   int parse_len;
   int z_len;
   ssize_t tail_len = 0;
   ssize_t n = 0;
   int rc = 1;

   *saw_deallocate = false;

   if (socketpair(AF_UNIX, SOCK_STREAM, 0, client_sv) != 0)
   {
      pgagroal_log_error("run_transaction_parse_case(%s): client socketpair failed: %s", stmt_name, strerror(errno));
      goto cleanup;
   }
   if (socketpair(AF_UNIX, SOCK_STREAM, 0, server_sv) != 0)
   {
      pgagroal_log_error("run_transaction_parse_case(%s): server socketpair failed: %s", stmt_name, strerror(errno));
      goto cleanup;
   }

   parse_len = build_parse_message(parse_buf, stmt_name, "SELECT 1");
   z_len = build_z_message(z_buf, 'I');

   child = fork();
   if (child < 0)
   {
      pgagroal_log_error("run_transaction_parse_case(%s): fork failed: %s", stmt_name, strerror(errno));
      goto cleanup;
   }

   if (child == 0)
   {
      struct main_configuration* child_config = (struct main_configuration*)shmem;
      struct pipeline p = transaction_pipeline();
      struct worker_io wi;

      close(client_sv[1]);
      close(server_sv[1]);

      child_config->connections[0].fd = server_sv[0];

      memset(&wi, 0, sizeof(wi));
      wi.io.fds.worker.rcv_fd = client_sv[0];
      wi.io.fds.worker.snd_fd = server_sv[0];
      wi.client_fd = client_sv[0];
      wi.server_fd = server_sv[0];
      wi.slot = 0;
      p.client(&wi.io);

      wi.io.fds.worker.rcv_fd = server_sv[0];
      wi.io.fds.worker.snd_fd = client_sv[0];
      p.server(&wi.io);

      close(client_sv[0]);
      close(server_sv[0]);
      _exit(0);
   }

   close(client_sv[0]);
   client_sv[0] = -1;
   close(server_sv[0]);
   server_sv[0] = -1;

   if (write_all_bytes(client_sv[1], parse_buf, (size_t)parse_len) != 0)
   {
      pgagroal_log_error("run_transaction_parse_case(%s): write Parse to client_sv[1] failed: %s", stmt_name, strerror(errno));
      goto cleanup;
   }
   if (read_exact_bytes(server_sv[1], sink, (size_t)parse_len) != 0)
   {
      pgagroal_log_error("run_transaction_parse_case(%s): read Parse from server_sv[1] failed: %s", stmt_name, strerror(errno));
      goto cleanup;
   }
   if (write_all_bytes(server_sv[1], z_buf, (size_t)z_len) != 0)
   {
      pgagroal_log_error("run_transaction_parse_case(%s): write ReadyForQuery to server_sv[1] failed: %s", stmt_name, strerror(errno));
      goto cleanup;
   }
   if (read_exact_bytes(client_sv[1], sink, (size_t)z_len) != 0)
   {
      pgagroal_log_error("run_transaction_parse_case(%s): read ReadyForQuery from client_sv[1] failed: %s", stmt_name, strerror(errno));
      goto cleanup;
   }

   while (tail_len < 21)
   {
      n = recv(server_sv[1], tail + tail_len, sizeof(tail) - 1 - (size_t)tail_len, 0);
      if (n < 0)
      {
         pgagroal_log_error("run_transaction_parse_case(%s): recv tail from server_sv[1] failed: %s", stmt_name, strerror(errno));
         goto cleanup;
      }
      if (n == 0)
      {
         break;
      }
      tail_len += n;
   }
   tail[tail_len] = '\0';

   *saw_deallocate = (tail_len >= 21 && tail[0] == 'Q' && strcmp(tail + 5, "DEALLOCATE ALL;") == 0);
   if (*saw_deallocate)
   {
      /* pgagroal_write_deallocate_all() blocks waiting for a ReadyForQuery reply */
      if (write_all_bytes(server_sv[1], z_buf, (size_t)z_len) != 0)
      {
         pgagroal_log_error("run_transaction_parse_case(%s): write ReadyForQuery reply for DEALLOCATE ALL failed: %s",
                            stmt_name, strerror(errno));
         goto cleanup;
      }
   }

   if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
   {
      pgagroal_log_error("run_transaction_parse_case(%s): child waitpid/exit failed (status=0x%x)", stmt_name, status);
      child = -1;
      goto cleanup;
   }
   child = -1;

   rc = 0;

cleanup:
   if (child > 0)
   {
      waitpid(child, NULL, 0);
   }
   for (int i = 0; i < 2; i++)
   {
      if (client_sv[i] >= 0)
      {
         close(client_sv[i]);
      }
      if (server_sv[i] >= 0)
      {
         close(server_sv[i]);
      }
   }
   return rc;
}

MCTF_TEST(test_message_track_prepared_statements)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   bool saved_track = false;
   bool saved_reset_always = false;
   struct connection saved_conn0;
   bool saved_conn0_valid = false;
   signed char saved_state = 0;
   int saved_ev_backend = 0;
   pgagroal_time_t saved_max_age = PGAGROAL_TIME_DISABLED;
   bool saw_deallocate = false;

   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "shmem configuration must not be NULL");

   saved_track = config->track_prepared_statements;
   saved_reset_always = config->server_reset_query_always;
   memcpy(&saved_conn0, &config->connections[0], sizeof(struct connection));
   saved_conn0_valid = true;
   saved_state = atomic_load(&config->states[0]);
   saved_ev_backend = config->ev_backend;
   saved_max_age = config->max_connection_age;

   config->track_prepared_statements = true;
   config->server_reset_query_always = false;
   memset(&config->connections[0], 0, sizeof(struct connection));
   config->connections[0].pid = -1;
   config->connections[0].limit_rule = -1;
   config->connections[0].new = false;
   config->connections[0].reset_query_failed = false;
   config->connections[0].has_security = SECURITY_INVALID;
   atomic_store(&config->states[0], STATE_IN_USE);
   config->ev_backend = PGAGROAL_EVENT_BACKEND_AUTO;
   config->max_connection_age = PGAGROAL_TIME_DISABLED;

   MCTF_ASSERT_INT_EQ(run_transaction_parse_case("S_1", &saw_deallocate), 0, cleanup,
                      "named Parse pipeline execution failed");
   MCTF_ASSERT(saw_deallocate, cleanup,
               "named Parse must trigger DEALLOCATE ALL on ReadyForQuery");

   MCTF_ASSERT_INT_EQ(run_transaction_parse_case("", &saw_deallocate), 0, cleanup,
                      "unnamed Parse pipeline execution failed");
   MCTF_ASSERT(!saw_deallocate, cleanup,
               "unnamed Parse must not trigger DEALLOCATE ALL on ReadyForQuery");

cleanup:
   if (config != NULL)
   {
      config->track_prepared_statements = saved_track;
      config->server_reset_query_always = saved_reset_always;
      if (saved_conn0_valid)
      {
         memcpy(&config->connections[0], &saved_conn0, sizeof(struct connection));
      }
      atomic_store(&config->states[0], saved_state);
      config->ev_backend = saved_ev_backend;
      config->max_connection_age = saved_max_age;
   }
   MCTF_FINISH();
}
