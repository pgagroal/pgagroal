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
 *
 */
#include <pgagroal.h>
#include <configuration.h>
#include <json.h>
#include <management.h>
#include <shmem.h>
#include <tscommon.h>
#include <mctf.h>
#include <utils.h>

extern int pgagroal_as_server_reset_query_behavior_on_failure(char* str, int* val);

MCTF_TEST(test_configuration_accept_time)
{
   pgagroal_time_t t;

   // Zero / disabled
   t = PGAGROAL_TIME_DISABLED;
   MCTF_ASSERT_INT_EQ(t.s, 0, cleanup, "PGAGROAL_TIME_DISABLED should be 0");

   // Seconds
   t = PGAGROAL_TIME_SEC(10);
   MCTF_ASSERT_INT_EQ(t.s, 10, cleanup, "10 seconds should be 10");

   // Minutes
   t = PGAGROAL_TIME_MIN(2);
   MCTF_ASSERT_INT_EQ(t.s, 120, cleanup, "2 minutes should be 120 seconds");

   // Hours
   t = PGAGROAL_TIME_HOUR(1);
   MCTF_ASSERT_INT_EQ(t.s, 3600, cleanup, "1 hour should be 3600 seconds");

   // Days
   t = PGAGROAL_TIME_DAY(1);
   MCTF_ASSERT_INT_EQ(t.s, 86400, cleanup, "1 day should be 86400 seconds");

   // Infinite
   t = PGAGROAL_TIME_INFINITE;
   MCTF_ASSERT_INT_EQ(t.s, -1, cleanup, "PGAGROAL_TIME_INFINITE should be -1");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_time)
{
   // Invalid suffix
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "10x");

   // Negative value
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "-1s");

   // Mixed units
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "1h5s");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "1h 5s");

   // Space between number and unit
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "10 s");

   // Non-numeric
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "abc");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_get_returns_set_values)
{
   // Seconds
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "45s");

   // Minutes
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "2m");

   // Hours
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "1h");

   // Days
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "1d");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_time_format_output)
{
   pgagroal_time_t t;
   char* str = NULL;
   int ret;

   // Seconds
   t = PGAGROAL_TIME_SEC(10);
   ret = pgagroal_time_format(t, FORMAT_TIME_S, &str);
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "time_format sec should return 0");
   MCTF_ASSERT_STR_EQ(str, "10s", cleanup, "10s should format as '10s'");
   free(str);
   str = NULL;

   // Minutes
   t = PGAGROAL_TIME_MIN(5);
   ret = pgagroal_time_format(t, FORMAT_TIME_MIN, &str);
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "time_format min should return 0");
   MCTF_ASSERT_STR_EQ(str, "5m", cleanup, "5m should format as '5m'");
   free(str);
   str = NULL;

   // Hours
   t = PGAGROAL_TIME_HOUR(2);
   ret = pgagroal_time_format(t, FORMAT_TIME_HOUR, &str);
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "time_format hour should return 0");
   MCTF_ASSERT_STR_EQ(str, "2h", cleanup, "2h should format as '2h'");
   free(str);
   str = NULL;

   // Days
   t = PGAGROAL_TIME_DAY(1);
   ret = pgagroal_time_format(t, FORMAT_TIME_DAY, &str);
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "time_format day should return 0");
   MCTF_ASSERT_STR_EQ(str, "1d", cleanup, "1d should format as '1d'");
   free(str);
   str = NULL;

   // Timestamp (epoch 0)
   t = PGAGROAL_TIME_SEC(0);
   ret = pgagroal_time_format(t, FORMAT_TIME_TIMESTAMP, &str);
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "time_format timestamp epoch 0 should return 0");
   MCTF_ASSERT_STR_EQ(str, "1970-01-01T00:00:00Z", cleanup, "epoch 0 timestamp");
   free(str);
   str = NULL;

   // Timestamp (1 second)
   t = PGAGROAL_TIME_SEC(1);
   ret = pgagroal_time_format(t, FORMAT_TIME_TIMESTAMP, &str);
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "time_format timestamp 1s should return 0");
   MCTF_ASSERT_STR_EQ(str, "1970-01-01T00:00:01Z", cleanup, "1s timestamp");
   free(str);
   str = NULL;

   // Timestamp for year 2000
   t = PGAGROAL_TIME_SEC(946684800LL);
   ret = pgagroal_time_format(t, FORMAT_TIME_TIMESTAMP, &str);
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "time_format timestamp y2000 should return 0");
   MCTF_ASSERT_STR_EQ(str, "2000-01-01T00:00:00Z", cleanup, "y2000 timestamp");
   free(str);
   str = NULL;

   // NULL output should return error
   ret = pgagroal_time_format(t, FORMAT_TIME_S, NULL);
   MCTF_ASSERT_INT_EQ(ret, 1, cleanup, "NULL output should return 1");

