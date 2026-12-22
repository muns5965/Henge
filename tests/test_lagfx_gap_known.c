/* KNOWN-GAP regression tests (docs/research/gap-regression-tests.md).  NOT in the default test lists: run by tools/lagfx-gap-tests.sh.
 * Library harness (lagfx tests/arm64-mapped-unit.c: fake guest RAM, fake mapper table, lavapipe), ARM64 protocol mode, driven through the real command dispatcher
 * (channel_compute_dispatcher_drain), exactly like tests/test_lagfx_mapped_release.c.  Each case prints  RESULT <name>: DEMONSTRATED GAP | PASS ...
 * The process exits 0 when the OBSERVED behaviour equals the one recorded here (so a fix in the library turns a DEMONSTRATED line into "FIXED: update the test" and exit 1,
 * on purpose).  GAP_STRICT=1: exit 1 while any gap is demonstrated (the shape of a future regression gate).
 *   X1 lagfx_0x28_arm64_forget            ARM64 0x28 {task, tag, size, ref}: the original removes args[3]; is the mirror object forgotten?  (control: 0x25 forgets it)
 *   X2 lagfx_0x25_forgets_render_objects  after 0x25 of a pipeline ref: render object table node, rebuild on next use, gpuResourceID (state_ids) handle
 * SPDX-License-Identifier: MIT */
#include "lagfx_gap_common.h"

