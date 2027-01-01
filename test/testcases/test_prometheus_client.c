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
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */
#include <pgagroal.h>
#include <console.h>
#include <mctf.h>
#include <prometheus.h>
#include <prometheus_client.h>
#include <shmem.h>
#include <tscommon.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

struct mock_http_server_args
{
   int listen_fd;
   const char* response;
};

static void*
mock_http_server_thread(void* arg)
{
   struct mock_http_server_args* args = (struct mock_http_server_args*)arg;
   int client_fd = accept(args->listen_fd, NULL, NULL);
   if (client_fd >= 0)
   {
      char req_buf[1024];
      ssize_t n = recv(client_fd, req_buf, sizeof(req_buf), 0);
      (void)n;

      size_t len = strlen(args->response);
      size_t sent = 0;
      while (sent < len)
      {
         ssize_t w = send(client_fd, args->response + sent, len - sent, 0);
         if (w <= 0)
         {
            break;
         }
         sent += (size_t)w;
      }

      shutdown(client_fd, SHUT_WR);
      close(client_fd);
   }

   return NULL;
}

static int
run_mock_chunked_scrape(const char* response, int* out_res)
{
   int listen_fd = -1;
   struct sockaddr_in addr;
   socklen_t addr_len = sizeof(addr);
   pthread_t tid;
   bool thread_started = false;
   struct mock_http_server_args args;
   struct prometheus_bridge* bridge = NULL;
   struct main_configuration* cfg = NULL;
   void* orig_shmem = shmem;
   int rc = 1;

   listen_fd = socket(AF_INET, SOCK_STREAM, 0);
   if (listen_fd < 0)
   {
      goto cleanup;
   }

   memset(&addr, 0, sizeof(addr));
   addr.sin_family = AF_INET;
   addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
   addr.sin_port = 0;

   if (bind(listen_fd, (struct sockaddr*)&addr, sizeof(addr)) != 0)
   {
      goto cleanup;
   }

   if (listen(listen_fd, 1) != 0)
   {
      goto cleanup;
   }

   if (getsockname(listen_fd, (struct sockaddr*)&addr, &addr_len) != 0)
   {
      goto cleanup;
   }

   cfg = calloc(1, sizeof(struct main_configuration));
   if (cfg == NULL)
   {
      goto cleanup;
   }

   if (orig_shmem != NULL)
   {
      memcpy(cfg, orig_shmem, sizeof(struct main_configuration));
   }

   snprintf(cfg->common.host, sizeof(cfg->common.host), "127.0.0.1");
   cfg->common.metrics = (int)ntohs(addr.sin_port);
   cfg->common.metrics_cert_file[0] = '\0';
   cfg->common.metrics_key_file[0] = '\0';
   shmem = cfg;

   if (pgagroal_prometheus_client_create_bridge(&bridge) != 0)
   {
      goto cleanup;
   }

   args.listen_fd = listen_fd;
   args.response = response;

   if (pthread_create(&tid, NULL, mock_http_server_thread, &args) != 0)
   {
      goto cleanup;
   }
   thread_started = true;

   *out_res = pgagroal_prometheus_client_get(0, bridge);
   rc = 0;

cleanup:
   if (thread_started)
   {
      pthread_join(tid, NULL);
   }
   if (listen_fd >= 0)
   {
      close(listen_fd);
   }
   pgagroal_prometheus_client_destroy_bridge(bridge);
   shmem = orig_shmem;
   free(cfg);
   return rc;
}

