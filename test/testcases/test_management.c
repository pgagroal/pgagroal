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
#include <json.h>
#include <management.h>
#include <mctf.h>
#include <value.h>

#include <signal.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

/* Larger than the socket buffer after compression and base64, so the write blocks until the peer leaves */
#define PAYLOAD_SIZE (1024 * 1024)

/*
 * The peer reads the compression and encryption bytes and leaves, so writing
 * the payload fails after transfer_buffer was freed. This must return an error
 * and not free the buffer again.
 */
MCTF_TEST(test_management_write_json_peer_leaves)
{
   uint8_t compressions[] = {MANAGEMENT_COMPRESSION_GZIP, MANAGEMENT_COMPRESSION_ZSTD,
                             MANAGEMENT_COMPRESSION_LZ4, MANAGEMENT_COMPRESSION_BZIP2};
   int sv[2] = {-1, -1};
   int ret;
   uint32_t seed = 1;
   pid_t pid = -1;
   int status = 0;
   char* payload = NULL;
   struct json* j = NULL;
   void (*old_handler)(int) = SIG_DFL;

   old_handler = signal(SIGPIPE, SIG_IGN);

   payload = (char*)calloc(1, PAYLOAD_SIZE + 1);
   MCTF_ASSERT_PTR_NONNULL(payload, cleanup, "allocation failed");

   /* Poorly compressible text */
   for (int i = 0; i < PAYLOAD_SIZE; i++)
   {
      seed = seed * 1103515245 + 12345;
      payload[i] = (char)('A' + ((seed >> 16) % 26));
   }

   MCTF_ASSERT_INT_EQ(pgagroal_json_create(&j), 0, cleanup, "json create failed");
   MCTF_ASSERT_INT_EQ(pgagroal_json_put(j, "Data", (uintptr_t)payload, ValueString), 0, cleanup, "json put failed");

   for (size_t i = 0; i < sizeof(compressions) / sizeof(compressions[0]); i++)
   {
      MCTF_ASSERT_INT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0, cleanup, "socketpair failed");

      pid = fork();
      MCTF_ASSERT(pid >= 0, cleanup, "fork failed");

      if (pid == 0)
      {
         char header[2];

         close(sv[0]);
         for (size_t n = 0; n < sizeof(header); n++)
         {
            if (read(sv[1], &header[n], 1) != 1)
            {
               _exit(1);
            }
         }
         _exit(0);
      }

      close(sv[1]);
      sv[1] = -1;

      ret = pgagroal_management_write_json(NULL, sv[0], compressions[i], MANAGEMENT_ENCRYPTION_NONE, j);

      close(sv[0]);
      sv[0] = -1;
      MCTF_ASSERT_INT_EQ(waitpid(pid, &status, 0), pid, cleanup, "waitpid failed");
      MCTF_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0, cleanup, "peer did not read the header bytes");

      MCTF_ASSERT_INT_EQ(ret, 1, cleanup, "write to a closed peer must fail");
   }

cleanup:
   if (sv[0] >= 0)
   {
      close(sv[0]);
   }
   if (sv[1] >= 0)
   {
      close(sv[1]);
   }
   pgagroal_json_destroy(j);
   free(payload);
   signal(SIGPIPE, old_handler);
   MCTF_FINISH();
}
