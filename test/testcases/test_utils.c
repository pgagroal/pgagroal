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
#include <bzip2_compression.h>
#include <lz4_compression.h>
#include <mctf.h>
#include <message.h>
#include <utils.h>
#include <zstandard_compression.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

MCTF_TEST(test_utils_redirect_stdio)
{
   int out_pipe[2] = {-1, -1};
   int sync_pipe[2] = {-1, -1};
   pid_t pid = -1;
   int status = 0;
   char buf[16];
   ssize_t n;

   MCTF_ASSERT_INT_EQ(pipe(out_pipe), 0, cleanup, "pipe(out_pipe) failed");
   MCTF_ASSERT_INT_EQ(pipe(sync_pipe), 0, cleanup, "pipe(sync_pipe) failed");

   pid = fork();
   MCTF_ASSERT(pid >= 0, cleanup, "fork failed");

   if (pid == 0)
   {
      struct stat null_st;
      struct stat fd_st;
      char ok = 1;

      close(out_pipe[0]);
      close(sync_pipe[1]);

      if (dup2(out_pipe[1], STDOUT_FILENO) < 0 ||
          dup2(out_pipe[1], STDERR_FILENO) < 0)
      {
         _exit(2);
      }
      close(out_pipe[1]);

      if (pgagroal_redirect_stdio() != 0)
      {
         _exit(3);
      }

      if (stat("/dev/null", &null_st) != 0)
      {
         _exit(4);
      }

      for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; fd++)
      {
         if (fstat(fd, &fd_st) != 0 ||
             fd_st.st_dev != null_st.st_dev ||
             fd_st.st_ino != null_st.st_ino)
         {
            ok = 0;
         }
      }

      /* Stay alive until parent verifies pipe EOF */
      if (read(sync_pipe[0], &buf[0], 1) < 0)
      {
         ok = 0;
      }
      close(sync_pipe[0]);

      _exit(ok ? 0 : 5);
   }

   close(out_pipe[1]);
   out_pipe[1] = -1;
   close(sync_pipe[0]);
   sync_pipe[0] = -1;

   /* Parent must observe immediate EOF while child is still running */
   n = read(out_pipe[0], buf, sizeof(buf));
   MCTF_ASSERT_INT_EQ((int)n, 0, cleanup, "expected EOF on stdout/stderr pipe after stdio redirect");

   /* Signal child to exit and verify its fd checks passed */
   MCTF_ASSERT_INT_EQ((int)write(sync_pipe[1], "x", 1), 1, cleanup, "failed to signal child");
   MCTF_ASSERT(waitpid(pid, &status, 0) == pid, cleanup, "waitpid failed");
   pid = -1;
   MCTF_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0, cleanup, "child stdio verification failed");

cleanup:
   if (out_pipe[0] >= 0)
   {
      close(out_pipe[0]);
   }
   if (out_pipe[1] >= 0)
   {
      close(out_pipe[1]);
   }
   if (sync_pipe[0] >= 0)
   {
      close(sync_pipe[0]);
   }
   if (sync_pipe[1] >= 0)
   {
      close(sync_pipe[1]);
   }
   if (pid > 0)
   {
      kill(pid, SIGKILL);
      waitpid(pid, NULL, 0);
   }
   MCTF_FINISH();
}
