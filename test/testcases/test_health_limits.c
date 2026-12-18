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
#include <health.h>
#include <mctf.h>

MCTF_TEST(test_health_limits_fit)
{
   MCTF_ASSERT(pgagroal_health_connection_limits_fit(20, 0, 25, 3), cleanup, "pool of 20 fits in 25 - 3");
   MCTF_ASSERT(pgagroal_health_connection_limits_fit(22, 22, 25, 3), cleanup, "pool equal to the available slots fits");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_health_limits_pool_too_large)
{
   MCTF_ASSERT(!pgagroal_health_connection_limits_fit(25, 0, 25, 3), cleanup, "pool of 25 does not fit in 25 - 3");
   MCTF_ASSERT(!pgagroal_health_connection_limits_fit(26, 0, 25, 0), cleanup, "pool of 26 does not fit in 25");

cleanup:
   MCTF_FINISH();
}

MCTF_TEST(test_health_limits_sum_too_large)
{
   MCTF_ASSERT(!pgagroal_health_connection_limits_fit(10, 23, 25, 3), cleanup, "limit entries adding up to 23 do not fit in 25 - 3");

cleanup:
   MCTF_FINISH();
}
