/* devices/pvg_wshadow.h - READ-ONLY write-shadow ledger of the lagfx glue (LAGFX_ARM64_WRITE_SHADOW=1, default OFF; docs/research/mapped-release-switch.md).
 *
 * Question it answers on a device: does the host ever store into guest pages AFTER the guest unmapped the IOSurface that owned them (mapper ring op 2), and was that a late completion
 * of an exec submitted before the release, a write after a proper re-registration (normal), or a write to pages nobody re-registered (suspicious)?
 * Header-only, C11, no platform and no library headers: the glue (devices/pvg_lagfx.c) feeds it, tests/test_wshadow.c drives it with synthetic time and pages.
 * It changes nothing: it only observes the stores cb_write_memory makes (one call per store, before it) and the mapper events pvg_lite.c sees.
 *
 *   hv_ws_release  mapper op 2: the pages of the released mapping (16 KiB each, guest physical) enter the "released" set (open-addressed hash on gpa>>14, newest record wins; at most HV_WS_MAXPAGES live pages, the OLDEST
 *                  pages are evicted first and counted: hash_evictions / evicted_unflagged / evicted_up_to_rec, never a silent reset) and a release record
 *                  {time, mapping id, mapping generation, the library's write-back generation at that moment, at most HV_WS_RANGES page runs} is kept (256 newest).
 *   hv_ws_map      mapper op 1: the mapping id's generation + 1; every page of the new registration that is in the released set is marked RE-REGISTERED (a write there is normal from now on).
 *   hv_ws_write    one store [gpa, gpa+len): counted per writer (the library's write tag: task_write, sync_to_guest, info_reply, stamp, display, mapped_wb, ring, other; hv_ws_write2 takes it, hv_ws_write = no tag);
 *                  stores made inside a mapped write-back (the library's context, `c`) or that touch a released page enter the 4096-entry ring, consecutive stores of the
 *                  same write-back (same mapping, generation, exec) are ONE entry (a surface write-back is ~1300 chunks of 16 KiB: one entry, not 1300). A store that touches a released, not re-registered
 *                  page is a write_after_release; the first HV_WS_VIOL of them keep their details (time since the release, mapping, generation, exec, task, ref, in-flight or not).
 *   hv_ws_report   at most HV_WS_LINES lines in all, parseable "key=value": g7-wshadow (summary), g7-wshadow-release, g7-wshadow-violation, g7-wshadow-ring.
 * READING IT: write_after_release is an OBSERVATION, not an error. The released mark is only cleared by mapper op 1; a page the guest reuses as the backing of a TASK BUFFER / TEXTURE never comes back through op 1, so its
 * normal write-backs (task_write, sync_to_guest: translated through the guest's page table at the moment of the store) are counted here too and page_reregistered_later stays 0. The g7-wshadow-origin line tells the cases apart.
 * One spin flag guards everything (diagnostic only; the writers are the library thread and the vCPU thread that handles a mapper doorbell).
 * SPDX-License-Identifier: MIT */
#ifndef HENGEVM_PVG_WSHADOW_H
#define HENGEVM_PVG_WSHADOW_H

#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HV_WS_RING 4096u
#define HV_WS_RECS 256u
#define HV_WS_RANGES 8u
#define HV_WS_MAXPAGES 65536u    /* released pages kept live (16 KiB each = 1 GiB of guest memory); when more arrive the oldest are evicted (counted) */
#define HV_WS_HASH 131072u       /* power of two = 2 x HV_WS_MAXPAGES (load <= 0.5): 8 B slot + 1 B flags + 8 B fifo entry per page = about 1.65 MB */
#define HV_WS_VIOL 32u
#define HV_WS_LINES 230u         /* hard bound of the lines one run prints (190 + one g7-wshadow-origin line per kept violation, 32 at most, + headroom) */
#define HV_WS_IDS 4096u
#define HV_WS_PAGE_SHIFT 14

enum { HV_WR_NONE = 0, HV_WR_TASK_WRITE, HV_WR_SYNC_TO_GUEST, HV_WR_INFO_REPLY, HV_WR_STAMP, HV_WR_DISPLAY, HV_WR_MAPPED_WB, HV_WR_RING, HV_WR_OTHER, HV_WR_N };   /* the library's write tag values (lagfx_arm64_write_tag_t.writer) */
static const char *const hv_ws_writer_name[HV_WR_N] = { "untagged", "task_write", "sync_to_guest", "info_reply", "stamp", "display", "mapped_wb", "ring", "other" };
static const char *const hv_ws_kind_name[4] = { "none", "buffer", "texture", "mapped" };
/* what the library says about the code path inside this store (lagfx_arm64_write_tag): obj = 16 KiB page number of the object's first page (task address >> 14) or a mapping id (kind mapped), length = the object's bytes, off = this store's offset inside it */
typedef struct { uint32_t writer, task, ref, kind; uint64_t obj, length, off; } HvWsTag;
enum { HV_WSF_RELEASED = 1, HV_WSF_REREG = 2, HV_WSF_INFLIGHT = 4, HV_WSF_CTX = 8, HV_WSF_LATE = 16, HV_WSF_SUSP = 32 };

