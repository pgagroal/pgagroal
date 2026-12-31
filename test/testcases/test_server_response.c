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
#include <health.h>
#include <server.h>
#include <shmem.h>
#include <utils.h>
#include <mctf.h>

#include <arpa/inet.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * Tests for #1016: query_system_identifier() and server_probe() walk the
 * backend's response with the length field read off the wire. A fake
 * backend accepts one connection, does a trust login and answers the query
 * with the given bytes.
 *
 * #1194: pgagroal_server_query_execute() does the same walk over the
 * messages that come before ReadyForQuery, so the startup_* tests send
 * their own reply to the startup message instead.
 */

static struct main_configuration* saved = NULL;

static int
add_message(char* buffer, int offset, char kind, int length, const char* body, int body_size)
{
   pgagroal_write_byte(buffer + offset, kind);
   pgagroal_write_int32(buffer + offset + 1, length);
   memcpy(buffer + offset + 5, body, body_size);

   return offset + 5 + body_size;
}

static int
read_exact(int fd, char* buffer, int size)
{
   int done = 0;

   while (done < size)
   {
      ssize_t n = read(fd, buffer + done, size - done);

      if (n <= 0)
      {
         return 1;
      }
      done += n;
   }

   return 0;
}

static void
fake_backend(int listen_fd, const char* startup, int startup_size, const char* response, int size)
{
   /* AuthenticationOk, then ReadyForQuery */
   const char ready[] = {'R', 0, 0, 0, 8, 0, 0, 0, 0, 'Z', 0, 0, 0, 5, 'I'};
   char buffer[1024];
   int fd;
   int length;

   signal(SIGALRM, SIG_DFL);
   alarm(10);

   fd = accept(listen_fd, NULL, NULL);
   close(listen_fd);
   if (fd < 0)
   {
      _exit(1);
   }

   /* StartupMessage: int32 length, then the rest */
   if (read_exact(fd, buffer, 4))
   {
      _exit(1);
   }
   length = pgagroal_read_int32(buffer);
   if (length < 4 || length - 4 > (int)sizeof(buffer) || read_exact(fd, buffer, length - 4))
   {
      _exit(1);
   }

   if (startup == NULL)
   {
      startup = ready;
      startup_size = sizeof(ready);
   }

   if (write(fd, startup, startup_size) != startup_size)
   {
      _exit(1);
   }

   /* No query is expected after a broken startup reply */
   if (response == NULL)
   {
      while (read(fd, buffer, sizeof(buffer)) > 0)
      {
      }
      close(fd);
      _exit(0);
   }

   /* Query: 'Q' | int32 length | text */
   if (read_exact(fd, buffer, 5))
   {
      _exit(1);
   }
   length = pgagroal_read_int32(buffer + 1);
   if (buffer[0] != 'Q' || length < 4 || length - 4 > (int)sizeof(buffer) || read_exact(fd, buffer, length - 4))
   {
      _exit(1);
   }

   if (write(fd, response, size) != size)
   {
      _exit(1);
   }

   /* Wait for the client to close the connection */
   while (read(fd, buffer, sizeof(buffer)) > 0)
   {
   }

   close(fd);
   _exit(0);
}

static int
start_fake_backend(const char* startup, int startup_size, const char* response, int size, pid_t* pid)
{
   struct main_configuration* config;
   struct sockaddr_in addr;
   socklen_t addr_len = sizeof(addr);
   int fd;

   config = (struct main_configuration*)shmem;

   *pid = -1;

   fd = socket(AF_INET, SOCK_STREAM, 0);
   if (fd < 0)
   {
      return 1;
   }

   memset(&addr, 0, sizeof(addr));
   addr.sin_family = AF_INET;
   addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
   addr.sin_port = 0;

   if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) || listen(fd, 1) ||
       getsockname(fd, (struct sockaddr*)&addr, &addr_len))
   {
      close(fd);
      return 1;
   }

   *pid = fork();
   if (*pid == 0)
   {
      fake_backend(fd, startup, startup_size, response, size);
   }

   close(fd);

   if (*pid < 0)
   {
      return 1;
   }

   saved = malloc(sizeof(struct main_configuration));
   if (saved == NULL)
   {
      return 1;
   }
   memcpy(saved, config, sizeof(struct main_configuration));

   config->number_of_servers = 1;
   pgagroal_snprintf(config->servers[0].host, sizeof(config->servers[0].host), "127.0.0.1");
   config->servers[0].port = ntohs(addr.sin_port);
   config->servers[0].valid = true;
   config->servers[0].failures = 0;
   memset(config->servers[0].system_identifier, 0, sizeof(config->servers[0].system_identifier));
   atomic_store(&config->servers[0].auth_type, HEALTH_CHECK_AUTH_UNKNOWN);

   pgagroal_snprintf(config->health_check_user, sizeof(config->health_check_user), "pgagroal");
   config->health_check_timeout = PGAGROAL_TIME_SEC(2);
   config->health_check_period = PGAGROAL_TIME_SEC(1);
   config->startup_validation = STARTUP_VALIDATION_TRY;
   config->update_process_title = UPDATE_PROCESS_TITLE_NEVER;

   return 0;
}