cleanup:
   free(str);
   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_bool)
{
   // Lowercase
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "true");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "false");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "on");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "off");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "yes");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "no");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "1");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "0");

   // Case insensitive
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "TRUE");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "True");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "FALSE");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "ON");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "Yes");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "NO");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_pipeline)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PIPELINE, "auto");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PIPELINE, "performance");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PIPELINE, "session");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PIPELINE, "transaction");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PIPELINE, "AUTO");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PIPELINE, "Session");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_bool)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "2");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "maybe");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "enabled");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "disabled");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "y");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "n");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "t");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_KEEP_ALIVE, "f");

   MCTF_FINISH();
}

/* #941: server_reset_query is a free-form string (empty disables); accepted verbatim. */
MCTF_TEST(test_configuration_accept_server_reset_query)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY, "DISCARD ALL");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY, "DEALLOCATE ALL");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY, "");

   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_ALWAYS, "on");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_ALWAYS, "off");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_ALWAYS, "true");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_ALWAYS, "false");

   MCTF_FINISH();
}

/* #941: server_reset_query_always is a boolean and rejects non-boolean values. */
MCTF_TEST(test_configuration_reject_invalid_server_reset_query_always)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_ALWAYS, "maybe");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_ALWAYS, "");

   MCTF_FINISH();
}

/* #941: the default reset query is DISCARD ALL and it is not forced in transaction mode. */
MCTF_TEST(test_configuration_server_reset_query_default)
{
   struct main_configuration* config = calloc(1, sizeof(struct main_configuration));

   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "config allocation failed");
   pgagroal_init_configuration(config);
   MCTF_ASSERT_STR_EQ(config->server_reset_query, "DISCARD ALL", cleanup,
                      "default server_reset_query should be 'DISCARD ALL'");
   MCTF_ASSERT_INT_EQ((int)config->server_reset_query_always, 0, cleanup,
                      "server_reset_query_always should default to off");

cleanup:
   free(config);
   MCTF_FINISH();
}

/* #950: server_reset_query_behavior_on_failure accepts 'discard', 'try' or 'ignore' (case-insensitive) */
MCTF_TEST(test_configuration_accept_server_reset_query_behavior_on_failure)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "discard");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "ignore");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "try");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "DISCARD");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "Ignore");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "Try");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "DiScArD");
   MCTF_FINISH();
}

/* #950: server_reset_query_behavior_on_failure rejects invalid values */
MCTF_TEST(test_configuration_reject_invalid_server_reset_query_behavior_on_failure)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "drop");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "warn");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "continue");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE, "discard_all");
   MCTF_FINISH();
}

/* #950: the default server_reset_query_behavior_on_failure is 'discard' */
MCTF_TEST(test_configuration_server_reset_query_behavior_on_failure_default)
{
   struct main_configuration* config = calloc(1, sizeof(struct main_configuration));
   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "config allocation failed");

   pgagroal_init_configuration(config);

   MCTF_ASSERT_INT_EQ(config->server_reset_query_behavior_on_failure, SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_DISCARD, cleanup,
                      "server_reset_query_behavior_on_failure should default to discard (0)");
