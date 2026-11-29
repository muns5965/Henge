/* hv_poll_due (devices/poll_limit.h): first call passes, calls inside the interval are refused, the next interval passes, a backwards clock passes, a 17,000 calls/s tick is cut to
 * <= 1,000/s, and 8 threads racing for one interval produce exactly one winner. SPDX-License-Identifier: MIT */
#include "../devices/poll_limit.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", m); fails++; } } while (0)
#define MIN 1000000ll

static atomic_llong g_last; static atomic_int g_wins; static long long g_now;
static void *racer(void *a) { (void)a; if (hv_poll_due(&g_last, g_now, MIN)) atomic_fetch_add(&g_wins, 1); return NULL; }

int main(void) {
    atomic_llong l = 0;
    CHECK(hv_poll_due(&l, 5000000000ll, MIN), "first call passes");
    CHECK(!hv_poll_due(&l, 5000000000ll + MIN - 1, MIN), "inside the interval is refused");
    CHECK(hv_poll_due(&l, 5000000000ll + MIN, MIN), "exactly one interval later passes");
    CHECK(hv_poll_due(&l, 100, MIN), "a clock that went backwards passes (and re-bases)");
    CHECK(!hv_poll_due(&l, 100 + 10, MIN), "after the re-base the interval applies again");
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
    if (fails) return 1;
    puts("poll limit: all checks passed");
    return 0;
}
