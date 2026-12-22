/* Unit tests of the write-shadow ledger (devices/pvg_wshadow.h): synthetic time, pages and library contexts; no library, no machine. ASAN+UBSAN. */
#include "pvg_wshadow.h"
static int g_fail;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, m); g_fail++; } } while (0)
#define PG(n) ((uint64_t)(n) << 14)
static HvWsCtx ctx(uint32_t map, uint32_t mgen, uint64_t gen, uint64_t execs) { HvWsCtx c; memset(&c, 0, sizeof c); c.mapping = map; c.mgen = mgen; c.gen = gen; c.execs = execs; c.task = 1; c.ref = 10; return c; }
static void surface_wb(HvWShadow *w, uint64_t t, uint32_t map, uint32_t mgen, uint64_t gen, uint64_t base_page, uint32_t npages) {   /* one write-back: one 16 KiB store per page */
    HvWsCtx c = ctx(map, mgen, gen, gen);
    for (uint32_t i = 0; i < npages; i++) hv_ws_write(w, t, PG(base_page + i), 0x4000, &c);
}
int main(void) {
    uint64_t pages[4]; for (int i = 0; i < 4; i++) pages[i] = PG(100 + i);
    /* 1. normal run: no release, writes grouped, zero violations */
    {
        HvWShadow *w = hv_ws_new(1000); CHECK(w, "alloc");
        hv_ws_map(w, 1100, 7, pages, 4);
        for (int k = 0; k < 10; k++) surface_wb(w, 2000 + k, 7, 1, 1 + k, 100, 4);
        hv_ws_write(w, 3000, PG(5), 4, NULL);   /* a stamp cell: counted, not in the ring */
        CHECK(w->writes == 41 && w->ctx_writes == 40 && w->noctx_writes == 1, "counts");
        CHECK(w->ring_n == 10, "one ring entry per surface write-back (4 chunks grouped), stamp not in the ring");
        CHECK(w->ring[0].nwr == 4 && w->ring[0].bytes == 4u * 0x4000 && w->ring[0].lo == PG(100) && w->ring[0].hi == PG(104), "entry span / bytes");
        CHECK(w->war_chunks == 0 && w->war_groups == 0 && w->nviol == 0 && w->rereg_chunks == 0, "normal run reports zero write_after_release");
        char b[8192]; size_t n = hv_ws_report(w, 5000, b, sizeof b, 1);
        CHECK(n > 0 && strstr(b, "write_after_release=0 ") && !strstr(b, "g7-wshadow-violation"), "report: zero violations, no violation line");
        hv_ws_free(w);
    }
    /* 2. write after release, no re-registration = suspicious; in flight vs late; details */
    {
        HvWShadow *w = hv_ws_new(0);
        hv_ws_map(w, 10, 7, pages, 4);
        surface_wb(w, 20, 7, 1, 5, 100, 4);
        hv_ws_release(w, 1000000, 7, 6 /* down_gen at release */, pages, 4);
        surface_wb(w, 3000000, 7, 1, 6, 100, 4);   /* gen 6 <= 6: recorded before the release: in flight */
        CHECK(w->war_chunks == 4 && w->war_inflight == 4 && w->war_late == 0 && w->war_groups == 1 && w->nviol == 1, "late completion: in flight, one group, one detail");
        surface_wb(w, 9000000, 7, 1, 9, 100, 4);   /* gen 9 > 6: an exec started after the release */
        CHECK(w->war_chunks == 8 && w->war_late == 4 && w->war_groups == 2 && w->nviol == 2, "later exec: late (worse)");
        CHECK(w->viol[0].inflight == 1 && w->viol[1].inflight == 0 && w->viol[1].rel_t_ns == 1000000, "details");
        char b[8192]; hv_ws_report(w, 10000000, b, sizeof b, 0);
        CHECK(strstr(b, "g7-wshadow-violation: n=1 kind=write_after_release_no_reregistration") && strstr(b, "after_release_ms=2.000") && strstr(b, "in_flight=1") && strstr(b, "g7-wshadow-release: rec=1") && strstr(b, "g7-wshadow-ring:"), "report names the violation, the release, the ring");
        hv_ws_free(w);
    }
    /* 3. re-registration: the same pages registered again (new surface / same id): normal from then on */
    {
        HvWShadow *w = hv_ws_new(0);
        hv_ws_map(w, 1, 7, pages, 4);
        hv_ws_release(w, 100, 7, 3, pages, 4);
        hv_ws_map(w, 200, 7, pages, 4);   /* the guest maps the same pages again */
        surface_wb(w, 300, 7, 2, 8, 100, 4);
        CHECK(w->war_chunks == 0 && w->rereg_chunks == 4 && w->map_pages_rereg == 4 && w->nviol == 0, "after re-registration: counted as normal, not as a violation");
        /* a different surface whose pages overlap only partly: pages 102,103 re-registered, 100,101 not */
        HvWShadow *v = hv_ws_new(0); uint64_t np[2] = { PG(102), PG(103) };
        hv_ws_release(v, 100, 7, 3, pages, 4); hv_ws_map(v, 200, 9, np, 2);
        HvWsCtx c = ctx(9, 1, 9, 9);
        hv_ws_write(v, 300, PG(102), 0x4000, &c); hv_ws_write(v, 301, PG(100), 0x4000, &c);
        CHECK(v->rereg_chunks == 1 && v->war_chunks == 1, "per page: the re-registered page is normal, the other is suspicious");
        hv_ws_free(v); hv_ws_free(w);
    }
    /* 4. a store with no library context on a released page is suspicious and gets its own entry */
    {
        HvWShadow *w = hv_ws_new(0);
        hv_ws_release(w, 100, 7, 3, pages, 4);
        hv_ws_write(w, 500, PG(101) + 8, 4, NULL);
        CHECK(w->war_chunks == 1 && w->war_noctx == 1 && w->ring_n == 1 && w->nviol == 1 && !w->viol[0].ctx, "no-context store on a released page");
        hv_ws_write(w, 600, PG(900), 4, NULL);
        CHECK(w->war_chunks == 1 && w->ring_n == 1, "a store elsewhere is not recorded");
        hv_ws_free(w);
    }
    /* 5. bounds: ring wraps at 4096, violation details capped at 32, line budget, hash reset, record ring */
    {
        HvWShadow *w = hv_ws_new(0);
        for (uint32_t i = 0; i < HV_WS_RING + 10; i++) surface_wb(w, i, 1, 1, 1000 + i, 10, 1);
        CHECK(w->ring_n == HV_WS_RING + 10 && w->ring_wraps == 10, "ring wraps (counted)");
        HvWsCtx c = ctx(1, 1, 1, 1);   /* oldest entries overwritten: the newest one is intact */
        CHECK(w->ring[(w->ring_n - 1) % HV_WS_RING].gen == 1000 + HV_WS_RING + 9 && w->ring[0].gen == 1000 + HV_WS_RING, "ring keeps the newest entries");
        (void)c;
        hv_ws_release(w, 5, 1, 0, pages, 4);
        for (uint32_t i = 0; i < 100; i++) surface_wb(w, 100 + i, 1, 1, 5000 + i, 100, 1);
        CHECK(w->war_groups == 100 && w->nviol == HV_WS_VIOL, "violation details capped at 32, group count exact");
        for (uint32_t i = 0; i < 300; i++) hv_ws_release(w, 200 + i, 50 + i, 0, pages, 1);
        CHECK(w->rel_events == 301 && hv_ws_rec_of(w, 1) == NULL && hv_ws_rec_of(w, 301) != NULL, "release records: 256 newest kept");
        uint64_t big[4096]; for (uint32_t i = 0; i < 4096; i++) big[i] = PG(100000 + i);
        for (int k = 0; k < 4; k++) hv_ws_release(w, 9000 + k, 700 + k, 0, big, 4096);
        CHECK(w->hash_resets >= 1 && w->hash_n <= HV_WS_HASH / 2u + 4096u, "hash reset when more than half full (counted)");
        char *b = malloc(65536); unsigned total = 0; size_t n = hv_ws_report(w, 99999, b, 65536, 1);
        for (size_t i = 0; i < n; i++) total += b[i] == '\n';
        CHECK(total <= HV_WS_LINES + 1u, "one report never exceeds the line budget");
        for (int k = 0; k < 5; k++) { n = hv_ws_report(w, 99999 + k, b, 65536, 1); for (size_t i = 0; i < n; i++) total += b[i] == '\n'; }
        CHECK(total <= HV_WS_LINES + 2u && w->lines <= HV_WS_LINES, "all reports together stay within the 190-line budget (+ the truncation line)");
        free(b); hv_ws_free(w);
    }
    /* 6. library event bits are counted */
    {
        HvWShadow *w = hv_ws_new(0); HvWsCtx c = ctx(3, 1, 1, 1); c.ev = 7;
        hv_ws_write(w, 1, PG(1), 16, &c);
        CHECK(w->ev_forgot == 1 && w->ev_dropped == 1 && w->ev_redef == 1, "0x25 / task drop / REDEFINE bits");
        hv_ws_free(w);
    }
    puts(g_fail ? "FAILED" : "ALL PASS test_wshadow");
    return g_fail != 0;
}
