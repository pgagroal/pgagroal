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
#include <configuration.h>
#include <message.h>
#include <shmem.h>
#include <tsclient.h>
#include <utils.h>
#include <mctf.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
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

/* Build a Sync ('S') message. */
static int
build_sync_message(char* buffer, int offset)
{
   return append_message(buffer, offset, 'S', NULL, 0);
}

/* Build a Terminate ('X') message. */
static int
build_terminate_message(char* buffer, int offset)
{
   return append_message(buffer, offset, 'X', NULL, 0);
}

/* Coalesced Parse + Sync + Terminate in one read must report the exact offset
 * of Terminate so the transaction pipeline strips it before forwarding. */
MCTF_TEST(test_message_coalesced_terminate_offset)
{
   char buffer[1024];
   struct pgagroal_message_state state;
   int off = 0;
   int expected_x_off;
   int found_off;

   memset(&state, 0, sizeof(state));

   /* 1. Standalone Terminate at offset 0 */
   off = build_terminate_message(buffer, 0);
   found_off = pgagroal_find_terminate_offset(&state, buffer, off);
   MCTF_ASSERT(found_off == 0, cleanup,
               "standalone Terminate must be detected at offset 0");

   /* 2. SQL payload containing literal 'X' without Terminate must return -1 */
   off = build_parse_message(buffer, "", "SELECT 'X'");
   off = build_sync_message(buffer, off);
   found_off = pgagroal_find_terminate_offset(&state, buffer, off);
   MCTF_ASSERT(found_off == -1, cleanup,
               "literal 'X' inside SQL query payload must not trigger Terminate detection");

   /* 3. Coalesced Parse + Sync + Terminate must return exact Terminate offset */
   expected_x_off = off;
   off = build_terminate_message(buffer, off);
   found_off = pgagroal_find_terminate_offset(&state, buffer, off);
   MCTF_ASSERT(found_off == expected_x_off, cleanup,
               "coalesced Terminate must be detected right after Sync");

   /* Forwarding only [0, found_off) leaves parser state clean at message boundary */
   pgagroal_parse_message(&state, buffer, found_off, NULL, NULL);
   MCTF_ASSERT(state.header_len == 0 && state.payload_remaining == 0, cleanup,
               "parsing truncated buffer up to Terminate must leave clean state");

   /* 4. Split Terminate header across two chunks */
   memset(&state, 0, sizeof(state));
   found_off = pgagroal_find_terminate_offset(&state, buffer, expected_x_off + 1);
   MCTF_ASSERT(found_off == expected_x_off, cleanup,
               "partial Terminate header at end of chunk must be detected at Terminate start");
   pgagroal_parse_message(&state, buffer, expected_x_off + 1, NULL, NULL);

   found_off = pgagroal_find_terminate_offset(&state, buffer + expected_x_off + 1, off - (expected_x_off + 1));
   MCTF_ASSERT(found_off == 0, cleanup,
               "continuation of split Terminate header must be detected at offset 0");

cleanup:
   MCTF_FINISH();
}

/* Two coalesced BEGIN (Parse) + Sync + Terminate sequences in one buffer
 * must detect the first Terminate boundary and leave parser state clean. */
MCTF_TEST(test_message_double_coalesced_begin_sync_terminate)
{
   char buffer[2048];
   struct pgagroal_message_state state;
   int off = 0;
   int first_x_off;
   int found_off;

   memset(&state, 0, sizeof(state));

   /* First BEGIN + Sync + Terminate */
   off = build_parse_message(buffer, "", "BEGIN");
   off = build_sync_message(buffer, off);
   first_x_off = off;
   off = build_terminate_message(buffer, off);

   /* Second BEGIN + Sync + Terminate coalesced in the same buffer */
   off = build_parse_message(buffer + off, "", "BEGIN");
   off += build_sync_message(buffer + off, 0);
   off += build_terminate_message(buffer + off, 0);

   found_off = pgagroal_find_terminate_offset(&state, buffer, off);
   MCTF_ASSERT(found_off == first_x_off, cleanup,
               "double-coalesced buffer must report the first Terminate offset");

   pgagroal_parse_message(&state, buffer, found_off, NULL, NULL);
   MCTF_ASSERT(state.header_len == 0 && state.payload_remaining == 0, cleanup,
               "parsing up to first Terminate must leave clean state");

cleanup:
   MCTF_FINISH();
}

