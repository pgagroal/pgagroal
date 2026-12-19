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
#include <connection.h>
#include <ev.h>
#include <logging.h>
#include <message.h>
#include <network.h>
#include <pipeline.h>
#include <pool.h>
#include <prometheus.h>
#include <server.h>
#include <shmem.h>
#include <tracker.h>
#include <worker.h>
#include <utils.h>

/* system */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <openssl/rand.h>
#include <netinet/in.h>
#include <sys/types.h>
#include <sys/socket.h>

static int transaction_initialize(void*, void**, size_t*);
static void transaction_start(struct event_loop* loop, struct worker_io*);
static void transaction_client(struct io_watcher* watcher);
static void transaction_server(struct io_watcher* watcher);
static void transaction_stop(struct event_loop* loop, struct worker_io*);
static void transaction_destroy(void*, size_t);
static void transaction_periodic(void);

static void start_mgt(struct event_loop* loop);
static void shutdown_mgt(struct event_loop* loop);
static void accept_cb(struct io_watcher* watcher);
static void transaction_server_message(char kind, char* msg, int msglen, void* arg);

static int slot;
static int cancel_idx = -1;
static char username[MAX_USERNAME_LENGTH];
static char database[MAX_DATABASE_LENGTH];
static char appname[MAX_APPLICATION_NAME];
static bool in_tx;
static struct pgagroal_message_state client_message_state;
static struct pgagroal_message_state server_message_state;
static int unix_socket = -1;
static int deallocate;
static bool fatal;
static int fds[MAX_NUMBER_OF_CONNECTIONS];
static bool saw_x = false;
static struct io_watcher io_mgt;
static struct worker_io server_io;
static bool io_watcher_active = false;
static bool saw_rfq;
/* The server hasn't answered the last client message with ReadyForQuery yet */
static bool server_busy;
/* Kind of the last complete server message in the current chunk */
static char last_server_kind;

struct pipeline
transaction_pipeline(void)
{
   struct pipeline pipeline;

   pipeline.initialize = &transaction_initialize;
   pipeline.start = &transaction_start;
   pipeline.client = &transaction_client;
   pipeline.server = &transaction_server;
   pipeline.stop = &transaction_stop;
   pipeline.destroy = &transaction_destroy;
   pipeline.periodic = &transaction_periodic;

   return pipeline;
}

static void
cancel_table_lock(struct cancel_table* table)
{
   signed char isfree;

   for (;;)
   {
      isfree = STATE_FREE;
      if (atomic_compare_exchange_strong(&table->lock, &isfree, STATE_IN_USE))
      {
         return;
      }
      SLEEP(1000L);
   }
}

static void
cancel_table_unlock(struct cancel_table* table)
{
   atomic_store(&table->lock, STATE_FREE);
}

void
pgagroal_tx_cancel_set_idx(int idx)
{
   cancel_idx = idx;
}

void
pgagroal_tx_cancel_free_current(void)
{
   if (cancel_idx >= 0)
   {
      pgagroal_tx_cancel_free(cancel_idx);
      cancel_idx = -1;
   }
}

int
pgagroal_tx_cancel_alloc(int32_t* virtual_pid, int32_t* virtual_secret, int* idx)
{
   struct cancel_table* table = (struct cancel_table*)pipeline_shmem;
   int32_t secret = 0;

   if (table == NULL)
   {
      return 1;
   }

   if (RAND_bytes((unsigned char*)&secret, sizeof(secret)) != 1)
   {
      return 1;
   }
   if (secret == 0)
   {
      secret = 1;
   }

   cancel_table_lock(table);
   for (int i = 0; i < MAX_CANCEL_ENTRIES; i++)
   {
      if (!table->entries[i].active)
      {
         int32_t pid = table->next_pid++;
         if (pid <= 0)
         {
            pid = 1;
            table->next_pid = 2;
         }
         table->entries[i].active = true;
         table->entries[i].virtual_pid = pid;
         table->entries[i].virtual_secret = secret;
         table->entries[i].slot = -1;
         table->entries[i].generation = 0;
         cancel_table_unlock(table);

         *virtual_pid = pid;
         *virtual_secret = secret;
         *idx = i;
         return 0;
      }
   }
   cancel_table_unlock(table);

   pgagroal_log_warn("pgagroal: virtual cancel table full (%d entries)", MAX_CANCEL_ENTRIES);
   return 1;
}

