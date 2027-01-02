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

#ifndef PGAGROAL_MIGRATION_H
#define PGAGROAL_MIGRATION_H

#ifdef __cplusplus
extern "C" {
#endif

#include <pgagroal.h>

#include <stdbool.h>
#include <stdio.h>

#define MIGRATION_SOURCE_PGBOUNCER  1
#define MIGRATION_SOURCE_PGPOOL     2

#define MIGRATION_MAX_SETTINGS      64
#define MIGRATION_VALUE_LENGTH      1024

#define MIGRATION_MESSAGE_CONVERTED 0
#define MIGRATION_MESSAGE_DEFAULT   1
#define MIGRATION_MESSAGE_SKIPPED   2
#define MIGRATION_MESSAGE_WARNING   3

/** @struct migration_setting
 * A key and value for the [pgagroal] section
 */
struct migration_setting
{
   char key[MISC_LENGTH];              /**< The pgagroal key */
   char value[MIGRATION_VALUE_LENGTH]; /**< The value */
};

/** @struct migration_server
 * A server section of pgagroal.conf
 */
struct migration_server
{
   char name[MISC_LENGTH]; /**< The section name */
   char host[MISC_LENGTH]; /**< The host, or a Unix socket directory */
   int port;               /**< The port */
   bool primary;           /**< Write primary = on */
};

/** @struct migration_limit
 * A rule for pgagroal_databases.conf
 */
struct migration_limit
{
   char database[MAX_DATABASE_LENGTH];             /**< The database */
   char aliases[MAX_ALIASES][MAX_DATABASE_LENGTH]; /**< The aliases */
   int aliases_count;                              /**< The number of aliases */
   char username[MAX_USERNAME_LENGTH];             /**< The user */
   int max_size;                                   /**< The maximum pool size */
};

/** @struct migration_hba
 * A rule for pgagroal_hba.conf
 */
struct migration_hba
{
   char type[MISC_LENGTH];             /**< host or hostssl */
   char database[MAX_DATABASE_LENGTH]; /**< The database */
   char username[MAX_USERNAME_LENGTH]; /**< The user */
   char address[MISC_LENGTH];          /**< The address */
   char method[MISC_LENGTH];           /**< The method */
};

/** @struct migration_message
 * A line of the report
 */
struct migration_message
{
   int kind;                          /**< MIGRATION_MESSAGE_* */
   char text[MIGRATION_VALUE_LENGTH]; /**< The text */
};

/** @struct migration
 * The configuration of another pooler, translated into pgagroal's terms.
 * A reader for each source fills it, and the writer turns it into the
 * pgagroal configuration files.
 */
struct migration
{
   struct migration_setting settings[MIGRATION_MAX_SETTINGS]; /**< The [pgagroal] section */
   int number_of_settings;                                    /**< The number of settings */
   struct migration_server servers[NUMBER_OF_SERVERS];        /**< The servers */
   int number_of_servers;                                     /**< The number of servers */
   struct migration_limit limits[NUMBER_OF_LIMITS];           /**< The limit rules */
   int number_of_limits;                                      /**< The number of limit rules */
   struct migration_hba hbas[NUMBER_OF_HBAS];                 /**< The HBA rules */
   int number_of_hbas;                                        /**< The number of HBA rules */
   struct migration_message* messages;                        /**< The report */
   int number_of_messages;                                    /**< The number of report lines */
   int messages_size;                                         /**< The allocated report lines */
};

/**
 * Called for each key and value of an INI file
 * @param data The caller's data
 * @param section The current section, empty before the first one
 * @param key The key
 * @param value The value
 * @param file The file the line is in
 * @param lineno The line number
 * @return 0 upon success, otherwise 1 to stop reading
 */
typedef int (*migration_ini_cb)(void* data, char* section, char* key, char* value, char* file, int lineno);

/**
 * Create a migration
 * @param migration The resulting migration
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_create(struct migration** migration);

/**
 * Destroy a migration
 * @param migration The migration
 */
void
pgagroal_migration_destroy(struct migration* migration);

/**
 * Read an INI file: comment lines start with ';' or '#', sections are
 * [name], entries are key = value, and %include file reads another file
 * @param path The file
 * @param cb The callback for each entry
 * @param data The data for the callback
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_read_ini(char* path, migration_ini_cb cb, void* data);

/**
 * Set a key in the [pgagroal] section, replacing an earlier value
 * @param migration The migration
 * @param key The key
 * @param value The value
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_set(struct migration* migration, char* key, char* value);

/**
 * Get a key of the [pgagroal] section
 * @param migration The migration
 * @param key The key
 * @return The value, or NULL
 */
char*
pgagroal_migration_get(struct migration* migration, char* key);

/**
 * Add a line to the report
 * @param migration The migration
 * @param kind MIGRATION_MESSAGE_*
 * @param fmt The format
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_message(struct migration* migration, int kind, char* fmt, ...) __attribute__((format(printf, 3, 4)));

/**
 * Add a limit rule
 * @param migration The migration
 * @param database The database
 * @param username The user
 * @param max_size The maximum pool size
 * @return The rule, or NULL if there are too many
 */
struct migration_limit*
pgagroal_migration_add_limit(struct migration* migration, char* database, char* username, int max_size);

/**
 * Add a server
 * @param migration The migration
 * @param name The section name
 * @param host The host, or a Unix socket directory
 * @param port The port
 * @param primary Write primary = on
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_add_server(struct migration* migration, char* name, char* host, int port, bool primary);

/**
 * Add an HBA rule
 * @param migration The migration
 * @param type The type
 * @param database The database
 * @param username The user
 * @param address The address
 * @param method The method
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_add_hba(struct migration* migration, char* type, char* database, char* username, char* address, char* method);

/**
 * Write pgagroal.conf, pgagroal_hba.conf and pgagroal_databases.conf into a
 * directory. The files are written next to the targets, read back with
 * pgagroal's readers and checked with its validation, and only then renamed
 * into place.
 * @param migration The migration
 * @param directory The directory
 * @param force Overwrite existing files
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_write(struct migration* migration, char* directory, bool force);

/**
 * Print the report
 * @param migration The migration
 * @param out The stream
 */
void
pgagroal_migration_report(struct migration* migration, FILE* out);

/**
 * Translate a pgbouncer configuration
 * @param path The pgbouncer.ini file
 * @param migration The migration
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_pgbouncer(char* path, struct migration* migration);

/**
 * Translate a pgpool-II configuration
 * @param path The pgpool.conf file
 * @param migration The migration
 * @return 0 upon success, otherwise 1
 */
int
pgagroal_migration_pgpool(char* path, struct migration* migration);

#ifdef __cplusplus
}
#endif

#endif
