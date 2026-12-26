/* arm64_litmus.c -- standalone memory-ordering / GPU-visibility diagnostic for the Henge GPU glue (devices/pvg_lagfx.c cb_write_memory).
 *
 * What the glue relies on: bulk data written with plain stores, then ONE 4-byte aligned RELEASE store (the stamp), then hv_dma_written(), then an IRQ;
 * a guest vCPU on another core polls the stamp with an ACQUIRE load and reads the data. GPU write-back: Vulkan image -> TRANSFER_WRITE->HOST_READ barrier ->
 * vkWaitForFences -> read of a HOST_VISIBLE|HOST_COHERENT staging buffer -> memcpy into guest RAM.
 * This program tests those patterns in isolation. No macOS guest, no Henge code. See docs/arm64-litmus.md for what each test does and does NOT prove.
 *
 * Part 1: CPU litmus tests (pthread + stdio only). Part 2: GPU tests, Vulkan loaded with dlopen; skipped loudly when Vulkan is missing.
 * Exit status: 1 only when a test that MUST pass shows a violation. Output: human lines and one machine-readable line starting with "LITMUS_JSON ".
 * Usage: arm64_litmus [--secs N] [--quick] [--no-gpu] [--gpu-only] [--gpu-iters N] [--gpu-secs N] [--big-size BYTES] [--pair A,B] [--vk-index N] [--list-cpus]
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif
#if defined(__aarch64__)
#define ARCH_NAME "aarch64"
#define IS_ARM64 1
#define RELAX() __asm__ volatile("yield" ::: "memory")
#elif defined(__x86_64__)
#define ARCH_NAME "x86_64"
#define IS_ARM64 0
#define RELAX() __asm__ volatile("pause" ::: "memory")
#else
#define ARCH_NAME "other"
#define IS_ARM64 0
#define RELAX() __asm__ volatile("" ::: "memory")
#endif

#define ACQ __ATOMIC_ACQUIRE
#define REL __ATOMIC_RELEASE
#define RLX __ATOMIC_RELAXED
#define NOINLINE __attribute__((noinline, used))

/* ---------------------------------------------------------------- results */
enum { K_MUST = 0, K_EXPECT = 1, K_INFO = 2 };
typedef struct { char name[72]; int kind; const char *status; uint64_t iters, observed, viol; char extra[320]; } res_t;
static res_t R[96]; static int NR; static int g_must_violation, g_incomplete;
static const char *kind_s(int k) { return k == K_MUST ? "must-pass" : k == K_EXPECT ? "expected-to-fail-on-arm64" : "info"; }

static void add_result(const char *name, int kind, uint64_t iters, uint64_t obs, uint64_t viol, const char *fmt, ...) {
    if (NR >= 96) return;
    res_t *r = &R[NR++]; memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", name); r->kind = kind; r->iters = iters; r->observed = obs; r->viol = viol;
    if (kind == K_MUST) r->status = viol ? "VIOLATION" : "PASS"; else r->status = viol ? "EXPECTED-FAIL-SEEN" : "NOT-OBSERVED";
    if (kind == K_MUST && viol) g_must_violation = 1;
    va_list ap; va_start(ap, fmt); vsnprintf(r->extra, sizeof r->extra, fmt, ap); va_end(ap);
    printf("[%-18s] %-44s kind=%s iters=%llu observed=%llu violations=%llu %s\n", r->status, r->name, kind_s(kind), (unsigned long long)iters, (unsigned long long)obs, (unsigned long long)viol, r->extra);
    fflush(stdout);
}
static void add_status(const char *name, int kind, const char *status, const char *fmt, ...) {   /* SKIPPED / ERROR entries */
    if (NR >= 96) return;
    res_t *r = &R[NR++]; memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", name); r->kind = kind; r->status = status;
    va_list ap; va_start(ap, fmt); vsnprintf(r->extra, sizeof r->extra, fmt, ap); va_end(ap);
    if (!strcmp(status, "ERROR")) g_incomplete = 1;
    printf("[%-18s] %-44s kind=%s %s\n", status, r->name, kind_s(kind), r->extra); fflush(stdout);
}

/* ---------------------------------------------------------------- time, cpus */
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static int g_ncpu_allowed, g_cpu[512]; static long g_cap[512];   /* g_cap: cpu_capacity or max freq (kHz), -1 unknown */
static char g_pairs_txt[160]; static int g_pairs[2][2], g_npairs; static char g_cpu_desc[1400]; static char g_hw[200];