/* Returns the fake backend's exit code, which is 0 once it has sent the
   response and seen the client close the connection */
static int
stop_fake_backend(pid_t pid)
{
   struct main_configuration* config;
   int status = 0;

   config = (struct main_configuration*)shmem;

   if (saved != NULL)
   {
      memcpy(config, saved, sizeof(struct main_configuration));
      free(saved);
      saved = NULL;
   }

   if (pid <= 0)
   {
      return 1;
   }

   for (int i = 0; i < 50; i++)
   {
      if (waitpid(pid, &status, WNOHANG) == pid)
      {
         return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
      }
      usleep(100000);
   }

   kill(pid, SIGKILL);
   waitpid(pid, NULL, 0);

   return 1;
}

/* Runs pgagroal_check_server_identifiers() in a child, so a hang or a crash
   fails the test instead of the runner. Returns 0 if it finished in time. */
static int
check_identifiers(void)
{
   pid_t pid;
   int status = 0;

   pid = fork();
   if (pid < 0)
   {
      return 1;
   }
   else if (pid == 0)
   {
      signal(SIGALRM, SIG_DFL);
      pgagroal_check_server_identifiers(false);
      _exit(0);
   }

   for (int i = 0; i < 50; i++)
   {
      if (waitpid(pid, &status, WNOHANG) == pid)
      {
         return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
      }
      usleep(100000);
   }

   kill(pid, SIGKILL);
   waitpid(pid, NULL, 0);

   return 1;
}

/* Starts the health check worker and waits for it to record the given auth type */
static int
probe_until(int auth_type)
{
   struct main_configuration* config;
   bool found = false;
   pid_t pid;

   config = (struct main_configuration*)shmem;

   config->health_check = true;
   config->keep_running = true;
   config->health_check_pid = 0;

   pgagroal_health_check(0, NULL);
   pid = config->health_check_pid;
   if (pid <= 0)
   {
      return 1;
   }

   for (int i = 0; i < 50 && !found; i++)
   {
      found = atomic_load(&config->servers[0].auth_type) == auth_type;
      if (!found)
      {
         usleep(100000);
      }
   }

   kill(pid, SIGKILL);
   waitpid(pid, NULL, 0);
   config->health_check_pid = 0;

   return found ? 0 : 1;
}

/* A DataRow with system_identifier and server_version_num */
static int
identifier_response(char* buffer)
{
   char row[64];
   const char* id = "7300000000000000001";
   const char* version = "190000";
   int offset = 0;

   pgagroal_write_byte(row, 0);
   pgagroal_write_byte(row + 1, 2);
   pgagroal_write_int32(row + 2, strlen(id));
   memcpy(row + 6, id, strlen(id));
   pgagroal_write_int32(row + 6 + strlen(id), strlen(version));
   memcpy(row + 10 + strlen(id), version, strlen(version));

   offset = add_message(buffer, offset, 'D', 4 + 10 + strlen(id) + strlen(version), row, 10 + strlen(id) + strlen(version));
   offset = add_message(buffer, offset, 'C', 4 + 9, "SELECT 1", 9);
   offset = add_message(buffer, offset, 'Z', 5, "I", 1);

   return offset;
}

/* Returns 0 if the identifier check finished and the fake backend sent the
   whole response. The identifier that was stored is copied out. */
static int
run_identifier_case(const char* response, int size, char* identifier, size_t id_size)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   int ret;
   pid_t pid = -1;

   if (start_fake_backend(NULL, 0, response, size, &pid))
   {
      stop_fake_backend(pid);
      return 1;
   }

   ret = check_identifiers();
   pgagroal_snprintf(identifier, id_size, "%s", config->servers[0].system_identifier);

   if (stop_fake_backend(pid))
   {
      return 1;
   }

   return ret;
}

