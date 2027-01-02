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

/* pgagroal */
#include <pgagroal.h>
#include <migration.h>
#include <utils.h>

/* system */
#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PGPOOL_MAX_SETTINGS    512
#define PGPOOL_MAX_BACKENDS    128
#define PGPOOL_MAX_CONNECTIONS 10000
#define PGPOOL_HBA_FILE        "pool_hba.conf"
#define PGPOOL_LINE_LENGTH     8192
#define PGPOOL_MAX_LIST        16

/** @struct pgpool_setting
 * A key of pgpool.conf
 */
struct pgpool_setting
{
   char key[MISC_LENGTH];              /**< The key */
   char value[MIGRATION_VALUE_LENGTH]; /**< The value, without quotes */
   int lineno;                         /**< The line */
};

/** @struct pgpool
 * What was read from pgpool.conf
 */
struct pgpool
{
   struct migration* migration;                         /**< The result */
   char directory[MAX_PATH];                            /**< The directory of pgpool.conf */
   struct pgpool_setting settings[PGPOOL_MAX_SETTINGS]; /**< The settings */
   int number_of_settings;                              /**< The number of settings */
};

/** @struct pgpool_skip
 * pgpool settings, by prefix, that have no pgagroal counterpart
 */
struct pgpool_skip
{
   char* prefix; /**< The key, or the start of the keys */
   char* reason; /**< Why it isn't converted */
};

// clang-format off
static struct pgpool_skip skipped[] =
{
   {"backend_weight", "pgagroal has no load balancing, all queries go to the primary"},
   {"backend_data_directory", "used by pgpool's online recovery, pgagroal has no counterpart"},
   {"load_balance_mode", "pgagroal has no load balancing, all queries go to the primary"},
   {"statement_level_load_balance", "pgagroal has no load balancing"},
   {"disable_load_balance_on_write", "pgagroal has no load balancing"},
   {"read_only_function_list", "pgagroal has no load balancing"},
   {"write_function_list", "pgagroal has no load balancing"},
   {"primary_routing_query_pattern_list", "pgagroal has no load balancing"},
   {"user_redirect_preference_list", "pgagroal has no load balancing"},
   {"database_redirect_preference_list", "pgagroal has no load balancing"},
   {"app_name_redirect_preference_list", "pgagroal has no load balancing"},
   {"allow_sql_comments", "pgagroal has no load balancing"},
   {"dml_adaptive_object_relationship_list", "pgagroal has no load balancing"},
   {"track_table_mutation", "pgagroal has no load balancing"},
   {"ignore_leading_white_space", "pgagroal has no load balancing"},
   {"sr_check_", "pgagroal has no replication delay check"},
   {"replication_delay_source", "pgagroal has no replication delay check"},
   {"delay_threshold", "pgagroal has no replication delay check"},
   {"prefer_lower_delay_standby", "pgagroal has no replication delay check"},
   {"log_standby_delay", "pgagroal has no replication delay check"},
   {"follow_primary_command", "pgagroal runs failover_script only, with other arguments"},
   {"failover_command", "pgagroal's failover_script gets 4 arguments (old and new primary host and port), pgpool's %-placeholders can't be converted"},
   {"failback_command", "pgagroal has no counterpart"},
   {"failover_on_backend_error", "pgagroal has no counterpart"},
   {"failover_on_backend_shutdown", "pgagroal has no counterpart"},
   {"detach_false_primary", "pgagroal has no counterpart"},
   {"search_primary_node_timeout", "pgagroal has no counterpart"},
   {"auto_failback", "pgagroal has no counterpart"},
   {"use_watchdog", "pgagroal has no watchdog"},
   {"wd_", "pgagroal has no watchdog"},
   {"heartbeat_", "pgagroal has no watchdog"},
   {"trusted_server", "pgagroal has no watchdog"},
   {"delegate_ip", "pgagroal has no watchdog"},
   {"if_cmd_path", "pgagroal has no watchdog"},
   {"if_up_cmd", "pgagroal has no watchdog"},
   {"if_down_cmd", "pgagroal has no watchdog"},
   {"arping_", "pgagroal has no watchdog"},
   {"ping_path", "pgagroal has no watchdog"},
   {"clear_memqcache_on_escalation", "pgagroal has no watchdog"},
   {"failover_when_quorum_exists", "pgagroal has no watchdog"},
   {"failover_require_consensus", "pgagroal has no watchdog"},
   {"allow_multiple_failover_requests_from_node", "pgagroal has no watchdog"},
   {"enable_consensus_with_half_votes", "pgagroal has no watchdog"},
   {"hostname", "pgagroal has no watchdog"},
   {"pgpool_port", "pgagroal has no watchdog"},
   {"memory_cache_enabled", "pgagroal has no query cache"},
   {"memqcache_", "pgagroal has no query cache"},
   {"cache_safe_memqcache_table_list", "pgagroal has no query cache"},
   {"cache_unsafe_memqcache_table_list", "pgagroal has no query cache"},
   {"recovery_", "pgagroal has no online recovery"},
   {"client_idle_limit_in_recovery", "pgagroal has no online recovery"},
   {"relcache_", "pgagroal doesn't parse queries"},
   {"enable_shared_relcache", "pgagroal doesn't parse queries"},
   {"check_temp_table", "pgagroal doesn't parse queries"},
   {"check_unlogged_table", "pgagroal doesn't parse queries"},
   {"pcp_", "pgagroal is managed with pgagroal-cli"},
   {"process_management_", "pgagroal forks a process for each client"},
   {"min_spare_children", "pgagroal forks a process for each client"},
   {"max_spare_children", "pgagroal forks a process for each client"},
   {"child_life_time", "pgagroal forks a process for each client"},
   {"child_max_connections", "pgagroal forks a process for each client"},
   {"serialize_accept", "pgagroal has no counterpart"},
   {"reserved_connections", "pgagroal has no counterpart"},
   {"max_pool", "pgpool's cached connections per child; max_connections comes from num_init_children"},
   {"unix_socket_group", "pgagroal has no counterpart"},
   {"unix_socket_permissions", "pgagroal has no counterpart"},
   {"allow_clear_text_frontend_auth", "pgagroal has no counterpart"},
   {"pool_passwd", "pgagroal_users.conf is not generated yet, authentication is passed through to PostgreSQL"},
   {"ssl_ciphers", "pgagroal uses OpenSSL's defaults"},
   {"ssl_prefer_server_ciphers", "pgagroal uses OpenSSL's defaults"},
   {"ssl_ecdh_curve", "pgagroal uses OpenSSL's defaults"},
   {"ssl_dh_params_file", "pgagroal uses OpenSSL's defaults"},
   {"ssl_passphrase_command", "pgagroal has no counterpart"},
   {"ssl_ca_cert_dir", "pgagroal has no counterpart"},
   {"log_line_prefix", "pgpool's escapes differ from pgagroal's strftime() format"},
   {"log_error_verbosity", "pgagroal has no counterpart"},
   {"client_min_messages", "pgagroal has no counterpart"},
   {"log_statement", "pgagroal doesn't log statements"},
   {"log_per_node_statement", "pgagroal doesn't log statements"},
   {"notice_per_node_statement", "pgagroal doesn't log statements"},
   {"log_client_messages", "pgagroal doesn't log statements"},
   {"log_backend_messages", "pgagroal doesn't log statements"},
   {"log_hostname", "pgagroal has no counterpart"},
   {"log_pcp_processes", "pgagroal has no counterpart"},
   {"log_file_mode", "pgagroal has no counterpart"},
   {"log_truncate_on_rotation", "pgagroal has no counterpart"},
   {"syslog_facility", "pgagroal has no counterpart"},
   {"syslog_ident", "pgagroal has no counterpart"},
   {"work_dir", "pgagroal has no counterpart"},
   {"connect_timeout", "pgagroal has no counterpart"},
   {"health_check_password", "pgagroal takes the password from pgagroal_users.conf"},
   {"health_check_database", "pgagroal uses health_check_user as the database"},
   {"health_check_max_retries", "pgagroal has no counterpart"},
   {"health_check_retry_delay", "pgagroal has no counterpart"},
   {"replicate_select", "used in native replication mode only"},
   {"insert_lock", "used in native replication mode only"},
   {"lobj_lock_table", "used in native replication mode only"},
   {"replication_stop_on_mismatch", "used in native replication mode only"},
   {"failover_if_affected_tuples_mismatch", "used in native replication mode only"},
};
// clang-format on