static long read_long(const char *path) { FILE *f = fopen(path, "r"); long v = -1; if (!f) return -1; if (fscanf(f, "%ld", &v) != 1) v = -1; fclose(f); return v; }
static void detect_cpus(const char *forced_pair) {
    cpu_set_t s; CPU_ZERO(&s);
    if (sched_getaffinity(0, sizeof s, &s) != 0) { for (int i = 0; i < (int)sysconf(_SC_NPROCESSORS_ONLN) && i < 512; i++) CPU_SET(i, &s); }
    for (int i = 0; i < 512; i++) if (CPU_ISSET(i, &s)) {
        char p[128]; g_cpu[g_ncpu_allowed] = i;
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpu_capacity", i); long c = read_long(p);
        long f = -1;
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", i); f = read_long(p);
        if (f < 0) { snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_max_freq", i); f = read_long(p); }
        g_cap[g_ncpu_allowed] = c >= 0 ? c : f;
        g_ncpu_allowed++;
    }
    int pos = 0; g_cpu_desc[0] = 0;
    for (int k = 0; k < g_ncpu_allowed && pos < (int)sizeof g_cpu_desc - 40; k++) pos += snprintf(g_cpu_desc + pos, sizeof g_cpu_desc - pos, "%scpu%d(%ld)", k ? " " : "", g_cpu[k], g_cap[k]);
    /* pairs: forced, else cross-cluster (highest vs lowest capacity) and same-cluster big (two highest) */
    g_npairs = 0;
    int a = -1, b = -1;
    if (forced_pair && sscanf(forced_pair, "%d,%d", &a, &b) == 2 && a != b) { g_pairs[0][0] = a; g_pairs[0][1] = b; g_npairs = 1; }
    else if (g_ncpu_allowed >= 2) {
        int hi = 0, lo = 0;
        for (int k = 0; k < g_ncpu_allowed; k++) { if (g_cap[k] > g_cap[hi]) hi = k; if (g_cap[k] < g_cap[lo]) lo = k; }
        if (hi != lo && g_cap[hi] != g_cap[lo]) {
            g_pairs[0][0] = g_cpu[hi]; g_pairs[0][1] = g_cpu[lo]; g_npairs = 1;   /* big <-> little: different clusters */
            int h2 = -1; for (int k = 0; k < g_ncpu_allowed; k++) if (k != hi && g_cap[k] == g_cap[hi] && (h2 < 0)) h2 = k;
            if (h2 >= 0) { g_pairs[1][0] = g_cpu[hi]; g_pairs[1][1] = g_cpu[h2]; g_npairs = 2; }
        } else { g_pairs[0][0] = g_cpu[0]; g_pairs[0][1] = g_cpu[g_ncpu_allowed - 1]; g_npairs = 1; }
    }
    g_pairs_txt[0] = 0; pos = 0;
    for (int k = 0; k < g_npairs; k++) pos += snprintf(g_pairs_txt + pos, sizeof g_pairs_txt - pos, "%scpu%d<->cpu%d", k ? ", " : "", g_pairs[k][0], g_pairs[k][1]);
    if (!g_npairs) snprintf(g_pairs_txt, sizeof g_pairs_txt, "none (fewer than 2 usable cores: cross-core tests are NOT meaningful)");
    /* hardware string */
    g_hw[0] = 0; FILE *f = fopen("/proc/cpuinfo", "r"); char ln[256];
    if (f) { while (fgets(ln, sizeof ln, f)) { if (!strncmp(ln, "Hardware", 8) || (!g_hw[0] && !strncmp(ln, "model name", 10))) { char *c = strchr(ln, ':'); if (c) { snprintf(g_hw, sizeof g_hw, "%s", c + 2); g_hw[strcspn(g_hw, "\r\n")] = 0; if (!strncmp(ln, "Hardware", 8)) break; } } } fclose(f); }
    if (!g_hw[0]) { FILE *s2 = fopen("/sys/devices/soc0/machine", "r"); if (s2) { if (fgets(g_hw, sizeof g_hw, s2)) g_hw[strcspn(g_hw, "\r\n")] = 0; fclose(s2); } }
}
static int pin_to(int cpu) { if (cpu < 0) return 0; cpu_set_t s; CPU_ZERO(&s); CPU_SET(cpu, &s); return sched_setaffinity(0, sizeof s, &s) == 0; }
static int g_pin_failed;
static void pin_checked(int cpu) { if (!pin_to(cpu)) g_pin_failed = 1; }
static void spin_wait_hint(uint32_t *n) { RELAX(); if ((++*n & 0x3ff) == 0) sched_yield(); }

/* ---------------------------------------------------------------- 2-party barrier */
typedef struct { uint32_t cnt, gen; } bar_t;
static void bar_wait(bar_t *b) {
    uint32_t g = __atomic_load_n(&b->gen, __ATOMIC_SEQ_CST), n = 0;
    if (__atomic_fetch_add(&b->cnt, 1, __ATOMIC_SEQ_CST) == 1) { __atomic_store_n(&b->cnt, 0, __ATOMIC_SEQ_CST); __atomic_fetch_add(&b->gen, 1, __ATOMIC_SEQ_CST); }
    else while (__atomic_load_n(&b->gen, __ATOMIC_SEQ_CST) == g) spin_wait_hint(&n);
}

/* ---------------------------------------------------------------- slot litmus tests: MP, SB, LB */
#define NSLOT 4096
#define STR 16   /* uint32 stride = 64 bytes: every slot cell on its own cache line */
typedef struct { uint32_t *x, *y; uint32_t *ra, *rb; } slots_t;

/* MP: x = data, y = flag. The writer/reader functions are separate noinline functions so the AArch64 assembly can be checked per function (tools/arm64-litmus-test.sh). */
NOINLINE void mp_w_rel(slots_t *s) { for (int k = 0; k < NSLOT; k++) { __atomic_store_n(&s->x[k * STR], 1, RLX); __atomic_store_n(&s->y[k * STR], 1, REL); } }
NOINLINE void mp_r_acq(slots_t *s) { for (int k = 0; k < NSLOT; k++) { uint32_t f = __atomic_load_n(&s->y[k * STR], ACQ); uint32_t d = __atomic_load_n(&s->x[k * STR], RLX); s->ra[k] = f; s->rb[k] = d; } }
NOINLINE void mp_w_rlx(slots_t *s) { for (int k = 0; k < NSLOT; k++) { __atomic_store_n(&s->x[k * STR], 1, RLX); __atomic_store_n(&s->y[k * STR], 1, RLX); } }
NOINLINE void mp_r_rlx(slots_t *s) { for (int k = 0; k < NSLOT; k++) { uint32_t f = __atomic_load_n(&s->y[k * STR], RLX); uint32_t d = __atomic_load_n(&s->x[k * STR], RLX); s->ra[k] = f; s->rb[k] = d; } }
/* SB: t0: x=1; [fence]; ra=y   t1: y=1; [fence]; rb=x    weak outcome ra==0 && rb==0 */
NOINLINE void sb_t0_rlx(slots_t *s) { for (int k = 0; k < NSLOT; k++) { __atomic_store_n(&s->x[k * STR], 1, RLX); s->ra[k] = __atomic_load_n(&s->y[k * STR], RLX); } }
NOINLINE void sb_t1_rlx(slots_t *s) { for (int k = 0; k < NSLOT; k++) { __atomic_store_n(&s->y[k * STR], 1, RLX); s->rb[k] = __atomic_load_n(&s->x[k * STR], RLX); } }
NOINLINE void sb_t0_sc(slots_t *s) { for (int k = 0; k < NSLOT; k++) { __atomic_store_n(&s->x[k * STR], 1, RLX); __atomic_thread_fence(__ATOMIC_SEQ_CST); s->ra[k] = __atomic_load_n(&s->y[k * STR], RLX); } }
NOINLINE void sb_t1_sc(slots_t *s) { for (int k = 0; k < NSLOT; k++) { __atomic_store_n(&s->y[k * STR], 1, RLX); __atomic_thread_fence(__ATOMIC_SEQ_CST); s->rb[k] = __atomic_load_n(&s->x[k * STR], RLX); } }
/* LB: t0: ra=x; y=1   t1: rb=y; x=1   weak outcome ra==1 && rb==1 */
NOINLINE void lb_t0_rlx(slots_t *s) { for (int k = 0; k < NSLOT; k++) { s->ra[k] = __atomic_load_n(&s->x[k * STR], RLX); __atomic_store_n(&s->y[k * STR], 1, RLX); } }
NOINLINE void lb_t1_rlx(slots_t *s) { for (int k = 0; k < NSLOT; k++) { s->rb[k] = __atomic_load_n(&s->y[k * STR], RLX); __atomic_store_n(&s->x[k * STR], 1, RLX); } }
NOINLINE void lb_t0_ar(slots_t *s) { for (int k = 0; k < NSLOT; k++) { s->ra[k] = __atomic_load_n(&s->x[k * STR], ACQ); __atomic_store_n(&s->y[k * STR], 1, REL); } }
NOINLINE void lb_t1_ar(slots_t *s) { for (int k = 0; k < NSLOT; k++) { s->rb[k] = __atomic_load_n(&s->y[k * STR], ACQ); __atomic_store_n(&s->x[k * STR], 1, REL); } }

typedef struct { const char *name; int kind; int type; void (*t0)(slots_t *); void (*t1)(slots_t *); const char *what; } lit_t;   /* type 0 MP, 1 SB, 2 LB */
static const lit_t LITS[] = {
    { "mp-release-acquire", K_MUST, 0, mp_w_rel, mp_r_acq, "data, then flag(release) | flag(acquire), then data" },
    { "mp-relaxed", K_EXPECT, 0, mp_w_rlx, mp_r_rlx, "negative control: no ordering (arm64 may reorder; x86 TSO cannot)" },
    { "sb-seqcst-fence", K_MUST, 1, sb_t0_sc, sb_t1_sc, "store buffering with seq_cst fences: (0,0) forbidden" },
    { "sb-relaxed", K_EXPECT, 1, sb_t0_rlx, sb_t1_rlx, "store buffering without fences: (0,0) allowed on x86 and arm64" },
    { "lb-acquire-release", K_MUST, 2, lb_t0_ar, lb_t1_ar, "load buffering with acquire loads / release stores: (1,1) forbidden" },
    { "lb-relaxed", K_EXPECT, 2, lb_t0_rlx, lb_t1_rlx, "load buffering relaxed: (1,1) allowed by arm64 model, rarely seen in practice" },
};
typedef struct { const lit_t *l; slots_t s; bar_t bar; int stop; int cpu1; double deadline; uint64_t rounds; } slot_run_t;

static void *slot_t1_main(void *p) {
    slot_run_t *r = p; pin_checked(r->cpu1);
    for (;;) { bar_wait(&r->bar); if (__atomic_load_n(&r->stop, __ATOMIC_SEQ_CST)) break; r->l->t1(&r->s); bar_wait(&r->bar); }
    return NULL;
}
static void run_slot_test(const lit_t *l, double secs) {
    slot_run_t *r = calloc(1, sizeof *r); r->l = l;
    size_t bytes = (size_t)NSLOT * STR * 4;
    r->s.x = aligned_alloc(64, bytes); r->s.y = aligned_alloc(64, bytes); r->s.ra = aligned_alloc(64, NSLOT * 4); r->s.rb = aligned_alloc(64, NSLOT * 4);
    if (!r->s.x || !r->s.y || !r->s.ra || !r->s.rb) { add_status(l->name, l->kind, "ERROR", "out of memory"); return; }
    uint64_t obs = 0, viol = 0, rounds = 0; char used[200] = ""; int np = g_npairs ? g_npairs : 1;
    cpu_set_t saved; sched_getaffinity(0, sizeof saved, &saved);
    for (int pi = 0; pi < np; pi++) {
        int c0 = g_npairs ? g_pairs[pi][0] : -1, c1 = g_npairs ? g_pairs[pi][1] : -1;
        r->cpu1 = c1; r->stop = 0; r->bar.cnt = r->bar.gen = 0; pin_checked(c0);
        pthread_t th; pthread_create(&th, NULL, slot_t1_main, r);
        double end = now_s() + secs / np;
        for (;;) {
            int stopnow = now_s() >= end;
            if (!stopnow) { memset(r->s.x, 0, bytes); memset(r->s.y, 0, bytes); memset(r->s.ra, 0, NSLOT * 4); memset(r->s.rb, 0, NSLOT * 4); }
            __atomic_store_n(&r->stop, stopnow, __ATOMIC_SEQ_CST);
            bar_wait(&r->bar);
            if (stopnow) break;
            l->t0(&r->s);
            bar_wait(&r->bar);
            for (int k = 0; k < NSLOT; k++) {
                uint32_t a = r->s.ra[k], b = r->s.rb[k];
                if (l->type == 0) { obs += a; viol += (a == 1 && b == 0); }
                else if (l->type == 1) { obs++; viol += (a == 0 && b == 0); }
                else { obs++; viol += (a == 1 && b == 1); }
            }
            rounds++;
        }
        pthread_join(th, NULL);
        sched_setaffinity(0, sizeof saved, &saved);
        char t[40]; snprintf(t, sizeof t, "%scpu%d/%d", pi ? "," : "", c0, c1); if (strlen(used) + strlen(t) < sizeof used) strcat(used, t);
    }
    free(r->s.x); free(r->s.y); free(r->s.ra); free(r->s.rb); free(r);
    add_result(l->name, l->kind, rounds * NSLOT, obs, viol, "(%s; cores %s%s)", l->what, g_npairs ? used : "unpinned", g_npairs ? "" : " NOT MEANINGFUL: <2 cores");
}

/* ---------------------------------------------------------------- glue pattern: bulk copy, ONE release stamp; reader acquire + verify */
/* The store side. REAL build (-DLITMUS_REAL_GLUE, generated include glue_extract.inc, see tools/arm64-litmus/extract-glue.sh): the text of lagfx_ptr() and cb_write_memory() is cut out of
   devices/pvg_lagfx.c and compiled here unchanged, so the probe executes the glue's own stores: plain memcpy for bulk, ONE __ATOMIC_RELEASE store for an aligned 4-byte stamp, then hv_dma_written().
   Stubs (NOT the real code): HvMachine/hv_phys_ptr (a flat window over the test RAM), hv_dma_written (counts calls; the real one only invalidates JIT code pages, core/machine.c).
   hv_wbg_write is the real inline from core/hv_wbguard.h, run with g->wbg == NULL (the default, no frame-pump narrow path).
   Without it the probe falls back to a RE-IMPLEMENTATION of the same two stores and says so. */
#ifdef LITMUS_REAL_GLUE
#include <stdbool.h>
#include <stdatomic.h>
#include "hv_wbguard.h"
#include "hv_lockstat.h"   /* the real hv_lk_env_flag() the extracted pvg_wb_diff() reads (G7_LAGFX_WB_DIFF, default OFF: the probe measures the plain store path) */
typedef struct HvMachine { uint8_t *ram; uint64_t size; } HvMachine;
typedef struct HvPvgLagfx { HvMachine *m; HvWbGuard *wbg; atomic_ullong st_wbd_calls, st_wbd_bytes, st_wbd_skipped; void *ws; } HvPvgLagfx;   /* ws: the read-only write ledger of the real glue (default off; NULL here, so the extracted code never calls it) */
static void ws_note_write(HvPvgLagfx *g, uint64_t gpa, uint64_t length, const void *cur, const void *src) { (void)g; (void)gpa; (void)length; (void)cur; (void)src; }   /* stub: never reached with ws == NULL */
static uint64_t g_dma_calls;
void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t len) { return (m->ram && pa + len <= m->size) ? m->ram + pa : NULL; }
__attribute__((noinline)) void hv_dma_written(HvMachine *m, uint64_t pa, uint64_t len) { (void)m; (void)pa; (void)len; __atomic_fetch_add(&g_dma_calls, 1, __ATOMIC_RELAXED); }
#include "glue_extract.inc"
static HvMachine g_mach; static HvPvgLagfx g_glue = { &g_mach, NULL, 0, 0, 0, NULL };
#define GLUE_MODE "REAL (cb_write_memory text extracted from devices/pvg_lagfx.c)"
#else
#define GLUE_MODE "REIMPLEMENTED (same stores, not the real file)"
#endif
/* gpa-addressed: the data goes to guest-physical data_gpa, the stamp to stamp_gpa (offsets into the test RAM that starts at ram). */
NOINLINE void glue_publish(uint8_t *ram, size_t ram_size, uint64_t data_gpa, const void *src, size_t n, uint64_t stamp_gpa, uint32_t v) {
#ifdef LITMUS_REAL_GLUE
    g_mach.ram = ram; g_mach.size = ram_size;
    cb_write_memory(&g_glue, data_gpa, n, src);        /* bulk: the library calls write_memory with the data ... */
    cb_write_memory(&g_glue, stamp_gpa, 4, &v);        /* ... then with the 4-byte stamp cell: one release store */
#else
    (void)ram_size; memcpy(ram + data_gpa, src, n); __atomic_store_n((uint32_t *)(ram + stamp_gpa), v, __ATOMIC_RELEASE);
#endif
}
/* Fault injection (negative control): the same shape with the release removed. */
NOINLINE void glue_publish_rlx(uint8_t *ram, uint64_t data_gpa, const void *src, size_t n, uint64_t stamp_gpa, uint32_t v) { memcpy(ram + data_gpa, src, n); __atomic_store_n((uint32_t *)(ram + stamp_gpa), v, __ATOMIC_RELAXED); }
NOINLINE uint32_t glue_poll(const uint32_t *stamp) { return __atomic_load_n(stamp, __ATOMIC_ACQUIRE); }   /* the guest vCPU's poll */
NOINLINE uint32_t glue_poll_rlx(const uint32_t *stamp) { return __atomic_load_n(stamp, __ATOMIC_RELAXED); }
NOINLINE uint64_t verify_words(const uint64_t *p, size_t nw, uint32_t it) {   /* count words that are not (it<<32 | index) */
    uint64_t bad = 0; for (size_t j = 0; j < nw; j++) bad += (p[j] != (((uint64_t)it << 32) | j)); return bad;
}
static void fill_words(uint64_t *p, size_t nw, uint32_t it) { for (size_t j = 0; j < nw; j++) p[j] = ((uint64_t)it << 32) | j; }
static int32_t sdiff(uint32_t a, uint32_t b) { return (int32_t)(a - b); }

