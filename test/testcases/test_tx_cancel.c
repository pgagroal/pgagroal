/*
 * Copyright (C) 2026 The pgagroal community
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list
 * of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list
 * of conditions and the following disclaimer in the documentation and/or other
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
#include <configuration.h>
#include <pipeline.h>
#include <mctf.h>

#include <stdlib.h>
#include <string.h>

extern void* pipeline_shmem;

MCTF_TEST(test_tx_cancel_pool_full_worker_exit)
{
   void* saved_shmem = pipeline_shmem;
   struct cancel_table* table = NULL;
   int32_t pid = 0;
   int32_t secret = 0;
   int idx = -1;
   int idx_exit1 = -1;
   int idx_exit2 = -1;

   table = calloc(1, sizeof(*table));
   MCTF_ASSERT(table != NULL, cleanup, "failed to allocate cancel_table");
   table->next_pid = 1;
   pipeline_shmem = table;

   for (int i = 0; i < MAX_CANCEL_ENTRIES; i++)
   {
      MCTF_ASSERT(pgagroal_tx_cancel_alloc(&pid, &secret, &idx) == 0, cleanup, "alloc failed before full");
   }
   MCTF_ASSERT(pgagroal_tx_cancel_alloc(&pid, &secret, &idx) != 0, cleanup, "expected table full");

   /* Simulate two worker exits freeing their current cancel entry (mirrors worker.c) */
   pgagroal_tx_cancel_set_idx(0);
   pgagroal_tx_cancel_free_current();
   pgagroal_tx_cancel_free_current(); /* idempotent double-free */

   pgagroal_tx_cancel_set_idx(1);
   pgagroal_tx_cancel_free_current();

   MCTF_ASSERT(pgagroal_tx_cancel_alloc(&pid, &secret, &idx_exit1) == 0, cleanup, "realloc 1 failed");
   MCTF_ASSERT(pgagroal_tx_cancel_alloc(&pid, &secret, &idx_exit2) == 0, cleanup, "realloc 2 failed");
   MCTF_ASSERT(pgagroal_tx_cancel_alloc(&pid, &secret, &idx) != 0, cleanup, "expected table full again");

   pgagroal_tx_cancel_set_idx(idx_exit1);
   pgagroal_tx_cancel_free_current();
   pgagroal_tx_cancel_set_idx(idx_exit2);
   pgagroal_tx_cancel_free_current();

cleanup:
   pgagroal_tx_cancel_set_idx(-1);
   pipeline_shmem = saved_shmem;
   free(table);
   MCTF_FINISH();
}

MCTF_TEST(test_tx_cancel_isolation)
{
   void* saved_shmem = pipeline_shmem;
   void* saved_config = shmem;
   struct main_configuration* cfg = NULL;
   struct cancel_table* table = NULL;
   int32_t pid1 = 0, sec1 = 0;
   int32_t pid2 = 0, sec2 = 0;
   int idx1 = -1, idx2 = -1;
   int slot = -1;
   int32_t bpid = 0, bsec = 0;
   signed char srv = -1;

   table = calloc(1, sizeof(*table));
   cfg = calloc(1, sizeof(*cfg));
   MCTF_ASSERT(table != NULL && cfg != NULL, cleanup, "failed to allocate test structs");
   table->next_pid = 100;
   atomic_init(&cfg->states[0], STATE_IN_USE);
   atomic_init(&cfg->states[1], STATE_IN_USE);
   atomic_init(&cfg->connections[0].generation, 10);
   atomic_init(&cfg->connections[1].generation, 20);
   cfg->connections[0].backend_pid = 1001;
   cfg->connections[1].backend_pid = 1002;
   cfg->connections[0].backend_secret = 5001;
   cfg->connections[1].backend_secret = 5002;

   pipeline_shmem = table;
   shmem = cfg;

   MCTF_ASSERT(pgagroal_tx_cancel_alloc(&pid1, &sec1, &idx1) == 0, cleanup, "alloc 1 failed");
   MCTF_ASSERT(pgagroal_tx_cancel_alloc(&pid2, &sec2, &idx2) == 0, cleanup, "alloc 2 failed");
   MCTF_ASSERT(idx1 != idx2 && pid1 != pid2, cleanup, "entries not isolated");

   pgagroal_tx_cancel_bind(idx1, 0, 10);
   pgagroal_tx_cancel_bind(idx2, 1, 20);

   MCTF_ASSERT(pgagroal_tx_cancel_lookup(pid1, sec2, &slot, &bpid, &bsec, &srv) != 0, cleanup, "cross-secret lookup succeeded");

   MCTF_ASSERT(pgagroal_tx_cancel_lookup(pid1, sec1, &slot, &bpid, &bsec, &srv) == 0, cleanup, "lookup 1 failed");
   MCTF_ASSERT(slot == 0 && bpid == 1001 && bsec == 5001, cleanup, "wrong binding for entry 1");

   MCTF_ASSERT(pgagroal_tx_cancel_lookup(pid2, sec2, &slot, &bpid, &bsec, &srv) == 0, cleanup, "lookup 2 failed");
   MCTF_ASSERT(slot == 1 && bpid == 1002 && bsec == 5002, cleanup, "wrong binding for entry 2");

   pgagroal_tx_cancel_set_idx(idx1);
   pgagroal_tx_cancel_free_current();
   MCTF_ASSERT(pgagroal_tx_cancel_lookup(pid1, sec1, &slot, &bpid, &bsec, &srv) != 0, cleanup, "freed entry still found");
   MCTF_ASSERT(pgagroal_tx_cancel_lookup(pid2, sec2, &slot, &bpid, &bsec, &srv) == 0, cleanup, "entry 2 affected by freeing entry 1");

cleanup:
   pgagroal_tx_cancel_set_idx(-1);
   pipeline_shmem = saved_shmem;
   shmem = saved_config;
   free(table);
   free(cfg);
   MCTF_FINISH();
}
