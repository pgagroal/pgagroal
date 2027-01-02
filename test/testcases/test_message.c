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
 *
 */
#include <pgagroal.h>
#include <message.h>
#include <pipeline.h>
#include <utils.h>
#include <mctf.h>

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * Regression tests for the message walker used by the transaction and session
 * pipelines. A message header (kind byte + int32 length) split across reads
 * previously desynchronized the parser: the length was read past the end of
 * the received bytes, the walker skipped a bogus number of payload bytes, and
 * a 'Z' inside a payload (e.g. the data of "select repeat('Z',4096)") could
 * be misparsed as a ReadyForQuery. The walker must buffer a split header in
 * its state until it is complete, and must keep the I/O-stop decision of the
 * pipelines (a 'Z' at the end of a chunk) working across multiple reads.
 */

#define D_PAYLOAD_SIZE 4096

/* Collection of messages reported by the walker callback */
struct walk_result
{
   int count;
   char kinds[64];
   int z_count;
   char z_state;
   int last_msglen;
};

/* Callback invoked by pgagroal_parse_message for each complete header */
static void
walk_cb(char kind, char* msg, int msglen, void* arg)
{
   struct walk_result* result = (struct walk_result*)arg;

   if (result->count < (int)sizeof(result->kinds))
   {
      result->kinds[result->count] = kind;
   }
   result->count++;
   result->last_msglen = msglen;

   if (kind == 'Z')
   {
      result->z_count++;
      result->z_state = pgagroal_read_byte(msg + 5);
   }
}

/* Append one wire message to buffer at offset, returning the new offset */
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

/* Build a server result: DataRow(4096 Z bytes) + CommandComplete + ReadyForQuery */
static int
build_server_result(char* buffer)
{
   char payload[D_PAYLOAD_SIZE];
   int offset = 0;

   memset(payload, 'Z', sizeof(payload));
   offset = append_message(buffer, offset, 'D', payload, sizeof(payload));
   offset = append_message(buffer, offset, 'C', NULL, 0);
   offset = append_message(buffer, offset, 'Z', "I", 1);

   return offset;
}

static bool
result_ok(int expected_count, const char* expected_kinds, int expected_z_count,
          struct walk_result* result, char expected_z_state, bool check_z_state)
{
   if (result->count != expected_count)
   {
      return false;
   }
   if (result->count >= (int)sizeof(result->kinds))
   {
      return false;
   }
   result->kinds[expected_count] = '\0';
   if (!pgagroal_strcmp(result->kinds, expected_kinds))
   {
      return false;
   }
   if (result->z_count != expected_z_count)
   {
      return false;
   }
   if (check_z_state && result->z_state != expected_z_state)
   {
      return false;
   }
   return true;
}

/* The whole result buffer arrives in a single read. */
MCTF_TEST(test_message_aligned)
{
   char buffer[8192];
   struct walk_result result;
   struct pgagroal_message_state state;
   int length;

   length = build_server_result(buffer);
   memset(&state, 0, sizeof(state));
   memset(&result, 0, sizeof(result));

   pgagroal_parse_message(&state, buffer, length, walk_cb, &result);

   MCTF_ASSERT(result_ok(3, "DCZ", 1, &result, 'I', true), cleanup,
               "aligned walk must report D, C and a single idle Z");

cleanup:
   MCTF_FINISH();
}

/* A message header split across reads at every possible position. */
MCTF_TEST(test_message_header_split)
{
   char buffer[8192];
   struct walk_result result;
   struct pgagroal_message_state state;
   int length;
   int split;

   length = build_server_result(buffer);

   for (split = 1; split <= 4; split++)
   {
      memset(&state, 0, sizeof(state));
      memset(&result, 0, sizeof(result));

      pgagroal_parse_message(&state, buffer, split, walk_cb, &result);
      pgagroal_parse_message(&state, buffer + split, length - split, walk_cb, &result);

      MCTF_ASSERT(result_ok(3, "DCZ", 1, &result, 'I', true), cleanup,
                  "server header split at %d must not desynchronize the walker", split);
   }

cleanup:
   MCTF_FINISH();
}