typedef struct {
    uint8_t *wbase, *rbase; size_t n, stamp_off; int relaxed, cpu_r;
    uint32_t ack, stop; uint64_t reads, viol_iters, bad_words; uint32_t first_bad;
} bulk_t;
static void *bulk_reader(void *p) {
    bulk_t *b = p; pin_checked(b->cpu_r);
    uint32_t last = 0, spins = 0; const uint32_t *st = (const uint32_t *)(b->rbase + b->stamp_off);
    for (;;) {
        uint32_t s = b->relaxed == 1 ? glue_poll_rlx(st) : glue_poll(st);
        if (sdiff(s, last + 1) < 0) { if (__atomic_load_n(&b->stop, ACQ)) break; spin_wait_hint(&spins); continue; }   /* predicate is >=, never == */
        uint64_t bad = verify_words((const uint64_t *)b->rbase, b->n / 8, s);
        b->reads++; if (bad) { b->viol_iters++; b->bad_words += bad; if (!b->first_bad) b->first_bad = s; }
        last = s; __atomic_store_n(&b->ack, s, REL);
    }
    return NULL;
}
/* wbase/rbase: writer's and reader's mapping of the same pages (equal for the non-alias tests). */
static void run_bulk(const char *name, int kind, uint8_t *wbase, uint8_t *rbase, size_t n, size_t stamp_off, int relaxed, double secs, const char *note) {
    bulk_t *b = calloc(1, sizeof *b); b->wbase = wbase; b->rbase = rbase; b->n = n; b->stamp_off = stamp_off; b->relaxed = relaxed;
    uint64_t *src = aligned_alloc(64, n); if (!src || !b || !wbase) { add_status(name, kind, "ERROR", "out of memory"); return; }
    b->cpu_r = g_npairs ? g_pairs[0][1] : -1; cpu_set_t saved; sched_getaffinity(0, sizeof saved, &saved);
    if (g_npairs) pin_checked(g_pairs[0][0]);
    memset(wbase, 0, stamp_off + 64);
    pthread_t th; pthread_create(&th, NULL, bulk_reader, b);
    double end = now_s() + secs; uint32_t i = 0; int err = 0;
    while (now_s() < end) {
        i++; fill_words(src, n / 8, i);
        double dl = now_s() + 5.0; uint32_t sp = 0;
        while (sdiff(__atomic_load_n(&b->ack, ACQ), i - 1) < 0) { spin_wait_hint(&sp); if (now_s() > dl) { err = 1; break; } }   /* reader finished the previous iteration */
        if (err) break;
        if (relaxed == 2) { __atomic_store_n((uint32_t *)(wbase + stamp_off), i, __ATOMIC_RELEASE); memcpy(wbase, src, n); }   /* fault injection: stamp BEFORE the data */
        else if (relaxed) glue_publish_rlx(wbase, 0, src, n, stamp_off, i); else glue_publish(wbase, stamp_off + 4096, 0, src, n, stamp_off, i);
    }
    { double dl = now_s() + 5.0; uint32_t sp = 0; while (!err && sdiff(__atomic_load_n(&b->ack, ACQ), i) < 0) { spin_wait_hint(&sp); if (now_s() > dl) { err = 1; break; } } }
    __atomic_store_n(&b->stop, 1, REL); pthread_join(th, NULL); sched_setaffinity(0, sizeof saved, &saved);
    if (err) add_status(name, kind, "ERROR", "reader did not acknowledge within 5 s (writer %u iterations)", i);
    else if (relaxed == 2) add_result(name, kind, b->reads, b->reads, b->viol_iters ? 0 : 1, "(FAULT INJECTION: stamp published BEFORE the data; the checker detected %llu bad iterations of %llu: %s)", (unsigned long long)b->viol_iters, (unsigned long long)b->reads, b->viol_iters ? "the verifier can detect a broken publish order" : "NOT DETECTED: the verifier is blind");
    else add_result(name, kind, b->reads, b->reads, b->viol_iters, "(%zu bytes memcpy + %s stamp; bad words %llu; first bad iteration %u; cores %s%s)", n, relaxed ? "RELAXED" : "release", (unsigned long long)b->bad_words, b->first_bad, g_npairs ? g_pairs_txt : "unpinned", note ? note : "");
    free(src); free(b);
}
static uint8_t *anon_map(size_t n) { void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); return p == MAP_FAILED ? NULL : p; }

