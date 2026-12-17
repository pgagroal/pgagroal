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
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */
#include <pgagroal.h>
#include <art.h>
#include <deque.h>
#include <mctf.h>
#include <prometheus_client.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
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
run_mock_scrape(const char* response, int* out_res, struct prometheus_bridge** out_bridge)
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
   if (out_bridge != NULL && *out_res == 0)
   {
      *out_bridge = bridge;
      bridge = NULL;
   }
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

static int
run_mock_chunked_scrape(const char* response, int* out_res)
{
   return run_mock_scrape(response, out_res, NULL);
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

MCTF_TEST(test_prometheus_client_subset_labels)
{
   int res = 0;
   struct prometheus_bridge* bridge = NULL;
   struct prometheus_metric* metric = NULL;
   struct deque_iterator* iter = NULL;
   const char* values[3] = {"10", "20", "30"};
   uint32_t expected_attrs[3] = {3, 2, 1};
   int idx = 0;
   const char* body =
      "# HELP test_metric A test metric\n"
      "# TYPE test_metric gauge\n"
      "test_metric{server=\"primary\",db=\"app\"} 10\n"
      "test_metric{server=\"primary\"} 20\n"
      "test_metric 30\n";
   char response[512];

   snprintf(response, sizeof(response),
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/plain; version=0.0.4\r\n"
            "Content-Length: %zu\r\n"
            "Connection: close\r\n\r\n%s",
            strlen(body), body);

   MCTF_ASSERT_INT_EQ(run_mock_scrape(response, &res, &bridge), 0, cleanup, "mock scrape setup failed");
   MCTF_ASSERT_INT_EQ(res, 0, cleanup, "prometheus client scrape must succeed");
   MCTF_ASSERT_PTR_NONNULL(bridge, cleanup, "bridge must not be NULL");

   metric = (struct prometheus_metric*)pgagroal_art_search(bridge->metrics, (char*)"test_metric");
   MCTF_ASSERT_PTR_NONNULL(metric, cleanup, "test_metric not found in bridge");
   MCTF_ASSERT_INT_EQ((int)pgagroal_deque_size(metric->definitions), 3, cleanup, "expected 3 distinct label definitions");

   MCTF_ASSERT_INT_EQ(pgagroal_deque_iterator_create(metric->definitions, &iter), 0, cleanup, "iterator create failed");
   while (pgagroal_deque_iterator_next(iter))
   {
      struct prometheus_attributes* attrs = (struct prometheus_attributes*)iter->value->data;
      struct prometheus_value* val = NULL;

      MCTF_ASSERT(idx < 3, cleanup, "unexpected extra definition");
      MCTF_ASSERT_INT_EQ((int)pgagroal_deque_size(attrs->attributes), (int)expected_attrs[idx], cleanup, "unexpected attribute count");
      MCTF_ASSERT_INT_EQ((int)pgagroal_deque_size(attrs->values), 1, cleanup, "expected 1 value per definition");

      val = (struct prometheus_value*)pgagroal_deque_peek(attrs->values, NULL);
      MCTF_ASSERT_PTR_NONNULL(val, cleanup, "missing value");
      MCTF_ASSERT_INT_EQ(strcmp(val->value, values[idx]), 0, cleanup, "unexpected sample value");
      idx++;
   }

cleanup:
   pgagroal_deque_iterator_destroy(iter);
   pgagroal_prometheus_client_destroy_bridge(bridge);
   MCTF_FINISH();
}
