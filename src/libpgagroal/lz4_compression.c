/*
 * Copyright (C) 2021 Red Hat
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 * this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 * this list of conditions and the following disclaimer in the documentation
 * and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors
 * may be used to endorse or promote products derived from this software without
 * specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/* pgagroal */
#include <pgagroal.h>
#include <logging.h>
#include <lz4_compression.h>
#include <utils.h>

/* system */
#include <dirent.h>
#include <limits.h>
#include "lz4.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

int
pgagroal_lz4c_string(char* s, unsigned char** buffer, size_t* buffer_size)
{
   size_t input_size;
   size_t max_compressed_size;
   int compressed_size;

   if (s == NULL || buffer == NULL || buffer_size == NULL)
   {
      return 1;
   }

   *buffer = NULL;
   *buffer_size = 0;

   input_size = strlen(s);
   max_compressed_size = LZ4_compressBound(input_size);

   *buffer = (unsigned char*)malloc(max_compressed_size);
   if (*buffer == NULL)
   {
      pgagroal_log_error("LZ4: Allocation failed");
      return 1;
   }

   compressed_size = LZ4_compress_default(s, (char*)*buffer, input_size, max_compressed_size);
   if (compressed_size <= 0)
   {
      pgagroal_log_error("LZ4: Compress failed");
      free(*buffer);
      *buffer = NULL;
      return 1;
   }

   *buffer_size = (size_t)compressed_size;

   return 0;
}

int
pgagroal_lz4d_string(unsigned char* compressed_buffer, size_t compressed_size, char** output_string)
{
   size_t max_decompressed_size;
   size_t max_limit;
   int decompressed_size;

   if (output_string == NULL)
   {
      return 1;
   }

   *output_string = NULL;

   if (compressed_buffer == NULL || compressed_size == 0 || compressed_size > (size_t)INT_MAX)
   {
      return 1;
   }

   max_limit = (compressed_size > ((size_t)INT_MAX - 1) / 256) ? (size_t)INT_MAX - 1 : compressed_size * 256;
   max_decompressed_size = (compressed_size > (size_t)INT_MAX / 4) ? (size_t)INT_MAX - 1 : compressed_size * 4;

   while (true)
   {
      char* buf = (char*)malloc(max_decompressed_size + 1);
      if (buf == NULL)
      {
         pgagroal_log_error("LZ4: Allocation failed");
         return 1;
      }

      decompressed_size = LZ4_decompress_safe((const char*)compressed_buffer, buf, (int)compressed_size, (int)max_decompressed_size);
      if (decompressed_size >= 0)
      {
         buf[decompressed_size] = '\0';
         *output_string = buf;
         return 0;
      }

      free(buf);

      if (max_decompressed_size >= max_limit)
      {
         break;
      }

      max_decompressed_size = (max_decompressed_size > max_limit / 2) ? max_limit : max_decompressed_size * 2;
   }

   pgagroal_log_error("LZ4: Decompress failed");
   return 1;
}