/* alias: the same memfd mapped twice (memfd + mmap MAP_FIXED + mremap alias like src/memory/task.c). */
#ifdef LITMUS_REAL_TASK   /* src/memory/task.c of libapplegfx-vulkan, compiled into this program UNCHANGED (lagfx_task_create + lagfx_task_map_host_memory = reserve, munmap hole, mremap(old_size=0, MREMAP_FIXED) alias) */
typedef struct lagfx_task lagfx_task_t;
extern lagfx_task_t *lagfx_task_create(size_t vm_size, void **base_out);
extern void lagfx_task_destroy(lagfx_task_t *task);
extern _Bool lagfx_task_map_host_memory(lagfx_task_t *task, uint64_t vm_offset, void *host_addr, uint64_t len, _Bool read_only);
/* log sinks task.c expects from the library (stubs: print to stderr) */
void lagfx_warn_impl(const char *fmt, ...) { va_list ap; va_start(ap, fmt); fputs("lagfx WARN: ", stderr); vfprintf(stderr, fmt, ap); fputc('\n', stderr); va_end(ap); }
void lagfx_err_impl(const char *fmt, ...) { va_list ap; va_start(ap, fmt); fputs("lagfx ERR: ", stderr); vfprintf(stderr, fmt, ap); fputc('\n', stderr); va_end(ap); }
#define LAYER_MODE 2
#define TASK_MODE "REAL (src/memory/task.c compiled in)"
#else
#define LAYER_MODE 0
#define TASK_MODE "REIMPLEMENTED (mremap/mmap-fixed done here, not the real src/memory/task.c)"
#endif
typedef struct { size_t size; int fd; uint8_t *a, *b; int mode; void *task; } alias_t;   /* mode 0: mremap(old_size=0) alias (here), 1: second mmap MAP_FIXED over a reserved range (here), 2: the real lagfx task alias */
static int alias_create(alias_t *al, size_t size, int mode) {
    memset(al, 0, sizeof *al); al->size = size; al->mode = mode; al->fd = (int)syscall(SYS_memfd_create, "litmus", 1u /*MFD_CLOEXEC*/);
    if (al->fd < 0) return -1;
    if (ftruncate(al->fd, (off_t)size) != 0) { close(al->fd); return -2; }
    void *a = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, al->fd, 0); if (a == MAP_FAILED) { close(al->fd); return -3; }
    al->a = a; void *b;
    if (mode == 2) {
#ifdef LITMUS_REAL_TASK
        void *base = NULL; lagfx_task_t *t = lagfx_task_create(size, &base);
        if (!t || !lagfx_task_map_host_memory(t, 0, a, size, 0)) { if (t) lagfx_task_destroy(t); munmap(a, size); close(al->fd); return -5; }
        al->task = t; al->b = base; return 0;
#else
        munmap(a, size); close(al->fd); return -6;
#endif
    }
    if (mode == 0) b = mremap(a, 0, size, MREMAP_MAYMOVE);
    else { void *res = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); b = res == MAP_FAILED ? res : mmap(res, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, al->fd, 0); }
    if (b == MAP_FAILED) { munmap(a, size); close(al->fd); return -4; }
    al->b = b; return 0;
}
static void alias_destroy(alias_t *al) {
#ifdef LITMUS_REAL_TASK
    if (al->task) { lagfx_task_destroy((lagfx_task_t *)al->task); al->b = NULL; }
#endif
    if (al->a) munmap(al->a, al->size); if (al->b) munmap(al->b, al->size); if (al->fd >= 0) close(al->fd); }

/* ---------------------------------------------------------------- stamp monotonic / wrap */
static uint32_t stamp_next(uint32_t s) { uint32_t n = s + 1; return n ? n : 1; }   /* never 0 */
static int stamp_reached(uint32_t cur, uint32_t target) { return sdiff(cur, target) >= 0; }   /* wrap-aware */
typedef struct { uint32_t cell[16]; uint32_t stop; uint64_t reads, back, zero, distinct; int cpu_r; } stamp_t;
static void *stamp_reader(void *p) {
    stamp_t *t = p; pin_checked(t->cpu_r); uint32_t last = 0xFFFFFFFFu - 1000, sp = 0;
    for (;;) {
        uint32_t s = glue_poll(&t->cell[0]);
        t->reads++;
        if (s == 0) t->zero++;   /* the cell starts at "last", so 0 would mean the writer stored 0 */
        else if (s != last) { if (sdiff(s, last) < 0) t->back++; else t->distinct++; last = s; }
        else { if (__atomic_load_n(&t->stop, ACQ)) break; spin_wait_hint(&sp); }
    }
    return NULL;
}
static void run_stamp_tests(double secs) {
    /* (a) predicate unit checks */
    struct { uint32_t cur, target; int want; } cs[] = { {5, 5, 1}, {6, 5, 1}, {4, 5, 0}, {1, 0xFFFFFFFEu, 1}, {0xFFFFFFFEu, 1, 0}, {0xFFFFFFFFu, 0xFFFFFFFFu, 1}, {2, 0xFFFFFFFFu, 1} };
    int bad = 0; for (size_t k = 0; k < sizeof cs / sizeof *cs; k++) bad += stamp_reached(cs[k].cur, cs[k].target) != cs[k].want;
    uint32_t s = 0xFFFFFFFEu; int zero = 0; for (int k = 0; k < 8; k++) { s = stamp_next(s); zero += (s == 0); }
    add_result("stamp-predicate-and-next", K_MUST, 7 + 8, 0, bad + zero, "(wrap-aware (int32)(cur-target)>=0 over %zu cases; next() skips 0: %d zeros)", sizeof cs / sizeof *cs, zero);
    /* informational: plain unsigned >= is wrong across the wrap (a 32-bit stamp that wraps would need the signed form) */
    int rawbad = (1u >= 0xFFFFFFFEu) != 1;
    add_result("stamp-raw-unsigned-ge-across-wrap", K_INFO, 1, 1, rawbad, "(plain unsigned >= says stamp 1 has NOT reached 0xFFFFFFFE although it is 3 ahead after the wrap: harmless only below 2^32 stamps)");
    /* (b) threaded: writer counts through the wrap with release stores, reader acquire loads must never see a stamp go backwards or 0 */
    stamp_t *t = aligned_alloc(64, sizeof *t); memset(t, 0, sizeof *t); t->cell[0] = 0xFFFFFFFFu - 1000; t->cpu_r = g_npairs ? g_pairs[0][1] : -1;
    cpu_set_t saved; sched_getaffinity(0, sizeof saved, &saved); if (g_npairs) pin_checked(g_pairs[0][0]);
    pthread_t th; pthread_create(&th, NULL, stamp_reader, t);
    double end = now_s() + secs; uint32_t cur = t->cell[0]; uint64_t writes = 0, wrapped = 0;
    while (now_s() < end) { for (int k = 0; k < 4096; k++) { uint32_t nx = stamp_next(cur); if (nx < cur) wrapped++; cur = nx; __atomic_store_n(&t->cell[0], cur, __ATOMIC_RELEASE); writes++; } }
    __atomic_store_n(&t->stop, 1, REL); pthread_join(th, NULL); sched_setaffinity(0, sizeof saved, &saved);
    add_result("stamp-monotonic-wrap-threaded", K_MUST, t->reads, t->distinct, t->back + t->zero, "(writes %llu, wraps passed %llu, backwards %llu, zero %llu; cores %s)", (unsigned long long)writes, (unsigned long long)wrapped, (unsigned long long)t->back, (unsigned long long)t->zero, g_npairs ? g_pairs_txt : "unpinned");
    free(t);
}

