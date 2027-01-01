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
#include <security.h>
#include <utils.h>

#include <tsclient.h>
#include <mctf.h>

#include <stdlib.h>
#include <string.h>

// The number of names in the group (database, pgalias1, pgalias2) which accept a connection
static int
alias_group_connections(char* user, char* database)
{
   char* names[] = {database, "pgalias1", "pgalias2"};
   int connections = 0;

   for (int i = 0; i < 3; i++)
   {
      if (!pgagroal_tsclient_execute_pgbench(user, names[i], true, 0, 0, 0))
      {
         connections++;
      }
   }

   return connections;
}

static int
alias_cli(char* command, char* database)
{
   char* args = NULL;
   int ret;

   args = pgagroal_append(args, command);
   args = pgagroal_append_char(args, ' ');
   args = pgagroal_append(args, database);

   ret = pgagroal_tsclient_execute_cli(args);

   free(args);

   return ret;
}

static void
alias_hba(struct hba* hba, char* type, char* database)
{
   memset(hba, 0, sizeof(struct hba));
   pgagroal_snprintf(hba->type, sizeof(hba->type), "%s", type);
   pgagroal_snprintf(hba->database, sizeof(hba->database), "%s", database);
   pgagroal_snprintf(hba->username, sizeof(hba->username), "%s", "all");
   pgagroal_snprintf(hba->address, sizeof(hba->address), "%s", "all");
   pgagroal_snprintf(hba->method, sizeof(hba->method), "%s", "trust");
}

// Test connecting with first database alias
MCTF_TEST(test_pgagroal_database_alias1)
{
   int found = 0;
   found = !pgagroal_tsclient_execute_pgbench(user, "pgalias1", true, 0, 0, 0);
   MCTF_ASSERT(found, cleanup, "Connection to database alias1 failed");
cleanup:
   MCTF_FINISH();
}

// Test connecting with second database alias
MCTF_TEST(test_pgagroal_database_alias2)
{
   int found = 0;
   found = !pgagroal_tsclient_execute_pgbench(user, "pgalias2", true, 0, 0, 0);
   MCTF_ASSERT(found, cleanup, "Connection to database alias2 failed");
cleanup:
   MCTF_FINISH();
}

// Test connecting with first database alias
MCTF_TEST(test_pgagroal_database_alias1_load)
{
   int found = 0;
   found = !pgagroal_tsclient_execute_pgbench(user, "pgalias1", true, 6, 0, 1000);
   MCTF_ASSERT(found, cleanup, "Connection to database alias1 failed");
cleanup:
   MCTF_FINISH();
}

// Test connecting with second database alias
MCTF_TEST(test_pgagroal_database_alias2_load)
{
   int found = 0;
   found = !pgagroal_tsclient_execute_pgbench(user, "pgalias2", true, 6, 0, 1000);
   MCTF_ASSERT(found, cleanup, "Connection to database alias2 failed");
cleanup:
   MCTF_FINISH();
}

// Disable and enable work on the database and its aliases, whichever name is used
MCTF_TEST(test_pgagroal_database_alias_disable_enable)
{
   char* names[] = {database, "pgalias1", "pgalias2"};

   MCTF_ASSERT_INT_EQ(alias_group_connections(user, database), 3, cleanup, "All names should connect");

   for (int i = 0; i < 3; i++)
   {
      MCTF_ASSERT(!alias_cli("disable", names[i]), cleanup, "disable %s failed", names[i]);
      MCTF_ASSERT_INT_EQ(alias_group_connections(user, database), 0, cleanup, "%s is disabled", names[i]);

      MCTF_ASSERT(!alias_cli("enable", names[(i + 1) % 3]), cleanup, "enable %s failed", names[(i + 1) % 3]);
      MCTF_ASSERT_INT_EQ(alias_group_connections(user, database), 3, cleanup, "%s is enabled", names[(i + 1) % 3]);
   }

   // One enable is enough after two names were disabled
   MCTF_ASSERT(!alias_cli("disable", database), cleanup, "disable failed");
   MCTF_ASSERT(!alias_cli("disable", "pgalias1"), cleanup, "disable failed");
   MCTF_ASSERT(!alias_cli("enable", "pgalias2"), cleanup, "enable failed");
   MCTF_ASSERT_INT_EQ(alias_group_connections(user, database), 3, cleanup, "The group is enabled");

   // Another database doesn't change the group
   MCTF_ASSERT(!alias_cli("disable", "nosuchdb"), cleanup, "disable failed");
   MCTF_ASSERT_INT_EQ(alias_group_connections(user, database), 3, cleanup, "nosuchdb is disabled");

   MCTF_ASSERT(!alias_cli("disable", "all"), cleanup, "disable failed");
   MCTF_ASSERT_INT_EQ(alias_group_connections(user, database), 0, cleanup, "All databases are disabled");
   MCTF_ASSERT(!alias_cli("enable", "all"), cleanup, "enable failed");
   MCTF_ASSERT_INT_EQ(alias_group_connections(user, database), 3, cleanup, "All databases are enabled");
cleanup:
   alias_cli("enable", "all");
   MCTF_FINISH();
}

