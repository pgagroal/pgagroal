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
#include <mctf.h>

#include <stdlib.h>
#include <string.h>

MCTF_TEST(test_compression_bzip2_roundtrip_terminated)
{
   char* input = "{\"Header\": {\"Command\": 1, \"Output\": 0, \"Timestamp\": \"20261206120000\"}, \"Request\": {\"Database\": \"*\", \"Server\": \"primary\"}}";
   unsigned char* compressed = NULL;
   size_t compressed_size = 0;
   char* output = NULL;

   MCTF_ASSERT_INT_EQ(pgagroal_bzip2_string(input, &compressed, &compressed_size), 0, cleanup, "bzip2 compress failed");
   MCTF_ASSERT_INT_EQ(pgagroal_bunzip2_string(compressed, compressed_size, &output), 0, cleanup, "bzip2 decompress failed");
   MCTF_ASSERT(strlen(output) == strlen(input), cleanup, "decompressed string must be NUL terminated");
   MCTF_ASSERT_STR_EQ(output, input, cleanup, "decompressed string must match the input");

cleanup:
   free(compressed);
   free(output);
   MCTF_FINISH();
}