cleanup:
   free(config);
   MCTF_FINISH();
}

/* #950: parser maps each string to the correct integer constant */
MCTF_TEST(test_configuration_server_reset_query_behavior_on_failure_values)
{
   int value;

   value = -1;
   MCTF_ASSERT_INT_EQ(pgagroal_as_server_reset_query_behavior_on_failure("discard", &value), 0, cleanup,
                      "pgagroal_as_server_reset_query_behavior_on_failure('discard') should return 0");
   MCTF_ASSERT_INT_EQ(value, SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_DISCARD, cleanup,
                      "'discard' should map to SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_DISCARD");

   value = -1;
   MCTF_ASSERT_INT_EQ(pgagroal_as_server_reset_query_behavior_on_failure("try", &value), 0, cleanup,
                      "pgagroal_as_server_reset_query_behavior_on_failure('try') should return 0");
   MCTF_ASSERT_INT_EQ(value, SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_TRY, cleanup,
                      "'try' should map to SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_TRY");

   value = -1;
   MCTF_ASSERT_INT_EQ(pgagroal_as_server_reset_query_behavior_on_failure("ignore", &value), 0, cleanup,
                      "pgagroal_as_server_reset_query_behavior_on_failure('ignore') should return 0");
   MCTF_ASSERT_INT_EQ(value, SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_IGNORE, cleanup,
                      "'ignore' should map to SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_IGNORE");

   /* invalid input must not modify value */
   value = SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_DISCARD;
   MCTF_ASSERT_INT_EQ(pgagroal_as_server_reset_query_behavior_on_failure("bogus", &value), 1, cleanup,
                      "unknown value should return 1");
   MCTF_ASSERT_INT_EQ(value, SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_DISCARD, cleanup,
                      "failed parse must not modify the output variable");

cleanup:
   MCTF_FINISH();
}

/* #950: reset_query_failed flag starts cleared on a fresh connection slot */
MCTF_TEST(test_configuration_connection_reset_query_failed_default)
{
   struct connection conn;

   memset(&conn, 0, sizeof(struct connection));

   MCTF_ASSERT_INT_EQ((int)conn.reset_query_failed, 0, cleanup,
                      "reset_query_failed should be false (0) after zero-initialisation");

cleanup:
   MCTF_FINISH();
}