// A hostssl entry for a database also covers its aliases
MCTF_TEST(test_pgagroal_database_alias_hostssl)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   int number_of_limits = config->number_of_limits;
   int number_of_hbas = config->number_of_hbas;
   struct limit limits[2];
   struct hba hbas[2];

   memcpy(&limits, &config->limits, sizeof(limits));
   memcpy(&hbas, &config->hbas, sizeof(hbas));

   // Two entries for the same database, the aliases belong to the entry of another user
   config->number_of_limits = 2;
   memset(&config->limits, 0, sizeof(limits));
   pgagroal_snprintf(config->limits[0].database, MAX_DATABASE_LENGTH, "%s", "db");
   pgagroal_snprintf(config->limits[0].username, MAX_USERNAME_LENGTH, "%s", "user1");
   pgagroal_snprintf(config->limits[1].database, MAX_DATABASE_LENGTH, "%s", "db");
   pgagroal_snprintf(config->limits[1].username, MAX_USERNAME_LENGTH, "%s", "user2");
   pgagroal_snprintf(config->limits[1].aliases[0], MAX_DATABASE_LENGTH, "%s", "alias1");
   pgagroal_snprintf(config->limits[1].aliases[1], MAX_DATABASE_LENGTH, "%s", "alias2");
   config->limits[1].aliases_count = 2;

   config->number_of_hbas = 2;
   alias_hba(&config->hbas[1], "host", "all");

   // The entry has the real name
   alias_hba(&config->hbas[0], "hostssl", "db");
   MCTF_ASSERT(pgagroal_is_tls_user("user1", "db"), cleanup, "db needs TLS");
   MCTF_ASSERT(pgagroal_is_tls_user("user1", "alias1"), cleanup, "alias1 needs TLS for user1");
   MCTF_ASSERT(pgagroal_is_tls_user("user2", "alias2"), cleanup, "alias2 needs TLS for user2");
   MCTF_ASSERT(!pgagroal_is_tls_user("user1", "other"), cleanup, "other doesn't need TLS");

   // The entry has the name of an alias
   alias_hba(&config->hbas[0], "hostssl", "alias1");
   MCTF_ASSERT(pgagroal_is_tls_user("user1", "alias1"), cleanup, "alias1 has its own entry");
   MCTF_ASSERT(!pgagroal_is_tls_user("user1", "db"), cleanup, "db has no hostssl entry");

   // No hostssl entry
   alias_hba(&config->hbas[0], "host", "db");
   MCTF_ASSERT(!pgagroal_is_tls_user("user1", "db"), cleanup, "db doesn't need TLS");
   MCTF_ASSERT(!pgagroal_is_tls_user("user2", "alias1"), cleanup, "alias1 doesn't need TLS");
cleanup:
   memcpy(&config->limits, &limits, sizeof(limits));
   memcpy(&config->hbas, &hbas, sizeof(hbas));
   config->number_of_limits = number_of_limits;
   config->number_of_hbas = number_of_hbas;
   MCTF_FINISH();
}
