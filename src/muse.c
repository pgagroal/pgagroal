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

/* system */
#include <err.h>
#include <getopt.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void version(void);
static void usage(void);

static void
version(void)
{
   printf("pgagroal-muse %s\n", PGAGROAL_VERSION);
   exit(0);
}

static void
usage(void)
{
   printf("pgagroal-muse %s\n", PGAGROAL_VERSION);
   printf("  Migrate the configuration of another connection pooler to pgagroal\n");
   printf("\n");

   printf("Usage:\n");
   printf("  pgagroal-muse [ OPTIONS ] --pgbouncer FILE\n");
   printf("  pgagroal-muse [ OPTIONS ] --pgpool FILE\n");
   printf("\n");
   printf("Options:\n");
   printf("  -b, --pgbouncer FILE     Read the pgbouncer configuration (pgbouncer.ini)\n");
   printf("  -p, --pgpool FILE        Read the pgpool-II configuration (pgpool.conf, and pool_hba.conf next to it)\n");
   printf("  -o, --output DIR         Write the pgagroal configuration into DIR (default: .)\n");
   printf("  -F, --force              Overwrite existing files\n");
   printf("  -d, --dry-run            Only print the report, don't write anything\n");
   printf("  -V, --version            Display version information\n");
   printf("  -?, --help               Display help\n");
   printf("\n");
   printf("pgagroal: %s\n", PGAGROAL_HOMEPAGE);
   printf("Report bugs: %s\n", PGAGROAL_ISSUES);
}

int
main(int argc, char** argv)
{
   char* pgbouncer = NULL;
   char* pgpool = NULL;
   char* output = ".";
   bool force = false;
   bool dry_run = false;
   int c;
   int option_index = 0;
   struct migration* migration = NULL;

   while (1)
   {
      static struct option long_options[] =
         {
            {"pgbouncer", required_argument, 0, 'b'},
            {"pgpool", required_argument, 0, 'p'},
            {"output", required_argument, 0, 'o'},
            {"force", no_argument, 0, 'F'},
            {"dry-run", no_argument, 0, 'd'},
            {"version", no_argument, 0, 'V'},
            {"help", no_argument, 0, '?'},
            {0, 0, 0, 0}};

      c = getopt_long(argc, argv, "b:p:o:FdV?",
                      long_options, &option_index);

      if (c == -1)
      {
         break;
      }

      switch (c)
      {
         case 'b':
            pgbouncer = optarg;
            break;
         case 'p':
            pgpool = optarg;
            break;
         case 'o':
            output = optarg;
            break;
         case 'F':
            force = true;
            break;
         case 'd':
            dry_run = true;
            break;
         case 'V':
            version();
            break;
         case '?':
            usage();
            exit(0);
            break;
         default:
            break;
      }
   }

   if (getuid() == 0)
   {
      errx(1, "pgagroal-muse: Using the root account is not allowed");
   }

   /* Exactly one source */
   if ((pgbouncer == NULL) == (pgpool == NULL) || optind < argc)
   {
      usage();
      exit(1);
   }

   if (pgagroal_migration_create(&migration))
   {
      errx(1, "pgagroal-muse: Out of memory");
   }

   if (pgbouncer != NULL ? pgagroal_migration_pgbouncer(pgbouncer, migration)
                         : pgagroal_migration_pgpool(pgpool, migration))
   {
      warnx("Could not convert %s", pgbouncer != NULL ? pgbouncer : pgpool);
      goto error;
   }

   pgagroal_migration_report(migration, stdout);

   if (dry_run)
   {
      printf("Dry run: nothing was written\n");
   }
   else
   {
      if (pgagroal_migration_write(migration, output, force))
      {
         warnx("Nothing was written");
         goto error;
      }

      printf("Written: %s/pgagroal.conf, %s/pgagroal_hba.conf, %s/pgagroal_databases.conf\n", output, output, output);
   }

   pgagroal_migration_destroy(migration);

   exit(0);

error:

   pgagroal_migration_destroy(migration);

   exit(1);
}
