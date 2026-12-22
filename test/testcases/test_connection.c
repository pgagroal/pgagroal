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
#include <server.h>
#include <shmem.h>
#include <utils.h>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

static int listen_unix_socket(const char* path);
static void* mock_server(void* arg);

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

MCTF_TEST(test_connect_unix_socket_paths)
{
   /* A server socket is named after the port of the server, while the sockets
    * of pgagroal itself are named after the port of pgagroal. */
   char directory[] = "/tmp/pgagroal_uds_XXXXXX";
   char server_path[MISC_LENGTH] = {0};
   char own_path[MISC_LENGTH] = {0};
   char* created = NULL;
   int server_listen = -1;
   int own_listen = -1;
   int fd = -1;
   void* saved_shmem = shmem;
   struct main_configuration* config = NULL;

   config = calloc(1, sizeof(struct main_configuration));
   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "failed to allocate the configuration");
   config->common.port = 2345;
   shmem = config;

   created = mkdtemp(directory);
   MCTF_ASSERT_PTR_NONNULL(created, cleanup, "failed to create the socket directory");
   snprintf(server_path, sizeof(server_path), "%s/.s.PGSQL.5432", directory);
   snprintf(own_path, sizeof(own_path), "%s/%s.2345", directory, MAIN_UDS);

   server_listen = listen_unix_socket(server_path);
   MCTF_ASSERT(server_listen >= 0, cleanup, "failed to listen on the server socket");
   MCTF_ASSERT_INT_EQ(pgagroal_connect_server_unix_socket(directory, 5432, &fd), 0, cleanup,
                      "the server socket must be reached at .s.PGSQL.5432");
   close(fd);
   fd = -1;

   own_listen = listen_unix_socket(own_path);
   MCTF_ASSERT(own_listen >= 0, cleanup, "failed to listen on the pgagroal socket");
   MCTF_ASSERT_INT_EQ(pgagroal_connect_unix_socket(directory, MAIN_UDS, &fd), 0, cleanup,
                      "the pgagroal socket must be reached with the pgagroal port appended");
   close(fd);
   fd = -2;

   MCTF_ASSERT(pgagroal_connect_server_unix_socket(directory, 5433, &fd) != 0, cleanup,
               "connecting to a missing server socket must fail");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must be reset to -1 on failure");

cleanup:
   shmem = saved_shmem;
   if (fd >= 0)
   {
      close(fd);
   }
   if (server_listen >= 0)
   {
      close(server_listen);
      unlink(server_path);
   }
   if (own_listen >= 0)
   {
      close(own_listen);
      unlink(own_path);
   }
   if (created != NULL)
   {
      rmdir(directory);
   }
   free(config);
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_connect_server_unix_socket_path_too_long)
{
   /* .s.PGSQL.5432 is the longest path that fits here, and .s.PGSQL.54321
    * would end up there if it was cut. */
   char parent[] = "/tmp/pgagroal_uds_XXXXXX";
   char directory[MISC_LENGTH] = {0};
   char path[2 * MISC_LENGTH] = {0};
   char* created = NULL;
   size_t length = 0;
   int listen_fd = -1;
   int fd = -1;
   struct sockaddr_un addr;

   created = mkdtemp(parent);
   MCTF_ASSERT_PTR_NONNULL(created, cleanup, "failed to create the parent directory");
   length = sizeof(addr.sun_path) - 1 - strlen("/.s.PGSQL.5432");
   memset(directory, 'a', length);
   memcpy(directory, parent, strlen(parent));
   directory[strlen(parent)] = '/';
   MCTF_ASSERT_INT_EQ(mkdir(directory, 0700), 0, cleanup, "failed to create the socket directory");
   snprintf(path, sizeof(path), "%s/.s.PGSQL.5432", directory);

   listen_fd = listen_unix_socket(path);
   MCTF_ASSERT(listen_fd >= 0, cleanup, "failed to listen on the longest path");

   MCTF_ASSERT_INT_EQ(pgagroal_connect_server_unix_socket(directory, 5432, &fd), 0, cleanup,
                      "the longest server socket path must be reached");
   close(fd);
   fd = -2;

   MCTF_ASSERT(pgagroal_connect_server_unix_socket(directory, 54321, &fd) != 0, cleanup,
               "a server socket path that is too long must be refused");
   MCTF_ASSERT_INT_EQ(fd, -1, cleanup, "fd must be -1 when the server socket path is too long");

cleanup:
   if (fd >= 0)
   {
      close(fd);
   }
   if (listen_fd >= 0)
   {
      close(listen_fd);
      unlink(path);
   }
   if (created != NULL)
   {
      rmdir(directory);
      rmdir(parent);
   }
   MCTF_FINISH();
}

