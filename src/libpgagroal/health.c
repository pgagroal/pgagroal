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

/* pgagroal */
#include <pgagroal.h>
#include <health.h>
#include <logging.h>
#include <network.h>
#include <server.h>
#include <shmem.h>
#include <utils.h>
#include <message.h>

/* system */
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/wait.h>

/* The last connection limits mismatch logged for a server, so it is only logged again if it changes */
struct connection_limits_state
{
   bool warned;
   int pool_max;
   int limits_total;
   int server_max;
   int server_reserved;
};

static void health_check_loop(void);
static int server_probe(int server_idx, bool* up, int* auth_type);
static void check_connection_limits(int server_idx, struct connection_limits_state* state);

/**
 * Entry point for the health check worker
 */
void
pgagroal_health_check(int argc, char** argv)
{
   pid_t pid;
   struct main_configuration* config;

   config = (struct main_configuration*)shmem;

   for (int i = 0; i < 100; i++)
   {
      pid = fork();
      if (pid != -1)
      {
         break;
      }
      SLEEP(10000000L);
   }

   if (pid == -1)
   {
      pgagroal_log_error("Unable to fork health check process");
      return;
   }
   else if (pid == 0)
   {
      pgagroal_start_logging();

      /* Restore default signal handlers so we can be terminated by main process */
      signal(SIGTERM, SIG_DFL);
      signal(SIGINT, SIG_DFL);
      signal(SIGQUIT, SIG_DFL);

      pgagroal_set_proc_title(argc, argv, "health check worker", NULL);
      health_check_loop();
      exit(0);
   }
   else
   {
      config->health_check_pid = pid;
   }
}

/**
 * Stops the health check worker
 */
void
pgagroal_health_check_stop(void)
{
   struct main_configuration* config;

   config = (struct main_configuration*)shmem;

   if (config->health_check_pid != 0)
   {
      pgagroal_kill_pid(config->health_check_pid, SIGTERM);

      /* Wait up to 2s for exit - the worker checks its flags every 1s via sleep(1) */
      for (int i = 0; i < 10; i++)
      {
         if (pgagroal_kill_pid(config->health_check_pid, 0))
         {
            break;
         }
         SLEEP(200000000L);
      }

      waitpid(config->health_check_pid, NULL, WNOHANG);
      config->health_check_pid = 0;
   }
}

/**
 * Main loop for the health check worker
 */