static int on_entry(void* data, char* section, char* key, char* value, char* file, int lineno);
static int parse_value(char* raw, char* value, size_t size);
static struct pgpool_setting* find(struct pgpool* pp, char* key);
static char* value_of(struct pgpool* pp, char* key, char* default_value, bool* set);
static int as_int(char* str, int* result);
static int as_number(char* str, double unit, double* result, char** rest);
static int as_seconds(char* str, double unit, int* result);
static bool as_bool(char* str);
static int first_of_list(char* list, char* result, size_t size, bool* more);
static int split_list(char* list, char items[PGPOOL_MAX_LIST][MISC_LENGTH], int* count);
static int set(struct pgpool* pp, char* pgagroal_key, char* value, bool explicit, char* key);
static int set_path(struct pgpool* pp, char* pgagroal_key, char* key);
static int convert_mode(struct pgpool* pp);
static int convert_main(struct pgpool* pp);
static int convert_logging(struct pgpool* pp);
static int convert_health_check(struct pgpool* pp);
static int convert_reset_query(struct pgpool* pp);
static int convert_backends(struct pgpool* pp);
static int convert_hba(struct pgpool* pp);
static int convert_hba_line(struct pgpool* pp, char* line, char* file, int lineno);
static int mask_to_bits(char* mask);
static bool is_handled(char* key);
static void report_unconverted(struct pgpool* pp);

int
pgagroal_migration_pgpool(char* path, struct migration* migration)
{
   struct pgpool* pp = NULL;
   char copy[MAX_PATH];
   char* directory = NULL;
   int ret = 1;

   pp = (struct pgpool*)calloc(1, sizeof(struct pgpool));
   if (pp == NULL)
   {
      warnx("Out of memory");
      return 1;
   }

   pp->migration = migration;

   if (strlen(path) >= sizeof(copy))
   {
      warnx("The path is too long: %s", path);
      goto done;
   }
   memcpy(copy, path, strlen(path) + 1);
   /* dirname() may change copy, so call it once */
   directory = dirname(copy);
   memcpy(pp->directory, directory, strlen(directory) + 1);

   if (pgagroal_migration_read_ini(path, on_entry, pp))
   {
      goto done;
   }

   if (convert_mode(pp) || convert_backends(pp) || convert_main(pp) ||
       convert_logging(pp) || convert_health_check(pp) ||
       convert_reset_query(pp) || convert_hba(pp))
   {
      goto done;
   }

   report_unconverted(pp);

   ret = 0;

done:

   free(pp);

   return ret;
}

