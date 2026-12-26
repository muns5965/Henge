/* BOOT-005: the write-origin diagnostics (lagfx_arm64_write_origin, default off) on the library's own harness (tests/arm64-mapped-unit.c: fake guest RAM and page tables, lavapipe). HOST HARNESS ONLY.
 * Every case uploads a task buffer (REF_VB) through a real exec, changes the guest's page and / or the mirror, and synchronizes it (0x35 = sync_to_guest) with a released mark on its page, as in the device records.
 * The GPU side's change is SIMULATED (bytes written into the host-visible mirror + the recorded-write counter); everything else is the real path. SPDX-License-Identifier: MIT */
#include "pvg_wshadow.h"
#include "common/write_tag.h"
#define main mapped_unit_main
#include "arm64-mapped-unit.c"
#undef main
static int g_fail; static HvWShadow *g_ws; static uint64_t g_seen;
#define CHECK(c, ...) do { int o_ = !!(c); printf("%s ", o_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!o_) g_fail++; } while (0)
static const double blue[4] = { 0, 0, 1, 1 };
static bool (*g_wr_orig)(void *, uint64_t, uint64_t, const void *);
static uint64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static bool owr(void *op, uint64_t gpa, uint64_t len, const void *src) {   /* what the Henge glue does in ws_note_write, before the store */
    if (g_ws) {
        lagfx_arm64_write_tag_t lt; HvWsTag tg; memset(&tg, 0, sizeof tg); int tagged = lagfx_arm64_write_tag(&lt);
        if (tagged) tg.writer = lt.writer, tg.task = lt.task, tg.ref = lt.ref, tg.kind = lt.kind, tg.obj = lt.obj, tg.length = lt.length, tg.off = lt.off;
        uint32_t vid = hv_ws_write2(g_ws, now(), gpa, len, NULL, tagged ? &tg : NULL);
        lagfx_arm64_write_origin_t lo;
        if (lagfx_arm64_write_origin(&lo)) { g_seen++; CHECK(lo.wb_gpa == gpa, "   the origin names the page that is really written"); }
        if (vid && lagfx_arm64_write_origin(&lo)) {
            HvWsOrigin wo = { .cls = lo.cls, .up_n = lo.up_n, .recreated = lo.recreated, .page_moved = lo.page_moved, .obj_gen = lo.obj_gen, .root_pfn = lo.root_pfn, .va = lo.va, .up_gpa = lo.up_gpa, .wb_gpa = lo.wb_gpa, .up_ns = lo.up_ns, .gpu_wr = lo.gpu_wr, .up_hash = lo.up_hash, .cur_hash = lo.cur_hash, .src_hash = lo.src_hash };
            hv_ws_viol_origin(g_ws, vid, &wo);
        }
        if (vid) hv_ws_viol_content(g_ws, vid, g_mem + gpa, src, len, 0);
    }
    return g_wr_orig(op, gpa, len, src);
}
#define OLDPFN (DATA_PFN0 + VPN_VB)
#define LEAF ((LEAF_PFN << 14) + 4u * VPN_VB)
static uint8_t *page(uint32_t pfn) { return g_mem + ((uint64_t)pfn << 14); }
static lagfx_protocol_t *begin(void) {
    setenv("LAGFX_ARM64_EXEC", "1", 1); setenv("LAGFX_ARM64_MAPPED_WRITEBACK", "1", 1);
    lagfx_protocol_t *p = mk(); def_task(p, 1); build_objects(); surf_lists(); lagfx_a64_exec_set_pipeline_resolver(p, resolver, NULL);
    g_ws = hv_ws_new(now()); g_ws->probe_on = 1; g_seen = 0; return p;
}
static void end(lagfx_protocol_t *p) { lagfx_arm64_cq_shutdown(p, 0); lagfx_a64_exec_free(p); free(p); hv_ws_free(g_ws); g_ws = NULL; put32(LEAF, OLDPFN); }
static void upload(lagfx_protocol_t *p, uint32_t st) { const uint32_t res[1][2] = { { REF_MB, 2 } }; run_exec(p, st, REF_MB, 2, blue, false, res, 1, true); }
static void release(uint32_t pfn) { uint64_t pg[1] = { (uint64_t)pfn << 14 }; hv_ws_release(g_ws, now(), 77, 0, pg, 1); }
static const HvWsViol *last(void) { return g_ws->nviol ? &g_ws->viol[g_ws->nviol - 1u] : NULL; }
static void show(const char *id, uint32_t cls, int rel_after, int moved) {
    const HvWsViol *v = last(); char b[32768]; b[0] = 0; hv_ws_report(g_ws, now(), b, sizeof b, 1);
    const char *l = strstr(b, "g7-wshadow-origin:"); char want[64], ra[48], mv[32];
    snprintf(want, sizeof want, " cls=%s ", hv_ws_origin_name[cls]); snprintf(ra, sizeof ra, "released_after_upload=%d", rel_after); snprintf(mv, sizeof mv, "page_moved=%d", moved);
    CHECK(v && v->org_have && v->org.cls == cls && l && strstr(l, want) && strstr(l, ra) && strstr(l, mv), "%s: class %s, %s, %s", id, hv_ws_origin_name[cls], ra, mv);
    if (l) printf("     %.*s\n", (int)strcspn(l, "\n"), l);
}
int main(void) {
    g_mem = calloc(1, MEM_SIZE); setenv("LAGFX_PRESENT_IDLE", "0", 1);
    g_dev = make_device();
    if (!g_dev || !g_dev->vk || !g_dev->vk->initialized) { puts("SKIP: no Vulkan device"); return 77; }
    g_wr_orig = g_dev->desc.shell.write_memory; g_dev->desc.shell.write_memory = owr;
    lagfx_protocol_t *p; lagfx_a64_obj_t *o;
    lagfx_arm64_write_tag_enable(1);
    /* off: no record, no memory */
    p = begin(); upload(p, 1); o = lagfx_a64_res_lookup(p, 1, REF_VB); release(OLDPFN); synchronize(p, 2, REF_VB);
    { char l[640]; CHECK(o && !o->porg && !g_seen && last() && !last()->org_have && !lagfx_a64_res_worig_line(l, sizeof l), "T0 switch off (default): no page records, no origin, no totals line; the violation itself is still seen"); } end(p);
    lagfx_arm64_write_origin_enable(1);
    p = begin(); release(OLDPFN); upload(p, 1); synchronize(p, 2, REF_VB); show("T1 page released, THEN read as a buffer, nothing changed (legitimate reuse that the ledger flags)", LAGFX_WO_SAME, 0, 0); end(p);
    p = begin(); upload(p, 1); release(OLDPFN); memset(page(OLDPFN) + 256, 0x5a, 512); synchronize(p, 2, REF_VB); show("T2 guest wrote the page after the upload, no GPU write", LAGFX_WO_REVERT, 1, 0);
    CHECK(last() && last()->org.gpu_wr == 0 && last()->ndiff > 0, "T2 no GPU write recorded, the host's own probe sees %llu differing bytes", last() ? (unsigned long long)last()->ndiff : 0ull);
    CHECK(page(OLDPFN)[256] != 0x5a, "T2 the store did replace the guest's newer bytes (behaviour unchanged by the diagnostics)"); end(p);
    p = begin(); upload(p, 1); o = lagfx_a64_res_lookup(p, 1, REF_VB); release(OLDPFN); o->map[4096] ^= 0xff; lagfx_a64_res_buf_written(NULL, o); synchronize(p, 2, REF_VB); show("T3 only the GPU side changed", LAGFX_WO_HOST_NEW, 1, 0); CHECK(last() && last()->org.gpu_wr == 1, "T3 one GPU write recorded since the upload"); end(p);
    p = begin(); upload(p, 1); o = lagfx_a64_res_lookup(p, 1, REF_VB); release(OLDPFN); o->map[4096] ^= 0xff; page(OLDPFN)[300] ^= 0xff; synchronize(p, 2, REF_VB); show("T4 both sides changed", LAGFX_WO_BOTH, 1, 0); end(p);
    p = begin(); upload(p, 1); o = lagfx_a64_res_lookup(p, 1, REF_VB); release(OLDPFN); page(OLDPFN)[300] ^= 0xff; o->map[300] ^= 0xff; synchronize(p, 2, REF_VB); show("T5 both sides hold the same new bytes", LAGFX_WO_GUEST_SAME, 1, 0); end(p);
    p = begin(); upload(p, 1); memset(page(100), 0x66, 0x4000); put32(LEAF, 100); release(100); synchronize(p, 2, REF_VB); show("T6 the task address leads to another physical page than at the upload", LAGFX_WO_REVERT, 1, 1);
    CHECK(last() && last()->org.up_gpa == (uint64_t)OLDPFN << 14 && last()->org.wb_gpa == 100ull << 14, "T6 upload page 0x%llx, store page 0x%llx", last() ? (unsigned long long)last()->org.up_gpa : 0ull, last() ? (unsigned long long)last()->org.wb_gpa : 0ull); end(p);
    p = begin(); put32(LEAF, 0); upload(p, 1); put32(LEAF, OLDPFN); memset(page(OLDPFN), 0x77, 0x4000); release(OLDPFN); synchronize(p, 2, REF_VB); show("T7 the page was unmapped at the upload: zeros that never were the guest's", LAGFX_WO_UNMAPPED, 1, 0); end(p);
    /* the same ref released and created again: another object generation */
    p = begin(); upload(p, 1); o = lagfx_a64_res_lookup(p, 1, REF_VB); const uint64_t g1 = o ? o->gen : 0; lagfx_a64_res_forget(p, 1, REF_VB); upload(p, 2); o = lagfx_a64_res_lookup(p, 1, REF_VB); release(OLDPFN); synchronize(p, 3, REF_VB);
    CHECK(o && g1 && o->gen != g1 && last() && last()->org.obj_gen == o->gen && last()->org.up_n == 1, "T8 the same ref re-created: a new generation (%llu -> %llu) with its own upload count", (unsigned long long)g1, o ? (unsigned long long)o->gen : 0ull); end(p);
    { char l[640]; CHECK(lagfx_a64_res_worig_line(l, sizeof l) > 0 && strstr(l, "revert=2") && strstr(l, "unmapped_at_upload=1") && strstr(l, "lines_dropped=0") && strstr(l, "no_mem=0"), "T9 totals: %s", l); }
    /* cost of the hash and the bounce on this host (not a device number) */
    { static uint8_t z[0x4000]; uint64_t t0 = now(), x = 0; for (int i = 0; i < 20000; i++) { z[i & 0x3fff]++; x ^= lagfx_worig_hash(z, sizeof z); } printf("INFO hash: %.2f us per 16 KiB page on this host, sanitized build (%016llx)\n", (double)(now() - t0) / 20000.0 / 1000.0, (unsigned long long)x); }
    printf("%s test_lagfx_write_origin\n", g_fail ? "FAILED" : "ALL PASS"); return g_fail != 0;
}
