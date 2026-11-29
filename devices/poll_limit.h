/* Rate limit for the completion poll of the lagfx glue (pvg_lagfx.c). Pure function of time so that it can be tested without the library. SPDX-License-Identifier: MIT */
#ifndef HV_POLL_LIMIT_H
#define HV_POLL_LIMIT_H
#include <stdatomic.h>
#include <stdbool.h>

/* True when a poll may run at `now_ns` and records it; false when the previous one was less than `min_ns` ago. The first call (last == 0) and a clock that went backwards always
 * pass. Safe from several threads: at most one thread wins each interval (compare-exchange), the losers skip. */
static inline bool hv_poll_due(atomic_llong *last_ns, long long now_ns, long long min_ns) {
    long long last = atomic_load(last_ns);
    if (last != 0 && now_ns >= last && now_ns - last < min_ns) return false;
    return atomic_compare_exchange_strong(last_ns, &last, now_ns);
}
#endif
