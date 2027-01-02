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
#include <migration.h>
#include <utils.h>

/* system */
#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PGBOUNCER_MAX_SETTINGS    256
#define PGBOUNCER_MAX_DATABASES   (NUMBER_OF_LIMITS * 4)
#define PGBOUNCER_MAX_USERS       NUMBER_OF_LIMITS
#define PGBOUNCER_MAX_CONNECTIONS 10000

/** @struct pgbouncer_setting
 * A key of the [pgbouncer] section
 */
struct pgbouncer_setting
{
   char key[MISC_LENGTH];              /**< The key */
   char value[MIGRATION_VALUE_LENGTH]; /**< The value */
   char file[MAX_PATH];                /**< The file */
   int lineno;                         /**< The line */
};

/** @struct pgbouncer_database
 * An entry of the [databases] section
 */
struct pgbouncer_database
{
   char name[MAX_DATABASE_LENGTH];   /**< The name clients use */
   char dbname[MAX_DATABASE_LENGTH]; /**< The database on the server */
   char host[MISC_LENGTH];           /**< The host, empty for the default */
   int port;                         /**< The port, 0 for the default */
   int pool_size;                    /**< pool_size, -1 if not set */
   int max_db_connections;           /**< max_db_connections, -1 if not set */
};

/** @struct pgbouncer_user
 * An entry of the [users] section
 */
struct pgbouncer_user
{
   char name[MAX_USERNAME_LENGTH]; /**< The user */
   int max_user_connections;       /**< max_user_connections, -1 if not set */
};

/** @struct pgbouncer
 * What was read from pgbouncer.ini
 */
struct pgbouncer
{
   struct migration* migration;                                  /**< The result */
   struct pgbouncer_setting settings[PGBOUNCER_MAX_SETTINGS];    /**< [pgbouncer] */
   int number_of_settings;                                       /**< The number of settings */
   struct pgbouncer_database databases[PGBOUNCER_MAX_DATABASES]; /**< [databases] */
   int number_of_databases;                                      /**< The number of databases */
   struct pgbouncer_user users[PGBOUNCER_MAX_USERS];             /**< [users] */
   int number_of_users;                                          /**< The number of users */
};

/** @struct pgbouncer_skip
 * A pgbouncer setting that has no pgagroal counterpart
 */
struct pgbouncer_skip
{
   char* key;    /**< The key */
   char* reason; /**< Why it isn't converted */
};

