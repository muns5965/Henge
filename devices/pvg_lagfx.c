#ifdef HV_WITH_LAGFX
#include "pvg_lagfx.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libapplegfx-vulkan.h"
#include "pvg_wshadow.h"
#include "poll_limit.h"
#include "hv_wbguard.h"
#include "hv_lockstat.h"
#include "machine.h"
#include "vm.h"

/* lagfx_device_new_v2() / lagfx_abi_version() exist only in libraries that implement lagfx_device_ext_t. The original lagfx_device_new ignores the ext, so
   against an older library the ARM64 protocol / 16 KiB ring settings would be lost silently (x86, 4 KiB); refuse that instead. Weak references, so this file
   also links (and then refuses at run time) against such a library. */
#pragma weak lagfx_abi_version
#pragma weak lagfx_device_new_v2
/* lagfx_arm64_mapping_released() / lagfx_arm64_write_context() / lagfx_arm64_down_gen(): the mapped-surface release switch (LAGFX_ARM64_MAPPED_RELEASE=1) and the write-shadow ledger's context
   (LAGFX_ARM64_WRITE_SHADOW=1). Newer libraries only (LAGFX_HAVE_MAPPING_RELEASED in the header): weak, absent = nothing is forwarded / the ledger has no context. */
#ifndef LAGFX_HAVE_MAPPING_RELEASED   /* the library header predates the functions (the CI pin): declared here, weak */
typedef struct lagfx_arm64_write_ctx { uint32_t mapping, mgen, task, ref, ev; uint64_t wgen, gen, execs; } lagfx_arm64_write_ctx_t;
extern int lagfx_arm64_mapping_released(lagfx_device_t *device, uint32_t mapping_id);
extern int lagfx_arm64_write_context(lagfx_arm64_write_ctx_t *out);
extern uint64_t lagfx_arm64_down_gen(lagfx_device_t *device);
#endif
/* lagfx_arm64_write_tag() / lagfx_arm64_write_tag_enable(): WHICH library code path is inside write_memory (task_write, sync_to_guest, info_reply, stamp, display, mapped_wb, ring, other), for the ledger's writer field. Weak, absent = "untagged". */
#ifndef LAGFX_HAVE_WRITE_TAG
typedef struct lagfx_arm64_write_tag { uint32_t writer, task, ref, kind; uint64_t obj, length, off; } lagfx_arm64_write_tag_t;
extern int lagfx_arm64_write_tag(lagfx_arm64_write_tag_t *out);
extern void lagfx_arm64_write_tag_enable(int on);
#endif
/* lagfx_arm64_write_origin() / _enable(): where the bytes of a task object's store came from (last upload: physical page, time, hash; class of the comparison), for the g7-wshadow-origin line. Weak, absent = no line. */
#ifndef LAGFX_HAVE_WRITE_ORIGIN
typedef struct lagfx_arm64_write_origin { uint32_t cls, up_n, recreated, page_moved; uint64_t obj_gen, root_pfn, va, up_gpa, wb_gpa, up_ns, now_ns, gpu_wr, up_hash, cur_hash, src_hash; } lagfx_arm64_write_origin_t;
extern int lagfx_arm64_write_origin(lagfx_arm64_write_origin_t *out);
extern void lagfx_arm64_write_origin_enable(int on);
#endif
#pragma weak lagfx_arm64_write_origin
#pragma weak lagfx_arm64_write_origin_enable
#pragma weak lagfx_arm64_mapping_released
#pragma weak lagfx_arm64_write_context
#pragma weak lagfx_arm64_down_gen
#pragma weak lagfx_arm64_write_tag
#pragma weak lagfx_arm64_write_tag_enable
/* lagfx_device_gpu_lost(): 1 once the library's Vulkan device is latched lost (VK_ERROR_DEVICE_LOST or a fence that never signals). Newer libraries only: weak, absent = never lost as far as the display policy knows. */
extern int lagfx_device_gpu_lost(lagfx_device_t *device) __attribute__((weak));

/* lagfx_device_take_display_bits(): the guest's ISR read (register 0x1014) without the library lock: ONE atomic exchange-and-clear of the display cause bits (+ relaxed counters), nothing else.
   lagfx_mmio_read(0x1014) does the same exchange but also runs lagfx_diag_mmio (periodic statistics that read library state a drain is changing), which is why the glue cannot call it without lagfx_mu.
   Newer libraries only: weak, absent = every 0x1014 read keeps taking lagfx_mu (old behaviour). Only matters with G7_LOCK_NARROW bit 2 (the default path holds dev_mu around the access anyway). */
extern uint32_t lagfx_device_take_display_bits(lagfx_device_t *device) __attribute__((weak));
static atomic_int s_isr_lockfree = -1;   /* -1 unread; HV_LAGFX_ISR_LOCKFREE / G7_LAGFX_ISR_LOCKFREE=0 turns the lock-free ISR read off (A/B on a device) */
static int pvg_isr_lockfree(void) {
    int v = atomic_load_explicit(&s_isr_lockfree, memory_order_relaxed);
    if (v < 0) { v = lagfx_device_take_display_bits && hv_lk_env_flag("HV_LAGFX_ISR_LOCKFREE", "G7_LAGFX_ISR_LOCKFREE", 1) != 0; atomic_store_explicit(&s_isr_lockfree, v, memory_order_relaxed); }
    return v;
}

/* lagfx_device_perf_snapshot(): lock-free counter snapshot (include/libapplegfx-vulkan.h). Newer libraries only: weak, absent = the perf columns stay empty. */
extern int lagfx_device_perf_snapshot(lagfx_device_t *device, lagfx_perf_snapshot_t *out) __attribute__((weak));
/* lagfx_device_wb_audit_json(): the write-back audit summary as one JSON object (lock-free, bounded). Newer libraries only: weak, absent = no audit file. */
extern size_t lagfx_device_wb_audit_json(lagfx_device_t *device, char *buf, size_t cap) __attribute__((weak));
#define HV_WBA_JSON_CAP 12288
static char s_wba_final[HV_WBA_JSON_CAP]; static size_t s_wba_final_len; static atomic_int s_wba_final_ok; static HvPvgLagfx *s_wba_final_g;
/* lagfx_device_poll_completions_ex(): retire-only poll (LAGFX_POLL_NO_REDRIVE) for the tick under G7_LOCK_NARROW bit 2. Newer libraries only: weak, absent = the tick keeps the full poll (old behaviour). */
#ifndef LAGFX_POLL_NO_REDRIVE   /* the library header predates the function (the CI pin): declare it here, weak, so this file still builds and the worker simply stays off */
#define LAGFX_POLL_NO_REDRIVE 1u
extern size_t lagfx_device_poll_completions_ex(lagfx_device_t *device, uint32_t flags, uint32_t *held_out);
#endif
#pragma weak lagfx_device_poll_completions_ex
/* The reading hv_pvg_lagfx_perf returns after destroy (the glue struct outlives the device on purpose; one device per process, a second device would just replace it). Written once by the destroying thread
   before s_perf_final_ok is set (release), read after an acquire load. */
static struct { HvPvgLagfx *g; HvPvgLagfxPerf v; } s_perf_final;
static atomic_int s_perf_final_ok;
static void perf_map(const lagfx_perf_snapshot_t *s, HvPvgLagfxPerf *o);
static void rd_start(HvPvgLagfx *g);
static int g_catchup(HvPvgLagfx *g);