static int
connect_and_startup(const char* host, int port, const char* username, const char* dbname)
{
   struct addrinfo hints;
   struct addrinfo* res = NULL;
   struct addrinfo* rp = NULL;
   char port_str[16];
   int fd = -1;
   char startup[512];
   int off = 4;
   int len;

   memset(&hints, 0, sizeof(hints));
   hints.ai_family = AF_UNSPEC;
   hints.ai_socktype = SOCK_STREAM;
   snprintf(port_str, sizeof(port_str), "%d", port);

   if (getaddrinfo(host, port_str, &hints, &res) != 0)
   {
      return -1;
   }

   for (rp = res; rp != NULL; rp = rp->ai_next)
   {
      fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
      if (fd == -1)
      {
         continue;
      }
      if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0)
      {
         break;
      }
      close(fd);
      fd = -1;
   }
   freeaddrinfo(res);

   if (fd == -1)
   {
      return -1;
   }

   /* Protocol 3.0 startup packet */
   pgagroal_write_int32(startup + off, 196608);
   off += 4;

   memcpy(startup + off, "user", 5);
   off += 5;
   len = (int)strlen(username) + 1;
   memcpy(startup + off, username, len);
   off += len;

   memcpy(startup + off, "database", 9);
   off += 9;
   len = (int)strlen(dbname) + 1;
   memcpy(startup + off, dbname, len);
   off += len;

   startup[off++] = '\0';
   pgagroal_write_int32(startup, off);

   if (write(fd, startup, off) != off)
   {
      close(fd);
      return -1;
   }

   /* Read backend frames until ReadyForQuery ('Z') */
   while (true)
   {
      char hdr[5];
      int read_total = 0;
      int body_len;

      while (read_total < 5)
      {
         ssize_t n = read(fd, hdr + read_total, 5 - read_total);
         if (n <= 0)
         {
            close(fd);
            return -1;
         }
         read_total += (int)n;
      }

      body_len = pgagroal_read_int32(hdr + 1) - 4;
      if (body_len < 0 || body_len > 65536)
      {
         close(fd);
         return -1;
      }

      read_total = 0;
      while (read_total < body_len)
      {
         char discard[1024];
         int chunk = body_len - read_total;
         ssize_t n;

         if (chunk > (int)sizeof(discard))
         {
            chunk = (int)sizeof(discard);
         }
         n = read(fd, discard, chunk);
         if (n <= 0)
         {
            close(fd);
            return -1;
         }
         read_total += (int)n;
      }

      if (hdr[0] == 'Z')
      {
         return fd;
      }
      if (hdr[0] == 'E')
      {
         close(fd);
         return -1;
      }
   }
}

/* End-to-end regression test (#1173): send coalesced Parse+Bind+Execute+Sync+Terminate
 * in a single write and close immediately, then verify pooled connections remain
 * healthy and serve subsequent queries without errors. */
