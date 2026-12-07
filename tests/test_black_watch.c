/* host/black_watch.h: black surface vs frame-update stall, transient vs lasting, bounded events. Pure policy; the S26 case (black + few pixels, then a normal picture) is replayed. */
#include "../host/black_watch.h"
#include <stdio.h>
static int fails;
#define CHECK(c, m) do { if (c) printf("PASS %s\n", m); else { fails++; printf("FAIL %s\n", m); } } while (0)
static int drive(HvBlackWatch *b, uint64_t from, uint64_t to, uint64_t step, uint64_t hash, uint32_t ppm, int *first_ev) {
    int n = 0; for (uint64_t t = from; t <= to; t += step) { int e = hv_bw_look(b, t, hash, ppm); if (e) { n++; if (first_ev && !*first_ev) *first_ev = e; } } return n;
}
int main(void) {
    HvBlackWatch b; int ev;
    /* 1. a transition: black (76 px of ~2 M = 36 ppm) for 2 s, then content: NO event at all */
    hv_bw_init(&b); ev = 0;
    CHECK(drive(&b, 0, 2000, 500, 111, 36, &ev) == 0 && drive(&b, 2500, 9000, 500, 222, 400000, &ev) == 0 && b.state == HV_BW_OK && b.black_runs == 0, "2 s black transition is not an event");
    /* 2. a lasting black: begins after 4 s, ends with its length */
    hv_bw_init(&b); ev = 0;
    int n = drive(&b, 0, 10000, 500, 333, 10, &ev);
    CHECK(n == 1 && ev == HV_BW_EV_BLACK_BEGIN && b.state == HV_BW_BLACK && b.black_runs == 1, "10 s black: exactly one BLACK_BEGIN");
    ev = hv_bw_look(&b, 12000, 444, 500000);
    CHECK(ev == HV_BW_EV_BLACK_END && b.ev_len == 12000 && b.ev_start == 0 && b.longest_black_ms == 12000 && b.state == HV_BW_OK, "content returns: BLACK_END with the length of the black run");
    /* 3. stall: a non-black picture that never changes */
    hv_bw_init(&b); ev = 0;
    n = drive(&b, 0, 20000, 500, 555, 300000, &ev);
    CHECK(n == 1 && ev == HV_BW_EV_STALL_BEGIN && b.state == HV_BW_STALL && b.black_runs == 0 && b.ev_start == 0, "unchanged non-black picture: STALL, not BLACK");
    ev = hv_bw_look(&b, 21000, 556, 300000);
    CHECK(ev == HV_BW_EV_STALL_END && b.ev_len == 21000 && b.longest_stall_ms == 21000, "picture changes: STALL_END");
    /* 4. black stays black: an unchanged all-black picture is BLACK, never STALL */
    hv_bw_init(&b); ev = 0; drive(&b, 0, 30000, 500, 777, 0, &ev);
    CHECK(ev == HV_BW_EV_BLACK_BEGIN && b.stall_runs == 0 && b.black_runs == 1, "unchanged all-black picture is a black surface, not a stall");
    /* 5. content that keeps changing never triggers anything */
    hv_bw_init(&b); n = 0; for (uint64_t t = 0, h = 1; t <= 60000; t += 500, h++) n += hv_bw_look(&b, t, h, 300000) != 0;
    CHECK(n == 0, "a changing picture produces no event");
    /* 6. bounded: many black/content cycles, events counted past the cap but may_log turns false */
    hv_bw_init(&b); uint64_t t = 0; int logged = 0;
    for (int c = 0; c < 100; c++) { for (int k = 0; k < 20; k++, t += 500) { int e = hv_bw_look(&b, t, 9, 0); if (e && hv_bw_may_log(&b)) logged++; } int e = hv_bw_look(&b, t, 10 + c, 500000); t += 500; if (e && hv_bw_may_log(&b)) logged++; }
    CHECK(b.black_runs == 100 && logged <= (int)HV_BW_MAX_EVENTS && !hv_bw_may_log(&b), "100 black runs: all counted, only HV_BW_MAX_EVENTS lines allowed");
    /* 7. ends while black: finish() closes the open run into the counters */
    hv_bw_init(&b); drive(&b, 0, 9000, 500, 1, 0, 0); hv_bw_finish(&b, 10000);
    CHECK(b.longest_black_ms == 10000 && b.total_black_ms == 10000, "run still black at the end is counted");
    printf(fails ? "%d FAILED\n" : "ALL PASS\n", fails); return fails ? 1 : 0;
}