#define HV_PVG_LAGFX_POLL_MIN_NS 1000000ll   /* completions are polled at most once per millisecond */
typedef struct { atomic_ullong n, waited, wait_ns, wait_max_ns; } LagfxWaitStat;
struct HvPvgLagfx {
    HvMachine *m;
    HvGic *gic;
    int gfx_irq;
    lagfx_device_t *dev;
    char *error;
    void (*display_hook)(void *opaque, const uint32_t *cmd, uint32_t len);
    void *display_opaque;
    const uint8_t *(*surface_hook)(void *opaque, uint32_t mapping);
    void *surface_opaque;
    atomic_int closing;     /* set once by destroy; checked with sequentially consistent loads */
    atomic_llong last_completion_poll_ns;   /* CLOCK_MONOTONIC ns of the last lagfx_device_poll_completions() made by the tick (rate limit, see hv_pvg_lagfx_poll) */
    atomic_int inflight;   /* threads currently inside a library call made through this glue (MMIO from a vCPU, the tick, the exit handler) */
    /* lagfx_mu: the library's own serialisation (see "Lock order" below). Recursive: a shell callback that re-enters the library on the same thread (doorbell read -> poll) is allowed. */
    pthread_mutex_t mu;
    int depth;              /* recursion depth; touched only by the owner of mu */
    HvWbGuard *wbg;         /* optional (frame pump narrow path): see core/hv_wbguard.h; written only with mu held */
    void (*lost_hook)(void *opaque);   /* the GPU was latched lost (once, from the first tick that sees it) */
    void *lost_opaque;
    atomic_int lost_seen;
    HvWShadow *ws;          /* LAGFX_ARM64_WRITE_SHADOW=1 only (read-only ledger, devices/pvg_wshadow.h); NULL otherwise: cb_write_memory then pays one pointer test */
    int rel_on;             /* LAGFX_ARM64_MAPPED_RELEASE=1 (read once at create): mapper op 2 is forwarded to the library */
    atomic_int poll_owed;   /* a tick could not take mu: a poll is owed (the next tick or the next lock holder pays it) */
    /* Redrive worker (only with G7_LOCK_NARROW bit 2 and a library that has lagfx_device_poll_completions_ex): the tick retires FINISHED work only and, when a held ring command is left,
       hands the redrive (submit + bounded fence wait + write-back + stamp) to this thread, which takes lagfx_mu BLOCKING and never holds dev_mu. See design doc section 10. */
    int rd_on;              /* worker running (set once in create, read-only afterwards) */
    pthread_t rd_thr;
    pthread_mutex_t rd_mu;  /* leaf lock: protects rd_flag and the condition variable only; nothing else is taken while it is held */
    pthread_cond_t rd_cv;
    int rd_flag;            /* a redrive is owed (under rd_mu) */
    atomic_ullong st_rd_defer, st_rd_run, st_rd_catchup;
    /* statistics (relaxed): mu acquisitions / contended, longest hold and wait; tick polls tried / skipped, the longest run of consecutive skips and the longest time without a completed poll */
    atomic_ullong st_acq, st_contended, st_wait_ns, st_wait_max_ns, st_hold_max_ns;
    atomic_ullong st_try, st_skip, st_skip_run, st_skip_run_max, st_gap_max_ns, st_catchup, st_polls;
    atomic_llong last_poll_done_ns;
    /* per-register read statistics of the two guest reads that can wait for a drain (relaxed atomics, no lock): 0x1018 (stamp / status bitmask) and 0x100c (root read pointer).
       wait = time blocked on lagfx_mu only (0 when it was free); with the gfx window under dev_mu (default) the vCPU waited for dev_mu first and that wait is NOT here (see g7-lock). */
    LagfxWaitStat rd_1018, rd_100c;
    /* the same accounting for every OTHER gfx-window access (with G7_LOCK_NARROW bit 2 all of them block on lagfx_mu during a drain / fence wait): the ISR read 0x1014, the doorbell
       writes 0x1008 / 0x1020, every other read, every other write. Appended to the g7-lagfx-mu line after rd_run. */
    LagfxWaitStat rd_1014, wr_db, rd_other, wr_other;
    uint64_t hold_t0;       /* owner only */
    /* write-back diff (G7_LAGFX_WB_DIFF=1, default off): bulk write_memory calls seen / bytes in them / bytes NOT stored because the guest already held exactly those bytes. Written under lagfx_mu (the library's write_memory runs with it held), relaxed. */
    atomic_ullong st_wbd_calls, st_wbd_bytes, st_wbd_skipped;
};

/* Lock order (the one deadlock risk of this file; read before changing anything here).
     dev_mu (HvMachine device lock, recursive)  and  lagfx_mu (g->mu, recursive, the library's own lock).
   Allowed nesting: lagfx_mu -> dev_mu (a library callback that needs pvg_lite state: the display and surface hooks) and dev_mu -> lagfx_mu ONLY through TRYLOCK (the tick's poll).
   Never: a BLOCKING lagfx_mu acquisition while dev_mu is held by another path. With the gfx window under dev_mu (default, HV_LOCK_NARROW bit 2 off) every blocking entry is already
   under dev_mu, so the order is dev_mu -> lagfx_mu everywhere and a thread waiting for dev_mu never holds lagfx_mu (except recursively, when it already owns dev_mu): no cycle.
   With the window self-locked (bit 2) the entries take lagfx_mu only, the hooks take dev_mu inside it, and the only dev_mu -> lagfx_mu path is the tick's trylock, which never waits.
   Library calls that take NO lagfx_mu at all: signal_display (one atomic OR), gpu_lost (one atomic load), root_ptrs (diagnostic reads, may be a moment old), at-exit statistics.
   Shell callbacks made WITH lagfx_mu held: read/write_memory, create/destroy/map/unmap, raise_interrupt (hv_gicv3_pend: the GIC's own lock only), display_command and get_surface_desc
   (both go through pvg_lite.c, which takes dev_mu for them and copies what it returns).
   The section end (outermost unlock) closes the write-back group of core/hv_wbguard.h while still holding the lock. */
static inline uint64_t g_now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec; }
/* atomic maximum (CAS): several threads update the same maximum WITHOUT a common lock (hold max after the unlock, the per-class wait maxima after the unlock, the tick's skip run); a plain load-compare-store would let a smaller value overwrite a larger one */
static inline void st_max(atomic_ullong *a, uint64_t v) {
    unsigned long long cur = atomic_load_explicit(a, memory_order_relaxed);
    while (v > cur && !atomic_compare_exchange_weak_explicit(a, &cur, v, memory_order_relaxed, memory_order_relaxed)) {}
}
static void g_took(HvPvgLagfx *g, int contended, uint64_t wait_ns) {
    if (g->depth++ > 0) return;
    atomic_fetch_add_explicit(&g->st_acq, 1, memory_order_relaxed);
    if (contended) { atomic_fetch_add_explicit(&g->st_contended, 1, memory_order_relaxed); atomic_fetch_add_explicit(&g->st_wait_ns, wait_ns, memory_order_relaxed); st_max(&g->st_wait_max_ns, wait_ns); }
    g->hold_t0 = g_now();
}
/* returns the time this call was blocked on lagfx_mu in ns (0: free at once, or already owned by this thread) */
static uint64_t g_lock(HvPvgLagfx *g) {
    if (pthread_mutex_trylock(&g->mu) == 0) { g_took(g, 0, 0); return 0; }
    uint64_t t0 = g_now();
    pthread_mutex_lock(&g->mu);
    uint64_t w = g_now() - t0;
    g_took(g, 1, w);
    return w;
}
static bool g_trylock(HvPvgLagfx *g) {
    if (pthread_mutex_trylock(&g->mu) != 0) return false;
    g_took(g, 0, 0);
    return true;
}
static void g_unlock(HvPvgLagfx *g) {
    int outer = --g->depth == 0;
    uint64_t held = 0;
    if (outer) {
        hv_wbg_section_end(g->wbg);   /* still the owner: the next lock holder cannot have written in between */
        held = g_now() - g->hold_t0;  /* the hold ends HERE, inside the critical section, exactly as before 0af5e54: a thread preempted after the unlock must not show up as lock hold time */
    }
    pthread_mutex_unlock(&g->mu);
    if (outer) st_max(&g->st_hold_max_ns, held);   /* only the max compare / store is outside the lock (an atomic max, see st_max) */
}