void
pgagroal_tx_cancel_bind(int idx, int slot_id, long long generation)
{
   struct cancel_table* table = (struct cancel_table*)pipeline_shmem;

   if (table == NULL || idx < 0 || idx >= MAX_CANCEL_ENTRIES)
   {
      return;
   }

   cancel_table_lock(table);
   if (table->entries[idx].active)
   {
      table->entries[idx].slot = slot_id;
      table->entries[idx].generation = generation;
   }
   cancel_table_unlock(table);
}

void
pgagroal_tx_cancel_unbind(int idx)
{
   struct cancel_table* table = (struct cancel_table*)pipeline_shmem;

   if (table == NULL || idx < 0 || idx >= MAX_CANCEL_ENTRIES)
   {
      return;
   }

   cancel_table_lock(table);
   if (table->entries[idx].active)
   {
      table->entries[idx].slot = -1;
      table->entries[idx].generation = 0;
   }
   cancel_table_unlock(table);
}

void
pgagroal_tx_cancel_free(int idx)
{
   struct cancel_table* table = (struct cancel_table*)pipeline_shmem;

   if (table == NULL || idx < 0 || idx >= MAX_CANCEL_ENTRIES)
   {
      return;
   }

   cancel_table_lock(table);
   table->entries[idx].active = false;
   table->entries[idx].virtual_pid = 0;
   table->entries[idx].virtual_secret = 0;
   table->entries[idx].slot = -1;
   table->entries[idx].generation = 0;
   cancel_table_unlock(table);
}

int
pgagroal_tx_cancel_lookup(int32_t virtual_pid, int32_t virtual_secret,
                          int* slot_id, int32_t* backend_pid, int32_t* backend_secret,
                          signed char* server)
{
   struct cancel_table* table = (struct cancel_table*)pipeline_shmem;
   struct main_configuration* config = (struct main_configuration*)shmem;

   if (table == NULL || config == NULL)
   {
      return 1;
   }

   cancel_table_lock(table);
   for (int i = 0; i < MAX_CANCEL_ENTRIES; i++)
   {
      struct cancel_entry* e = &table->entries[i];
      if (e->active && e->virtual_pid == virtual_pid && e->virtual_secret == virtual_secret)
      {
         int s = e->slot;
         long long g = e->generation;
         if (s >= 0 && atomic_load(&config->states[s]) == STATE_IN_USE && atomic_load(&config->connections[s].generation) == g)
         {
            *slot_id = s;
            *backend_pid = config->connections[s].backend_pid;
            *backend_secret = config->connections[s].backend_secret;
            *server = config->connections[s].server;
            cancel_table_unlock(table);
            return 0;
         }
         break;
      }
   }
   cancel_table_unlock(table);
   return 1;
}

static int
transaction_initialize(void* shmem_ptr, void** tx_pipeline_shmem, size_t* tx_pipeline_shmem_size)
{
   void* tx_shmem = NULL;
   size_t tx_shmem_size = sizeof(struct cancel_table);
   struct cancel_table* table = NULL;
   struct main_configuration* config = (struct main_configuration*)shmem_ptr;

   *tx_pipeline_shmem = NULL;
   *tx_pipeline_shmem_size = 0;

   if (pgagroal_create_shared_memory(tx_shmem_size, config->common.hugepage, &tx_shmem))
   {
      return 1;
   }

   memset(tx_shmem, 0, tx_shmem_size);
   table = (struct cancel_table*)tx_shmem;
   atomic_init(&table->lock, STATE_FREE);
   table->next_pid = 1;

   *tx_pipeline_shmem = tx_shmem;
   *tx_pipeline_shmem_size = tx_shmem_size;

   return 0;
}

