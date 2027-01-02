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
#include <configuration.h>
#include <logging.h>
#include <migration.h>
#include <utils.h>

/* system */
#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <libgen.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define INI_LINE_LENGTH       8192
#define INI_MAX_INCLUDE_DEPTH 10

#define CONF_FILE             "pgagroal.conf"
#define HBA_FILE              "pgagroal_hba.conf"
#define LIMIT_FILE            "pgagroal_databases.conf"

static char* trim(char* s);
static int read_ini(char* path, char* parent, char* section, migration_ini_cb cb, void* data, int depth);
static int resolve_include(char* name, char* parent, char* result, size_t size);
static int write_conf(struct migration* migration, char* path);
static int write_hba(struct migration* migration, char* path);
static int write_limits(struct migration* migration, char* path);
static int validate(struct main_configuration* config);
static int check(struct migration* migration, char* conf, char* hba, char* limit);
static int finish(FILE* file, char* path);

int
pgagroal_migration_create(struct migration** migration)
{
   struct migration* m = NULL;

   *migration = NULL;

   m = (struct migration*)calloc(1, sizeof(struct migration));
   if (m == NULL)
   {
      return 1;
   }

   *migration = m;

   return 0;
}

void
pgagroal_migration_destroy(struct migration* migration)
{
   if (migration == NULL)
   {
      return;
   }

   free(migration->messages);
   free(migration);
}

int
pgagroal_migration_read_ini(char* path, migration_ini_cb cb, void* data)
{
   char section[INI_LINE_LENGTH];

   memset(section, 0, sizeof(section));

   return read_ini(path, NULL, section, cb, data, 0);
}

int
pgagroal_migration_set(struct migration* migration, char* key, char* value)
{
   struct migration_setting* setting = NULL;

   if (key == NULL || value == NULL || strlen(key) >= MISC_LENGTH || strlen(value) >= MIGRATION_VALUE_LENGTH)
   {
      return 1;
   }

   for (int i = 0; setting == NULL && i < migration->number_of_settings; i++)
   {
      if (!strcmp(migration->settings[i].key, key))
      {
         setting = &migration->settings[i];
      }
   }

   if (setting == NULL)
   {
      if (migration->number_of_settings >= MIGRATION_MAX_SETTINGS)
      {
         return 1;
      }

      setting = &migration->settings[migration->number_of_settings++];
      memcpy(setting->key, key, strlen(key) + 1);
   }

   memset(setting->value, 0, sizeof(setting->value));
   memcpy(setting->value, value, strlen(value));

   return 0;
}

char*
pgagroal_migration_get(struct migration* migration, char* key)
{
   for (int i = 0; i < migration->number_of_settings; i++)
   {
      if (!strcmp(migration->settings[i].key, key))
      {
         return migration->settings[i].value;
      }
   }

   return NULL;
}

int
pgagroal_migration_message(struct migration* migration, int kind, char* fmt, ...)
{
   va_list args;
   struct migration_message* messages = NULL;

   if (migration->number_of_messages >= migration->messages_size)
   {
      int size = migration->messages_size == 0 ? 32 : migration->messages_size * 2;

      messages = (struct migration_message*)realloc(migration->messages, size * sizeof(struct migration_message));
      if (messages == NULL)
      {
         return 1;
      }

      migration->messages = messages;
      migration->messages_size = size;
   }

   migration->messages[migration->number_of_messages].kind = kind;

   va_start(args, fmt);
   vsnprintf(migration->messages[migration->number_of_messages].text, MIGRATION_VALUE_LENGTH, fmt, args);
   va_end(args);

   migration->number_of_messages++;

   return 0;
}

struct migration_limit*
pgagroal_migration_add_limit(struct migration* migration, char* database, char* username, int max_size)
{
   struct migration_limit* limit = NULL;

   if (migration->number_of_limits >= NUMBER_OF_LIMITS ||
       strlen(database) >= MAX_DATABASE_LENGTH || strlen(username) >= MAX_USERNAME_LENGTH)
   {
      return NULL;
   }

   limit = &migration->limits[migration->number_of_limits++];
   memset(limit, 0, sizeof(struct migration_limit));
   memcpy(limit->database, database, strlen(database));
   memcpy(limit->username, username, strlen(username));
   limit->max_size = max_size;

   return limit;
}

int
pgagroal_migration_add_server(struct migration* migration, char* name, char* host, int port, bool primary)
{
   struct migration_server* server = NULL;

   if (migration->number_of_servers >= NUMBER_OF_SERVERS ||
       strlen(name) >= MISC_LENGTH || strlen(host) >= MISC_LENGTH)
   {
      return 1;
   }

   server = &migration->servers[migration->number_of_servers++];
   memset(server, 0, sizeof(struct migration_server));
   memcpy(server->name, name, strlen(name));
   memcpy(server->host, host, strlen(host));
   server->port = port;
   server->primary = primary;

   return 0;
}

