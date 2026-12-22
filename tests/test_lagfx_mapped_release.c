/* LAGFX_ARM64_MAPPED_RELEASE (mapper op 2 reaches the library) on the library's own harness (tests/arm64-mapped-unit.c: fake guest RAM, fake mapper table, lavapipe), IMMEDIATE write-back
 * (LAGFX_ARM64_MAPPED_WRITEBACK=1) as in the failing runs. docs/research/mapped-release-switch.md. Prints RESULT lines; fails when the OBSERVED behaviour differs from the stated one.
 *   O  switch OFF: the event is ignored (returns 0) and C2b / C3b of tests/test_lagfx_immediate_wb_reuse.c still overwrite the reused pages (the old behaviour, kept as a demonstration)
 *   R1 switch ON, C2b shape: unmap, pages reused, the object is still listed: no write; other surfaces still written back
 *   R2 switch ON, C3b shape: unmap, 0x25 release, pages reused, an exec names the ref again (object re-created from the table): no write (tombstone), generation kept
 *   R3 switch ON, IN-FLIGHT: the unmap arrives after the exec was recorded and submitted, before it finished (test hook 20): the late completion is DROPPED (rel_wb_dropped), never written
 *   R4 switch ON, the mapping id REUSED for a new surface (page list changed, same size / format): nothing to the old pages; first exec after the change dropped, the next writes the NEW pages (generation + 1)
 *   R5 switch ON, a proper re-registration afterwards: normal write-back continues
 *   D  write-shadow ledger on the real library contexts (lagfx_a64_res_write_context): switch OFF + write after the unmap = flagged write_after_release (mapping, generation, ref, in-flight or late); a normal run and a switch-ON run report zero
 *   R6 switch ON, =swap mode: an owed (deferred) write-back is discarded by the unmap and not paid at the display command
 *   W  write tags (lagfx_arm64_write_tag): a task-VA download after the surface was released is flagged writer=task_write (exec finish) / sync_to_guest (synchronize), with task, ref, kind, page; a mapped write-back after the
 *      release is flagged writer=mapped_wb; stamps / ring pointers are counted under their own writers; with the tag switch off every writer is "untagged" (and mapped_wb through its context)
 * SPDX-License-Identifier: MIT */
#include "pvg_wshadow.h"
#include "common/write_tag.h"
#define main mapped_unit_main
#include "arm64-mapped-unit.c"
#undef main

extern int lagfx_a64_test_hook;
static int g_fail;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, m); g_fail++; } } while (0)
#define SURF_PAGES 4u
#define CANARY_BYTE(i) ((uint8_t)(0xc0u ^ ((i) * 37u)))
static const double green[4] = { 0, 1, 0, 1 }, blue[4] = { 0, 0, 1, 1 };

static lagfx_protocol_t *start(const char *wb, bool release_on) {
    setenv("LAGFX_ARM64_EXEC", "1", 1);
    setenv("LAGFX_ARM64_MAPPED_WRITEBACK", wb, 1);
    if (release_on) setenv("LAGFX_ARM64_MAPPED_RELEASE", "1", 1); else unsetenv("LAGFX_ARM64_MAPPED_RELEASE");
    lagfx_protocol_t *p = mk();
    def_task(p, 1);
    build_objects(); surf_lists();
    lagfx_a64_exec_set_pipeline_resolver(p, resolver, NULL);
    return p;
}
static void stop(lagfx_protocol_t *p) {
    lagfx_arm64_cq_shutdown(p, 0); lagfx_a64_exec_free(p); free(p);
    unsetenv("LAGFX_ARM64_MAPPED_WRITEBACK"); unsetenv("LAGFX_ARM64_MAPPED_RELEASE");
    g_remap_list = 0; lagfx_a64_test_hook = 0;
}
static uint8_t g_canary[SURF_PAGES << 14];
static void guest_reuses_pages(uint32_t pfn0) {
    for (uint32_t i = 0; i < sizeof g_canary; i++) g_canary[i] = CANARY_BYTE(i);
    memcpy(g_mem + ((uint64_t)pfn0 << 14), g_canary, sizeof g_canary);
}
static uint64_t canary_diff_bytes(uint32_t pfn0) { uint64_t n = 0; const uint8_t *g = g_mem + ((uint64_t)pfn0 << 14); for (uint32_t i = 0; i < sizeof g_canary; i++) n += g[i] != g_canary[i]; return n; }
static void exec2(lagfx_protocol_t *p, uint32_t stamp, uint32_t ref, bool clear, const double c[4]) {
    const uint32_t res[1][2] = { { ref, 2 } };
    run_exec(p, stamp, ref, clear ? 2 : 1, c, false, res, 1, true);
}
static void elsewhere(lagfx_protocol_t *p, uint32_t stamp) {
    exec2(p, stamp, REF_MB, true, blue);
    lagfx_a64_res_display_swap(p); lagfx_a64_res_present_idle(p);
    if (lagfx_a64_res_is_pending(p)) lagfx_a64_res_poll(p, 50);
}
static void guest_remaps_to_list_b(void) {   /* the descriptor of MAP_OK now names page list B (other pages): a new surface under the same id */
    for (uint32_t i = 0; i < SURF_PAGES; i++) ((uint32_t *)(g_mem + ((uint64_t)PFN_LISTB << 14)))[i] = ((PFN_SURFB + i) << 2) | 1u;
    g_remap_list = (uint64_t)PFN_LISTB << 14;
}