static void
transaction_start(struct event_loop* loop, struct worker_io* w)
{
   char p[MISC_LENGTH];
   bool is_new;
   struct main_configuration* config = NULL;

   config = (struct main_configuration*)shmem;
   saw_rfq = false;
   server_busy = false;

   slot = -1;
   memcpy(&username[0], config->connections[w->slot].username, MAX_USERNAME_LENGTH);
   memcpy(&database[0], config->connections[w->slot].database, MAX_DATABASE_LENGTH);
   memcpy(&appname[0], config->connections[w->slot].appname, MAX_APPLICATION_NAME);
   in_tx = false;
   memset(&client_message_state, 0, sizeof(client_message_state));
   memset(&server_message_state, 0, sizeof(server_message_state));
   deallocate = false;

   memset(&p, 0, sizeof(p));
   /* Use a per-worker socket, not MAIN_UDS: binding MAIN_UDS here would collide with the main management socket and reset pgagroal-cli once a client is attached */
   pgagroal_snprintf(&p[0], sizeof(p), ".s.pgagroal.%d", (int)getpid());

   if (pgagroal_bind_unix_socket(config->unix_socket_dir, &p[0], &unix_socket))
   {
      pgagroal_log_fatal("pgagroal: Could not bind to %s/%s.%d", config->unix_socket_dir, &p[0], config->common.port);
      goto error;
   }

   for (int i = 0; i < config->max_connections; i++)
   {
      fds[i] = config->connections[i].fd;
   }

   start_mgt(loop);

   pgagroal_tracking_event_slot(TRACKER_TX_RETURN_CONNECTION_START, w->slot);

   is_new = config->connections[w->slot].new;
   pgagroal_return_connection(w->slot, w->server_ssl, true);

   w->server_fd = -1;
   w->slot = -1;

   if (is_new)
   {
      /* Sleep for 5ms */
      SLEEP(5000000L)
   }

   return;

error:

   exit_code = WORKER_FAILURE;
   pgagroal_event_loop_break();
   return;
}

static void
transaction_stop(struct event_loop* loop, struct worker_io* w)
{
   if (slot != -1)
   {
      struct main_configuration* config = NULL;

      config = (struct main_configuration*)shmem;

      /* We are either in 'X' or the client terminated (consider cancel query) */
      if (in_tx && !server_busy)
      {
         /* ROLLBACK */
         pgagroal_write_rollback(w->server_ssl, config->connections[slot].fd);
      }

      if (io_watcher_active)
      {
         pgagroal_io_stop(&server_io.io);
         io_watcher_active = false;
      }
      pgagroal_tracking_event_slot(TRACKER_TX_RETURN_CONNECTION_STOP, w->slot);
      if (server_busy)
      {
         /* The server may still be sending the result, so the connection can't be reused */
         pgagroal_tx_cancel_unbind(cancel_idx);
         pgagroal_kill_connection(slot, w->server_ssl);
         pgagroal_prefill_if_can(true, false);
      }
      else
      {
         pgagroal_tx_cancel_unbind(cancel_idx);
         pgagroal_return_connection(slot, w->server_ssl, true);
      }
      slot = -1;
   }

   shutdown_mgt(loop);

   pgagroal_tx_cancel_free(cancel_idx);
   cancel_idx = -1;
}

static void
transaction_destroy(void* tx_pipeline_shmem, size_t tx_pipeline_shmem_size)
{
   if (tx_pipeline_shmem != NULL)
   {
      pgagroal_destroy_shared_memory(tx_pipeline_shmem, tx_pipeline_shmem_size);
   }
}

static void
transaction_periodic(void)
{
}

static void
transaction_server_message(char kind, char* msg, int msglen, void* arg)
{
   last_server_kind = kind;

   pgagroal_pipeline_server_rfq(kind, msg, msglen, arg);
}

static void
transaction_client_message(char kind, char* msg, int msglen __attribute__((unused)), void* arg)
{
   struct worker_io* wi = (struct worker_io*)arg;
   struct main_configuration* config = (struct main_configuration*)shmem;

   if (config->track_prepared_statements)
   {
      /* The P message tell us the prepared statement */
      if (kind == 'P')
      {
         char* ps = pgagroal_read_string(msg + 5);
         if (pgagroal_strcmp(ps, ""))
         {
            deallocate = true;
         }
      }
   }

   /* The Q and E message tell us the execute of the simple query and the prepared statement */
   if (kind == 'Q' || kind == 'E')
   {
      pgagroal_prometheus_query_count_add();
      if (wi != NULL)
      {
         pgagroal_prometheus_query_count_specified_add(wi->slot);
      }
   }
}