int
pgagroal_migration_add_hba(struct migration* migration, char* type, char* database, char* username, char* address, char* method)
{
   struct migration_hba* hba = NULL;

   if (migration->number_of_hbas >= NUMBER_OF_HBAS ||
       strlen(type) >= MISC_LENGTH || strlen(database) >= MAX_DATABASE_LENGTH ||
       strlen(username) >= MAX_USERNAME_LENGTH || strlen(address) >= MISC_LENGTH ||
       strlen(method) >= MISC_LENGTH)
   {
      return 1;
   }

   hba = &migration->hbas[migration->number_of_hbas++];
   memset(hba, 0, sizeof(struct migration_hba));
   memcpy(hba->type, type, strlen(type));
   memcpy(hba->database, database, strlen(database));
   memcpy(hba->username, username, strlen(username));
   memcpy(hba->address, address, strlen(address));
   memcpy(hba->method, method, strlen(method));

   return 0;
}

int
pgagroal_migration_write(struct migration* migration, char* directory, bool force)
{
   char* names[] = {CONF_FILE, HBA_FILE, LIMIT_FILE};
   char targets[3][MAX_PATH];
   char temps[3][MAX_PATH];
   struct stat st;
   int written = 0;

   if (directory == NULL || stat(directory, &st) != 0 || !S_ISDIR(st.st_mode))
   {
      warnx("%s is not a directory", directory != NULL ? directory : "(null)");
      return 1;
   }

   for (int i = 0; i < 3; i++)
   {
      if (pgagroal_snprintf(targets[i], MAX_PATH, "%s/%s", directory, names[i]) >= MAX_PATH ||
          pgagroal_snprintf(temps[i], MAX_PATH, "%s/%s.tmp", directory, names[i]) >= MAX_PATH)
      {
         warnx("The path for %s in %s is too long", names[i], directory);
         return 1;
      }

      if (!force && lstat(targets[i], &st) == 0)
      {
         warnx("%s exists, use -F to overwrite it", targets[i]);
         return 1;
      }
   }

   if (write_conf(migration, temps[0]))
   {
      goto error;
   }
   written = 1;

   if (write_hba(migration, temps[1]))
   {
      goto error;
   }
   written = 2;

   if (write_limits(migration, temps[2]))
   {
      goto error;
   }
   written = 3;

   if (check(migration, temps[0], temps[1], temps[2]))
   {
      goto error;
   }

   for (int i = 0; i < 3; i++)
   {
      if (rename(temps[i], targets[i]) != 0)
      {
         warn("Could not rename %s to %s", temps[i], targets[i]);
         for (int j = i; j < 3; j++)
         {
            unlink(temps[j]);
         }
         return 1;
      }
   }

   return 0;

error:

   for (int i = 0; i <= written && i < 3; i++)
   {
      unlink(temps[i]);
   }

   return 1;
}

void
pgagroal_migration_report(struct migration* migration, FILE* out)
{
   int kinds[] = {MIGRATION_MESSAGE_CONVERTED, MIGRATION_MESSAGE_DEFAULT, MIGRATION_MESSAGE_SKIPPED, MIGRATION_MESSAGE_WARNING};
   char* titles[] = {"Converted", "Default values written (pgagroal's defaults differ)", "Not converted", "Warnings"};

   for (int k = 0; k < 4; k++)
   {
      bool title = false;

      for (int i = 0; i < migration->number_of_messages; i++)
      {
         if (migration->messages[i].kind == kinds[k])
         {
            if (!title)
            {
               fprintf(out, "%s:\n", titles[k]);
               title = true;
            }
            fprintf(out, "  %s\n", migration->messages[i].text);
         }
      }

      if (title)
      {
         fprintf(out, "\n");
      }
   }
}

static char*
trim(char* s)
{
   char* end = NULL;

   while (*s != '\0' && isspace((unsigned char)*s))
   {
      s++;
   }

   if (*s == '\0')
   {
      return s;
   }

   end = s + strlen(s) - 1;
   while (end > s && isspace((unsigned char)*end))
   {
      *end = '\0';
      end--;
   }

   return s;
}

static int
resolve_include(char* name, char* parent, char* result, size_t size)
{
   char copy[MAX_PATH];
   char* dir = NULL;

   /* pgbouncer reads a relative name from the current directory; also try
    * the directory of the file with the %include, which is what most
    * setups mean */
   if (name[0] == '/' || parent == NULL || access(name, R_OK) == 0)
   {
      return pgagroal_snprintf(result, size, "%s", name) >= (int)size;
   }

   if (pgagroal_snprintf(copy, sizeof(copy), "%s", parent) >= (int)sizeof(copy))
   {
      return 1;
   }
   dir = dirname(copy);

   return pgagroal_snprintf(result, size, "%s/%s", dir, name) >= (int)size;
}