// clang-format off
static struct pgbouncer_skip skipped[] =
{
   {"max_client_conn", "pgagroal has no client limit apart from max_connections"},
   {"reserve_pool_size", "pgagroal has no reserve pool"},
   {"reserve_pool_timeout", "pgagroal has no reserve pool"},
   {"min_pool_size", "needs a pgagroal_users.conf (MIN_SIZE)"},
   {"max_prepared_statements", "pgagroal's track_prepared_statements only sends DEALLOCATE ALL"},
   {"auth_file", "pgagroal_users.conf is not generated yet, authentication is passed through to PostgreSQL"},
   {"auth_hba_file", "pgagroal_hba.conf is generated with one rule"},
   {"auth_user", "pgagroal's auth_query needs a superuser in pgagroal_superuser.conf"},
   {"auth_query", "pgagroal's auth_query needs a superuser in pgagroal_superuser.conf"},
   {"auth_dbname", "pgagroal's auth_query needs a superuser in pgagroal_superuser.conf"},
   {"admin_users", "pgagroal uses pgagroal_admins.conf for remote management"},
   {"stats_users", "pgagroal uses pgagroal_admins.conf for remote management"},
   {"server_check_query", "pgagroal checks servers with health_check"},
   {"server_check_delay", "pgagroal checks servers with health_check"},
   {"server_fast_close", "pgagroal has no counterpart"},
   {"server_login_retry", "pgagroal has no counterpart"},
   {"server_connect_timeout", "pgagroal has no counterpart"},
   {"server_round_robin", "pgagroal has no counterpart"},
   {"client_idle_timeout", "pgagroal has no client idle timeout"},
   {"idle_transaction_timeout", "pgagroal has no counterpart"},
   {"query_timeout", "pgagroal has no counterpart"},
   {"cancel_wait_timeout", "pgagroal has no counterpart"},
   {"suspend_timeout", "pgagroal has no counterpart"},
   {"autodb_idle_timeout", "pgagroal has no counterpart"},
   {"dns_max_ttl", "pgagroal has no DNS cache"},
   {"dns_nxdomain_ttl", "pgagroal has no DNS cache"},
   {"dns_zone_check_period", "pgagroal has no DNS cache"},
   {"resolv_conf", "pgagroal has no DNS cache"},
   {"ignore_startup_parameters", "pgagroal passes startup parameters to PostgreSQL"},
   {"track_extra_parameters", "pgagroal passes startup parameters to PostgreSQL"},
   {"application_name_add_host", "pgagroal has no counterpart"},
   {"disable_pqexec", "pgagroal has no counterpart"},
   {"pkt_buf", "pgagroal has no counterpart"},
   {"sbuf_loopcnt", "pgagroal has no counterpart"},
   {"max_packet_size", "pgagroal has no counterpart"},
   {"listen_backlog", "set backlog by hand if needed"},
   {"so_reuseport", "pgagroal has no counterpart"},
   {"peer_id", "pgagroal has no peers"},
   {"user", "pgagroal refuses to run as root, start it as the target user"},
   {"tcp_defer_accept", "pgagroal has no counterpart"},
   {"tcp_socket_buffer", "pgagroal has no counterpart"},
   {"tcp_keepcnt", "pgagroal uses the system's keepalive settings"},
   {"tcp_keepidle", "pgagroal uses the system's keepalive settings"},
   {"tcp_keepintvl", "pgagroal uses the system's keepalive settings"},
   {"tcp_user_timeout", "pgagroal has no counterpart"},
   {"unix_socket_mode", "pgagroal has no counterpart"},
   {"unix_socket_group", "pgagroal has no counterpart"},
   {"stats_period", "pgagroal exposes metrics through Prometheus"},
   {"log_stats", "pgagroal exposes metrics through Prometheus"},
   {"log_pooler_errors", "pgagroal has no counterpart"},
   {"syslog_ident", "pgagroal has no counterpart"},
   {"syslog_facility", "pgagroal has no counterpart"},
   {"server_tls_sslmode", "TLS to PostgreSQL is not converted yet"},
   {"server_tls_ca_file", "TLS to PostgreSQL is not converted yet"},
   {"server_tls_key_file", "TLS to PostgreSQL is not converted yet"},
   {"server_tls_cert_file", "TLS to PostgreSQL is not converted yet"},
   {"server_tls_protocols", "TLS to PostgreSQL is not converted yet"},
   {"server_tls_ciphers", "TLS to PostgreSQL is not converted yet"},
   {"client_tls_protocols", "pgagroal uses OpenSSL's defaults"},
   {"client_tls_ciphers", "pgagroal uses OpenSSL's defaults"},
   {"client_tls13_ciphers", "pgagroal uses OpenSSL's defaults"},
   {"client_tls_ecdhcurve", "pgagroal uses OpenSSL's defaults"},
   {"client_tls_dheparams", "pgagroal uses OpenSSL's defaults"},
};
// clang-format on

static int on_entry(void* data, char* section, char* key, char* value, char* file, int lineno);
static int parse_database(struct pgbouncer* pgb, char* name, char* value, char* file, int lineno);
static int parse_user(struct pgbouncer* pgb, char* name, char* value, char* file, int lineno);
static int next_pair(char** cursor, char* key, size_t key_size, char* value, size_t value_size);
static struct pgbouncer_setting* find(struct pgbouncer* pgb, char* key);
static char* value_of(struct pgbouncer* pgb, char* key, char* default_value, bool* set);
static int as_int(char* str, int* result);
static int as_seconds(char* str, int* result);
static bool as_bool(char* str);
static int copy(char* dst, size_t size, char* src);
static int convert_main(struct pgbouncer* pgb);
static int convert_time(struct pgbouncer* pgb, char* key, char* pgagroal_key, char* default_value);
static int convert_bool(struct pgbouncer* pgb, char* key, char* pgagroal_key, char* default_value);
static int convert_server(struct pgbouncer* pgb);
static int convert_limits(struct pgbouncer* pgb);
static int convert_hba(struct pgbouncer* pgb);
static void report_unconverted(struct pgbouncer* pgb);
static bool is_handled(char* key);
static int set(struct pgbouncer* pgb, char* pgagroal_key, char* value, bool explicit, char* key);

int
pgagroal_migration_pgbouncer(char* path, struct migration* migration)
{
   struct pgbouncer* pgb = NULL;
   int ret = 1;

   pgb = (struct pgbouncer*)calloc(1, sizeof(struct pgbouncer));
   if (pgb == NULL)
   {
      warnx("Out of memory");
      return 1;
   }

   pgb->migration = migration;

   if (pgagroal_migration_read_ini(path, on_entry, pgb))
   {
      goto done;
   }

   if (convert_main(pgb) || convert_server(pgb) || convert_limits(pgb) || convert_hba(pgb))
   {
      goto done;
   }

   report_unconverted(pgb);

   ret = 0;

done:

   free(pgb);

   return ret;
}