static int
on_entry(void* data, char* section, char* key, char* value, char* file, int lineno)
{
   struct pgpool* pp = (struct pgpool*)data;
   struct pgpool_setting* setting = NULL;
   char v[MIGRATION_VALUE_LENGTH];

   if (section[0] != '\0')
   {
      warnx("%s:%d: pgpool.conf has no sections: [%s]", file, lineno, section);
      return 1;
   }

   if (strlen(key) >= MISC_LENGTH)
   {
      warnx("%s:%d: The key is too long", file, lineno);
      return 1;
   }

   if (parse_value(value, v, sizeof(v)))
   {
      warnx("%s:%d: Invalid value for %s: %s", file, lineno, key, value);
      return 1;
   }

   /* A later line wins, as in pgpool */
   setting = find(pp, key);
   if (setting == NULL)
   {
      if (pp->number_of_settings >= PGPOOL_MAX_SETTINGS)
      {
         warnx("%s:%d: Too many settings", file, lineno);
         return 1;
      }
      setting = &pp->settings[pp->number_of_settings++];
   }

   memset(setting, 0, sizeof(struct pgpool_setting));
   memcpy(setting->key, key, strlen(key));
   memcpy(setting->value, v, strlen(v));
   setting->lineno = lineno;

   return 0;
}

/*
 * A pgpool value is 'quoted' ('' is a quote) or a bare word, and may be
 * followed by a # comment
 */
static int
parse_value(char* raw, char* value, size_t size)
{
   char* p = raw;
   size_t v = 0;

   memset(value, 0, size);

   if (*p == '\'')
   {
      p++;
      while (true)
      {
         if (*p == '\0')
         {
            return 1;
         }
         if (*p == '\'')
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
         if (v + 1 >= size)
         {
            return 1;
         }
         value[v++] = *p++;
      }

      while (*p != '\0' && isspace((unsigned char)*p))
      {
         p++;
      }

      return *p != '\0' && *p != '#';
   }

   while (*p != '\0' && *p != '#')
   {
      if (v + 1 >= size)
      {
         return 1;
      }
      value[v++] = *p++;
   }

   while (v > 0 && isspace((unsigned char)value[v - 1]))
   {
      value[--v] = '\0';
   }

   return 0;
}

static struct pgpool_setting*
find(struct pgpool* pp, char* key)
{
   for (int i = 0; i < pp->number_of_settings; i++)
   {
      if (!strcmp(pp->settings[i].key, key))
      {
         return &pp->settings[i];
      }
   }

   return NULL;
}