static void
health_check_loop(void)
{
   struct main_configuration* config;
   pgagroal_time_t period;
   bool up;
   int status;
   int previous_state[NUMBER_OF_SERVERS];
   struct connection_limits_state limits_state[NUMBER_OF_SERVERS];
   int32_t t;

   config = (struct main_configuration*)shmem;

   period = config->health_check_period;

   pgagroal_log_info("Health check started");

   for (int i = 0; i < NUMBER_OF_SERVERS; i++)
   {
      previous_state[i] = -2; /* Initial value representing 'never checked' */
   }

   memset(limits_state, 0, sizeof(limits_state));

   while (config->keep_running && config->health_check)
   {
      /* Sleep for the configured period, but check flags every second */
      period = config->health_check_period;
      t = pgagroal_time_convert(period, FORMAT_TIME_S);
      for (int32_t i = 0; i < t && config->keep_running && config->health_check; i++)
      {
         sleep(1);
      }

      if (!config->keep_running || !config->health_check)
      {
         break;
      }

      pgagroal_log_debug("Health check run");

      FOREACH_VALID_SERVER
      {
         int auth = HEALTH_CHECK_AUTH_UNKNOWN;
         up = false;
         status = server_probe(i, &up, &auth);

         /* status != 0 means connection or protocol error, but we treat it as 'not up' for retries */
         if (status != 0)
         {
            up = false;
            atomic_store(&config->servers[i].auth_type, HEALTH_CHECK_AUTH_ERROR);
         }
         else
         {
            atomic_store(&config->servers[i].auth_type, auth);
         }

         if (up)
         {
            config->servers[i].failures = 0;
            if (previous_state[i] != SERVER_HEALTH_UP)
            {
               pgagroal_log_info("Health: Server %d is UP", i);
               previous_state[i] = SERVER_HEALTH_UP;
            }
            atomic_store(&config->servers[i].health_state, SERVER_HEALTH_UP);

            check_connection_limits(i, &limits_state[i]);
         }
         else
         {
            config->servers[i].failures++;
            if (config->servers[i].failures >= HEALTH_CHECK_MAX_RETRIES)
            {
               if (previous_state[i] != SERVER_HEALTH_DOWN)
               {
                  pgagroal_log_warn("Health: Server %d is DOWN", i);
                  previous_state[i] = SERVER_HEALTH_DOWN;
               }
               atomic_store(&config->servers[i].health_state, SERVER_HEALTH_DOWN);
            }
         }

         int current_state = atomic_load(&config->servers[i].state);
         if (current_state == SERVER_PRIMARY || current_state == SERVER_NOTINIT_PRIMARY)
         {
            atomic_store(&config->servers[i].streaming_state, SERVER_STREAMING_PRIMARY);
         }
         else if (up)
         {
            char rep_status[64] = {0};
            char slot_name[64] = {0};
            char sender_host[MISC_LENGTH] = {0};
            char sender_port[16] = {0};

            int wal_result = pgagroal_server_get_wal_receiver_status(i,
                                                                     rep_status, sizeof(rep_status),
                                                                     slot_name, sizeof(slot_name),
                                                                     sender_host, sizeof(sender_host),
                                                                     sender_port, sizeof(sender_port));
            bool is_streaming = pgagroal_strcmp(rep_status, "streaming");

            if (wal_result == 0)
            {
               if (is_streaming)
               {
                  atomic_store(&config->servers[i].streaming_state, SERVER_STREAMING_YES);
               }
               else
               {
                  atomic_store(&config->servers[i].streaming_state, SERVER_STREAMING_NO);
               }
            }
            else
            {
               pgagroal_log_debug("server %d failed to receive wal_result, setting streaming state to NO", i);
               atomic_store(&config->servers[i].streaming_state, SERVER_STREAMING_NO);
            }
         }
         else
         {
            pgagroal_log_debug("server %d not up defaulting streaming state to No", i);
            atomic_store(&config->servers[i].streaming_state, SERVER_STREAMING_NO);
         }
      }
   }

   pgagroal_log_info("Health check stopped");
}

bool
pgagroal_health_connection_limits_fit(int pool_max, int limits_total, int server_max, int server_reserved)
{
   int available = server_max - server_reserved;

   return pool_max <= available && limits_total <= available;
}

/**
 * Warn when the pool does not fit in the connections the server accepts. The
 * warning is logged when the mismatch is first seen, and again only if one of
 * the values involved changes.
 */