static int
on_entry(void* data, char* section, char* key, char* value, char* file, int lineno)
{
   struct pgbouncer* pgb = (struct pgbouncer*)data;
   struct pgbouncer_setting* setting = NULL;

   if (!strcmp(section, "pgbouncer"))
   {
      setting = find(pgb, key);

      if (setting == NULL)
      {
         if (pgb->number_of_settings >= PGBOUNCER_MAX_SETTINGS)
         {
            warnx("%s:%d: Too many settings", file, lineno);
            return 1;
         }
         setting = &pgb->settings[pgb->number_of_settings++];
      }

      if (copy(setting->key, sizeof(setting->key), key) ||
          copy(setting->value, sizeof(setting->value), value) ||
          copy(setting->file, sizeof(setting->file), file))
      {
         warnx("%s:%d: The entry is too long", file, lineno);
         return 1;
      }
      setting->lineno = lineno;

      return 0;
   }
   else if (!strcmp(section, "databases"))
   {
      return parse_database(pgb, key, value, file, lineno);
   }
   else if (!strcmp(section, "users"))
   {
      return parse_user(pgb, key, value, file, lineno);
   }
   else if (!strcmp(section, "peers"))
   {
      pgagroal_migration_message(pgb->migration, MIGRATION_MESSAGE_SKIPPED, "[peers] %s: pgagroal has no peers", key);
      return 0;
   }

   if (section[0] == '\0')
   {
      warnx("%s:%d: %s is outside of a section", file, lineno, key);
      return 1;
   }

   pgagroal_migration_message(pgb->migration, MIGRATION_MESSAGE_SKIPPED, "[%s] %s: unknown section", section, key);

   return 0;
}

static int
parse_database(struct pgbouncer* pgb, char* name, char* value, char* file, int lineno)
{
   struct pgbouncer_database* db = NULL;
   char k[MISC_LENGTH];
   char v[MIGRATION_VALUE_LENGTH];
   char* cursor = value;
   int r;

   if (pgb->number_of_databases >= PGBOUNCER_MAX_DATABASES)
   {
      warnx("%s:%d: Too many databases", file, lineno);
      return 1;
   }

   db = &pgb->databases[pgb->number_of_databases++];
   memset(db, 0, sizeof(struct pgbouncer_database));
   db->pool_size = -1;
   db->max_db_connections = -1;

   if (copy(db->name, sizeof(db->name), name))
   {
      warnx("%s:%d: The database name is too long", file, lineno);
      return 1;
   }

   while ((r = next_pair(&cursor, k, sizeof(k), v, sizeof(v))) == 0)
   {
      if (!strcmp(k, "host"))
      {
         if (copy(db->host, sizeof(db->host), v))
         {
            warnx("%s:%d: The host is too long", file, lineno);
            return 1;
         }
      }
      else if (!strcmp(k, "port"))
      {
         if (as_int(v, &db->port) || db->port <= 0 || db->port > 65535)
         {
            warnx("%s:%d: Invalid port: %s", file, lineno, v);
            return 1;
         }
      }
      else if (!strcmp(k, "dbname"))
      {
         if (copy(db->dbname, sizeof(db->dbname), v))
         {
            warnx("%s:%d: The dbname is too long", file, lineno);
            return 1;
         }
      }
      else if (!strcmp(k, "pool_size"))
      {
         if (as_int(v, &db->pool_size) || db->pool_size < 0)
         {
            warnx("%s:%d: Invalid pool_size: %s", file, lineno, v);
            return 1;
         }
      }
      else if (!strcmp(k, "max_db_connections"))
      {
         if (as_int(v, &db->max_db_connections) || db->max_db_connections < 0)
         {
            warnx("%s:%d: Invalid max_db_connections: %s", file, lineno, v);
            return 1;
         }
      }
      else if (!strcmp(k, "password"))
      {
         pgagroal_migration_message(pgb->migration, MIGRATION_MESSAGE_SKIPPED, "[databases] %s: password (pgagroal passes the client's password to PostgreSQL)", name);
      }
      else
      {
         pgagroal_migration_message(pgb->migration, MIGRATION_MESSAGE_SKIPPED, "[databases] %s: %s = %s", name, k, v);
      }
   }

   if (r < 0)
   {
      warnx("%s:%d: Invalid connection string for %s", file, lineno, name);
      return 1;
   }

   return 0;
}