/* the ledger as the glue (devices/pvg_lagfx.c cb_write_memory) feeds it: the harness's shell write_memory is wrapped, the library's thread-local context is read exactly as the glue does */
static HvWShadow *g_ws; static bool (*g_wr_orig)(void *, uint64_t, uint64_t, const void *); static uint64_t g_tns;
static bool wr_ws(void *o, uint64_t gpa, uint64_t len, const void *src) {
    lagfx_a64_write_ctx_t lc; HvWsCtx c;
    bool have = lagfx_a64_res_write_context(&lc);
    if (have) c.mapping = lc.mapping, c.mgen = lc.mgen, c.task = lc.task, c.ref = lc.ref, c.ev = lc.ev, c.wgen = lc.wgen, c.gen = lc.gen, c.execs = lc.execs;
    lagfx_wtag_t lt; HvWsTag tg; const int tagged = lagfx_wtag_get(&lt);   /* the library's write tag, read exactly as the glue does (lagfx_arm64_write_tag) */
    if (tagged) tg.writer = lt.writer, tg.task = lt.task, tg.ref = lt.ref, tg.kind = lt.kind, tg.obj = lt.obj, tg.length = lt.length, tg.off = lt.off;
    if (g_ws) hv_ws_write2(g_ws, ++g_tns * 1000000ull, gpa, len, have ? &c : NULL, tagged ? &tg : NULL);
    return g_wr_orig(o, gpa, len, src);
}
static void henge_sees_op2(lagfx_protocol_t *p) {   /* what pvg_lite.c / the glue do at mapper op 2: the pages of the mapping go to the ledger (always), the library gets the event only with the switch on */
    uint64_t pg[SURF_PAGES]; for (uint32_t i = 0; i < SURF_PAGES; i++) pg[i] = (uint64_t)(PFN_SURF0 + i) << 14;
    hv_ws_release(g_ws, ++g_tns * 1000000ull, MAP_OK, lagfx_a64_res_down_gen(p), pg, SURF_PAGES);
    (void)lagfx_a64_res_mapping_released(p, MAP_OK);
}

