\newpage

# pgagroal-muse

`pgagroal-muse` migrates the configuration of another connection pooler to pgagroal. It reads the other pooler's configuration and writes `pgagroal.conf`, `pgagroal_hba.conf` and `pgagroal_databases.conf`.

It currently supports [pgbouncer](https://www.pgbouncer.org/).

## Usage

```
pgagroal-muse [ -o DIR ] [ -F ] [ -d ] --pgbouncer FILE
```

| Option | Description |
| :----- | :---------- |
| `-b`, `--pgbouncer FILE` | Read the pgbouncer configuration (`pgbouncer.ini`) |
| `-o`, `--output DIR` | Write the files into DIR (default: the current directory) |
| `-F`, `--force` | Overwrite existing files |
| `-d`, `--dry-run` | Only print the report, don't write anything |
| `-V`, `--version` | Display version information |
| `-?`, `--help` | Display help |

Start with a dry run to see what will be converted:

```
pgagroal-muse -d --pgbouncer /etc/pgbouncer/pgbouncer.ini
```

Then write the files and start pgagroal with them:

```
pgagroal-muse --pgbouncer /etc/pgbouncer/pgbouncer.ini -o /etc/pgagroal
pgagroal -c /etc/pgagroal/pgagroal.conf -a /etc/pgagroal/pgagroal_hba.conf -l /etc/pgagroal/pgagroal_databases.conf
```

The report lists:

* the settings that were converted,
* the default values that were written because pgagroal's defaults differ from pgbouncer's (for example `server_idle_timeout` is 600 seconds in pgbouncer, while pgagroal's `idle_timeout` is 0),
* the settings that could not be converted, and why,
* warnings about differences you should check.

The files are written next to their targets, read back with pgagroal's own configuration readers, and only then renamed into place. Nothing is written if one of the files exists and `-F` is not given.

## pgbouncer

The `[pgbouncer]`, `[databases]` and `[users]` sections are read, as well as files included with `%include`. A relative `%include` is read from the current directory, like pgbouncer does, or else from the directory of the file that includes it.

### [pgbouncer]

| pgbouncer | pgagroal | Note |
| :-------- | :------- | :--- |
| `listen_addr` | `host` | The first address of a list. `localhost` if not set |
| `listen_port` | `port` | |
| `unix_socket_dir` | `unix_socket_dir` | `/tmp` if empty |
| `pool_mode` | `pipeline` | `session`. `transaction` and `statement` are not supported |
| `server_idle_timeout` | `idle_timeout` | |
| `query_wait_timeout` | `blocking_timeout` | |
| `client_login_timeout` | `authentication_timeout` | |
| `server_lifetime` | `max_connection_age` | 0 (use a connection once) is not converted |
| `log_connections`, `log_disconnections` | `log_connections`, `log_disconnections` | |
| `tcp_keepalive` | `keep_alive` | |
| `server_reset_query`, `server_reset_query_always` | `server_reset_query`, `server_reset_query_always` | |
| `logfile`, `syslog` | `log_type`, `log_path` | |
| `verbose` | `log_level` | `debug1` to `debug5` |
| `pidfile` | `pidfile` | |
| `client_tls_sslmode`, `client_tls_key_file`, `client_tls_cert_file`, `client_tls_ca_file` | `tls`, `tls_key_file`, `tls_cert_file`, `tls_ca_file` | `require` and `verify-*` use `hostssl` in `pgagroal_hba.conf` |
| `default_pool_size`, `max_db_connections` | `pgagroal_databases.conf` | See below |
| `auth_type` | `pgagroal_hba.conf` | See below |

Settings without a pgagroal counterpart, such as `max_client_conn`, `reserve_pool_size` or `max_prepared_statements`, are listed in the report with the reason.

### [databases]

pgagroal sends all databases to one server, so every entry must use the same `host` and `port`. They become the `[primary]` section of `pgagroal.conf`. An entry without `host` uses `unix_socket_dir`, and an entry without `port` uses 5432. A list of hosts is not supported.

Each entry becomes a rule in `pgagroal_databases.conf` for all users. Its size is `max_db_connections` (of the entry, or else of `[pgbouncer]`), or else `pool_size`, or else `default_pool_size`. An entry with a `dbname` that differs from its name becomes an alias of that database. The `*` fallback entry needs no rule.

`max_connections` is the sum of the rule sizes.

pgbouncer counts `pool_size` per database and user, while a pgagroal rule counts the connections of all users of the database together.

### [users]

`max_user_connections` becomes a rule for the user and all databases. pgagroal uses the most specific rule for a connection only, so the user's connections no longer count against the database rules.

### Authentication

`pgagroal_users.conf` is not generated. Without it, pgagroal passes the authentication to PostgreSQL, so `pgagroal_hba.conf` gets one rule:

```
host    all      all       all      all
```

pgagroal doesn't support MD5. If pgbouncer used `auth_type = md5` (pgbouncer's default), PostgreSQL must use `scram-sha-256` or `trust` for the clients to log in through pgagroal.

`pool_mode = transaction` is not converted. pgagroal's transaction pipeline needs a `pgagroal_users.conf` and, for each user, a rule with an initial and minimum size greater than 0. pgbouncer's configuration has no passwords for the users, so create these with `pgagroal-admin` and set `pipeline = transaction` yourself.