/* A message payload split across reads at every possible position. */
MCTF_TEST(test_message_payload_split)
{
   char buffer[8192];
   struct walk_result result;
   struct pgagroal_message_state state;
   int length;
   int split;

   length = build_server_result(buffer);

   for (split = 1; split < D_PAYLOAD_SIZE; split++)
   {
      memset(&state, 0, sizeof(state));
      memset(&result, 0, sizeof(result));

      pgagroal_parse_message(&state, buffer, 5 + split, walk_cb, &result);
      pgagroal_parse_message(&state, buffer + 5 + split, length - (5 + split), walk_cb, &result);

      MCTF_ASSERT(result_ok(3, "DCZ", 1, &result, 'I', true), cleanup,
                  "payload split at %d must not desynchronize the walker", split);
   }

cleanup:
   MCTF_FINISH();
}

/* Every possible split point of the complete result buffer. */
MCTF_TEST(test_message_exhaustive_splits)
{
   char buffer[8192];
   struct walk_result result;
   struct pgagroal_message_state state;
   int length;
   int split;

   length = build_server_result(buffer);

   for (split = 1; split < length; split++)
   {
      memset(&state, 0, sizeof(state));
      memset(&result, 0, sizeof(result));

      pgagroal_parse_message(&state, buffer, split, walk_cb, &result);
      pgagroal_parse_message(&state, buffer + split, length - split, walk_cb, &result);

      MCTF_ASSERT(result_ok(3, "DCZ", 1, &result, 'I', true), cleanup,
                  "split at %d must not desynchronize the walker", split);
   }

cleanup:
   MCTF_FINISH();
}

/* A client query split at every possible position. */
MCTF_TEST(test_message_client_query_split)
{
   char buffer[8192];
   const char* query = "SELECT 1";
   struct walk_result result;
   struct pgagroal_message_state state;
   int length;
   int split;

   length = append_message(buffer, 0, 'Q', query, (int)strlen(query));

   for (split = 1; split < length; split++)
   {
      memset(&state, 0, sizeof(state));
      memset(&result, 0, sizeof(result));

      pgagroal_parse_message(&state, buffer, split, walk_cb, &result);
      pgagroal_parse_message(&state, buffer + split, length - split, walk_cb, &result);

      MCTF_ASSERT(result_ok(1, "Q", 0, &result, 0, false), cleanup,
                  "query split at %d must not desynchronize the walker", split);
   }

cleanup:
   MCTF_FINISH();
}

/* A header arriving one byte at a time, then a payload in chunks. */
MCTF_TEST(test_message_multi_split)
{
   char buffer[8192];
   struct walk_result result;
   struct pgagroal_message_state state;
   int length;
   int i;

   length = build_server_result(buffer);
   memset(&state, 0, sizeof(state));
   memset(&result, 0, sizeof(result));

   for (i = 0; i < 5; i++)
   {
      pgagroal_parse_message(&state, buffer + i, 1, walk_cb, &result);
   }
   for (i = 5; i < length; i += 100)
   {
      int n = MIN(100, length - i);
      pgagroal_parse_message(&state, buffer + i, n, walk_cb, &result);
   }

   MCTF_ASSERT(result_ok(3, "DCZ", 1, &result, 'I', true), cleanup,
               "a header split into single bytes must be assembled");

cleanup:
   MCTF_FINISH();
}

/* The Z message split exactly between its length field and its state byte: the
 * walker must hold the completed header until the state byte arrives so the
 * callback reports the real transaction state, not a zero. */
MCTF_TEST(test_message_z_state_split)
{
   char buffer[8192];
   struct walk_result result;
   struct pgagroal_message_state state;
   int length;

   length = build_server_result(buffer);
   memset(&state, 0, sizeof(state));
   memset(&result, 0, sizeof(result));

   pgagroal_parse_message(&state, buffer, length - 1, walk_cb, &result);
   pgagroal_parse_message(&state, buffer + length - 1, 1, walk_cb, &result);

   MCTF_ASSERT(result_ok(3, "DCZ", 1, &result, 'I', true), cleanup,
               "a Z split at 5/1 must report its real state byte");

cleanup:
   MCTF_FINISH();
}