MCTF_TEST(test_server_response_identifier)
{
   char buffer[128];
   char identifier[64] = {0};
   int size;

   size = identifier_response(buffer);

   MCTF_ASSERT_INT_EQ(run_identifier_case(buffer, size, identifier, sizeof(identifier)), 0, cleanup,
                      "a valid response should be parsed");
   MCTF_ASSERT_STR_EQ(identifier, "7300000000000000001", cleanup,
                      "system_identifier should be read from the DataRow");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_server_response_identifier_negative_length)
{
   char buffer[16];
   char identifier[64] = {0};
   int size;

   /* RowDescription with a length of -1 */
   size = add_message(buffer, 0, 'T', -1, "", 0);

   MCTF_ASSERT_INT_EQ(run_identifier_case(buffer, size, identifier, sizeof(identifier)), 0, cleanup,
                      "a length of -1 must be rejected without hanging");
   MCTF_ASSERT_STR_EQ(identifier, "", cleanup, "no system_identifier should be stored");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_server_response_identifier_overflow_length)
{
   char buffer[16];
   char identifier[64] = {0};
   int size;

   /* RowDescription with a length of INT_MAX */
   size = add_message(buffer, 0, 'T', INT_MAX, "", 0);

   MCTF_ASSERT_INT_EQ(run_identifier_case(buffer, size, identifier, sizeof(identifier)), 0, cleanup,
                      "a length of INT_MAX must be rejected without overflowing");
   MCTF_ASSERT_STR_EQ(identifier, "", cleanup, "no system_identifier should be stored");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_server_response_identifier_short_column)
{
   char buffer[64];
   char row[10];
   char identifier[64] = {0};
   int size;

   /* DataRow with one column that claims 40 bytes but carries 4 */
   pgagroal_write_byte(row, 0);
   pgagroal_write_byte(row + 1, 1);
   pgagroal_write_int32(row + 2, 40);
   memcpy(row + 6, "AAAA", 4);

   size = add_message(buffer, 0, 'D', 4 + sizeof(row), row, sizeof(row));
   size = add_message(buffer, size, 'Z', 5, "I", 1);

   MCTF_ASSERT_INT_EQ(run_identifier_case(buffer, size, identifier, sizeof(identifier)), 0, cleanup,
                      "a column longer than the DataRow must be rejected");
   MCTF_ASSERT_STR_EQ(identifier, "", cleanup, "no system_identifier should be stored");

cleanup:
   MCTF_FINISH();
}

static int
run_probe_case(const char* response, int size, int auth_type)
{
   int ret;
   pid_t pid = -1;

   if (start_fake_backend(NULL, 0, response, size, &pid))
   {
      stop_fake_backend(pid);
      return 1;
   }

   ret = probe_until(auth_type);

   if (stop_fake_backend(pid))
   {
      return 1;
   }

   return ret;
}

MCTF_TEST(test_server_response_probe)
{
   char buffer[32];
   int size;

   size = add_message(buffer, 0, 'C', 4 + 9, "SELECT 1", 9);
   size = add_message(buffer, size, 'Z', 5, "I", 1);

   MCTF_ASSERT_INT_EQ(run_probe_case(buffer, size, HEALTH_CHECK_AUTH_TRUST), 0, cleanup,
                      "a valid response should be accepted by the health check");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_server_response_probe_negative_length)
{
   char buffer[16];
   int size;

   /* CommandComplete with a length of -1 */
   size = add_message(buffer, 0, 'C', -1, "", 0);

   MCTF_ASSERT_INT_EQ(run_probe_case(buffer, size, HEALTH_CHECK_AUTH_ERROR), 0, cleanup,
                      "a length of -1 must be rejected without hanging");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_server_response_probe_overflow_length)
{
   char buffer[16];
   int size;

   /* CommandComplete with a length of INT_MAX */
   size = add_message(buffer, 0, 'C', INT_MAX, "", 0);

   MCTF_ASSERT_INT_EQ(run_probe_case(buffer, size, HEALTH_CHECK_AUTH_ERROR), 0, cleanup,
                      "a length of INT_MAX must be rejected without overflowing");

cleanup:
   MCTF_FINISH();
}

/* Returns 0 if the identifier check finished in time after the given reply
   to the startup message, and the fake backend saw the connection closed */
static int
run_startup_case(const char* startup, int startup_size)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   int ret;
   pid_t pid = -1;

   if (start_fake_backend(startup, startup_size, NULL, 0, &pid))
   {
      stop_fake_backend(pid);
      return 1;
   }

   ret = check_identifiers();
   if (config->servers[0].system_identifier[0] != '\0')
   {
      ret = 1;
   }

   if (stop_fake_backend(pid))
   {
      return 1;
   }

   return ret;
}

MCTF_TEST(test_server_response_startup_negative_length)
{
   char buffer[32];
   int size;

   /* AuthenticationOk, then a ParameterStatus with a length of -1 */
   size = add_message(buffer, 0, 'R', 8, "\0\0\0\0", 4);
   size = add_message(buffer, size, 'S', -1, "", 0);

   MCTF_ASSERT_INT_EQ(run_startup_case(buffer, size), 0, cleanup,
                      "a length of -1 before ReadyForQuery must be rejected without hanging");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_server_response_startup_overflow_length)
{
   char buffer[32];
   int size;

   /* AuthenticationOk, then a ParameterStatus with a length of INT_MAX */
   size = add_message(buffer, 0, 'R', 8, "\0\0\0\0", 4);
   size = add_message(buffer, size, 'S', INT_MAX, "", 0);

   MCTF_ASSERT_INT_EQ(run_startup_case(buffer, size), 0, cleanup,
                      "a length of INT_MAX before ReadyForQuery must be rejected without overflowing");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_server_response_startup_short_auth)
{
   char buffer[8];
   int size;

   /* An authentication message without the auth type */
   size = add_message(buffer, 0, 'R', 4, "", 0);

   MCTF_ASSERT_INT_EQ(run_startup_case(buffer, size), 0, cleanup,
                      "an authentication message without the auth type must be rejected");

cleanup:
   MCTF_FINISH();
}
