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
#include <configuration.h>
#include <logging.h>
#include <mctf.h>
#include <migration.h>
#include <pipeline.h>
#include <tsclient.h>
#include <utils.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fixture(const char* name, char* path, size_t size);
static int convert(const char* name, struct migration** migration);
static int convert_pgpool(const char* name, struct migration** migration);
static bool has_message(struct migration* migration, int kind, const char* text);
static int read_back(char* directory, struct main_configuration** config);
static void remove_output(char* directory);

static int
fixture(const char* name, char* path, size_t size)
{
   int n = snprintf(path, size, "%s/test/resource/muse/%s", project_directory, name);

   return n <= 0 || (size_t)n >= size;
}

static int
convert(const char* name, struct migration** migration)
{
   char path[MAX_PATH];

   *migration = NULL;

   if (fixture(name, path, sizeof(path)) || pgagroal_migration_create(migration))
   {
      return 1;
   }

   return pgagroal_migration_pgbouncer(path, *migration);
}

static int
convert_pgpool(const char* name, struct migration** migration)
{
   char path[MAX_PATH];

   *migration = NULL;

   if (fixture(name, path, sizeof(path)) || pgagroal_migration_create(migration))
   {
      return 1;
   }

   return pgagroal_migration_pgpool(path, *migration);
}

static bool
has_message(struct migration* migration, int kind, const char* text)
{
   for (int i = 0; i < migration->number_of_messages; i++)
   {
      if (migration->messages[i].kind == kind && strstr(migration->messages[i].text, text) != NULL)
      {
         return true;
      }
   }

   return false;
}

static int
read_back(char* directory, struct main_configuration** config)
{
   char path[MAX_PATH];
   struct main_configuration* c = NULL;

   *config = NULL;

   c = (struct main_configuration*)calloc(1, sizeof(struct main_configuration));
   if (c == NULL)
   {
      return 1;
   }

   pgagroal_init_configuration(c);

   snprintf(path, sizeof(path), "%s/pgagroal.conf", directory);
   if (pgagroal_read_configuration(c, path, false))
   {
      goto error;
   }

   snprintf(path, sizeof(path), "%s/pgagroal_hba.conf", directory);
   if (pgagroal_read_hba_configuration(c, path))
   {
      goto error;
   }

   snprintf(path, sizeof(path), "%s/pgagroal_databases.conf", directory);
   if (pgagroal_read_limit_configuration(c, path))
   {
      goto error;
   }

   *config = c;

   return 0;

error:

   free(c);

   return 1;
}

static void
remove_output(char* directory)
{
   char path[MAX_PATH];
   char* names[] = {"pgagroal.conf", "pgagroal_hba.conf", "pgagroal_databases.conf"};

   for (int i = 0; i < 3; i++)
   {
      snprintf(path, sizeof(path), "%s/%s", directory, names[i]);
      unlink(path);
   }

   rmdir(directory);
}

MCTF_TEST(test_muse_pgbouncer_minimal)
{
   struct migration* migration = NULL;
   struct main_configuration* config = NULL;
   char directory[] = "/tmp/pgagroal-muse-XXXXXX";
   bool created = false;

   MCTF_ASSERT_INT_EQ(convert("minimal.ini", &migration), 0, cleanup, "minimal.ini must convert");
   MCTF_ASSERT_PTR_NONNULL(mkdtemp(directory), cleanup, "mkdtemp failed");
   created = true;

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, false), 0, cleanup, "writing must succeed");
   MCTF_ASSERT_INT_EQ(read_back(directory, &config), 0, cleanup, "pgagroal must read the output");
   /* true: unix_socket_dir is a directory on the target host, it needn't exist here */
   MCTF_ASSERT_INT_EQ(pgagroal_validate_configuration(config, true, false), 0, cleanup, "pgagroal must accept the output");
   MCTF_ASSERT_INT_EQ(pgagroal_validate_limit_configuration(config), 0, cleanup, "pgagroal must accept the rules");

   MCTF_ASSERT_STR_EQ(config->common.host, "*", cleanup, "listen_addr becomes host");
   MCTF_ASSERT_INT_EQ(config->common.port, 6432, cleanup, "listen_port becomes port");
   MCTF_ASSERT_INT_EQ(config->pipeline, PIPELINE_SESSION, cleanup, "pgbouncer's default pool_mode is session");
   MCTF_ASSERT_INT_EQ(config->max_connections, 20, cleanup, "max_connections is the sum of the pools");
   MCTF_ASSERT_INT_EQ(config->number_of_servers, 1, cleanup, "one server");
   MCTF_ASSERT_STR_EQ(config->servers[0].host, "localhost", cleanup, "the database host becomes the server");
   MCTF_ASSERT_INT_EQ(config->servers[0].port, 5432, cleanup, "the database port becomes the server port");
   MCTF_ASSERT_INT_EQ(config->number_of_limits, 1, cleanup, "one rule");
   MCTF_ASSERT_STR_EQ(config->limits[0].database, "mydb", cleanup, "rule for mydb");
   MCTF_ASSERT_STR_EQ(config->limits[0].username, "all", cleanup, "rule for all users");
   MCTF_ASSERT_INT_EQ(config->limits[0].max_size, 20, cleanup, "default_pool_size");
   MCTF_ASSERT_INT_EQ(config->number_of_hbas, 1, cleanup, "one HBA rule");
   MCTF_ASSERT_STR_EQ(config->hbas[0].type, "host", cleanup, "host rule");
   MCTF_ASSERT_STR_EQ(config->hbas[0].method, "all", cleanup, "PostgreSQL authenticates");

