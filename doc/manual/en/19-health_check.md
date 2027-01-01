\newpage

# Health Check

[**pgagroal**][pgagroal] can periodically check the health of the [PostgreSQL][postgresql] instances in the pool. If a server is found to be down, it will be marked as such, and connections will be routed to other available servers.

## Configuration

The health check behavior is controlled by the following parameters in the `[pgagroal]` section of `pgagroal.conf`:

* `health_check`: Enables or disables periodic health checks (`on`/`off`)
* `health_check_period`: The interval in seconds between health check scans
* `health_check_timeout`: The timeout for each health check probe
* `health_check_user`: The user used to connect to the database for health checks. **This parameter is mandatory when `health_check` is enabled.**

## Connection Limits

On every run the health check reads `max_connections`, `superuser_reserved_connections` and, on PostgreSQL 16 and later, `reserved_connections` from each server that is up, and compares `max_connections - superuser_reserved_connections - reserved_connections` with

* `max_connections` in `pgagroal.conf`
* the sum of the `max_size` values in the limit configuration

If either value is larger, a `WARN` is logged naming both values and the setting to change, since clients would otherwise receive errors like `FATAL: sorry, too many clients already` from [PostgreSQL][postgresql]. The warning is logged when the mismatch is first seen, and again only if one of the values changes. This is a configuration check only: pgagroal keeps running, and it cannot know if other applications are using the connections of the server.

## Security and User Setup

Health checks are performed by connecting to a database within the target cluster, which requires user credentials. Using an unprivileged user to connect is the recommended and more secure way to configure the health check feature.

### Option 1: Superuser

Using the existing database superuser (e.g., `postgres`) is the simplest way to get started.

#### Pros
* No additional setup required on the PostgreSQL side
* Guaranteed to have permissions to connect and run basic queries on any database

#### Cons
* **High Security Risk**: Credentials for the superuser are stored in `pgagroal_users.conf`. If the machine running [**pgagroal**][pgagroal] is compromised, the attacker gains full administrative access to your database.
* **Violates Least Privilege**: The health check only needs to verify "liveness," which does not require superuser privileges.

### Option 2: Dedicated Unprivileged User

Creating a dedicated, restricted user is the recommended and more secure approach.

#### Pros
* **Improved Security**: Limits the impact if credentials are leaked
* **Better Auditing**: Health check connections are clearly identifiable in [PostgreSQL][postgresql] logs

#### Cons
* Requires manual setup in [PostgreSQL][postgresql] and HBA configuration

### Setup Steps

To set up a dedicated health check user:

1. **Create the user in PostgreSQL**:
   Connected as a superuser, run:
   ```sql
   CREATE ROLE pgagroal_health WITH LOGIN PASSWORD 'your_secure_password' CONNECTION LIMIT 1;
   CREATE DATABASE pgagroal_health WITH OWNER pgagroal_health;
   ```

2. **Register the user with pgagroal**:
   Use `pgagroal-admin` to add the user to your `pgagroal_users.conf`:
   ```bash
   pgagroal-admin -f pgagroal_users.conf -U pgagroal_health -P your_secure_password user add
   ```

3. **Configure pgagroal.conf**:
   Ensure health check is turned on and configured properly -- both `health_check` and `health_check_user` must be set, health checks will not run without both:
   ```ini
   [pgagroal]
   health_check = on
   health_check_user = pgagroal_health
   ```

4. **Update HBA settings**:
   Ensure `pgagroal_hba.conf` allows the health check user to connect from the [**pgagroal**][pgagroal] host:
   ```
   # TYPE  DATABASE          USER             ADDRESS         METHOD
   host    pgagroal_health   pgagroal_health  127.0.0.1/32    scram-sha-256
   ```
   *Note: Ensure the backend [PostgreSQL][postgresql] `pg_hba.conf` also allows this connection.*

## Best Practices

* **Always configure `health_check_user`**: It is best practice to set `health_check_user` on all configured servers, even when `health_check` is disabled. This allows pgagroal to verify server system identifiers at startup and detect misconfigured duplicate servers before they cause problems.

* **Use `startup_validation`**: The `startup_validation` parameter controls how strictly pgagroal validates server identifiers at startup and configuration reload:

  | Value | Behavior |
  |-------|----------|
  | `on`  | Fail startup if `health_check_user` is not configured, if any server identifier cannot be fetched, or if duplicate identifiers are detected. Recommended for production. |
  | `try` | (Default) Attempt the check if `health_check_user` is set. If not set, log an INFO message and continue. If a query fails, log a warning but continue. Duplicates still cause a fatal error at startup. |
  | `off` | Skip identifier checks entirely. |

  *Note: During configuration reload, duplicates result in the conflicting server being marked as invalid rather than a fatal error. The server to invalidate is chosen based on the following tie-breaking rules:*
  1. *A server with active connections is kept over one without.*
  2. *A primary server is kept over a standby.*
  3. *If both are equal, the server defined earlier in the configuration is kept.*
  Example configuration for strict startup validation:
  ```ini
  [pgagroal]
  health_check_user = pgagroal_health
  startup_validation = on
  ```

## Monitoring

The health status of each server is exposed via the Prometheus metrics endpoint (`pgagroal_server_health`).

* `1`: Server is UP
* `0`: Server is DOWN
* `2`: State is UNKNOWN (initial state or pending first check)

The metric includes an `auth` label identifying the authentication method used during the last successful probe (e.g., `trust`, `scram-sha-256`).