/* Teardown guard. A vCPU thread can be inside lagfx_mmio_write() (and the library inside one of this file's callbacks) while another thread destroys the
   device. enter() refuses once closing is set; destroy() sets closing, then waits (bounded) for the threads already inside. If they do not leave in time the
   device is LEAKED, never freed under them. The glue struct itself is never freed (about 100 bytes): a thread that read the pointer just before destroy must still be able
   to look at `closing` without touching freed memory. */
static bool g_enter(HvPvgLagfx *g) {
    if (!g || atomic_load(&g->closing)) return false;
    atomic_fetch_add(&g->inflight, 1);
    if (atomic_load(&g->closing)) { atomic_fetch_sub(&g->inflight, 1); return false; }   /* destroy started between the check and the increment: it may already have freed the device, never touched here */
    if (!g->dev) { atomic_fetch_sub(&g->inflight, 1); return false; }   /* (dev is only cleared after closing is set and inflight drained) */
    return true;
}
static void g_leave(HvPvgLagfx *g) { atomic_fetch_sub(&g->inflight, 1); }
static HvPvgLagfx *s_lost_g;   /* the glue the display policy's GPU-lost probe asks (set at create, cleared at destroy; g itself is never freed) */
static int pvg_lagfx_gpu_lost(void) {
    HvPvgLagfx *g = __atomic_load_n(&s_lost_g, __ATOMIC_ACQUIRE); int r = 0;
    if (g && lagfx_device_gpu_lost && g_enter(g)) { r = lagfx_device_gpu_lost(g->dev) != 0; g_leave(g); }
    return r;
}

/* Guest memory is reached with the address the library computed, unchanged. (An earlier version added the RAM base to any address below it; the
   rings turned out to be 16 KiB-page numbers, so that read the wrong memory.) A failed lookup is logged a few times, with the first bytes at "address +
   RAM base" for comparison only: nothing is read from or written to that address on the real path. */
#define LAGFX_RAM_BASE 0x70000000ull
static void *lagfx_ptr(HvPvgLagfx *g, uint64_t gpa, uint64_t length, uint64_t *used) {
    void *p = hv_phys_ptr(g->m, gpa, length);
    *used = gpa;
    if (p) return p;
    static int failed;
    if (failed < 16) {
        failed++;
        const uint8_t *alt = gpa < LAGFX_RAM_BASE ? hv_phys_ptr(g->m, gpa + LAGFX_RAM_BASE, length < 16 ? length : 16) : NULL;
        fprintf(stderr, "hengevm: lagfx: gpa %#llx len %llu: no RAM there", (unsigned long long)gpa, (unsigned long long)length);
        if (alt) {
            fprintf(stderr, " (for comparison only, at %#llx:", (unsigned long long)(gpa + LAGFX_RAM_BASE));
            for (uint64_t i = 0; i < (length < 16 ? length : 16); i++) fprintf(stderr, " %02x", alt[i]);
            fputc(')', stderr);
        }
        fputc('\n', stderr);
    }
    return NULL;
}

/* Guest memory is reached through hv_phys_ptr(): a host pointer, or NULL for an address with no RAM behind it (or one that crosses the end of a region). */
static bool cb_read_memory(void *opaque, uint64_t gpa, uint64_t length, void *dst) {
    HvPvgLagfx *g = opaque;
    if (!dst || length == 0) return length == 0;
    uint64_t used;
    const void *src = lagfx_ptr(g, gpa, length, &used);
    if (!src) return false;
    memcpy(dst, src, length);
    return true;
}

/* G7_LAGFX_WB_DIFF=1 (default OFF): a bulk write-back copies only the 4 KiB chunks whose bytes differ from what the guest already holds. The same bytes written again (the library writes back a surface per exec / per swap; the
   same swap can be written back more than once) cost a read-compare instead of a store: no dirty cache lines, no write-back group opened (so a frame pump copy in flight is not discarded for nothing), no hv_dma_written.
   Same final bytes as the plain copy (the harness checks it byte for byte); the only difference is when a guest CPU rewrites those bytes between the compare and the store (a race the plain copy has too: the order of two
   unsynchronised writers). Stamp cells (4 bytes) and every write below one chunk take the plain path. */
#define HV_WBD_CHUNK 4096u
static atomic_int s_wb_diff = -1;
static int pvg_wb_diff(void) {
    int v = atomic_load_explicit(&s_wb_diff, memory_order_relaxed);
    if (v < 0) { v = hv_lk_env_flag("HV_LAGFX_WB_DIFF", "G7_LAGFX_WB_DIFF", 0) != 0; atomic_store_explicit(&s_wb_diff, v, memory_order_relaxed); }
    return v;
}
static void wb_diff_copy(HvPvgLagfx *g, void *dst_, const void *src_, uint64_t used, uint64_t length) {
    uint8_t *dst = dst_; const uint8_t *src = src_;
    uint64_t run = 0, run_len = 0, skipped = 0; int opened = 0;
    for (uint64_t off = 0; off < length; off += HV_WBD_CHUNK) {
        uint64_t n = length - off < HV_WBD_CHUNK ? length - off : HV_WBD_CHUNK;
        if (memcmp(dst + off, src + off, n) == 0) {
            skipped += n;
            if (run_len) { hv_dma_written(g->m, used + run, run_len); run_len = 0; }
            continue;
        }
        if (!opened) { hv_wbg_write(g->wbg, length); opened = 1; }   /* the group opens before the first store, exactly as the plain path opens it before its only store */
        memcpy(dst + off, src + off, n);
        if (!run_len) run = off;
        run_len += n;
    }
    if (run_len) hv_dma_written(g->m, used + run, run_len);
    atomic_fetch_add_explicit(&g->st_wbd_calls, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&g->st_wbd_bytes, length, memory_order_relaxed);
    atomic_fetch_add_explicit(&g->st_wbd_skipped, skipped, memory_order_relaxed);
}

/* ---- LAGFX_ARM64_WRITE_SHADOW=1 (default off): the write-shadow ledger, and the mapper events (op 1 / op 2) that feed it and the library's release switch. See devices/pvg_wshadow.h. ---- */
static int env_exact_one(const char *name) { const char *e = getenv(name); return e && e[0] == '1' && e[1] == 0; }
static void ws_note_write(HvPvgLagfx *g, uint64_t gpa, uint64_t length, const void *cur, const void *src) {
    HvWsCtx c; lagfx_arm64_write_ctx_t lc; int have = 0;
    if (lagfx_arm64_write_context && lagfx_arm64_write_context(&lc)) { c.mapping = lc.mapping, c.mgen = lc.mgen, c.task = lc.task, c.ref = lc.ref, c.ev = lc.ev, c.wgen = lc.wgen, c.gen = lc.gen, c.execs = lc.execs; have = 1; }
    HvWsTag tg; lagfx_arm64_write_tag_t lt; int tagged = 0;
    if (lagfx_arm64_write_tag && lagfx_arm64_write_tag(&lt)) { tg.writer = lt.writer, tg.task = lt.task, tg.ref = lt.ref, tg.kind = lt.kind, tg.obj = lt.obj, tg.length = lt.length, tg.off = lt.off; tagged = 1; }
    uint32_t vid = hv_ws_write2(g->ws, g_now(), gpa, length, have ? &c : NULL, tagged ? &tg : NULL);
    if (vid && lagfx_arm64_write_origin) {
        lagfx_arm64_write_origin_t lo;
        if (lagfx_arm64_write_origin(&lo)) {
            HvWsOrigin wo = { .cls = lo.cls, .up_n = lo.up_n, .recreated = lo.recreated, .page_moved = lo.page_moved, .obj_gen = lo.obj_gen, .root_pfn = lo.root_pfn, .va = lo.va, .up_gpa = lo.up_gpa, .wb_gpa = lo.wb_gpa, .up_ns = lo.up_ns, .gpu_wr = lo.gpu_wr, .up_hash = lo.up_hash, .cur_hash = lo.cur_hash, .src_hash = lo.src_hash };
            hv_ws_viol_origin(g->ws, vid, &wo);
        }
    }
    if (vid) { static int dump = -1; if (dump < 0) dump = env_exact_one("LAGFX_ARM64_WRITE_SHADOW_DUMP"); hv_ws_viol_content(g->ws, vid, cur, src, length, dump); }   /* only a new violation: one page of the store is read before the store below; hv_phys_ptr has checked the whole [gpa, gpa+length) */
}
uint32_t hv_pvg_lagfx_mapper_wanted(HvPvgLagfx *g) { return g ? (g->ws ? 1u : 0u) | (g->rel_on ? 2u : 0u) : 0u; }
/* A mapper ring entry of pvg_lite.c's do_mapper: op 1 (map) / op 2 (unmap) of `id`; list_gpa / alloc / first_offset come from the guest's descriptor slot as it reads NOW (list_gpa 0 = not readable / not present). With the release switch
   on, op 2 goes to the library (it takes no lock: see lagfx_arm64_mapping_released); with the ledger on, both feed it, whether or not the switch is on. */