static int
parse_user(struct pgbouncer* pgb, char* name, char* value, char* file, int lineno)
{
   struct pgbouncer_user* user = NULL;
   char k[MISC_LENGTH];
   char v[MIGRATION_VALUE_LENGTH];
   char* cursor = value;
   int r;

   if (pgb->number_of_users >= PGBOUNCER_MAX_USERS)
   {
      warnx("%s:%d: Too many users", file, lineno);
      return 1;
   }

   user = &pgb->users[pgb->number_of_users++];
   memset(user, 0, sizeof(struct pgbouncer_user));
   user->max_user_connections = -1;

   if (copy(user->name, sizeof(user->name), name))
   {
      warnx("%s:%d: The user name is too long", file, lineno);
      return 1;
   }

   while ((r = next_pair(&cursor, k, sizeof(k), v, sizeof(v))) == 0)
   {
      if (!strcmp(k, "max_user_connections"))
      {
         if (as_int(v, &user->max_user_connections) || user->max_user_connections < 0)
         {
            warnx("%s:%d: Invalid max_user_connections: %s", file, lineno, v);
            return 1;
         }
      }
      else
      {
         pgagroal_migration_message(pgb->migration, MIGRATION_MESSAGE_SKIPPED, "[users] %s: %s = %s", name, k, v);
      }
   }

   if (r < 0)
   {
      warnx("%s:%d: Invalid settings for user %s", file, lineno, name);
      return 1;
   }

   return 0;
}

/*
 * Read the next key=value of a libpq-style string. A value can be quoted
 * with single quotes, where '' and \' stand for a quote.
 * Returns 0 for a pair, 1 at the end, -1 on an error.
 */
static int
next_pair(char** cursor, char* key, size_t key_size, char* value, size_t value_size)
{
   char* p = *cursor;
   size_t k = 0;
   size_t v = 0;

   while (*p != '\0' && isspace((unsigned char)*p))
   {
      p++;
   }

   if (*p == '\0')
   {
      *cursor = p;
      return 1;
   }

   while (*p != '\0' && *p != '=' && !isspace((unsigned char)*p))
   {
      if (k + 1 >= key_size)
      {
         return -1;
      }
      key[k++] = *p++;
   }
   key[k] = '\0';

   while (*p != '\0' && isspace((unsigned char)*p))
   {
      p++;
   }

   if (k == 0 || *p != '=')
   {
      return -1;
   }
   p++;

   while (*p != '\0' && isspace((unsigned char)*p))
   {
      p++;
   }

   if (*p == '\'')
   {
      p++;
      while (true)
      {
         if (*p == '\0')
         {
            return -1;
         }
         if (*p == '\\' && *(p + 1) != '\0')
         {
            p++;
         }
         else if (*p == '\'')
         {
            if (*(p + 1) == '\'')
            {
               p++;
            }
            else
            {
               p++;
               break;
            }
         }
         if (v + 1 >= value_size)
         {
            return -1;
         }
         value[v++] = *p++;
      }
   }
   else
   {
      while (*p != '\0' && !isspace((unsigned char)*p))
      {
         if (v + 1 >= value_size)
         {
            return -1;
         }
         value[v++] = *p++;
      }
   }
   value[v] = '\0';

   *cursor = p;

   return 0;
}

static struct pgbouncer_setting*
find(struct pgbouncer* pgb, char* key)
{
   for (int i = 0; i < pgb->number_of_settings; i++)
   {
      if (!strcmp(pgb->settings[i].key, key))
      {
         return &pgb->settings[i];
      }
   }

   return NULL;
}

static char*
value_of(struct pgbouncer* pgb, char* key, char* default_value, bool* set)
{
   struct pgbouncer_setting* setting = find(pgb, key);

   if (set != NULL)
   {
      *set = setting != NULL;
   }

   return setting != NULL ? setting->value : default_value;
}

static int
as_int(char* str, int* result)
{
   char* end = NULL;
   long l;

   if (str == NULL || *str == '\0')
   {
      return 1;
   }

   errno = 0;
   l = strtol(str, &end, 10);

   if (errno != 0 || *end != '\0' || l < INT_MIN || l > INT_MAX)
   {
      return 1;
   }

   *result = (int)l;

   return 0;
}

/*
 * pgbouncer times are seconds, and may have a fraction or a unit
 */
