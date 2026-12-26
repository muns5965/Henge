/* GPU-021: mapped surfaces, IMMEDIATE write-back (LAGFX_ARM64_MAPPED_WRITEBACK=1, what the device runs use): which orders of {exec submitted, IOSurface unmap (mapper op 2), object removed (0x25), pages reused, exec
 * finished} still store into the reused pages, with the release switch OFF (today's default) and ON. The task-buffer path (sync_to_guest, BOOT-005) is a different path and is NOT exercised here.
 * RESULT lines state what was observed; the test fails when that differs from the recorded behaviour. "Residual" cases are orders the switch does NOT cover. HOST HARNESS ONLY (lavapipe, fake guest). SPDX-License-Identifier: MIT */
#include "lagfx_gap_common.h"
static uint32_t g_st;
static void inflight(lagfx_protocol_t *p) { lagfx_a64_test_hook = 7; exec2(p, ++g_st, REF_M1, true, blue); CHECK(lagfx_a64_res_is_pending(p), "exec pending"); }
static void finish(lagfx_protocol_t *p) { lagfx_a64_test_hook = 0; for (int i = 0; i < 40 && lagfx_a64_res_is_pending(p); i++) lagfx_a64_res_poll(p, 50); lagfx_a64_res_test_flush(p); display_and_idle(p); }
static void unmap(lagfx_protocol_t *p) { (void)lagfx_a64_res_mapping_released(p, MAP_OK); }   /* what the glue forwards for op 2; ignored (0) with the switch off */
static void row(const char *what, bool rel, bool wrote, bool recorded, const lagfx_protocol_t *p) {
    printf("RESULT %-92s switch %s: %s (dropped=%llu in_flight=%llu overflow=%llu)%s\n", what, rel ? "ON " : "OFF", what[1] == '0' ? (wrote ? "surface updated" : "NOT updated") : wrote ? "reused pages WRITTEN" : "canary intact", (unsigned long long)p->diag2.exec.run.rel_wb_dropped, (unsigned long long)p->diag2.exec.run.rel_inflight,
           (unsigned long long)p->rel_overflow, wrote == recorded ? "" : "   <-- differs from the recorded behaviour");
    if (wrote != recorded) g_fail++;
}
static bool hit(void) { return canary_diff_bytes(PFN_SURF0) != 0; }
int main(void) {
    { int sk = gap_setup(); if (sk) return sk; }
    for (int rel = 0; rel <= 1; rel++) {
        lagfx_protocol_t *p;
        p = start("1", rel); g_st = 0; surf_fill(SENT); exec2(p, ++g_st, REF_M1, true, green); inflight(p); finish(p); row("L0 control: no unmap, the late completion writes the surface", rel, *surf_px(0, 0) == BLUE, true, p); stop(p);
        p = start("1", rel); g_st = 0; surf_fill(SENT); inflight(p); unmap(p); guest_reuses_pages(PFN_SURF0); finish(p); row("L1 submit, unmap, reuse, finish (object still listed)", rel, hit(), !rel, p); stop(p);
        p = start("1", rel); g_st = 0; surf_fill(SENT); inflight(p); unmap(p); op25(p, ++g_st, 1, REF_M1); guest_reuses_pages(PFN_SURF0); finish(p); row("L2 submit, unmap, 0x25, reuse, finish", rel, hit(), !rel, p); stop(p);
        p = start("1", rel); g_st = 0; surf_fill(SENT); inflight(p); op25(p, ++g_st, 1, REF_M1); unmap(p); guest_reuses_pages(PFN_SURF0); finish(p); row("L3 submit, 0x25, unmap, reuse, finish (0x25 first)", rel, hit(), !rel, p); stop(p);
        p = start("1", rel); g_st = 0; surf_fill(SENT); inflight(p); guest_reuses_pages(PFN_SURF0); finish(p); unmap(p); row("L4 residual: submit, reuse, finish, unmap (the unmap comes after the completion)", rel, hit(), true, p); stop(p);
        p = start("1", rel); g_st = 0; surf_fill(SENT); inflight(p); for (uint32_t i = 0; i < 64; i++) (void)lagfx_a64_res_mapping_released(p, 5000u + i); unmap(p); guest_reuses_pages(PFN_SURF0); finish(p);
        row("L5 residual: 64 other unmaps queued first (the queue holds 64), then this one", rel, hit(), true, p); stop(p);
        p = start("1", rel); g_st = 0; surf_fill(SENT); exec2(p, ++g_st, REF_M1, true, green); unmap(p); guest_reuses_pages(PFN_SURF0); exec2(p, ++g_st, REF_M1, true, blue); row("L6 finished, unmap, reuse, then a NEW exec names the object", rel, hit(), !rel, p); stop(p);
    }
    gap_teardown(); printf("%s test_lagfx_release_races\n", g_fail ? "FAILED" : "ALL PASS"); return g_fail != 0;
}