void hv_pvg_lagfx_mapper_event(HvPvgLagfx *g, int op, uint32_t id, uint64_t list_gpa, uint64_t alloc, uint32_t first_offset) {
    if (!g || atomic_load(&g->closing) || (op != 1 && op != 2)) return;
    uint64_t pages[4096]; uint32_t n = 0;
    if (g->ws && list_gpa && alloc <= 64ull * 1024 * 1024) {
        uint64_t np = (alloc + first_offset + 0x3fffull) >> 14;
        const uint32_t *ent = np && np <= 4096 ? hv_phys_ptr(g->m, list_gpa, np * 4u) : NULL;
        for (uint64_t i = 0; ent && i < np; i++) { uint32_t v = ent[i]; if (v & 1u) pages[n++] = (uint64_t)(v & ~1u) << 12; }
    }
    if (op == 2) {
        uint64_t dg = g->ws && lagfx_arm64_down_gen ? lagfx_arm64_down_gen(g->dev) : 0;
        if (g->rel_on && lagfx_arm64_mapping_released) {
            int r = lagfx_arm64_mapping_released(g->dev, id);
            if (g->ws) { g->ws->sent++; if (r == 1) g->ws->sent_queued++; else if (r == 0) g->ws->sent_ignored++; else g->ws->sent_full++; }
        }
        if (g->ws) hv_ws_release(g->ws, g_now(), id, dg, pages, n);
    } else if (g->ws) hv_ws_map(g->ws, g_now(), id, pages, n);
}
/* New lines of the ledger to stdout (the runner's log): the summary when it changed, new release records / violations, the last ring entries at the first violation and at the end. */
void hv_pvg_lagfx_wshadow_print(HvPvgLagfx *g, int final) {
    if (!g || !g->ws) return;
    static char buf[65536];   /* 32 violations with their origin lines in one report must fit: a line that does not fit is dropped whole; only the runner's 10 s tick and destroy call this; guarded by the ledger's own flag below */
    static atomic_flag busy = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&busy)) return;
    size_t n = hv_ws_report(g->ws, g_now(), buf, sizeof buf, final);
    if (n) { fputs(buf, stdout); fflush(stdout); }
    atomic_flag_clear(&busy);
}

static bool cb_write_memory(void *opaque, uint64_t gpa, uint64_t length, const void *srcbuf) {
    HvPvgLagfx *g = opaque;
    if (!srcbuf || length == 0) return length == 0;
    uint64_t used;
    void *dst = lagfx_ptr(g, gpa, length, &used);
    if (!dst) return false;
    if (g->ws) ws_note_write(g, gpa, length, dst, srcbuf);   /* read-only ledger (default off): observes the store, changes nothing */
    if (length >= HV_WBD_CHUNK && pvg_wb_diff()) { wb_diff_copy(g, dst, srcbuf, used, length); return true; }
    hv_wbg_write(g->wbg, length);   /* opens a write-back group for a bulk write (only with the frame pump's narrow path on; NULL otherwise) */
    if (length == 4 && ((uintptr_t)dst & 3u) == 0) {
        /* a stamp cell (or any aligned word): ONE release store, so every byte this thread wrote into guest memory before it (a surface write-back) is visible to a guest vCPU on another
           core before the stamp is. The guest polls the cell with an acquire load; a plain memcpy gives no such order on arm64. */
        uint32_t v; memcpy(&v, srcbuf, 4);
        __atomic_store_n((uint32_t *)dst, v, __ATOMIC_RELEASE);
    } else memcpy(dst, srcbuf, length);
    hv_dma_written(g->m, used, length);
    return true;
}

static lagfx_task_t *cb_create_task(void *opaque, uint64_t vm_size, void **base_out) {
    (void)opaque;
    if (vm_size == 0 || vm_size > (uint64_t)SIZE_MAX) return NULL;
    return lagfx_task_create((size_t)vm_size, base_out);
}

static void cb_destroy_task(void *opaque, lagfx_task_t *task) {
    (void)opaque;
    lagfx_task_destroy(task);
}

/* COPY, NOT ALIAS (the first version, on purpose). Apple's mapMemory aliases the guest's pages into the task, so a GPU write shows up in the
   guest and a guest write shows up for the GPU. lagfx_task_map_host_memory() copies the bytes in once. That is enough for what the guest
   hands the GPU to read (command buffers, textures, shader libraries) and wrong for anything the GPU writes into guest-visible memory or
   the guest changes later. Aliasing needs guest RAM to be a shared (memfd) mapping; whether the Android runner has one is a question the
   design document lists first. Until then a mapping failure or a shortfall is reported to the library as `false`, never hidden. */
static bool cb_map_memory(void *opaque, lagfx_task_t *task, uint64_t virtual_offset, const lagfx_physical_range_t *ranges, size_t range_count, bool read_only) {
    HvPvgLagfx *g = opaque;
    uint64_t at = virtual_offset;
    for (size_t i = 0; i < range_count; i++) {
        uint64_t used;
        void *host = lagfx_ptr(g, ranges[i].guest_physical_address, ranges[i].length, &used);
        if (!host) return false;
        if (!lagfx_task_map_host_memory(task, at, host, ranges[i].length, read_only)) return false;
        at += ranges[i].length;
    }
    return true;
}

static bool cb_unmap_memory(void *opaque, lagfx_task_t *task, uint64_t virtual_offset, uint64_t length) {
    (void)opaque;
    return lagfx_task_unmap(task, virtual_offset, length);
}

/* Raised from whichever thread the library completes work on; hv_gicv3_pend() is the call pvg_lite.c makes from the CPU that rang. */
static void cb_raise_interrupt(void *opaque, uint32_t vector) {
    HvPvgLagfx *g = opaque;
    (void)vector;   /* this machine has one gfx interrupt line */
    if (!g || atomic_load(&g->closing)) return;   /* the guest is going away */
    hv_gicv3_pend(g->gic, g->gfx_irq);
}

/* Display ops 1/2/8 of the ARM64 protocol (set-page, ack, swap). The library hands them over as the guest wrote them; pvg_lite.c's own decoder owns
   the shared display page and the swapped-surface state that the Surface frame path reads. The library still completes the stamp and raises the
   interrupt for the command, so nothing here touches status or IRQ. */
static void cb_display_command(void *opaque, uint32_t chan_id, const uint8_t *cmd, uint32_t len) {
    HvPvgLagfx *g = opaque;
    (void)chan_id;
    if (!g || atomic_load(&g->closing) || !g->display_hook || !cmd || len < 12 || len > 4096) return;
    uint32_t aligned[1024];           /* the ring bytes carry no alignment promise */
    memcpy(aligned, cmd, len);
    g->display_hook(g->display_opaque, aligned, len);
}

/* The library asks for a surface descriptor (mapping id -> the 0x400-byte slot the guest's mapper table points at) when it builds a render target that
   lives in a guest display surface. The slot is copied; nothing is kept and the library is not re-entered. */