static char*
value_of(struct pgpool* pp, char* key, char* default_value, bool* set)
{
   struct pgpool_setting* setting = find(pp, key);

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
 * A number with an optional unit, as in PostgreSQL. unit is the factor of
 * a number without a unit; rest gets the unit
 */
static int
as_number(char* str, double unit, double* result, char** rest)
{
   char* end = NULL;
   double d;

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

   *rest = end;
   *result = *end == '\0' ? d * unit : d;

   return 0;
}

/*
 * A pgpool time in whole seconds. unit is the number of seconds of a value
 * without a unit (1 for most settings, 60 for log_rotation_age)
 */
static int
as_seconds(char* str, double unit, int* result)
{
   char* rest = NULL;
   double d;

   if (as_number(str, unit, &d, &rest))
   {
      return 1;
   }

   if (*rest == '\0' || !strcmp(rest, "s"))
   {
      /* d is already in seconds, or had no unit */
   }
   else if (!strcmp(rest, "ms"))
   {
      d /= 1000.0;
   }
   else if (!strcmp(rest, "min"))
   {
      d *= 60.0;
   }
   else if (!strcmp(rest, "h"))
   {
      d *= 3600.0;
   }
   else if (!strcmp(rest, "d"))
   {
      d *= 86400.0;
   }
   else
   {
      return 1;
   }

   if (d > INT_MAX)
   {
      return 1;
   }

   /* Round a fraction up, so a timeout never becomes 0 (= disabled) */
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
   return !strcasecmp(str, "on") || !strcasecmp(str, "true") || !strcasecmp(str, "yes") ||
          !strcasecmp(str, "1") || !strcasecmp(str, "t") || !strcasecmp(str, "y");
}

static int
first_of_list(char* list, char* result, size_t size, bool* more)
{
   char items[PGPOOL_MAX_LIST][MISC_LENGTH];
   int count = 0;

   *more = false;
   memset(result, 0, size);

   if (split_list(list, items, &count) || count == 0 || strlen(items[0]) >= size)
   {
      return 1;
   }

   memcpy(result, items[0], strlen(items[0]));
   *more = count > 1;

   return 0;
}

static int
split_list(char* list, char items[PGPOOL_MAX_LIST][MISC_LENGTH], int* count)
{
   char* p = list;

   *count = 0;

   while (*p != '\0')
   {
      char* start = NULL;
      size_t len;

      while (*p == ',' || isspace((unsigned char)*p))
      {
         p++;
      }
      if (*p == '\0')
      {
         break;
      }

      start = p;
      while (*p != '\0' && *p != ',')
      {
         p++;
      }

      len = (size_t)(p - start);
      while (len > 0 && isspace((unsigned char)start[len - 1]))
      {
         len--;
      }

      if (*count >= PGPOOL_MAX_LIST || len >= MISC_LENGTH)
      {
         return 1;
      }

      memset(items[*count], 0, MISC_LENGTH);
      memcpy(items[*count], start, len);
      (*count)++;
   }

   return 0;
}

static int
set(struct pgpool* pp, char* pgagroal_key, char* value, bool explicit, char* key)
{
   if (pgagroal_migration_set(pp->migration, pgagroal_key, value))
   {
      warnx("Could not set %s", pgagroal_key);
      return 1;
   }

   if (explicit)
   {
      pgagroal_migration_message(pp->migration, MIGRATION_MESSAGE_CONVERTED, "%s = %s -> %s = %s", key, value_of(pp, key, "", NULL), pgagroal_key, value);
   }
   else
   {
      pgagroal_migration_message(pp->migration, MIGRATION_MESSAGE_DEFAULT, "%s = %s (pgpool's default for %s)", pgagroal_key, value, key);
   }

   return 0;
}

/*
 * pgpool reads a relative path from the directory of pgpool.conf
 */
static int
set_path(struct pgpool* pp, char* pgagroal_key, char* key)
{
   char* value = value_of(pp, key, "", NULL);
   char path[MAX_PATH];

   if (*value == '\0')
   {
      return 0;
   }

   if (value[0] == '/')
   {
      return set(pp, pgagroal_key, value, true, key);
   }

   if (pgagroal_snprintf(path, sizeof(path), "%s/%s", pp->directory, value) >= (int)sizeof(path))
   {
      warnx("The path of %s is too long", key);
      return 1;
   }

   return set(pp, pgagroal_key, path, true, key);
}

static int
convert_mode(struct pgpool* pp)
{
   char* mode = value_of(pp, "backend_clustering_mode", "streaming_replication", NULL);

   /* pgpool before 4.2 */
   if (as_bool(value_of(pp, "replication_mode", "off", NULL)))
   {
      mode = "native_replication";
   }

   if (!strcmp(mode, "native_replication") || !strcmp(mode, "snapshot_isolation"))
   {
      warnx("backend_clustering_mode = %s can't be converted: pgpool writes to every node, pgagroal sends all queries to the primary", mode);
      return 1;
   }

   if (strcmp(mode, "streaming_replication") && strcmp(mode, "logical_replication") &&
       strcmp(mode, "slony") && strcmp(mode, "raw"))
   {
      warnx("Invalid backend_clustering_mode: %s", mode);
      return 1;
   }

   pgagroal_migration_message(pp->migration, MIGRATION_MESSAGE_CONVERTED, "backend_clustering_mode = %s: pgagroal sends all queries to the primary", mode);

   return 0;
}

static int
convert_backends(struct pgpool* pp)
{
   struct migration* m = pp->migration;
   char key[MISC_LENGTH];
   char name[MISC_LENGTH];
   int primary = -1;
   int first = -1;
   int count = 0;

   /* The node with ALWAYS_PRIMARY, or else the first one, is the primary */
   for (int n = 0; n < PGPOOL_MAX_BACKENDS; n++)
   {
      pgagroal_snprintf(key, sizeof(key), "backend_hostname%d", n);
      if (find(pp, key) == NULL)
      {
         continue;
      }

      if (first == -1)
      {
         first = n;
      }

      pgagroal_snprintf(key, sizeof(key), "backend_flag%d", n);
      if (strstr(value_of(pp, key, "", NULL), "ALWAYS_PRIMARY") != NULL)
      {
         if (primary != -1)
         {
            warnx("backend_flag%d and backend_flag%d both have ALWAYS_PRIMARY", primary, n);
            return 1;
         }
         primary = n;
      }
   }

   if (first == -1)
   {
      warnx("No backend_hostname0 (or other backend) is defined");
      return 1;
   }

   if (primary == -1)
   {
      primary = first;
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "No backend has ALWAYS_PRIMARY (pgpool finds the primary when it runs): backend %d is written with primary = on", primary);
   }

   for (int n = 0; n < PGPOOL_MAX_BACKENDS; n++)
   {
      char* host = NULL;
      char* app = NULL;
      char* flag = NULL;
      int port = 5432;
      bool valid_name = true;

      pgagroal_snprintf(key, sizeof(key), "backend_hostname%d", n);
      host = value_of(pp, key, NULL, NULL);
      if (host == NULL)
      {
         continue;
      }

      if (*host == '\0')
      {
         /* pgpool then connects through the Unix socket in /tmp */
         host = "/tmp";
      }

      pgagroal_snprintf(key, sizeof(key), "backend_port%d", n);
      if (find(pp, key) != NULL && (as_int(value_of(pp, key, "", NULL), &port) || port <= 0 || port > 65535))
      {
         warnx("Invalid %s: %s", key, value_of(pp, key, "", NULL));
         return 1;
      }

      /* The section is named after backend_application_nameN if it can be */
      pgagroal_snprintf(key, sizeof(key), "backend_application_name%d", n);
      app = value_of(pp, key, "", NULL);
      for (char* c = app; *c != '\0'; c++)
      {
         if (!isalnum((unsigned char)*c) && *c != '_' && *c != '-')
         {
            valid_name = false;
         }
      }
      if (*app == '\0' || !valid_name || strlen(app) >= sizeof(name) || !strcmp(app, "pgagroal"))
      {
         pgagroal_snprintf(name, sizeof(name), "server%d", n);
      }
      else
      {
         pgagroal_snprintf(name, sizeof(name), "%s", app);
      }

      for (int i = 0; i < m->number_of_servers; i++)
      {
         if (!strcmp(m->servers[i].name, name))
         {
            pgagroal_snprintf(name, sizeof(name), "server%d", n);
         }

         if (!strcmp(m->servers[i].host, host) && m->servers[i].port == port)
         {
            warnx("backend %d and [%s] are both %s:%d", n, m->servers[i].name, host, port);
            return 1;
         }
      }

      if (pgagroal_migration_add_server(m, name, host, port, n == primary))
      {
         warnx("backend %d can't be added: more than %d servers, or the host is too long", n, NUMBER_OF_SERVERS);
         return 1;
      }
      count++;

      pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "backend %d = %s:%d -> [%s]%s", n, host, port, name, n == primary ? " primary = on" : "");

      if (host[0] == '/')
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "[%s] host = %s is a Unix socket directory, which pgagroal can't reach until #1119 is fixed", name, host);
      }

      pgagroal_snprintf(key, sizeof(key), "backend_flag%d", n);
      flag = value_of(pp, key, "", NULL);
      if (strstr(flag, "DISALLOW_TO_FAILOVER") != NULL)
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "backend_flag%d = %s: pgagroal has no per-server failover setting", n, flag);
      }
   }

   if (count > 2)
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "%d standbys: they share the primary's system_identifier, so at startup pgagroal keeps one of them (startup_validation = try) or stops (on)", count - 1);
   }

   if (count > 1 && as_bool(value_of(pp, "load_balance_mode", "on", NULL)))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "load_balance_mode = on: pgagroal has no load balancing, reads that went to the standbys now go to the primary");
   }

   return 0;
}