static int
as_seconds(char* str, int* result)
{
   char* end = NULL;
   double d;
   double factor = 1.0;

   if (str == NULL || *str == '\0')
   {
      return 1;
   }

   errno = 0;
   d = strtod(str, &end);

   if (errno != 0 || end == str || d < 0)
   {
      return 1;
   }

   while (*end != '\0' && isspace((unsigned char)*end))
   {
      end++;
   }

   if (!strcmp(end, "") || !strcmp(end, "s"))
   {
      factor = 1.0;
   }
   else if (!strcmp(end, "ms"))
   {
      factor = 0.001;
   }
   else if (!strcmp(end, "min"))
   {
      factor = 60.0;
   }
   else if (!strcmp(end, "h"))
   {
      factor = 3600.0;
   }
   else if (!strcmp(end, "d"))
   {
      factor = 86400.0;
   }
   else
   {
      return 1;
   }

   d *= factor;

   if (d > INT_MAX)
   {
      return 1;
   }

   /* pgagroal works in whole seconds, round a fraction up so a timeout
    * never becomes 0 (= disabled) */
   *result = (int)d;
   if ((double)*result < d)
   {
      (*result)++;
   }

   return 0;
}

static bool
as_bool(char* str)
{
   return !strcasecmp(str, "1") || !strcasecmp(str, "yes") || !strcasecmp(str, "on") || !strcasecmp(str, "true");
}

static int
copy(char* dst, size_t size, char* src)
{
   size_t len = strlen(src);

   if (len >= size)
   {
      return 1;
   }

   memcpy(dst, src, len + 1);

   return 0;
}

static int
set(struct pgbouncer* pgb, char* pgagroal_key, char* value, bool explicit, char* key)
{
   if (pgagroal_migration_set(pgb->migration, pgagroal_key, value))
   {
      warnx("Could not set %s", pgagroal_key);
      return 1;
   }

   if (explicit)
   {
      pgagroal_migration_message(pgb->migration, MIGRATION_MESSAGE_CONVERTED, "%s = %s -> %s = %s", key, value_of(pgb, key, "", NULL), pgagroal_key, value);
   }
   else
   {
      pgagroal_migration_message(pgb->migration, MIGRATION_MESSAGE_DEFAULT, "%s = %s (pgbouncer's default for %s)", pgagroal_key, value, key);
   }

   return 0;
}

static int
convert_time(struct pgbouncer* pgb, char* key, char* pgagroal_key, char* default_value)
{
   bool explicit = false;
   char* value = value_of(pgb, key, default_value, &explicit);
   char buf[32];
   int seconds = 0;

   if (as_seconds(value, &seconds))
   {
      warnx("Invalid %s: %s", key, value);
      return 1;
   }

   pgagroal_snprintf(buf, sizeof(buf), "%d", seconds);

   return set(pgb, pgagroal_key, buf, explicit, key);
}

static int
convert_bool(struct pgbouncer* pgb, char* key, char* pgagroal_key, char* default_value)
{
   bool explicit = false;
   char* value = value_of(pgb, key, default_value, &explicit);

   return set(pgb, pgagroal_key, as_bool(value) ? "on" : "off", explicit, key);
}