cleanup:
   free(config);
   pgagroal_migration_destroy(migration);
   if (created)
   {
      remove_output(directory);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_muse_pgbouncer_full)
{
   struct migration* migration = NULL;
   struct main_configuration* config = NULL;
   char directory[] = "/tmp/pgagroal-muse-XXXXXX";
   bool created = false;

   MCTF_ASSERT_INT_EQ(convert("full.ini", &migration), 0, cleanup, "full.ini must convert");
   MCTF_ASSERT_PTR_NONNULL(mkdtemp(directory), cleanup, "mkdtemp failed");
   created = true;

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, false), 0, cleanup, "writing must succeed");
   MCTF_ASSERT_INT_EQ(read_back(directory, &config), 0, cleanup, "pgagroal must read the output");
   /* true: unix_socket_dir is a directory on the target host, it needn't exist here */
   MCTF_ASSERT_INT_EQ(pgagroal_validate_configuration(config, true, false), 0, cleanup, "pgagroal must accept the output");
   MCTF_ASSERT_INT_EQ(pgagroal_validate_limit_configuration(config), 0, cleanup, "pgagroal must accept the rules");

   MCTF_ASSERT_STR_EQ(config->common.host, "0.0.0.0", cleanup, "the first listen_addr is used");
   MCTF_ASSERT_INT_EQ(config->common.port, 6543, cleanup, "listen_port");
   MCTF_ASSERT_INT_EQ(config->common.log_level, PGAGROAL_LOGGING_LEVEL_DEBUG2, cleanup, "verbose = 2");
   MCTF_ASSERT_STR_EQ(config->server_reset_query, "DISCARD ALL", cleanup, "a value with a space is read back whole");
   MCTF_ASSERT_INT_EQ(config->max_connections, 42, cleanup, "10 + 5 + 8 + 15 + 4");
   MCTF_ASSERT_STR_EQ(config->servers[0].host, "127.0.0.1", cleanup, "server host");
   MCTF_ASSERT_INT_EQ(config->servers[0].port, 5433, cleanup, "server port");
   MCTF_ASSERT_INT_EQ(config->number_of_limits, 4, cleanup, "mydb, reports, other (from %%include) and alice");

   MCTF_ASSERT_STR_EQ(config->limits[0].database, "mydb", cleanup, "quoted name");
   MCTF_ASSERT_INT_EQ(config->limits[0].max_size, 15, cleanup, "mydb and its alias appdb");
   MCTF_ASSERT_INT_EQ(config->limits[0].aliases_count, 1, cleanup, "one alias");
   MCTF_ASSERT_STR_EQ(config->limits[0].aliases[0], "appdb", cleanup, "appdb is an alias of mydb");
   MCTF_ASSERT_INT_EQ(config->limits[1].max_size, 8, cleanup, "max_db_connections wins");
   MCTF_ASSERT_STR_EQ(config->limits[2].database, "other", cleanup, "the entry from the included file");
   MCTF_ASSERT_INT_EQ(config->limits[2].max_size, 15, cleanup, "default_pool_size = 15");
   MCTF_ASSERT_STR_EQ(config->limits[3].database, "all", cleanup, "user rule");
   MCTF_ASSERT_STR_EQ(config->limits[3].username, "alice", cleanup, "max_user_connections");
   MCTF_ASSERT_INT_EQ(config->limits[3].max_size, 4, cleanup, "max_user_connections = 4");

