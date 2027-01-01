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

#include <pgagroal.h>
#include <message.h>
#include <network.h>
#include <utils.h>

#include <tsclient.h>
#include <mctf.h>

#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PROTOCOL_3_0 196608
#define PROTOCOL_3_2 196610
#define PQ_OPTION    "_pq_.test_protocol_negotiation"

// Build a startup message for the test user and database, with an optional option
static int
create_startup(int32_t version, char* option, char* data)
{
   char* parameters[] = {"user", user, "database", database, option, ""};
   int count = option != NULL ? 6 : 4;
   int offset = 8;

   for (int i = 0; i < count; i++)
   {
      pgagroal_write_string(data + offset, parameters[i]);
      offset += strlen(parameters[i]);
      pgagroal_write_byte(data + offset, 0);
      offset++;
   }

   pgagroal_write_byte(data + offset, 0);
   offset++;

   pgagroal_write_int32(data, offset);
   pgagroal_write_int32(data + 4, version);

   return offset;
}

// Read until ReadyForQuery, EOF or 10 seconds
static int
read_until_ready(int fd, char* data, int size)
{
   struct pollfd pfd;
   int length = 0;
   ssize_t n;

   pfd.fd = fd;
   pfd.events = POLLIN;
   pfd.revents = 0;

   while (length < size && poll(&pfd, 1, 10000) == 1)
   {
      n = read(fd, data + length, size - length);
      if (n <= 0)
      {
         break;
      }

      length += n;
      if (length >= 6 && data[length - 6] == 'Z')
      {
         break;
      }
   }

   return length;
}

// A 3.2 startup with a _pq_ option gets 3.0 and the option back as unsupported
MCTF_TEST(test_protocol_negotiate_message)
{
   char startup[BUFFER_SIZE];
   char data[BUFFER_SIZE];
   int sv[2] = {-1, -1};
   int length;
   struct message msg;

   memset(&msg, 0, sizeof(struct message));
   msg.length = create_startup(PROTOCOL_3_2, PQ_OPTION, startup);
   msg.data = startup;

   MCTF_ASSERT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, cleanup, "socketpair failed");
   MCTF_ASSERT_INT_EQ(pgagroal_write_negotiate_protocol_version(NULL, sv[1], &msg), MESSAGE_STATUS_OK, cleanup, "write failed");

   length = read(sv[0], data, sizeof(data));
   MCTF_ASSERT_INT_EQ(length, (int)(13 + strlen(PQ_OPTION) + 1), cleanup, "message size");
   MCTF_ASSERT(data[0] == 'v', cleanup, "kind must be 'v'");
   MCTF_ASSERT_INT_EQ(pgagroal_read_int32(data + 1), length - 1, cleanup, "declared length excludes the tag byte");
   MCTF_ASSERT_INT_EQ(pgagroal_read_int32(data + 5), PROTOCOL_3_0, cleanup, "negotiated version must be 3.0");
   MCTF_ASSERT_INT_EQ(pgagroal_read_int32(data + 9), 1, cleanup, "one option must be unsupported");
   MCTF_ASSERT_STR_EQ(data + 13, PQ_OPTION, cleanup, "unsupported option name");

cleanup:
   if (sv[0] != -1)
   {
      close(sv[0]);
   }
   if (sv[1] != -1)
   {
      close(sv[1]);
   }
   MCTF_FINISH();
}

// A plain 3.0 startup needs no negotiation, so nothing is written
MCTF_TEST(test_protocol_negotiate_none)
{
   char startup[BUFFER_SIZE];
   int sv[2] = {-1, -1};
   struct pollfd pfd;
   struct message msg;

   memset(&msg, 0, sizeof(struct message));
   msg.length = create_startup(PROTOCOL_3_0, NULL, startup);
   msg.data = startup;

   MCTF_ASSERT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, cleanup, "socketpair failed");
   MCTF_ASSERT_INT_EQ(pgagroal_write_negotiate_protocol_version(NULL, sv[1], &msg), MESSAGE_STATUS_OK, cleanup, "write failed");

   pfd.fd = sv[0];
   pfd.events = POLLIN;
   pfd.revents = 0;
   MCTF_ASSERT_INT_EQ(poll(&pfd, 1, 0), 0, cleanup, "nothing must be written");

cleanup:
   if (sv[0] != -1)
   {
      close(sv[0]);
   }
   if (sv[1] != -1)
   {
      close(sv[1]);
   }
   MCTF_FINISH();
}

// A 3.2 client with a _pq_ option is negotiated down to 3.0 and then authenticated
MCTF_TEST(test_protocol_negotiate_connection)
{
   char data[BUFFER_SIZE];
   char terminate[5];
   int fd = -1;
   int length;
   int next;
   struct main_configuration* config = (struct main_configuration*)shmem;

   MCTF_ASSERT(config != NULL, cleanup, "no configuration");
   MCTF_ASSERT(pgagroal_connect(config->common.host, config->common.port, &fd, false, false) == 0, cleanup, "connect failed");

   length = create_startup(PROTOCOL_3_2, PQ_OPTION, data);
   MCTF_ASSERT(write(fd, data, length) == length, cleanup, "startup write failed");

   length = read_until_ready(fd, data, sizeof(data));
   MCTF_ASSERT(length > 13 && data[0] == 'v', cleanup, "first reply must be NegotiateProtocolVersion");
   MCTF_ASSERT_INT_EQ(pgagroal_read_int32(data + 5), PROTOCOL_3_0, cleanup, "negotiated version must be 3.0");
   MCTF_ASSERT_INT_EQ(pgagroal_read_int32(data + 9), 1, cleanup, "one option must be unsupported");
   MCTF_ASSERT_STR_EQ(data + 13, PQ_OPTION, cleanup, "unsupported option name");

   next = 1 + pgagroal_read_int32(data + 1);
   MCTF_ASSERT(next < length && data[next] == 'R', cleanup, "authentication must follow");
   MCTF_ASSERT(data[length - 6] == 'Z', cleanup, "connection must become ready");

   pgagroal_write_byte(&terminate, 'X');
   pgagroal_write_int32(&terminate[1], 4);
   MCTF_ASSERT(write(fd, terminate, sizeof(terminate)) == sizeof(terminate), cleanup, "terminate write failed");

cleanup:
   if (fd != -1)
   {
      pgagroal_disconnect(fd);
   }
   MCTF_FINISH();
}