static int
read_ini(char* path, char* parent, char* section, migration_ini_cb cb, void* data, int depth)
{
   FILE* file = NULL;
   char line[INI_LINE_LENGTH];
   char include[MAX_PATH];
   char* p = NULL;
   char* eq = NULL;
   char* key = NULL;
   char* value = NULL;
   size_t len;
   int lineno = 0;

   if (depth > INI_MAX_INCLUDE_DEPTH)
   {
      warnx("%s: %%include is nested too deep", parent != NULL ? parent : path);
      return 1;
   }

   file = fopen(path, "r");
   if (file == NULL)
   {
      warn("Could not open %s", path);
      return 1;
   }

   while (fgets(line, sizeof(line), file))
   {
      lineno++;

      len = strlen(line);
      if (len == sizeof(line) - 1 && line[len - 1] != '\n' && !feof(file))
      {
         warnx("%s:%d: The line is too long", path, lineno);
         goto error;
      }

      p = trim(line);

      if (*p == '\0' || *p == ';' || *p == '#')
      {
         continue;
      }

      if (*p == '[')
      {
         char* close = strchr(p, ']');

         if (close == NULL)
         {
            warnx("%s:%d: Invalid section: %s", path, lineno, p);
            goto error;
         }

         *close = '\0';
         memset(section, 0, INI_LINE_LENGTH);
         memcpy(section, trim(p + 1), strlen(trim(p + 1)));
         continue;
      }

      if (!strncmp(p, "%include", 8) && (p[8] == '\0' || isspace((unsigned char)p[8])))
      {
         char* name = trim(p + 8);

         if (*name == '\0' || resolve_include(name, path, include, sizeof(include)))
         {
            warnx("%s:%d: Invalid %%include", path, lineno);
            goto error;
         }

         if (read_ini(include, path, section, cb, data, depth + 1))
         {
            goto error;
         }
         continue;
      }

      eq = strchr(p, '=');
      if (eq == NULL)
      {
         warnx("%s:%d: Expected key = value: %s", path, lineno, p);
         goto error;
      }

      *eq = '\0';
      key = trim(p);
      value = trim(eq + 1);

      len = strlen(key);
      if (len >= 2 && key[0] == '"' && key[len - 1] == '"')
      {
         key[len - 1] = '\0';
         key++;
      }

      if (*key == '\0')
      {
         warnx("%s:%d: Missing key", path, lineno);
         goto error;
      }

      if (cb(data, section, key, value, path, lineno))
      {
         goto error;
      }
   }

   fclose(file);

   return 0;

error:

   fclose(file);

   return 1;
}

static int
finish(FILE* file, char* path)
{
   int ret = 0;

   if (fflush(file) != 0 || ferror(file) || fsync(fileno(file)) != 0)
   {
      warn("Could not write %s", path);
      ret = 1;
   }

   if (fclose(file) != 0)
   {
      warn("Could not write %s", path);
      ret = 1;
   }

   return ret;
}

static int
write_conf(struct migration* migration, char* path)
{
   FILE* file = NULL;

   pgagroal_fopen_secure(path, "w", &file);
   if (file == NULL)
   {
      warn("Could not create %s", path);
      return 1;
   }

   fprintf(file, "# Generated by pgagroal-muse %s\n", PGAGROAL_VERSION);
   fprintf(file, "\n");
   fprintf(file, "[pgagroal]\n");

   for (int i = 0; i < migration->number_of_settings; i++)
   {
      char* value = migration->settings[i].value;

      /* pgagroal stops a value at a space, '#' or ';' unless it is quoted */
      if (strpbrk(value, " \t#;") != NULL)
      {
         char quote = strchr(value, '"') == NULL ? '"' : '\'';

         if (strchr(value, quote) != NULL)
         {
            warnx("%s can't be written: its value has both quote characters", migration->settings[i].key);
            fclose(file);
            return 1;
         }

         fprintf(file, "%s = %c%s%c\n", migration->settings[i].key, quote, value, quote);
      }
      else
      {
         fprintf(file, "%s = %s\n", migration->settings[i].key, value);
      }
   }

   for (int i = 0; i < migration->number_of_servers; i++)
   {
      fprintf(file, "\n");
      fprintf(file, "[%s]\n", migration->servers[i].name);
      fprintf(file, "host = %s\n", migration->servers[i].host);
      fprintf(file, "port = %d\n", migration->servers[i].port);
      if (migration->servers[i].primary)
      {
         fprintf(file, "primary = on\n");
      }
   }

   return finish(file, path);
}