static int
convert_main(struct pgbouncer* pgb)
{
   struct migration* m = pgb->migration;
   bool explicit = false;
   char* value = NULL;
   char buf[MIGRATION_VALUE_LENGTH];
   int verbose = 0;

   /* host */
   value = value_of(pgb, "listen_addr", "", &explicit);
   if (*value == '\0')
   {
      pgagroal_migration_set(m, "host", "localhost");
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "listen_addr is not set (pgbouncer then only listens on its Unix socket), pgagroal needs a host: localhost is used");
   }
   else
   {
      char* comma = strchr(value, ',');

      size_t len = comma != NULL ? (size_t)(comma - value) : strlen(value);

      memset(buf, 0, sizeof(buf));
      memcpy(buf, value, len < sizeof(buf) ? len : sizeof(buf) - 1);
      len = strlen(buf);
      while (len > 0 && isspace((unsigned char)buf[len - 1]))
      {
         buf[--len] = '\0';
      }
      if (set(pgb, "host", buf, true, "listen_addr"))
      {
         return 1;
      }
      if (comma != NULL)
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "listen_addr has more than one address, pgagroal listens on one: %s is used", buf);
      }
   }

   /* port */
   value = value_of(pgb, "listen_port", "6432", &explicit);
   if (set(pgb, "port", value, explicit, "listen_port"))
   {
      return 1;
   }

   /* unix_socket_dir */
   value = value_of(pgb, "unix_socket_dir", "/tmp", &explicit);
   if (*value == '\0' || *value == '@')
   {
      pgagroal_migration_set(m, "unix_socket_dir", "/tmp");
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "unix_socket_dir = %s is not supported by pgagroal, which needs a directory: /tmp is used", value);
   }
   else if (set(pgb, "unix_socket_dir", value, explicit, "unix_socket_dir"))
   {
      return 1;
   }

   /* pipeline */
   value = value_of(pgb, "pool_mode", "session", &explicit);
   if (!strcmp(value, "session"))
   {
      if (set(pgb, "pipeline", value, explicit, "pool_mode"))
      {
         return 1;
      }
   }
   else if (!strcmp(value, "transaction"))
   {
      /* pgagroal's transaction pipeline needs users with passwords, and rules for them with
       * INITIAL_SIZE and MIN_SIZE > 0; pgbouncer's configuration has neither */
      warnx("pool_mode = transaction can't be converted: pgagroal's transaction pipeline needs a pgagroal_users.conf and a rule with INITIAL_SIZE and MIN_SIZE > 0 for each user");
      return 1;
   }
   else if (!strcmp(value, "statement"))
   {
      warnx("pool_mode = statement is not supported by pgagroal");
      return 1;
   }
   else
   {
      warnx("Invalid pool_mode: %s", value);
      return 1;
   }

   if (convert_time(pgb, "server_idle_timeout", "idle_timeout", "600") ||
       convert_time(pgb, "query_wait_timeout", "blocking_timeout", "120") ||
       convert_time(pgb, "client_login_timeout", "authentication_timeout", "60"))
   {
      return 1;
   }

   /* server_lifetime 0 means use a connection once in pgbouncer, and
    * no limit in pgagroal */
   value = value_of(pgb, "server_lifetime", "3600", &explicit);
   if (!strcmp(value, "0"))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_SKIPPED, "server_lifetime = 0 (use a connection once): pgagroal has no counterpart");
   }
   else if (convert_time(pgb, "server_lifetime", "max_connection_age", "3600"))
   {
      return 1;
   }

   if (convert_bool(pgb, "log_connections", "log_connections", "1") ||
       convert_bool(pgb, "log_disconnections", "log_disconnections", "1"))
   {
      return 1;
   }

   if (find(pgb, "tcp_keepalive") != NULL && convert_bool(pgb, "tcp_keepalive", "keep_alive", "1"))
   {
      return 1;
   }

   value = value_of(pgb, "server_reset_query", "DISCARD ALL", &explicit);
   if (*value == '\0')
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "server_reset_query is empty: pgagroal uses its default (DISCARD ALL)");
   }
   else if (explicit && set(pgb, "server_reset_query", value, true, "server_reset_query"))
   {
      return 1;
   }

   if (find(pgb, "server_reset_query_always") != NULL &&
       convert_bool(pgb, "server_reset_query_always", "server_reset_query_always", "0"))
   {
      return 1;
   }

   /* logging */
   value = value_of(pgb, "logfile", "", &explicit);
   if (*value != '\0')
   {
      pgagroal_migration_set(m, "log_type", "file");
      if (set(pgb, "log_path", value, true, "logfile"))
      {
         return 1;
      }
   }
   else if (as_bool(value_of(pgb, "syslog", "0", NULL)))
   {
      if (set(pgb, "log_type", "syslog", true, "syslog"))
      {
         return 1;
      }
   }
   else
   {
      pgagroal_migration_set(m, "log_type", "console");
   }

   value = value_of(pgb, "verbose", "0", &explicit);
   if (as_int(value, &verbose) || verbose < 0)
   {
      warnx("Invalid verbose: %s", value);
      return 1;
   }
   if (verbose == 0)
   {
      pgagroal_migration_set(m, "log_level", "info");
   }
   else
   {
      pgagroal_snprintf(buf, sizeof(buf), "debug%d", verbose > 5 ? 5 : verbose);
      if (set(pgb, "log_level", buf, true, "verbose"))
      {
         return 1;
      }
   }

   value = value_of(pgb, "pidfile", "", &explicit);
   if (*value != '\0' && set(pgb, "pidfile", value, true, "pidfile"))
   {
      return 1;
   }

   /* TLS towards the clients */
   value = value_of(pgb, "client_tls_sslmode", "disable", &explicit);
   if (strcmp(value, "disable"))
   {
      char* key_file = value_of(pgb, "client_tls_key_file", "", NULL);
      char* cert_file = value_of(pgb, "client_tls_cert_file", "", NULL);
      char* ca_file = value_of(pgb, "client_tls_ca_file", "", NULL);

      if (*key_file == '\0' || *cert_file == '\0')
      {
         warnx("client_tls_sslmode = %s needs client_tls_key_file and client_tls_cert_file", value);
         return 1;
      }

      if (set(pgb, "tls", "on", true, "client_tls_sslmode") ||
          set(pgb, "tls_key_file", key_file, true, "client_tls_key_file") ||
          set(pgb, "tls_cert_file", cert_file, true, "client_tls_cert_file"))
      {
         return 1;
      }

      if (*ca_file != '\0' && set(pgb, "tls_ca_file", ca_file, true, "client_tls_ca_file"))
      {
         return 1;
      }

      if (!strcmp(value, "verify-ca") || !strcmp(value, "verify-full"))
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "client_tls_sslmode = %s: pgagroal checks client certificates with the cert method in pgagroal_hba.conf, which needs a users file", value);
      }
   }

   return 0;
}