/* Observation of callback-provided message data for the large-message test */
struct observation_result
{
   int count;
   char kind;                /* Kind of the last reported message */
   int msglen;               /* msglen of the last reported message */
   int d_msglen;             /* msglen of the first 'D' message seen */
   bool first_payload_ok;    /* msg[5] holds the expected first payload byte of 'D' */
   bool last_prefix_byte_ok; /* msg[PARSE_BUFFER_LIMIT - 1] holds the expected byte of 'D' */
};

static void
observation_cb(char kind, char* msg, int msglen, void* arg)
{
   struct observation_result* result = (struct observation_result*)arg;

   result->count++;
   result->kind = kind;
   result->msglen = msglen;

   if (kind == 'D')
   {
      result->d_msglen = msglen;

      /* The 'D' payload is a run of 'A's, so every prefix position must
       * be 'A' as well */
      if (msglen >= 6 && msg[5] == 'A')
      {
         result->first_payload_ok = true;
      }
      if (msglen > PARSE_BUFFER_LIMIT && msg[PARSE_BUFFER_LIMIT - 1] == 'A')
      {
         result->last_prefix_byte_ok = true;
      }
   }
}

/*
 * A message larger than PARSE_BUFFER_LIMIT must still reach the callback
 * exactly once, when the message is complete, with the declared msglen and
 * with the first PARSE_BUFFER_LIMIT bytes contiguous. The next message in
 * the buffer must still be parsed afterwards.
 */
MCTF_TEST(test_message_large_message_prefix)
{
   static char buffer[2 * PARSE_BUFFER_LIMIT + 64];
   static char payload[PARSE_BUFFER_LIMIT + 808];
   struct pgagroal_message_state state;
   struct observation_result result;
   int length;
   int offset;
   int split;

   memset(payload, 'A', sizeof(payload));
   memset(buffer, 0, sizeof(buffer));
   offset = append_message(buffer, 0, 'D', payload, sizeof(payload));
   length = append_message(buffer, offset, 'Z', "I", 1);

   for (split = 0; split < 2; split++)
   {
      memset(&state, 0, sizeof(state));
      memset(&result, 0, sizeof(result));

      if (split == 0)
      {
         pgagroal_parse_message(&state, buffer, length, observation_cb, &result);
      }
      else
      {
         /* The large message split inside its payload, halfway through
          * the buffer */
         pgagroal_parse_message(&state, buffer, 5000, observation_cb, &result);
         pgagroal_parse_message(&state, buffer + 5000, length - 5000, observation_cb, &result);
      }

      MCTF_ASSERT(result.count == 2, cleanup,
                  "split %d: the large message and the trailing Z must be reported",
                  split);
      MCTF_ASSERT(result.kind == 'Z', cleanup,
                  "split %d: the last reported message must be the trailing Z",
                  split);
      MCTF_ASSERT(result.msglen == 6, cleanup,
                  "split %d: the trailing Z must report its total length of 6",
                  split);
      MCTF_ASSERT(result.d_msglen == PARSE_BUFFER_LIMIT + 808 + 5, cleanup,
                  "split %d: the large 'D' must report its declared total length",
                  split);
      MCTF_ASSERT(result.first_payload_ok, cleanup,
                  "split %d: the first payload byte of the large 'D' must be readable",
                  split);
      MCTF_ASSERT(result.last_prefix_byte_ok, cleanup,
                  "split %d: the first PARSE_BUFFER_LIMIT bytes of the large 'D' must be contiguous",
                  split);
      MCTF_ASSERT(state.msg_target_len == 0, cleanup,
                  "split %d: the state must be clean after the chunk",
                  split);
   }

cleanup:
   MCTF_FINISH();
}

/* A malformed length field must not hang the parser, must not invoke the
 * callback, must discard the rest of the chunk, and must leave the state
 * clean so the next chunk is parsed correctly. Before the split-header fix
 * this input spun the parser forever. */
