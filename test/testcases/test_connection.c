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
 */

#include <pgagroal.h>
#include <tsclient.h>
#include <mctf.h>
#include <network.h>

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

// simple
MCTF_TEST(test_pgagroal_connection)
{
   int found = 0;
   found = !pgagroal_tsclient_execute_pgbench(user, database, true, 0, 0, 0);
   MCTF_ASSERT(found, cleanup, "success status not found");
cleanup:
   MCTF_FINISH();
}

// baseline
MCTF_TEST(test_pgagroal_connection_load)
{
   int found = 0;
   found = !pgagroal_tsclient_execute_pgbench(user, database, true, 6, 0, 1000);
   MCTF_ASSERT(found, cleanup, "success status not found");
cleanup:
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_bind_unix_socket_no_fd_leak_on_error)
{
   int fd = -1;
   int fd_before = -1;
   int fd_after = -1;
   void* saved_shmem = shmem;

   fd_before = open("/dev/null", O_RDONLY);
   MCTF_ASSERT(fd_before >= 0, cleanup, "failed to open /dev/null before");
   close(fd_before);

   MCTF_ASSERT(pgagroal_bind_unix_socket("/nonexistent_pgagroal_parent_dir_xyz/sockdir", "pgagroal", &fd) != 0,
               cleanup, "binding in nonexistent parent dir must fail");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must be reset to -1 on failure");

   fd_after = open("/dev/null", O_RDONLY);
   MCTF_ASSERT(fd_after >= 0, cleanup, "failed to open /dev/null after");
   close(fd_after);
   MCTF_ASSERT_INT_EQ(fd_after, fd_before, cleanup, "socket fd leaked on error");

   MCTF_ASSERT(pgagroal_bind_unix_socket("/tmp", "pgagroal", NULL) != 0,
               cleanup, "NULL fd pointer must fail");

   MCTF_ASSERT(pgagroal_bind_unix_socket("/tmp", NULL, &fd) != 0,
               cleanup, "NULL file pointer must fail");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must remain -1 on NULL file");

   shmem = NULL;
   MCTF_ASSERT(pgagroal_bind_unix_socket("/tmp", "pgagroal", &fd) != 0,
               cleanup, "NULL shmem/config must fail");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must remain -1 on NULL shmem");
   shmem = saved_shmem;

cleanup:
   shmem = saved_shmem;
   if (fd >= 0)
   {
      close(fd);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_bind_unix_socket_permissions)
{
   char dir_tmpl[] = "/tmp/pgagroal_sock_XXXXXX";
   char* dir = NULL;
   char path[256];
   char worker_uds[64];
   int main_fd = -1;
   int transfer_fd = -1;
   int worker_fd = -1;
   int pgsql_fd = -1;
   struct stat st;
   struct main_configuration* config = (struct main_configuration*)shmem;
   mode_t old_umask = umask(0);

   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "shmem config must not be NULL");

   dir = mkdtemp(dir_tmpl);
   MCTF_ASSERT_PTR_NONNULL(dir, cleanup, "mkdtemp failed");

   MCTF_ASSERT_INT_EQ(pgagroal_bind_unix_socket(dir, MAIN_UDS, &main_fd), 0, cleanup,
                      "bind MAIN_UDS failed");
   snprintf(path, sizeof(path), "%s/%s.%d", dir, MAIN_UDS, config->common.port);
   MCTF_ASSERT_INT_EQ(stat(path, &st), 0, cleanup, "stat MAIN_UDS failed");
   MCTF_ASSERT_INT_EQ((int)(st.st_mode & 0777), 0600, cleanup, "MAIN_UDS must have mode 0600");

   MCTF_ASSERT_INT_EQ(pgagroal_bind_unix_socket(dir, TRANSFER_UDS, &transfer_fd), 0, cleanup,
                      "bind TRANSFER_UDS failed");
   snprintf(path, sizeof(path), "%s/%s.%d", dir, TRANSFER_UDS, config->common.port);
   MCTF_ASSERT_INT_EQ(stat(path, &st), 0, cleanup, "stat TRANSFER_UDS failed");
   MCTF_ASSERT_INT_EQ((int)(st.st_mode & 0777), 0600, cleanup, "TRANSFER_UDS must have mode 0600");

   snprintf(worker_uds, sizeof(worker_uds), ".s.pgagroal.%d", (int)getpid());
   MCTF_ASSERT_INT_EQ(pgagroal_bind_unix_socket(dir, worker_uds, &worker_fd), 0, cleanup,
                      "bind worker UDS failed");
   snprintf(path, sizeof(path), "%s/%s.%d", dir, worker_uds, config->common.port);
   MCTF_ASSERT_INT_EQ(stat(path, &st), 0, cleanup, "stat worker UDS failed");
   MCTF_ASSERT_INT_EQ((int)(st.st_mode & 0777), 0600, cleanup, "worker UDS must have mode 0600");

   umask(S_IWGRP | S_IRWXO);
   MCTF_ASSERT_INT_EQ(pgagroal_bind_unix_socket(dir, PG_UDS, &pgsql_fd), 0, cleanup,
                      "bind PG_UDS failed");
   snprintf(path, sizeof(path), "%s/%s.%d", dir, PG_UDS, config->common.port);
   MCTF_ASSERT_INT_EQ(stat(path, &st), 0, cleanup, "stat PG_UDS failed");
   MCTF_ASSERT_INT_EQ((int)(st.st_mode & 0777), 0666, cleanup, "PG_UDS must remain open (0666)");

cleanup:
   umask(old_umask);
   if (main_fd >= 0)
   {
      close(main_fd);
      if (dir != NULL)
      {
         pgagroal_remove_unix_socket(dir, MAIN_UDS);
      }
   }
   if (transfer_fd >= 0)
   {
      close(transfer_fd);
      if (dir != NULL)
      {
         pgagroal_remove_unix_socket(dir, TRANSFER_UDS);
      }
   }
   if (worker_fd >= 0)
   {
      close(worker_fd);
      if (dir != NULL)
      {
         pgagroal_remove_unix_socket(dir, worker_uds);
      }
   }
   if (pgsql_fd >= 0)
   {
      close(pgsql_fd);
      if (dir != NULL)
      {
         pgagroal_remove_unix_socket(dir, PG_UDS);
      }
   }
   if (dir != NULL)
   {
      rmdir(dir);
   }
   MCTF_FINISH();
}
