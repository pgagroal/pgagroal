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
#include <bzip2_compression.h>
#include <gzip_compression.h>
#include <lz4_compression.h>
#include <management.h>
#include <mctf.h>
#include <utf8.h>
#include <message.h>
#include <utils.h>
#include <zstandard_compression.h>

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

MCTF_TEST(test_utils_append_basic)
{
   char* s = NULL;

   s = pgagroal_append(s, "foo");
   MCTF_ASSERT_PTR_NONNULL(s, cleanup, "append to NULL should allocate a new buffer");
   MCTF_ASSERT_STR_EQ(s, "foo", cleanup, "expected 'foo'");

   s = pgagroal_append(s, "bar");
   MCTF_ASSERT_STR_EQ(s, "foobar", cleanup, "expected 'foobar' after second append");

cleanup:
   free(s);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_append_null_source_is_noop)
{
   char* s = NULL;

   s = pgagroal_append(s, "abc");
   /* Appending a NULL string must return the original buffer unchanged. */
   s = pgagroal_append(s, NULL);
   MCTF_ASSERT_STR_EQ(s, "abc", cleanup, "appending NULL should be a no-op");

cleanup:
   free(s);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_append_int_and_char)
{
   char* s = NULL;

   s = pgagroal_append(s, "n=");
   s = pgagroal_append_int(s, 42);
   s = pgagroal_append_char(s, '!');
   MCTF_ASSERT_STR_EQ(s, "n=42!", cleanup, "expected 'n=42!'");

cleanup:
   free(s);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_append_int_negative)
{
   char* s = NULL;

   s = pgagroal_append_int(s, -7);
   MCTF_ASSERT_STR_EQ(s, "-7", cleanup, "expected '-7'");

cleanup:
   free(s);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_compare_string)
{
   MCTF_ASSERT(pgagroal_strcmp(NULL, NULL), cleanup,
               "two NULLs should compare equal");
   MCTF_ASSERT(!pgagroal_strcmp("a", NULL), cleanup,
               "non-NULL vs NULL should differ");
   MCTF_ASSERT(!pgagroal_strcmp(NULL, "a"), cleanup,
               "NULL vs non-NULL should differ");
   MCTF_ASSERT(pgagroal_strcmp("same", "same"), cleanup,
               "identical strings should compare equal");
   MCTF_ASSERT(!pgagroal_strcmp("a", "b"), cleanup,
               "different strings should not compare equal");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_utils_insensitive_compare_string)
{
   MCTF_ASSERT(pgagroal_strcasecmp(NULL, NULL), cleanup,
               "two NULLs should compare equal");
   MCTF_ASSERT(!pgagroal_strcasecmp("a", NULL), cleanup,
               "non-NULL vs NULL should differ");
   MCTF_ASSERT(!pgagroal_strcasecmp(NULL, "a"), cleanup,
               "NULL vs non-NULL should differ");
   MCTF_ASSERT(pgagroal_strcasecmp("Same", "same"), cleanup,
               "same strings with different case should compare equal");
   MCTF_ASSERT(!pgagroal_strcasecmp("a", "b"), cleanup,
               "different strings should not compare equal");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_utils_append_numbers)
{
   char* s = NULL;

   /* The largest value of each type is the corner case: it needs every digit
      the buffer can hold, so a size argument that is one short truncates it
      silently rather than overflowing. */
   s = pgagroal_append_int(NULL, INT_MIN);
   MCTF_ASSERT_PTR_NONNULL(s, cleanup, "append_int returned NULL");
   MCTF_ASSERT_STR_EQ(s, "-2147483648", cleanup, "append_int truncated INT_MIN");
   free(s);
   s = NULL;

   s = pgagroal_append_int(NULL, INT_MAX);
   MCTF_ASSERT_STR_EQ(s, "2147483647", cleanup, "append_int wrong for INT_MAX");
   free(s);
   s = NULL;

   s = pgagroal_append_ulong(NULL, ULONG_MAX);
   MCTF_ASSERT_PTR_NONNULL(s, cleanup, "append_ulong returned NULL");
   MCTF_ASSERT_STR_EQ(s, "18446744073709551615", cleanup, "append_ulong truncated ULONG_MAX");
   free(s);
   s = NULL;

   s = pgagroal_append_ullong(NULL, ULLONG_MAX);
   MCTF_ASSERT_PTR_NONNULL(s, cleanup, "append_ullong returned NULL");
   MCTF_ASSERT_STR_EQ(s, "18446744073709551615", cleanup, "append_ullong truncated ULLONG_MAX");
   free(s);
   s = NULL;

   /* Appending onto an existing string must concatenate, not replace */
   s = pgagroal_append(NULL, "n=");
   s = pgagroal_append_ulong(s, ULONG_MAX);
   MCTF_ASSERT_STR_EQ(s, "n=18446744073709551615", cleanup, "append_ulong did not concatenate");

cleanup:
   free(s);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_append_double)
{
   char* s = NULL;

   /* %lf writes the whole integer part, so a large double needs far more
      room than a small fixed buffer: 1e19 alone is 20 digits before the
      six decimals. */
   s = pgagroal_append_double(NULL, 1e19);
   MCTF_ASSERT_PTR_NONNULL(s, cleanup, "append_double returned NULL");
   MCTF_ASSERT_STR_EQ(s, "10000000000000000000.000000", cleanup, "append_double truncated 1e19");
   free(s);
   s = NULL;

   s = pgagroal_append_double(NULL, 0.5);
   MCTF_ASSERT_STR_EQ(s, "0.500000", cleanup, "append_double wrong for 0.5");
   free(s);
   s = NULL;

   s = pgagroal_append_double_precision(NULL, 1e19, 2);
   MCTF_ASSERT_STR_EQ(s, "10000000000000000000.00", cleanup, "append_double_precision truncated 1e19");
   free(s);
   s = NULL;

   s = pgagroal_append_double_precision(NULL, 3.14159, 3);
   MCTF_ASSERT_STR_EQ(s, "3.142", cleanup, "append_double_precision wrong for 3.14159");

cleanup:
   free(s);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_append_bool)
{
   char* s = NULL;

   s = pgagroal_append_bool(NULL, true);
   MCTF_ASSERT_STR_EQ(s, "true", cleanup, "append_bool wrong for true");
   free(s);
   s = NULL;

   s = pgagroal_append_bool(NULL, false);
   MCTF_ASSERT_STR_EQ(s, "false", cleanup, "append_bool wrong for false");

cleanup:
   free(s);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_copy_string_truncates)
{
   /* Guard bytes after dst detect an overflow; 'x' must survive */
   char buf[8 + 4];
   char long_src[64];

   memset(buf, 'x', sizeof(buf));
   memset(long_src, 'a', sizeof(long_src) - 1);
   long_src[sizeof(long_src) - 1] = '\0';

   pgagroal_copy_string(buf, 8, long_src);

   MCTF_ASSERT(buf[7] == '\0', cleanup, "destination must stay NUL terminated");
   MCTF_ASSERT(strlen(buf) == 7, cleanup, "value must be truncated to size - 1");
   MCTF_ASSERT(buf[8] == 'x' && buf[11] == 'x', cleanup, "bytes past the destination must be untouched");

   pgagroal_copy_string(buf, 8, "abc");
   MCTF_ASSERT_STR_EQ(buf, "abc", cleanup, "short value must be copied as is");

cleanup:
   MCTF_FINISH();
}