/* #950: server_reset_query_behavior_on_failure survives a configuration reload */
MCTF_TEST(test_configuration_server_reset_query_behavior_on_failure_reload)
{
   struct main_configuration* config = calloc(1, sizeof(struct main_configuration));
   struct main_configuration* reload = calloc(1, sizeof(struct main_configuration));

   MCTF_ASSERT_PTR_NONNULL(config, cleanup, "config allocation failed");
   MCTF_ASSERT_PTR_NONNULL(reload, cleanup, "reload allocation failed");

   pgagroal_init_configuration(config);
   pgagroal_init_configuration(reload);

   /* operator changes to 'ignore' and reloads */
   reload->server_reset_query_behavior_on_failure = SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_IGNORE;
   config->server_reset_query_behavior_on_failure = reload->server_reset_query_behavior_on_failure;

   MCTF_ASSERT_INT_EQ(config->server_reset_query_behavior_on_failure, SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_IGNORE,
                      cleanup, "reload should propagate server_reset_query_behavior_on_failure = ignore");

   /* operator reverts to default 'discard' */
   reload->server_reset_query_behavior_on_failure = SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_DISCARD;
   config->server_reset_query_behavior_on_failure = reload->server_reset_query_behavior_on_failure;

   MCTF_ASSERT_INT_EQ(config->server_reset_query_behavior_on_failure, SERVER_RESET_QUERY_BEHAVIOR_ON_FAILURE_DISCARD,
                      cleanup, "reload should propagate server_reset_query_behavior_on_failure = discard");

cleanup:
   free(config);
   free(reload);
   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_pipeline)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PIPELINE, "fast");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PIPELINE, "none");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PIPELINE, "");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_bytes)
{
   // Bare integer (bytes)
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1024");

   // Byte suffix
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "512B");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "512b");

   // Kilobytes
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "256K");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "256k");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "256KB");

   // Megabytes
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1M");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1m");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1MB");

   // Gigabytes
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1G");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1g");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1GB");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_validation)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_VALIDATION, "off");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_VALIDATION, "foreground");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_VALIDATION, "background");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_VALIDATION, "OFF");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_VALIDATION, "Foreground");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_bytes)
{
   // Non-numeric
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "abc");

   // Negative value
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "-1");

   // Conflicting double suffix
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1MK");

   // 'BB' not allowed (bytes suffix cannot repeat)
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1BB");

   // Special characters
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "1 K");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_validation)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_VALIDATION, "on");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_VALIDATION, "true");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_VALIDATION, "");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_hugepage)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_HUGEPAGE, "off");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_HUGEPAGE, "try");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_HUGEPAGE, "on");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_HUGEPAGE, "OFF");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_HUGEPAGE, "Try");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_hugepage)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_HUGEPAGE, "yes");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_HUGEPAGE, "true");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_HUGEPAGE, "");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_log_type)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_TYPE, "console");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_TYPE, "file");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_TYPE, "syslog");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_TYPE, "Console");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_log_type)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_TYPE, "stdout");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_TYPE, "");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_log_mode)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_MODE, "a");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_MODE, "append");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_MODE, "c");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_MODE, "create");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_log_mode)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_MODE, "overwrite");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_MODE, "");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_update_process_title)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "never");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "off");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "strict");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "minimal");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "verbose");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "full");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_update_process_title)
{
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "invalid");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "yes");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_UPDATE_PROCESS_TITLE, "");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_prometheus_section_keys)
{
   // Metrics keys should be accepted in a [prometheus] section
   pgagroal_test_assert_conf_section_set_ok("prometheus", CONFIGURATION_ARGUMENT_METRICS, "9187");
   pgagroal_test_assert_conf_section_set_ok("prometheus", CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "10s");
   pgagroal_test_assert_conf_section_set_ok("prometheus", CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_SIZE, "256K");

   // Same keys should still work in the main [pgagroal] section
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS, "9187");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_METRICS_CACHE_MAX_AGE, "10s");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_time_params)
{
   // blocking_timeout
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_BLOCKING_TIMEOUT, "30s");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_BLOCKING_TIMEOUT, "2m");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_BLOCKING_TIMEOUT, "1h");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_BLOCKING_TIMEOUT, "1d");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_BLOCKING_TIMEOUT, "2w");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_BLOCKING_TIMEOUT, "60");

   // idle_timeout
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_IDLE_TIMEOUT, "30s");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_IDLE_TIMEOUT, "5m");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_IDLE_TIMEOUT, "1w");

   // flush_timeout
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "0");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "30s");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "5m");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "1h");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "1d");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "1w");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "60");

   // authentication_timeout
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_AUTHENTICATION_TIMEOUT, "5s");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_AUTHENTICATION_TIMEOUT, "10");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_time_params)
{
   // Non-numeric
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_BLOCKING_TIMEOUT, "abc");

   // Invalid suffix
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_BLOCKING_TIMEOUT, "10x");

   // Negative value
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_IDLE_TIMEOUT, "-5s");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "-10s");

   // Invalid suffix on flush_timeout
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_FLUSH_TIMEOUT, "10x");

   // Mixed units
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_AUTHENTICATION_TIMEOUT, "1h5s");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_log_rotation)
{
   // log_rotation_size (as_bytes path)
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_ROTATION_SIZE, "1M");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_ROTATION_SIZE, "512K");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_ROTATION_SIZE, "1G");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_ROTATION_SIZE, "1024");

   // log_rotation_age (as_seconds path)
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_ROTATION_AGE, "1d");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_ROTATION_AGE, "12h");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_LOG_ROTATION_AGE, "1w");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_log_rotation)
{
   // log_rotation_size
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_ROTATION_SIZE, "abc");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_ROTATION_SIZE, "-1");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_ROTATION_SIZE, "1MK");

   // log_rotation_age
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_ROTATION_AGE, "abc");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_ROTATION_AGE, "10x");
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_LOG_ROTATION_AGE, "-1s");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_accept_int)
{
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PORT, "5432");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PORT, "0");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_PORT, "65535");

   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_MAX_CONNECTIONS, "100");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_MAX_CONNECTIONS, "1");

   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_MAX_RETRIES, "5");
   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_MAX_RETRIES, "0");

   pgagroal_test_assert_conf_set_ok(CONFIGURATION_ARGUMENT_BACKLOG, "128");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_invalid_int)
{
   // Non-numeric
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PORT, "abc");

   // Decimal
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PORT, "12.5");

   // Empty string
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PORT, "");

   // Trailing characters
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PORT, "100abc");

   // Embedded space
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PORT, "12 34");

   // Whitespace only
   pgagroal_test_assert_conf_set_fail(CONFIGURATION_ARGUMENT_PORT, " ");

   MCTF_FINISH();
}

