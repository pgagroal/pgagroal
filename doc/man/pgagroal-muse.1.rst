=============
pgagroal-muse
=============

------------------------------------------------------------------
Migrate the configuration of another connection pooler to pgagroal
------------------------------------------------------------------

:Manual section: 1

SYNOPSIS
========

pgagroal-muse [ -o DIR ] [ -F ] [ -d ] [ -V ] [ -? ] --pgbouncer FILE

pgagroal-muse [ -o DIR ] [ -F ] [ -d ] [ -V ] [ -? ] --pgpool FILE

DESCRIPTION
===========

pgagroal-muse reads the configuration of another connection pooler and writes pgagroal.conf, pgagroal_hba.conf and pgagroal_databases.conf.

It prints a report with the settings that were converted, the default values it wrote because pgagroal's defaults differ, and the settings it could not convert.

The files are read back with pgagroal's own readers and checked with its validation before they are put in place, and nothing is written if a file exists and -F is not given.

OPTIONS
=======

-b, --pgbouncer FILE
  Read the pgbouncer configuration file (pgbouncer.ini).

-p, --pgpool FILE
  Read the pgpool-II configuration file (pgpool.conf), and pool_hba.conf in the same directory when enable_pool_hba is on.

-o, --output DIR
  Write the files into DIR. Default is the current directory.

-F, --force
  Overwrite existing files.

-d, --dry-run
  Only print the report, don't write anything.

-V, --version
  Display version information.

-?, --help
  Display help.

EXAMPLES
========

Show what would be converted:

  pgagroal-muse -d --pgbouncer /etc/pgbouncer/pgbouncer.ini

Write the configuration into /etc/pgagroal:

  pgagroal-muse --pgbouncer /etc/pgbouncer/pgbouncer.ini -o /etc/pgagroal

Convert a pgpool-II configuration:

  pgagroal-muse --pgpool /etc/pgpool-II/pgpool.conf -o /etc/pgagroal

REPORTING BUGS
==============

pgagroal is maintained on GitHub at https://github.com/pgagroal/pgagroal

COPYRIGHT
=========

pgagroal is licensed under the 3-clause BSD License.

SEE ALSO
========

pgagroal(1), pgagroal-admin(1), pgagroal-config(1), pgagroal.conf(5), pgagroal_hba.conf(5), pgagroal_databases.conf(5)