cleanup:
   free(config);
   pgagroal_migration_destroy(migration);
   if (created)
   {
      remove_output(directory);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_muse_pgbouncer_unix_socket)
{
   struct migration* migration = NULL;
   struct main_configuration* config = NULL;
   char directory[] = "/tmp/pgagroal-muse-XXXXXX";
   bool created = false;

   MCTF_ASSERT_INT_EQ(convert("unix_socket.ini", &migration), 0, cleanup, "unix_socket.ini must convert");
   MCTF_ASSERT_PTR_NONNULL(mkdtemp(directory), cleanup, "mkdtemp failed");
   created = true;

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, false), 0, cleanup, "writing must succeed");
   MCTF_ASSERT_INT_EQ(read_back(directory, &config), 0, cleanup, "pgagroal must read the output");
   /* true: unix_socket_dir is a directory on the target host, it needn't exist here */
   MCTF_ASSERT_INT_EQ(pgagroal_validate_configuration(config, true, false), 0, cleanup, "pgagroal must accept the output");
   MCTF_ASSERT_INT_EQ(pgagroal_validate_limit_configuration(config), 0, cleanup, "pgagroal must accept the rules");

   MCTF_ASSERT_STR_EQ(config->servers[0].host, "/var/run/postgresql", cleanup, "Unix socket directory");
   MCTF_ASSERT(has_message(migration, MIGRATION_MESSAGE_WARNING, "#1119"), cleanup, "the Unix socket problem is reported");
   MCTF_ASSERT_INT_EQ(config->number_of_limits, 0, cleanup, "the * fallback has no rule");

cleanup:
   free(config);
   pgagroal_migration_destroy(migration);
   if (created)
   {
      remove_output(directory);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_muse_pgbouncer_tls)
{
   struct migration* migration = NULL;
   struct main_configuration* config = NULL;
   char directory[] = "/tmp/pgagroal-muse-XXXXXX";
   bool created = false;

   MCTF_ASSERT_INT_EQ(convert("tls.ini", &migration), 0, cleanup, "tls.ini must convert");
   MCTF_ASSERT_PTR_NONNULL(mkdtemp(directory), cleanup, "mkdtemp failed");
   created = true;

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, false), 0, cleanup, "writing must succeed");
   MCTF_ASSERT_INT_EQ(read_back(directory, &config), 0, cleanup, "pgagroal must read the output");

   MCTF_ASSERT(config->common.tls, cleanup, "client_tls_sslmode = require turns TLS on");
   MCTF_ASSERT_STR_EQ(config->common.tls_cert_file, "/etc/pgbouncer/server.crt", cleanup, "certificate");
   MCTF_ASSERT_STR_EQ(config->hbas[0].type, "hostssl", cleanup, "require means hostssl");

cleanup:
   free(config);
   pgagroal_migration_destroy(migration);
   if (created)
   {
      remove_output(directory);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_muse_pgbouncer_rejected)
{
   struct migration* migration = NULL;
   const char* files[] = {"statement.ini", "transaction.ini", "two_hosts.ini", "host_list.ini", "malformed.ini", "bad_connstr.ini", "missing.ini"};

   for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++)
   {
      int ret = convert(files[i], &migration);

      pgagroal_migration_destroy(migration);
      migration = NULL;

      MCTF_ASSERT_INT_EQ(ret, 1, cleanup, "%s must be rejected", files[i]);
   }

cleanup:
   pgagroal_migration_destroy(migration);
   MCTF_FINISH();
}

MCTF_TEST(test_muse_write_no_overwrite)
{
   struct migration* migration = NULL;
   char directory[] = "/tmp/pgagroal-muse-XXXXXX";
   char path[MAX_PATH];
   FILE* file = NULL;
   char line[64];
   bool created = false;

   MCTF_ASSERT_INT_EQ(convert("minimal.ini", &migration), 0, cleanup, "minimal.ini must convert");
   MCTF_ASSERT_PTR_NONNULL(mkdtemp(directory), cleanup, "mkdtemp failed");
   created = true;

   snprintf(path, sizeof(path), "%s/pgagroal_hba.conf", directory);
   file = fopen(path, "w");
   MCTF_ASSERT_PTR_NONNULL(file, cleanup, "could not create %s", path);
   fprintf(file, "keep\n");
   fclose(file);
   file = NULL;

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, false), 1, cleanup, "an existing file must not be overwritten");

   file = fopen(path, "r");
   MCTF_ASSERT_PTR_NONNULL(file, cleanup, "%s is gone", path);
   MCTF_ASSERT_PTR_NONNULL(fgets(line, sizeof(line), file), cleanup, "%s is empty", path);
   MCTF_ASSERT_STR_EQ(line, "keep\n", cleanup, "the existing file must be unchanged");
   fclose(file);
   file = NULL;

   snprintf(path, sizeof(path), "%s/pgagroal.conf", directory);
   MCTF_ASSERT(access(path, F_OK) != 0, cleanup, "nothing must be written when one file exists");

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, true), 0, cleanup, "force must overwrite");
   MCTF_ASSERT(access(path, F_OK) == 0, cleanup, "pgagroal.conf must be written with force");