typedef struct { uint32_t seq; uint32_t map, mgen; uint64_t t_ns, gen_at_rel, maps_at_rel; uint32_t npages, nranges, rereg; uint64_t rlo[HV_WS_RANGES], rn[HV_WS_RANGES]; } HvWsRec;   /* rn: pages in the run */
typedef struct { uint64_t t_ns, lo, hi, bytes; uint32_t nwr, map, mgen, task, ref, ev, flags, rec; uint64_t gen, execs, wgen; uint64_t rel_chunks; HvWsTag tag; } HvWsEntry;
/* what the library knows about the bytes of this store (lagfx_arm64_write_origin): A = the page as it last READ it from the guest, B = the guest's page now, C = the bytes stored. cls: see HV_WO_NAME */
typedef struct { uint32_t cls, up_n, recreated, page_moved; uint64_t obj_gen, root_pfn, va, up_gpa, wb_gpa, up_ns, gpu_wr, up_hash, cur_hash, src_hash; } HvWsOrigin;
static const char *const hv_ws_origin_name[7] = { "no_upload", "same", "host_new", "guest_same", "revert", "both", "unmapped_at_upload" };
typedef struct { uint64_t t_ns, gpa, rel_t_ns, page, maps_since_rel; uint32_t len, map, mgen, task, ref, rec, inflight, ctx, writer, page_hits, rec_lost; uint64_t gen, execs, gen_at_rel; HvWsTag tag; uint32_t cv, dst_zero, pend; uint64_t cmp_off, probe_ns; uint64_t cmp_len, ndiff, first_diff, last_diff, h_dst, h_src; int head_n; uint8_t head[32]; int org_have; HvWsOrigin org; } HvWsViol;   /* cv: the content probe ran (hv_ws_viol_content); pend: 1 = the probe of this violation is still to come (the report does not print it yet), 2 = done, 3 = skipped; cmp_off/cmp_len: the part of the store that lies on the VIOLATING page; ndiff/first_diff/last_diff/h_dst/h_src: the guest bytes BEFORE the store vs the bytes about to be stored */
typedef struct { uint32_t key, seq; } HvWsSlot;               /* key = page number + 1 (0 = empty), seq = the newest release record that listed the page */
typedef struct { uint32_t key, seq; } HvWsFifo;               /* an insertion: evicts the page only while the slot still carries this seq (a page released again is younger) */
typedef struct { uint32_t id, gen; } HvWsIdGen;

typedef struct {
    atomic_flag lk;
    uint64_t t0_ns;
    HvWsEntry *ring; uint64_t ring_n;          /* total entries ever opened; ring[i % HV_WS_RING] */
    int64_t cur;                               /* index (ring_n based) of the open entry, -1 none */
    HvWsRec *recs; uint32_t rec_seq;
    HvWsSlot *hash; uint8_t *hflag; uint32_t hash_n;   /* hflag[i]: bit 0 = re-registered, bits 1..7 = stores that were violations on the page (saturating at 127) */
    HvWsFifo *fifo; uint32_t fifo_head, fifo_tail;     /* insertion order, HV_WS_MAXPAGES entries, indices counted up */
    HvWsRec lost_rec;                                  /* stands in for a release record that was overwritten (256 kept) when a store hits a page it listed */
    HvWsIdGen idg[HV_WS_IDS];
    HvWsViol viol[HV_WS_VIOL]; uint32_t nviol, viol_printed;
    uint32_t rec_printed;                      /* release records printed so far (by seq) */
    int probe_on;                              /* the glue runs hv_ws_viol_content after every new violation: until it has, the report holds that violation back (pend) */
    /* counters */
    uint64_t writes, bytes, ctx_writes, noctx_writes, ring_wraps, hash_resets;   /* hash_resets: kept for the line format, always 0 since the table evicts instead of resetting */
    uint64_t hash_evictions, evicted_unflagged, evicted_rereg, page_out_of_range, hits_rec_lost; uint32_t evicted_up_to_rec;
    uint64_t wr_n[HV_WR_N], war_wr[HV_WR_N], wr_bytes[HV_WR_N];
    uint64_t rel_events, rel_nodesc, rel_pages, map_events, map_pages_rereg;
    uint64_t war_groups, war_chunks, war_bytes, war_inflight, war_late, war_noctx;   /* write after release, no re-registration (suspicious) */
    uint64_t rereg_chunks, rereg_bytes;                                              /* write after re-registration (normal) */
    uint64_t ev_forgot, ev_dropped, ev_redef;
    uint64_t sent, sent_queued, sent_ignored, sent_full;                             /* filled by the glue: op 2 forwarded to the library (switch on) and its answers */
    /* report state */
    uint32_t lines, sum_lines; uint64_t last_sum_key; int ring_dumped, truncated_said;
} HvWShadow;

static inline void hv_ws_lock(HvWShadow *w) { while (atomic_flag_test_and_set_explicit(&w->lk, memory_order_acquire)) {} }
static inline void hv_ws_unlock(HvWShadow *w) { atomic_flag_clear_explicit(&w->lk, memory_order_release); }