static int
write_hba(struct migration* migration, char* path)
{
   FILE* file = NULL;

   pgagroal_fopen_secure(path, "w", &file);
   if (file == NULL)
   {
      warn("Could not create %s", path);
      return 1;
   }

   fprintf(file, "# Generated by pgagroal-muse %s\n", PGAGROAL_VERSION);
   fprintf(file, "#\n");
   fprintf(file, "# TYPE  DATABASE USER      ADDRESS  METHOD\n");
   fprintf(file, "#\n");

   for (int i = 0; i < migration->number_of_hbas; i++)
   {
      fprintf(file, "%-7s %-8s %-9s %-8s %s\n",
              migration->hbas[i].type, migration->hbas[i].database,
              migration->hbas[i].username, migration->hbas[i].address,
              migration->hbas[i].method);
   }

   return finish(file, path);
}

static int
write_limits(struct migration* migration, char* path)
{
   FILE* file = NULL;
   char database[MAX_DATABASE_LENGTH * (MAX_ALIASES + 1)];

   pgagroal_fopen_secure(path, "w", &file);
   if (file == NULL)
   {
      warn("Could not create %s", path);
      return 1;
   }

   fprintf(file, "# Generated by pgagroal-muse %s\n", PGAGROAL_VERSION);
   fprintf(file, "#\n");
   fprintf(file, "# DATABASE[=ALIAS,...] USER MAX_SIZE INITIAL_SIZE MIN_SIZE\n");
   fprintf(file, "#\n");

   for (int i = 0; i < migration->number_of_limits; i++)
   {
      struct migration_limit* limit = &migration->limits[i];
      size_t used;

      used = (size_t)pgagroal_snprintf(database, sizeof(database), "%s", limit->database);
      for (int j = 0; j < limit->aliases_count && used < sizeof(database); j++)
      {
         used += (size_t)pgagroal_snprintf(database + used, sizeof(database) - used, "%s%s", j == 0 ? "=" : ",", limit->aliases[j]);
      }

      /* Always write the five columns, a shorter line is not read */
      fprintf(file, "%-20s %-8s %d 0 0\n", database, limit->username, limit->max_size);
   }

   return finish(file, path);
}

/*
 * Run pgagroal's own validation on a configuration read back from the
 * generated files. It logs (and sets the pidfile) through the global shmem,
 * so point that at the configuration while it runs, with only fatal messages
 * printed so the user sees why a file is rejected.
 */
static int
validate(struct main_configuration* config)
{
   void* saved = shmem;
   int ret;

   config->common.log_type = PGAGROAL_LOGGING_TYPE_CONSOLE;
   config->common.log_level = PGAGROAL_LOGGING_LEVEL_FATAL;

   shmem = config;
   /* true: unix_socket_dir is a directory on the target host, it needn't exist here */
   ret = pgagroal_validate_configuration(config, true, false);
   shmem = saved;

   return ret;
}

static int
check(struct migration* migration, char* conf, char* hba, char* limit)
{
   struct main_configuration* config = NULL;
   int ret = 1;

   config = (struct main_configuration*)calloc(1, sizeof(struct main_configuration));
   if (config == NULL)
   {
      warnx("Out of memory");
      return 1;
   }

   pgagroal_init_configuration(config);

   if (pgagroal_read_configuration(config, conf, true) != PGAGROAL_CONFIGURATION_STATUS_OK)
   {
      warnx("pgagroal can't read the generated %s", CONF_FILE);
      goto done;
   }

   if (config->number_of_servers != migration->number_of_servers)
   {
      warnx("The generated %s has %d servers, expected %d", CONF_FILE, config->number_of_servers, migration->number_of_servers);
      goto done;
   }

   if (pgagroal_read_hba_configuration(config, hba) != PGAGROAL_CONFIGURATION_STATUS_OK ||
       config->number_of_hbas != migration->number_of_hbas ||
       pgagroal_validate_hba_configuration(config))
   {
      warnx("pgagroal can't read the generated %s", HBA_FILE);
      goto done;
   }

   if (pgagroal_read_limit_configuration(config, limit) != PGAGROAL_CONFIGURATION_STATUS_OK ||
       config->number_of_limits != migration->number_of_limits ||
       pgagroal_validate_limit_configuration(config))
   {
      warnx("pgagroal can't read the generated %s", LIMIT_FILE);
      goto done;
   }

   if (validate(config))
   {
      warnx("pgagroal doesn't accept the generated %s", CONF_FILE);
      goto done;
   }

   ret = 0;

done:

   free(config);

   return ret;
}
