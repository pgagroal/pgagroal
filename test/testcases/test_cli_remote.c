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
 */

#include <pgagroal.h>
#include <utils.h>
#include <mctf.h>

#include <stdlib.h>

/* Run pgagroal-cli from the harness's bin directory against a remote endpoint */
static int
run_remote_cli(char* args)
{
   char* bin_dir = getenv("PGAGROAL_TEST_BIN");
   char* cmd = NULL;
   int ret;

   if (bin_dir != NULL)
   {
      cmd = pgagroal_append(cmd, bin_dir);
      cmd = pgagroal_append_char(cmd, '/');
   }
   cmd = pgagroal_append(cmd, "pgagroal-cli ");
   cmd = pgagroal_append(cmd, args);
   cmd = pgagroal_append(cmd, " < /dev/null > /dev/null 2>&1");

   ret = system(cmd);
   free(cmd);

   return ret;
}

/*
 * pgagroal-cli must exit non-zero when a remote connection fails before any
 * command runs, so scripts can tell the command did not happen.
 */
MCTF_TEST(test_pgagroal_cli_remote_connection_failure_exit_code)
{
   int rc = 0;

   /* The binary must be found, or the checks below pass for the wrong reason */
   rc = run_remote_cli("--version");
   MCTF_ASSERT(rc == 0, cleanup, "pgagroal-cli --version failed; is PGAGROAL_TEST_BIN set?");

   /* Port 1 is rejected before connecting */
   rc = run_remote_cli("-h 127.0.0.1 -p 1 -U nobody flush");
   MCTF_ASSERT(rc != 0, cleanup, "pgagroal-cli returned 0 for a port that is not allowed");

   /* Nothing listens on port 65000 */
   rc = run_remote_cli("-h 127.0.0.1 -p 65000 -U nobody flush");
   MCTF_ASSERT(rc != 0, cleanup, "pgagroal-cli returned 0 when the host could not be reached");

cleanup:
   MCTF_FINISH();
}