MCTF_TEST(test_configuration_server_section_keys)
{
   struct main_configuration config;
   struct server srv;
   int ret;

   // primary accepted in server section
   memset(&config, 0, sizeof(struct main_configuration));
   memset(&srv, 0, sizeof(struct server));
   ret = pgagroal_apply_main_configuration(&config, &srv, "myserver", CONFIGURATION_ARGUMENT_PRIMARY, "on");
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "primary=on should be accepted in server section");

   // port accepted in server section
   memset(&config, 0, sizeof(struct main_configuration));
   memset(&srv, 0, sizeof(struct server));
   ret = pgagroal_apply_main_configuration(&config, &srv, "myserver", CONFIGURATION_ARGUMENT_PORT, "5432");
   MCTF_ASSERT_INT_EQ(ret, 0, cleanup, "port=5432 should be accepted in server section");

   // invalid port rejected in server section
   memset(&config, 0, sizeof(struct main_configuration));
   memset(&srv, 0, sizeof(struct server));
   ret = pgagroal_apply_main_configuration(&config, &srv, "myserver", CONFIGURATION_ARGUMENT_PORT, "abc");
   MCTF_ASSERT_INT_EQ(ret, 1, cleanup, "port=abc should be rejected in server section");

   // invalid primary rejected in server section
   memset(&config, 0, sizeof(struct main_configuration));
   memset(&srv, 0, sizeof(struct server));
   ret = pgagroal_apply_main_configuration(&config, &srv, "myserver", CONFIGURATION_ARGUMENT_PRIMARY, "maybe");
   MCTF_ASSERT_INT_EQ(ret, 1, cleanup, "primary=maybe should be rejected in server section");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_configuration_reject_long_config_key)
{
   struct main_configuration* config = (struct main_configuration*)shmem;
   char buffer[MISC_LENGTH];
   char long_key[201];
   char long_section[202];
   char long_context[208];
   char long_key_component[211];
   char boundary_key[129];
   char boundary_section[135];
   char boundary_context[141];
   char boundary_key_component[144];
   char max_key[128];

   // 200-character plain key
   memset(long_key, 'k', 200);
   long_key[200] = '\0';

   // 195-character section followed by ".host"
   memset(long_section, 's', 195);
   memcpy(long_section + 195, ".host", 6);

   // "server." followed by a 195-character context and ".host"
   memcpy(long_context, "server.", 7);
   memset(long_context + 7, 'c', 195);
   memcpy(long_context + 202, ".host", 6);

   // "server.primary." followed by a 195-character key
   memcpy(long_key_component, "server.primary.", 15);
   memset(long_key_component + 15, 'k', 195);
   long_key_component[210] = '\0';

   // Exactly MISC_LENGTH characters, must be rejected
   memset(boundary_key, 'b', 128);
   boundary_key[128] = '\0';

   // Exactly MISC_LENGTH characters in each dotted component
   memset(boundary_section, 'b', 128);
   memcpy(boundary_section + 128, ".host", 6);

   memcpy(boundary_context, "server.", 7);
   memset(boundary_context + 7, 'b', 128);
   memcpy(boundary_context + 135, ".host", 6);

   memcpy(boundary_key_component, "server.primary.", 15);
   memset(boundary_key_component + 15, 'b', 128);
   boundary_key_component[143] = '\0';

   // MISC_LENGTH - 1 characters, passes the length validation
   memset(max_key, 'm', 127);
   max_key[127] = '\0';

   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, long_key, sizeof(buffer)), 1,
                      cleanup, "a 200-character plain key must be rejected");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for an oversized plain key");

   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, long_section, sizeof(buffer)), 1,
                      cleanup, "a 195-character section must be rejected");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for an oversized section");

   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, long_context, sizeof(buffer)), 1,
                      cleanup, "a 195-character context must be rejected");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for an oversized context");

   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, long_key_component, sizeof(buffer)), 1,
                      cleanup, "a 195-character key component must be rejected");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for an oversized key component");

   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, boundary_key, sizeof(buffer)), 1,
                      cleanup, "a key component of exactly MISC_LENGTH must be rejected");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for a MISC_LENGTH component");

   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, boundary_section, sizeof(buffer)), 1,
                      cleanup, "a section of exactly MISC_LENGTH must be rejected");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for a MISC_LENGTH section");

   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, boundary_context, sizeof(buffer)), 1,
                      cleanup, "a context of exactly MISC_LENGTH must be rejected");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for a MISC_LENGTH context");

   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, boundary_key_component, sizeof(buffer)), 1,
                      cleanup, "a key component of exactly MISC_LENGTH must be rejected in a dotted key");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for a MISC_LENGTH dotted key component");

   // MISC_LENGTH - 1 passes the length validation and falls through to the
   // unknown-key lookup, exactly like any other unknown key.
   memset(buffer, 'Z', sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, max_key, sizeof(buffer)), 1,
                      cleanup, "an unknown key of MISC_LENGTH - 1 characters must be rejected as unknown");
   MCTF_ASSERT_INT_EQ(buffer[0], 'Z', cleanup, "the output buffer must not be written for an unknown key");

   // Valid keys keep working
   memset(buffer, 0, sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, "host", sizeof(buffer)), 0,
                      cleanup, "a valid key must still be accepted");
   MCTF_ASSERT_STR_EQ(buffer, config->common.host, cleanup, "the valid key must return the configured value");

   memset(buffer, 0, sizeof(buffer));
   MCTF_ASSERT_INT_EQ(pgagroal_write_config_value(buffer, "pgagroal.host", sizeof(buffer)), 0,
                      cleanup, "a valid dotted key must still be accepted");
   MCTF_ASSERT_STR_EQ(buffer, config->common.host, cleanup, "the valid dotted key must return the configured value");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_configuration_conf_set_rejects_long_config_key)
{
   struct json* payload = NULL;
   struct json* request = NULL;
   struct json* outcome = NULL;
   enum value_type type = ValueNone;
   bool restart_required = true;
   bool success = true;
   char long_key[201];
   char long_section[202];

   memset(long_key, 'k', 200);
   long_key[200] = '\0';

   memset(long_section, 's', 195);
   memcpy(long_section + 195, ".host", 6);

   MCTF_ASSERT_INT_EQ(pgagroal_management_create_header(MANAGEMENT_CONFIG_SET,
                                                        MANAGEMENT_COMPRESSION_NONE,
                                                        MANAGEMENT_ENCRYPTION_NONE,
                                                        MANAGEMENT_OUTPUT_FORMAT_TEXT,
                                                        &payload), 0,
                      cleanup, "unable to create the management header");
   MCTF_ASSERT_INT_EQ(pgagroal_management_create_request(payload, &request), 0,
                      cleanup, "unable to create the management request");

   pgagroal_json_put(request, MANAGEMENT_ARGUMENT_CONFIG_KEY, (uintptr_t)long_key, ValueString);
   pgagroal_json_put(request, MANAGEMENT_ARGUMENT_CONFIG_VALUE, (uintptr_t)"1", ValueString);

   pgagroal_conf_set(NULL, -1, MANAGEMENT_COMPRESSION_NONE, MANAGEMENT_ENCRYPTION_NONE,
                     payload, &restart_required, &success);

   outcome = (struct json*)pgagroal_json_get(payload, MANAGEMENT_CATEGORY_OUTCOME);
   MCTF_ASSERT_PTR_NONNULL(outcome, cleanup, "conf set must record a failure outcome");
   MCTF_ASSERT_INT_EQ((int)pgagroal_json_get_typed(outcome, MANAGEMENT_ARGUMENT_STATUS, &type), (int)false,
                      cleanup, "the outcome status must be false");
   MCTF_ASSERT_INT_EQ(type, ValueBool, cleanup, "the outcome status must be a boolean");
   MCTF_ASSERT_INT_EQ((int)pgagroal_json_get_typed(outcome, MANAGEMENT_ARGUMENT_ERROR, &type),
                      MANAGEMENT_ERROR_CONF_SET_ERROR, cleanup,
                      "the outcome error must be MANAGEMENT_ERROR_CONF_SET_ERROR");
   MCTF_ASSERT_INT_EQ(type, ValueInt32, cleanup, "the outcome error must be an int32");

   // The validation rejects the key before it is written, so the same payload
   // can be reused for an oversized section.
   pgagroal_json_put(request, MANAGEMENT_ARGUMENT_CONFIG_KEY, (uintptr_t)long_section, ValueString);

   restart_required = true;
   success = true;
   pgagroal_conf_set(NULL, -1, MANAGEMENT_COMPRESSION_NONE, MANAGEMENT_ENCRYPTION_NONE,
                     payload, &restart_required, &success);

   outcome = (struct json*)pgagroal_json_get(payload, MANAGEMENT_CATEGORY_OUTCOME);
   MCTF_ASSERT_PTR_NONNULL(outcome, cleanup, "conf set must record a failure outcome for an oversized section");
   MCTF_ASSERT_INT_EQ((int)pgagroal_json_get_typed(outcome, MANAGEMENT_ARGUMENT_STATUS, &type), (int)false,
                      cleanup, "the section outcome status must be false");
   MCTF_ASSERT_INT_EQ(type, ValueBool, cleanup, "the section outcome status must be a boolean");
   MCTF_ASSERT_INT_EQ((int)pgagroal_json_get_typed(outcome, MANAGEMENT_ARGUMENT_ERROR, &type),
                      MANAGEMENT_ERROR_CONF_SET_ERROR, cleanup,
                      "the section outcome error must be MANAGEMENT_ERROR_CONF_SET_ERROR");
   MCTF_ASSERT_INT_EQ(type, ValueInt32, cleanup, "the section outcome error must be an int32");

cleanup:
   pgagroal_json_destroy(payload);
   MCTF_FINISH();
}