static void run_cpu_tests(double secs, size_t big) {
    printf("---- CPU litmus tests (%.1f s each) ----\n", secs);
    for (size_t k = 0; k < sizeof LITS / sizeof *LITS; k++) run_slot_test(&LITS[k], secs);
    size_t sizes[3] = { 4096, 65536, big }; const char *nm[3] = { "glue-pattern-4KiB", "glue-pattern-64KiB", "glue-pattern-big" };
    for (int k = 0; k < 3; k++) {
        size_t n = (sizes[k] + 7) & ~(size_t)7, total = ((n + 4095) & ~(size_t)4095) + 4096; uint8_t *m = anon_map(total);
        if (!m) { add_status(nm[k], K_MUST, "ERROR", "mmap %zu bytes failed", total); continue; }
        char label[96]; snprintf(label, sizeof label, "%s", nm[k]);
        run_bulk(label, K_MUST, m, m, n, (n + 4095) & ~(size_t)4095, 0, secs, NULL);
        if (k == 1) run_bulk("selftest-bulk-detects-stamp-before-data", K_MUST, m, m, n, (n + 4095) & ~(size_t)4095, 2, secs / 2 > 0.5 ? 0.5 : secs / 2, NULL);
        if (k == 1) run_bulk("glue-pattern-64KiB-relaxed-stamp-control", K_EXPECT, m, m, n, (n + 4095) & ~(size_t)4095, 1, secs, " [negative control]");
        munmap(m, total);
    }
    for (int mode = 0; mode < 3; mode++) {
#ifdef LITMUS_REAL_TASK
        if (mode == 0) continue;   /* the real task alias (mode 2) is the mremap path */
#else
        if (mode == 2) continue;
#endif
        const char *name = mode == 2 ? "alias-real-lagfx-task-64KiB" : mode ? "alias-memfd-mmap-fixed-64KiB" : "alias-memfd-mremap-64KiB"; alias_t al;
        size_t n = 65536, total = n + 4096; int rc = alias_create(&al, total, mode);
        if (rc) { add_status(name, K_MUST, "SKIPPED", "LOUD: memfd/mmap/mremap alias could not be created (step %d, errno %d); alias ordering NOT TESTED", rc, errno); continue; }
        run_bulk(name, K_MUST, al.a, al.b, n, n, 0, secs, mode == 2 ? " [writer = glue store into the memfd RAM (A), reader = the lagfx task alias (B)]" : " [writer via mapping A, reader via mapping B]");
        alias_destroy(&al);
    }
    run_stamp_tests(secs);
}

/* ---------------------------------------------------------------- GPU part (dlopen) */
#define VKFN_INST(X) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr) X(vkDestroyInstance)
#define VKFN_DEV(X) X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) \
    X(vkCmdFillBuffer) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer) X(vkCmdPipelineBarrier) X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) \
    X(vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkCreateFence) X(vkDestroyFence) X(vkResetFences) \
    X(vkWaitForFences) X(vkQueueSubmit) X(vkInvalidateMappedMemoryRanges) X(vkFlushMappedMemoryRanges) X(vkDeviceWaitIdle)
#define DECL(n) static PFN_##n n;
VKFN_INST(DECL) VKFN_DEV(DECL)
static PFN_vkGetInstanceProcAddr p_gipa; static PFN_vkCreateInstance p_createinst;

#define GW 512
#define GH 512
#define GBYTES (GW * GH * 4)
#define GPAGE 4096
#define GPAGES (GBYTES / GPAGE)
static uint32_t gpu_word(uint32_t it, uint32_t page) { return (it * 2654435761u) ^ (page * 16777619u) ^ 0xA5A5A5A5u; }
NOINLINE uint64_t verify_gpu(const uint32_t *p, uint32_t it, uint64_t *stale, uint64_t *sentinel, uint64_t *first_off) {
    uint64_t bad = 0; *first_off = ~0ull;
    for (uint32_t pg = 0; pg < GPAGES; pg++) {
        uint32_t want = gpu_word(it, pg), prev = gpu_word(it - 1, pg), sen = ~want; const uint32_t *w = p + (size_t)pg * (GPAGE / 4);
        for (uint32_t j = 0; j < GPAGE / 4; j++) if (w[j] != want) { bad++; *stale += (w[j] == prev); *sentinel += (w[j] == sen); if (*first_off == ~0ull) *first_off = (uint64_t)pg * GPAGE + j * 4; }
    }
    return bad;
}
typedef struct {
    void *lib; VkInstance inst; VkPhysicalDevice pd; VkDevice dev; VkQueue q; VkCommandPool pool; VkCommandBuffer cb; VkFence fence;
    VkBuffer devbuf; VkDeviceMemory devmem; VkImage img; VkDeviceMemory imgmem; VkPhysicalDeviceMemoryProperties mp;
    char devname[256]; char driver[64]; uint32_t qfam, vendor, deviceid, apiver, drvver;
} gpu_t;
static gpu_t G;
typedef struct { int idx; VkMemoryPropertyFlags f; VkBuffer buf; VkDeviceMemory mem; void *map; int ok; } stage_t;