int main(void) {
    { int sk = gap_setup(); if (sk) return sk; }
    const bool strict = getenv("GAP_STRICT") && getenv("GAP_STRICT")[0] == '1';

    /* ---- X1: 0x28 in ARM64 mode ---- */
    {
        lagfx_protocol_t *p = start("1", false);
        exec2(p, 1, REF_M1, true, green);
        CHECK(lagfx_a64_res_lookup(p, 1, REF_M1) != NULL, "X1 set-up: the mirror object over REF_M1 exists");
        CHECK(lagfx_resource_lookup(&p->resources, 1, 0) == NULL, "X1 set-up: x86 registry has no entry for surface id 1");
        uint32_t ndone = 0; (void)ndone;
        /* control: 0x25 {task, ref} forgets the mirror (the harness drives the dispatcher correctly) */
        exec2(p, 2, REF_MB, true, blue);
        CHECK(lagfx_a64_res_lookup(p, 1, REF_MB) != NULL, "X1 control set-up");
        op25(p, 3, 1, REF_MB);
        CHECK(lagfx_a64_res_lookup(p, 1, REF_MB) == NULL, "X1 control: 0x25 forgets the mirror object (the dispatcher path is live)");
        lagfx_a64_obj_t *before = lagfx_a64_res_lookup(p, 1, REF_M1);
        const uint64_t created0 = CNT(p).mapped_created;
        op28(p, 4, 1, 0x39, 0x38, REF_M1);   /* {task 1, tag, size, ref REF_M1}: the original removes args[3] */
        lagfx_a64_obj_t *after = lagfx_a64_res_lookup(p, 1, REF_M1);
        const bool forgotten = after == NULL;
        const bool bogus = lagfx_resource_lookup(&p->resources, 1, 0) != NULL;   /* the x86 handler read payload+0 (= the task id) as a surface id */
        exec2(p, 5, REF_M1, true, blue);   /* the guest lists the ref again with an unchanged table entry */
        lagfx_a64_obj_t *again = lagfx_a64_res_lookup(p, 1, REF_M1);
        const bool same_obj = !forgotten && again == before && CNT(p).mapped_created == created0;
        char d[400];
        snprintf(d, sizeof d, "ARM64 0x28{task=1,tag,size,ref=REF_M1}: mirror object %s; x86 registry got a bogus tracker for surface id 1 (task id read as surface id): %s; relisting the ref %s",
                 forgotten ? "FORGOTTEN" : "NOT forgotten (still the same object)", bogus ? "yes" : "no", same_obj ? "reused the old object (unchanged entry, no rebuild)" : "built a new object");
        verdict("X1 lagfx_0x28_arm64_forget", !forgotten, d);
        stop(p);
    }
    /* ---- X2: 0x25 and the render object table / state ids ---- */
    {
        lagfx_protocol_t *p = start("1", false);
        exec2(p, 1, REF_M1, true, green);
        lagfx_a64_task_census_t c0, c1;
        CHECK(lagfx_a64_exec_task_census(p, 1, &c0) && c0.render >= 1 && c0.mirror >= 1, "X2 set-up: the task holds a render object (the pipeline) and mirror objects");
        const unsigned resolves0 = g_resolver_calls;
        CHECK(resolves0 >= 1, "X2 set-up: the pipeline was resolved once");
        const lagfx_task_entry_t *t = lagfx_protocol_find_task(p, 1);
        const uint64_t sid = (1ull << 56) | (1ull << 32) | REF_PIPE;   /* lagfx_info_state_id: kind << 56 | task << 32 | ref (kind 1 = render pipeline state) */
        CHECK(lagfx_state_ids_issue(p, t, 1, REF_PIPE, sid), "X2 set-up: a gpuResourceID handle was issued for the pipeline ref");
        CHECK(lagfx_state_ids_resolve(p, sid, 1, NULL, NULL, NULL) == LAGFX_SID_OK, "X2 set-up: the handle resolves");
        /* the mirror object part is the covered one: 0x25 of a mirror ref forgets it */
        op25(p, 2, 1, REF_M1);
        CHECK(lagfx_a64_res_lookup(p, 1, REF_M1) == NULL, "X2 control: 0x25 forgot the mirror object");
        /* now release the PIPELINE ref (type 7) */
        op25(p, 3, 1, REF_PIPE);
        CHECK(lagfx_a64_exec_task_census(p, 1, &c1), "X2 census");
        const bool node_kept = c1.render == c0.render;
        const bool sid_ok = lagfx_state_ids_resolve(p, sid, 1, NULL, NULL, NULL) == LAGFX_SID_OK;
        exec2(p, 4, REF_M1, true, blue);   /* the next exec names the pipeline ref again, entry unchanged */
        const bool rebuilt = g_resolver_calls > resolves0;
        char d[360];
        snprintf(d, sizeof d, "after 0x25{1,REF_PIPE}: render object table node %s (render %u -> %u); next use %s (resolver calls %u -> %u)",
                 node_kept ? "STILL HELD" : "removed", c0.render, c1.render, rebuilt ? "rebuilt the object" : "reused the old object, no rebuild", resolves0, g_resolver_calls);
        verdict("X2a lagfx_0x25_forgets_render_objects (render object table)", node_kept && !rebuilt, d);
        snprintf(d, sizeof d, "gpuResourceID handle issued before the release %s after 0x25 (state_ids resolve)", sid_ok ? "STILL RESOLVES (LAGFX_SID_OK)" : "is rejected");
        verdict("X2b lagfx_0x25_forgets_render_objects (state_ids)", sid_ok, d);
        {   /* detector control: a CHANGED entry (same payload bytes at another address) does rebuild, so the resolver counter is sensitive */
            uint8_t pl[16] = {0}; uint32_t ptag = 0xe; memcpy(pl, &ptag, 4);
            va_write(VA_PAY + 0x340, pl, 16); entry(REF_PIPE, 7, 16, VA_PAY + 0x340);
            const unsigned before = g_resolver_calls;
            exec2(p, 5, REF_M1, true, green);
            CHECK(g_resolver_calls > before, "X2 control: a changed object-table entry rebuilds the pipeline (resolver called)");
        }
        printf("NOTE X2c compute kernel cache: see tests/test_lagfx_gap_known_compute.c (needs the compute fixture and its own harness)\n");
        stop(p);
    }
    /* ---- X3 / X4: ms_pay_last after an unmap the library is NOT told about (switch off = today's default, or the glue without the API) ---- */
    {
        lagfx_protocol_t *p = start("swap", false);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);   /* owed */
        guest_reuses_pages(PFN_SURF0);                       /* the guest unmapped + reused; nothing reached the library */
        op25(p, 2, 1, REF_M1);
        const uint64_t d = canary_diff_bytes(PFN_SURF0);
        verdict("X3 lagfx_pay_last_after_unmap (release OFF)", d != 0, d ? "ms_pay_last wrote the owed frame over the reused pages at 0x25 (the library has no unmap knowledge: GAP-1 consequence)" : "canary intact");
        stop(p);
    }
    {
        lagfx_protocol_t *p = start("swap", false);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        lagfx_a64_test_hook = 7;
        exec2(p, 2, REF_M1, true, blue);
        CHECK(lagfx_a64_res_is_pending(p), "X4 set-up: exec pending");
        guest_reuses_pages(PFN_SURF0);
        op25(p, 3, 1, REF_M1);
        lagfx_a64_test_hook = 0;
        for (int i = 0; i < 40 && lagfx_a64_res_is_pending(p); i++) lagfx_a64_res_poll(p, 50);
        lagfx_a64_res_test_flush(p); display_and_idle(p);
        const uint64_t d = canary_diff_bytes(PFN_SURF0);
        verdict("X4 lagfx_pay_last_after_unmap (release OFF, object released while an exec is in flight)", d != 0, d ? "the deferred release (dead list, dead_flush -> ms_pay_last) wrote over the reused pages" : "canary intact");
        stop(p);
    }
    gap_teardown();
    printf("%s test_lagfx_gap_known: gaps demonstrated %d\n", g_fail ? "FAILED" : "DONE", g_gaps);
    return g_fail ? 1 : (strict && g_gaps) ? 1 : 0;
}