static int
convert_main(struct pgpool* pp)
{
   struct migration* m = pp->migration;
   bool explicit = false;
   bool more = false;
   char* value = NULL;
   char buf[MIGRATION_VALUE_LENGTH];
   int n = 0;
   int children = 0;

   /* pgpool pools connections for whole sessions */
   pgagroal_migration_set(m, "pipeline", "session");
   pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "pipeline = session (pgpool pools connections for whole sessions)");

   /* host */
   value = value_of(pp, "listen_addresses", "localhost", &explicit);
   if (first_of_list(value, buf, sizeof(buf), &more))
   {
      pgagroal_migration_set(m, "host", "localhost");
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "listen_addresses = '%s' (pgpool then only listens on its Unix socket), pgagroal needs a host: localhost is used", value);
   }
   else
   {
      if (set(pp, "host", buf, explicit, "listen_addresses"))
      {
         return 1;
      }
      if (more)
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "listen_addresses has more than one address, pgagroal listens on one: %s is used", buf);
      }
   }

   /* port */
   value = value_of(pp, "port", "9999", &explicit);
   if (as_int(value, &n) || n <= 0 || n > 65535)
   {
      warnx("Invalid port: %s", value);
      return 1;
   }
   if (set(pp, "port", value, explicit, "port"))
   {
      return 1;
   }

   /* unix_socket_dir */
   value = value_of(pp, "unix_socket_directories", "/tmp", &explicit);
   if (first_of_list(value, buf, sizeof(buf), &more))
   {
      pgagroal_migration_set(m, "unix_socket_dir", "/tmp");
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "unix_socket_directories = '%s', pgagroal needs a directory: /tmp is used", value);
   }
   else
   {
      if (set(pp, "unix_socket_dir", buf, explicit, "unix_socket_directories"))
      {
         return 1;
      }
      if (more)
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "unix_socket_directories has more than one directory, pgagroal uses one: %s", buf);
      }
   }

   /* max_connections: pgpool serves at most num_init_children clients at once */
   value = value_of(pp, "num_init_children", "32", &explicit);
   if (as_int(value, &children) || children <= 0)
   {
      warnx("Invalid num_init_children: %s", value);
      return 1;
   }
   if (children > PGPOOL_MAX_CONNECTIONS)
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "num_init_children = %d is more than pgagroal's maximum: max_connections = %d", children, PGPOOL_MAX_CONNECTIONS);
      children = PGPOOL_MAX_CONNECTIONS;
   }
   pgagroal_snprintf(buf, sizeof(buf), "%d", children);
   if (set(pp, "max_connections", buf, explicit, "num_init_children"))
   {
      return 1;
   }

   value = value_of(pp, "listen_backlog_multiplier", "2", &explicit);
   if (explicit)
   {
      if (as_int(value, &n) || n <= 0)
      {
         warnx("Invalid listen_backlog_multiplier: %s", value);
         return 1;
      }
      pgagroal_snprintf(buf, sizeof(buf), "%d", children * n);
      if (set(pp, "backlog", buf, true, "listen_backlog_multiplier"))
      {
         return 1;
      }
   }

   if (!as_bool(value_of(pp, "connection_cache", "on", NULL)))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "connection_cache = off: pgagroal always keeps server connections in its pool");
   }

   /* connection_life_time ends cached (idle) connections */
   value = value_of(pp, "connection_life_time", "0", &explicit);
   if (as_seconds(value, 1.0, &n))
   {
      warnx("Invalid connection_life_time: %s", value);
      return 1;
   }
   if (n > 0)
   {
      pgagroal_snprintf(buf, sizeof(buf), "%d", n);
      if (set(pp, "idle_timeout", buf, true, "connection_life_time"))
      {
         return 1;
      }
   }

   value = value_of(pp, "client_idle_limit", "0", &explicit);
   if (as_seconds(value, 1.0, &n))
   {
      warnx("Invalid client_idle_limit: %s", value);
      return 1;
   }
   if (n > 0)
   {
      pgagroal_snprintf(buf, sizeof(buf), "%d", n);
      if (set(pp, "disconnect_client", buf, true, "client_idle_limit"))
      {
         return 1;
      }
   }

   value = value_of(pp, "authentication_timeout", "1min", &explicit);
   if (as_seconds(value, 1.0, &n))
   {
      warnx("Invalid authentication_timeout: %s", value);
      return 1;
   }
   pgagroal_snprintf(buf, sizeof(buf), "%d", n);
   if (n > 0 && set(pp, "authentication_timeout", buf, explicit, "authentication_timeout"))
   {
      return 1;
   }

   value = value_of(pp, "pid_file_name", "", &explicit);
   if (explicit && *value != '\0' && set(pp, "pidfile", value, true, "pid_file_name"))
   {
      return 1;
   }

   /* TLS towards the clients */
   if (as_bool(value_of(pp, "ssl", "off", NULL)))
   {
      if (*value_of(pp, "ssl_key", "", NULL) == '\0' || *value_of(pp, "ssl_cert", "", NULL) == '\0')
      {
         warnx("ssl = on needs ssl_key and ssl_cert");
         return 1;
      }

      if (set(pp, "tls", "on", true, "ssl") ||
          set_path(pp, "tls_key_file", "ssl_key") ||
          set_path(pp, "tls_cert_file", "ssl_cert") ||
          set_path(pp, "tls_ca_file", "ssl_ca_cert") ||
          set_path(pp, "tls_crl_file", "ssl_crl_file"))
      {
         return 1;
      }
   }

   return 0;
}

