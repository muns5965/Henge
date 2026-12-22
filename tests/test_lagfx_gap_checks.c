/* Hypothesis tests that are expected to PASS today (docs/research/gap-regression-tests.md): a pass narrows the GAP hypothesis; a failure is a defect to report.
 * Same harness as tests/test_lagfx_gap_known.c (tests/lagfx_gap_common.h).  Each case prints  RESULT <name>: PASS | DEMONSTRATED GAP ...; exit 1 if the observed behaviour
 * differs from the recorded one.
 *   P1..P3 lagfx_pay_last_after_unmap   swap mode (LAGFX_ARM64_MAPPED_WRITEBACK=swap), LAGFX_ARM64_MAPPED_RELEASE=1: the last object over a surface is released (0x25) while a GPU frame
 *          is owed and the guest already unmapped (the event is queued but NOT yet applied: no exec between): ms_pay_last must not write the guest pages
 *   P4     same with the object released while an exec is IN FLIGHT (deferred to the dead list, paid at dead_flush)
 *   V1..V3 task VA write-back: guest_download / lagfx_arm64_task_write translate the page table at WRITE time; remap + reuse of the old page: canary survives?
 * SPDX-License-Identifier: MIT */
#include "lagfx_gap_common.h"

static void mapped_swap_owed(lagfx_protocol_t *p) {   /* a frame the GPU rendered into REF_M1 and the guest has not been paid yet */
    surf_fill(SENT);
    exec2(p, 1, REF_M1, true, green);
}