/* Copy a wire buffer to an exact-size heap block so a read past its end is caught */
static struct message*
wire_message(const char* bytes, size_t size)
{
   struct message* msg = calloc(1, sizeof(struct message));

   if (msg == NULL)
   {
      return NULL;
   }

   msg->data = malloc(size);
   if (msg->data == NULL)
   {
      free(msg);
      return NULL;
   }

   memcpy(msg->data, bytes, size);
   msg->length = (ssize_t)size;

   return msg;
}

static void
free_wire_message(struct message* msg)
{
   if (msg != NULL)
   {
      free(msg->data);
      free(msg);
   }
}

MCTF_TEST(test_utils_extract_message_finds_second)
{
   /* 'A' with an empty body, then 'Z' with one byte of body */
   const char bytes[] = {'A', 0, 0, 0, 4, 'Z', 0, 0, 0, 5, 'I'};
   struct message* msg = wire_message(bytes, sizeof(bytes));
   struct message* extracted = NULL;

   MCTF_ASSERT_PTR_NONNULL(msg, cleanup, "failed to build test message");
   MCTF_ASSERT_INT_EQ(pgagroal_extract_message('Z', msg, &extracted), 0, cleanup, "the 'Z' message should be found");
   MCTF_ASSERT_PTR_NONNULL(extracted, cleanup, "extracted message should be set");
   MCTF_ASSERT_INT_EQ(extracted->length, 6, cleanup, "extracted message should be 6 bytes");
   MCTF_ASSERT(((char*)extracted->data)[5] == 'I', cleanup, "extracted body should be copied");

cleanup:
   pgagroal_free_message(extracted);
   free_wire_message(msg);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_extract_message_rejects_truncated_header)
{
   /* A complete 'A' message followed by a two byte tail that cannot hold a header */
   const char bytes[] = {'A', 0, 0, 0, 4, 'Z', 0};
   struct message* msg = wire_message(bytes, sizeof(bytes));
   struct message* extracted = NULL;

   MCTF_ASSERT_PTR_NONNULL(msg, cleanup, "failed to build test message");
   MCTF_ASSERT_INT_EQ(pgagroal_extract_message('Z', msg, &extracted), 1, cleanup, "a truncated header must be rejected");
   MCTF_ASSERT_PTR_NULL(extracted, cleanup, "nothing should be extracted");

cleanup:
   pgagroal_free_message(extracted);
   free_wire_message(msg);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_extract_message_rejects_short_length)
{
   /* A length of -1 would leave the offset where it is, then a valid 'Z' */
   const char bytes[] = {'A', -1, -1, -1, -1, 'Z', 0, 0, 0, 4};
   struct message* msg = wire_message(bytes, sizeof(bytes));
   struct message* extracted = NULL;

   MCTF_ASSERT_PTR_NONNULL(msg, cleanup, "failed to build test message");
   MCTF_ASSERT_INT_EQ(pgagroal_extract_message('Z', msg, &extracted), 1, cleanup, "a length below 4 must be rejected");
   MCTF_ASSERT_PTR_NULL(extracted, cleanup, "nothing should be extracted");

cleanup:
   pgagroal_free_message(extracted);
   free_wire_message(msg);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_extract_message_rejects_overlong_length)
{
   /* 'Z' declares 100 bytes but only 5 follow the kind byte */
   const char bytes[] = {'Z', 0, 0, 0, 100, 'x', 'x', 'x', 'x', 'x'};
   struct message* msg = wire_message(bytes, sizeof(bytes));
   struct message* extracted = NULL;

   MCTF_ASSERT_PTR_NONNULL(msg, cleanup, "failed to build test message");
   MCTF_ASSERT_INT_EQ(pgagroal_extract_message('Z', msg, &extracted), 1, cleanup, "a length past the buffer must be rejected");
   MCTF_ASSERT_PTR_NULL(extracted, cleanup, "nothing should be extracted");

cleanup:
   pgagroal_free_message(extracted);
   free_wire_message(msg);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_kill_pid_refuses_group_pids)
{
   /* Signal 0 only checks permissions, so nothing is delivered even if the check is broken */
   pid_t pids[] = {-1, 0, 1, getpid()};

   for (size_t i = 0; i < sizeof(pids) / sizeof(pids[0]); i++)
   {
      errno = 0;
      MCTF_ASSERT_INT_EQ(pgagroal_kill_pid(pids[i], 0), -1, cleanup, "pid %d must be refused", (int)pids[i]);
      MCTF_ASSERT_INT_EQ(errno, EINVAL, cleanup, "pid %d must set EINVAL", (int)pids[i]);
   }

cleanup:
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_utf8_null_inputs)
{
   MCTF_ASSERT(pgagroal_utf8_char_length(NULL, 5) == (size_t)-1, cleanup,
               "pgagroal_utf8_char_length(NULL, 5) should return (size_t)-1");
   MCTF_ASSERT(pgagroal_utf8_char_length(NULL, 0) == (size_t)-1, cleanup,
               "pgagroal_utf8_char_length(NULL, 0) should return (size_t)-1");
   MCTF_ASSERT(!pgagroal_is_ascii(NULL, 5), cleanup,
               "pgagroal_is_ascii(NULL, 5) should return false");
   MCTF_ASSERT(!pgagroal_is_ascii(NULL, 0), cleanup,
               "pgagroal_is_ascii(NULL, 0) should return false");

cleanup:
   MCTF_FINISH();
}
MCTF_TEST(test_utils_kill_pid_signals_child)
{
   int status = 0;
   pid_t child = fork();

   if (child == 0)
   {
      pause();
      _exit(0);
   }

   MCTF_ASSERT(child > 0, cleanup, "fork failed");
   MCTF_ASSERT_INT_EQ(pgagroal_kill_pid(child, SIGKILL), 0, cleanup, "a real child must be signalled");
   MCTF_ASSERT_INT_EQ(waitpid(child, &status, 0), child, cleanup, "waitpid failed");
   child = -1;
   MCTF_ASSERT(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL, cleanup, "child should have been killed");

cleanup:
   if (child > 0)
   {
      kill(child, SIGKILL);
      waitpid(child, NULL, 0);
   }
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_compression_string_null_and_invalid)
{
   unsigned char* compressed = (unsigned char*)0x1;
   size_t compressed_size = 99;
   char* decompressed = (char*)0x1;
   unsigned char invalid_buf[8] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};
   unsigned char lz4_4x[11] = {0x1F, 'a', 0x01, 0x00, 19, 0x50, 'a', 'a', 'a', 'a', 'a'}; /* 11 -> 44 bytes */
   unsigned char* z = NULL;
   size_t zs = 0;

   /* ZSTD */
   MCTF_ASSERT_INT_EQ(pgagroal_zstdc_string(NULL, &compressed, &compressed_size), 1, cleanup,
                      "zstd compress NULL input should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_zstdc_string("hello", NULL, &compressed_size), 1, cleanup,
                      "zstd compress NULL buffer should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_zstdc_string("hello", &compressed, NULL), 1, cleanup,
                      "zstd compress NULL buffer_size should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_zstdd_string(NULL, 8, &decompressed), 1, cleanup,
                      "zstd decompress NULL input should fail");
   MCTF_ASSERT_PTR_NULL(decompressed, cleanup, "zstd output should be NULL on NULL input");
   MCTF_ASSERT_INT_EQ(pgagroal_zstdd_string(invalid_buf, 8, NULL), 1, cleanup,
                      "zstd decompress NULL output should fail");
   decompressed = (char*)0x1;
   MCTF_ASSERT_INT_EQ(pgagroal_zstdd_string(invalid_buf, sizeof(invalid_buf), &decompressed), 1, cleanup,
                      "zstd decompress invalid buffer should fail");
   MCTF_ASSERT_PTR_NULL(decompressed, cleanup, "zstd output should be NULL on error");
   MCTF_ASSERT_INT_EQ(pgagroal_zstdc_string("hello hello hello", &z, &zs), 0, cleanup, "zstd compress");
   MCTF_ASSERT_INT_EQ(pgagroal_zstdd_string(z, zs - 1, &decompressed), 1, cleanup, "zstd truncated should fail");
   MCTF_ASSERT_PTR_NULL(decompressed, cleanup, "zstd output should be NULL after failed decompress");

   /* LZ4 */
   MCTF_ASSERT_INT_EQ(pgagroal_lz4c_string(NULL, &compressed, &compressed_size), 1, cleanup,
                      "lz4 compress NULL input should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_lz4c_string("hello", NULL, &compressed_size), 1, cleanup,
                      "lz4 compress NULL buffer should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_lz4c_string("hello", &compressed, NULL), 1, cleanup,
                      "lz4 compress NULL buffer_size should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_lz4d_string(NULL, 8, &decompressed), 1, cleanup,
                      "lz4 decompress NULL input should fail");
   MCTF_ASSERT_PTR_NULL(decompressed, cleanup, "lz4 output should be NULL on NULL input");
   MCTF_ASSERT_INT_EQ(pgagroal_lz4d_string(invalid_buf, 8, NULL), 1, cleanup,
                      "lz4 decompress NULL output should fail");
   decompressed = (char*)0x1;
   MCTF_ASSERT_INT_EQ(pgagroal_lz4d_string(invalid_buf, sizeof(invalid_buf), &decompressed), 1, cleanup,
                      "lz4 decompress invalid buffer should fail");
   MCTF_ASSERT_PTR_NULL(decompressed, cleanup, "lz4 output should be NULL on error");
   MCTF_ASSERT_INT_EQ(pgagroal_lz4d_string(lz4_4x, sizeof(lz4_4x), &decompressed), 0, cleanup, "lz4 4x");
   MCTF_ASSERT_INT_EQ((int)strlen(decompressed), 44, cleanup, "lz4 4x length");
   free(decompressed);
   decompressed = NULL;

   {
      char high_ratio_input[1025];
      memset(high_ratio_input, 'a', sizeof(high_ratio_input) - 1);
      high_ratio_input[sizeof(high_ratio_input) - 1] = '\0';

      MCTF_ASSERT_INT_EQ(pgagroal_lz4c_string(high_ratio_input, &compressed, &compressed_size), 0, cleanup,
                         "lz4 compress high-ratio input");
      MCTF_ASSERT(compressed_size * 4 < strlen(high_ratio_input), cleanup,
                  "expected >4:1 compression ratio for regression test");
      MCTF_ASSERT_INT_EQ(pgagroal_lz4d_string(compressed, compressed_size, &decompressed), 0, cleanup,
                         "lz4 decompress >4:1 ratio should succeed");
      MCTF_ASSERT_PTR_NONNULL(decompressed, cleanup, "lz4 decompressed output should not be NULL");
      MCTF_ASSERT_STR_EQ(decompressed, high_ratio_input, cleanup, "lz4 round-trip mismatch");
      free(compressed);
      compressed = NULL;
      free(decompressed);
      decompressed = NULL;
   }

   /* BZIP2 */
   MCTF_ASSERT_INT_EQ(pgagroal_bzip2_string(NULL, &compressed, &compressed_size), 1, cleanup,
                      "bzip2 compress NULL input should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_bzip2_string("hello", NULL, &compressed_size), 1, cleanup,
                      "bzip2 compress NULL buffer should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_bzip2_string("hello", &compressed, NULL), 1, cleanup,
                      "bzip2 compress NULL buffer_size should fail");
   MCTF_ASSERT_INT_EQ(pgagroal_bunzip2_string(NULL, 8, &decompressed), 1, cleanup,
                      "bzip2 decompress NULL input should fail");
   MCTF_ASSERT_PTR_NULL(decompressed, cleanup, "bzip2 output should be NULL on NULL input");
   MCTF_ASSERT_INT_EQ(pgagroal_bunzip2_string(invalid_buf, 8, NULL), 1, cleanup,
                      "bzip2 decompress NULL output should fail");
   decompressed = (char*)0x1;
   MCTF_ASSERT_INT_EQ(pgagroal_bunzip2_string(invalid_buf, sizeof(invalid_buf), &decompressed), 1, cleanup,
                      "bzip2 decompress invalid buffer should fail");
   MCTF_ASSERT_PTR_NULL(decompressed, cleanup, "bzip2 output should be NULL on error");