static inline HvWShadow *hv_ws_new(uint64_t now_ns) {
    HvWShadow *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->ring = calloc(HV_WS_RING, sizeof *w->ring); w->recs = calloc(HV_WS_RECS, sizeof *w->recs); w->hash = calloc(HV_WS_HASH, sizeof *w->hash);
    w->hflag = calloc(HV_WS_HASH, 1); w->fifo = calloc(HV_WS_MAXPAGES, sizeof *w->fifo);
    if (!w->ring || !w->recs || !w->hash || !w->hflag || !w->fifo) { free(w->ring); free(w->recs); free(w->hash); free(w->hflag); free(w->fifo); free(w); return NULL; }
    w->t0_ns = now_ns; w->cur = -1;
    return w;
}
static inline void hv_ws_free(HvWShadow *w) { if (!w) return; free(w->ring); free(w->recs); free(w->hash); free(w->hflag); free(w->fifo); free(w); }

static inline uint32_t hv_ws_home(uint32_t key) { return (key * 0x9e3779b1u) >> 15 & (HV_WS_HASH - 1u); }   /* 32 - 17 bits */
/* The slot of `page` (NULL if absent). With insert: a new slot is made when absent; pages beyond 2^32 - 2 are not tracked (counted page_out_of_range). */
static inline HvWsSlot *hv_ws_find(HvWShadow *w, uint64_t page, int insert) {
    if (page >= 0xfffffffeull) { if (insert) w->page_out_of_range++; return NULL; }
    uint32_t key = (uint32_t)page + 1u, i = hv_ws_home(key);
    for (uint32_t n = 0; n < HV_WS_HASH; n++, i = (i + 1u) & (HV_WS_HASH - 1u)) {
        if (w->hash[i].key == key) return &w->hash[i];
        if (!w->hash[i].key) { if (!insert) return NULL; w->hash[i].key = key; w->hash[i].seq = 0; w->hflag[i] = 0; w->hash_n++; return &w->hash[i]; }
    }
    return NULL;
}
/* delete slot i (backward shift: no tombstones, probe sequences stay intact) */
static inline void hv_ws_del(HvWShadow *w, uint32_t i) {
    const uint32_t mask = HV_WS_HASH - 1u;
    uint32_t j = i;
    for (;;) {
        j = (j + 1u) & mask;
        if (!w->hash[j].key) break;
        uint32_t k = hv_ws_home(w->hash[j].key);
        if ((j > i && (k <= i || k > j)) || (j < i && (k <= i && k > j))) { w->hash[i] = w->hash[j]; w->hflag[i] = w->hflag[j]; i = j; }
    }
    w->hash[i].key = 0; w->hash[i].seq = 0; w->hflag[i] = 0;
    w->hash_n--;
}
/* oldest insertion out. A fifo entry whose page was released again since (slot seq differs) is stale and dropped without counting. */
static inline void hv_ws_evict_one(HvWShadow *w) {
    HvWsFifo f = w->fifo[w->fifo_head % HV_WS_MAXPAGES]; w->fifo_head++;
    HvWsSlot *s = hv_ws_find(w, (uint64_t)f.key - 1u, 0);
    if (!s || s->seq != f.seq) return;
    uint32_t i = (uint32_t)(s - w->hash); const uint8_t fl = w->hflag[i];
    w->hash_evictions++;
    if (fl & 1u) w->evicted_rereg++; else if (!(fl >> 1)) w->evicted_unflagged++;
    if (f.seq > w->evicted_up_to_rec) w->evicted_up_to_rec = f.seq;
    hv_ws_del(w, i);
}
/* a page enters the released set (or is released again: newest record wins, and it becomes the youngest) */
static inline void hv_ws_put(HvWShadow *w, uint64_t page, uint32_t seq) {
    if (page >= 0xfffffffeull) { w->page_out_of_range++; return; }
    if (w->fifo_tail - w->fifo_head >= HV_WS_MAXPAGES) hv_ws_evict_one(w);   /* the queue holds at most MAXPAGES insertions (live or stale): the table never exceeds half full */
    HvWsSlot *s = hv_ws_find(w, page, 1);
    if (!s) return;
    s->seq = seq; w->hflag[s - w->hash] = 0;
    w->fifo[w->fifo_tail % HV_WS_MAXPAGES] = (HvWsFifo){ s->key, seq }; w->fifo_tail++;
}
static inline HvWsRec *hv_ws_rec_of(HvWShadow *w, uint32_t seq) { HvWsRec *r = &w->recs[seq % HV_WS_RECS]; return r->seq == seq ? r : NULL; }
static inline uint32_t *hv_ws_gen_slot(HvWShadow *w, uint32_t id) {
    HvWsIdGen *g = &w->idg[id & (HV_WS_IDS - 1u)];
    if (g->id != id) g->id = id, g->gen = 0;
    return &g->gen;
}

/* mapper op 2. pages: guest physical addresses of the mapping's present 16 KiB pages (may be NULL with n == 0 when the descriptor was not readable: counted rel_nodesc). down_gen: the library's last
   write-back generation now (0 unknown). */