static int
convert_server(struct pgbouncer* pgb)
{
   struct migration* m = pgb->migration;
   char* default_host = value_of(pgb, "unix_socket_dir", "/tmp", NULL);
   char host[MISC_LENGTH];
   char* first = NULL;
   int port = 0;
   bool found = false;

   if (pgb->number_of_databases == 0)
   {
      warnx("pgbouncer.ini has no [databases] entry");
      return 1;
   }

   for (int i = 0; i < pgb->number_of_databases; i++)
   {
      struct pgbouncer_database* db = &pgb->databases[i];
      char* h = db->host[0] != '\0' ? db->host : default_host;
      int p = db->port > 0 ? db->port : 5432;

      if (strchr(h, ',') != NULL)
      {
         warnx("[databases] %s: pgagroal can't spread one database over several hosts (%s)", db->name, h);
         return 1;
      }

      if (!found)
      {
         if (copy(host, sizeof(host), h))
         {
            warnx("[databases] %s: The host is too long", db->name);
            return 1;
         }
         first = db->name;
         port = p;
         found = true;
      }
      else if (strcmp(host, h) || port != p)
      {
         warnx("[databases] %s uses %s:%d and %s uses %s:%d: pgagroal sends all databases to one server",
               first, host, port, db->name, h, p);
         return 1;
      }
   }

   if (pgagroal_migration_add_server(m, "primary", host, port, false))
   {
      warnx("[databases] The server host is too long: %s", host);
      return 1;
   }

   pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "[databases] host = %s port = %d -> [primary] host = %s, port = %d", host, port, host, port);

   if (host[0] == '/')
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "[primary] host = %s is a Unix socket directory, which pgagroal can't reach until #1119 is fixed", host);
   }

   return 0;
}

static int
convert_limits(struct pgbouncer* pgb)
{
   struct migration* m = pgb->migration;
   char buf[32];
   int default_pool_size = 20;
   int global_max_db = 0;
   int total = 0;
   bool from_pool_size = false;
   char* value = NULL;

   value = value_of(pgb, "default_pool_size", "20", NULL);
   if (as_int(value, &default_pool_size) || default_pool_size <= 0)
   {
      warnx("Invalid default_pool_size: %s", value);
      return 1;
   }

   value = value_of(pgb, "max_db_connections", "0", NULL);
   if (as_int(value, &global_max_db) || global_max_db < 0)
   {
      warnx("Invalid max_db_connections: %s", value);
      return 1;
   }

   for (int i = 0; i < pgb->number_of_databases; i++)
   {
      struct pgbouncer_database* db = &pgb->databases[i];
      struct migration_limit* limit = NULL;
      char* real = db->dbname[0] != '\0' ? db->dbname : db->name;
      int size;

      if (!strcmp(db->name, "*"))
      {
         total += db->max_db_connections > 0 ? db->max_db_connections : (global_max_db > 0 ? global_max_db : (db->pool_size > 0 ? db->pool_size : default_pool_size));
         pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "[databases] * (fallback): no rule, every database is allowed");
         continue;
      }

      if (db->max_db_connections > 0)
      {
         size = db->max_db_connections;
      }
      else if (global_max_db > 0)
      {
         size = global_max_db;
      }
      else
      {
         size = db->pool_size >= 0 ? db->pool_size : default_pool_size;
         from_pool_size = true;
      }

      if (size == 0)
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_SKIPPED, "[databases] %s: pool size 0, no rule", db->name);
         continue;
      }

      /* Several pgbouncer names for one database become aliases of one rule */
      for (int j = 0; limit == NULL && j < m->number_of_limits; j++)
      {
         if (!strcmp(m->limits[j].database, real) && !strcmp(m->limits[j].username, "all"))
         {
            limit = &m->limits[j];
         }
      }

      if (limit == NULL)
      {
         limit = pgagroal_migration_add_limit(m, real, "all", 0);
         if (limit == NULL)
         {
            warnx("[databases] %s: More than %d rules", db->name, NUMBER_OF_LIMITS);
            return 1;
         }
      }

      limit->max_size += size;
      total += size;

      if (strcmp(db->name, real))
      {
         if (limit->aliases_count >= MAX_ALIASES)
         {
            warnx("[databases] %s: More than %d names for database %s", db->name, MAX_ALIASES, real);
            return 1;
         }
         memcpy(limit->aliases[limit->aliases_count++], db->name, strlen(db->name) + 1);
         pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "[databases] %s = dbname=%s -> alias %s of %s, %d connections", db->name, real, db->name, real, size);
      }
      else
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "[databases] %s -> %s all %d", db->name, real, size);
      }
   }

   for (int i = 0; i < pgb->number_of_users; i++)
   {
      struct pgbouncer_user* user = &pgb->users[i];

      if (user->max_user_connections <= 0)
      {
         continue;
      }

      if (pgagroal_migration_add_limit(m, "all", user->name, user->max_user_connections) == NULL)
      {
         warnx("[users] %s: More than %d rules", user->name, NUMBER_OF_LIMITS);
         return 1;
      }

      total += user->max_user_connections;
      pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "[users] %s max_user_connections = %d -> all %s %d", user->name, user->max_user_connections, user->name, user->max_user_connections);
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "[users] %s: pgagroal uses the most specific rule only, so %s's connections no longer count against the database rules", user->name, user->name);
   }

   if (from_pool_size)
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "pgbouncer's pool_size counts per database and user, pgagroal's rule counts per database for all users together");
   }

   if (total <= 0)
   {
      total = default_pool_size;
   }

   if (total > PGBOUNCER_MAX_CONNECTIONS)
   {
      warnx("The pools add up to %d connections, pgagroal supports %d", total, PGBOUNCER_MAX_CONNECTIONS);
      return 1;
   }

   pgagroal_snprintf(buf, sizeof(buf), "%d", total);
   pgagroal_migration_set(m, "max_connections", buf);
   pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "max_connections = %d (the sum of the pools)", total);

   return 0;
}

