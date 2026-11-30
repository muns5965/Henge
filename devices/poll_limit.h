/* Rate limit for the completion poll of the lagfx glue (pvg_lagfx.c). Pure function of time so that it can be tested without the library. SPDX-License-Identifier: MIT */
#ifndef HV_POLL_LIMIT_H
#define HV_POLL_LIMIT_H
#include <stdatomic.h>
#include <stdbool.h>
#include <time.h>

/* True when a poll may run at `now_ns` and records it; false when the previous one was less than `min_ns` ago. The first call (last == 0) always passes. Safe from several
 * threads: at most one thread wins each interval (compare-exchange), the losers skip.
 * Timestamps of racing threads are read before the compare-exchange, so a thread may arrive with a timestamp slightly OLDER than the recorded one (skew, not a clock reset).
 * That counts as inside the interval (refused). Only a jump back of a whole interval or more (clock reset) passes and re-bases, so a reset cannot freeze the poll. */
static inline bool hv_poll_due(atomic_llong *last_ns, long long now_ns, long long min_ns) {
    long long last = atomic_load(last_ns);
    if (last != 0 && now_ns - last < min_ns && last - now_ns < min_ns) return false;
    return atomic_compare_exchange_strong(last_ns, &last, now_ns);
}

/* Same, reading CLOCK_MONOTONIC (or `clk`). If the clock cannot be read the poll is ALLOWED and nothing is recorded (fail open): a poll costs a little CPU, but a refused poll
 * would leave a finished GPU fence unnoticed and the guest waiting for its stamp for as long as the clock keeps failing. */
static inline bool hv_poll_due_clock(atomic_llong *last_ns, clockid_t clk, long long min_ns) {
    struct timespec ts;
    if (clock_gettime(clk, &ts) != 0) return true;
    return hv_poll_due(last_ns, (long long)ts.tv_sec * 1000000000ll + ts.tv_nsec, min_ns);
}
#endif