static void
transaction_client(struct io_watcher* watcher)
{
   int status = MESSAGE_STATUS_ERROR;
   SSL* s_ssl = NULL;
   struct worker_io* wi = NULL;
   struct message* msg = NULL;
   struct main_configuration* config = NULL;

   wi = (struct worker_io*)watcher;
   config = (struct main_configuration*)shmem;

   /* We can't use the information from wi except from client_fd/client_ssl */
   if (slot == -1)
   {
      pgagroal_tracking_event_basic(TRACKER_TX_GET_CONNECTION, &username[0], &database[0]);
      if (pgagroal_get_connection(&username[0], &database[0], true, true, &slot, &s_ssl))
      {
         pgagroal_write_pool_full(wi->client_ssl, wi->client_fd);
         goto get_error;
      }

      memset(&server_message_state, 0, sizeof(server_message_state));
      server_busy = false;

      pgagroal_tx_cancel_bind(cancel_idx, slot, atomic_load(&config->connections[slot].generation));

      /* pgagroal_get_connection() made connections[slot].fd ours */
      wi->server_fd = config->connections[slot].fd;
      wi->server_ssl = s_ssl;
      wi->slot = slot;

      pgagroal_event_worker_init(&wi->io, wi->client_fd, wi->server_fd, transaction_client);

      memcpy(&config->connections[slot].appname[0], &appname[0], MAX_APPLICATION_NAME);

      pgagroal_event_worker_init(&server_io.io, config->connections[slot].fd,
                                 wi->client_fd, transaction_server);
      server_io.client_fd = wi->client_fd;
      server_io.server_fd = config->connections[slot].fd;
      server_io.slot = slot;
      server_io.client_ssl = wi->client_ssl;
      server_io.server_ssl = wi->server_ssl;

      fatal = false;

      pgagroal_io_start(&server_io.io);
      io_watcher_active = true;
   }

   status = pgagroal_recv_message(watcher, &msg);

   if (likely(status == MESSAGE_STATUS_OK))
   {
      pgagroal_prometheus_network_sent_add(msg->length);

      if (likely(msg->kind != 'X' || client_message_state.payload_remaining > 0 || client_message_state.header_len > 0))
      {
         pgagroal_parse_message(&client_message_state,
                                msg->data,
                                msg->length,
                                transaction_client_message,
                                wi);

         server_busy = true;
         status = pgagroal_send_message(watcher, msg);

         if (unlikely(status == MESSAGE_STATUS_ERROR))
         {
            if (config->failover)
            {
               pgagroal_server_failover(slot);
               pgagroal_write_client_failover(wi->client_ssl, wi->client_fd);
               pgagroal_prometheus_failed_servers();

               goto failover;
            }
            else
            {
               goto server_error;
            }
         }
      }
      else if (msg->kind == 'X')
      {
         saw_x = true;
         pgagroal_event_loop_break();
      }
   }
   else if (status == MESSAGE_STATUS_ZERO)
   {
      goto client_done;
   }
   else
   {
      goto client_error;
   }

   return;

client_done:
   pgagroal_log_debug("[C] Client done (slot %d database %s user %s): %s (socket %d status %d)",
                      wi->slot, config->connections[wi->slot].database, config->connections[wi->slot].username,
                      strerror(errno), wi->client_fd, status);
   errno = 0;

   if (saw_x)
   {
      exit_code = WORKER_SUCCESS;
   }
   else
   {
      exit_code = WORKER_CLIENT_FAILURE;
   }

   pgagroal_event_loop_break();
   return;

client_error:
   pgagroal_log_warn("[C] Client error (slot %d database %s user %s): %s (socket %d status %d)",
                     wi->slot, config->connections[wi->slot].database, config->connections[wi->slot].username,
                     strerror(errno), wi->client_fd, status);
   pgagroal_log_message(msg);
   errno = 0;

   exit_code = WORKER_CLIENT_FAILURE;

   pgagroal_event_loop_break();
   return;

server_error:
   pgagroal_log_warn("[C] Server error (slot %d database %s user %s): %s (socket %d status %d)",
                     wi->slot, config->connections[wi->slot].database, config->connections[wi->slot].username,
                     strerror(errno), wi->server_fd, status);
   pgagroal_log_message(msg);
   errno = 0;

   exit_code = WORKER_SERVER_FAILURE;

   pgagroal_event_loop_break();
   return;

failover:

   exit_code = WORKER_FAILOVER;

   pgagroal_event_loop_break();
   return;

get_error:
   pgagroal_log_warn("Failure during obtaining connection");

   exit_code = WORKER_SERVER_FAILURE;

   pgagroal_event_loop_break();
   return;
}