static int vk_fail(const char *what, VkResult r) { printf("  GPU: %s failed (VkResult %d)\n", what, (int)r); return 0; }
static int mem_pick(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags avoid) {
    for (uint32_t i = 0; i < G.mp.memoryTypeCount; i++) if ((bits & (1u << i)) && (G.mp.memoryTypes[i].propertyFlags & want) == want && !(G.mp.memoryTypes[i].propertyFlags & avoid)) return (int)i;
    return -1;
}
static const char *flag_s(VkMemoryPropertyFlags f, char *o) {
    snprintf(o, 96, "%s%s%s%s%s", (f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? "DEVICE_LOCAL " : "", (f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) ? "HOST_VISIBLE " : "", (f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ? "HOST_COHERENT " : "", (f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? "HOST_CACHED " : "", f ? "" : "-");
    return o;
}
static int gpu_init(int vk_index) {
    const char *names[] = { "libvulkan.so", "libvulkan.so.1" };
    for (int i = 0; i < 2 && !G.lib; i++) G.lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    if (!G.lib) { printf("  GPU: dlopen(libvulkan.so / libvulkan.so.1) failed: %s\n", dlerror()); return 0; }
    p_gipa = (PFN_vkGetInstanceProcAddr)dlsym(G.lib, "vkGetInstanceProcAddr"); if (!p_gipa) { printf("  GPU: vkGetInstanceProcAddr missing\n"); return 0; }
    p_createinst = (PFN_vkCreateInstance)p_gipa(NULL, "vkCreateInstance"); if (!p_createinst) return 0;
    VkApplicationInfo ai = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "arm64_litmus", .apiVersion = VK_API_VERSION_1_0 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai };
    VkResult r = p_createinst(&ici, NULL, &G.inst); if (r != VK_SUCCESS) return vk_fail("vkCreateInstance", r);
#define LI(n) n = (PFN_##n)p_gipa(G.inst, #n); if (!n) { printf("  GPU: missing %s\n", #n); return 0; }
    VKFN_INST(LI)
    uint32_t nd = 0; vkEnumeratePhysicalDevices(G.inst, &nd, NULL); if (!nd) { printf("  GPU: no physical device\n"); return 0; }
    VkPhysicalDevice *pds = calloc(nd, sizeof *pds); vkEnumeratePhysicalDevices(G.inst, &nd, pds);
    for (uint32_t i = 0; i < nd; i++) { VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(pds[i], &p); printf("  GPU device %u: %s (type %d, vendor 0x%x, device 0x%x, api %u.%u.%u, driver 0x%x)\n", i, p.deviceName, (int)p.deviceType, p.vendorID, p.deviceID, VK_VERSION_MAJOR(p.apiVersion), VK_VERSION_MINOR(p.apiVersion), VK_VERSION_PATCH(p.apiVersion), p.driverVersion); }
    int pick = vk_index >= 0 && (uint32_t)vk_index < nd ? vk_index : 0; G.pd = pds[pick]; free(pds);
    VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(G.pd, &pr);
    snprintf(G.devname, sizeof G.devname, "%s", pr.deviceName); G.vendor = pr.vendorID; G.deviceid = pr.deviceID; G.apiver = pr.apiVersion; G.drvver = pr.driverVersion;
    vkGetPhysicalDeviceMemoryProperties(G.pd, &G.mp);
    uint32_t nq = 0; vkGetPhysicalDeviceQueueFamilyProperties(G.pd, &nq, NULL); VkQueueFamilyProperties *qp = calloc(nq, sizeof *qp); vkGetPhysicalDeviceQueueFamilyProperties(G.pd, &nq, qp);
    int qf = -1; for (uint32_t i = 0; i < nq; i++) if (qp[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT)) { qf = (int)i; break; }
    free(qp); if (qf < 0) { printf("  GPU: no queue family with transfer support\n"); return 0; } G.qfam = (uint32_t)qf;
    float prio = 1.f; VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = G.qfam, .queueCount = 1, .pQueuePriorities = &prio };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    r = vkCreateDevice(G.pd, &dci, NULL, &G.dev); if (r != VK_SUCCESS) return vk_fail("vkCreateDevice", r);
#define LD(n) n = (PFN_##n)vkGetDeviceProcAddr(G.dev, #n); if (!n) { printf("  GPU: missing %s\n", #n); return 0; }
    VKFN_DEV(LD)
    vkGetDeviceQueue(G.dev, G.qfam, 0, &G.q);
    VkCommandPoolCreateInfo cpi = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = G.qfam };
    if ((r = vkCreateCommandPool(G.dev, &cpi, NULL, &G.pool)) != VK_SUCCESS) return vk_fail("vkCreateCommandPool", r);
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = G.pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    if ((r = vkAllocateCommandBuffers(G.dev, &cai, &G.cb)) != VK_SUCCESS) return vk_fail("vkAllocateCommandBuffers", r);
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if ((r = vkCreateFence(G.dev, &fci, NULL, &G.fence)) != VK_SUCCESS) return vk_fail("vkCreateFence", r);
    /* device-local source buffer and image */
    VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = GBYTES, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    if ((r = vkCreateBuffer(G.dev, &bi, NULL, &G.devbuf)) != VK_SUCCESS) return vk_fail("vkCreateBuffer(dev)", r);
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(G.dev, G.devbuf, &mr);
    int mt = mem_pick(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); if (mt < 0) mt = mem_pick(mr.memoryTypeBits, 0, 0);
    VkMemoryAllocateInfo ma = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = (uint32_t)mt };
    if ((r = vkAllocateMemory(G.dev, &ma, NULL, &G.devmem)) != VK_SUCCESS) return vk_fail("vkAllocateMemory(dev)", r);
    vkBindBufferMemory(G.dev, G.devbuf, G.devmem, 0);
    VkImageCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = { GW, GH, 1 }, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
    if ((r = vkCreateImage(G.dev, &ii, NULL, &G.img)) != VK_SUCCESS) return vk_fail("vkCreateImage", r);
    vkGetImageMemoryRequirements(G.dev, G.img, &mr);
    mt = mem_pick(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); if (mt < 0) mt = mem_pick(mr.memoryTypeBits, 0, 0);
    ma.allocationSize = mr.size; ma.memoryTypeIndex = (uint32_t)mt;
    if ((r = vkAllocateMemory(G.dev, &ma, NULL, &G.imgmem)) != VK_SUCCESS) return vk_fail("vkAllocateMemory(image)", r);
    vkBindImageMemory(G.dev, G.img, G.imgmem, 0);
    return 1;
}
static int stage_make(stage_t *s, int idx) {
    memset(s, 0, sizeof *s); s->idx = idx; s->f = G.mp.memoryTypes[idx].propertyFlags;
    VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = GBYTES, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    if (vkCreateBuffer(G.dev, &bi, NULL, &s->buf) != VK_SUCCESS) return 0;
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(G.dev, s->buf, &mr);
    if (!(mr.memoryTypeBits & (1u << idx))) return 0;
    VkMemoryAllocateInfo ma = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = (uint32_t)idx };
    if (vkAllocateMemory(G.dev, &ma, NULL, &s->mem) != VK_SUCCESS) return 0;
    vkBindBufferMemory(G.dev, s->buf, s->mem, 0);
    if (vkMapMemory(G.dev, s->mem, 0, VK_WHOLE_SIZE, 0, &s->map) != VK_SUCCESS) return 0;
    s->ok = 1; return 1;
}
static void stage_free(stage_t *s) { if (s->map) vkUnmapMemory(G.dev, s->mem); if (s->mem) vkFreeMemory(G.dev, s->mem, NULL); if (s->buf) vkDestroyBuffer(G.dev, s->buf, NULL); memset(s, 0, sizeof *s); }
static void range_op(stage_t *s, int flush) {
    VkMappedMemoryRange mr = { .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = s->mem, .offset = 0, .size = VK_WHOLE_SIZE };
    if (flush) vkFlushMappedMemoryRanges(G.dev, 1, &mr); else vkInvalidateMappedMemoryRanges(G.dev, 1, &mr);
}
/* one iteration: GPU fills a device buffer with a per-page pattern, copies buffer->image->staging; with_barrier adds the TRANSFER_WRITE -> HOST_READ barrier. Returns 0 on success. */
static int gpu_iteration(stage_t *s, uint32_t it, int with_barrier) {
    VkCommandBuffer cb = G.cb; vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bb = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    vkBeginCommandBuffer(cb, &bb);
    VkImageMemoryBarrier ib = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = 0, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = G.img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
    for (uint32_t pg = 0; pg < GPAGES; pg++) vkCmdFillBuffer(cb, G.devbuf, (VkDeviceSize)pg * GPAGE, GPAGE, gpu_word(it, pg));
    VkBufferMemoryBarrier bbar = { .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .buffer = G.devbuf, .offset = 0, .size = VK_WHOLE_SIZE };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 1, &bbar, 0, NULL);
    VkBufferImageCopy bic = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { GW, GH, 1 } };
    vkCmdCopyBufferToImage(cb, G.devbuf, G.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
    ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT; ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
    vkCmdCopyImageToBuffer(cb, G.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s->buf, 1, &bic);
    if (with_barrier) {
        VkBufferMemoryBarrier hb = { .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .buffer = s->buf, .offset = 0, .size = VK_WHOLE_SIZE };
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &hb, 0, NULL);
    }
    vkEndCommandBuffer(cb);
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
    if (vkQueueSubmit(G.q, 1, &si, G.fence) != VK_SUCCESS) return 1;
    VkResult w = vkWaitForFences(G.dev, 1, &G.fence, VK_TRUE, 5000000000ull);
    vkResetFences(G.dev, 1, &G.fence);
    return w == VK_SUCCESS ? 0 : 2;
}
static void sentinel_fill(stage_t *s, uint32_t it) {   /* the CPU writes a sentinel into the staging memory first: a stale cache line would show it */
    uint32_t *w = s->map; for (uint32_t pg = 0; pg < GPAGES; pg++) { uint32_t v = ~gpu_word(it, pg); for (uint32_t j = 0; j < GPAGE / 4; j++) w[(size_t)pg * (GPAGE / 4) + j] = v; }
    if (!(s->f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) range_op(s, 1);
}
static void stage_desc(stage_t *s, char *o, size_t n) { char t[96]; snprintf(o, n, "memory type %d [%s]", s->idx, flag_s(s->f, t)); }

/* direct test: GPU result read straight from the staging memory */
static void gpu_direct(const char *name, int kind, stage_t *s, int with_barrier, int invalidate, uint64_t iters, double secs, int inject_skip) {
    uint64_t bad_it = 0, stale = 0, sen = 0, badw = 0, first = ~0ull, done = 0; uint32_t first_it = 0; int err = 0; double end = now_s() + secs; char d[160]; stage_desc(s, d, sizeof d);
    for (uint32_t it = 2; done < iters && now_s() < end; it++) {
        sentinel_fill(s, it);
        int e = inject_skip ? 0 : gpu_iteration(s, it, with_barrier); if (e) { err = e; break; }   /* inject_skip: no GPU work at all (fault injection for the verifier) */
        if (invalidate) range_op(s, 0);
        uint64_t st = 0, sn = 0, fo; uint64_t b = verify_gpu(s->map, it, &st, &sn, &fo);
        done++; if (b) { bad_it++; badw += b; stale += st; sen += sn; if (first == ~0ull) { first = fo; first_it = it; } }
    }
    if (err) { add_status(name, kind, "ERROR", "GPU %s after %llu iterations (%s)", err == 1 ? "vkQueueSubmit failed" : "fence wait timed out/failed (5 s)", (unsigned long long)done, d); return; }
    if (inject_skip) { add_result(name, kind, done, done, bad_it == done ? 0 : 1, "(FAULT INJECTION: the GPU copy was skipped, staging keeps the CPU sentinel; verifier flagged %llu of %llu iterations, sentinel words %llu: %s)", (unsigned long long)bad_it, (unsigned long long)done, (unsigned long long)sen, bad_it == done ? "the verifier detects stale/unwritten staging" : "NOT DETECTED: the verifier is blind"); return; }
    add_result(name, kind, done, done, bad_it, "(%s; barrier=%s invalidate=%s; bad words %llu = stale-previous %llu + CPU-sentinel %llu + other; first bad @iteration %u offset %lld)", d, with_barrier ? "yes" : "NO", invalidate ? "yes" : "no", (unsigned long long)badw, (unsigned long long)stale, (unsigned long long)sen, first_it, first == ~0ull ? -1ll : (long long)first);
}

/* layered test: GPU result -> memcpy into a second mapping (memfd, 2 slots) -> release stamp -> reader thread (other mapping of the same pages, other core) acquire + verify */
typedef struct { uint8_t *rbase; uint32_t ack, stop; uint64_t reads, bad_it, bad_words, stale, sen; uint32_t first_bad; int cpu_r; } lay_t;
static void *lay_reader(void *p) {
    lay_t *l = p; pin_checked(l->cpu_r); uint32_t last = 1, sp = 0; const uint32_t *st = (const uint32_t *)(l->rbase + 2 * (size_t)GBYTES);
    for (;;) {
        uint32_t s = glue_poll(st);
        if (sdiff(s, last + 1) < 0) { if (__atomic_load_n(&l->stop, ACQ)) break; spin_wait_hint(&sp); continue; }
        uint64_t stale = 0, sen = 0, fo; uint64_t b = verify_gpu((const uint32_t *)(l->rbase + (size_t)(s & 1) * GBYTES), s, &stale, &sen, &fo);
        l->reads++; if (b) { l->bad_it++; l->bad_words += b; l->stale += stale; l->sen += sen; if (!l->first_bad) l->first_bad = s; }
        last = s; __atomic_store_n(&l->ack, s, REL);
    }
    return NULL;
}
static void gpu_layered(const char *name, stage_t *s, int invalidate, uint64_t iters, double secs) {
    alias_t al; size_t total = 2 * (size_t)GBYTES + 4096; char d[160]; stage_desc(s, d, sizeof d);
    int rc = alias_create(&al, total, LAYER_MODE); if (rc) { add_status(name, K_MUST, "SKIPPED", "LOUD: memfd alias could not be created (step %d)", rc); return; }
    lay_t *l = calloc(1, sizeof *l); l->rbase = al.b; l->cpu_r = g_npairs ? g_pairs[0][1] : -1; l->ack = 1;
    cpu_set_t saved; sched_getaffinity(0, sizeof saved, &saved); if (g_npairs) pin_checked(g_pairs[0][0]);
    pthread_t th; pthread_create(&th, NULL, lay_reader, l);
    *(uint32_t *)(al.a + 2 * (size_t)GBYTES) = 1; uint64_t done = 0; int err = 0; double end = now_s() + secs; uint32_t it = 2;
    for (; done < iters && now_s() < end; it++, done++) {
        sentinel_fill(s, it);
        if (gpu_iteration(s, it, 1)) { err = 1; break; }
        if (invalidate) range_op(s, 0);
        double dl = now_s() + 5.0; uint32_t sp = 0;
        while (sdiff(__atomic_load_n(&l->ack, ACQ), (int32_t)it - 2) < 0) { spin_wait_hint(&sp); if (now_s() > dl) { err = 2; break; } }   /* the slot's previous user has been verified */
        if (err) break;
        glue_publish(al.a, total, (uint64_t)(it & 1) * GBYTES, s->map, GBYTES, 2 * (uint64_t)GBYTES, it);   /* memcpy from the staging buffer into "guest RAM", then ONE release stamp */
    }
    if (!err) { double dl = now_s() + 5.0; uint32_t sp = 0; while (done && sdiff(__atomic_load_n(&l->ack, ACQ), it - 1) < 0) { spin_wait_hint(&sp); if (now_s() > dl) { err = 2; break; } } }
    __atomic_store_n(&l->stop, 1, REL); pthread_join(th, NULL); sched_setaffinity(0, sizeof saved, &saved);
    if (err) add_status(name, K_MUST, "ERROR", "%s after %llu iterations (%s)", err == 1 ? "GPU submit/fence failed" : "reader did not acknowledge in 5 s", (unsigned long long)done, d);
    else add_result(name, K_MUST, l->reads, l->reads, l->bad_it, "(%s; GPU->staging->memcpy->release stamp->acquire reader via 2nd mapping; bad words %llu (stale %llu, sentinel %llu); first bad iteration %u)", d, (unsigned long long)l->bad_words, (unsigned long long)l->stale, (unsigned long long)l->sen, l->first_bad);
    free(l); alias_destroy(&al);
}

static char g_gpu_json[1500];
static void run_gpu_tests(uint64_t iters, double secs, int vk_index) {
    printf("---- GPU tests (Vulkan via dlopen; %llu iterations or %.0f s per test) ----\n", (unsigned long long)iters, secs);
    if (!gpu_init(vk_index)) {
        printf("########## GPU part SKIPPED: Vulkan instance/device could not be created. Staging visibility NOT TESTED. ##########\n");
        add_status("gpu-all", K_MUST, "SKIPPED", "LOUD: no usable Vulkan (see lines above); GPU visibility NOT TESTED");
        snprintf(g_gpu_json, sizeof g_gpu_json, "{\"status\":\"SKIPPED\"}"); return;
    }
    printf("  GPU in use: %s (vendor 0x%x device 0x%x api %u.%u.%u driver 0x%x)\n", G.devname, G.vendor, G.deviceid, VK_VERSION_MAJOR(G.apiver), VK_VERSION_MINOR(G.apiver), VK_VERSION_PATCH(G.apiver), G.drvver);
    char mt[1200] = ""; int has_coh = 0, has_cached = 0, has_nc = 0, pos = 0;
    for (uint32_t i = 0; i < G.mp.memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = G.mp.memoryTypes[i].propertyFlags; char t[96]; printf("  memory type %u: heap %u, %s\n", i, G.mp.memoryTypes[i].heapIndex, flag_s(f, t));
        if (f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) { if (f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) has_coh = 1; else has_nc = 1; if (f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) has_cached = 1; }
        pos += snprintf(mt + pos, sizeof mt - pos, "%s\"%u:0x%x\"", i ? "," : "", i, (unsigned)f);
    }
    printf("  host-visible kinds: coherent=%s cached=%s non-coherent=%s\n", has_coh ? "yes" : "no", has_cached ? "yes" : "no", has_nc ? "yes" : "no");
    char dn[300]; { int o = 0; for (const char *p = G.devname; *p && o < 280; p++) { if (*p == '"' || *p == '\\') dn[o++] = '\\'; if ((unsigned char)*p >= 32) dn[o++] = *p; } dn[o] = 0; }
    snprintf(g_gpu_json, sizeof g_gpu_json, "{\"status\":\"RAN\",\"device\":\"%s\",\"vendor\":%u,\"device_id\":%u,\"api\":\"%u.%u.%u\",\"driver_version\":%u,\"coherent\":%s,\"cached\":%s,\"noncoherent\":%s,\"memory_types\":[%s]}", dn, G.vendor, G.deviceid, VK_VERSION_MAJOR(G.apiver), VK_VERSION_MINOR(G.apiver), VK_VERSION_PATCH(G.apiver), G.drvver, has_coh ? "true" : "false", has_cached ? "true" : "false", has_nc ? "true" : "false", mt);
    /* staging memory types like the glue picks them: first type in the buffer's memoryTypeBits with HOST_VISIBLE|HOST_COHERENT; plus a cached one and a non-coherent one when they exist */
    VkBuffer probe; VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = GBYTES, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE };
    vkCreateBuffer(G.dev, &bi, NULL, &probe); VkMemoryRequirements mr; vkGetBufferMemoryRequirements(G.dev, probe, &mr); vkDestroyBuffer(G.dev, probe, NULL);
    const VkMemoryPropertyFlags V = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, C = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, CA = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    int tg = mem_pick(mr.memoryTypeBits, V | C, 0), tc = mem_pick(mr.memoryTypeBits, V | C | CA, 0), tn = mem_pick(mr.memoryTypeBits, V, C);
    if (tc == tg) tc = -1;
    stage_t s; int main_idx = tg >= 0 ? tg : tn; int main_inval = tg < 0;
    if (main_idx < 0) { add_status("gpu-staging", K_MUST, "SKIPPED", "LOUD: no host-visible memory type usable for a staging buffer; GPU visibility NOT TESTED"); return; }
    if (tg < 0) printf("  NOTE: only NON-coherent host-visible memory exists: the main test uses vkInvalidateMappedMemoryRanges\n");
    if (stage_make(&s, main_idx)) {
        gpu_direct(main_inval ? "gpu-staging-noncoherent-barrier-invalidate" : "gpu-staging-coherent-barrier", K_MUST, &s, 1, main_inval, iters, secs, 0);
        gpu_direct(main_inval ? "gpu-staging-noncoherent-NO-barrier-invalidate" : "gpu-staging-coherent-NO-barrier", K_INFO, &s, 0, main_inval, iters / 2 + 1, secs, 0);
        gpu_direct("selftest-gpu-verifier-detects-missing-gpu-write", K_MUST, &s, 1, main_inval, 20, secs, 1);
        gpu_layered(main_inval ? "gpu-layered-noncoherent-memcpy-release-acquire" : "gpu-layered-coherent-memcpy-release-acquire", &s, main_inval, iters, secs);
        stage_free(&s);
    } else add_status("gpu-staging-main", K_MUST, "ERROR", "could not create the staging buffer on memory type %d", main_idx);
    if (tc >= 0) {
        if (stage_make(&s, tc)) { gpu_direct("gpu-staging-coherent-cached-barrier", K_MUST, &s, 1, 0, iters, secs, 0); gpu_direct("gpu-staging-coherent-cached-NO-barrier", K_INFO, &s, 0, 0, iters / 2 + 1, secs, 0); stage_free(&s); }
        else add_status("gpu-staging-coherent-cached", K_MUST, "ERROR", "could not create the staging buffer on memory type %d", tc);
    }
    if (tn >= 0 && !main_inval) {
        if (stage_make(&s, tn)) { gpu_direct("gpu-staging-noncoherent-barrier-invalidate", K_MUST, &s, 1, 1, iters, secs, 0); gpu_direct("gpu-staging-noncoherent-barrier-NO-invalidate", K_INFO, &s, 1, 0, iters / 2 + 1, secs, 0); stage_free(&s); }
        else add_status("gpu-staging-noncoherent", K_MUST, "ERROR", "could not create the staging buffer on memory type %d", tn);
    }
    vkDeviceWaitIdle(G.dev);
}

