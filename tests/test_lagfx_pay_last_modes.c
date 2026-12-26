/* GPU-020 / GPU-021: are the delayed write-backs X3 / X4 (tests/test_lagfx_gap_known.c, both shown with LAGFX_ARM64_MAPPED_WRITEBACK=swap) reachable in the IMMEDIATE mode (=1) the device runs used?
 * Same shapes in both modes, release switch OFF and ON. Prints RESULT lines and fails when the observed behaviour differs from the recorded one. HOST HARNESS ONLY (lavapipe, fake guest). SPDX-License-Identifier: MIT */
#include "lagfx_gap_common.h"
static uint64_t shape(const char *mode, bool rel, bool in_flight, uint64_t *retry) {
    lagfx_protocol_t *p = start(mode, rel);
    surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
    if (in_flight) { lagfx_a64_test_hook = 7; exec2(p, 2, REF_M1, true, blue); CHECK(lagfx_a64_res_is_pending(p), "exec pending"); }
    if (rel) lagfx_a64_res_mapping_released(p, MAP_OK);
    guest_reuses_pages(PFN_SURF0);
    op25(p, 3, 1, REF_M1);
    lagfx_a64_test_hook = 0;
    for (int i = 0; i < 40 && lagfx_a64_res_is_pending(p); i++) lagfx_a64_res_poll(p, 50);
    lagfx_a64_res_test_flush(p); display_and_idle(p);
    *retry = p->diag2.exec.run.wb_retry_owed;
    const uint64_t d = canary_diff_bytes(PFN_SURF0); stop(p); return d;
}
int main(void) {
    { int sk = gap_setup(); if (sk) return sk; }
    static const struct { const char *mode; bool rel, fl, wr; const char *what; } c[] = {
        { "swap", false, false, true,  "X3 shape, deferred mode, release switch OFF" }, { "1", false, false, false, "X3 shape, IMMEDIATE mode, release switch OFF" },
        { "swap", true,  false, false, "X3 shape, deferred mode, release switch ON" },  { "1", true,  false, false, "X3 shape, IMMEDIATE mode, release switch ON" },
        { "swap", false, true,  true,  "X4 shape, deferred mode, release switch OFF" }, { "1", false, true,  true,  "X4 shape, IMMEDIATE mode, release switch OFF (the late completion of the exec itself writes, not ms_pay_last)" },
        { "swap", true,  true,  false, "X4 shape, deferred mode, release switch ON" },  { "1", true,  true,  false, "X4 shape, IMMEDIATE mode, release switch ON" } };
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        uint64_t rt = 0, d = shape(c[i].mode, c[i].rel, c[i].fl, &rt); const bool w = d != 0;
        printf("RESULT %s: %s (%llu canary bytes changed, retries owed %llu)%s\n", c[i].what, w ? "reused pages WRITTEN" : "canary intact", (unsigned long long)d, (unsigned long long)rt, w == c[i].wr ? "" : "  <-- differs from the recorded behaviour");
        if (w != c[i].wr) g_fail++;
    }
    gap_teardown(); printf("%s test_lagfx_pay_last_modes\n", g_fail ? "FAILED" : "ALL PASS"); return g_fail != 0;
}