static void
transaction_server(struct io_watcher* watcher)
{
   int status = MESSAGE_STATUS_ERROR;
   struct worker_io* wi = NULL;
   struct message* msg = NULL;
   struct main_configuration* config = NULL;

   wi = (struct worker_io*)watcher;
   config = (struct main_configuration*)shmem;

   if (!pgagroal_socket_isvalid(wi->client_fd))
   {
      goto client_error;
   }

   status = pgagroal_recv_message(watcher, &msg);

   if (likely(status == MESSAGE_STATUS_OK))
   {
      pgagroal_prometheus_network_received_add(msg->length);

      saw_rfq = false; /* reset before each chunk */
      last_server_kind = 0;
      struct pipeline_server_state pipeline_server_state = {&in_tx, &saw_rfq, &fatal};
      pgagroal_parse_message(&server_message_state,
                             msg->data,
                             msg->length,
                             transaction_server_message,
                             &pipeline_server_state);

      /* The server is done when the chunk ends with a complete ReadyForQuery */
      if (last_server_kind == 'Z' && server_message_state.header_len == 0)
      {
         server_busy = false;
      }

      status = pgagroal_send_message(watcher, msg);

      if (unlikely(status != MESSAGE_STATUS_OK))
      {
         goto client_error;
      }

      /* Check for ReadyForQuery message (Z) to detect transaction completion */
      if (saw_rfq && !in_tx && slot != -1)
      {
         /* Transaction completed - stop I/O watcher immediately if still active */
         if (io_watcher_active)
         {
            pgagroal_io_stop(&server_io.io);
            io_watcher_active = false;
         }

         if (!fatal)
         {
            /* In transaction pooling the reset query runs only when
             * server_reset_query_always is enabled (PgBouncer parity). A
             * non-empty reset (e.g. DISCARD ALL) subsumes DEALLOCATE ALL. If it
             * fails the backend is discarded rather than returned dirty. */
            if (config->server_reset_query_always && config->server_reset_query[0] != '\0' && !config->connections[slot].reset_query_failed)
            {
               if (pgagroal_write_reset_query(wi->server_ssl, wi->server_fd))
               {
                  switch (config->server_reset_query_behavior_on_failure)
                  {
                     case SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_IGNORE:
                        pgagroal_log_warn("server_reset_query failed for slot %d (fd %d) in "
                                          "transaction pipeline — returning connection dirty. "
                                          "Future resets on this slot are suppressed. Fix "
                                          "server_reset_query and reload to re-enable.",
                                          slot, config->connections[slot].fd);
                        config->connections[slot].reset_query_failed = true;
                        deallocate = false; /* don't attempt DEALLOCATE ALL on a dirty connection */
                        break;

                     default:
                        /* SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_DISCARD and _TRY both kill the
                         * connection; any unrecognised future value also falls here safely. */
                        pgagroal_tracking_event_slot(TRACKER_TX_RETURN_CONNECTION, slot);
                        pgagroal_tx_cancel_unbind(cancel_idx);
                        pgagroal_kill_connection(slot, wi->server_ssl);
                        slot = -1;
                        goto return_error;
                  }
               }
               else
               {
                  /* Reset succeeded, subsumes DEALLOCATE ALL */
                  deallocate = false;
               }
            }

            if (deallocate)
            {
               pgagroal_write_deallocate_all(wi->server_ssl, wi->server_fd);
               deallocate = false;
            }

            pgagroal_tracking_event_slot(TRACKER_TX_RETURN_CONNECTION, slot);
            pgagroal_tx_cancel_unbind(cancel_idx);
            if (pgagroal_return_connection(slot, wi->server_ssl, true))
            {
               goto return_error;
            }

            slot = -1;
         }
         else
         {
            exit_code = WORKER_SERVER_FATAL;
            pgagroal_event_loop_break();
         }
      }
   }
   else if (status == MESSAGE_STATUS_ZERO)
   {
      goto server_done;
   }
   else
   {
      goto server_error;
   }

   return;

client_error:
   pgagroal_log_warn("[S] Client error (slot %d database %s user %s): %s (socket %d status %d)",
                     wi->slot, config->connections[wi->slot].database, config->connections[wi->slot].username,
                     strerror(errno), wi->client_fd, status);
   pgagroal_log_message(msg);
   errno = 0;

   exit_code = WORKER_CLIENT_FAILURE;

   pgagroal_event_loop_break();
   return;

server_done:
   pgagroal_log_debug("[S] Server done (slot %d database %s user %s): %s (socket %d status %d)",
                      wi->slot, config->connections[wi->slot].database, config->connections[wi->slot].username,
                      strerror(errno), wi->server_fd, status);
   errno = 0;

   pgagroal_event_loop_break();
   return;

server_error:
   pgagroal_log_warn("[S] Server error (slot %d database %s user %s): %s (socket %d status %d)",
                     wi->slot, config->connections[wi->slot].database, config->connections[wi->slot].username,
                     strerror(errno), wi->server_fd, status);
   pgagroal_log_message(msg);
   errno = 0;

   exit_code = WORKER_SERVER_FAILURE;

   pgagroal_event_loop_break();
   return;

return_error:
   pgagroal_log_warn("Failure during connection return");

   exit_code = WORKER_SERVER_FAILURE;

   pgagroal_event_loop_break();
   return;
}