static inline void hv_ws_release(HvWShadow *w, uint64_t now_ns, uint32_t map, uint64_t down_gen, const uint64_t *pages, uint32_t n) {
    hv_ws_lock(w);
    w->rel_events++;
    if (!n) w->rel_nodesc++;
    HvWsRec *r = &w->recs[(w->rec_seq + 1u) % HV_WS_RECS];
    memset(r, 0, sizeof *r);
    r->seq = ++w->rec_seq, r->map = map, r->mgen = *hv_ws_gen_slot(w, map), r->t_ns = now_ns, r->gen_at_rel = down_gen, r->npages = n, r->maps_at_rel = w->map_events;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t pg = pages[i] >> HV_WS_PAGE_SHIFT;
        if (r->nranges && r->rlo[r->nranges - 1u] + r->rn[r->nranges - 1u] == pg) r->rn[r->nranges - 1u]++;
        else if (r->nranges < HV_WS_RANGES) r->rlo[r->nranges] = pg, r->rn[r->nranges] = 1, r->nranges++;
        hv_ws_put(w, pg, r->seq);
    }
    w->rel_pages += n;
    w->cur = -1;   /* a store that follows is not part of the entry that was open before the release */
    hv_ws_unlock(w);
}

/* mapper op 1: a (re-)registration. */
static inline void hv_ws_map(HvWShadow *w, uint64_t now_ns, uint32_t map, const uint64_t *pages, uint32_t n) {
    (void)now_ns;
    hv_ws_lock(w);
    w->map_events++;
    (*hv_ws_gen_slot(w, map))++;
    for (uint32_t i = 0; i < n; i++) {
        HvWsSlot *s = hv_ws_find(w, pages[i] >> HV_WS_PAGE_SHIFT, 0);
        if (s && s->seq && !(w->hflag[s - w->hash] & 1u)) { w->hflag[s - w->hash] |= 1u; w->map_pages_rereg++; HvWsRec *r = hv_ws_rec_of(w, s->seq); if (r) r->rereg = 1; }
    }
    hv_ws_unlock(w);
}

/* the library's context of a store made inside a mapped write-back (NULL: none) */
typedef struct { uint32_t mapping, mgen, task, ref, ev; uint64_t wgen, gen, execs; } HvWsCtx;

