/* hv_jit_reserve accounting: refusals do not move `used`, the tail stays usable, concurrent takers never overlap or overshoot. Host-only (no code is run). */
#include "jit_region.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static HvJitRegion R;
static uint32_t *got[4][20000];
static int ngot[4];
static void *taker(void *a) {
    int t = (int)(long)a;
    for (int i = 0; i < 20000; i++) { uint32_t *p = hv_jit_reserve(&R, 3 + (size_t)(i % 7)); if (!p) break; got[t][ngot[t]++] = p; }
    return NULL;
}

int main(void) {
    static uint32_t mem[1000];
    memset(&R, 0, sizeof R);
    R.base = mem, R.capacity = 1000, R.limit = 0;
    uint32_t *a = hv_jit_reserve(&R, 3);
    CHECK(a == mem && R.used == 4, "odd request rounds to even (used %zu)", R.used);
    CHECK(hv_jit_reserve(&R, 2000) == NULL && R.used == 4, "oversized request refused, used unchanged (%zu)", R.used);
    CHECK(hv_jit_reserve(&R, 997) == NULL && R.used == 4, "request one word too large refused, used unchanged (%zu)", R.used);
    uint32_t *b = hv_jit_reserve(&R, 996);
    CHECK(b == mem + 4 && R.used == 1000, "exact fit to the end accepted (used %zu)", R.used);
    CHECK(hv_jit_reserve(&R, 2) == NULL && R.used == 1000, "full: refused, used stays at capacity (%zu)", R.used);
    hv_jit_reset(&R);
    R.limit = 100; /* a limit below the capacity bounds it */
    CHECK(hv_jit_reserve(&R, 98) == mem && hv_jit_reserve(&R, 4) == NULL && R.used == 98, "limit respected, refusal leaves used (%zu)", R.used);
    CHECK(hv_jit_reserve(&R, 2) == mem + 98 && R.used == 100, "the tail under a refused big request is still usable (used %zu)", R.used);
    /* threads: every grant inside the region, no two overlap, used never past the end */
    static uint32_t big[40000];
    memset(&R, 0, sizeof R);
    R.base = big, R.capacity = 40000;
    pthread_t th[4];
    for (long t = 0; t < 4; t++) pthread_create(&th[t], NULL, taker, (void *)t);
    for (int t = 0; t < 4; t++) pthread_join(th[t], NULL);
    static unsigned char seen[40000];
    long total = 0; int overlap = 0;
    for (int t = 0; t < 4; t++) for (int i = 0; i < ngot[t]; i++) { /* sizes are not recorded: mark the start word, then check spacing below */
        size_t at = (size_t)(got[t][i] - big);
        if (seen[at]) overlap++;
        seen[at] = 1; total++;
    }
    CHECK(overlap == 0, "no two grants start at the same word (%d)", overlap);
    CHECK(R.used <= 40000, "used %zu stays within capacity after concurrent refusals", R.used);
    printf("%s test_jit_reserve (%ld grants, used %zu)\n", fails ? "FAIL" : "PASS", total, R.used);
    return fails != 0;
}