/* The health check and the startup validation use this to query a server */
MCTF_TEST(test_server_query_execute_unix_socket)
{
   char directory[] = "/tmp/pgagroal_uds_XXXXXX";
   char path[MISC_LENGTH] = {0};
   char* created = NULL;
   int listen_fd = -1;
   int fd = -1;
   int auth_type = HEALTH_CHECK_AUTH_UNKNOWN;
   bool started = false;
   pthread_t thread;
   void* saved_shmem = shmem;
   struct main_configuration* config = NULL;

   config = calloc(1, sizeof(struct main_configuration));
   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "failed to allocate the configuration");

   created = mkdtemp(directory);
   MCTF_ASSERT_PTR_NONNULL(created, cleanup, "failed to create the socket directory");
   snprintf(path, sizeof(path), "%s/.s.PGSQL.5432", directory);
   snprintf(config->servers[0].host, sizeof(config->servers[0].host), "%s", directory);
   config->servers[0].port = 5432;
   config->number_of_servers = 1;
   shmem = config;

   listen_fd = listen_unix_socket(path);
   MCTF_ASSERT(listen_fd >= 0, cleanup, "failed to listen on the server socket");
   started = pthread_create(&thread, NULL, mock_server, &listen_fd) == 0;
   MCTF_ASSERT(started, cleanup, "failed to start the server");

   MCTF_ASSERT_INT_EQ(pgagroal_server_query_execute(0, "user", "database", "SELECT 1", 2, &auth_type, &fd), 0, cleanup,
                      "the query must be sent through the server socket");
   MCTF_ASSERT_INT_EQ(auth_type, HEALTH_CHECK_AUTH_TRUST, cleanup, "the server must have answered");

cleanup:
   shmem = saved_shmem;
   if (started)
   {
      pthread_join(thread, NULL);
   }
   if (fd >= 0)
   {
      close(fd);
   }
   if (listen_fd >= 0)
   {
      close(listen_fd);
      unlink(path);
   }
   if (created != NULL)
   {
      rmdir(directory);
   }
   free(config);
   MCTF_FINISH();
}

static int
listen_unix_socket(const char* path)
{
   int fd = -1;
   int length;
   struct sockaddr_un addr;

   memset(&addr, 0, sizeof(addr));
   addr.sun_family = AF_UNIX;
   length = pgagroal_snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
   if (length < 0 || (size_t)length >= sizeof(addr.sun_path))
   {
      return -1;
   }

   fd = socket(AF_UNIX, SOCK_STREAM, 0);
   if (fd < 0)
   {
      return -1;
   }

   if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0 || listen(fd, 4) != 0)
   {
      close(fd);
      return -1;
   }

   return fd;
}

static void*
mock_server(void* arg)
{
   /* AuthenticationOk and ReadyForQuery */
   const char reply[] = {'R', 0, 0, 0, 8, 0, 0, 0, 0, 'Z', 0, 0, 0, 5, 'I'};
   char buf[1024];
   int fd = -1;
   struct pollfd pfd = {.fd = *(int*)arg, .events = POLLIN};

   if (poll(&pfd, 1, 2000) == 1)
   {
      fd = accept(pfd.fd, NULL, NULL);
   }

   if (fd >= 0)
   {
      /* Answer the startup message, and wait for the query */
      if (recv(fd, buf, sizeof(buf), 0) > 0 && send(fd, reply, sizeof(reply), 0) == sizeof(reply))
      {
         (void)!recv(fd, buf, sizeof(buf), 0);
      }
      close(fd);
   }

   return NULL;
}