static inline uint32_t hv_ws_write2(HvWShadow *w, uint64_t now_ns, uint64_t gpa, uint64_t len, const HvWsCtx *c, const HvWsTag *tag) {
    hv_ws_lock(w);
    w->writes++, w->bytes += len;
    HvWsTag tg; memset(&tg, 0, sizeof tg);
    if (tag) tg = *tag;
    if (tg.writer >= HV_WR_N) tg.writer = HV_WR_OTHER;
    if (!tg.writer && c) tg.writer = HV_WR_MAPPED_WB;   /* a library without the tag API still has the mapped write-back context */
    w->wr_n[tg.writer]++, w->wr_bytes[tg.writer] += len;
    uint32_t flags = c ? HV_WSF_CTX : 0, recseq = 0, rerg = 0, rec_lost = 0, page_hits = 0;
    uint64_t hit_page = 0; uint32_t new_viol = 0;
    HvWsRec *hit = NULL;
    if (len) {
        uint64_t p0 = gpa >> HV_WS_PAGE_SHIFT, p1 = (gpa + len - 1u) >> HV_WS_PAGE_SHIFT;
        if (p1 - p0 > 4u) p1 = p0 + 4u;
        if (w->hash_n)
            for (uint64_t pg = p0; pg <= p1; pg++) {
                HvWsSlot *s = hv_ws_find(w, pg, 0);
                if (!s || !s->seq) continue;
                HvWsRec *r = hv_ws_rec_of(w, s->seq);
                uint32_t lost = 0;
                if (!r) { r = &w->lost_rec; memset(r, 0, sizeof *r); r->seq = s->seq; r->maps_at_rel = w->map_events; lost = 1; }   /* the record was overwritten (256 kept): still a hit, without its details */
                uint8_t *fl = &w->hflag[s - w->hash];
                if (!(*fl & 1u)) { hit = r, recseq = r->seq, rerg = 0, rec_lost = lost, hit_page = pg; if ((*fl >> 1) < 127u) *fl = (uint8_t)(*fl + 2u); page_hits = *fl >> 1; break; }   /* a not re-registered page wins over a re-registered one of the same store */
                if (!hit) hit = r, recseq = r->seq, rerg = 1, rec_lost = lost, hit_page = pg;
            }
    }
    if (c) w->ctx_writes++; else w->noctx_writes++;
    if (c) { if (c->ev & 1u) w->ev_forgot++; if (c->ev & 2u) w->ev_dropped++; if (c->ev & 4u) w->ev_redef++; }
    int suspicious = 0;
    if (hit) {
        flags |= HV_WSF_RELEASED;
        if (rec_lost) w->hits_rec_lost++;
        if (rerg) { flags |= HV_WSF_REREG; w->rereg_chunks++, w->rereg_bytes += len; }
        else {
            suspicious = 1;
            w->war_chunks++, w->war_bytes += len, w->war_wr[tg.writer]++;
            if (c && c->gen && hit->gen_at_rel && c->gen <= hit->gen_at_rel) flags |= HV_WSF_INFLIGHT, w->war_inflight++;
            else if (c) flags |= HV_WSF_LATE, w->war_late++;
            else w->war_noctx++;
        }
    }
    /* ring: only stores inside a mapped write-back or touching a released page */
    if (c || hit) {
        HvWsEntry *e = w->cur >= 0 ? &w->ring[(uint64_t)w->cur % HV_WS_RING] : NULL;
        if (e && (!c || e->map != c->mapping || e->mgen != c->mgen || e->gen != c->gen || e->execs != c->execs || e->task != c->task || e->ref != c->ref || !(e->flags & HV_WSF_CTX))) e = NULL;
        if (e && !c) e = NULL;
        if (!e) {
            uint64_t idx = w->ring_n++;
            if (idx >= HV_WS_RING) w->ring_wraps++;
            e = &w->ring[idx % HV_WS_RING];
            memset(e, 0, sizeof *e);
            e->t_ns = now_ns, e->lo = gpa, e->hi = gpa + len, e->tag = tg;
            if (c) e->map = c->mapping, e->mgen = c->mgen, e->task = c->task, e->ref = c->ref, e->ev = c->ev, e->gen = c->gen, e->execs = c->execs, e->wgen = c->wgen;
            w->cur = c ? (int64_t)idx : -1;
        }
        if (gpa < e->lo) e->lo = gpa;
        if (gpa + len > e->hi) e->hi = gpa + len;
        e->bytes += len, e->nwr++;
        e->flags |= flags & ~HV_WSF_RELEASED;
        if (hit) { e->flags |= HV_WSF_RELEASED; e->rec = recseq; if (suspicious) e->rel_chunks++; }
        const int first_susp = suspicious && !(e->flags & HV_WSF_SUSP);
        if (suspicious) e->flags |= HV_WSF_SUSP;
        if (first_susp) w->war_groups++;
        if (first_susp && w->nviol < HV_WS_VIOL) {
            HvWsViol *v = &w->viol[w->nviol++]; new_viol = w->nviol;
            memset(v, 0, sizeof *v);
            v->t_ns = now_ns, v->gpa = gpa, v->len = (uint32_t)len, v->pend = w->probe_on ? 1u : 0u, v->rel_t_ns = hit->t_ns, v->rec = recseq, v->gen_at_rel = hit->gen_at_rel, v->inflight = (flags & HV_WSF_INFLIGHT) != 0, v->ctx = c != NULL;
            v->writer = tg.writer, v->tag = tg, v->page = hit_page, v->page_hits = page_hits, v->rec_lost = rec_lost, v->maps_since_rel = rec_lost ? ~0ull : w->map_events >= hit->maps_at_rel ? w->map_events - hit->maps_at_rel : 0;   /* ~0 = unknown (the record is gone) */
            if (c) v->map = c->mapping, v->mgen = c->mgen, v->task = c->task, v->ref = c->ref, v->gen = c->gen, v->execs = c->execs;
            { uint64_t pa = hit_page << HV_WS_PAGE_SHIFT, pb = pa + ((uint64_t)1 << HV_WS_PAGE_SHIFT), lo = gpa > pa ? gpa : pa, hi = gpa + len < pb ? gpa + len : pb;
              v->cmp_off = lo >= gpa ? lo - gpa : 0, v->cmp_len = hi > lo ? hi - lo : 0; }   /* only the bytes of this store that lie on the released page: a multi-page store must not charge the other pages' differences to it */
        }
    }
    hv_ws_unlock(w);
    return new_viol;
}
/* The content probe for one violation (the id hv_ws_write2 returned): the guest bytes `cur` as they are BEFORE the store, against the bytes `src` about to be stored. Read-only. The guest may write the page at
   the same time, so the numbers are a snapshot (no claim of consistency); `dump` (LAGFX_ARM64_WRITE_SHADOW_DUMP=1, diagnostics only) also keeps the first 32 bytes of the guest page. */