cleanup:
   free(z);
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_management_read_json_bounds)
{
   int sv[2] = {-1, -1};
   uint8_t compression = 0;
   uint8_t encryption = 0;
   struct json* json = (struct json*)0x1;
   /* compress=0, encrypt=0, size=UINT32_MAX (0xFFFFFFFF), followed by 2 bytes */
   unsigned char wrap_payload[8] = {0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, '{', '}'};
   /* compress=0, encrypt=0, size=0xFFFFFFFE (~4 GB), followed by 2 bytes */
   unsigned char oversize_payload[8] = {0x00, 0x00, 0xFE, 0xFF, 0xFF, 0xFF, '{', '}'};
   /* compress=GZIP (1), encrypt=0, size=0 */
   unsigned char empty_comp_payload[6] = {MANAGEMENT_COMPRESSION_GZIP, MANAGEMENT_ENCRYPTION_NONE, 0x00, 0x00, 0x00, 0x00};

   MCTF_ASSERT_INT_EQ(pgagroal_management_read_json(NULL, -1, &compression, &encryption, NULL), 1, cleanup,
                      "NULL json output pointer should fail");

   /* Case 1: UINT32_MAX length prefix must not wrap size + 1 to malloc(0) */
   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0, cleanup, "socketpair 1 failed");
   MCTF_ASSERT(write(sv[1], wrap_payload, sizeof(wrap_payload)) == (ssize_t)sizeof(wrap_payload), cleanup,
               "write wrap_payload failed");
   close(sv[1]);
   sv[1] = -1;

   MCTF_ASSERT_INT_EQ(pgagroal_management_read_json(NULL, sv[0], &compression, &encryption, &json), 1, cleanup,
                      "UINT32_MAX string size should fail");
   MCTF_ASSERT_PTR_NULL(json, cleanup, "json should be NULL on UINT32_MAX failure");
   close(sv[0]);
   sv[0] = -1;

   /* Case 2: 0xFFFFFFFE (~4 GB) length prefix must be rejected by cap */
   json = NULL;
   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0, cleanup, "socketpair oversize failed");
   MCTF_ASSERT(write(sv[1], oversize_payload, sizeof(oversize_payload)) == (ssize_t)sizeof(oversize_payload), cleanup,
               "write oversize_payload failed");
   close(sv[1]);
   sv[1] = -1;

   MCTF_ASSERT_INT_EQ(pgagroal_management_read_json(NULL, sv[0], &compression, &encryption, &json), 1, cleanup,
                      "oversized string size should fail");
   MCTF_ASSERT_PTR_NULL(json, cleanup, "json should be NULL on oversized failure");
   close(sv[0]);
   sv[0] = -1;

   /* Case 2: size == 0 with compression enabled must not call strlen(NULL) */
   json = (struct json*)0x1;
   MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0, cleanup, "socketpair 2 failed");
   MCTF_ASSERT(write(sv[1], empty_comp_payload, sizeof(empty_comp_payload)) == (ssize_t)sizeof(empty_comp_payload),
               cleanup, "write empty_comp_payload failed");
   close(sv[1]);
   sv[1] = -1;

   MCTF_ASSERT_INT_EQ(pgagroal_management_read_json(NULL, sv[0], &compression, &encryption, &json), 1, cleanup,
                      "zero-length compressed payload should fail");
   MCTF_ASSERT_PTR_NULL(json, cleanup, "json should be NULL on zero-length payload");