/* ---------------------------------------------------------------- JSON + main */
static void jstr(FILE *o, const char *s) { fputc('"', o); for (; *s; s++) { if (*s == '"' || *s == '\\') { fputc('\\', o); fputc(*s, o); } else if ((unsigned char)*s >= 32) fputc(*s, o); } fputc('"', o); }
int main(int argc, char **argv) {
    double secs = 3.0, gsecs = 15.0; uint64_t giters = 3000; size_t big = 17301504; int nogpu = 0, gpuonly = 0, vk_index = -1; const char *pair = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--secs") && i + 1 < argc) secs = atof(argv[++i]);
        else if (!strcmp(argv[i], "--quick")) { secs = 1.0; giters = 300; gsecs = 5.0; }
        else if (!strcmp(argv[i], "--no-gpu")) nogpu = 1;
        else if (!strcmp(argv[i], "--gpu-only")) gpuonly = 1;
        else if (!strcmp(argv[i], "--gpu-iters") && i + 1 < argc) giters = strtoull(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--gpu-secs") && i + 1 < argc) gsecs = atof(argv[++i]);
        else if (!strcmp(argv[i], "--big-size") && i + 1 < argc) big = (size_t)strtoull(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--pair") && i + 1 < argc) pair = argv[++i];
        else if (!strcmp(argv[i], "--vk-index") && i + 1 < argc) vk_index = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { printf("usage: %s [--secs N] [--quick] [--no-gpu] [--gpu-only] [--gpu-iters N] [--gpu-secs N] [--big-size BYTES] [--pair A,B] [--vk-index N]\n", argv[0]); return 0; }
        else { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
    }
    if (big < 4096) big = 4096;
    detect_cpus(pair);
    printf("arm64_litmus: built for %s\n", ARCH_NAME);
    if (!IS_ARM64) printf("########## THIS IS NOT AN ARM64 RUN (%s, strongly ordered x86 TSO for plain loads/stores). Results say NOTHING about ARM64 ordering; the relaxed negative controls cannot show reordering here. ##########\n", ARCH_NAME);
    printf("store code: %s\nalias code: %s\nhv_dma_written: stub (counts calls); the real one only invalidates JIT code pages\n", GLUE_MODE, TASK_MODE);
    printf("hardware: %s\nallowed cpus (capacity or max kHz): %s\ntest core pairs: %s\n", g_hw[0] ? g_hw : "(unknown)", g_cpu_desc, g_pairs_txt);
    if (!gpuonly) run_cpu_tests(secs, big);
    if (!nogpu) run_gpu_tests(giters, gsecs, vk_index);
    else { printf("########## GPU part SKIPPED (--no-gpu). GPU visibility NOT TESTED. ##########\n"); add_status("gpu-all", K_MUST, "SKIPPED", "LOUD: --no-gpu"); snprintf(g_gpu_json, sizeof g_gpu_json, "{\"status\":\"SKIPPED\"}"); }
    int npass = 0, nviol = 0, nexp = 0, nnot = 0, nskip = 0, nerr = 0, relaxed_seen = 0;
    for (int i = 0; i < NR; i++) {
        const char *s = R[i].status;
        if (!strcmp(s, "PASS")) npass++; else if (!strcmp(s, "VIOLATION")) nviol++; else if (!strcmp(s, "EXPECTED-FAIL-SEEN")) nexp++; else if (!strcmp(s, "NOT-OBSERVED")) nnot++; else if (!strcmp(s, "SKIPPED")) nskip++; else nerr++;
        if ((!strcmp(R[i].name, "mp-relaxed") || !strcmp(R[i].name, "glue-pattern-64KiB-relaxed-stamp-control")) && R[i].viol) relaxed_seen = 1;
    }
    const char *detect = !IS_ARM64 ? "not-applicable-x86" : relaxed_seen ? "yes" : "no-reordering-observed";
    const char *overall = g_must_violation ? "VIOLATION" : (nskip || nerr || g_incomplete) ? "PASS-WITH-GAPS" : "PASS";
    printf("==== summary: %d PASS, %d VIOLATION, %d EXPECTED-FAIL-SEEN, %d NOT-OBSERVED, %d SKIPPED, %d ERROR; overall %s ====\n", npass, nviol, nexp, nnot, nskip, nerr, overall);
    printf("detection ability of the negative controls: %s\n", detect);
    if (IS_ARM64 && !relaxed_seen) printf("NOTE: no reordering was observed in the relaxed controls on this arm64 run: the correct-pattern PASS results are weaker evidence (the test did not demonstrate that it can detect reordering here).\n");
    if (!IS_ARM64) printf("NOTE: x86 run: 0 violations in the relaxed controls is normal and is NOT evidence about ARM64.\n");
    if (g_pin_failed) printf("NOTE: sched_setaffinity failed at least once (not allowed on this system): threads ran unpinned, cross-core coverage is weaker.\n");
    /* JSON line */
    printf("LITMUS_JSON {\"schema\":1,\"arch\":\"%s\",\"is_arm64\":%s,\"glue\":\"%s\",\"alias\":\"%s\",\"levels\":\"L2 cpu litmus, L3 vulkan writeback; NOT L4 henge jit, NOT L5 guest\",\"hardware\":", ARCH_NAME, IS_ARM64 ? "true" : "false", strncmp(GLUE_MODE, "REAL", 4) ? "reimplemented" : "real", strncmp(TASK_MODE, "REAL", 4) ? "reimplemented" : "real"); jstr(stdout, g_hw);
    printf(",\"cpus\":"); jstr(stdout, g_cpu_desc); printf(",\"pairs\":"); jstr(stdout, g_pairs_txt); printf(",\"pin_failed\":%s", g_pin_failed ? "true" : "false");
    printf(",\"secs\":%.1f,\"detects_reordering\":\"%s\",\"overall\":\"%s\",\"counts\":{\"pass\":%d,\"violation\":%d,\"expected_fail_seen\":%d,\"not_observed\":%d,\"skipped\":%d,\"error\":%d},\"tests\":[", secs, detect, overall, npass, nviol, nexp, nnot, nskip, nerr);
    for (int i = 0; i < NR; i++) {
        printf("%s{\"name\":", i ? "," : ""); jstr(stdout, R[i].name); printf(",\"kind\":\"%s\",\"status\":\"%s\",\"iters\":%llu,\"observed\":%llu,\"violations\":%llu,\"detail\":", kind_s(R[i].kind), R[i].status, (unsigned long long)R[i].iters, (unsigned long long)R[i].observed, (unsigned long long)R[i].viol);
        jstr(stdout, R[i].extra); printf("}");
    }
    printf("],\"gpu\":%s}\n", g_gpu_json[0] ? g_gpu_json : "{\"status\":\"SKIPPED\"}");
    fflush(stdout);
    return g_must_violation ? 1 : 0;
}