static int
convert_logging(struct pgpool* pp)
{
   struct migration* m = pp->migration;
   bool explicit = false;
   char* value = NULL;
   char buf[MIGRATION_VALUE_LENGTH];
   char items[PGPOOL_MAX_LIST][MISC_LENGTH];
   int count = 0;
   bool to_stderr = false;
   bool to_syslog = false;
   char* level = NULL;
   int n = 0;

   value = value_of(pp, "log_destination", "stderr", &explicit);
   if (split_list(value, items, &count))
   {
      warnx("Invalid log_destination: %s", value);
      return 1;
   }
   for (int i = 0; i < count; i++)
   {
      if (!strcmp(items[i], "stderr"))
      {
         to_stderr = true;
      }
      else if (!strcmp(items[i], "syslog"))
      {
         to_syslog = true;
      }
      else
      {
         warnx("Invalid log_destination: %s", value);
         return 1;
      }
   }

   if (to_syslog && !to_stderr)
   {
      if (set(pp, "log_type", "syslog", true, "log_destination"))
      {
         return 1;
      }
   }
   else if (as_bool(value_of(pp, "logging_collector", "off", NULL)))
   {
      char* directory = value_of(pp, "log_directory", "/tmp/pgpool_logs", NULL);
      char* filename = value_of(pp, "log_filename", "pgpool-%Y-%m-%d_%H%M%S.log", NULL);

      if (pgagroal_snprintf(buf, sizeof(buf), "%s/%s", directory, filename) >= (int)sizeof(buf))
      {
         warnx("log_directory and log_filename are too long");
         return 1;
      }

      pgagroal_migration_set(m, "log_type", "file");
      pgagroal_migration_set(m, "log_path", buf);
      pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "logging_collector = on, log_directory = %s, log_filename = %s -> log_type = file, log_path = %s", directory, filename, buf);

      /* log_rotation_age is in minutes without a unit */
      value = value_of(pp, "log_rotation_age", "1d", &explicit);
      if (as_seconds(value, 60.0, &n))
      {
         warnx("Invalid log_rotation_age: %s", value);
         return 1;
      }
      pgagroal_snprintf(buf, sizeof(buf), "%d", n);
      if (n > 0 && set(pp, "log_rotation_age", buf, explicit, "log_rotation_age"))
      {
         return 1;
      }

      /* log_rotation_size is in kilobytes without a unit */
      value = value_of(pp, "log_rotation_size", "10MB", &explicit);
      {
         char* rest = NULL;
         double d;

         if (as_number(value, 1.0, &d, &rest) || d != (double)(long long)d)
         {
            warnx("Invalid log_rotation_size: %s", value);
            return 1;
         }

         if (*rest == '\0' || !strcmp(rest, "kB"))
         {
            pgagroal_snprintf(buf, sizeof(buf), "%lldK", (long long)d);
         }
         else if (!strcmp(rest, "MB"))
         {
            pgagroal_snprintf(buf, sizeof(buf), "%lldM", (long long)d);
         }
         else if (!strcmp(rest, "GB"))
         {
            pgagroal_snprintf(buf, sizeof(buf), "%lldG", (long long)d);
         }
         else
         {
            warnx("Invalid log_rotation_size: %s", value);
            return 1;
         }

         if (d > 0 && set(pp, "log_rotation_size", buf, explicit, "log_rotation_size"))
         {
            return 1;
         }
      }
   }
   else
   {
      pgagroal_migration_set(m, "log_type", "console");
      pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "log_destination = %s -> log_type = console", value_of(pp, "log_destination", "stderr", NULL));
      if (to_syslog)
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "log_destination = %s: pgagroal logs to one destination, the console is used", value_of(pp, "log_destination", "stderr", NULL));
      }
   }

   value = value_of(pp, "log_min_messages", "warning", &explicit);
   if (!strncasecmp(value, "debug", 5) && value[5] >= '1' && value[5] <= '5' && value[6] == '\0')
   {
      pgagroal_snprintf(buf, sizeof(buf), "debug%c", value[5]);
      level = buf;
   }
   else if (!strcasecmp(value, "info") || !strcasecmp(value, "notice") || !strcasecmp(value, "log"))
   {
      level = "info";
   }
   else if (!strcasecmp(value, "warning"))
   {
      level = "warn";
   }
   else if (!strcasecmp(value, "error"))
   {
      level = "error";
   }
   else if (!strcasecmp(value, "fatal") || !strcasecmp(value, "panic"))
   {
      level = "fatal";
   }
   else
   {
      warnx("Invalid log_min_messages: %s", value);
      return 1;
   }
   if (set(pp, "log_level", level, explicit, "log_min_messages"))
   {
      return 1;
   }

   if (find(pp, "log_connections") != NULL &&
       set(pp, "log_connections", as_bool(value_of(pp, "log_connections", "", NULL)) ? "on" : "off", true, "log_connections"))
   {
      return 1;
   }

   if (find(pp, "log_disconnections") != NULL &&
       set(pp, "log_disconnections", as_bool(value_of(pp, "log_disconnections", "", NULL)) ? "on" : "off", true, "log_disconnections"))
   {
      return 1;
   }

   return 0;
}