static bool cb_get_surface_desc(void *opaque, uint32_t mapping_id, uint8_t *out, size_t cap, size_t *len_out) {
    HvPvgLagfx *g = opaque;
    if (!g || atomic_load(&g->closing) || !out || !g->surface_hook) return false;
    const uint8_t *d = g->surface_hook(g->surface_opaque, mapping_id);
    if (!d) return false;
    size_t n = cap < 0x400 ? cap : 0x400;
    memcpy(out, d, n);
    if (len_out) *len_out = n;
    return true;
}

void hv_pvg_lagfx_set_surface_hook(HvPvgLagfx *g, const uint8_t *(*hook)(void *opaque, uint32_t mapping), void *opaque) {
    if (!g) return;
    g->surface_hook = hook;
    g->surface_opaque = opaque;
}

void hv_pvg_lagfx_set_display_hook(HvPvgLagfx *g, void (*hook)(void *opaque, const uint32_t *cmd, uint32_t len), void *opaque) {
    if (!g) return;
    g->display_hook = hook;
    g->display_opaque = opaque;
}

/* The runner returns from main() without destroying the PVG device, so the library's teardown statistics (g7-gpu-final) were never printed. An exit
   handler prints them: statistics only, nothing is freed or torn down (the device may still be in use by a vCPU thread at that moment). */
static HvPvgLagfx *volatile s_exit_g;
static void pvg_lagfx_at_exit(void) {
    HvPvgLagfx *g = s_exit_g;
    if (g_enter(g)) { lagfx_device_diag_final(g->dev); g_leave(g); }
}

HvPvgLagfx *hv_pvg_lagfx_create(HvMachine *m, HvGic *gic, int gfx_irq, const char **why) {
    static char reason[224];
    HvPvgLagfx *g = calloc(1, sizeof *g);
    if (!g) { if (why) *why = "out of memory"; return NULL; }
    g->m = m; g->gic = gic; g->gfx_irq = gfx_irq;
    g->rel_on = env_exact_one("LAGFX_ARM64_MAPPED_RELEASE");          /* default off */
    if (env_exact_one("LAGFX_ARM64_WRITE_SHADOW")) { g->ws = hv_ws_new(g_now()); if (g->ws) g->ws->probe_on = 1; if (g->ws && lagfx_arm64_write_tag_enable) lagfx_arm64_write_tag_enable(1); if (g->ws && lagfx_arm64_write_origin_enable) lagfx_arm64_write_origin_enable(1); }   /* default off; NULL on a failed allocation = off. The library labels its write sites only while this is on */
    {
        pthread_mutexattr_t ra;
        pthread_mutexattr_init(&ra);
        pthread_mutexattr_settype(&ra, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&g->mu, &ra);
        pthread_mutexattr_destroy(&ra);
    }
    if (!lagfx_device_new_v2 || !lagfx_abi_version || lagfx_abi_version() < LAGFX_API_VERSION) {
        unsigned have = lagfx_abi_version ? lagfx_abi_version() : 0u;
        snprintf(reason, sizeof reason, "libapplegfx-vulkan too old for lagfx_device_ext_t (lagfx_device_new_v2 / lagfx_abi_version %s, need %u): it would ignore the ARM64 protocol / 16 KiB ring settings",
                 (lagfx_device_new_v2 && lagfx_abi_version) ? "is lower" : "missing", (unsigned)LAGFX_API_VERSION);
        fprintf(stderr, "hengevm: lagfx: REFUSED: %s (have %u)\n", reason, have);
        if (why) *why = reason;
        free(g);
        return NULL;
    }
    lagfx_device_descriptor_t d;
    memset(&d, 0, sizeof d);
    d.shell.opaque = g;
    d.shell.create_task = cb_create_task;
    d.shell.destroy_task = cb_destroy_task;
    d.shell.map_memory = cb_map_memory;
    d.shell.unmap_memory = cb_unmap_memory;
    d.shell.read_memory = cb_read_memory;
    d.shell.write_memory = cb_write_memory;
    d.shell.raise_interrupt = cb_raise_interrupt;
    /* The settings added after the library's original ABI travel in the versioned extension (lagfx_device_new_v2); lagfx_device_descriptor_t / lagfx_shell_callbacks_t keep
       the original layout. The library copies the values in lagfx_device_new and does not keep the pointer. */
    lagfx_device_ext_t ext = LAGFX_DEVICE_EXT_INIT;   /* struct_size + magic; every other field 0 */
    ext.display_command = cb_display_command;
    ext.get_surface_desc = cb_get_surface_desc;
    /* This machine's guest is the ARM64 vmapple one: cumulative root-ring pointer, Apple's Device Info table, 0x25/0x20 as Apple's pvg_metal.m reads them. */
    ext.protocol_mode = LAGFX_PROTO_ARM64_VMAPPLE;
    d.mmio_region_size = 0x10000;   /* the gfx window the machine registered */
    d.thread_count = 0;             /* library default */
    /* The guest's ring and shared-page numbers are 16 KiB page numbers (devices/pvg_lite.c shifts them by 14). A test setting until a real command has been
       processed on the phone; 12 gives the library's old 4 KiB reading. */
#ifndef HV_PVG_LAGFX_RING_PAGE_SHIFT
#define HV_PVG_LAGFX_RING_PAGE_SHIFT 14
#endif
    ext.ring_page_shift = HV_PVG_LAGFX_RING_PAGE_SHIFT;
    char *err = NULL;
    g->dev = lagfx_device_new_v2(&d, &ext, &err);
    if (!g->dev) {
        snprintf(reason, sizeof reason, "lagfx_device_new failed: %s", err ? err : "no reason given");
        free(err);
        if (why) *why = reason;
        free(g);
        return NULL;
    }
    {   /* display gamma on the scan-out path: opt-in, default OFF (the library applies the accepted op 0x08 table only with LAGFX_GAMMA_APPLY=1 as well) */
        const char *ge = getenv("LAGFX_GAMMA_APPLY");
        if (ge && ge[0] == '1' && !ge[1]) hv_vm_set_scanout_filter(lagfx_display_gamma_apply_bgra8);
    }
    rd_start(g);
    __atomic_store_n(&s_lost_g, g, __ATOMIC_RELEASE); hv_vm_set_gpu_lost_probe(pvg_lagfx_gpu_lost);   /* host/display_policy.h: a black frame after the GPU is lost gets its own state */
    {
        static int registered;
        s_exit_g = g;
        if (!registered) { registered = 1; atexit(pvg_lagfx_at_exit); }
    }
    return g;
}

/* ---- redrive worker (see the struct comment and the design doc, section 10) ---- */
static void rd_wake(HvPvgLagfx *g) {   /* called by the tick with dev_mu held: rd_mu is a leaf lock, never held across anything else */
    pthread_mutex_lock(&g->rd_mu);
    g->rd_flag = 1;
    pthread_cond_signal(&g->rd_cv);
    pthread_mutex_unlock(&g->rd_mu);
}
static void *rd_main(void *arg) {
    HvPvgLagfx *g = arg;
    for (;;) {
        pthread_mutex_lock(&g->rd_mu);
        while (!g->rd_flag && !atomic_load(&g->closing)) pthread_cond_wait(&g->rd_cv, &g->rd_mu);
        g->rd_flag = 0;
        pthread_mutex_unlock(&g->rd_mu);
        if (!g_enter(g)) break;   /* closing: destroy joins this thread */
        g_lock(g);                /* BLOCKING, and dev_mu is NOT held by this thread: lagfx_mu -> dev_mu (the hooks) is the allowed order */
        atomic_store(&g->poll_owed, 0);   /* a full poll pays whatever an earlier skipped tick left owed */
        lagfx_device_poll_completions(g->dev);   /* retire + redrive held commands: may submit and wait for the fence, here and not in the tick */
        atomic_store_explicit(&g->last_poll_done_ns, (long long)g_now(), memory_order_relaxed);
        atomic_fetch_add_explicit(&g->st_rd_run, 1, memory_order_relaxed);
        g_unlock(g);
        /* a tick that found lagfx_mu busy (this very redrive) left an owed poll: pay it now, on this thread (it holds no dev_mu, and is inside g_enter so destroy waits for it), instead of up to one tick (10 ms) later */
        if (g_catchup(g)) atomic_fetch_add_explicit(&g->st_rd_catchup, 1, memory_order_relaxed);
        g_leave(g);
    }
    return NULL;
}
static void rd_start(HvPvgLagfx *g) {
    if (!(hv_lk_narrow() & HV_LK_NARROW_GPU)) return;
    if (!lagfx_device_poll_completions_ex) { fprintf(stderr, "hengevm: lagfx: redrive worker disabled: library lacks poll_completions_ex (G7_LOCK_NARROW bit 2: the tick keeps the full poll under dev_mu)\n"); return; }
    pthread_mutex_init(&g->rd_mu, NULL);
    pthread_cond_init(&g->rd_cv, NULL);
    if (pthread_create(&g->rd_thr, NULL, rd_main, g) == 0) g->rd_on = 1;
    else fprintf(stderr, "hengevm: lagfx: redrive worker not started; the tick keeps the full poll under dev_mu\n");
}
static void rd_stop(HvPvgLagfx *g) {   /* closing is already set and no call is inside any more */
    if (!g->rd_on) return;
    pthread_mutex_lock(&g->rd_mu);
    pthread_cond_signal(&g->rd_cv);
    pthread_mutex_unlock(&g->rd_mu);
    pthread_join(g->rd_thr, NULL);
    g->rd_on = 0;
}