cleanup:
   if (sv[0] >= 0)
   {
      close(sv[0]);
   }
   if (sv[1] >= 0)
   {
      close(sv[1]);
   }
   if (json != (struct json*)0x1)
   {
      pgagroal_json_destroy(json);
   }
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_utils_gunzip_rejects_empty_and_truncated)
{
   unsigned char truncated_hdr[] = {0x1f, 0x8b, 0x08, 0x00};
   unsigned char* gz = NULL;
   size_t gz_size = 0;
   char* out = NULL;

   MCTF_ASSERT_INT_EQ(pgagroal_gunzip_string(NULL, 0, &out), 1, cleanup, "NULL buffer must fail");
   MCTF_ASSERT_PTR_NULL(out, cleanup, "out should remain NULL on NULL buffer");

   MCTF_ASSERT_INT_EQ(pgagroal_gunzip_string(truncated_hdr, 0, &out), 1, cleanup, "zero-length input must fail");
   MCTF_ASSERT_PTR_NULL(out, cleanup, "out should remain NULL on zero-length input");

   MCTF_ASSERT_INT_EQ(pgagroal_gunzip_string(truncated_hdr, sizeof(truncated_hdr), &out), 1, cleanup, "truncated gzip header must fail");
   MCTF_ASSERT_PTR_NULL(out, cleanup, "out should remain NULL on truncated gzip header");

   MCTF_ASSERT_INT_EQ(pgagroal_gzip_string("hello pgagroal", &gz, &gz_size), 0, cleanup, "gzip compression should succeed");
   MCTF_ASSERT_PTR_NONNULL(gz, cleanup, "compressed buffer should be allocated");
   MCTF_ASSERT(gz_size > 2, cleanup, "compressed size should exceed 2 bytes");

   MCTF_ASSERT_INT_EQ(pgagroal_gunzip_string(gz, gz_size - 2, &out), 1, cleanup, "truncated gzip stream must fail");
   MCTF_ASSERT_PTR_NULL(out, cleanup, "out should remain NULL on truncated gzip stream");

   MCTF_ASSERT_INT_EQ(pgagroal_gunzip_string(gz, gz_size, &out), 0, cleanup, "valid gzip stream should decompress");
   MCTF_ASSERT_PTR_NONNULL(out, cleanup, "decompressed string should be set");
   MCTF_ASSERT_STR_EQ(out, "hello pgagroal", cleanup, "decompressed payload should match");

cleanup:
   free(out);
   free(gz);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_resolve_path)
{
   char* resolved = NULL;

   MCTF_ASSERT_INT_EQ(setenv("PGAGROAL_TEST_VAR", "/var/lib/pgagroal", 1), 0, cleanup, "setenv failed");
   unsetenv("PGAGROAL_TEST_UNSET_VAR");

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path("$PGAGROAL_TEST_VAR", &resolved), 0, cleanup, "trailing env var should resolve");
   MCTF_ASSERT_PTR_NONNULL(resolved, cleanup, "resolved path must not be NULL");
   MCTF_ASSERT_STR_EQ(resolved, "/var/lib/pgagroal", cleanup, "trailing env var mismatch");
   free(resolved);
   resolved = NULL;

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path("/prefix$PGAGROAL_TEST_VAR", &resolved), 0, cleanup, "prefixed trailing env var should resolve");
   MCTF_ASSERT_PTR_NONNULL(resolved, cleanup, "resolved path must not be NULL");
   MCTF_ASSERT_STR_EQ(resolved, "/prefix/var/lib/pgagroal", cleanup, "prefixed trailing env var mismatch");
   free(resolved);
   resolved = NULL;

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path("/prefix/$PGAGROAL_TEST_UNSET_VAR", &resolved), 1, cleanup, "unset env var should return error");
   MCTF_ASSERT_PTR_NULL(resolved, cleanup, "resolved path should remain NULL on error");

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path("path\\", &resolved), 1, cleanup, "trailing backslash should return error");
   MCTF_ASSERT_PTR_NULL(resolved, cleanup, "resolved path should remain NULL on error");

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path("/etc/pgagroal/pgagroal.conf", &resolved), 0, cleanup, "valid literal path should resolve");
   MCTF_ASSERT_PTR_NONNULL(resolved, cleanup, "resolved path must not be NULL");
   MCTF_ASSERT_STR_EQ(resolved, "/etc/pgagroal/pgagroal.conf", cleanup, "literal path mismatch");
   free(resolved);
   resolved = NULL;