static int
convert_health_check(struct pgpool* pp)
{
   struct migration* m = pp->migration;
   bool explicit = false;
   char* value = NULL;
   char* user = NULL;
   char buf[32];
   int period = 0;
   int timeout = 0;

   value = value_of(pp, "health_check_period", "0", &explicit);
   if (as_seconds(value, 1.0, &period))
   {
      warnx("Invalid health_check_period: %s", value);
      return 1;
   }

   if (period == 0)
   {
      return 0;
   }

   /* pgagroal requires the user */
   user = value_of(pp, "health_check_user", "", NULL);
   if (*user == '\0')
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_SKIPPED, "health_check_period = %s: health_check_user is not set, which pgagroal requires", value);
      return 0;
   }

   pgagroal_snprintf(buf, sizeof(buf), "%d", period);
   if (set(pp, "health_check", "on", true, "health_check_period") ||
       set(pp, "health_check_period", buf, true, "health_check_period") ||
       set(pp, "health_check_user", user, true, "health_check_user"))
   {
      return 1;
   }

   value = value_of(pp, "health_check_timeout", "20", &explicit);
   if (as_seconds(value, 1.0, &timeout))
   {
      warnx("Invalid health_check_timeout: %s", value);
      return 1;
   }
   if (timeout > 0)
   {
      pgagroal_snprintf(buf, sizeof(buf), "%d", timeout);
      if (set(pp, "health_check_timeout", buf, explicit, "health_check_timeout"))
      {
         return 1;
      }
   }

   pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "health_check_user = %s: pgagroal takes the password from pgagroal_users.conf, add the user there unless PostgreSQL trusts it", user);

   return 0;
}

static int
convert_reset_query(struct pgpool* pp)
{
   struct migration* m = pp->migration;
   bool explicit = false;
   char* value = value_of(pp, "reset_query_list", "ABORT; DISCARD ALL", &explicit);
   char statements[PGPOOL_MAX_LIST][MIGRATION_VALUE_LENGTH];
   int count = 0;
   char* p = value;

   /* The statements are separated by ';' */
   while (*p != '\0')
   {
      char* start = NULL;
      size_t len;

      while (*p == ';' || isspace((unsigned char)*p))
      {
         p++;
      }
      if (*p == '\0')
      {
         break;
      }

      start = p;
      while (*p != '\0' && *p != ';')
      {
         p++;
      }
      len = (size_t)(p - start);
      while (len > 0 && isspace((unsigned char)start[len - 1]))
      {
         len--;
      }

      /* pgagroal ends the transaction itself, so ABORT isn't needed */
      if (len == 5 && !strncasecmp(start, "ABORT", 5))
      {
         continue;
      }

      if (count >= PGPOOL_MAX_LIST || len >= MIGRATION_VALUE_LENGTH)
      {
         warnx("reset_query_list is too long: %s", value);
         return 1;
      }
      memset(statements[count], 0, MIGRATION_VALUE_LENGTH);
      memcpy(statements[count], start, len);
      count++;
   }

   if (count == 1 && !strcasecmp(statements[0], "DISCARD ALL"))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "reset_query_list = %s -> server_reset_query = DISCARD ALL (pgagroal's default)", value);
   }
   else if (count == 1)
   {
      if (set(pp, "server_reset_query", statements[0], explicit, "reset_query_list"))
      {
         return 1;
      }
   }
   else
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "reset_query_list = %s: pgagroal runs one statement (server_reset_query), its default DISCARD ALL is used", value);
   }

   return 0;
}

static int
convert_hba(struct pgpool* pp)
{
   struct migration* m = pp->migration;
   char path[MAX_PATH];
   char line[PGPOOL_LINE_LENGTH];
   FILE* file = NULL;
   int lineno = 0;

   if (!as_bool(value_of(pp, "enable_pool_hba", "off", NULL)))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "enable_pool_hba = off -> host all all all all (PostgreSQL authenticates the clients)");
      return pgagroal_migration_add_hba(m, "host", "all", "all", "all", "all");
   }

   if (pgagroal_snprintf(path, sizeof(path), "%s/%s", pp->directory, PGPOOL_HBA_FILE) >= (int)sizeof(path))
   {
      warnx("The path of %s is too long", PGPOOL_HBA_FILE);
      return 1;
   }

   file = fopen(path, "r");
   if (file == NULL)
   {
      warn("enable_pool_hba = on, but %s can't be read", path);
      return 1;
   }

   while (fgets(line, sizeof(line), file))
   {
      lineno++;

      if (convert_hba_line(pp, line, path, lineno))
      {
         fclose(file);
         return 1;
      }
   }

   fclose(file);

   if (m->number_of_hbas == 0)
   {
      warnx("No rule of %s can be converted, pgagroal needs one", path);
      return 1;
   }

   pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "pgagroal_users.conf is not generated: the HBA methods are 'all', PostgreSQL authenticates the clients");

   return 0;
}