cleanup:
   if (file != NULL)
   {
      fclose(file);
   }
   pgagroal_migration_destroy(migration);
   if (created)
   {
      remove_output(directory);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_muse_pgpool_minimal)
{
   struct migration* migration = NULL;
   struct main_configuration* config = NULL;
   char directory[] = "/tmp/pgagroal-muse-XXXXXX";
   bool created = false;

   MCTF_ASSERT_INT_EQ(convert_pgpool("pgpool/minimal.conf", &migration), 0, cleanup, "minimal.conf must convert");
   MCTF_ASSERT_PTR_NONNULL(mkdtemp(directory), cleanup, "mkdtemp failed");
   created = true;

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, false), 0, cleanup, "writing must succeed");
   MCTF_ASSERT_INT_EQ(read_back(directory, &config), 0, cleanup, "pgagroal must read the output");
   /* true: unix_socket_dir is a directory on the target host, it needn't exist here */
   MCTF_ASSERT_INT_EQ(pgagroal_validate_configuration(config, true, false), 0, cleanup, "pgagroal must accept the output");

   MCTF_ASSERT_STR_EQ(config->common.host, "localhost", cleanup, "pgpool's default listen_addresses");
   MCTF_ASSERT_INT_EQ(config->common.port, 9999, cleanup, "pgpool's default port");
   MCTF_ASSERT_INT_EQ(config->max_connections, 32, cleanup, "pgpool's default num_init_children");
   MCTF_ASSERT_INT_EQ(config->pipeline, PIPELINE_SESSION, cleanup, "pgpool pools whole sessions");
   MCTF_ASSERT_INT_EQ(config->common.log_level, PGAGROAL_LOGGING_LEVEL_WARN, cleanup, "pgpool's default log_min_messages");
   MCTF_ASSERT_INT_EQ(pgagroal_time_convert(config->common.authentication_timeout, FORMAT_TIME_S), 60, cleanup, "pgpool's default authentication_timeout");
   MCTF_ASSERT_INT_EQ(config->number_of_servers, 1, cleanup, "one server");
   MCTF_ASSERT_STR_EQ(config->servers[0].name, "server0", cleanup, "the section is named after the node");
   MCTF_ASSERT_STR_EQ(config->servers[0].host, "localhost", cleanup, "backend_hostname0");
   MCTF_ASSERT_INT_EQ(config->servers[0].port, 5432, cleanup, "backend_port0");
   MCTF_ASSERT_INT_EQ(atomic_load(&config->servers[0].state), SERVER_NOTINIT_PRIMARY, cleanup, "the only backend is the primary");
   MCTF_ASSERT_INT_EQ(config->number_of_hbas, 1, cleanup, "one HBA rule");
   MCTF_ASSERT_STR_EQ(config->hbas[0].method, "all", cleanup, "PostgreSQL authenticates");
   MCTF_ASSERT_INT_EQ(config->number_of_limits, 0, cleanup, "pgpool has no per-database limits");

