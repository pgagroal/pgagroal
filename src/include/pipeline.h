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

#ifndef PGAGROAL_PIPELINE_H
#define PGAGROAL_PIPELINE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <ev.h>
#include <worker.h>

#include <stdlib.h>

#define PIPELINE_AUTO        -1
#define PIPELINE_PERFORMANCE 0
#define PIPELINE_SESSION     1
#define PIPELINE_TRANSACTION 2

typedef int (*initialize)(void *, void **, size_t *);
typedef void (*start)(struct event_loop *, struct worker_io *);
typedef void (*callback)(struct io_watcher *);
typedef void (*stop)(struct event_loop *, struct worker_io *);
typedef void (*destroy)(void *, size_t);
typedef void (*periodic)(void);

/** @struct pipeline
 * Define the structure for a pipeline
 */
struct pipeline
{
   initialize initialize; /**< The initialize function for the pipeline */
   start start;           /**< The start function */
   callback client;       /**< The callback for the client */
   callback server;       /**< The callback for the server */
   stop stop;             /**< The stop function */
   destroy destroy;       /**< The destroy function for the pipeline */
   periodic periodic;     /**< The periodic function for the pipeline */
};

/**
 * Get the performance pipeline
 * @return The structure
 */
struct pipeline performance_pipeline(void);

/**
 * Get the session pipeline
 * @return The structure
 */
struct pipeline session_pipeline(void);

/**
 * Get the transaction pipeline
 * @return The structure
 */
struct pipeline transaction_pipeline(void);

/**
 * Reset the in-flight ReadyForQuery state for the transaction pipeline
 */
void pgagroal_transaction_pipeline_rfq_reset(void);

/**
 * Track an outgoing frontend message that affects ReadyForQuery / COPY IN state
 * @param kind The PostgreSQL frontend message kind byte
 */
void pgagroal_transaction_pipeline_client_msg(char kind);

/**
 * Track an incoming backend message for ReadyForQuery / COPY IN state
 * @param kind The PostgreSQL backend message kind byte
 */
void pgagroal_transaction_pipeline_server_msg(char kind);

/**
 * Check whether the transaction pipeline may return the backend connection
 * @param saw_rfq Whether a ReadyForQuery was observed in the current chunk
 * @param in_tx Whether the backend is currently inside a transaction
 * @return True if no transaction is active and no ReadyForQuery is pending
 */
bool pgagroal_transaction_pipeline_can_return(bool saw_rfq, bool in_tx);

#ifdef __cplusplus
}
#endif

#endif