int main(void) {
    { int sk = gap_setup(); if (sk) return sk; }

    /* control: swap mode without any unmap: the owed frame IS paid at release of the last object (so the later cases test something) */
    {
        lagfx_protocol_t *p = start("swap", false);
        mapped_swap_owed(p);
        CHECK(*surf_px(32, 40) == 0xababababu, "P0 set-up: owed, not yet written (deferred)");
        op25(p, 2, 1, REF_M1);
        CHECK(*surf_px(0, 0) == GREEN, "P0 control: 0x25 of the last object pays the owed frame to the guest pages (the write the later cases must NOT see after an unmap)");
        printf("RESULT P0 control: PASS: swap mode, no unmap: 0x25 pays the owed frame (ms_pay_last writes %s)\n", *surf_px(0, 0) == GREEN ? "yes" : "no");
        stop(p);
    }
    /* P1: unmap event queued, NOT applied (no exec between), then 0x25 */
    {
        lagfx_protocol_t *p = start("swap", true);
        mapped_swap_owed(p);
        CHECK(lagfx_a64_res_mapping_released(p, MAP_OK) == 1, "P1: event queued");
        guest_reuses_pages(PFN_SURF0);
        op25(p, 2, 1, REF_M1);
        const uint64_t d = canary_diff_bytes(PFN_SURF0);
        CHECK(d == 0, "P1: ms_pay_last wrote the reused pages after the unmap");
        display_and_idle(p);
        CHECK(canary_diff_bytes(PFN_SURF0) == 0, "P1: nor did a later display command");
        verdict("P1 lagfx_pay_last_after_unmap (release ON, event queued, 0x25 straight after)", d != 0, d ? "the owed frame WAS written over the reused pages" : "owed frame not paid: ms_record_down drains the release queue first; canary intact");
        stop(p);
    }
    /* P2: another exec drained the event first */
    {
        lagfx_protocol_t *p = start("swap", true);
        mapped_swap_owed(p);
        lagfx_a64_res_mapping_released(p, MAP_OK);
        guest_reuses_pages(PFN_SURF0);
        exec2(p, 2, REF_MB, true, blue);
        op25(p, 3, 1, REF_M1);
        display_and_idle(p);
        const uint64_t d = canary_diff_bytes(PFN_SURF0);
        CHECK(d == 0, "P2: wrote after drain");
        verdict("P2 lagfx_pay_last_after_unmap (release ON, event applied by an exec, then 0x25 + display)", d != 0, d ? "WRITTEN" : "canary intact");
        stop(p);
    }
    /* P3: two refs over the mapping: releasing the first, then the last */
    {
        lagfx_protocol_t *p = start("swap", true);
        mapped_swap_owed(p);
        { const uint32_t res[1][2] = { { REF_M2, 0 } }; run_exec(p, 2, REF_M2, 1, green, false, res, 1, true); }   /* a second ref over the same mapping id */
        lagfx_a64_res_mapping_released(p, MAP_OK);
        guest_reuses_pages(PFN_SURF0);
        op25(p, 3, 1, REF_M1);
        op25(p, 4, 1, REF_M2);
        display_and_idle(p);
        const uint64_t d = canary_diff_bytes(PFN_SURF0);
        CHECK(d == 0, "P3: wrote after the last of two refs was released");
        verdict("P3 lagfx_pay_last_after_unmap (two refs, last released after unmap)", d != 0, d ? "WRITTEN" : "canary intact");
        stop(p);
    }
    /* P4: in-flight: an exec is pending (test hook 7 = the fence wait times out), the unmap arrives, the object is released (deferred), the exec completes, dead_flush pays */
    {
        lagfx_protocol_t *p = start("swap", true);
        mapped_swap_owed(p);
        lagfx_a64_test_hook = 7;
        exec2(p, 2, REF_M1, true, blue);
        const bool pending = lagfx_a64_res_is_pending(p);
        lagfx_a64_res_mapping_released(p, MAP_OK);
        guest_reuses_pages(PFN_SURF0);
        op25(p, 3, 1, REF_M1);
        lagfx_a64_test_hook = 0;
        for (int i = 0; i < 40 && lagfx_a64_res_is_pending(p); i++) lagfx_a64_res_poll(p, 50);
        lagfx_a64_res_test_flush(p); display_and_idle(p);
        const uint64_t d = canary_diff_bytes(PFN_SURF0);
        CHECK(pending, "P4 set-up: the exec was pending when the release came (hook 7)");
        CHECK(d == 0, "P4: wrote after unmap via the dead list");
        verdict("P4 lagfx_pay_last_after_unmap (release ON, object released while an exec is in flight)", d != 0, d ? "WRITTEN" : "canary intact");
        stop(p);
    }

    /* ---- V: task-VA write-back translates at WRITE time ---- */
    {
        const uint32_t NEWPFN = 100, OLDPFN = DATA_PFN0 + VPN_VB;
        const uint32_t leaf_off = (LEAF_PFN << 14) + 4u * VPN_VB;
        lagfx_protocol_t *p = start("1", false);
        const uint32_t res[1][2] = { { REF_MB, 2 } };
        run_exec(p, 1, REF_MB, 2, blue, false, res, 1, true);   /* uploads REF_VB (flag 1): the mirror buffer holds the vertex floats */
        float vb[8]; memcpy(vb, g_mem + ((uint64_t)OLDPFN << 14), sizeof vb);
        lagfx_a64_obj_t *vo = lagfx_a64_res_lookup(p, 1, REF_VB);
        CHECK(vo && vo->has_pages, "V set-up: REF_VB is a task buffer with a VA mirror");
        /* V0 positive control: the guest changed the buffer's page without telling (flag 1 absent), a sync writes the mirror back to the CURRENT page of that VA */
        memset(g_mem + ((uint64_t)OLDPFN << 14), 0x55, 64);
        const uint64_t dl0 = p->a64_res ? lagfx_a64_res_stats(p)->downloads : 0;
        synchronize(p, 2, REF_VB);
        const bool wrote = memcmp(g_mem + ((uint64_t)OLDPFN << 14), vb, sizeof vb) == 0;
        CHECK(wrote && lagfx_a64_res_stats(p)->downloads == dl0 + 1, "V0 control: 0x35 synchronize wrote the mirror back through the page table (guest_download)");
        printf("RESULT V0 control: PASS: sync_to_guest/guest_download writes the VA's current page (%s, downloads +%llu)\n", wrote ? "bytes landed" : "NOT landed", (unsigned long long)(lagfx_a64_res_stats(p)->downloads - dl0));
        /* V1: the guest remaps VPN_VB to another physical page (same root, leaf entry changed), frees and reuses the old page (canary) */
        memset(g_mem + ((uint64_t)NEWPFN << 14), 0x66, 0x4000);
        put32(leaf_off, NEWPFN);
        memset(g_mem + ((uint64_t)OLDPFN << 14), 0xc7, 0x4000);   /* the freed old page now belongs to somebody else */
        const uint64_t unm0 = lagfx_a64_res_stats(p)->unmapped_pages;
        synchronize(p, 3, REF_VB);
        bool canary_ok = true; for (uint32_t i = 0; i < 0x4000; i++) if (g_mem[((uint64_t)OLDPFN << 14) + i] != 0xc7) { canary_ok = false; break; }
        const bool new_got = memcmp(g_mem + ((uint64_t)NEWPFN << 14), vb, sizeof vb) == 0;
        CHECK(canary_ok, "V1: the freed old page was written after the VA was remapped");
        verdict("V1 task_va_writeback_after_remap (0x35 sync, guest_download)", !canary_ok, canary_ok ? "old page canary intact: the page table is walked at write time" : "OLD PAGE OVERWRITTEN");
        printf("INFO V1: the NEW page of the VA %s the mirror's (older) bytes: the write follows the mapping, so the guest's current data at that VA is replaced by the host's last copy\n", new_got ? "RECEIVED" : "did not receive");
        /* V2: the VA is unmapped altogether (leaf entry 0) and the page reused */
        put32(leaf_off, 0);
        memset(g_mem + ((uint64_t)NEWPFN << 14), 0x99, 0x4000);
        synchronize(p, 4, REF_VB);
        bool still = true; for (uint32_t i = 0; i < 0x4000; i++) if (g_mem[((uint64_t)OLDPFN << 14) + i] != 0xc7 || g_mem[((uint64_t)NEWPFN << 14) + i] != 0x99) { still = false; break; }
        CHECK(still, "V2: unmapped VA: something was written");
        verdict("V2 task_va_writeback_after_unmap (leaf entry cleared)", !still, still ? "no page written (translate fails, counted unmapped_pages)" : "A PAGE WAS WRITTEN");
        printf("INFO V2: unmapped_pages counter +%llu\n", (unsigned long long)(lagfx_a64_res_stats(p)->unmapped_pages - unm0));
        /* V3: the same through a flag-4 exec (the other guest_download caller) */
        put32(leaf_off, NEWPFN);
        memset(g_mem + ((uint64_t)OLDPFN << 14), 0xc7, 0x4000); memset(g_mem + ((uint64_t)NEWPFN << 14), 0x66, 0x4000);
        const uint64_t dl3 = lagfx_a64_res_stats(p)->downloads;
        run_exec_vb(p, 5, REF_MB, 1u | 4u, blue);
        canary_ok = true; for (uint32_t i = 0; i < 0x4000; i++) if (g_mem[((uint64_t)OLDPFN << 14) + i] != 0xc7) { canary_ok = false; break; }
        CHECK(canary_ok, "V3: flag-4 exec wrote the freed page");
        const uint64_t dl3d = lagfx_a64_res_stats(p)->downloads - dl3;
        CHECK(dl3d >= 1, "V3 control: the flag-4 exec did a guest_download (the path was exercised)");
        verdict("V3 task_va_writeback_after_remap (exec flag 4)", !canary_ok, canary_ok ? "old page canary intact (guest_download ran, writing to the VA's current page)" : "OLD PAGE OVERWRITTEN");
        stop(p);
    }
    gap_teardown();
    printf("%s test_lagfx_gap_checks: gaps demonstrated %d\n", g_fail ? "FAILED" : "DONE", g_gaps);
    return g_fail != 0 || g_gaps != 0;
}