cleanup:
   free(config);
   pgagroal_migration_destroy(migration);
   if (created)
   {
      remove_output(directory);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_muse_pgpool_full)
{
   struct migration* migration = NULL;
   struct main_configuration* config = NULL;
   char directory[] = "/tmp/pgagroal-muse-XXXXXX";
   char key[MAX_PATH];
   bool created = false;

   MCTF_ASSERT_INT_EQ(convert_pgpool("pgpool/full.conf", &migration), 0, cleanup, "full.conf must convert");
   MCTF_ASSERT_PTR_NONNULL(mkdtemp(directory), cleanup, "mkdtemp failed");
   created = true;

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, false), 0, cleanup, "writing must succeed");
   MCTF_ASSERT_INT_EQ(read_back(directory, &config), 0, cleanup, "pgagroal must read the output");
   /* true: unix_socket_dir is a directory on the target host, it needn't exist here */
   MCTF_ASSERT_INT_EQ(pgagroal_validate_configuration(config, true, false), 0, cleanup, "pgagroal must accept the output");

   MCTF_ASSERT_STR_EQ(config->common.host, "*", cleanup, "listen_addresses");
   MCTF_ASSERT_STR_EQ(config->unix_socket_dir, "/var/run/pgpool", cleanup, "the first of unix_socket_directories");
   MCTF_ASSERT_INT_EQ(config->max_connections, 50, cleanup, "num_init_children");
   MCTF_ASSERT_INT_EQ(config->backlog, 150, cleanup, "num_init_children * listen_backlog_multiplier");
   MCTF_ASSERT_INT_EQ(pgagroal_time_convert(config->idle_timeout, FORMAT_TIME_S), 300, cleanup, "connection_life_time");
   MCTF_ASSERT_INT_EQ(config->disconnect_client, 60, cleanup, "client_idle_limit");
   MCTF_ASSERT_INT_EQ(pgagroal_time_convert(config->common.authentication_timeout, FORMAT_TIME_S), 30, cleanup, "authentication_timeout with a comment after it");
   MCTF_ASSERT_STR_EQ(config->pidfile, "/var/run/pgpool/pgpool.pid", cleanup, "pid_file_name");

   MCTF_ASSERT_INT_EQ(config->number_of_servers, 3, cleanup, "three backends");
   MCTF_ASSERT_STR_EQ(config->servers[0].name, "server0", cleanup, "no backend_application_name0");
   MCTF_ASSERT_STR_EQ(config->servers[1].name, "pg1", cleanup, "backend_application_name1");
   MCTF_ASSERT_STR_EQ(config->servers[2].name, "server2", cleanup, "an application name with spaces isn't a section name");
   MCTF_ASSERT_INT_EQ(config->servers[1].port, 5433, cleanup, "backend_port1");
   MCTF_ASSERT_INT_EQ(atomic_load(&config->servers[1].state), SERVER_NOTINIT_PRIMARY, cleanup, "ALWAYS_PRIMARY");
   MCTF_ASSERT(atomic_load(&config->servers[0].state) != SERVER_NOTINIT_PRIMARY, cleanup, "backend 0 is a standby");

   MCTF_ASSERT_INT_EQ(config->common.tls, true, cleanup, "ssl = on");
   snprintf(key, sizeof(key), "%s/test/resource/muse/pgpool/server.key", project_directory);
   MCTF_ASSERT_STR_EQ(config->common.tls_key_file, key, cleanup, "a relative ssl_key is relative to pgpool.conf");
   MCTF_ASSERT_STR_EQ(config->common.tls_cert_file, "/etc/pgpool/server.crt", cleanup, "ssl_cert");

   MCTF_ASSERT_INT_EQ(config->common.log_type, PGAGROAL_LOGGING_TYPE_FILE, cleanup, "logging_collector = on");
   MCTF_ASSERT_STR_EQ(config->common.log_path, "/var/log/pgpool/pgpool-%Y-%m-%d.log", cleanup, "log_directory/log_filename");
   MCTF_ASSERT_INT_EQ(pgagroal_time_convert(config->common.log_rotation_age, FORMAT_TIME_S), 3600, cleanup, "log_rotation_age 60 is minutes");
   MCTF_ASSERT_INT_EQ(config->common.log_rotation_size, 20 * 1024 * 1024, cleanup, "log_rotation_size = 20MB");
   MCTF_ASSERT_INT_EQ(config->common.log_level, PGAGROAL_LOGGING_LEVEL_DEBUG1, cleanup, "log_min_messages = debug1");
   MCTF_ASSERT_INT_EQ(config->common.log_connections, true, cleanup, "log_connections");

   MCTF_ASSERT_INT_EQ(config->health_check, true, cleanup, "health_check_period > 0 with a user");
   MCTF_ASSERT_INT_EQ(pgagroal_time_convert(config->health_check_period, FORMAT_TIME_S), 10, cleanup, "health_check_period");
   MCTF_ASSERT_STR_EQ(config->health_check_user, "hc", cleanup, "health_check_user");
   MCTF_ASSERT_STR_EQ(config->server_reset_query, "RESET ALL", cleanup, "reset_query_list without ABORT");

   /* 127.0.0.1, 2 databases x 2 users, ::1, reject; local, samenet and sameuser are dropped */
   MCTF_ASSERT_INT_EQ(config->number_of_hbas, 7, cleanup, "pool_hba.conf rules");
   MCTF_ASSERT_STR_EQ(config->hbas[1].database, "db1", cleanup, "a database list becomes one rule each");
   MCTF_ASSERT_STR_EQ(config->hbas[1].username, "alice", cleanup, "a user list becomes one rule each");
   MCTF_ASSERT_STR_EQ(config->hbas[1].address, "10.0.0.0/8", cleanup, "ADDRESS MASK becomes a CIDR");
   MCTF_ASSERT_STR_EQ(config->hbas[1].method, "all", cleanup, "PostgreSQL authenticates");
   MCTF_ASSERT_STR_EQ(config->hbas[4].database, "db2", cleanup, "the last of the 4 rules");
   MCTF_ASSERT_STR_EQ(config->hbas[4].username, "bob", cleanup, "the last of the 4 rules");
   MCTF_ASSERT_STR_EQ(config->hbas[5].type, "hostssl", cleanup, "hostssl");
   MCTF_ASSERT_STR_EQ(config->hbas[6].method, "reject", cleanup, "reject stays");

   MCTF_ASSERT(has_message(migration, MIGRATION_MESSAGE_WARNING, "load_balance_mode = on"), cleanup, "the lost load balancing is reported");
   MCTF_ASSERT(has_message(migration, MIGRATION_MESSAGE_WARNING, "2 standbys"), cleanup, "the standbys' system_identifier is reported");
   MCTF_ASSERT(has_message(migration, MIGRATION_MESSAGE_SKIPPED, "failover_command"), cleanup, "failover_command is reported");
   MCTF_ASSERT(has_message(migration, MIGRATION_MESSAGE_SKIPPED, "health_check_period0"), cleanup, "a per-node setting is reported");
   MCTF_ASSERT(has_message(migration, MIGRATION_MESSAGE_SKIPPED, "application_name_quoted = it's"), cleanup, "'' is a quote");
   MCTF_ASSERT(has_message(migration, MIGRATION_MESSAGE_SKIPPED, "no_such_setting = 1: unknown setting"), cleanup, "an unknown setting is reported");