MCTF_TEST(test_message_bogus_length)
{
   static char buffer[64];
   struct pgagroal_message_state state;
   struct walk_result result;
   int bogus[] = {0, 1, 3, -1, 0x7FFFFFFF};
   int i;
   int length;

   for (i = 0; i < 5; i++)
   {
      memset(&state, 0, sizeof(state));
      memset(&result, 0, sizeof(result));

      /* 'Z' with a bogus declared length */
      pgagroal_write_byte(buffer, 'Z');
      pgagroal_write_int32(buffer + 1, bogus[i]);

      pgagroal_parse_message(&state, buffer, 6, walk_cb, &result);

      MCTF_ASSERT(result.count == 0, cleanup,
                  "bogus length %d must not fire the callback", i);
      MCTF_ASSERT(state.header_len == 0, cleanup,
                  "bogus length %d must reset the header state", i);
      MCTF_ASSERT(state.payload_remaining == 0, cleanup,
                  "bogus length %d must reset the payload state", i);
   }

   /* After a bogus chunk the state must still parse a good message */
   length = append_message(buffer, 0, 'Z', "I", 1);
   pgagroal_parse_message(&state, buffer, length, walk_cb, &result);
   MCTF_ASSERT(result_ok(1, "Z", 1, &result, 'I', true), cleanup,
               "the state must be usable after a bogus length chunk");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_message_malloc_alignment)
{
   struct message* msg = NULL;

   MCTF_ASSERT(_Alignof(struct message) <= _Alignof(max_align_t), cleanup,
               "struct message alignment exceeds max_align_t guaranteed by malloc()");

   msg = malloc(sizeof(struct message));
   MCTF_ASSERT_PTR_NONNULL(msg, cleanup, "malloc failed");
   MCTF_ASSERT((uintptr_t)msg % _Alignof(struct message) == 0, cleanup,
               "malloc() returned a pointer misaligned for struct message");

cleanup:
   free(msg);
   MCTF_FINISH();
}

struct pipeline_rfq_ctx
{
   bool in_tx;
   bool saw_rfq;
   int return_points;
};

static void
pipeline_client_cb(char kind, char* msg __attribute__((unused)), int msglen __attribute__((unused)), void* arg __attribute__((unused)))
{
   pgagroal_transaction_pipeline_client_msg(kind);
}

static void
pipeline_server_cb(char kind, char* msg, int msglen, void* arg)
{
   struct pipeline_rfq_ctx* ctx = (struct pipeline_rfq_ctx*)arg;
   struct pipeline_server_state state = {&ctx->in_tx, &ctx->saw_rfq, NULL};

   pgagroal_transaction_pipeline_server_msg(kind);
   pgagroal_pipeline_server_rfq(kind, msg, msglen, &state);
}

/* Pipelined requests (two 'Q' or 'S' messages before the first 'Z') must keep
 * pending_rfq > 0 on the first ReadyForQuery('I') and only allow returning
 * the backend once all pipelined ReadyForQuery responses arrive (#1191). */
MCTF_TEST(test_message_pipelined_rfq)
{
   static char client_buf[128];
   static char server_buf[128];
   struct pgagroal_message_state client_state;
   struct pgagroal_message_state server_state;
   struct pipeline_rfq_ctx ctx;
   int clen = 0;
   int slen = 0;

   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = append_message(client_buf, clen, 'Q', "SELECT 1", 9);
   clen = append_message(client_buf, clen, 'Q', "SELECT 2", 9);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   /* First response chunk ends with ReadyForQuery('I') */
   slen = append_message(server_buf, 0, 'C', "SELECT 1", 9);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   if (pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx))
   {
      ctx.return_points++;
   }
   MCTF_ASSERT(ctx.return_points == 0, cleanup, "backend must not be returned after first ReadyForQuery");

   /* Second response chunk ends with ReadyForQuery('I') */
   slen = append_message(server_buf, 0, 'C', "SELECT 2", 9);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   if (pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx))
   {
      ctx.return_points++;
   }
   MCTF_ASSERT(ctx.return_points == 1, cleanup, "backend must be returned once after second ReadyForQuery");

cleanup:
   pgagroal_transaction_pipeline_rfq_reset();
   MCTF_FINISH();
}

/* Extended-protocol COPY FROM STDIN sends an initial Sync with Execute,
 * receives CopyInResponse ('G'), and then sends CopyDone ('c') + a second Sync.
 * The server ignores the first Sync during COPY IN and sends only one
 * ReadyForQuery ('Z'), so the backend must still be returned (#1239). */
