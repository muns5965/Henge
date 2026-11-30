/* hv_poll_due (devices/poll_limit.h): first call passes, calls inside the interval are refused, the next interval passes, a backwards clock passes, a 17,000 calls/s tick is cut to
 * <= 1,000/s, and 8 threads racing for one interval produce exactly one winner (also when the threads carry different timestamps), and an unreadable clock lets the poll through. SPDX-License-Identifier: MIT */
#include "../devices/poll_limit.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", m); fails++; } } while (0)
#define MIN 1000000ll

static atomic_llong g_last; static atomic_int g_wins; static long long g_now;
static long long g_skew;   /* per-thread offset of the timestamp */
static void *skewer(void *a) { long long off = (long long)(intptr_t)a * g_skew; if (hv_poll_due(&g_last, g_now + off, MIN)) atomic_fetch_add(&g_wins, 1); return NULL; }
static void *racer(void *a) { (void)a; if (hv_poll_due(&g_last, g_now, MIN)) atomic_fetch_add(&g_wins, 1); return NULL; }

int main(void) {
    atomic_llong l = 0;
    CHECK(hv_poll_due(&l, 5000000000ll, MIN), "first call passes");
    CHECK(!hv_poll_due(&l, 5000000000ll + MIN - 1, MIN), "inside the interval is refused");
    CHECK(hv_poll_due(&l, 5000000000ll + MIN, MIN), "exactly one interval later passes");
    CHECK(hv_poll_due(&l, 100, MIN), "a clock that jumped back by more than an interval passes (and re-bases)");
    CHECK(!hv_poll_due(&l, 100 + 10, MIN), "after the re-base the interval applies again");
    /* skew: a thread whose timestamp is a little OLDER than the recorded one is inside the interval, not a clock reset */
    atomic_llong k = 0;
    CHECK(hv_poll_due(&k, 7000000000ll + 500, MIN), "skew: first passes");
    CHECK(!hv_poll_due(&k, 7000000000ll, MIN), "skew: an older timestamp (500 ns behind) is refused");
    CHECK(!hv_poll_due(&k, 7000000000ll + 500 - (MIN - 1), MIN), "skew: just under one interval behind is refused");
    CHECK(hv_poll_due(&k, 7000000000ll + 500 - MIN, MIN), "skew: a whole interval behind is a reset and passes");
    /* clock failure: an invalid clock id makes clock_gettime fail; the poll is allowed and nothing is recorded */
    atomic_llong f = 123456789ll; clockid_t bad = (clockid_t)-12345;
    struct timespec tsx; CHECK(clock_gettime(bad, &tsx) != 0 && errno == EINVAL, "precondition: the invalid clock id fails");
    CHECK(hv_poll_due_clock(&f, bad, MIN), "clock failure: poll allowed (fail open)");
    CHECK(hv_poll_due_clock(&f, bad, MIN), "clock failure: still allowed on every call");
    CHECK(atomic_load(&f) == 123456789ll, "clock failure: the recorded time is untouched");
    atomic_llong g = 0;
    CHECK(hv_poll_due_clock(&g, CLOCK_MONOTONIC, MIN), "real clock: first call passes");
    CHECK(!hv_poll_due_clock(&g, CLOCK_MONOTONIC, 60ll * 1000000000ll), "real clock: second call within a minute is refused");
    /* 17,000 ticks/s for 10 s (one every ~58.8 us) */
    atomic_llong r = 0; long long t = 1000000000ll; int passed = 0, total = 0;
    for (int i = 0; i < 170000; i++) { t += 58824; total++; if (hv_poll_due(&r, t, MIN)) passed++; }
    printf("17k/s x 10 s: %d of %d ticks reach the library (%.0f/s)\n", passed, total, passed / 10.0);
    CHECK(passed <= 10010 && passed >= 9000, "17,000 ticks/s are cut to about 1,000/s");
    /* a slow tick (10 ms) is never delayed */
    atomic_llong s = 0; int sp = 0; t = 2000000000ll;
    for (int i = 0; i < 100; i++) { t += 10000000ll; if (hv_poll_due(&s, t, MIN)) sp++; }
    CHECK(sp == 100, "ticks 10 ms apart all pass (no added latency)");
    /* concurrency: 8 threads, same instant */
    for (int round = 0; round < 200; round++) {
        atomic_store(&g_last, 0); atomic_store(&g_wins, 0); g_now = 3000000000ll + round * 10 * MIN;
        atomic_store(&g_last, g_now - 10 * MIN);
        pthread_t th[8]; for (int i = 0; i < 8; i++) pthread_create(&th[i], NULL, racer, NULL);
        for (int i = 0; i < 8; i++) pthread_join(th[i], NULL);
        if (atomic_load(&g_wins) != 1) { CHECK(0, "exactly one winner among 8 racing threads"); break; }
    }
    /* threads with DIFFERENT timestamps (0..7 x 100 ns, all inside one interval): still exactly one winner */
    g_skew = 100;
    for (int round = 0; round < 200; round++) {
        atomic_store(&g_wins, 0); g_now = 4000000000ll + round * 10 * MIN; atomic_store(&g_last, g_now - 10 * MIN);
        pthread_t th[8]; for (int i = 0; i < 8; i++) pthread_create(&th[i], NULL, skewer, (void *)(intptr_t)i);
        for (int i = 0; i < 8; i++) pthread_join(th[i], NULL);
        if (atomic_load(&g_wins) != 1) { CHECK(0, "different timestamps inside one interval: exactly one winner"); break; }
    }
    /* timestamps spread over 2.8 intervals arrive in any order; a thread that is a whole interval behind looks like a clock reset and may pass, so only "at least one winner, and the
     * recorded time is one of the timestamps" is promised here (the one-winner rule holds for skew below one interval, checked above) */
    g_skew = MIN * 4 / 10;
    for (int round = 0; round < 200; round++) {
        atomic_store(&g_wins, 0); g_now = 5000000000ll + round * 100 * MIN; atomic_store(&g_last, g_now - 10 * MIN);
        pthread_t th[8]; for (int i = 0; i < 8; i++) pthread_create(&th[i], NULL, skewer, (void *)(intptr_t)i);
        for (int i = 0; i < 8; i++) pthread_join(th[i], NULL);
        long long rec = atomic_load(&g_last) - g_now;
        if (atomic_load(&g_wins) < 1 || rec < 0 || rec > 7 * g_skew || rec % g_skew != 0) { CHECK(0, "wide timestamps: at least one winner and a recorded time from the set"); break; }
    }
    if (fails) return 1;
    puts("poll limit: all checks passed");
    return 0;
}