void hv_pvg_lagfx_destroy(HvPvgLagfx *g) {
    if (!g) return;
    if (__atomic_load_n(&s_lost_g, __ATOMIC_ACQUIRE) == g) __atomic_store_n(&s_lost_g, NULL, __ATOMIC_RELEASE);
    atomic_store(&g->closing, 1);   /* from here no new MMIO / tick / exit-handler call reaches the library */
    if (s_exit_g == g) s_exit_g = NULL;
    for (int ms = 0; ms < 3000 && atomic_load(&g->inflight) > 0; ms++) {   /* threads already inside finish (the library's own waits are bounded) */
        struct timespec ts = { 0, 1000000 };
        nanosleep(&ts, NULL);
    }
    if (atomic_load(&g->inflight) > 0) {
        fprintf(stderr, "hengevm: lagfx: %d call(s) still inside the library after 3 s; device and glue are leaked, not freed\n", atomic_load(&g->inflight));
        return;
    }
    if (lagfx_device_perf_snapshot) {   /* the last reading, for the runner's row at stop (the device is freed below; the snapshot takes no lock) */
        lagfx_perf_snapshot_t ps; memset(&ps, 0, sizeof ps); ps.struct_size = sizeof ps;
        if (lagfx_device_perf_snapshot(g->dev, &ps) == 0) { perf_map(&ps, &s_perf_final.v); s_perf_final.v.is_final = 1; s_perf_final.g = g; atomic_store_explicit(&s_perf_final_ok, 1, memory_order_release); }
    }
    hv_pvg_lagfx_wshadow_print(g, 1);   /* the ledger's final lines (nothing with the ledger off) */
    rd_stop(g);   /* the worker is not inside the library (inflight == 0): wake it, it sees closing, join */
    if (lagfx_device_wb_audit_json) {   /* the last audit summary for the runner's final file (lock-free; the counters are always kept, only the file is opt-in) */
        size_t n = lagfx_device_wb_audit_json(g->dev, s_wba_final, sizeof s_wba_final);
        if (n > 0 && n < sizeof s_wba_final) { s_wba_final_len = n; s_wba_final_g = g; atomic_store_explicit(&s_wba_final_ok, 1, memory_order_release); }
    }
    g->display_hook = NULL, g->surface_hook = NULL;   /* a late callback finds no hook */
    g_lock(g);   /* no thread is inside (inflight == 0 and closing): this only orders the free after the last unlock */
    lagfx_device_free(g->dev);   /* waits (bounded, 2 s) for outstanding GPU work, releases it and writes NO stamps; the guest is going away */
    g->wbg = NULL; g->lost_hook = NULL;
    g_unlock(g);
    g->dev = NULL;   /* g itself stays allocated on purpose (see g_enter) */
}

void hv_pvg_lagfx_root_ptrs(HvPvgLagfx *g, uint32_t *wp, uint32_t *rp) {
    uint32_t w = 0, r = 0;
    if (g_enter(g)) { lagfx_diag_root_ptrs(g->dev, &w, &r); g_leave(g); }   /* diagnostic reads, no lagfx_mu (may be a moment old): callable with dev_mu held */
    if (wp) *wp = w;
    if (rp) *rp = r;
}

/* A tick that could not poll left the work in the library's completion queue (nothing is dropped there); this pays the debt on the thread that just released lagfx_mu. */
static int g_catchup(HvPvgLagfx *g) {   /* 1 when this call paid an owed poll */
    int paid = 0;
    if (!atomic_load_explicit(&g->poll_owed, memory_order_acquire)) return 0;
    if (!g_trylock(g)) return 0;   /* someone else holds it: they, or the next tick, pay */
    if (atomic_exchange(&g->poll_owed, 0)) {
        paid = 1;
        if (g->dev) lagfx_device_poll_completions(g->dev);
        atomic_fetch_add_explicit(&g->st_catchup, 1, memory_order_relaxed);
        atomic_store_explicit(&g->last_poll_done_ns, (long long)g_now(), memory_order_relaxed);
    }
    g_unlock(g);
    return paid;
}

/* 0x1018 and 0x100c are NOT pure status reads in the library (src/doorbell.c doorbell_handle_read): both first retire finished GPU work (stamp cell + write-back + IRQ),
   0x1018 then does an atomic exchange-and-clear of the stamp bitmask, 0x100c runs the root ring and returns its read pointer. That is why they take lagfx_mu and can wait for a drain
   (up to the fence bound). These counters only measure it; they change nothing. See docs/research/device-lock-narrowing-design.md section 9. */
static void rd_note(LagfxWaitStat *r, uint64_t wait_ns) {
    atomic_fetch_add_explicit(&r->n, 1, memory_order_relaxed);
    if (wait_ns) { atomic_fetch_add_explicit(&r->waited, 1, memory_order_relaxed); atomic_fetch_add_explicit(&r->wait_ns, wait_ns, memory_order_relaxed); st_max(&r->wait_max_ns, wait_ns); }
}

/* INSTR-001 (DIAGNOSTIC ONLY, G7_DIAG_VMCLK=0 turns it off, default ON): one line at the first guest MMIO access to the library device, with the CLOCK_MONOTONIC ms of that moment. The library's own "+Nms" clock
   (g7-gap, g7-gap-swap at=, diag cmd t=, g7-pvg-swap t=) is CLOCK_MONOTONIC minus the library's t0, which the library starts at its FIRST diagnostic observer (src/protocol/diag.c diag_init_clock): normally
   this same first access, so "+0ms" is about this mono_ms. That reading is from the library source only and is NOT verified on a device; treat it as a bracket, not as exact. The other mono_ms lines of the runner
   (g7-wfi, g7-pc-hist, g7-vtime, INJECT, pvg-lite cursor-fb) are on the same CLOCK_MONOTONIC.
     g7-clock-anchor: first guest MMIO <read|write> +0x<off> to the lagfx device at mono_ms=<n> (CLOCK_MONOTONIC) ... */
static void clk_anchor(const char *what, uint64_t off) {
    static atomic_int done, on = -1;
    if (atomic_load_explicit(&done, memory_order_relaxed)) return;
    if (atomic_load_explicit(&on, memory_order_relaxed) < 0) { const char *e = getenv("G7_DIAG_VMCLK"); atomic_store_explicit(&on, !(e && e[0] == '0' && !e[1]), memory_order_relaxed); }
    if (!atomic_load_explicit(&on, memory_order_relaxed) || atomic_exchange(&done, 1)) return;
    fprintf(stderr, "g7-clock-anchor: first guest MMIO %s +0x%llx to the lagfx device at mono_ms=%llu (CLOCK_MONOTONIC; the library's +Nms clock starts at its own first observer, normally this access: +0ms is about this mono_ms; library-source reading, not verified on a device)\n",
            what, (unsigned long long)off, (unsigned long long)(g_now() / 1000000ull));
}