cleanup:
   unsetenv("PGAGROAL_TEST_VAR");
   free(resolved);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_remove_all_whitespace)
{
   char* empty_input = strdup("");
   char* out = NULL;

   MCTF_ASSERT_PTR_NULL(pgagroal_remove_all_whitespace(NULL), cleanup,
                        "NULL input should return NULL");

   MCTF_ASSERT_PTR_NONNULL(empty_input, cleanup, "strdup failed");
   out = pgagroal_remove_all_whitespace(empty_input);
   MCTF_ASSERT_PTR_NONNULL(out, cleanup, "empty string should return newly allocated string");
   MCTF_ASSERT(out != empty_input, cleanup, "empty string must not alias input pointer");
   MCTF_ASSERT_STR_EQ(out, "", cleanup, "empty string should remain empty");
   free(empty_input);
   empty_input = NULL;
   free(out);
   out = NULL;

   out = pgagroal_remove_all_whitespace(" \t\r\n ");
   MCTF_ASSERT_PTR_NONNULL(out, cleanup, "whitespace-only string should return empty string, not NULL");
   MCTF_ASSERT_STR_EQ(out, "", cleanup, "whitespace-only string should strip to empty string");
   free(out);
   out = NULL;

   out = pgagroal_remove_all_whitespace(" a\tb\nc\rd ");
   MCTF_ASSERT_PTR_NONNULL(out, cleanup, "mixed whitespace string should allocate result");
   MCTF_ASSERT_STR_EQ(out, "abcd", cleanup, "all ASCII whitespace should be removed");
   free(out);
   out = NULL;

cleanup:
   free(empty_input);
   free(out);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_extract_username_database)
{
   struct message* msg = NULL;
   struct message raw_msg;
   char* username = NULL;
   char* database = NULL;
   char* appname = NULL;

   /* Case 1: database value equals "user" with subsequent parameters */
   MCTF_ASSERT_INT_EQ(pgagroal_create_startup_message("alice", "user", &msg), MESSAGE_STATUS_OK, cleanup,
                      "create_startup_message failed");
   MCTF_ASSERT_INT_EQ(pgagroal_extract_username_database(msg, &username, &database, &appname), 0, cleanup,
                      "extract_username_database failed");
   MCTF_ASSERT_PTR_NONNULL(username, cleanup, "username should not be NULL");
   MCTF_ASSERT_STR_EQ(username, "alice", cleanup, "username mismatch when database is 'user'");
   MCTF_ASSERT_PTR_NONNULL(database, cleanup, "database should not be NULL");
   MCTF_ASSERT_STR_EQ(database, "user", cleanup, "database mismatch");

   free(username);
   free(database);
   free(appname);
   username = NULL;
   database = NULL;
   appname = NULL;
   pgagroal_free_message(msg);
   msg = NULL;

   /* Case 2: final parameter value equals "user" (must not read array[counter] out of bounds) */
   static char last_val_user[] = "\0\0\0\0\x00\x03\x00\x00"
                                 "user\0alice\0database\0mydb\0application_name\0user\0";
   memset(&raw_msg, 0, sizeof(raw_msg));
   raw_msg.data = last_val_user;
   raw_msg.length = sizeof(last_val_user);
   MCTF_ASSERT_INT_EQ(pgagroal_extract_username_database(&raw_msg, &username, &database, &appname), 0, cleanup,
                      "extract_username_database failed on trailing 'user' value");
   MCTF_ASSERT_STR_EQ(username, "alice", cleanup, "username mismatch");
   MCTF_ASSERT_STR_EQ(database, "mydb", cleanup, "database mismatch");
   MCTF_ASSERT_STR_EQ(appname, "user", cleanup, "appname mismatch");

   free(username);
   free(database);
   free(appname);
   username = NULL;
   database = NULL;
   appname = NULL;

   /* Case 3: missing "user" and "database" must not dereference NULL in strdup */
   static char no_user[] = "\0\0\0\0\x00\x03\x00\x00"
                           "application_name\0psql\0";
   raw_msg.data = no_user;
   raw_msg.length = sizeof(no_user);
   MCTF_ASSERT_INT_EQ(pgagroal_extract_username_database(&raw_msg, &username, &database, &appname), 0, cleanup,
                      "extract_username_database failed when user is omitted");
   MCTF_ASSERT_PTR_NULL(username, cleanup, "username should be NULL when omitted");
   MCTF_ASSERT_PTR_NULL(database, cleanup, "database should be NULL when both omitted");
   MCTF_ASSERT_STR_EQ(appname, "psql", cleanup, "appname mismatch");

   free(appname);
   appname = NULL;

   /* Case 4: key without a value must be rejected */
   static char missing_db_val[] = "\0\0\0\0\x00\x03\x00\x00"
                                  "user\0alice\0database\0";
   raw_msg.data = missing_db_val;
   raw_msg.length = sizeof(missing_db_val);
   MCTF_ASSERT_INT_EQ(pgagroal_extract_username_database(&raw_msg, &username, &database, &appname), 1, cleanup,
                      "database key without value should fail");
   MCTF_ASSERT_PTR_NULL(username, cleanup, "username should be NULL on error");
   MCTF_ASSERT_PTR_NULL(database, cleanup, "database should be NULL on error");

   static char missing_app_val[] = "\0\0\0\0\x00\x03\x00\x00"
                                   "user\0alice\0application_name\0";
   raw_msg.data = missing_app_val;
   raw_msg.length = sizeof(missing_app_val);
   MCTF_ASSERT_INT_EQ(pgagroal_extract_username_database(&raw_msg, &username, &database, &appname), 1, cleanup,
                      "application_name key without value should fail");
   MCTF_ASSERT_PTR_NULL(username, cleanup, "username should be NULL on error");
   MCTF_ASSERT_PTR_NULL(appname, cleanup, "appname should be NULL on error");

   /* Case 5: startup message missing final zero terminator byte must be rejected */
   static char no_final_zero[] = "\0\0\0\0\x00\x03\x00\x00"
                                 "user\0alice\0database\0mydb";
   raw_msg.data = no_final_zero;
   raw_msg.length = sizeof(no_final_zero); /* string literal has only one trailing NUL */
   MCTF_ASSERT_INT_EQ(pgagroal_extract_username_database(&raw_msg, &username, &database, &appname), 1, cleanup,
                      "startup message without final zero terminator should fail");
   MCTF_ASSERT_PTR_NULL(username, cleanup, "username should be NULL on missing terminator");
   MCTF_ASSERT_PTR_NULL(database, cleanup, "database should be NULL on missing terminator");

   raw_msg.length = sizeof(no_final_zero) - 1; /* ends with 'b', no NUL at all */
   MCTF_ASSERT_INT_EQ(pgagroal_extract_username_database(&raw_msg, &username, &database, &appname), 1, cleanup,
                      "startup message with non-zero last byte should fail");

   /* Even number of complete key/value strings (4) followed by an unterminated trailing byte + NUL */
   static char even_no_final_zero[] = "\0\0\0\0\x00\x03\x00\x00"
                                      "user\0alice\0database\0mydb\0x";
   raw_msg.data = even_no_final_zero;
   raw_msg.length = sizeof(even_no_final_zero);
   MCTF_ASSERT_INT_EQ(pgagroal_extract_username_database(&raw_msg, &username, &database, &appname), 1, cleanup,
                      "even-count startup message without final zero terminator should fail");

cleanup:
   pgagroal_free_message(msg);
   free(username);
   free(database);
   free(appname);
   MCTF_FINISH();
}