static int
convert_hba_line(struct pgpool* pp, char* line, char* file, int lineno)
{
   struct migration* m = pp->migration;
   char* fields[8];
   int count = 0;
   char* p = NULL;
   char* type = NULL;
   char* method = NULL;
   char address[MISC_LENGTH];
   char databases[PGPOOL_MAX_LIST][MISC_LENGTH];
   char users[PGPOOL_MAX_LIST][MISC_LENGTH];
   int number_of_databases = 0;
   int number_of_users = 0;

   p = strchr(line, '#');
   if (p != NULL)
   {
      *p = '\0';
   }

   p = strtok(line, " \t\r\n");
   while (p != NULL && count < 8)
   {
      fields[count++] = p;
      p = strtok(NULL, " \t\r\n");
   }

   if (count == 0)
   {
      return 0;
   }

   type = fields[0];

   if (!strcmp(type, "local"))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_SKIPPED, "%s:%d: local rule: pgagroal's HBA rules are for TCP connections", file, lineno);
      return 0;
   }

   if (strcmp(type, "host") && strcmp(type, "hostssl") && strcmp(type, "hostnossl"))
   {
      warnx("%s:%d: Invalid type: %s", file, lineno, type);
      return 1;
   }

   if (count < 5)
   {
      warnx("%s:%d: Expected TYPE DATABASE USER ADDRESS METHOD", file, lineno);
      return 1;
   }

   /* ADDRESS, or ADDRESS MASK */
   memset(address, 0, sizeof(address));
   method = fields[4];
   if (strchr(fields[3], '/') != NULL || !strcmp(fields[3], "all"))
   {
      pgagroal_snprintf(address, sizeof(address), "%s", fields[3]);
   }
   else if (count >= 6 && mask_to_bits(fields[4]) >= 0)
   {
      pgagroal_snprintf(address, sizeof(address), "%s/%d", fields[3], mask_to_bits(fields[4]));
      method = fields[5];
   }
   else
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_SKIPPED, "%s:%d: address %s: pgagroal needs all or an address with a mask", file, lineno, fields[3]);
      return 0;
   }

   if (strchr(fields[1], '@') != NULL || strchr(fields[2], '@') != NULL || fields[2][0] == '+' ||
       !strcmp(fields[1], "sameuser") || !strcmp(fields[1], "samerole") || !strcmp(fields[1], "samegroup"))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_SKIPPED, "%s:%d: %s %s: pgagroal has no files, groups or sameuser in HBA rules", file, lineno, fields[1], fields[2]);
      return 0;
   }

   if (split_list(fields[1], databases, &number_of_databases) ||
       split_list(fields[2], users, &number_of_users))
   {
      warnx("%s:%d: The rule has too many databases or users", file, lineno);
      return 1;
   }

   if (!strcmp(type, "hostnossl"))
   {
      pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "%s:%d: hostnossl becomes host, which also matches TLS connections", file, lineno);
      type = "host";
   }

   /* Without pgagroal_users.conf, PostgreSQL authenticates the clients */
   if (strcmp(method, "reject"))
   {
      if (!strcmp(method, "md5"))
      {
         pgagroal_migration_message(m, MIGRATION_MESSAGE_WARNING, "%s:%d: md5: pgagroal doesn't support MD5, PostgreSQL must use scram-sha-256 or trust", file, lineno);
      }
      method = "all";
   }

   /* pgagroal's rules have one database and one user */
   for (int d = 0; d < number_of_databases; d++)
   {
      for (int u = 0; u < number_of_users; u++)
      {
         if (pgagroal_migration_add_hba(m, type, databases[d], users[u], address, method))
         {
            warnx("%s:%d: More than %d HBA rules", file, lineno, NUMBER_OF_HBAS);
            return 1;
         }
         pgagroal_migration_message(m, MIGRATION_MESSAGE_CONVERTED, "%s:%d -> %s %s %s %s %s", file, lineno, type, databases[d], users[u], address, method);
      }
   }

   return 0;
}

/*
 * The number of bits of an IPv4 netmask, -1 if it isn't one
 */
static int
mask_to_bits(char* mask)
{
   unsigned int a, b, c, d;
   unsigned int value;
   int bits = 0;
   char end;

   if (sscanf(mask, "%u.%u.%u.%u%c", &a, &b, &c, &d, &end) != 4 || a > 255 || b > 255 || c > 255 || d > 255)
   {
      return -1;
   }

   value = (a << 24) | (b << 16) | (c << 8) | d;
   while (value & 0x80000000u)
   {
      bits++;
      value <<= 1;
   }

   return value == 0 ? bits : -1;
}

static bool
is_handled(char* key)
{
   char* handled[] = {
      "backend_clustering_mode", "replication_mode", "master_slave_mode", "master_slave_sub_mode",
      "listen_addresses", "port", "unix_socket_directories", "num_init_children",
      "listen_backlog_multiplier", "connection_cache", "connection_life_time",
      "client_idle_limit", "authentication_timeout", "pid_file_name",
      "ssl", "ssl_key", "ssl_cert", "ssl_ca_cert", "ssl_crl_file",
      "log_destination", "logging_collector", "log_directory", "log_filename",
      "log_rotation_age", "log_rotation_size", "log_min_messages",
      "log_connections", "log_disconnections",
      "health_check_period", "health_check_user", "health_check_timeout",
      "reset_query_list", "enable_pool_hba"};
   char* prefixes[] = {"backend_hostname", "backend_port", "backend_flag", "backend_application_name"};

   for (size_t i = 0; i < sizeof(handled) / sizeof(handled[0]); i++)
   {
      if (!strcmp(handled[i], key))
      {
         return true;
      }
   }

   for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++)
   {
      if (!strncmp(prefixes[i], key, strlen(prefixes[i])) && isdigit((unsigned char)key[strlen(prefixes[i])]))
      {
         return true;
      }
   }

   return false;
}

static void
report_unconverted(struct pgpool* pp)
{
   for (int i = 0; i < pp->number_of_settings; i++)
   {
      struct pgpool_setting* setting = &pp->settings[i];
      char* reason = "unknown setting";

      if (is_handled(setting->key))
      {
         continue;
      }

      /* health_check_periodN, ... are per-node settings */
      if (!strncmp(setting->key, "health_check_", 13) || !strncmp(setting->key, "connect_timeout", 15))
      {
         size_t len = strlen(setting->key);

         if (len > 0 && isdigit((unsigned char)setting->key[len - 1]))
         {
            pgagroal_migration_message(pp->migration, MIGRATION_MESSAGE_SKIPPED, "%s = %s: pgagroal has no per-server health check settings", setting->key, setting->value);
            continue;
         }
      }

      for (size_t j = 0; j < sizeof(skipped) / sizeof(skipped[0]); j++)
      {
         if (!strncmp(skipped[j].prefix, setting->key, strlen(skipped[j].prefix)))
         {
            reason = skipped[j].reason;
            break;
         }
      }

      pgagroal_migration_message(pp->migration, MIGRATION_MESSAGE_SKIPPED, "%s = %s: %s", setting->key, setting->value, reason);
   }
}