uint64_t hv_pvg_lagfx_read(HvPvgLagfx *g, uint64_t off) {
    if (!g_enter(g)) return 0;
    clk_anchor("read", off);
    if (off == 0x1014 && pvg_isr_lockfree()) {
        /* the ISR read: an atomic exchange-and-clear, so it must not queue behind a drain / fence wait that holds lagfx_mu (the guest vCPU would sit in its interrupt handler for the whole drain).
           It touches no state that lagfx_mu protects; a drain that signals display bits concurrently is ordered by the atomic itself (a bit is returned by this read or the next, never lost). */
        uint32_t v = lagfx_device_take_display_bits(g->dev);
        rd_note(&g->rd_1014, 0);
        g_catchup(g);
        g_leave(g);
        return v;
    }
    uint64_t w = g_lock(g);
    uint64_t v = lagfx_mmio_read(g->dev, off);
    g_unlock(g);
    rd_note(off == 0x1018 ? &g->rd_1018 : off == 0x100c ? &g->rd_100c : off == 0x1014 ? &g->rd_1014 : &g->rd_other, w);
    g_catchup(g);
    g_leave(g);
    return v;
}

void hv_pvg_lagfx_signal_display(HvPvgLagfx *g, uint32_t bits) {
    if (!g_enter(g)) return;
    lagfx_device_signal_display(g->dev, bits);   /* one atomic OR: no lagfx_mu, callable under dev_mu and from inside the library's own callbacks */
    g_leave(g);
}

void hv_pvg_lagfx_write(HvPvgLagfx *g, uint64_t off, uint64_t value) {
    if (!g_enter(g)) return;
    clk_anchor("write", off);
    uint64_t w = g_lock(g);
    lagfx_mmio_write(g->dev, off, (uint32_t)value);
    g_unlock(g);
    rd_note((off == 0x1008 || off == 0x1020) ? &g->wr_db : &g->wr_other, w);
    g_catchup(g);
    g_leave(g);
}

void hv_pvg_lagfx_set_wbguard(HvPvgLagfx *g, HvWbGuard *wbg) { if (g) g->wbg = wbg; }
void hv_pvg_lagfx_set_lost_hook(HvPvgLagfx *g, void (*hook)(void *opaque), void *opaque) { if (g) { g->lost_hook = hook; g->lost_opaque = opaque; } }
int hv_pvg_lagfx_lost_seen(HvPvgLagfx *g) { return g ? atomic_load(&g->lost_seen) : 0; }

/* DEVICE_LOST: noticed lock-free (one atomic load in the library) by the first tick after the latch. Once: log, count, tell pvg_lite (which releases its private frame snapshot and goes back to the
   in-lock copy; there is no write-back any more). The library keeps completing the guest's commands as failed, so the tick keeps polling the completion queue; nothing here frees the device. */
static void g_check_lost(HvPvgLagfx *g) {
    if (!lagfx_device_gpu_lost || atomic_load(&g->lost_seen)) return;
    if (!lagfx_device_gpu_lost(g->dev)) return;
    if (atomic_exchange(&g->lost_seen, 1)) return;
    fprintf(stderr, "hengevm: lagfx: GPU device LOST (latched by the library): no more GPU work; pending guest commands complete as failed, the tick keeps retiring them\n");
    atomic_store(&g->poll_owed, 1);   /* one forced poll so the queue is retired at once */
    if (g->lost_hook) g->lost_hook(g->lost_opaque);
}

/* Called from the CPU 0 tick (which keeps running while the guest sleeps in WFI, at most 10 ms apart), normally WITH dev_mu held. It must never wait for lagfx_mu (lock order above): TRYLOCK.
   When lagfx_mu is busy a drain / retire is running right now; that thread polls the completion queue itself at its end, and the owed flag makes it (or the next tick, at most 10 ms later)
   poll again. Nothing is lost: no stamp, interrupt or pending-bit lives anywhere but in the library's own queue / atomic words, which the skipped poll did not touch. The poll also does
   nothing unless GPU work is still pending; retiring a stamp raises the interrupt through cb_raise_interrupt. */
void hv_pvg_lagfx_poll(HvPvgLagfx *g) {
    if (!g_enter(g)) return;
    uint64_t now = g_now();
    atomic_fetch_add_explicit(&g->st_try, 1, memory_order_relaxed);
    g_check_lost(g);
    if (!g_trylock(g)) {
        unsigned long long run = atomic_fetch_add_explicit(&g->st_skip_run, 1, memory_order_relaxed) + 1;
        atomic_fetch_add_explicit(&g->st_skip, 1, memory_order_relaxed);
        st_max(&g->st_skip_run_max, run);
        long long last = atomic_load_explicit(&g->last_poll_done_ns, memory_order_relaxed);
        if (last && now > (uint64_t)last) st_max(&g->st_gap_max_ns, now - (uint64_t)last);
        atomic_store_explicit(&g->poll_owed, 1, memory_order_release);
        g_leave(g);
        return;
    }
    atomic_store_explicit(&g->st_skip_run, 0, memory_order_relaxed);
    int owed = atomic_exchange(&g->poll_owed, 0);
    lagfx_device_diag_tick(g->dev);   /* statistics must not depend on guest MMIO (idle guest = none) */
    if (lagfx_device_pending_completions(g->dev) != 0) {
        /* The tick can arrive far more often than every 10 ms (measured 17,000 calls/s while an async pipeline build held an exec: 12 % of the 10 s window
           inside the library, device lock taken each time). A fence that signalled is noticed at most 1 ms late; the stamp is only retired at the next call. An owed poll is not rate limited. */
        if (owed || hv_poll_due_clock(&g->last_completion_poll_ns, CLOCK_MONOTONIC, HV_PVG_LAGFX_POLL_MIN_NS)) {   /* clock failure: polls (fail open) */
            if (g->rd_on) {
                /* G7_LOCK_NARROW bit 2: this thread holds dev_mu. Retire FINISHED work only (write-back, stamp, interrupt: no submit, no fence wait); a held ring command is left in the library
                   (its state is the library's, nothing is lost) and the redrive, which submits and waits for a fence, is handed to the worker, which does not hold dev_mu. */
                uint32_t held = 0;
                lagfx_device_poll_completions_ex(g->dev, LAGFX_POLL_NO_REDRIVE, &held);
                if (held) { atomic_fetch_add_explicit(&g->st_rd_defer, 1, memory_order_relaxed); rd_wake(g); }
            } else
                lagfx_device_poll_completions(g->dev);
            atomic_fetch_add_explicit(&g->st_polls, 1, memory_order_relaxed);
        }
    }
    atomic_store_explicit(&g->last_poll_done_ns, (long long)g_now(), memory_order_relaxed);
    g_unlock(g);
    g_leave(g);
}