MCTF_TEST(test_pgagroal_coalesced_terminate)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   char buffer[1024];
   char bind_payload[8];
   char exec_payload[5];
   int off = 0;
   int fd = -1;
   int ret;

   MCTF_ASSERT(config != NULL, cleanup, "configuration not initialized");

   /* Skip on TLS-only configurations where plaintext startup is rejected */
   if (config->common.tls)
   {
      MCTF_SKIP("skipping plaintext wire test on TLS configuration");
   }

   fd = connect_and_startup(config->common.host, config->common.port, user, database);
   MCTF_ASSERT(fd >= 0, cleanup, "failed to complete startup handshake with pgagroal");

   /* Coalesced Parse + Bind + Execute + Sync + Terminate ('X') */
   off = build_parse_message(buffer, "", "SELECT 1");

   memset(bind_payload, 0, sizeof(bind_payload));
   off = append_message(buffer, off, 'B', bind_payload, sizeof(bind_payload));

   memset(exec_payload, 0, sizeof(exec_payload));
   off = append_message(buffer, off, 'E', exec_payload, sizeof(exec_payload));

   off = build_sync_message(buffer, off);
   off = build_terminate_message(buffer, off);

   ret = (int)write(fd, buffer, off);
   close(fd);
   fd = -1;
   MCTF_ASSERT(ret == off, cleanup, "failed to write coalesced Parse+Bind+Execute+Sync+Terminate");

   /* Subsequent client sessions must reuse the pooled backend cleanly */
   ret = pgagroal_tsclient_execute_pgbench(user, database, true, 2, 1, 5);
   MCTF_ASSERT(ret == 0, cleanup, "subsequent pgbench queries failed after coalesced Terminate");

cleanup:
   if (fd >= 0)
   {
      close(fd);
   }
   MCTF_FINISH();
}

/* Regression (#1173): Terminate after Flush (no Sync) must not strand worker/backend */
MCTF_TEST(test_pgagroal_terminate_after_flush)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   char buffer[1024];
   char bind_payload[8];
   char exec_payload[5];
   int off = 0;
   int fd = -1;
   int ret;

   MCTF_ASSERT(config != NULL, cleanup, "configuration not initialized");
   if (config->common.tls)
   {
      MCTF_SKIP("skipping plaintext wire test on TLS configuration");
   }

   fd = connect_and_startup(config->common.host, config->common.port, user, database);
   MCTF_ASSERT(fd >= 0, cleanup, "failed to complete startup handshake with pgagroal");

   off = build_parse_message(buffer, "", "SELECT 1");
   memset(bind_payload, 0, sizeof(bind_payload));
   off = append_message(buffer, off, 'B', bind_payload, sizeof(bind_payload));
   memset(exec_payload, 0, sizeof(exec_payload));
   off = append_message(buffer, off, 'E', exec_payload, sizeof(exec_payload));
   off = append_message(buffer, off, 'H', NULL, 0); /* Flush without Sync */
   off = build_terminate_message(buffer, off);

   ret = (int)write(fd, buffer, off);
   close(fd);
   fd = -1;
   MCTF_ASSERT(ret == off, cleanup, "failed to write Parse+Bind+Execute+Flush+Terminate");

   ret = pgagroal_tsclient_execute_pgbench(user, database, true, 1, 1, 3);
   MCTF_ASSERT(ret == 0, cleanup, "subsequent query failed after Terminate after Flush");

cleanup:
   if (fd >= 0)
   {
      close(fd);
   }
   MCTF_FINISH();
}

/* Regression (#1173): Terminate during COPY FROM STDIN must release slot for next client */
MCTF_TEST(test_pgagroal_terminate_during_copy_in)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   char buffer[512];
   int off = 0;
   int fd = -1;
   int ret;

   MCTF_ASSERT(config != NULL, cleanup, "configuration not initialized");
   if (config->common.tls)
   {
      MCTF_SKIP("skipping plaintext wire test on TLS configuration");
   }

   fd = connect_and_startup(config->common.host, config->common.port, user, database);
   MCTF_ASSERT(fd >= 0, cleanup, "failed to complete startup handshake with pgagroal");

   off = build_parse_message(buffer, "", "COPY (SELECT 1) TO STDOUT");
   off = build_sync_message(buffer, off);
   off = append_message(buffer, off, 'd', "1\n", 3);
   off = build_terminate_message(buffer, off);

   ret = (int)write(fd, buffer, off);
   close(fd);
   fd = -1;
   MCTF_ASSERT(ret == off, cleanup, "failed to write COPY+Terminate");

   ret = pgagroal_tsclient_execute_pgbench(user, database, true, 1, 1, 3);
   MCTF_ASSERT(ret == 0, cleanup, "next client refused/hung after Terminate during COPY");

cleanup:
   if (fd >= 0)
   {
      close(fd);
   }
   MCTF_FINISH();
}