static void
check_connection_limits(int server_idx, struct connection_limits_state* state)
{
   struct main_configuration* config;
   int server_max = 0;
   int server_reserved = 0;
   int limits_total = 0;
   int pool_max;

   config = (struct main_configuration*)shmem;

   if (pgagroal_server_get_connection_limits(server_idx, &server_max, &server_reserved))
   {
      return;
   }

   pool_max = config->max_connections;
   for (int i = 0; i < config->number_of_limits; i++)
   {
      limits_total += config->limits[i].max_size;
   }

   if (pgagroal_health_connection_limits_fit(pool_max, limits_total, server_max, server_reserved))
   {
      if (state->warned)
      {
         pgagroal_log_info("Health: Server %d (%s) now accepts the configured pgagroal connections", server_idx, config->servers[server_idx].name);
         state->warned = false;
      }
      return;
   }

   if (state->warned &&
       state->pool_max == pool_max && state->limits_total == limits_total &&
       state->server_max == server_max && state->server_reserved == server_reserved)
   {
      return;
   }

   state->warned = true;
   state->pool_max = pool_max;
   state->limits_total = limits_total;
   state->server_max = server_max;
   state->server_reserved = server_reserved;

   if (pool_max > server_max - server_reserved)
   {
      pgagroal_log_warn("Health: Server %d (%s) accepts %d connections (max_connections %d - %d reserved by superuser_reserved_connections and reserved_connections), but max_connections in pgagroal.conf is %d. "
                        "Lower max_connections in pgagroal.conf or raise max_connections in PostgreSQL",
                        server_idx, config->servers[server_idx].name,
                        server_max - server_reserved, server_max, server_reserved, pool_max);
   }

   if (limits_total > server_max - server_reserved)
   {
      pgagroal_log_warn("Health: Server %d (%s) accepts %d connections (max_connections %d - %d reserved by superuser_reserved_connections and reserved_connections), but the max_size values in the limit configuration add up to %d. "
                        "Lower max_size in the limit configuration or raise max_connections in PostgreSQL",
                        server_idx, config->servers[server_idx].name,
                        server_max - server_reserved, server_max, server_reserved, limits_total);
   }
}

static int
server_probe(int server_idx, bool* up, int* auth_type)
{
   struct main_configuration* config;
   int fd = -1;
   struct message* msg = NULL;
   int status;
   bool query_success = false;
   bool query_ready = false;
   int offset_q;
   char type_q;
   int len_q;

   config = (struct main_configuration*)shmem;

   *up = false;
   *auth_type = HEALTH_CHECK_AUTH_UNKNOWN;

   pgagroal_log_debug("Health: Probing server %d (%s:%d) as user %s",
                      server_idx, config->servers[server_idx].host,
                      config->servers[server_idx].port, config->health_check_user);

   if (pgagroal_server_query_execute(server_idx,
                                     config->health_check_user,
                                     config->health_check_user,
                                     "SELECT 1",
                                     MAX(1, (int)pgagroal_time_convert(config->health_check_timeout, FORMAT_TIME_S)),
                                     auth_type, &fd) != 0)
   {
      pgagroal_log_debug("Health: Failed to connect to server %d", server_idx);
      return 1;
   }

   /* Wait for query response */
   while (true)
   {
      status = pgagroal_read_timeout_message(NULL, fd,
                                             MAX(1, (int)pgagroal_time_convert(config->health_check_timeout, FORMAT_TIME_S)),
                                             &msg);
      if (status != MESSAGE_STATUS_OK || msg == NULL)
      {
         pgagroal_log_debug("Health: Failed to read query response (status %d)", status);
         goto error;
      }

      offset_q = 0;
      while (offset_q + 5 <= msg->length)
      {
         type_q = pgagroal_read_byte(msg->data + offset_q);
         len_q = pgagroal_read_int32(msg->data + offset_q + 1);

         /* The length covers itself, so anything below 4 is malformed. It is
          * also what advances offset_q, so a non-positive value would loop.
          * Compared by subtraction: offset_q + 1 + len_q would overflow for a
          * large len_q, and signed overflow is undefined. */
         if (len_q < 4 || len_q > msg->length - offset_q - 1)
         {
            pgagroal_log_debug("Health: invalid message length %d", len_q);
            goto error;
         }

         if (type_q == 'T' || type_q == 'C' || type_q == 'D')
         {
            query_success = true;
         }
         else if (type_q == 'E')
         {
            query_success = false;
         }
         else if (type_q == 'Z')
         {
            query_ready = true;
            break;
         }

         offset_q += 1 + len_q;
      }

      pgagroal_clear_message(msg);
      msg = NULL;

      if (query_ready)
      {
         break;
      }
   }

   (void)pgagroal_write_terminate(NULL, fd);

   pgagroal_disconnect(fd);

   *up = query_success;
   return 0;

error:
   if (msg != NULL)
   {
      pgagroal_clear_message(msg);
   }
   if (fd != -1)
   {
      pgagroal_disconnect(fd);
   }
   return 1;
}