static int
test_enum_to_str(char* where, int value)
{
   if (!where)
   {
      return 1;
   }

   switch (value)
   {
      case 0:
         snprintf(where, MISC_LENGTH, "%s", "off");
         break;
      case 1:
         snprintf(where, MISC_LENGTH, "%s", "foreground");
         break;
      case 2:
         snprintf(where, MISC_LENGTH, "%s", "background");
         break;
      default:
         return 1;
   }

   return 0;
}

MCTF_TEST(test_configuration_json_put_enum_value)
{
   struct json* res = NULL;
   struct json* nested = NULL;

   pgagroal_json_create(&res);

   pgagroal_json_put_enum_value(res, "validation", 1, test_enum_to_str);

   nested = (struct json*)pgagroal_json_get(res, "validation");
   MCTF_ASSERT_PTR_NONNULL(nested, cleanup, "nested object should exist");
   MCTF_ASSERT(pgagroal_json_contains_key(nested, "value"), cleanup, "should contain 'value' key");
   MCTF_ASSERT(pgagroal_json_contains_key(nested, "string_value"), cleanup, "should contain 'string_value' key");
   MCTF_ASSERT_INT_EQ((int)pgagroal_json_get(nested, "value"), 1, cleanup, "value should be 1");
   MCTF_ASSERT_STR_EQ((char*)pgagroal_json_get(nested, "string_value"), "foreground", cleanup, "string_value should be 'foreground'");

cleanup:
   pgagroal_json_destroy(res);
   MCTF_FINISH();
}