cleanup:
   free(config);
   pgagroal_migration_destroy(migration);
   if (created)
   {
      remove_output(directory);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_muse_pgpool_unix_socket)
{
   struct migration* migration = NULL;
   struct main_configuration* config = NULL;
   char directory[] = "/tmp/pgagroal-muse-XXXXXX";
   bool created = false;

   MCTF_ASSERT_INT_EQ(convert_pgpool("pgpool/unix.conf", &migration), 0, cleanup, "unix.conf must convert");
   MCTF_ASSERT_PTR_NONNULL(mkdtemp(directory), cleanup, "mkdtemp failed");
   created = true;

   MCTF_ASSERT_INT_EQ(pgagroal_migration_write(migration, directory, false), 0, cleanup, "writing must succeed");
   MCTF_ASSERT_INT_EQ(read_back(directory, &config), 0, cleanup, "pgagroal must read the output");

   MCTF_ASSERT_STR_EQ(config->servers[0].host, "/tmp", cleanup, "an empty backend_hostname is pgpool's Unix socket in /tmp");
   MCTF_ASSERT(has_message(migration, MIGRATION_MESSAGE_WARNING, "#1119"), cleanup, "the Unix socket problem is reported");

cleanup:
   free(config);
   pgagroal_migration_destroy(migration);
   if (created)
   {
      remove_output(directory);
   }
   MCTF_FINISH();
}

MCTF_TEST(test_muse_pgpool_rejected)
{
   struct migration* migration = NULL;
   const char* files[] = {"pgpool/native.conf", "pgpool/no_backend.conf", "pgpool/two_primaries.conf",
                          "pgpool/duplicate.conf", "pgpool/bad_quote.conf", "pgpool/section.conf", "pgpool/missing.conf"};

   for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++)
   {
      int ret = convert_pgpool(files[i], &migration);

      pgagroal_migration_destroy(migration);
      migration = NULL;

      MCTF_ASSERT_INT_EQ(ret, 1, cleanup, "%s must be rejected", files[i]);
   }

cleanup:
   pgagroal_migration_destroy(migration);
   MCTF_FINISH();
}