static void
start_mgt(struct event_loop* loop __attribute__((unused)))
{
   memset(&io_mgt, 0, sizeof(struct io_watcher));
   pgagroal_event_accept_init(&io_mgt, unix_socket, accept_cb);
   pgagroal_io_start(&io_mgt);
}

static void
shutdown_mgt(struct event_loop* loop __attribute__((unused)))
{
   char p[MISC_LENGTH];
   struct main_configuration* config = NULL;

   config = (struct main_configuration*)shmem;

   memset(&p, 0, sizeof(p));
   /* Must match the per-worker socket bound in transaction_start, not MAIN_UDS, so cleanup removes the right socket */
   pgagroal_snprintf(&p[0], sizeof(p), ".s.pgagroal.%d", (int)getpid());

   pgagroal_io_stop(&io_mgt);
   pgagroal_disconnect(unix_socket);
   errno = 0;
   pgagroal_remove_unix_socket(config->unix_socket_dir, &p[0]);
   errno = 0;

   if (server_io.io.msg)
   {
      free(server_io.io.msg->data);
      free(server_io.io.msg);
      server_io.io.msg = NULL;
   }
}

static void
accept_cb(struct io_watcher* watcher)
{
   int client_fd = -1;
   int id = -1;
   int32_t slot = -1;
   int fd = -1;
   struct main_configuration* config = NULL;

   config = (struct main_configuration*)shmem;

   client_fd = watcher->fds.main.client_fd;
   if (client_fd == -1)
   {
      pgagroal_log_debug("accept: %s (%d)", strerror(errno), client_fd);
      errno = 0;
      return;
   }

   /* Process management request */
   if (pgagroal_connection_id_read(client_fd, &id))
   {
      pgagroal_log_error("pgagroal: Management client: ID: %d", id);
      goto done;
   }

   if (id == CONNECTION_CLIENT_FD)
   {
      if (pgagroal_connection_transfer_read(client_fd, &slot, &fd))
      {
         pgagroal_log_error("pgagroal: Management client_fd: ID: %d Slot %d FD %d", id, slot, fd);
         goto done;
      }

      fds[slot] = fd;
   }
   else if (id == CONNECTION_REMOVE_FD)
   {
      if (pgagroal_connection_transfer_read(client_fd, &slot, &fd))
      {
         pgagroal_log_error("pgagroal: Management remove_fd: ID: %d Slot %d FD %d", id, slot, fd);
         goto done;
      }

      if (fds[slot] == fd && !config->connections[slot].new && config->connections[slot].fd > 0)
      {
         pgagroal_disconnect(fd);
         fds[slot] = 0;
      }
   }
   else
   {
      pgagroal_log_debug("pgagroal: Unsupported management id: %d", id);
   }

done:

   pgagroal_disconnect(client_fd);
}
