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
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */
#include <pgagroal.h>
#include <queries.h>
#include <utils.h>
#include <mctf.h>

#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define COLS 2
#define ROWS 2

/* DataRow with two columns; a NULL pointer is sent as SQL NULL */
static int
add_row(char* b, int off, const char* c1, const char* c2)
{
   const char* cols[COLS] = {c1, c2};
   int p = off + 5;

   pgagroal_write_byte(b + off, 'D');
   b[p] = 0;
   b[p + 1] = COLS;
   p += 2;

   for (int i = 0; i < COLS; i++)
   {
      int len = cols[i] != NULL ? (int)strlen(cols[i]) : -1;

      pgagroal_write_int32(b + p, len);
      p += 4;
      if (len > 0)
      {
         memcpy(b + p, cols[i], len);
         p += len;
      }
   }

   pgagroal_write_int32(b + off + 1, p - off - 1);
   return p;
}

static int
add_ready(char* b, int off)
{
   pgagroal_write_byte(b + off, 'Z');
   pgagroal_write_int32(b + off + 1, 5);
   pgagroal_write_byte(b + off + 5, 'I');
   return off + 6;
}

/* Send the bytes over a socketpair and run the reader on the other end */
static int
read_rows(char* b, int length, char cells[ROWS][COLS][64], int* num_rows)
{
   int sv[2];
   int ret = -1;
   char* values[ROWS * COLS];
   size_t sizes[ROWS * COLS];

   for (int i = 0; i < ROWS * COLS; i++)
   {
      values[i] = cells[i / COLS][i % COLS];
      sizes[i] = 64;
   }

   if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv))
   {
      return -1;
   }

   if (write(sv[1], b, length) == length)
   {
      ret = pgagroal_read_query_multiple_rows_text(sv[0], COLS, ROWS, values, sizes, num_rows);
   }

   close(sv[0]);
   close(sv[1]);
   return ret;
}

MCTF_TEST(test_queries_rows_none)
{
   char b[512];
   char cells[ROWS][COLS][64];
   int num_rows = -1;
   int len = add_ready(b, 0);

   MCTF_ASSERT_INT_EQ(read_rows(b, len, cells, &num_rows), 0, cleanup, "read failed");
   MCTF_ASSERT_INT_EQ(num_rows, 0, cleanup, "expected no rows");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_queries_rows_one)
{
   char b[512];
   char cells[ROWS][COLS][64];
   int num_rows = -1;
   int len = add_row(b, 0, "slot1", "10.0.0.1");

   len = add_ready(b, len);

   MCTF_ASSERT_INT_EQ(read_rows(b, len, cells, &num_rows), 0, cleanup, "read failed");
   MCTF_ASSERT_INT_EQ(num_rows, 1, cleanup, "expected one row");
   MCTF_ASSERT_STR_EQ(cells[0][0], "slot1", cleanup, "slot name");
   MCTF_ASSERT_STR_EQ(cells[0][1], "10.0.0.1", cleanup, "client address");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_queries_rows_more_than_max)
{
   char b[512];
   char cells[ROWS][COLS][64];
   int num_rows = -1;
   int len = add_row(b, 0, "slot1", "a");

   len = add_row(b, len, "slot2", "b");
   len = add_row(b, len, "slot3", "c");
   len = add_ready(b, len);

   MCTF_ASSERT_INT_EQ(read_rows(b, len, cells, &num_rows), 0, cleanup, "read failed");
   MCTF_ASSERT_INT_EQ(num_rows, ROWS, cleanup, "rows must be capped");
   MCTF_ASSERT_STR_EQ(cells[1][0], "slot2", cleanup, "last kept row");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_queries_rows_null_slot)
{
   char b[512];
   char cells[ROWS][COLS][64];
   int num_rows = -1;
   int len = add_row(b, 0, NULL, "10.0.0.1");

   len = add_ready(b, len);

   MCTF_ASSERT_INT_EQ(read_rows(b, len, cells, &num_rows), 0, cleanup, "read failed");
   MCTF_ASSERT_INT_EQ(num_rows, 1, cleanup, "expected one row");
   MCTF_ASSERT_STR_EQ(cells[0][0], "", cleanup, "NULL must become empty");
   MCTF_ASSERT_STR_EQ(cells[0][1], "10.0.0.1", cleanup, "client address");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_queries_rows_bad_column_length)
{
   char b[512];
   char cells[ROWS][COLS][64];
   int num_rows = -1;
   int len = add_row(b, 0, "slot1", "a");

   len = add_ready(b, len);
   /* The first column length follows kind, length and column count */
   pgagroal_write_int32(b + 7, 1000);

   MCTF_ASSERT_INT_EQ(read_rows(b, len, cells, &num_rows), 1, cleanup, "forged length accepted");

cleanup:
   MCTF_FINISH();
}