static inline uint64_t hv_ws_fnv(const uint8_t *p, uint64_t n) { uint64_t h = 1469598103934665603ull; for (uint64_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull; return h; }
static inline void hv_ws_viol_content(HvWShadow *w, uint32_t viol_id, const void *cur, const void *src, uint64_t wlen, int dump) {
    if (!w || !viol_id) return;
    struct timespec ts0, ts1; clock_gettime(CLOCK_MONOTONIC, &ts0);
    hv_ws_lock(w);
    HvWsViol *v = viol_id <= w->nviol ? &w->viol[viol_id - 1u] : NULL;
    uint64_t off = v ? v->cmp_off : 0, len = v ? v->cmp_len : 0;
    hv_ws_unlock(w);
    if (!v) return;
    uint64_t nd = 0, fd = ~0ull, ld = 0, zero = 1, hd = 0, hs = 0; int ok = cur && src && off + len <= wlen && len;
    if (ok) {
        const uint8_t *a = (const uint8_t *)cur + off, *b = (const uint8_t *)src + off;
        for (uint64_t i = 0; i < len; i++) { if (a[i]) zero = 0; if (a[i] != b[i]) { nd++; if (fd == ~0ull) fd = i; ld = i; } }
        hd = hv_ws_fnv(a, len), hs = hv_ws_fnv(b, len);
    }
    clock_gettime(CLOCK_MONOTONIC, &ts1);
    uint64_t probe_ns = (uint64_t)(ts1.tv_sec - ts0.tv_sec) * 1000000000ull + (uint64_t)(ts1.tv_nsec - ts0.tv_nsec);
    hv_ws_lock(w);
    v->cv = ok ? 1u : 0u, v->dst_zero = (uint32_t)zero, v->ndiff = nd, v->first_diff = fd == ~0ull ? 0 : fd, v->last_diff = ld, v->h_dst = hd, v->h_src = hs, v->probe_ns = probe_ns;
    if (ok && dump) { v->head_n = len < 32 ? (int)len : 32; memcpy(v->head, (const uint8_t *)cur + off, (size_t)v->head_n); }
    v->pend = ok ? 2u : 3u;   /* READY, or SKIPPED (no readable range): the report may print it now */
    hv_ws_unlock(w);
}
/* the library's origin record for one violation (call it BEFORE hv_ws_viol_content: that one lets the report print the violation) */
static inline void hv_ws_viol_origin(HvWShadow *w, uint32_t viol_id, const HvWsOrigin *o) {
    if (!w || !viol_id || !o) return;
    hv_ws_lock(w);
    if (viol_id <= w->nviol) { HvWsViol *v = &w->viol[viol_id - 1u]; v->org = *o, v->org_have = 1; }
    hv_ws_unlock(w);
}
static inline void hv_ws_write(HvWShadow *w, uint64_t now_ns, uint64_t gpa, uint64_t len, const HvWsCtx *c) { hv_ws_write2(w, now_ns, gpa, len, c, NULL); }

/* ---- report ---- */
static inline int hv_ws_emit(HvWShadow *w, char *out, size_t cap, size_t *len, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
static inline int hv_ws_emit(HvWShadow *w, char *out, size_t cap, size_t *len, const char *fmt, ...) {
    if (w->lines >= HV_WS_LINES) {
        if (!w->truncated_said && *len + 60 < cap) { w->truncated_said = 1; *len += (size_t)snprintf(out + *len, cap - *len, "g7-wshadow-truncated: line budget %u reached\n", (unsigned)HV_WS_LINES); }
        return 0;
    }
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(out + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *len) { out[*len] = 0; return 0; }   /* does not fit: dropped whole, never cut */
    *len += (size_t)n; w->lines++;
    return 1;
}
static inline double hv_ws_s(const HvWShadow *w, uint64_t t) { return t >= w->t0_ns ? (double)(t - w->t0_ns) / 1e9 : 0.0; }

static inline void hv_ws_rec_line(HvWShadow *w, char *out, size_t cap, size_t *len, const HvWsRec *r) {
    char rg[240]; size_t o = 0; rg[0] = 0;
    for (uint32_t i = 0; i < r->nranges && o + 40 < sizeof rg; i++)
        o += (size_t)snprintf(rg + o, sizeof rg - o, "%s0x%llx+%llu", i ? "," : "", (unsigned long long)(r->rlo[i] << HV_WS_PAGE_SHIFT), (unsigned long long)r->rn[i]);
    hv_ws_emit(w, out, cap, len, "g7-wshadow-release: rec=%u t=+%.3fs map=%u gen=%u down_gen=%llu pages=%u runs=%u%s ranges_16k=%s reregistered=%u\n", r->seq, hv_ws_s(w, r->t_ns), r->map, r->mgen, (unsigned long long)r->gen_at_rel,
               r->npages, r->nranges, r->nranges >= HV_WS_RANGES ? "+" : "", rg[0] ? rg : "none", r->rereg);
}
static inline void hv_ws_ent_line(HvWShadow *w, char *out, size_t cap, size_t *len, const HvWsEntry *e, uint64_t idx) {
    hv_ws_emit(w, out, cap, len, "g7-wshadow-ring: i=%llu t=+%.3fs gpa=0x%llx-0x%llx bytes=%llu stores=%u map=%u gen=%u task=%u ref=%u exec=%llu wb_gen=%llu ev=%u released=%d rereg=%d inflight=%d rel_chunks=%llu rec=%u writer=%s w_task=%u w_ref=%u w_kind=%s w_obj=0x%llx w_len=%llu w_off=%llu\n", (unsigned long long)idx,
               hv_ws_s(w, e->t_ns), (unsigned long long)e->lo, (unsigned long long)e->hi, (unsigned long long)e->bytes, e->nwr, e->map, e->mgen, e->task, e->ref, (unsigned long long)e->execs, (unsigned long long)e->gen, e->ev,
               !!(e->flags & HV_WSF_RELEASED), !!(e->flags & HV_WSF_REREG), !!(e->flags & HV_WSF_INFLIGHT), (unsigned long long)e->rel_chunks, e->rec,
               hv_ws_writer_name[e->tag.writer < HV_WR_N ? e->tag.writer : HV_WR_OTHER], e->tag.task, e->tag.ref, hv_ws_kind_name[e->tag.kind & 3u], (unsigned long long)e->tag.obj, (unsigned long long)e->tag.length, (unsigned long long)e->tag.off);
}

/* Appends the new lines since the last call (a summary line when the counters changed, new release records, new violations, and the last 24 ring entries once at the first violation and once at `final`) to out.
   Returns the number of bytes appended (out stays NUL terminated). */
static inline size_t hv_ws_report(HvWShadow *w, uint64_t now_ns, char *out, size_t cap, int final) {
    size_t len = 0;
    if (!w || !out || cap < 256) return 0;
    out[0] = 0;
    hv_ws_lock(w);
    uint64_t key = w->writes ^ (w->rel_events << 40) ^ (w->map_events << 48) ^ (w->war_chunks << 20) ^ w->rereg_chunks ^ (w->hash_evictions << 8);
    if ((key != w->last_sum_key || final) && (w->sum_lines < 100u || final)) {
        w->last_sum_key = key; w->sum_lines++;
        char wbw[320], warw[320]; size_t o1 = 0, o2 = 0; wbw[0] = warw[0] = 0;
        for (uint32_t k = 0; k < HV_WR_N; k++) {
            o1 += (size_t)snprintf(wbw + o1, sizeof wbw - o1, "%s%s:%llu", k ? "," : "", hv_ws_writer_name[k], (unsigned long long)w->wr_n[k]);
            o2 += (size_t)snprintf(warw + o2, sizeof warw - o2, "%s%s:%llu", k ? "," : "", hv_ws_writer_name[k], (unsigned long long)w->war_wr[k]);
        }
        hv_ws_emit(w, out, cap, &len, "g7-wshadow: t=+%.3fs final=%d writes=%llu bytes=%llu ctx_writes=%llu noctx_writes=%llu ring=%llu/%u wraps=%llu releases=%llu release_nodesc=%llu release_pages=%llu maps=%llu "
                   "write_after_release=%llu write_after_release_bytes=%llu write_after_release_groups=%llu after_release_inflight=%llu after_release_late=%llu after_release_noctx=%llu after_reregistration=%llu after_reregistration_bytes=%llu "
                   "pages_reregistered=%llu ev_obj_removed=%llu ev_task_dropped=%llu ev_redefined=%llu hash_resets=%llu sent_release=%llu sent_queued=%llu sent_ignored=%llu sent_full=%llu "
                   "hash_live=%u hash_cap=%u hash_evictions=%llu evicted_unflagged=%llu evicted_reregistered=%llu evicted_up_to_rec=%u page_out_of_range=%llu hits_rec_lost=%llu writes_by_writer=%s war_by_writer=%s\n",
                   hv_ws_s(w, now_ns), final ? 1 : 0, (unsigned long long)w->writes, (unsigned long long)w->bytes, (unsigned long long)w->ctx_writes, (unsigned long long)w->noctx_writes,
                   (unsigned long long)(w->ring_n < HV_WS_RING ? w->ring_n : HV_WS_RING), HV_WS_RING, (unsigned long long)w->ring_wraps, (unsigned long long)w->rel_events, (unsigned long long)w->rel_nodesc,
                   (unsigned long long)w->rel_pages, (unsigned long long)w->map_events, (unsigned long long)w->war_chunks, (unsigned long long)w->war_bytes, (unsigned long long)w->war_groups,
                   (unsigned long long)w->war_inflight, (unsigned long long)w->war_late, (unsigned long long)w->war_noctx, (unsigned long long)w->rereg_chunks, (unsigned long long)w->rereg_bytes,
                   (unsigned long long)w->map_pages_rereg, (unsigned long long)w->ev_forgot, (unsigned long long)w->ev_dropped, (unsigned long long)w->ev_redef, (unsigned long long)w->hash_resets,
                   (unsigned long long)w->sent, (unsigned long long)w->sent_queued, (unsigned long long)w->sent_ignored, (unsigned long long)w->sent_full,
                   w->hash_n, HV_WS_MAXPAGES, (unsigned long long)w->hash_evictions, (unsigned long long)w->evicted_unflagged, (unsigned long long)w->evicted_rereg, w->evicted_up_to_rec, (unsigned long long)w->page_out_of_range,
                   (unsigned long long)w->hits_rec_lost, wbw, warw);
    }
    /* release records: the first 24 as they appear, and any record a violation names */
    for (uint32_t s = w->rec_printed + 1u; s <= w->rec_seq && s <= 24u; s++) { HvWsRec *r = hv_ws_rec_of(w, s); if (r) hv_ws_rec_line(w, out, cap, &len, r); w->rec_printed = s; }
    for (; w->viol_printed < w->nviol; w->viol_printed++) {
        const HvWsViol *v = &w->viol[w->viol_printed];
        if (v->pend == 1u && !final) break;   /* its probe has not finished: held back for the next report (the final report prints it as probe=0 pending=1) */
        if (v->rec > 24u) { HvWsRec *r = hv_ws_rec_of(w, v->rec); if (r) hv_ws_rec_line(w, out, cap, &len, r); }
        char headhex[72]; headhex[0] = 0; if (v->head_n) { for (int hi = 0; hi < v->head_n && hi < 32; hi++) snprintf(headhex + hi * 2, 3, "%02x", v->head[hi]); } else snprintf(headhex, sizeof headhex, "-");
        int later = -1;   /* the page is still in the released set: 1 registered again since (op 1), 0 not; -1 evicted (unknown) */
        { HvWsSlot *sl = v->page || v->gpa ? hv_ws_find(w, v->page, 0) : NULL; if (sl) later = w->hflag[sl - w->hash] & 1u; }
        hv_ws_emit(w, out, cap, &len, "g7-wshadow-violation: n=%u kind=write_after_release_no_reregistration t=+%.3fs after_release_ms=%.3f gpa=0x%llx len=%u map=%u gen=%u task=%u ref=%u exec=%llu wb_gen=%llu gen_at_release=%llu in_flight=%d ctx=%d rec=%u "
                   "writer=%s w_task=%u w_ref=%u w_kind=%s w_obj=0x%llx w_len=%llu w_off=%llu page=0x%llx page_hits=%u maps_since_release=%lld page_reregistered_later=%d rec_lost=%u mono_ms=%.3f probe=%u pending=%u probe_ns=%llu cur_zero=%u cmp_off=%llu cmp_len=%llu ndiff=%llu first_diff=%llu last_diff=%llu cur_fnv=%016llx src_fnv=%016llx cur_head=%s\n",
                   w->viol_printed + 1u, hv_ws_s(w, v->t_ns), v->rec_lost ? -1.0 : v->t_ns >= v->rel_t_ns ? (double)(v->t_ns - v->rel_t_ns) / 1e6 : 0.0, (unsigned long long)v->gpa, v->len, v->map, v->mgen, v->task, v->ref,
                   (unsigned long long)v->execs, (unsigned long long)v->gen, (unsigned long long)v->gen_at_rel, v->inflight, v->ctx, v->rec,
                   hv_ws_writer_name[v->writer < HV_WR_N ? v->writer : HV_WR_OTHER], v->tag.task, v->tag.ref, hv_ws_kind_name[v->tag.kind & 3u], (unsigned long long)v->tag.obj, (unsigned long long)v->tag.length, (unsigned long long)v->tag.off,
                   (unsigned long long)(v->page << HV_WS_PAGE_SHIFT), v->page_hits, v->rec_lost ? -1ll : (long long)v->maps_since_rel, later, v->rec_lost,
                   (double)v->t_ns / 1e6, v->cv, v->pend == 1u, (unsigned long long)v->probe_ns, v->dst_zero, (unsigned long long)v->cmp_off, (unsigned long long)v->cmp_len, (unsigned long long)v->ndiff, (unsigned long long)v->first_diff, (unsigned long long)v->last_diff, (unsigned long long)v->h_dst, (unsigned long long)v->h_src, headhex);
        if (v->org_have) {   /* released_after_upload=0: the library read this page from the guest AFTER the release, so the page already belonged to the object by then (reuse); 1: its copy is older than the release */
            const HvWsOrigin *o = &v->org; const int up = o->cls != 0 && o->up_ns;
            hv_ws_emit(w, out, cap, &len, "g7-wshadow-origin: n=%u cls=%s w_task=%u w_ref=%u obj_gen=%llu recreated=%u root_pfn=0x%llx va=0x%llx up_n=%u up_gpa=0x%llx wb_gpa=0x%llx page_moved=%u released_after_upload=%d up_age_ms=%.3f up_minus_release_ms=%.3f gpu_wr=%llu up_mono_ms=%.3f up_hash=%016llx cur_hash=%016llx src_hash=%016llx\n",
                       w->viol_printed + 1u, hv_ws_origin_name[o->cls < 7u ? o->cls : 0u], v->tag.task, v->tag.ref, (unsigned long long)o->obj_gen, o->recreated, (unsigned long long)o->root_pfn, (unsigned long long)o->va, o->up_n, (unsigned long long)o->up_gpa, (unsigned long long)o->wb_gpa, o->page_moved,
                       !up || v->rec_lost ? -1 : v->rel_t_ns > o->up_ns, up ? ((double)v->t_ns - (double)o->up_ns) / 1e6 : -1.0, !up || v->rec_lost ? 0.0 : ((double)o->up_ns - (double)v->rel_t_ns) / 1e6, (unsigned long long)o->gpu_wr, (double)o->up_ns / 1e6,
                       (unsigned long long)o->up_hash, (unsigned long long)o->cur_hash, (unsigned long long)o->src_hash);
        }
    }
    if (w->ring_n && ((w->nviol && w->ring_dumped == 0) || (final && w->ring_dumped < 2))) {   /* the last 24 ring entries: once at the first violation, once at the end */
        uint64_t n = w->ring_n < 24u ? w->ring_n : 24u;
        for (uint64_t i = w->ring_n - n; i < w->ring_n; i++) hv_ws_ent_line(w, out, cap, &len, &w->ring[i % HV_WS_RING], i);
        w->ring_dumped = final ? 2 : 1;
    }
    hv_ws_unlock(w);
    return len;
}

#endif