MCTF_TEST(test_prometheus_client_chunked_valid_extension)
{
   int res = 0;
   const char* valid_ext_response =
      "HTTP/1.1 200 OK\r\n"
      "Transfer-Encoding: chunked\r\n"
      "\r\n"
      "1b;name=val\r\n"
      "# TYPE test_metric counter\n"
      "\r\n"
      "e\r\n"
      "test_metric 1\n"
      "\r\n"
      "0\r\n"
      "\r\n";

   MCTF_ASSERT_INT_EQ(run_mock_chunked_scrape(valid_ext_response, &res), 0, cleanup, "mock scrape setup for valid chunked metrics failed");
   MCTF_ASSERT_INT_EQ(res, 0, cleanup, "valid chunked metrics with extension must succeed");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST_NEGATIVE(test_prometheus_client_chunked_bounds)
{
   int res = 0;
   const char* wrap_response =
      "HTTP/1.1 200 OK\r\n"
      "Transfer-Encoding: chunked\r\n"
      "\r\n"
      "ffffffffffffffff\r\n"
      "hello\r\n"
      "0\r\n"
      "\r\n";
   const char* neg_response =
      "HTTP/1.1 200 OK\r\n"
      "Transfer-Encoding: chunked\r\n"
      "\r\n"
      "-1\r\n"
      "hello\r\n"
      "0\r\n"
      "\r\n";

   MCTF_ASSERT_INT_EQ(run_mock_chunked_scrape(wrap_response, &res), 0, cleanup, "mock scrape setup for wraparound failed");
   MCTF_ASSERT(res != 0, cleanup, "UINT64_MAX chunk length must fail");

   res = 0;
   MCTF_ASSERT_INT_EQ(run_mock_chunked_scrape(neg_response, &res), 0, cleanup, "mock scrape setup for negative chunk failed");
   MCTF_ASSERT(res != 0, cleanup, "negative chunk length must fail");

cleanup:
   MCTF_FINISH();
}

static int
send_malformed_http_and_read(bool use_console, const char* req, char* resp, size_t resp_size)
{
   int sv[2] = {-1, -1};
   pid_t pid;
   int status = 0;
   size_t total = 0;
   ssize_t n;

   if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
   {
      return 1;
   }

   pid = fork();
   if (pid < 0)
   {
      close(sv[0]);
      close(sv[1]);
      return 1;
   }

   if (pid == 0)
   {
      close(sv[0]);
      if (use_console)
      {
         pgagroal_console(NULL, sv[1]);
      }
      else
      {
         pgagroal_prometheus(NULL, sv[1]);
      }
      _exit(0);
   }

   close(sv[1]);
   n = send(sv[0], req, strlen(req), 0);
   if (n < 0 || (size_t)n != strlen(req))
   {
      close(sv[0]);
      waitpid(pid, &status, 0);
      return 1;
   }

   while (total + 1 < resp_size)
   {
      n = recv(sv[0], resp + total, resp_size - 1 - total, 0);
      if (n <= 0)
      {
         break;
      }
      total += (size_t)n;
   }
   resp[total] = '\0';
   close(sv[0]);

   if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status))
   {
      return 1;
   }

   return 0;
}

MCTF_TEST(test_http_resolve_page_malformed_get)
{
   char resp[512];
   const char* malformed[] = {"GET", "GET ", "GET /", "GET /metrics\r\n", "GET /api\r\n"};
   void* orig_shmem = shmem;
   void* orig_prometheus_shmem = prometheus_shmem;
   struct main_configuration* cfg = NULL;
   size_t prometheus_shmem_size = 0;

   pgagroal_test_setup();

   cfg = calloc(1, sizeof(struct main_configuration));
   MCTF_ASSERT_PTR_NONNULL(cfg, cleanup, "calloc main_configuration failed");
   if (orig_shmem != NULL)
   {
      memcpy(cfg, orig_shmem, sizeof(struct main_configuration));
   }
   cfg->common.metrics = 9090;
   cfg->common.authentication_timeout = PGAGROAL_TIME_SEC(5);
   shmem = cfg;

   if (orig_prometheus_shmem == NULL)
   {
      MCTF_ASSERT_INT_EQ(pgagroal_init_prometheus(&prometheus_shmem_size, &prometheus_shmem), 0,
                         cleanup, "pgagroal_init_prometheus failed");
   }

   for (size_t i = 0; i < sizeof(malformed) / sizeof(malformed[0]); i++)
   {
      MCTF_ASSERT_INT_EQ(send_malformed_http_and_read(false, malformed[i], resp, sizeof(resp)), 0,
                         cleanup, "prometheus handler crashed or failed on malformed request %s", malformed[i]);
      MCTF_ASSERT_PTR_NONNULL(strstr(resp, "400 Bad Request"), cleanup,
                              "prometheus expected 400 Bad Request for %s, got: %s", malformed[i], resp);

      MCTF_ASSERT_INT_EQ(send_malformed_http_and_read(true, malformed[i], resp, sizeof(resp)), 0,
                         cleanup, "console handler crashed or failed on malformed request %s", malformed[i]);
      MCTF_ASSERT_PTR_NONNULL(strstr(resp, "400 Bad Request"), cleanup,
                              "console expected 400 Bad Request for %s, got: %s", malformed[i], resp);
   }

cleanup:
   if (orig_prometheus_shmem == NULL && prometheus_shmem != NULL)
   {
      pgagroal_destroy_shared_memory(prometheus_shmem, prometheus_shmem_size);
      prometheus_shmem = NULL;
   }
   else
   {
      prometheus_shmem = orig_prometheus_shmem;
   }
   shmem = orig_shmem;
   free(cfg);
   pgagroal_test_teardown();
   MCTF_FINISH();
}