MCTF_TEST(test_configuration_json_put_time_value)
{
   struct json* res = NULL;
   struct json* nested = NULL;

   pgagroal_json_create(&res);

   // Seconds
   pgagroal_json_put_time_value(res, "idle_timeout", PGAGROAL_TIME_SEC(30), FORMAT_TIME_S);

   nested = (struct json*)pgagroal_json_get(res, "idle_timeout");
   MCTF_ASSERT_PTR_NONNULL(nested, cleanup, "seconds: nested object should exist");

   MCTF_ASSERT(pgagroal_json_contains_key(nested, "value"), cleanup, "seconds: should contain 'value' key");
   MCTF_ASSERT(pgagroal_json_contains_key(nested, "string_value"), cleanup, "seconds: should contain 'string_value' key");

   MCTF_ASSERT_INT_EQ((int)pgagroal_json_get(nested, "value"), 30, cleanup, "seconds: value should be 30");
   MCTF_ASSERT_STR_EQ((char*)pgagroal_json_get(nested, "string_value"), "30s", cleanup, "seconds: string_value should be '30s'");

   // Minutes
   pgagroal_json_put_time_value(res, "blocking_timeout", PGAGROAL_TIME_MIN(5), FORMAT_TIME_MIN);

   nested = (struct json*)pgagroal_json_get(res, "blocking_timeout");
   MCTF_ASSERT_PTR_NONNULL(nested, cleanup, "minutes: nested object should exist");

   MCTF_ASSERT(pgagroal_json_contains_key(nested, "value"), cleanup, "minutes: should contain 'value' key");
   MCTF_ASSERT(pgagroal_json_contains_key(nested, "string_value"), cleanup, "minutes: should contain 'string_value' key");

   MCTF_ASSERT_INT_EQ((int)pgagroal_json_get(nested, "value"), 5, cleanup, "minutes: value should be 5");
   MCTF_ASSERT_STR_EQ((char*)pgagroal_json_get(nested, "string_value"), "5m", cleanup, "minutes: string_value should be '5m'");

cleanup:
   pgagroal_json_destroy(res);
   MCTF_FINISH();
}

MCTF_TEST(test_configuration_json_put_size_value)
{
   struct json* res = NULL;
   struct json* nested = NULL;

   pgagroal_json_create(&res);

   pgagroal_json_put_size_value(res, "buffer_size", 4096);

   nested = (struct json*)pgagroal_json_get(res, "buffer_size");
   MCTF_ASSERT_PTR_NONNULL(nested, cleanup, "nested object should exist");
   MCTF_ASSERT(pgagroal_json_contains_key(nested, "value"), cleanup, "should contain 'value' key");
   MCTF_ASSERT(pgagroal_json_contains_key(nested, "string_value"), cleanup, "should contain 'string_value' key");
   MCTF_ASSERT_INT_EQ((int)pgagroal_json_get(nested, "value"), 4096, cleanup, "value should be 4096");
   MCTF_ASSERT_STR_EQ((char*)pgagroal_json_get(nested, "string_value"), "4096B", cleanup, "string_value should be '4096B'");

cleanup:
   pgagroal_json_destroy(res);
   MCTF_FINISH();
}