int main(void) {
    g_mem = calloc(1, MEM_SIZE);
    setenv("LAGFX_PRESENT_IDLE", "0", 1);
    g_dev = make_device();
    assert(g_dev);
    if (!g_dev->vk || !g_dev->vk->initialized) { puts("SKIP: no Vulkan device"); lagfx_device_free(g_dev); free(g_mem); return 77; }

    /* ---- O: switch OFF ---- */
    {
        lagfx_protocol_t *p = start("1", false);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        CHECK(*surf_px(32, 40) == GREEN, "setup: first frame written");
        CHECK(lagfx_a64_res_mapping_released(p, MAP_OK) == 0, "switch off: the event is ignored (returns 0)");
        CHECK(p->rel_in == 0 && p->rel_n == 0 && !atomic_load(&p->rel_pending), "switch off: nothing queued");
        guest_reuses_pages(PFN_SURF0);
        exec2(p, 2, REF_M1, true, blue);
        CHECK(canary_diff_bytes(PFN_SURF0) > 0, "switch off: C2b still overwrites the reused pages (old behaviour kept)");
        CHECK(CNT(p).rel_applied == 0 && CNT(p).rel_wb_dropped == 0 && CNT(p).rel_recorded_skipped == 0, "switch off: no release counter moved");
        lagfx_a64_res_forget(p, 1, REF_M1); lagfx_a64_res_test_flush(p);
        guest_reuses_pages(PFN_SURF0);
        exec2(p, 3, REF_M1, true, blue);
        CHECK(canary_diff_bytes(PFN_SURF0) > 0, "switch off: C3b still re-creates the object and overwrites");
        printf("RESULT O: switch OFF = old behaviour: release ignored, C2b and C3b overwrite the reused pages (%llu bytes)\n", (unsigned long long)canary_diff_bytes(PFN_SURF0));
        stop(p);
    }
    /* ---- R1 ---- */
    {
        lagfx_protocol_t *p = start("1", true);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        CHECK(lagfx_a64_res_mapping_released(p, MAP_OK) == 1, "switch on: the event is queued");
        guest_reuses_pages(PFN_SURF0);
        const uint64_t wb0 = CNT(p).mapped_written_back;
        exec2(p, 2, REF_M1, true, blue);
        CHECK(canary_diff_bytes(PFN_SURF0) == 0, "R1: an exec still listing the unmapped surface does NOT write the reused pages");
        CHECK(CNT(p).mapped_written_back == wb0, "R1: no write-back counted");
        CHECK(CNT(p).rel_applied == 1 && CNT(p).rel_recorded_skipped >= 1, "R1: surface marked released, copy not even recorded");
        elsewhere(p, 3);
        CHECK(CNT(p).mapped_written_back > wb0, "R1: other surfaces keep being written back");
        CHECK(canary_diff_bytes(PFN_SURF0) == 0, "R1: still intact after other activity");
        printf("RESULT R1: REFUTED overwrite of reused pages after the unmap (switch ON): canary intact, rel_applied=%llu recorded_skipped=%llu\n", (unsigned long long)CNT(p).rel_applied, (unsigned long long)CNT(p).rel_recorded_skipped);
        stop(p);
    }
    /* ---- R2 ---- */
    {
        lagfx_protocol_t *p = start("1", true);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        lagfx_a64_res_mapping_released(p, MAP_OK);
        exec2(p, 2, REF_MB, true, blue);   /* any exec drains the event */
        lagfx_a64_res_forget(p, 1, REF_M1); lagfx_a64_res_test_flush(p);
        guest_reuses_pages(PFN_SURF0);
        exec2(p, 3, REF_M1, true, blue);   /* the guest object-table entry still reads: the object is re-created over the same descriptor */
        CHECK(lagfx_a64_res_lookup(p, 1, REF_M1) != NULL, "R2: the ref was re-created from the table entry");
        CHECK(canary_diff_bytes(PFN_SURF0) == 0, "R2: release + 0x25 + re-named ref: reused pages untouched (tombstone of the mapping)");
        printf("RESULT R2: REFUTED overwrite after unmap + 0x25 + re-created ref (switch ON); C3b shape\n");
        stop(p);
    }
    /* ---- R3: in flight ---- */
    {
        lagfx_protocol_t *p = start("1", true);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        guest_reuses_pages(PFN_SURF0);   /* the guest already reuses the pages while the exec below is in flight */
        const uint64_t dr0 = CNT(p).rel_wb_dropped, wb0 = CNT(p).mapped_written_back;
        lagfx_a64_test_hook = 20;
        exec2(p, 2, REF_M1, true, blue);
        CHECK(lagfx_a64_test_hook == 0, "R3: the hook fired (unmap arrived between submit and completion)");
        CHECK(canary_diff_bytes(PFN_SURF0) == 0, "R3: the late completion did not write the freed pages");
        CHECK(CNT(p).rel_wb_dropped == dr0 + 1 && CNT(p).rel_inflight >= 1 && CNT(p).mapped_written_back == wb0, "R3: dropped and counted (rel_wb_dropped +1, rel_inflight), not counted as written back");
        printf("RESULT R3: in-flight exec across the unmap: late completion write DROPPED (rel_wb_dropped=%llu rel_inflight=%llu)\n", (unsigned long long)CNT(p).rel_wb_dropped, (unsigned long long)CNT(p).rel_inflight);
        stop(p);
    }
    /* ---- R4 / R5: id reused for a new surface; proper re-registration ---- */
    {
        lagfx_protocol_t *p = start("1", true);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        lagfx_a64_res_mapping_released(p, MAP_OK);
        guest_reuses_pages(PFN_SURF0);
        guest_remaps_to_list_b();
        memset(g_mem + ((uint64_t)PFN_SURFB << 14), 0x77, SURF_PAGES << 14);
        exec2(p, 2, REF_M1, true, blue);   /* detects the changed descriptor: re-registered, this write dropped */
        CHECK(canary_diff_bytes(PFN_SURF0) == 0, "R4: nothing written to the OLD pages");
        CHECK(CNT(p).rel_rereg == 1, "R4: re-registration (descriptor changed) noticed, generation + 1");
        CHECK(g_mem[((uint64_t)PFN_SURFB << 14) + SFIRST] == 0x77, "R4: the first exec after the change does not write the new pages either (like a remap)");
        exec2(p, 3, REF_M1, true, blue);   /* pulled from the new pages, then written there */
        exec2(p, 4, REF_M1, true, green);
        CHECK(canary_diff_bytes(PFN_SURF0) == 0, "R4: old pages still intact");
        const uint32_t *nw = (const uint32_t *)(g_mem + ((uint64_t)PFN_SURFB << 14) + SFIRST);
        CHECK(nw[0] == GREEN || nw[0] == 0xff0000ffu, "R5: after the re-registration the normal write-back reaches the NEW pages");
        const uint64_t wb0 = CNT(p).mapped_written_back;
        exec2(p, 5, REF_M1, true, blue);
        CHECK(CNT(p).mapped_written_back == wb0 + 1, "R5: and continues (one write-back per exec again)");
        printf("RESULT R4/R5: id reused for a new surface: old pages untouched, new pages written from the 2nd exec on (generation + 1), normal write-back continues\n");
        stop(p);
    }
    /* ---- R6: deferred (=swap) owed write-back discarded ---- */
    {
        lagfx_protocol_t *p = start("swap", true);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);   /* owed, not paid until a display command */
        lagfx_a64_res_mapping_released(p, MAP_OK);
        guest_reuses_pages(PFN_SURF0);
        exec2(p, 2, REF_MB, true, blue);   /* drains the event */
        lagfx_a64_res_display_swap(p); lagfx_a64_res_present_idle(p);
        if (lagfx_a64_res_is_pending(p)) lagfx_a64_res_poll(p, 50);
        CHECK(canary_diff_bytes(PFN_SURF0) == 0, "R6: the owed frame is not paid to the unmapped surface");
        CHECK(CNT(p).rel_applied == 1, "R6: marked released");
        printf("RESULT R6: =swap mode: owed write-back discarded by the unmap, not paid at the display command\n");
        stop(p);
    }
    /* ---- D: ledger ---- */
    g_wr_orig = g_dev->desc.shell.write_memory; g_dev->desc.shell.write_memory = wr_ws;
    {   /* D1 normal run: zero */
        g_ws = hv_ws_new(0); lagfx_protocol_t *p = start("1", false);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green); exec2(p, 2, REF_M1, true, blue); elsewhere(p, 3);
        CHECK(g_ws->ctx_writes > 0 && g_ws->ring_n >= 3, "D1: the library's context reaches the ledger (one entry per write-back)");
        CHECK(g_ws->war_chunks == 0 && g_ws->nviol == 0, "D1: a normal run reports zero write_after_release");
        CHECK(g_ws->ring[0].map == MAP_OK && g_ws->ring[0].mgen == 1 && g_ws->ring[0].ref == REF_M1 && g_ws->ring[0].task == 1, "D1: entry carries mapping, generation, ref, task");
        printf("RESULT D1: normal run: ledger entries=%llu write_after_release=%llu\n", (unsigned long long)g_ws->ring_n, (unsigned long long)g_ws->war_chunks);
        stop(p); hv_ws_free(g_ws);
    }
    {   /* D2 switch OFF: the ledger sees the unmap, the library does not: the write after it is flagged */
        g_ws = hv_ws_new(0); lagfx_protocol_t *p = start("1", false);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        henge_sees_op2(p); guest_reuses_pages(PFN_SURF0);
        exec2(p, 2, REF_M1, true, blue);
        CHECK(canary_diff_bytes(PFN_SURF0) > 0, "D2: (switch off) the pages are overwritten");
        CHECK(g_ws->war_chunks > 0 && g_ws->war_groups == 1 && g_ws->nviol == 1 && g_ws->viol[0].map == MAP_OK && g_ws->viol[0].ref == REF_M1 && g_ws->war_late > 0 && g_ws->war_inflight == 0, "D2: flagged write_after_release, no re-registration, a later exec (not in flight)");
        char b[8192]; hv_ws_report(g_ws, 99e6, b, sizeof b, 0);
        CHECK(strstr(b, "g7-wshadow-violation: n=1") != NULL, "D2: the report names it");
        printf("RESULT D2: switch OFF: ledger flagged write_after_release chunks=%llu bytes=%llu\n", (unsigned long long)g_ws->war_chunks, (unsigned long long)g_ws->war_bytes);
        stop(p); hv_ws_free(g_ws);
    }
    {   /* D3 switch ON: nothing is written, the ledger reports zero */
        g_ws = hv_ws_new(0); lagfx_protocol_t *p = start("1", true);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        henge_sees_op2(p); guest_reuses_pages(PFN_SURF0);
        exec2(p, 2, REF_M1, true, blue);
        CHECK(canary_diff_bytes(PFN_SURF0) == 0 && g_ws->war_chunks == 0, "D3: switch on: no write, ledger zero");
        stop(p); hv_ws_free(g_ws);
    }
    {   /* D4 switch ON, in flight: dropped by the library, ledger zero */
        g_ws = hv_ws_new(0); lagfx_protocol_t *p = start("1", true);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        uint64_t pg[SURF_PAGES]; for (uint32_t i = 0; i < SURF_PAGES; i++) pg[i] = (uint64_t)(PFN_SURF0 + i) << 14;
        hv_ws_release(g_ws, 5000000, MAP_OK, lagfx_a64_res_down_gen(p), pg, SURF_PAGES);
        guest_reuses_pages(PFN_SURF0); lagfx_a64_test_hook = 20;
        exec2(p, 2, REF_M1, true, blue);
        CHECK(canary_diff_bytes(PFN_SURF0) == 0 && g_ws->war_chunks == 0, "D4: in flight, switch on: library drops it, ledger zero");
        stop(p); hv_ws_free(g_ws);
    }
    /* ---- W: writer tags ---- */
    lagfx_wtag_on = 1;   /* what lagfx_arm64_write_tag_enable(1) does */
    {   /* W1 mapped write-back after the unmap (switch off): writer = mapped_wb with the mapping as object */
        g_ws = hv_ws_new(0); lagfx_protocol_t *p = start("1", false);
        surf_fill(SENT); exec2(p, 1, REF_M1, true, green);
        henge_sees_op2(p); guest_reuses_pages(PFN_SURF0);
        exec2(p, 2, REF_M1, true, blue);
        CHECK(g_ws->nviol == 1 && g_ws->viol[0].writer == HV_WR_MAPPED_WB && g_ws->viol[0].tag.kind == LAGFX_WK_MAPPED && g_ws->viol[0].tag.obj == MAP_OK && g_ws->viol[0].tag.ref == REF_M1 && g_ws->viol[0].tag.task == 1 && g_ws->viol[0].ctx == 1, "W1: mapped write-back after release: writer=mapped_wb, mapping, task, ref");
        CHECK(g_ws->war_wr[HV_WR_MAPPED_WB] == g_ws->war_chunks && g_ws->war_chunks > 0, "W1: every violation counted under mapped_wb");
        CHECK(g_ws->wr_n[HV_WR_STAMP] > 0, "W1: stamp cells are counted under their own writer");
        char b[8192]; hv_ws_report(g_ws, 99e6, b, sizeof b, 0);
        CHECK(strstr(b, "writer=mapped_wb w_task=1 w_ref=10 w_kind=mapped w_obj=0x") != NULL, "W1: the violation line names the writer");
        printf("RESULT W1: mapped write-back after unmap: writer=mapped_wb; writes_by_writer: stamp=%llu ring=%llu mapped_wb=%llu\n", (unsigned long long)g_ws->wr_n[HV_WR_STAMP], (unsigned long long)g_ws->wr_n[HV_WR_RING], (unsigned long long)g_ws->wr_n[HV_WR_MAPPED_WB]);
        stop(p); hv_ws_free(g_ws);
    }
    for (int via = 0; via < 2; via++) {   /* W2 / W3 a task buffer's pages (REF_VB: task VA page VPN_VB) were a released surface's pages; the buffer is written back by the exec finish (flag 4) / by a synchronize */
        g_ws = hv_ws_new(0); lagfx_protocol_t *p = start("1", false);
        const uint32_t res[1][2] = { { REF_M1, 2 } };
        exec2(p, 1, REF_M1, true, green);   /* the buffer exists and is host valid */
        uint64_t pg[1] = { (uint64_t)(DATA_PFN0 + VPN_VB) << 14 };
        hv_ws_release(g_ws, ++g_tns * 1000000ull, 77, lagfx_a64_res_down_gen(p), pg, 1);   /* a surface (mapping 77) that owned the page the buffer now lives on */
        uint64_t before = g_ws->war_chunks;
        if (via == 0) { const uint32_t rv[1][2] = { { REF_VB, 4 } }; run_exec(p, 3, REF_M1, 2, green, false, rv, 1, true); }
        else { synchronize(p, 3, REF_VB); }
        (void)res;
        const uint32_t want = via == 0 ? HV_WR_TASK_WRITE : HV_WR_SYNC_TO_GUEST;
        CHECK(g_ws->war_chunks == before + 1 && g_ws->war_wr[want] == 1 && g_ws->war_noctx >= 1, via == 0 ? "W2: exec-finish download after release: one violation, writer=task_write" : "W3: synchronize download after release: one violation, writer=sync_to_guest");
        uint32_t k = g_ws->nviol; CHECK(k >= 1, "W2/3: a detail line");
        if (k >= 1) {
            const HvWsViol *v = &g_ws->viol[k - 1];
            CHECK(v->writer == want && v->ctx == 0 && v->len == 0x4000 && v->tag.task == 1 && v->tag.ref == REF_VB && v->tag.kind == LAGFX_WK_BUFFER && v->tag.obj == VPN_VB && v->tag.length == 0x4000 && v->tag.off == 0, "W2/3: writer, task, ref, kind, object page, length, offset, no mapped context");
            char b[16384]; hv_ws_report(g_ws, 99e6, b, sizeof b, 0);
            CHECK(strstr(b, via == 0 ? "writer=task_write w_task=1 w_ref=2 w_kind=buffer w_obj=0xa w_len=16384 w_off=0" : "writer=sync_to_guest w_task=1 w_ref=2 w_kind=buffer w_obj=0xa w_len=16384 w_off=0") != NULL, "W2/3: the violation line");
            printf("RESULT W%d: task-VA %s after the surface was released: writer=%s task=%u ref=%u kind=%s page=0x%llx len=%llu\n", 2 + via, via == 0 ? "exec-finish download" : "synchronize download", hv_ws_writer_name[v->writer], v->tag.task, v->tag.ref, hv_ws_kind_name[v->tag.kind & 3u], (unsigned long long)v->tag.obj, (unsigned long long)v->tag.length);
        }
        stop(p); hv_ws_free(g_ws);
    }
    lagfx_wtag_on = 0;
    {   /* W4 tags off (the default): a no-context violation is "untagged", a mapped one still says mapped_wb through the context */
        g_ws = hv_ws_new(0); lagfx_protocol_t *p = start("1", false);
        exec2(p, 1, REF_M1, true, green);
        uint64_t pg[1] = { (uint64_t)(DATA_PFN0 + VPN_VB) << 14 };
        hv_ws_release(g_ws, ++g_tns * 1000000ull, 77, lagfx_a64_res_down_gen(p), pg, 1);
        synchronize(p, 3, REF_VB);
        CHECK(g_ws->nviol >= 1 && g_ws->viol[g_ws->nviol - 1].writer == HV_WR_NONE && g_ws->war_wr[HV_WR_NONE] >= 1 && g_ws->wr_n[HV_WR_STAMP] == 0, "W4: tag switch off: untagged, nothing counted under the other writers");
        printf("RESULT W4: tag switch off: writer=untagged (default behaviour of the library unchanged)\n");
        stop(p); hv_ws_free(g_ws);
    }
    g_dev->desc.shell.write_memory = g_wr_orig;
    CHECK(lagfx_vk_validation_msg_count == 0, "no validation-layer messages");
    if (g_dev->vk->device != VK_NULL_HANDLE) {
        if (g_vs) vkDestroyShaderModule(g_dev->vk->device, g_vs, NULL);
        if (g_fs) vkDestroyShaderModule(g_dev->vk->device, g_fs, NULL);
    }
    lagfx_device_free(g_dev);
    free(g_mem);
    puts(g_fail ? "FAILED" : "ALL PASS");
    return g_fail != 0;
}
