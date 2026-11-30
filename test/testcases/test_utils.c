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
#include <mctf.h>
#include <message.h>
#include <utils.h>

#include <limits.h>
#include <stdlib.h>
#include <string.h>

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

MCTF_TEST(test_utils_starts_with_and_ends_with)
{
   MCTF_ASSERT(pgagroal_starts_with("pgagroal_pool", "pgagroal"), cleanup, "should start with 'pgagroal'");
   MCTF_ASSERT(!pgagroal_starts_with("pool_pgagroal", "pgagroal"), cleanup, "should not start with 'pgagroal'");
   MCTF_ASSERT(pgagroal_starts_with("abc", ""), cleanup, "every string starts with empty prefix");
   MCTF_ASSERT(pgagroal_starts_with("abc", "abc"), cleanup, "string starts with itself");
   MCTF_ASSERT(!pgagroal_starts_with(NULL, "abc"), cleanup, "NULL string should return false");
   MCTF_ASSERT(!pgagroal_starts_with("abc", NULL), cleanup, "NULL prefix should return false");
   MCTF_ASSERT(!pgagroal_starts_with(NULL, NULL), cleanup, "NULL string and prefix should return false");

   MCTF_ASSERT(pgagroal_ends_with("pgagroal.conf", ".conf"), cleanup, "should end with '.conf'");
   MCTF_ASSERT(!pgagroal_ends_with("pgagroal.conf", ".yaml"), cleanup, "should not end with '.yaml'");
   MCTF_ASSERT(pgagroal_ends_with("abc", ""), cleanup, "every string ends with empty suffix");
   MCTF_ASSERT(pgagroal_ends_with("abc", "abc"), cleanup, "string ends with itself");
   MCTF_ASSERT(!pgagroal_ends_with("ab", "abc"), cleanup, "shorter string cannot end with longer suffix");
   MCTF_ASSERT(!pgagroal_ends_with(NULL, ".conf"), cleanup, "NULL string should return false");
   MCTF_ASSERT(!pgagroal_ends_with("pgagroal.conf", NULL), cleanup, "NULL suffix should return false");
   MCTF_ASSERT(!pgagroal_ends_with(NULL, NULL), cleanup, "NULL string and suffix should return false");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_utils_resolve_path)
{
   char* resolved = NULL;

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path(NULL, &resolved), 1, cleanup, "NULL orig_path should return error");
   MCTF_ASSERT_PTR_NULL(resolved, cleanup, "resolved path should remain NULL on error");

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path("/path/to/file", NULL), 1, cleanup, "NULL new_path pointer should return error");

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path("path\\", &resolved), 1, cleanup, "trailing backslash should return error");
   MCTF_ASSERT_PTR_NULL(resolved, cleanup, "resolved path should remain NULL on error");

   MCTF_ASSERT_INT_EQ(pgagroal_resolve_path("/etc/pgagroal/pgagroal.conf", &resolved), 0, cleanup, "valid literal path should resolve");
   MCTF_ASSERT_PTR_NONNULL(resolved, cleanup, "resolved path must not be NULL");
   MCTF_ASSERT_STR_EQ(resolved, "/etc/pgagroal/pgagroal.conf", cleanup, "literal path mismatch");
   free(resolved);
   resolved = NULL;

cleanup:
   free(resolved);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_remove_all_whitespace)
{
   char* res = NULL;

   MCTF_ASSERT_PTR_NULL(pgagroal_remove_all_whitespace(NULL), cleanup, "NULL should return NULL");

   res = pgagroal_remove_all_whitespace("");
   MCTF_ASSERT_PTR_NONNULL(res, cleanup, "empty string should return allocated buffer");
   MCTF_ASSERT_STR_EQ(res, "", cleanup, "empty string mismatch");
   free(res);
   res = NULL;

   res = pgagroal_remove_all_whitespace("   \t\r\n   ");
   MCTF_ASSERT_PTR_NONNULL(res, cleanup, "whitespace-only string should return allocated empty buffer");
   MCTF_ASSERT_STR_EQ(res, "", cleanup, "whitespace-only string mismatch");
   free(res);
   res = NULL;

   res = pgagroal_remove_all_whitespace("  db1 ,  db2 = alias \t \n");
   MCTF_ASSERT_PTR_NONNULL(res, cleanup, "mixed whitespace should return stripped buffer");
   MCTF_ASSERT_STR_EQ(res, "db1,db2=alias", cleanup, "mixed whitespace mismatch");
   free(res);
   res = NULL;

cleanup:
   free(res);
   MCTF_FINISH();
}

MCTF_TEST(test_utils_escape_string)
{
   char* res = NULL;

   MCTF_ASSERT_PTR_NULL(pgagroal_escape_string(NULL), cleanup, "NULL string should return NULL");

   res = pgagroal_escape_string("");
   MCTF_ASSERT_PTR_NONNULL(res, cleanup, "empty string should return allocated buffer");
   MCTF_ASSERT_STR_EQ(res, "", cleanup, "empty string mismatch");
   free(res);
   res = NULL;

   res = pgagroal_escape_string("hello \"world\"\n\t\r\\");
   MCTF_ASSERT_PTR_NONNULL(res, cleanup, "escape string should succeed");
   MCTF_ASSERT_STR_EQ(res, "hello \\\"world\\\"\\n\\t\\r\\\\", cleanup, "escaped content mismatch");
   free(res);
   res = NULL;

cleanup:
   free(res);
   MCTF_FINISH();
}