MCTF_TEST(test_message_copy_in_extended_sync)
{
   static char client_buf[128];
   static char server_buf[128];
   struct pgagroal_message_state client_state;
   struct pgagroal_message_state server_state;
   struct pipeline_rfq_ctx ctx;
   int clen = 0;
   int slen = 0;

   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   /* Client sends Parse, Bind, Execute, Sync (#1) */
   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   /* Server responds with CopyInResponse ('G') */
   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(!pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must not be returned on CopyInResponse");

   /* Client sends CopyData, CopyDone ('c'), and Sync (#2) */
   clen = 0;
   clen = append_message(client_buf, clen, 'd', "a\n", 2);
   clen = append_message(client_buf, clen, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   /* Server finishes COPY and sends CommandComplete + a single ReadyForQuery('I') */
   slen = 0;
   slen = append_message(server_buf, slen, 'C', "COPY 1", 7);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after extended COPY FROM STDIN completes");

cleanup:
   pgagroal_transaction_pipeline_rfq_reset();
   MCTF_FINISH();
}

/* Query + Parse/Bind/Execute(COPY)/Sync in one write, and COPY with two Syncs
 * before CopyInResponse, must both return the backend once COPY completes. */
MCTF_TEST(test_message_copy_in_query_and_multi_sync)
{
   static char client_buf[256];
   static char server_buf[128];
   struct pgagroal_message_state client_state;
   struct pgagroal_message_state server_state;
   struct pipeline_rfq_ctx ctx;
   int clen = 0;
   int slen = 0;

   /* Case A: Query + Parse/Bind/Execute(COPY)/Sync in one write */
   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = append_message(client_buf, clen, 'Q', "SELECT 1", 9);
   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   /* First Z (for Query) arrives before G */
   slen = append_message(server_buf, 0, 'C', "SELECT 1", 9);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(!pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must not be returned while COPY Sync is pending");

   /* CopyInResponse ('G') arrives */
   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* CopyDone + Sync, then ReadyForQuery('I') */
   clen = 0;
   clen = append_message(client_buf, clen, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after Query + COPY completes");

   /* Case B: COPY with two Syncs before CopyInResponse */
   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = 0;
   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   clen = 0;
   clen = append_message(client_buf, clen, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after COPY with two pre-G Syncs completes");

cleanup:
   pgagroal_transaction_pipeline_rfq_reset();
   MCTF_FINISH();
}

/* If CopyDone + Sync are already sent before CopyInResponse ('G') arrives,
 * in_copy_in must not stay set; and after an error during COPY, Sync + Query
 * in one write must both be counted. */
MCTF_TEST(test_message_copy_in_early_done_and_error)
{
   static char client_buf[256];
   static char server_buf[128];
   struct pgagroal_message_state client_state;
   struct pgagroal_message_state server_state;
   struct pipeline_rfq_ctx ctx;
   int clen = 0;
   int slen = 0;

   /* Case A: CopyDone + Sync sent before G arrives, followed by another Sync + Query */
   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   clen = append_message(client_buf, clen, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   /* G arrives after CopyDone + Sync were already sent */
   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* Client pipelines another Sync before the first Z arrives */
   clen = append_message(client_buf, 0, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   /* First Z arrives -> must NOT return backend because second Sync is still pending */
   slen = append_message(server_buf, 0, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(!pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "in_copy_in must not stay set after early CopyDone; second Sync must be counted");

   /* Second Z arrives -> now return backend */
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after second Sync completes");

   /* Case B: Error during COPY, then Sync + Query in one write */
   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = 0;
   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* Server errors out of extended COPY with ErrorResponse ('E') only;
    * ReadyForQuery ('Z') arrives later for the client's Sync. */
   slen = append_message(server_buf, 0, 'E', "err", 4);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* Client sends Sync + Query in one write */
   clen = 0;
   clen = append_message(client_buf, clen, 'S', "", 0);
   clen = append_message(client_buf, clen, 'Q', "SELECT 1", 9);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   /* First Z (for Sync) must not return backend while Query is pending */
   slen = append_message(server_buf, 0, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(!pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "Sync after COPY error must be counted before Query");

   /* Second Z (for Query) returns backend */
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after Query completes");

cleanup:
   pgagroal_transaction_pipeline_rfq_reset();
   MCTF_FINISH();
}

/* BEGIN -> simple COPY FROM STDIN -> extended COPY FROM STDIN -> COMMIT must
 * return the backend once COMMIT completes (#1239). */
MCTF_TEST(test_message_begin_simple_copy_extended_copy_commit)
{
   static char client_buf[256];
   static char server_buf[128];
   struct pgagroal_message_state client_state;
   struct pgagroal_message_state server_state;
   struct pipeline_rfq_ctx ctx;
   int clen = 0;
   int slen = 0;

   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   /* 1. BEGIN */
   clen = append_message(client_buf, 0, 'Q', "BEGIN", 6);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'Z', "T", 1);
   ctx.in_tx = true;
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(!pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "must not return inside BEGIN transaction");

   /* 2. Simple COPY FROM STDIN */
   clen = append_message(client_buf, 0, 'Q', "COPY t FROM STDIN", 18);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   clen = append_message(client_buf, 0, 'd', "a\n", 2);
   clen = append_message(client_buf, clen, 'c', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'C', "COPY 1", 7);
   slen = append_message(server_buf, slen, 'Z', "T", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* 3. Extended COPY FROM STDIN */
   clen = 0;
   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   clen = 0;
   clen = append_message(client_buf, clen, 'd', "b\n", 2);
   clen = append_message(client_buf, clen, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'C', "COPY 1", 7);
   slen = append_message(server_buf, slen, 'Z', "T", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* 4. COMMIT */
   clen = append_message(client_buf, 0, 'Q', "COMMIT", 7);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'C', "COMMIT", 7);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after BEGIN -> simple COPY -> extended COPY -> COMMIT");

cleanup:
   pgagroal_transaction_pipeline_rfq_reset();
   MCTF_FINISH();
}

/* A simple COPY fails (ErrorResponse + ReadyForQuery without 'G'), then the
 * client's CopyDone/CopyFail arrives after 'Z', followed by an extended COPY.
 * The late CopyDone/CopyFail must not leave a stale marker that consumes the
 * extended COPY's Sync (#1239). */
MCTF_TEST(test_message_failed_simple_copy_late_done_then_extended_copy)
{
   static char client_buf[256];
   static char server_buf[128];
   struct pgagroal_message_state client_state;
   struct pgagroal_message_state server_state;
   struct pipeline_rfq_ctx ctx;
   int clen = 0;
   int slen = 0;

   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   /* 1. Simple COPY fails with ErrorResponse + ReadyForQuery('I') */
   clen = append_message(client_buf, 0, 'Q', "COPY bad FROM STDIN", 20);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'E', "err", 4);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* 2. Client's CopyDone arrives after Z */
   clen = append_message(client_buf, 0, 'c', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   /* 3. Extended COPY */
   clen = 0;
   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   clen = 0;
   clen = append_message(client_buf, clen, 'd', "x\n", 2);
   clen = append_message(client_buf, clen, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'C', "COPY 1", 7);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after failed simple COPY + late CopyDone + extended COPY");

cleanup:
   pgagroal_transaction_pipeline_rfq_reset();
   MCTF_FINISH();
}

/* BEGIN -> simple COPY with data and CopyDone in one write -> extended COPY ->
 * COMMIT must return the backend once COMMIT completes (#1239). */
MCTF_TEST(test_message_begin_pipelined_simple_copy_extended_copy_commit)
{
   static char client_buf[256];
   static char server_buf[128];
   struct pgagroal_message_state client_state;
   struct pgagroal_message_state server_state;
   struct pipeline_rfq_ctx ctx;
   int clen = 0;
   int slen = 0;

   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   /* 1. BEGIN */
   clen = append_message(client_buf, 0, 'Q', "BEGIN", 6);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'Z', "T", 1);
   ctx.in_tx = true;
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* 2. Simple COPY with data and CopyDone in one write (before 'G') */
   clen = 0;
   clen = append_message(client_buf, clen, 'Q', "COPY t FROM STDIN", 18);
   clen = append_message(client_buf, clen, 'd', "a\n", 2);
   clen = append_message(client_buf, clen, 'c', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   slen = append_message(server_buf, slen, 'C', "COPY 1", 7);
   slen = append_message(server_buf, slen, 'Z', "T", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* 3. Extended COPY */
   clen = 0;
   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   clen = 0;
   clen = append_message(client_buf, clen, 'd', "b\n", 2);
   clen = append_message(client_buf, clen, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'C', "COPY 1", 7);
   slen = append_message(server_buf, slen, 'Z', "T", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* 4. COMMIT */
   clen = append_message(client_buf, 0, 'Q', "COMMIT", 7);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'C', "COMMIT", 7);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.in_tx = false;
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after BEGIN -> pipelined simple COPY -> extended COPY -> COMMIT");

cleanup:
   pgagroal_transaction_pipeline_rfq_reset();
   MCTF_FINISH();
}

/* 1) Coalesced Z + G in one server read must not return backend mid-COPY.
 * 2) Sync queued right behind a simple COPY Query ('Q' 'S') must be dropped
 *    on 'G' so 'Z' returns the backend (#1239). */
MCTF_TEST(test_message_copy_in_z_g_coalesced_and_q_sync)
{
   static char client_buf[256];
   static char server_buf[128];
   struct pgagroal_message_state client_state;
   struct pgagroal_message_state server_state;
   struct pipeline_rfq_ctx ctx;
   int clen = 0;
   int slen = 0;

   /* Case A: Q + PBES, then Z + G in one server read */
   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = append_message(client_buf, 0, 'Q', "SELECT 1", 9);
   clen = append_message(client_buf, clen, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'C', "SELECT 1", 9);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   slen = append_message(server_buf, slen, 'G', "\x00\x00\x01\x00\x00", 5);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(!pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "must not return backend when Z and G arrive in one read");

   clen = append_message(client_buf, 0, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);
   slen = append_message(server_buf, 0, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned after COPY completes");

   /* Case B: Q + S -> G -> c -> Z */
   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = append_message(client_buf, 0, 'Q', "COPY t FROM STDIN", 18);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   clen = append_message(client_buf, 0, 'c', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'C', "COPY 1", 7);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "backend must be returned when Sync was queued behind simple COPY Query");

   /* Case C: Sync sent while in_copy_in is true (PBES G S d c S Z) */
   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = append_message(client_buf, 0, 'P', "s", 2);
   clen = append_message(client_buf, clen, 'B', "p", 2);
   clen = append_message(client_buf, clen, 'E', "p", 2);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'G', "\x00\x00\x01\x00\x00", 5);
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);

   /* Sync arrives while in_copy_in is true, then data, CopyDone, and final Sync */
   clen = append_message(client_buf, 0, 'S', "", 0);
   clen = append_message(client_buf, clen, 'd', "x\n", 2);
   clen = append_message(client_buf, clen, 'c', "", 0);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'C', "COPY 1", 7);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "Sync sent between G and CopyDone must be ignored");

   /* Case D: Extended error skips subsequent Q before Sync (P Q S -> E Z) */
   memset(&client_state, 0, sizeof(client_state));
   memset(&server_state, 0, sizeof(server_state));
   memset(&ctx, 0, sizeof(ctx));
   pgagroal_transaction_pipeline_rfq_reset();

   clen = append_message(client_buf, 0, 'P', "bad", 4);
   clen = append_message(client_buf, clen, 'Q', "SELECT 1", 9);
   clen = append_message(client_buf, clen, 'S', "", 0);
   pgagroal_parse_message(&client_state, client_buf, clen, pipeline_client_cb, &ctx);

   slen = append_message(server_buf, 0, 'E', "err", 4);
   slen = append_message(server_buf, slen, 'Z', "I", 1);
   ctx.saw_rfq = false;
   pgagroal_parse_message(&server_state, server_buf, slen, pipeline_server_cb, &ctx);
   MCTF_ASSERT(pgagroal_transaction_pipeline_can_return(ctx.saw_rfq, ctx.in_tx), cleanup,
               "Q skipped after extended error must be dropped on ErrorResponse");

cleanup:
   pgagroal_transaction_pipeline_rfq_reset();
   MCTF_FINISH();
}