static int
convert_hba(struct pgbouncer* pgb)
{
   struct migration* m = pgb->migration;
   char* auth_type = value_of(pgb, "auth_type", "md5", NULL);
   char* sslmode = value_of(pgb, "client_tls_sslmode", "disable", NULL);
   char* type = "host";

   if (!strcmp(sslmode, "require") || !strcmp(sslmode, "verify-ca") || !strcmp(sslmode, "verify-full"))
   {
      type = "hostssl";
   }

   /* Without a pgagroal_users.conf pgagroal hands the authentication to
    * PostgreSQL, whatever pgbouncer did */
   if (pgagroal_migration_add_hba(m, type, "all", "all", "all", "all"))
   {
      return 1;
   }

   pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "auth_type = %s -> %s all all all all (PostgreSQL authenticates the clients)", auth_type, type);

   if (!strcmp(auth_type, "md5"))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "auth_type = md5: pgagroal doesn't support MD5, PostgreSQL must use scram-sha-256 or trust");
   }
   else if (!strcmp(auth_type, "trust") || !strcmp(auth_type, "any"))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "auth_type = %s: pgbouncer logged in for the clients, now PostgreSQL asks them for their password", auth_type);
   }
   else if (strcmp(auth_type, "scram-sha-256") && strcmp(auth_type, "plain"))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "auth_type = %s is not converted, PostgreSQL's pg_hba.conf decides", auth_type);
   }

   return 0;
}

static bool
is_handled(char* key)
{
   char* handled[] = {
      "listen_addr", "listen_port", "unix_socket_dir", "pool_mode",
      "server_idle_timeout", "query_wait_timeout", "client_login_timeout",
      "server_lifetime", "log_connections", "log_disconnections",
      "tcp_keepalive", "server_reset_query", "server_reset_query_always",
      "logfile", "syslog", "verbose", "pidfile", "client_tls_sslmode",
      "client_tls_key_file", "client_tls_cert_file", "client_tls_ca_file",
      "default_pool_size", "max_db_connections", "auth_type"};

   for (size_t i = 0; i < sizeof(handled) / sizeof(handled[0]); i++)
   {
      if (!strcmp(handled[i], key))
      {
         return true;
      }
   }

   return false;
}

static void
report_unconverted(struct pgbouncer* pgb)
{
   for (int i = 0; i < pgb->number_of_settings; i++)
   {
      struct pgbouncer_setting* setting = &pgb->settings[i];
      char* reason = "unknown setting";

      if (is_handled(setting->key))
      {
         continue;
      }

      for (size_t j = 0; j < sizeof(skipped) / sizeof(skipped[0]); j++)
      {
         if (!strcmp(skipped[j].key, setting->key))
         {
            reason = skipped[j].reason;
         }
      }

      pgagroal_migration_message(pgb->migration, MIGRATION_MESSAGE_SKIPPED, "%s = %s: %s", setting->key, setting->value, reason);
   }
}
