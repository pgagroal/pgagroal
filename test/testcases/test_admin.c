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

#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>

static int
user_add(char* bin, char* path, char* user)
{
   char command[MAX_PATH * 3];
   int status;

   pgagroal_snprintf(command, sizeof(command), "%s/pgagroal-admin -f %s -U %s -P secret user add > /dev/null 2>&1", bin, path, user);
   status = system(command);

   return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int
count_lines(char* path)
{
   FILE* file = NULL;
   char line[MISC_LENGTH];
   int lines = 0;

   file = fopen(path, "r");
   if (file == NULL)
   {
      return -1;
   }

   while (fgets(line, sizeof(line), file))
   {
      lines++;
   }

   fclose(file);

   return lines;
}

MCTF_TEST(test_admin_user_add_limit)
{
   char* bin = getenv("PGAGROAL_TEST_BIN");
   char* base = getenv("PGAGROAL_TEST_BASE_DIR");
   char path[MAX_PATH];
   FILE* file = NULL;

   if (bin == NULL || base == NULL)
   {
      MCTF_SKIP("PGAGROAL_TEST_BIN or PGAGROAL_TEST_BASE_DIR not set");
   }

   pgagroal_snprintf(path, sizeof(path), "%s/users_limit.conf", base);

   file = fopen(path, "w");
   MCTF_ASSERT_PTR_NONNULL(file, cleanup, "cannot create %s", path);
   for (int i = 0; i < NUMBER_OF_USERS - 1; i++)
   {
      fprintf(file, "user%d:password\n", i);
   }
   fclose(file);
   file = NULL;

   MCTF_ASSERT_INT_EQ(user_add(bin, path, "last"), 0, cleanup, "user add refused user %d", NUMBER_OF_USERS);
   MCTF_ASSERT_INT_EQ(count_lines(path), NUMBER_OF_USERS, cleanup, "expected %d users", NUMBER_OF_USERS);

   MCTF_ASSERT(user_add(bin, path, "extra") != 0, cleanup, "user add accepted more than %d users", NUMBER_OF_USERS);
   MCTF_ASSERT_INT_EQ(count_lines(path), NUMBER_OF_USERS, cleanup, "users file grew past %d users", NUMBER_OF_USERS);

cleanup:
   if (file != NULL)
   {
      fclose(file);
   }
   remove(path);
   MCTF_FINISH();
}
