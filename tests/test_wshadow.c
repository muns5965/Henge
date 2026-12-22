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
    /* 2b. the content probe (hv_ws_viol_content): held-back report, range = the violating page only, final report, a stale id */
    {
        HvWShadow *w = hv_ws_new(0); w->probe_on = 1;
        hv_ws_map(w, 10, 7, pages, 4);
        hv_ws_release(w, 1000000, 7, 6, &pages[1], 1);   /* only the SECOND page of a two-page store is released */
        HvWsCtx c = ctx(7, 1, 9, 9);
        uint32_t id = hv_ws_write2(w, 3000000, PG(100), 0x8000, &c, NULL);   /* pages 100 (live) + 101 (released): one store of 32 KiB */
        CHECK(id == 1 && w->viol[0].cmp_off == 0x4000 && w->viol[0].cmp_len == 0x4000 && w->viol[0].pend == 1, "violation on the 2nd page: compare range = that page, pending");
        char b[8192]; hv_ws_report(w, 4000000, b, sizeof b, 0);
        CHECK(!strstr(b, "g7-wshadow-violation"), "pending violation is held back by a periodic report (no probe=0 line)");
        static uint8_t cur[0x8000], src[0x8000]; memset(cur, 0, sizeof cur); memset(src, 0, sizeof src);
        cur[5] = 1; src[5] = 2;                       /* a difference on the LIVE page only */
        hv_ws_viol_content(w, id, cur, src, sizeof cur, 1); hv_ws_viol_content(w, 99, cur, src, sizeof cur, 1);   /* a stale id is ignored */
        CHECK(w->viol[0].pend == 2 && w->viol[0].ndiff == 0 && w->viol[0].cv == 1 && w->viol[0].dst_zero == 1, "the live page's difference is not charged to the released page");
        cur[0x4000 + 7] = 0xaa; src[0x4000 + 7] = 0xbb; src[0x4000 + 40] = 1;
        hv_ws_viol_content(w, id, cur, src, sizeof cur, 1);
        CHECK(w->viol[0].ndiff == 2 && w->viol[0].first_diff == 7 && w->viol[0].last_diff == 40 && !w->viol[0].dst_zero && w->viol[0].h_dst != w->viol[0].h_src, "probe stats on the violating page");
        hv_ws_report(w, 5000000, b, sizeof b, 0);
        CHECK(strstr(b, "probe=1 pending=0 ") && strstr(b, "cmp_off=16384 cmp_len=16384 ndiff=2 first_diff=7 last_diff=40") && strstr(b, "mono_ms=3.000") && strstr(b, "cur_head=00000000000000aa"), "READY violation printed once, with the range");
        /* a second violation that is never probed: the periodic report holds it, the final one prints it as pending */
        hv_ws_release(w, 6000000, 7, 6, &pages[2], 1);
        uint32_t id2 = hv_ws_write2(w, 7000000, PG(102), 0x4000, &c, NULL);
        CHECK(id2 == 2, "second violation id");
        hv_ws_report(w, 8000000, b, sizeof b, 0);
        CHECK(!strstr(b, "g7-wshadow-violation: n=2 "), "periodic report: pending #2 held back");
        hv_ws_report(w, 9000000, b, sizeof b, 1);
        CHECK(strstr(b, "g7-wshadow-violation: n=2 ") && strstr(b, "probe=0 pending=1 "), "final report prints a never-probed violation as pending");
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
        CHECK(w->hash_resets == 0 && w->hash_n <= HV_WS_MAXPAGES && w->hash_evictions == 0, "16k + 100 pages: no reset any more, nothing evicted (the table holds 64k pages)");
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
    /* 7. writer tags: noctx stores carry the library's tag; ctx stores without a tag are mapped_wb; per-writer counters; the violation line names writer and ids */
    {
        HvWShadow *w = hv_ws_new(0);
        hv_ws_release(w, 100, 7, 3, pages, 4);
        HvWsTag t1 = { HV_WR_TASK_WRITE, 3, 7, 1 /* buffer */, 0x2a, 32768, 16384 };
        HvWsTag t2 = { HV_WR_SYNC_TO_GUEST, 3, 9, 2 /* texture */, 0x30, 65536, 0 };
        hv_ws_write2(w, 500, PG(100), 0x4000, NULL, &t1);
        hv_ws_write2(w, 600, PG(101), 0x4000, NULL, &t2);
        hv_ws_write2(w, 700, PG(900), 4, NULL, &(HvWsTag){ HV_WR_STAMP, 0, 2, 0, 0, 4, 0 });   /* elsewhere: counted, no violation */
        HvWsCtx c = ctx(7, 1, 20, 20);
        hv_ws_write2(w, 800, PG(102), 0x4000, &c, NULL);                                      /* a mapped write-back without the tag API: mapped_wb */
        hv_ws_write(w, 900, PG(103), 0x4000, NULL);                                           /* nothing known: untagged */
        CHECK(w->wr_n[HV_WR_TASK_WRITE] == 1 && w->wr_n[HV_WR_SYNC_TO_GUEST] == 1 && w->wr_n[HV_WR_STAMP] == 1 && w->wr_n[HV_WR_MAPPED_WB] == 1 && w->wr_n[HV_WR_NONE] == 1, "writes counted per writer");
        CHECK(w->war_wr[HV_WR_TASK_WRITE] == 1 && w->war_wr[HV_WR_SYNC_TO_GUEST] == 1 && w->war_wr[HV_WR_MAPPED_WB] == 1 && w->war_wr[HV_WR_NONE] == 1 && w->war_wr[HV_WR_STAMP] == 0 && w->war_chunks == 4, "violations counted per writer");
        CHECK(w->nviol == 4 && w->viol[0].writer == HV_WR_TASK_WRITE && w->viol[0].tag.task == 3 && w->viol[0].tag.ref == 7 && w->viol[0].tag.obj == 0x2a && w->viol[0].tag.off == 16384 && w->viol[0].ctx == 0, "violation 1 carries writer and ids");
        CHECK(w->viol[1].writer == HV_WR_SYNC_TO_GUEST && w->viol[2].writer == HV_WR_MAPPED_WB && w->viol[2].ctx == 1 && w->viol[3].writer == HV_WR_NONE, "violation writers");
        char b[16384]; hv_ws_report(w, 5000, b, sizeof b, 1);
        CHECK(strstr(b, "writer=task_write w_task=3 w_ref=7 w_kind=buffer w_obj=0x2a w_len=32768 w_off=16384 page=0x190000 page_hits=1 maps_since_release=0 page_reregistered_later=0 rec_lost=0"), "violation line: writer, ids, page");
        CHECK(strstr(b, "writer=sync_to_guest w_task=3 w_ref=9 w_kind=texture") && strstr(b, "writer=mapped_wb") && strstr(b, "writer=untagged"), "violation lines name the other writers");
        CHECK(strstr(b, "writes_by_writer=untagged:1,task_write:1,sync_to_guest:1,info_reply:0,stamp:1,display:0,mapped_wb:1,ring:0,other:0 ") && strstr(b, "war_by_writer=untagged:1,task_write:1,sync_to_guest:1,info_reply:0,stamp:0,display:0,mapped_wb:1,ring:0,other:0"), "summary line: per-writer counters");
        CHECK(strstr(b, "g7-wshadow-ring:") && strstr(b, "writer=task_write w_task=3"), "ring entries of a no-context hit carry the writer");
        hv_ws_free(w);
    }
    /* 8. eviction instead of reset: 18 releases of 4096 pages = 73,728 pages (> 70k): the oldest 8,192 go, counted; nothing else changes */
    {
        HvWShadow *w = hv_ws_new(0);
        uint64_t *big = malloc(4096 * sizeof *big);
        for (uint32_t r = 0; r < 18; r++) {
            for (uint32_t i = 0; i < 4096; i++) big[i] = PG(1000000ull + (uint64_t)r * 4096u + i);
            hv_ws_release(w, 10 + r, 100 + r, 0, big, 4096);
        }
        CHECK(w->hash_resets == 0 && w->hash_n == HV_WS_MAXPAGES && w->hash_evictions == 73728u - HV_WS_MAXPAGES && w->evicted_unflagged == w->hash_evictions && w->evicted_up_to_rec == 2u, "73,728 pages: exactly 8,192 evicted (oldest = records 1 and 2), counted as unflagged, no reset");
        CHECK(w->rel_pages == 73728u && w->rel_events == 18, "release counters unaffected by eviction");
        HvWsTag t = { HV_WR_TASK_WRITE, 1, 2, 1, 0, 0x4000, 0 };
        hv_ws_write2(w, 1000, PG(1000000ull + 8192u), 0x4000, NULL, &t);   /* the first page that survived (record 3) */
        CHECK(w->war_chunks == 1 && w->nviol == 1 && w->viol[0].rec == 3 && w->viol[0].writer == HV_WR_TASK_WRITE, "a surviving old page is still flagged");
        hv_ws_write2(w, 1001, PG(1000000ull + 8191u), 0x4000, NULL, &t);   /* the newest evicted page: no longer known (counted risk, not a silent reset) */
        CHECK(w->war_chunks == 1 && w->hash_evictions == 8192u, "an evicted page is not flagged: that is what hash_evictions / evicted_unflagged / evicted_up_to_rec tell");
        hv_ws_write2(w, 1002, PG(1000000ull + 73727u), 0x4000, NULL, &t);   /* the newest page */
        CHECK(w->war_chunks == 2 && w->war_groups == 2, "the newest page is flagged");
        /* a page that was already flagged before it is evicted is not counted as an unflagged eviction */
        for (uint32_t r = 0; r < 3; r++) {
            for (uint32_t i = 0; i < 4096; i++) big[i] = PG(5000000ull + (uint64_t)r * 4096u + i);
            hv_ws_release(w, 2000 + r, 200 + r, 0, big, 4096);
        }
        CHECK(w->hash_evictions == 8192u + 3u * 4096u && w->evicted_unflagged == w->hash_evictions - 1u, "the flagged page evicted in the second wave is not 'unflagged'");   /* page of record 3 (index 0): evicted by the second wave, flagged before */
        { uint32_t live = 0, bad = 0;   /* every occupied slot is reachable by its own probe sequence (backward-shift deletion kept the chains intact) */
          for (uint32_t i = 0; i < HV_WS_HASH; i++) if (w->hash[i].key) { live++; if (hv_ws_find(w, (uint64_t)w->hash[i].key - 1u, 0) != &w->hash[i]) bad++; }
          CHECK(live == w->hash_n && bad == 0, "hash chains intact after 23,000+ evictions"); }
        char *rb = malloc(65536); size_t n = hv_ws_report(w, 99999, rb, 65536, 1); (void)n;
        CHECK(strstr(rb, "hash_live=65536 hash_cap=65536 hash_evictions=20480 evicted_unflagged=20479 ") != NULL, "summary line: eviction counters");
        free(rb); free(big); hv_ws_free(w);
    }
    /* 9. a page released twice is younger the second time: its stale queue entry evicts nothing */
    {
        HvWShadow *w = hv_ws_new(0);
        uint64_t one[1] = { PG(7777777) };
        hv_ws_release(w, 1, 1, 0, one, 1); hv_ws_release(w, 2, 2, 0, one, 1);
        uint64_t *many = malloc((HV_WS_MAXPAGES - 2u) * sizeof *many);
        for (uint32_t i = 0; i < HV_WS_MAXPAGES - 2u; i++) many[i] = PG(9000000ull + i);
        hv_ws_release(w, 3, 3, 0, many, HV_WS_MAXPAGES - 2u);   /* queue now holds MAXPAGES entries, MAXPAGES - 1 live pages */
        uint64_t y[1] = { PG(8000001) }, z[1] = { PG(8000002) };
        hv_ws_release(w, 4, 4, 0, y, 1);   /* pops the stale entry of the first release of 7777777: nothing is evicted */
        CHECK(w->hash_evictions == 0 && w->hash_n == HV_WS_MAXPAGES && hv_ws_find(w, 7777777, 0) != NULL, "stale queue entry: nothing evicted, the twice-released page stays");
        hv_ws_release(w, 5, 5, 0, z, 1);   /* pops the live entry (record 2): the page goes, counted */
        CHECK(w->hash_evictions == 1 && w->evicted_unflagged == 1 && hv_ws_find(w, 7777777, 0) == NULL && w->hash_n == HV_WS_MAXPAGES, "then the live entry is evicted and counted");
        free(many); hv_ws_free(w);
    }
    /* 10. release record overwritten (256 kept) but the page still hashed: still a violation, flagged rec_lost, never ignored; page_hits; maps_since_release; later re-registration */
    {
        HvWShadow *w = hv_ws_new(0);
        uint64_t old1[1] = { PG(50000) };
        hv_ws_release(w, 100, 7, 0, old1, 1);
        hv_ws_map(w, 110, 8, pages, 4); hv_ws_map(w, 120, 9, pages, 4);   /* two registrations of other pages since the release */
        for (uint32_t i = 0; i < 300; i++) { uint64_t o[1] = { PG(60000 + i) }; hv_ws_release(w, 200 + i, 50 + i, 0, o, 1); }
        HvWsTag t = { HV_WR_TASK_WRITE, 1, 5, 1, 0x7, 0x4000, 0 };
        hv_ws_write2(w, 9000, PG(50000), 0x4000, NULL, &t);
        hv_ws_write2(w, 9100, PG(50000), 0x4000, NULL, &t);
        CHECK(w->war_chunks == 2 && w->hits_rec_lost == 2 && w->nviol == 2 && w->viol[0].rec_lost == 1 && w->viol[0].page_hits == 1 && w->viol[1].page_hits == 2, "record gone: still flagged, rec_lost, page_hits counts the repeats");
        hv_ws_write2(w, 9200, PG(60299), 0x4000, NULL, &t);   /* the newest release: its record is there */
        CHECK(w->nviol == 3 && w->viol[2].rec_lost == 0 && w->viol[2].maps_since_rel == 0, "a page of a kept record: details intact");
        uint64_t again[1] = { PG(50000) };
        hv_ws_map(w, 9300, 11, again, 1);   /* the guest registers the page again after the violations */
        char b[16384]; hv_ws_report(w, 99999, b, sizeof b, 0);
        CHECK(strstr(b, "page=0x30d40000 page_hits=1 maps_since_release=-1") && strstr(b, "page_reregistered_later=1 rec_lost=1") && strstr(b, "page_reregistered_later=0 rec_lost=0"), "report: page_reregistered_later per violation, rec_lost");
        CHECK(strstr(b, "hits_rec_lost=2") != NULL, "summary names hits_rec_lost");
        hv_ws_free(w);
        HvWShadow *v = hv_ws_new(0); uint64_t p1[1] = { PG(70000) };
        hv_ws_release(v, 1, 1, 0, p1, 1); hv_ws_map(v, 2, 2, pages, 4); hv_ws_map(v, 3, 3, pages, 4);
        hv_ws_write2(v, 4, PG(70000), 0x4000, NULL, &t);
        hv_ws_report(v, 5, b, sizeof b, 0);
        CHECK(strstr(b, "maps_since_release=2 page_reregistered_later=0 rec_lost=0") != NULL, "maps_since_release counts the registrations between the release and the store");
        hv_ws_free(v);
    }
    /* 11. memory of the page set stays small */
    {
        const size_t bytes = (size_t)HV_WS_HASH * (sizeof(HvWsSlot) + 1u) + (size_t)HV_WS_MAXPAGES * sizeof(HvWsFifo);
        printf("RESULT: released-page set = %zu bytes (%u pages live, load <= 0.5); whole ledger %zu bytes\n", bytes, HV_WS_MAXPAGES, bytes + (size_t)HV_WS_RING * sizeof(HvWsEntry) + (size_t)HV_WS_RECS * sizeof(HvWsRec) + sizeof(HvWShadow));
        CHECK(bytes < 2u * 1024u * 1024u, "page set < 2 MB");
    }
    puts(g_fail ? "FAILED" : "ALL PASS test_wshadow");
    return g_fail != 0;
}