#define LSTAT_ARGS(f) , (unsigned long long)atomic_load(&g->f.n), (unsigned long long)atomic_load(&g->f.waited), (double)atomic_load(&g->f.wait_ns) / 1e6, (double)atomic_load(&g->f.wait_max_ns) / 1e6
/* One line for the runner's gfx diagnostic: "g7-lagfx-mu: acq=.. contended=.. wait_ms=.. wait_max_ms=.. hold_max_ms=.. tick_try=.. skip=.. skip_run_max=.. gap_max_ms=.. catchup=.. lost=.. r1018_n=.. r1018_waited=.. r1018_wait_ms=.. r1018_wait_max_ms=.. r100c_n=.. r100c_waited=.. r100c_wait_ms=.. r100c_wait_max_ms=.. rd_on=.. rd_defer=.. rd_run=.. then per class {r1014,wdb,rother,wother}_{n,waited,wait_ms,wait_max_ms}" (wdb = writes to 0x1008/0x1020; rother/wother = every other read / write) */
size_t hv_pvg_lagfx_lockstat(HvPvgLagfx *g, char *out, size_t cap) {
    if (!g || !out || !cap) return 0;
    int n = snprintf(out, cap, "g7-lagfx-mu: acq=%llu contended=%llu wait_ms=%.1f wait_max_ms=%.2f hold_max_ms=%.2f tick_try=%llu tick_skip=%llu skip_run_max=%llu gap_max_ms=%.2f catchup=%llu polls=%llu lost=%d r1018_n=%llu r1018_waited=%llu r1018_wait_ms=%.2f r1018_wait_max_ms=%.2f r100c_n=%llu r100c_waited=%llu r100c_wait_ms=%.2f r100c_wait_max_ms=%.2f rd_on=%d rd_defer=%llu rd_run=%llu"
                     " r1014_n=%llu r1014_waited=%llu r1014_wait_ms=%.2f r1014_wait_max_ms=%.2f wdb_n=%llu wdb_waited=%llu wdb_wait_ms=%.2f wdb_wait_max_ms=%.2f"
                     " rother_n=%llu rother_waited=%llu rother_wait_ms=%.2f rother_wait_max_ms=%.2f wother_n=%llu wother_waited=%llu wother_wait_ms=%.2f wother_wait_max_ms=%.2f rd_catchup=%llu wbd_calls=%llu wbd_mib=%.2f wbd_skipped_mib=%.2f\n",
                     (unsigned long long)atomic_load(&g->st_acq), (unsigned long long)atomic_load(&g->st_contended), (double)atomic_load(&g->st_wait_ns) / 1e6, (double)atomic_load(&g->st_wait_max_ns) / 1e6,
                     (double)atomic_load(&g->st_hold_max_ns) / 1e6, (unsigned long long)atomic_load(&g->st_try), (unsigned long long)atomic_load(&g->st_skip), (unsigned long long)atomic_load(&g->st_skip_run_max),
                     (double)atomic_load(&g->st_gap_max_ns) / 1e6, (unsigned long long)atomic_load(&g->st_catchup), (unsigned long long)atomic_load(&g->st_polls), atomic_load(&g->lost_seen),
                     (unsigned long long)atomic_load(&g->rd_1018.n), (unsigned long long)atomic_load(&g->rd_1018.waited), (double)atomic_load(&g->rd_1018.wait_ns) / 1e6, (double)atomic_load(&g->rd_1018.wait_max_ns) / 1e6,
                     (unsigned long long)atomic_load(&g->rd_100c.n), (unsigned long long)atomic_load(&g->rd_100c.waited), (double)atomic_load(&g->rd_100c.wait_ns) / 1e6, (double)atomic_load(&g->rd_100c.wait_max_ns) / 1e6,
                     g->rd_on, (unsigned long long)atomic_load(&g->st_rd_defer), (unsigned long long)atomic_load(&g->st_rd_run)
                     LSTAT_ARGS(rd_1014) LSTAT_ARGS(wr_db) LSTAT_ARGS(rd_other) LSTAT_ARGS(wr_other), (unsigned long long)atomic_load(&g->st_rd_catchup),
                     (unsigned long long)atomic_load(&g->st_wbd_calls), (double)atomic_load(&g->st_wbd_bytes) / 1048576.0, (double)atomic_load(&g->st_wbd_skipped) / 1048576.0);
    return n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
}

static void perf_map(const lagfx_perf_snapshot_t *s, HvPvgLagfxPerf *o) {
    memset(o, 0, sizeof *o);
    o->lib_version = s->version;
    o->have_hold = (s->valid & LAGFX_PERF_V_HOLD) != 0;
    o->have_wb = (s->valid & LAGFX_PERF_V_WB) != 0; o->have_wb_mode = (s->valid & LAGFX_PERF_V_WB_MODE) != 0;
    o->have_wb_rows = (s->valid & LAGFX_PERF_V_WB_ROWS) != 0; o->have_wb_predicted = (s->valid & LAGFX_PERF_V_WB_PREDICTED) != 0;
    o->have_fb = (s->valid & LAGFX_PERF_V_FB) != 0;
    o->drain_n = s->phase_n[LAGFX_PERF_PH_DRAIN]; o->drain_ns = s->phase_ns[LAGFX_PERF_PH_DRAIN];
    o->exec_end_ns = s->phase_ns[LAGFX_PERF_PH_EXEC_END]; o->submit_n = s->phase_n[LAGFX_PERF_PH_X_SUBMIT]; o->submit_ns = s->phase_ns[LAGFX_PERF_PH_X_SUBMIT];
    o->fence_wait_ns = s->phase_ns[LAGFX_PERF_PH_X_WAIT]; o->finish_ns = s->phase_ns[LAGFX_PERF_PH_X_FINISH];
    o->f_wb_ns = s->phase_ns[LAGFX_PERF_PH_F_WB]; o->f_hook_ns = s->phase_ns[LAGFX_PERF_PH_F_HOOK]; o->f_free_ns = s->phase_ns[LAGFX_PERF_PH_F_FREE];
    o->resolve_ns = s->phase_ns[LAGFX_PERF_PH_RESOLVE]; o->pipe_build_ns = s->phase_ns[LAGFX_PERF_PH_PIPE_BUILD]; o->pipe_fail_ns = s->phase_ns[LAGFX_PERF_PH_PIPE_FAIL];
    for (int i = 0; i < 8 && i < LAGFX_PERF_SUB_COUNT; i++) o->sub_ns[i] = s->sub_ns[i];
    o->pipe_create_n = s->pipe_create_n; o->pipe_fail_n = s->pipe_fail_n;
    o->wb_count = s->wb_count; o->wb_actual_bytes = s->wb_bytes_actual; o->wb_full_equiv_bytes = s->wb_bytes_full_equiv; o->wb_ns = s->wb_ns;
    o->wb_dirty_mode = s->wb_dirty_mode; o->wb_rows_full_equiv = s->wb_rows_full_equiv; o->wb_rows_target = s->wb_rows_target; o->wb_predicted_bytes = s->wb_bytes_predicted;
    o->fb_created = s->fb_created; o->fb_reuse_hits = s->fb_reuse_hits; o->fb_full = s->fb_full;
}

size_t hv_pvg_lagfx_wb_audit_json(HvPvgLagfx *g, char *buf, size_t cap) {
    if (!g || !buf || cap == 0 || !lagfx_device_wb_audit_json) return 0;
    if (g_enter(g)) {   /* a counter increment, not a lock (as hv_pvg_lagfx_perf): it only keeps destroy from freeing the device under this call; no lagfx_mu, no dev_mu */
        size_t n = lagfx_device_wb_audit_json(g->dev, buf, cap);
        g_leave(g);
        return n;
    }
    if (atomic_load_explicit(&s_wba_final_ok, memory_order_acquire) && s_wba_final_g == g && s_wba_final_len < cap) { memcpy(buf, s_wba_final, s_wba_final_len); buf[s_wba_final_len] = 0; return s_wba_final_len; }
    return 0;
}

int hv_pvg_lagfx_perf(HvPvgLagfx *g, HvPvgLagfxPerf *out) {
    if (!g || !out || !lagfx_device_perf_snapshot) return -1;
    if (g_enter(g)) {   /* a counter increment, not a lock: it only keeps destroy from freeing the device under this call */
        lagfx_perf_snapshot_t ps; memset(&ps, 0, sizeof ps); ps.struct_size = sizeof ps;
        int rc = lagfx_device_perf_snapshot(g->dev, &ps);
        g_leave(g);
        if (rc != 0 || ps.version == 0) return -1;
        perf_map(&ps, out);
        return 0;
    }
    if (atomic_load_explicit(&s_perf_final_ok, memory_order_acquire) && s_perf_final.g == g) { *out = s_perf_final.v; return 1; }
    return -1;
}
#endif /* HV_WITH_LAGFX */
