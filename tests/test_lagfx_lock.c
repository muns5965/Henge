/* Host concurrency test for stage 2 of the device-lock narrowing (docs/research/device-lock-narrowing-design.md, section 8): the REAL glue devices/pvg_lagfx.c (its lagfx_mu, the tick's trylock,
   the write_memory ordering, the stop / lost handling) on top of the REAL libapplegfx-vulkan (built from the lagfx worktree: the library's device, protocol state and ARM64 deferred-completion
   queue, linked from libapplegfx-vulkan.a). HOST HARNESS, not the device: x86_64 Linux, a real recursive pthread mutex standing in for HvMachine.dev_mu, flat RAM, a counter for the GIC.
   What is MOCKED: the GPU. The "GPU work" the completion queue waits for is a mock with a settable finish time (the library's own queue, stamps, IRQ batching and write_memory path run for
   real; no Vulkan call is made by this test, no fence is waited on); the model drain submits it through the library's internal submit API from INSIDE a real library entry (a doorbell write
   whose ring read is intercepted), so the glue's lock, section end, catch-up and teardown guard are the production ones.
   Modes: own_lock=0 (default: the gfx window is under dev_mu, the drain takes dev_mu then lagfx_mu) and own_lock=1 (HV_LOCK_NARROW bit 2: the drain takes lagfx_mu only; the hooks take dev_mu inside).
   Checks (each mode): no deadlock (progress watchdog + alarm); every stamp issued is visible at the end, never decreasing, never 0 (monitor thread); for every stamp the guest observes, the
   write-back that preceded it is complete in the bytes it reads (acquire load of the cell, closed loop per slot: under TSan a missing release/acquire pair is a reported race); the last IRQ
   was raised after the last stamp was written; the display hooks (run inside the library, taking dev_mu) keep a dev_mu-guarded invariant; display cause bits signalled while a drain holds
   lagfx_mu are all read; the tick's polls that failed on trylock lose nothing (all stamps retire, skips are counted and are > 0 when the lock is held across ticks).
   Stop: threads keep calling while hv_pvg_lagfx_destroy runs: nothing crashes (ASan), every work object is released exactly once, no stamp is written after destroy returns, entries are no-ops afterwards.
   GPU lost: the library's latch is set; the first tick calls the lost hook exactly once and keeps retiring.
   Build/run: tools/lagfx-lock-test.sh <build dir>   Usage: test_lagfx_lock [iterations] */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../core/machine.h"
#include "../host/vm.h"
#define HV_LOCKSTAT_DEFINE
#include "../core/hv_lockstat.h"
#include "../devices/gicv3.h"

#define HV_WITH_LAGFX 1
/* the library's internals (the same -I and defines as the library's own unit tests) */
#include "protocol/state.h"
#include "protocol/arm64_completion.h"
#include "device.h"
#include "vulkan/instance.h"

#if defined(__SANITIZE_THREAD__)
#define UNDER_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define UNDER_TSAN 1
#endif
#endif
#ifndef UNDER_TSAN
#define UNDER_TSAN 0
#endif

/* ---- the machine: flat RAM, dev_mu, a GIC counter ---- */
#define RB 0x70000000ull
#define RSZ (24u << 20)
static uint8_t *ram;
static HvMachine M;
void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t len) {
    (void)m;
    if (pa < RB || len > RSZ || pa - RB > RSZ - len) return NULL;
    return ram + (pa - RB);
}
static _Atomic uint64_t dma_calls;
void hv_dma_written(HvMachine *m, uint64_t pa, uint64_t len) { (void)m, (void)pa, (void)len; atomic_fetch_add(&dma_calls, 1); }
void hv_vm_set_scanout_filter(HvScanoutFilter f) { (void)f; }
void hv_vm_set_gpu_lost_probe(int (*p)(void)) { (void)p; }

static pthread_mutex_t dev_mu;
static void lock_init(void) {
    pthread_mutexattr_t ra;
    pthread_mutexattr_init(&ra);
    pthread_mutexattr_settype(&ra, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&dev_mu, &ra);
}
static __thread int tl_dev;   /* this thread's dev_mu nesting depth (the lock-class statistics' own depth is only kept while they are on) */
void hv_dev_lock_cls(HvMachine *m, int cls) {
    (void)m;
    tl_dev++;
    if (pthread_mutex_trylock(&dev_mu) == 0) { hv_lk_acquired(cls, 0, 0); return; }
    uint64_t l0 = hv_lk_on() ? hv_lk_now() : 0;
    pthread_mutex_lock(&dev_mu);
    hv_lk_acquired(cls, 1, l0 ? hv_lk_now() - l0 : 0);
}
void hv_dev_lock(HvMachine *m) { hv_dev_lock_cls(m, HV_LK_OTHER); }
void hv_dev_unlock(HvMachine *m) { (void)m; tl_dev--; hv_lk_releasing(); pthread_mutex_unlock(&dev_mu); }

/* Test-only interposition on the glue's mutex calls (macros that apply ONLY to the glue's translation unit below, undone right after it): they let the tests (1) simulate a thread being
   descheduled right after the OUTERMOST unlock of lagfx_mu, (2) tell which phase of the redrive worker's loop a callback runs in (tl_unlocks: outermost lagfx_mu unlocks since the worker last
   took rd_mu = since the top of its loop; >= 1 means "inside g_catchup"), (3) measure how soon the worker retakes lagfx_mu after releasing it. Everything is forwarded to the real call. */
static int t_mutex_lock(pthread_mutex_t *m);
static int t_mutex_trylock(pthread_mutex_t *m);
static int t_mutex_unlock(pthread_mutex_t *m);
#define pthread_mutex_lock t_mutex_lock
#define pthread_mutex_trylock t_mutex_trylock
#define pthread_mutex_unlock t_mutex_unlock
#include "../devices/pvg_lagfx.c"   /* the production glue, compiled into this test so its statics are reachable */
#undef pthread_mutex_lock
#undef pthread_mutex_trylock
#undef pthread_mutex_unlock

/* ---- the guest layout ---- */
#define NSLOT 2
#define SLOT0 1
#define SURF_PAGES 8u                       /* 8 x 16 KiB per slot: the "surface" a command writes back */
#define STAMP_PFN ((RB >> 14) + 8u)         /* stamp cell of slot s at (STAMP_PFN << 14) + 4 s */
#define SURF_BASE(s) (RB + 0x400000ull + (uint64_t)(s) * 0x100000ull)
static _Atomic uint32_t *cellp(uint32_t slot) { return (_Atomic uint32_t *)hv_phys_ptr(&M, ((uint64_t)STAMP_PFN << 14) + 4u * slot, 4); }
static uint32_t cell(uint32_t slot) { return atomic_load_explicit(cellp(slot), memory_order_acquire); }

/* ---- bookkeeping ---- */
static _Atomic int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); bad++; } } while (0)
static _Atomic int stop_all, drains_done;
static _Atomic uint64_t progress;
static _Atomic uint64_t irqs;
static _Atomic uint32_t irq_seen[8];        /* the cell value each slot had when the LAST interrupt was raised */
static _Atomic uint32_t issued[8];
static _Atomic uint64_t stamp_regress, wb_bad, obs_n;
static _Atomic uint64_t works_made, works_released;
static _Atomic uint32_t observed[8];         /* the guest's acknowledgement: the highest stamp it has read AND verified (closed loop) */
static _Atomic uint64_t disp_a, disp_b_dummy;
static uint64_t disp_b;                      /* dev_mu-guarded: a and b move together */
static uint64_t disp_a_g;
static _Atomic uint32_t cause_signalled, cause_read;
static _Atomic int lost_calls;
static HvPvgLagfx *G;
static HvWbGuard wbg;
static int own_lock;

/* ---- the interposed mutex calls (see above) ---- */
static __thread unsigned tl_post_unlock_us;   /* > 0: sleep this long right after the outermost unlock of lagfx_mu (a preemption between the unlock and whatever follows) */
static __thread int tl_unlocks;
static __thread uint64_t tl_unlock_ts;
static _Atomic unsigned long long gap_n, gap_sum_ns, gap_min_ns = ~0ull, gap_max_ns;   /* worker: release of lagfx_mu -> g_catchup's retake */
static void gap_note(HvPvgLagfx *g) {
    if (tl_unlocks != 1 || !tl_unlock_ts || !pthread_equal(pthread_self(), g->rd_thr)) return;
    uint64_t gp = hv_lk_now() - tl_unlock_ts; tl_unlock_ts = 0;
    atomic_fetch_add(&gap_n, 1); atomic_fetch_add(&gap_sum_ns, gp);
    unsigned long long c = atomic_load(&gap_min_ns); while (gp < c && !atomic_compare_exchange_weak(&gap_min_ns, &c, gp)) {}
    c = atomic_load(&gap_max_ns); while (gp > c && !atomic_compare_exchange_weak(&gap_max_ns, &c, gp)) {}
}
static int t_mutex_lock(pthread_mutex_t *m) {
    HvPvgLagfx *g = __atomic_load_n(&G, __ATOMIC_ACQUIRE);
    if (g && m == &g->rd_mu) tl_unlocks = 0;   /* the top of the worker's loop (the tick / destroy take rd_mu too: their counter is not used) */
    int r = pthread_mutex_lock(m);
    if (g && m == &g->mu && r == 0) gap_note(g);
    return r;
}
static int t_mutex_trylock(pthread_mutex_t *m) {
    HvPvgLagfx *g = __atomic_load_n(&G, __ATOMIC_ACQUIRE);
    int r = pthread_mutex_trylock(m);
    if (g && m == &g->mu && r == 0) gap_note(g);
    return r;
}
static int t_mutex_unlock(pthread_mutex_t *m) {
    HvPvgLagfx *g = __atomic_load_n(&G, __ATOMIC_ACQUIRE);
    int outer = g && m == &g->mu && g->depth == 0;   /* g_unlock has already decremented depth and still owns the mutex here: depth 0 = the outermost release */
    int r = pthread_mutex_unlock(m);
    if (outer) {
        tl_unlocks++;
        tl_unlock_ts = hv_lk_now();
        if (tl_post_unlock_us) { struct timespec ts = { 0, (long)tl_post_unlock_us * 1000 }; nanosleep(&ts, NULL); }
    }
    return r;
}

void hv_gicv3_pend(HvGic *g, int intid) {
    (void)g, (void)intid;
    atomic_fetch_add(&irqs, 1);
    for (uint32_t s = SLOT0; s < SLOT0 + NSLOT; s++) atomic_store(&irq_seen[s], cell(s));
}

/* the shell hooks the library calls from inside a drain: they take dev_mu, exactly as devices/pvg_lite.c's do */
static void test_display_hook(void *opaque, const uint32_t *cmd, uint32_t len) {
    (void)opaque, (void)cmd, (void)len;
    hv_dev_lock_cls(&M, HV_LK_GPU);
    disp_a_g++; disp_b++;
    hv_dev_unlock(&M);
    atomic_fetch_add(&disp_a, 1);
}
static const uint8_t *test_surface_hook(void *opaque, uint32_t mapping) {
    (void)opaque, (void)mapping;
    static __thread uint8_t snap[0x400];
    hv_dev_lock_cls(&M, HV_LK_GPU);
    memset(snap, 0x5a, sizeof snap);
    hv_dev_unlock(&M);
    return snap;
}
static void test_lost_hook(void *opaque) { (void)opaque; atomic_fetch_add(&lost_calls, 1); }

/* ---- mock GPU work: finishes at an absolute time; wait(timeout) sleeps up to the timeout like a bounded fence wait ---- */
typedef struct { uint64_t ready_ns; _Atomic int released; } Mock;
static bool mock_wait(void *o, uint64_t timeout_ns, bool *failed) {
    Mock *m = o; (void)failed;
    uint64_t now = hv_lk_now();
    if (now >= m->ready_ns) return true;
    if (timeout_ns) {
        uint64_t rem = m->ready_ns - now;
        uint64_t nap = rem < timeout_ns ? rem : timeout_ns;
        struct timespec ts = { 0, (long)(nap > 2000000 ? 2000000 : nap) };
        nanosleep(&ts, NULL);
        return hv_lk_now() >= m->ready_ns;
    }
    return false;
}
static void mock_rel(void *o) { Mock *m = o; if (atomic_exchange(&m->released, 1) == 0) atomic_fetch_add(&works_released, 1); else atomic_fetch_add(&bad, 1); }

/* ---- the model drain: runs INSIDE lagfx_mmio_write (doorbell 0x1008) through an intercepted ring read, so it holds lagfx_mu exactly as a real drain does ---- */
static lagfx_protocol_t *P;
static bool (*real_read)(void *, uint64_t, uint64_t, void *);
typedef struct { int slot; unsigned wait_us, lat_us; } Job;
static __thread Job *tl_job;
static _Atomic int job_ran;

static void model_drain(Job *j) {
    uint32_t slot = (uint32_t)j->slot;
    uint32_t stamp = atomic_load(&issued[slot]);   /* already incremented by the caller */
    lagfx_cmd_header_t h; memset(&h, 0, sizeof h); h.opcode = 0x24; h.length = 12; h.stamp = stamp;
    lagfx_arm64_submit_ctx_t *c = lagfx_arm64_submit_begin(P, slot, &h);
    if (!c) { atomic_fetch_add(&bad, 1); return; }
    Mock *m = calloc(1, sizeof *m);
    m->ready_ns = hv_lk_now() + (uint64_t)j->lat_us * 1000u;
    atomic_fetch_add(&works_made, 1);
    lagfx_arm64_gpu_work_t w = { m, mock_wait, mock_rel };
    lagfx_arm64_submit_add_work(c, &w);
    /* a display command found on a child channel: the library calls the shell's display hook (dev_mu inside lagfx_mu) */
    { uint8_t cmd[16] = {0}; cmd[0] = 8; cmd[4] = 16; if (G && ((lagfx_device_t *)P->dev)->shell_ext.display_command) ((lagfx_device_t *)P->dev)->shell_ext.display_command(((lagfx_device_t *)P->dev)->desc.shell.opaque, slot, cmd, sizeof cmd); }
    { uint8_t d[0x400]; size_t n = 0; lagfx_device_t *dv = P->dev; if (dv->shell_ext.get_surface_desc) dv->shell_ext.get_surface_desc(dv->desc.shell.opaque, 3, d, sizeof d, &n); }
    /* the GPU write-back into the guest surface, 16 KiB at a time through the real write_memory callback (bulk writes open a write-back group) */
    { lagfx_device_t *dv = P->dev; static __thread uint32_t page[0x4000 / 4];
      for (unsigned i = 0; i < 0x4000 / 4; i++) page[i] = stamp;
      for (uint32_t pg = 0; pg < SURF_PAGES; pg++) dv->desc.shell.write_memory(dv->desc.shell.opaque, SURF_BASE(slot) + (uint64_t)pg * 0x4000, 0x4000, page); }
    if (j->wait_us) { struct timespec ts = { 0, (long)j->wait_us * 1000 }; nanosleep(&ts, NULL); }   /* the bounded fence wait inside the drain */
    lagfx_arm64_submit_end(P, c);
}
static bool test_read_memory(void *opaque, uint64_t gpa, uint64_t len, void *dst) {
    if (tl_job) { Job *j = tl_job; tl_job = NULL; model_drain(j); atomic_fetch_add(&job_ran, 1); return false; }   /* ends the real drain right after the model ran */
    return real_read(opaque, gpa, len, dst);
}

/* one command, through the production entry (hv_pvg_lagfx_write): own_lock=0 takes dev_mu first like the machine's dispatch, own_lock=1 does not */
static void run_job(int slot, unsigned wait_us, unsigned lat_us) {
    Job j = { slot, wait_us, lat_us };
    atomic_fetch_add(&issued[slot], 1);
    tl_job = &j;
    if (!own_lock) hv_dev_lock_cls(&M, HV_LK_GPU);
    /* the doorbell value (wp 16, rp stays 0 because the intercepted drain stops at its first read): the real drain starts, reads the header, and the interception runs the model */
    hv_pvg_lagfx_write(G, 0x1008, 16);
    if (!own_lock) hv_dev_unlock(&M);
    tl_job = NULL;
}

/* ---- threads ---- */
typedef struct { int slot; int n; unsigned wait_us, lat_us; } DrainArg;
static void *t_drain(void *arg) {
    DrainArg *a = arg;
    for (int i = 0; i < a->n; i++) {
        uint32_t want = atomic_load(&issued[a->slot]);
        for (int k = 0; atomic_load(&observed[a->slot]) < want && k < 20000 && !atomic_load(&stop_all); k++) usleep(100);   /* closed loop: the guest reuses the surface only after it saw the stamp */
        unsigned lat = a->lat_us ? (unsigned)(rand() % (a->lat_us + 1)) : 0;
        run_job(a->slot, a->wait_us, lat);
        atomic_fetch_add(&progress, 1);
    }
    atomic_fetch_add(&drains_done, 1);
    return NULL;
}
static void *t_tick(void *arg) {
    (void)arg;
    while (!atomic_load(&stop_all)) {
        hv_dev_lock_cls(&M, HV_LK_TICK);
        hv_pvg_lagfx_poll(G);            /* the production tick call: dev_mu held, lagfx_mu by trylock only */
        hv_dev_unlock(&M);
        usleep(500);
    }
    return NULL;
}
static void *t_vcpu(void *arg) {   /* hammers lagfx_mu with short guest MMIO reads that do not poll the queue (0x1014 display cause bits, 0x1500) and collects cause bits */
    (void)arg;
    uint64_t n = 0;
    while (!atomic_load(&stop_all)) {
        uint32_t v = (uint32_t)hv_pvg_lagfx_read(G, 0x1014);
        if (v) atomic_fetch_or(&cause_read, v);
        (void)hv_pvg_lagfx_read(G, 0x1500);
        if ((++n & 7) == 0) usleep(20);
    }
    return NULL;
}
/* another device's MMIO (xhci / virtio shape): short work under dev_mu; how long did it wait for the lock while GPU drains ran? (the user-visible metric of the narrowing) */
static _Atomic uint64_t dv_ops, dv_wait_sum_ns, dv_wait_max_ns;
static void *t_devvcpu(void *arg) {
    (void)arg;
    while (!atomic_load(&stop_all)) {
        uint64_t t0 = hv_lk_now();
        hv_dev_lock_cls(&M, HV_LK_XHCI);
        uint64_t w = hv_lk_now() - t0;
        hv_dev_unlock(&M);
        atomic_fetch_add(&dv_ops, 1); atomic_fetch_add(&dv_wait_sum_ns, w);
        uint64_t cur = atomic_load(&dv_wait_max_ns);
        while (w > cur && !atomic_compare_exchange_weak(&dv_wait_max_ns, &cur, w)) {}
        usleep(100);
    }
    return NULL;
}
static void *t_signal(void *arg) {   /* the tick's display_events_tick shape: cause bits signalled with dev_mu held, lock-free into the library */
    (void)arg;
    uint32_t b = 0;
    while (!atomic_load(&stop_all)) {
        hv_dev_lock_cls(&M, HV_LK_TICK);
        uint32_t bit = 1u << (b++ & 3);
        atomic_fetch_or(&cause_signalled, bit);
        hv_pvg_lagfx_signal_display(G, bit);
        hv_dev_unlock(&M);
        usleep(700);
    }
    return NULL;
}
static void *t_guest(void *arg) {   /* the guest: poll the stamp cell (acquire), verify the write-back that precedes it, acknowledge */
    int slot = (int)(intptr_t)arg;
    uint32_t last = 0;
    while (!atomic_load(&stop_all)) {
        uint32_t v = cell((uint32_t)slot);
        if (v < last || (last && v == 0)) atomic_fetch_add(&stamp_regress, 1);
        if (v != last) {
            const uint32_t *w = (const uint32_t *)hv_phys_ptr(&M, SURF_BASE(slot), SURF_PAGES * 0x4000);
            int ok = 1;
            for (uint32_t i = 0; i < SURF_PAGES * 0x4000 / 4; i += 97) if (w[i] < v) ok = 0;   /* the bytes of stamp v (or a later one, never earlier) */
            if (!ok) atomic_fetch_add(&wb_bad, 1);
            atomic_fetch_add(&obs_n, 1);
            last = v;
            atomic_store(&observed[slot], v);
        }
        usleep(50);
    }
    return NULL;
}

static HvLkSnap lk0[HV_LK_NALL], lk1[HV_LK_NALL];
static void new_world(int lock_mode, unsigned narrow) {
    memset(ram, 0, RSZ);
    hv_lk_set_narrow(narrow);
    atomic_store(&stop_all, 0); atomic_store(&drains_done, 0); atomic_store(&progress, 0); atomic_store(&irqs, 0);
    for (int i = 0; i < 8; i++) { atomic_store(&issued[i], 0); atomic_store(&observed[i], 0); atomic_store(&irq_seen[i], 0); }
    atomic_store(&stamp_regress, 0); atomic_store(&wb_bad, 0); atomic_store(&obs_n, 0); atomic_store(&works_made, 0); atomic_store(&works_released, 0);
    atomic_store(&cause_signalled, 0); atomic_store(&cause_read, 0); atomic_store(&lost_calls, 0); atomic_store(&job_ran, 0);
    disp_a_g = disp_b = 0; atomic_store(&disp_a, 0);
    own_lock = lock_mode;
    const char *why = NULL;
    setenv("LAGFX_ARM64_EXEC", "1", 1);
    HvPvgLagfx *ng = hv_pvg_lagfx_create(&M, NULL, 5, &why);   /* the worker thread is already running and its mutex hooks read G: publish atomically */
    __atomic_store_n(&G, ng, __ATOMIC_RELEASE);
    if (!G) { printf("FAIL cannot create the library device: %s\n", why ? why : "?"); exit(2); }
    hv_wbg_init(&wbg);
    hv_pvg_lagfx_set_display_hook(G, test_display_hook, NULL);
    hv_pvg_lagfx_set_surface_hook(G, test_surface_hook, NULL);
    hv_pvg_lagfx_set_lost_hook(G, test_lost_hook, NULL);
    hv_pvg_lagfx_set_wbguard(G, &wbg);
    lagfx_device_t *dv = G->dev;
    P = dv->protocol_state;
    if (!lagfx_arm64_cq_enable(P)) { printf("FAIL the completion queue did not enable (not ARM64 mode?)\n"); exit(2); }
    P->ring_base_pfn = STAMP_PFN;
    P->ring_armed = true; P->ring_size = 0x10000; P->ring_base_gpa = RB + 0x200000; P->ring_start_offset = 0; P->read_ptr = P->write_ptr = 0;
    real_read = dv->desc.shell.read_memory;
    dv->desc.shell.read_memory = test_read_memory;
}

static void watchdog_wait(int expect_drains, int ms_limit) {
    uint64_t last = 0; int stalled = 0;
    while (atomic_load(&drains_done) < expect_drains) {
        usleep(100000);
        uint64_t p = atomic_load(&progress);
        if (p == last) { if (++stalled * 100 > ms_limit) { printf("FAIL no progress for %d ms: deadlock or livelock (own_lock=%d)\n", ms_limit, own_lock); fflush(stdout); _exit(3); } } else stalled = 0;
        last = p;
    }
}

/* ---- storm: the three-way race of drains, ticks, vCPU reads and cause signals, then the invariants ---- */
static void storm(int lock_mode, int ndrain, unsigned wait_us, unsigned lat_us, const char *tag) {
    new_world(lock_mode, lock_mode ? HV_LK_NARROW_GPU : 0);
    for (int c = 0; c < HV_LK_NALL; c++) { atomic_store(&hv_lk[c].hold_max_ns, 0); atomic_store(&hv_lk[c].wait_max_ns, 0); }   /* maxima are per run */
    hv_lk_snapshot(lk0);
    pthread_t d[NSLOT], tk, v0, v1, sg, gu[NSLOT], dvc;
    DrainArg da[NSLOT];
    atomic_store(&dv_ops, 0); atomic_store(&dv_wait_sum_ns, 0); atomic_store(&dv_wait_max_ns, 0);
    uint64_t t0 = hv_lk_now();
    pthread_create(&dvc, NULL, t_devvcpu, NULL);
    for (int s = 0; s < NSLOT; s++) pthread_create(&gu[s], NULL, t_guest, (void *)(intptr_t)(SLOT0 + s));
    pthread_create(&tk, NULL, t_tick, NULL);
    pthread_create(&v0, NULL, t_vcpu, NULL); pthread_create(&v1, NULL, t_vcpu, NULL);
    pthread_create(&sg, NULL, t_signal, NULL);
    for (int s = 0; s < NSLOT; s++) { da[s] = (DrainArg){ SLOT0 + s, ndrain, wait_us, lat_us }; pthread_create(&d[s], NULL, t_drain, &da[s]); }
    watchdog_wait(NSLOT, 10000);
    for (int s = 0; s < NSLOT; s++) pthread_join(d[s], NULL);
    /* every command is submitted; the tick (and catch-up) alone must now retire the rest */
    int settled = 0;
    for (int k = 0; k < 400 && !settled; k++) {
        usleep(5000);
        settled = 1;
        for (int s = SLOT0; s < SLOT0 + NSLOT; s++) if (cell((uint32_t)s) != atomic_load(&issued[s])) settled = 0;
    }
    usleep(30000);
    atomic_store(&stop_all, 1);
    pthread_join(tk, NULL); pthread_join(v0, NULL); pthread_join(v1, NULL); pthread_join(sg, NULL); pthread_join(dvc, NULL);
    for (int s = 0; s < NSLOT; s++) pthread_join(gu[s], NULL);
    double wall_ms = (double)(hv_lk_now() - t0) / 1e6;
    hv_lk_snapshot(lk1);
    for (int s = SLOT0; s < SLOT0 + NSLOT; s++) {
        CHECK(cell((uint32_t)s) == atomic_load(&issued[s]), "%s own_lock=%d slot %d: final stamp %u != last issued %u (a completion was lost)", tag, lock_mode, s, cell((uint32_t)s), atomic_load(&issued[s]));
        CHECK(atomic_load(&irq_seen[s]) == atomic_load(&issued[s]), "%s own_lock=%d slot %d: the last interrupt saw stamp %u, final is %u (an interrupt was not raised after the last stamp)", tag, lock_mode, s, atomic_load(&irq_seen[s]), atomic_load(&issued[s]));
    }
    CHECK(atomic_load(&job_ran) == NSLOT * ndrain, "%s own_lock=%d: %d jobs ran, expected %d", tag, lock_mode, atomic_load(&job_ran), NSLOT * ndrain);
    CHECK(atomic_load(&stamp_regress) == 0, "%s own_lock=%d: stamp cell went backwards or to 0 %llu time(s)", tag, lock_mode, (unsigned long long)atomic_load(&stamp_regress));
    CHECK(atomic_load(&wb_bad) == 0, "%s own_lock=%d: %llu stamp(s) were visible before their write-back", tag, lock_mode, (unsigned long long)atomic_load(&wb_bad));
    CHECK(atomic_load(&obs_n) > 0, "%s own_lock=%d: the guest observed no stamp", tag, lock_mode);
    CHECK(disp_a_g == disp_b && disp_a_g == (uint64_t)NSLOT * (uint64_t)ndrain, "%s own_lock=%d: display hook invariant: a=%llu b=%llu expected %d", tag, lock_mode, (unsigned long long)disp_a_g, (unsigned long long)disp_b, NSLOT * ndrain);
    /* cause bits: a final signal then read must be seen, and everything read was signalled */
    hv_pvg_lagfx_signal_display(G, 8u); atomic_fetch_or(&cause_signalled, 8u);
    uint32_t last_rd = (uint32_t)hv_pvg_lagfx_read(G, 0x1014); atomic_fetch_or(&cause_read, last_rd);
    CHECK((last_rd & 8u) != 0, "%s own_lock=%d: the last display cause bit was lost", tag, lock_mode);
    CHECK((atomic_load(&cause_read) & ~atomic_load(&cause_signalled)) == 0, "%s own_lock=%d: a cause bit appeared that nobody signalled", tag, lock_mode);
    CHECK((atomic_load(&cause_signalled) & ~atomic_load(&cause_read)) == 0, "%s own_lock=%d: a signalled cause bit was never read (lost)", tag, lock_mode);
    CHECK(atomic_load(&works_released) == atomic_load(&works_made), "%s own_lock=%d: work objects made %llu, released %llu", tag, lock_mode, (unsigned long long)atomic_load(&works_made), (unsigned long long)atomic_load(&works_released));
    CHECK(hv_lk_depth == 0, "%s own_lock=%d: main thread dev_mu depth %d", tag, lock_mode, hv_lk_depth);
    CHECK(G->depth == 0, "%s own_lock=%d: lagfx_mu depth %d at rest", tag, lock_mode, G->depth);
    CHECK(atomic_load(&wbg.seq) % 2 == 0, "%s own_lock=%d: a write-back group was left open (seq %llu)", tag, lock_mode, (unsigned long long)atomic_load(&wbg.seq));
    CHECK(atomic_load(&wbg.groups) > 0, "%s own_lock=%d: no write-back group was ever opened", tag, lock_mode);
    { /* P0-2 counters: exactly the reads made here, nothing waited (no drain is running) */
        unsigned long long a0 = atomic_load(&G->rd_1018.n), b0 = atomic_load(&G->rd_100c.n);
        for (int k = 0; k < 3; k++) { (void)hv_pvg_lagfx_read(G, 0x1018); (void)hv_pvg_lagfx_read(G, 0x100c); (void)hv_pvg_lagfx_read(G, 0x1014); }
        unsigned long long c0 = atomic_load(&G->rd_1014.n), d0 = atomic_load(&G->wr_db.n), e0 = atomic_load(&G->rd_other.n), f0 = atomic_load(&G->wr_other.n);
        (void)hv_pvg_lagfx_read(G, 0x1014); (void)hv_pvg_lagfx_read(G, 0x1000); (void)hv_pvg_lagfx_read(G, 0x1040);
        hv_pvg_lagfx_write(G, 0x1008, 0); hv_pvg_lagfx_write(G, 0x1020, 0); hv_pvg_lagfx_write(G, 0x1004, 0);
        CHECK(atomic_load(&G->rd_1014.n) == c0 + 1 && atomic_load(&G->rd_other.n) == e0 + 2 && atomic_load(&G->wr_db.n) == d0 + 2 && atomic_load(&G->wr_other.n) == f0 + 1,
              "%s own_lock=%d: class counters moved by 1014=%llu rother=%llu wdb=%llu wother=%llu, expected 1 / 2 / 2 / 1", tag, lock_mode, (unsigned long long)(atomic_load(&G->rd_1014.n) - c0), (unsigned long long)(atomic_load(&G->rd_other.n) - e0), (unsigned long long)(atomic_load(&G->wr_db.n) - d0), (unsigned long long)(atomic_load(&G->wr_other.n) - f0));
        CHECK(atomic_load(&G->rd_1018.n) == a0 + 3 && atomic_load(&G->rd_100c.n) == b0 + 3, "%s own_lock=%d: read counters moved by %llu / %llu, expected 3 / 3", tag, lock_mode, (unsigned long long)(atomic_load(&G->rd_1018.n) - a0), (unsigned long long)(atomic_load(&G->rd_100c.n) - b0));
    }
    char ls[1800]; hv_pvg_lagfx_lockstat(G, ls, sizeof ls);
    CHECK(strstr(ls, " r1018_n=") && strstr(ls, " r100c_wait_max_ms="), "%s own_lock=%d: the g7-lagfx-mu line lacks the per-register read fields: %s", tag, lock_mode, ls);
    CHECK(strstr(ls, " r1014_n=") && strstr(ls, " wdb_wait_max_ms=") && strstr(ls, " rother_waited=") && strstr(ls, " wother_wait_ms=") && strstr(ls, " rd_run=") < strstr(ls, " r1014_n="), "%s own_lock=%d: the g7-lagfx-mu line lacks the appended class fields (or they precede rd_run): %s", tag, lock_mode, ls);
    if (wait_us) CHECK(atomic_load(&G->st_hold_max_ns) >= (unsigned long long)wait_us * 1000ull, "%s own_lock=%d: hold_max %.2f ms is below the %u us a drain slept inside lagfx_mu (hold accounting lost after the unlock move)", tag, lock_mode, (double)atomic_load(&G->st_hold_max_ns) / 1e6, wait_us);
    unsigned long long skips = atomic_load(&G->st_skip);
    if (lock_mode && wait_us) CHECK(skips > 0, "%s own_lock=1: no tick poll ever failed the trylock although drains held lagfx_mu for %u us (the retry path was not exercised)", tag, wait_us);
    printf("INFO host harness %s own_lock=%d: wall %.0f ms, %d commands x %d slots (drain holds lagfx_mu %u us, GPU latency up to %u us), guest observed %llu stamps, irqs %llu; dev_mu gpu_doorbell: %llu acquisitions, hold sum %.1f ms max %.2f ms; tick: hold max %.2f ms; other-device vCPU lock wait (dev_mu): %llu ops, mean %.1f us, max %.2f ms\n  %s",
           tag, lock_mode, wall_ms, ndrain, NSLOT, wait_us, lat_us, (unsigned long long)atomic_load(&obs_n), (unsigned long long)atomic_load(&irqs),
           (unsigned long long)(lk1[HV_LK_GPU].n - lk0[HV_LK_GPU].n), (double)(lk1[HV_LK_GPU].hold_ns - lk0[HV_LK_GPU].hold_ns) / 1e6, (double)lk1[HV_LK_GPU].hold_max_ns / 1e6, (double)lk1[HV_LK_TICK].hold_max_ns / 1e6,
           (unsigned long long)atomic_load(&dv_ops), atomic_load(&dv_ops) ? (double)atomic_load(&dv_wait_sum_ns) / 1e3 / (double)atomic_load(&dv_ops) : 0.0, (double)atomic_load(&dv_wait_max_ns) / 1e6, ls);
    hv_pvg_lagfx_destroy(G);
}

/* ---- stop: destroy while everything is running ---- */
static void stop_test(int lock_mode) {
    new_world(lock_mode, lock_mode ? HV_LK_NARROW_GPU : 0);
    pthread_t d[NSLOT], tk, v0, sg, gu[NSLOT];
    DrainArg da[NSLOT];
    for (int s = 0; s < NSLOT; s++) pthread_create(&gu[s], NULL, t_guest, (void *)(intptr_t)(SLOT0 + s));
    pthread_create(&tk, NULL, t_tick, NULL); pthread_create(&v0, NULL, t_vcpu, NULL); pthread_create(&sg, NULL, t_signal, NULL);
    for (int s = 0; s < NSLOT; s++) { da[s] = (DrainArg){ SLOT0 + s, 1000000, 300, 4000 }; pthread_create(&d[s], NULL, t_drain, &da[s]); }   /* effectively endless: stopped by stop_all */
    usleep(150000);
    uint64_t made_before = atomic_load(&works_made);
    {   /* the GPU perf snapshot takes no lock: with drains running (they hold lagfx_mu) it answers at once, live */
        HvPvgLagfxPerf pf; memset(&pf, 0, sizeof pf); uint64_t tp = hv_lk_now(); int prc = hv_pvg_lagfx_perf(G, &pf); double pms = (double)(hv_lk_now() - tp) / 1e6;
        CHECK(prc == 0 && !pf.is_final && pf.have_hold && pms < 50.0, "stop own_lock=%d: perf snapshot during running drains rc=%d final=%d hold=%d took %.2f ms (live, lock-free)", lock_mode, prc, pf.is_final, pf.have_hold, pms);
    }
    uint64_t t0 = hv_lk_now();
    hv_pvg_lagfx_destroy(G);   /* the VM stops: entries already inside finish (bounded), the device is freed, work released */
    double destroy_ms = (double)(hv_lk_now() - t0) / 1e6;
    {   /* after destroy: the reading captured just before the device was freed (the runner's row at stop) */
        HvPvgLagfxPerf pf; memset(&pf, 0, sizeof pf); int prc = hv_pvg_lagfx_perf(G, &pf);
        CHECK(prc == 1 && pf.is_final && pf.have_hold, "stop own_lock=%d: perf snapshot after destroy rc=%d final=%d hold=%d (the last reading)", lock_mode, prc, pf.is_final, pf.have_hold);
    }
    uint32_t c1[NSLOT], c2[NSLOT];
    for (int s = 0; s < NSLOT; s++) c1[s] = cell((uint32_t)(SLOT0 + s));
    usleep(100000);                                 /* the drain / tick / vCPU threads are still calling the (dead) entries */
    for (int s = 0; s < NSLOT; s++) c2[s] = cell((uint32_t)(SLOT0 + s));
    atomic_store(&stop_all, 1);
    for (int s = 0; s < NSLOT; s++) pthread_join(d[s], NULL);
    pthread_join(tk, NULL); pthread_join(v0, NULL); pthread_join(sg, NULL);
    for (int s = 0; s < NSLOT; s++) pthread_join(gu[s], NULL);
    for (int s = 0; s < NSLOT; s++) CHECK(c1[s] == c2[s], "stop own_lock=%d slot %d: a stamp was written after destroy returned (%u -> %u)", lock_mode, SLOT0 + s, c1[s], c2[s]);
    CHECK(atomic_load(&works_released) == atomic_load(&works_made), "stop own_lock=%d: work objects made %llu, released %llu (leak or double release)", lock_mode, (unsigned long long)atomic_load(&works_made), (unsigned long long)atomic_load(&works_released));
    CHECK(hv_pvg_lagfx_read(G, 0x1014) == 0, "stop own_lock=%d: a read after destroy returned a value", lock_mode);
    CHECK(made_before > 0, "stop own_lock=%d: nothing ran before the stop", lock_mode);
    printf("INFO host harness stop own_lock=%d: %llu work objects before the stop, destroy took %.1f ms with drains, ticks and reads in flight; all released once, no write after destroy\n", lock_mode, (unsigned long long)made_before, destroy_ms);
}

/* ---- GPU lost ---- */
static void lost_test(int lock_mode) {
    new_world(lock_mode, lock_mode ? HV_LK_NARROW_GPU : 0);
    lagfx_device_t *dv = G->dev;
    if (!dv->vk) { printf("INFO host harness lost own_lock=%d: SKIPPED (the library has no Vulkan device on this host: nothing to latch)\n", lock_mode); hv_pvg_lagfx_destroy(G); return; }
    pthread_t tk;
    pthread_create(&tk, NULL, t_tick, NULL);
    for (int i = 0; i < 5; i++) run_job(SLOT0, 0, 200000);   /* work that is still pending when the GPU is lost */
    usleep(10000);
    CHECK(atomic_load(&lost_calls) == 0 && !hv_pvg_lagfx_lost_seen(G), "lost own_lock=%d: lost reported before the latch", lock_mode);
    __atomic_store_n(&dv->vk->device_lost, 1, __ATOMIC_RELEASE);   /* the library's sticky latch (src/vulkan/command.c) */
    usleep(60000);
    CHECK(atomic_load(&lost_calls) == 1 && hv_pvg_lagfx_lost_seen(G) == 1, "lost own_lock=%d: lost hook called %d time(s), expected exactly 1", lock_mode, atomic_load(&lost_calls));
    for (int i = 0; i < 20; i++) { run_job(SLOT0 + 1, 0, 0); usleep(1000); }
    usleep(60000);
    CHECK(atomic_load(&lost_calls) == 1, "lost own_lock=%d: lost hook called %d times after more ticks (must stay 1)", lock_mode, atomic_load(&lost_calls));
    CHECK(cell(SLOT0 + 1) == atomic_load(&issued[SLOT0 + 1]), "lost own_lock=%d: after the loss, commands that need no GPU no longer complete (stamp %u of %u)", lock_mode, cell(SLOT0 + 1), atomic_load(&issued[SLOT0 + 1]));
    atomic_store(&stop_all, 1);
    pthread_join(tk, NULL);
    hv_pvg_lagfx_destroy(G);   /* teardown after a loss: pending work released once */
    CHECK(atomic_load(&works_released) == atomic_load(&works_made), "lost own_lock=%d: work objects made %llu, released %llu", lock_mode, (unsigned long long)atomic_load(&works_made), (unsigned long long)atomic_load(&works_released));
    printf("INFO host harness lost own_lock=%d: the latch was seen once by the tick, hook called once, later commands still completed, teardown released every work object\n", lock_mode);
}

/* ======================= review of 0af5e54 (g_catchup in the worker, hold timestamp, class counters, log buffer) ======================= */

/* (f) What "hold_max_ms" means. The clock read for the hold ends INSIDE the critical section; only the max compare / store is after the unlock. A thread that is descheduled right after the
   unlock (simulated by the interposed unlock: tl_post_unlock_us) must not show up as hold time, and a real hold must. */
static void hold_meaning_test(void) {
    new_world(1, HV_LK_NARROW_GPU);
    atomic_store(&G->st_hold_max_ns, 0);
    g_lock(G); { struct timespec ts = { 0, 3000000 }; nanosleep(&ts, NULL); } g_unlock(G);   /* a real 3 ms hold */
    double real_ms = (double)atomic_load(&G->st_hold_max_ns) / 1e6;
    CHECK(real_ms >= 3.0 && real_ms < 60.0, "hold meaning: a real 3 ms hold was recorded as %.3f ms", real_ms);
    atomic_store(&G->st_hold_max_ns, 0);
    tl_post_unlock_us = 25000;   /* "preempted for 25 ms right after the unlock" (the lock is free during that time: another thread can take it) */
    for (int i = 0; i < 4; i++) { g_lock(G); g_unlock(G); }
    tl_post_unlock_us = 0;
    double post_ms = (double)atomic_load(&G->st_hold_max_ns) / 1e6;
    CHECK(post_ms < 5.0, "hold meaning: hold_max %.3f ms after 4 empty critical sections each followed by a 25 ms post-unlock delay: time spent AFTER the unlock is counted as lock hold", post_ms);
    printf("INFO host harness hold-meaning: a real 3 ms hold -> hold_max %.3f ms; four empty sections with 25 ms descheduling after the unlock -> hold_max %.3f ms (must stay near 0)\n", real_ms, post_ms);
    hv_pvg_lagfx_destroy(G);
}

/* (f) st_max is now also called without lagfx_mu (hold after the unlock, per-class waits, tick skip run): it must be an exact, never-decreasing maximum under concurrency.
   8 threads push interleaved ascending values (thread i: i, i+8, i+16, ...) while a monitor watches the cell: it must never go down, and it must end at the largest value pushed. */
static _Atomic unsigned long long sm_cell; static _Atomic int sm_go; enum { SM_N = 150000, SM_T = 8 };
static void *t_stmax(void *arg) {
    unsigned long long id = (unsigned long long)(uintptr_t)arg;
    while (!atomic_load(&sm_go)) {}
    for (unsigned long long i = 0; i < SM_N; i++) st_max(&sm_cell, 1 + id + i * SM_T);
    return NULL;
}
static void st_max_test(void) {
    pthread_t t[SM_T]; atomic_store(&sm_cell, 0); atomic_store(&sm_go, 0);
    for (int i = 0; i < SM_T; i++) pthread_create(&t[i], NULL, t_stmax, (void *)(uintptr_t)i);
    atomic_store(&sm_go, 1);
    unsigned long long last = 0, drops = 0, samples = 0; int running = 1;
    while (running) {
        unsigned long long v = atomic_load(&sm_cell); samples++;
        if (v < last) drops++;
        last = v;
        running = v < (unsigned long long)SM_N * SM_T;   /* the largest value pushed is 1 + 7 + (N-1) * 8 = 8 N */
        if (samples > 2000000000ull) break;
    }
    for (int i = 0; i < SM_T; i++) pthread_join(t[i], NULL);
    unsigned long long fin = atomic_load(&sm_cell);
    CHECK(drops == 0 && fin == (unsigned long long)SM_N * SM_T, "st_max: the maximum went down %llu time(s) / ended at %llu, expected %llu (a smaller value overwrote a larger one)", drops, fin, (unsigned long long)SM_N * SM_T);
    printf("INFO host harness st_max: %d threads x %d ascending pushes, %llu monitor samples: the maximum never decreased (%llu drops), ended at %llu\n", SM_T, SM_N, samples, drops, fin);
}

/* (g) The diagnostic buffer. hv_vm_gfx_diag(gl, 3200) = hv_pvg_lite_chan_diag (devices/pvg_lite.c, READ-ONLY here) = the "gfx-ch:" line (root + up to MAX_CHANNELS-1 = 15 channel records), then
   THIS file's g7-lagfx-mu line (hv_pvg_lagfx_lockstat), then the "g7-pump-snap:" line; every append is clamped to the buffer, so what could happen is silent truncation of the LAST line(s).
   Worst case = every counter at its type's maximum width. The gfx-ch and pump-snap formats below are the ones in pvg_lite.c (the file cannot be linked into this host harness); keep them in step. */
#define GL_CAP 3200
static void gl_budget_test(void) {
    new_world(1, HV_LK_NARROW_GPU);
    /* every statistic of the glue at the widest value of its type */
    atomic_store(&G->st_acq, ~0ull); atomic_store(&G->st_contended, ~0ull); atomic_store(&G->st_wait_ns, ~0ull); atomic_store(&G->st_wait_max_ns, ~0ull); atomic_store(&G->st_hold_max_ns, ~0ull);
    atomic_store(&G->st_try, ~0ull); atomic_store(&G->st_skip, ~0ull); atomic_store(&G->st_skip_run, ~0ull); atomic_store(&G->st_skip_run_max, ~0ull); atomic_store(&G->st_gap_max_ns, ~0ull);
    atomic_store(&G->st_catchup, ~0ull); atomic_store(&G->st_polls, ~0ull); atomic_store(&G->st_rd_defer, ~0ull); atomic_store(&G->st_rd_run, ~0ull); atomic_store(&G->st_rd_catchup, ~0ull);
    LagfxWaitStat *ws[6] = { &G->rd_1018, &G->rd_100c, &G->rd_1014, &G->wr_db, &G->rd_other, &G->wr_other };
    for (int i = 0; i < 6; i++) { atomic_store(&ws[i]->n, ~0ull); atomic_store(&ws[i]->waited, ~0ull); atomic_store(&ws[i]->wait_ns, ~0ull); atomic_store(&ws[i]->wait_max_ns, ~0ull); }
    atomic_store(&G->lost_seen, -2147483647 - 1); G->rd_on = -2147483647 - 1;   /* the widest %d: 11 characters */
    static char big[16384];
    size_t full = hv_pvg_lagfx_lockstat(G, big, sizeof big);
    CHECK(full > 0 && full < sizeof big - 1 && big[full - 1] == '\n', "gl: the lockstat line is not newline-terminated at a 16 KiB capacity (len %zu)", full);
    /* exactly sized buffer: the line fits without being cut (snprintf would have cut a line that needs cap > len) */
    static char exact[16384];
    size_t again = hv_pvg_lagfx_lockstat(G, exact, full + 1);
    CHECK(again == full && memcmp(big, exact, full) == 0, "gl: cap=len+1 gave %zu bytes, the full line is %zu (the line needs more than len+1 bytes?)", again, full);
    size_t cut = hv_pvg_lagfx_lockstat(G, exact, full);   /* one byte short: must report a cut (len < full) so the check above is a real discriminator */
    CHECK(cut == full - 1, "gl: with cap=len the function reports %zu, expected %zu (truncation discriminator)", cut, full - 1);
    /* the other two lines of hv_pvg_lite_chan_diag, at their widest */
    char chbuf[4096]; size_t cl = 0;
#define APP(...) do { int k_ = snprintf(chbuf + cl, sizeof chbuf - cl, __VA_ARGS__); cl += (size_t)k_; } while (0)
    unsigned long long M64 = ~0ull; unsigned M32 = 0xffffffffu;
    APP("gfx-ch: root wp=%x rp=%x db=%llu age_ms=%llu", M32, M32, M64, M64);
    for (uint32_t ch = 1; ch < 16; ch++) APP(" | ch%u wr=%x rd=%x pend=%x db=%llu age_ms=%llu", ch, M32, M32, M32, M64, M64);
    APP("\n");
    size_t chlen = cl;
    char pump[256];
    int pl = snprintf(pump, sizeof pump, "g7-pump-snap: ok=%llu refused_open=%llu discarded_torn=%llu held=%d narrow_off=%d\n", M64, M64, M64, 1, 1);
    size_t total = chlen + full + (size_t)pl;
    printf("INFO host harness gl budget (every counter at its maximum width): gfx-ch line %zu + g7-lagfx-mu line %zu + g7-pump-snap line %d = %zu bytes of %d (+1 NUL)\n", chlen, full, pl, total, GL_CAP);
    CHECK(total + 1 <= GL_CAP, "gl: worst case needs %zu bytes (+NUL) but gl[%d]: the last line(s) would be truncated", total, GL_CAP);
    /* the real clamping logic of the diagnostic: append three lines into a GL_CAP buffer exactly as chan_diag does and compare with the unclamped concatenation */
    static char gl[GL_CAP]; size_t len = 0;
    memcpy(gl, chbuf, chlen); len = chlen; gl[len] = 0;
    if (len + 1 < sizeof gl) len += hv_pvg_lagfx_lockstat(G, gl + len, sizeof gl - len);
    { int k = snprintf(gl + len, sizeof gl - len, "%s", pump); if (k > 0) len = len + (size_t)k < sizeof gl ? len + (size_t)k : sizeof gl - 1; }
    CHECK(len == total && strstr(gl, "g7-pump-snap:") && gl[len - 1] == '\n', "gl: assembled length %zu != unclamped %zu, or the last line is cut", len, total);
    hv_pvg_lagfx_destroy(G);
}

/* ---- redrive worker + g_catchup (a)(b)(c)(d): a mock "held command" in the library (a64_held_chan_mask + a64_redrive), consumed exactly once per redrive ---- */
static _Atomic int rd_items;                       /* held commands in the mock library */
static _Atomic unsigned long long rd_fed, rd_consumed, rd_calls, rd_calls_worker, rd_calls_cu, rd_empty, rd_ctx_bad, rd_cu_after_close, rd_noprog;
static unsigned rd_fence_us, rd_lat_us;
static int rd_inject_owed;                         /* every redrive leaves an owed poll (= a tick found lagfx_mu busy) */
static _Atomic int rd_in_cu;
static _Atomic uint32_t rd_rr;
static void mock_redrive(lagfx_protocol_t *p) {   /* runs inside lagfx_device_poll_completions: lagfx_mu AND the library's exec lock are held by this thread */
    int worker = pthread_equal(pthread_self(), G->rd_thr);
    atomic_fetch_add(&rd_calls, 1);
    if (G->depth < 1) atomic_fetch_add(&rd_ctx_bad, 1);                       /* the caller must hold lagfx_mu */
    if (worker) { atomic_fetch_add(&rd_calls_worker, 1); if (tl_dev) atomic_fetch_add(&rd_ctx_bad, 1); }   /* the worker must NOT hold dev_mu */
    int cu = worker && tl_unlocks >= 1;                                      /* the worker already released lagfx_mu once in this iteration: this is g_catchup's poll */
    if (atomic_load(&rd_items) <= 0) { atomic_fetch_add(&rd_empty, 1); p->a64_held_chan_mask = 0; return; }   /* a redrive with nothing held = a duplicate */
    /* closed loop like t_drain: a slot's surface is rewritten only after the guest saw (and verified) the previous stamp of that slot; with no such slot the held command stays held (a dependency that is not met yet) */
    int pick = -1;
    for (uint32_t k = 0; k < NSLOT && pick < 0; k++) { uint32_t s = SLOT0 + (atomic_load(&rd_rr) + k) % NSLOT; if (atomic_load(&observed[s]) >= atomic_load(&issued[s])) pick = (int)s; }
    if (pick < 0) { atomic_fetch_add(&rd_noprog, 1); return; }
    if (cu) { atomic_fetch_add(&rd_calls_cu, 1); atomic_store(&rd_in_cu, 1); }
    if (rd_inject_owed) atomic_store(&G->poll_owed, 1);
    if (rd_fence_us) { struct timespec ts = { 0, (long)rd_fence_us * 1000 }; nanosleep(&ts, NULL); }   /* the bounded fence wait */
    int left = atomic_fetch_sub(&rd_items, 1) - 1;
    atomic_fetch_add(&rd_consumed, 1);
    atomic_fetch_add(&rd_rr, 1);
    uint32_t slot = (uint32_t)pick;
    atomic_fetch_add(&issued[slot], 1);
    Job j = { (int)slot, 0, rd_lat_us };
    model_drain(&j);                                                          /* submit + display hook + write-back + completion work, as a drain does */
    if (left <= 0) p->a64_held_chan_mask = 0;                                 /* (the feeder takes lagfx_mu + exec lock: it cannot interleave) */
    if (cu) { if (atomic_load(&G->closing)) atomic_fetch_add(&rd_cu_after_close, 1); atomic_store(&rd_in_cu, 0); }
}
static void rd_reset(unsigned fence_us, unsigned lat_us, int inject) {
    atomic_store(&rd_items, 0); atomic_store(&rd_fed, 0); atomic_store(&rd_consumed, 0); atomic_store(&rd_calls, 0); atomic_store(&rd_calls_worker, 0); atomic_store(&rd_calls_cu, 0);
    atomic_store(&rd_empty, 0); atomic_store(&rd_ctx_bad, 0); atomic_store(&rd_cu_after_close, 0); atomic_store(&rd_noprog, 0); atomic_store(&rd_in_cu, 0); atomic_store(&rd_rr, 0);
    atomic_store(&gap_n, 0); atomic_store(&gap_sum_ns, 0); atomic_store(&gap_min_ns, ~0ull); atomic_store(&gap_max_ns, 0);
    rd_fence_us = fence_us; rd_lat_us = lat_us; rd_inject_owed = inject;
    P->a64_redrive = mock_redrive; P->a64_held_chan_mask = 0;
}
static void feed_one(void) {   /* a held command appears in the library (under lagfx_mu + exec lock, like any state change of the protocol) */
    g_lock(G); lagfx_a64_exec_lock(P);
    atomic_fetch_add(&rd_items, 1); atomic_fetch_add(&rd_fed, 1); P->a64_held_chan_mask = 1;
    lagfx_a64_exec_unlock(P); g_unlock(G);
}
static int wait_until(int (*pred)(void), int ms) { for (int k = 0; k < ms * 10; k++) { if (pred()) return 1; usleep(100); } return pred(); }
static int pr_rd_run_1(void) { return atomic_load(&G->st_rd_run) >= 1; }
static int pr_rd_run_2(void) { return atomic_load(&G->st_rd_run) >= 2; }
static int pr_catchup_1(void) { return atomic_load(&G->st_rd_catchup) >= 1; }

static int cu_r;
static void *run_cu(void *a) { (void)a; if (!g_enter(G)) return NULL; cu_r = g_catchup(G); g_leave(G); return NULL; }
/* (a) deterministic: the worker pays exactly ONE owed poll after a redrive, no more, none when nothing is owed; a busy lock loses nothing; concurrent callers pay an owed poll once. */
static void catchup_once_test(void) {
    new_world(1, HV_LK_NARROW_GPU);
    CHECK(G->rd_on == 1, "catchup: the redrive worker is not running");
    rd_reset(0, 0, 1);
    feed_one();
    pthread_mutex_lock(&G->rd_mu); G->rd_flag = 1; pthread_cond_signal(&G->rd_cv); pthread_mutex_unlock(&G->rd_mu);   /* = rd_wake */
    CHECK(wait_until(pr_catchup_1, 2000), "catchup: the owed poll left by the redrive was not paid by the worker (rd_catchup=%llu)", (unsigned long long)atomic_load(&G->st_rd_catchup));
    usleep(20000);
    CHECK(atomic_load(&rd_calls) == 1 && atomic_load(&rd_consumed) == 1 && atomic_load(&rd_empty) == 0, "catchup: redrive calls %llu, consumed %llu, empty %llu: the held command was driven %s",
          (unsigned long long)atomic_load(&rd_calls), (unsigned long long)atomic_load(&rd_consumed), (unsigned long long)atomic_load(&rd_empty), atomic_load(&rd_calls) > 1 ? "more than once" : "never");
    CHECK(atomic_load(&G->st_catchup) == 1 && atomic_load(&G->st_rd_catchup) == 1 && atomic_load(&G->poll_owed) == 0 && atomic_load(&G->st_rd_run) == 1,
          "catchup: catchup=%llu rd_catchup=%llu owed=%d rd_run=%llu, expected 1 / 1 / 0 / 1 (one owed poll, paid once)", (unsigned long long)atomic_load(&G->st_catchup), (unsigned long long)atomic_load(&G->st_rd_catchup), atomic_load(&G->poll_owed), (unsigned long long)atomic_load(&G->st_rd_run));
    uint32_t c1 = cell(SLOT0) + cell(SLOT0 + 1);
    CHECK(c1 == 1, "catchup: the completion of the single redriven command is visible %u times (stamp sum %u, expected 1)", c1, c1);
    CHECK(atomic_load(&works_released) + 0 <= atomic_load(&works_made) && atomic_load(&rd_ctx_bad) == 0, "catchup: context violations %llu (redrive without lagfx_mu, or the worker holding dev_mu)", (unsigned long long)atomic_load(&rd_ctx_bad));
    /* nothing owed: a second redrive must not cause a catch-up poll */
    rd_inject_owed = 0;
    feed_one();
    pthread_mutex_lock(&G->rd_mu); G->rd_flag = 1; pthread_cond_signal(&G->rd_cv); pthread_mutex_unlock(&G->rd_mu);
    CHECK(wait_until(pr_rd_run_2, 2000), "catchup: the second worker run did not happen");
    usleep(20000);
    CHECK(atomic_load(&G->st_rd_catchup) == 1 && atomic_load(&G->st_catchup) == 1, "catchup: a worker run with nothing owed paid a catch-up poll (rd_catchup=%llu catchup=%llu)", (unsigned long long)atomic_load(&G->st_rd_catchup), (unsigned long long)atomic_load(&G->st_catchup));
    CHECK(atomic_load(&rd_calls) == 2 && atomic_load(&rd_consumed) == 2, "catchup: redrives %llu consumed %llu after two commands", (unsigned long long)atomic_load(&rd_calls), (unsigned long long)atomic_load(&rd_consumed));
    /* busy lock: g_catchup from another thread while this one holds lagfx_mu must return 0 and leave the debt owed (not lose it, not wait) */
    atomic_store(&G->poll_owed, 1);
    g_lock(G);
    pthread_t wt; cu_r = -1;
    pthread_create(&wt, NULL, run_cu, NULL); pthread_join(wt, NULL);
    g_unlock(G);
    CHECK(cu_r == 0 && atomic_load(&G->poll_owed) == 1, "catchup: with lagfx_mu busy g_catchup returned %d, owed=%d (expected 0 and still owed)", cu_r, atomic_load(&G->poll_owed));
    CHECK(g_enter(G) && g_catchup(G) == 1 && atomic_load(&G->poll_owed) == 0, "catchup: the debt was not payable after the lock became free");
    g_leave(G);
    hv_pvg_lagfx_destroy(G);
}

/* (a) concurrent: N threads call g_catchup for the same single debt; exactly one pays it, per round. */
static pthread_barrier_t cc_bar; static _Atomic int cc_paid, cc_stop;
static void *t_cc(void *arg) {
    (void)arg;
    for (;;) {
        pthread_barrier_wait(&cc_bar);
        if (atomic_load(&cc_stop)) break;
        if (g_enter(G)) { int r = g_catchup(G); if (r) atomic_fetch_add(&cc_paid, 1); g_leave(G); }
        pthread_barrier_wait(&cc_bar);
    }
    return NULL;
}
static void catchup_concurrent_test(void) {
    new_world(1, HV_LK_NARROW_GPU);
    rd_reset(0, 0, 0);
    enum { N = 4, ROUNDS = 1500 };
    pthread_t t[N]; pthread_barrier_init(&cc_bar, NULL, N + 1); atomic_store(&cc_stop, 0);
    for (int i = 0; i < N; i++) pthread_create(&t[i], NULL, t_cc, NULL);
    int bad_rounds = 0; unsigned long long c0 = atomic_load(&G->st_catchup);
    for (int r = 0; r < ROUNDS; r++) {
        atomic_store(&cc_paid, 0); atomic_store(&G->poll_owed, 1);
        pthread_barrier_wait(&cc_bar);
        pthread_barrier_wait(&cc_bar);
        if (atomic_load(&cc_paid) != 1 || atomic_load(&G->poll_owed) != 0) bad_rounds++;
    }
    atomic_store(&cc_stop, 1); pthread_barrier_wait(&cc_bar);
    for (int i = 0; i < N; i++) pthread_join(t[i], NULL);
    pthread_barrier_destroy(&cc_bar);
    CHECK(bad_rounds == 0, "catchup concurrent: %d of %d rounds paid the owed poll != 1 time (duplicate or lost)", bad_rounds, ROUNDS);
    CHECK(atomic_load(&G->st_catchup) - c0 == ROUNDS, "catchup concurrent: st_catchup moved by %llu, expected %d", (unsigned long long)(atomic_load(&G->st_catchup) - c0), ROUNDS);
    printf("INFO host harness catchup-concurrent: %d rounds x %d threads, one owed poll each: paid exactly once every round\n", ROUNDS, N);
    hv_pvg_lagfx_destroy(G);
}

/* (a)(b)(c) continuous GPU work through the REAL tick / worker / vCPU entries, held commands redriven by a mock with a fence wait. */
static _Atomic int feed_stop;
static int feed_depth = 3; static unsigned feed_gap_us = 100;
static _Atomic unsigned long long feed_ops;
static void *t_feeder(void *arg) {
    (void)arg;
    while (!atomic_load(&stop_all) && !atomic_load(&feed_stop)) {
        if (atomic_load(&rd_items) < feed_depth) { if (!g_enter(G)) break; feed_one(); g_leave(G); atomic_fetch_add(&feed_ops, 1); }
        usleep(feed_gap_us);
    }
    return NULL;
}
static _Atomic unsigned long long vl_n, vl_sum, vl_max, vl_gt1, vl_gt5, vl_gt20;
static void *t_vcpu_lat(void *arg) {   /* a vCPU: gfx register accesses through the production entries, each timed end to end (lock wait + the access + g_catchup it may pay) */
    int w = (int)(intptr_t)arg;
    while (!atomic_load(&stop_all)) {
        uint64_t t0 = hv_lk_now();
        if (w & 1) hv_pvg_lagfx_write(G, 0x1004, 0); else (void)hv_pvg_lagfx_read(G, 0x1014);
        uint64_t d = hv_lk_now() - t0;
        atomic_fetch_add(&vl_n, 1); atomic_fetch_add(&vl_sum, d);
        unsigned long long c = atomic_load(&vl_max); while (d > c && !atomic_compare_exchange_weak(&vl_max, &c, d)) {}
        if (d > 1000000) atomic_fetch_add(&vl_gt1, 1);
        if (d > 5000000) atomic_fetch_add(&vl_gt5, 1);
        if (d > 20000000) atomic_fetch_add(&vl_gt20, 1);
        usleep(30);
    }
    return NULL;
}
typedef struct { const char *tag; unsigned fence_us, lat_us, run_ms; } RdCfg;
static void redrive_storm(const RdCfg *c) {
    new_world(1, HV_LK_NARROW_GPU);
    CHECK(G->rd_on == 1, "%s: the redrive worker is not running", c->tag);
    rd_reset(c->fence_us, c->lat_us, 0);
    atomic_store(&feed_stop, 0); atomic_store(&feed_ops, 0);
    atomic_store(&vl_n, 0); atomic_store(&vl_sum, 0); atomic_store(&vl_max, 0); atomic_store(&vl_gt1, 0); atomic_store(&vl_gt5, 0); atomic_store(&vl_gt20, 0);
    for (int cl = 0; cl < HV_LK_NALL; cl++) { atomic_store(&hv_lk[cl].hold_max_ns, 0); atomic_store(&hv_lk[cl].wait_max_ns, 0); }
    pthread_t tk, v[3], sg, gu[NSLOT], dvc, fd;
    pthread_create(&dvc, NULL, t_devvcpu, NULL);
    for (int s = 0; s < NSLOT; s++) pthread_create(&gu[s], NULL, t_guest, (void *)(intptr_t)(SLOT0 + s));
    pthread_create(&tk, NULL, t_tick, NULL);
    for (int i = 0; i < 3; i++) pthread_create(&v[i], NULL, t_vcpu_lat, (void *)(intptr_t)i);
    pthread_create(&sg, NULL, t_signal, NULL);
    uint64_t t0 = hv_lk_now();
    pthread_create(&fd, NULL, t_feeder, NULL);
    usleep(c->run_ms * 1000);
    atomic_store(&feed_stop, 1); pthread_join(fd, NULL);
    double load_ms = (double)(hv_lk_now() - t0) / 1e6;
    int settled = 0;   /* the tick, the worker and the vCPUs' catch-up must retire everything that is left */
    for (int k = 0; k < 600 && !settled; k++) {
        usleep(5000);
        settled = atomic_load(&rd_items) == 0 && atomic_load(&G->poll_owed) == 0;
        for (int s = SLOT0; s < SLOT0 + NSLOT; s++) if (cell((uint32_t)s) != atomic_load(&issued[s])) settled = 0;
    }
    atomic_store(&stop_all, 1);
    pthread_join(tk, NULL); for (int i = 0; i < 3; i++) pthread_join(v[i], NULL); pthread_join(sg, NULL); pthread_join(dvc, NULL);
    for (int s = 0; s < NSLOT; s++) pthread_join(gu[s], NULL);
    CHECK(settled, "%s: not settled (items %d, owed %d)", c->tag, atomic_load(&rd_items), atomic_load(&G->poll_owed));
    unsigned long long fed = atomic_load(&rd_fed), cons = atomic_load(&rd_consumed);
    CHECK(fed > 0 && fed == cons, "%s: held commands fed %llu, redriven %llu (a command was driven twice or never)", c->tag, fed, cons);
    CHECK(atomic_load(&rd_empty) == 0, "%s: %llu redrive(s) found nothing held (a duplicate poll / redrive)", c->tag, (unsigned long long)atomic_load(&rd_empty));
    CHECK(atomic_load(&rd_ctx_bad) == 0, "%s: %llu context violation(s) (redrive without lagfx_mu, or the worker holding dev_mu)", c->tag, (unsigned long long)atomic_load(&rd_ctx_bad));
    unsigned long long iss = 0; for (int s = SLOT0; s < SLOT0 + NSLOT; s++) iss += atomic_load(&issued[s]);
    CHECK(iss == cons, "%s: stamps issued %llu != redriven %llu", c->tag, iss, cons);
    for (int s = SLOT0; s < SLOT0 + NSLOT; s++) {
        CHECK(cell((uint32_t)s) == atomic_load(&issued[s]), "%s slot %d: final stamp %u != issued %u (a completion was lost)", c->tag, s, cell((uint32_t)s), atomic_load(&issued[s]));
        CHECK(atomic_load(&irq_seen[s]) == atomic_load(&issued[s]), "%s slot %d: the last interrupt saw stamp %u, final is %u (an interrupt did not follow the last stamp)", c->tag, s, atomic_load(&irq_seen[s]), atomic_load(&issued[s]));
    }
    CHECK(atomic_load(&stamp_regress) == 0, "%s: stamp cell went backwards or to 0 %llu time(s)", c->tag, (unsigned long long)atomic_load(&stamp_regress));
    CHECK(atomic_load(&wb_bad) == 0, "%s: %llu stamp(s) were visible before their write-back", c->tag, (unsigned long long)atomic_load(&wb_bad));
    CHECK(atomic_load(&obs_n) > 0, "%s: the guest observed no stamp", c->tag);
    CHECK(atomic_load(&works_released) == atomic_load(&works_made), "%s: work objects made %llu, released %llu", c->tag, (unsigned long long)atomic_load(&works_made), (unsigned long long)atomic_load(&works_released));
    CHECK(G->depth == 0, "%s: lagfx_mu depth %d at rest", c->tag, G->depth);
    CHECK(atomic_load(&wbg.seq) % 2 == 0, "%s: a write-back group was left open", c->tag);
    CHECK(atomic_load(&G->st_rd_run) > 0, "%s: the worker never ran", c->tag);
    CHECK(atomic_load(&G->st_rd_catchup) <= atomic_load(&G->st_catchup), "%s: rd_catchup %llu exceeds catchup %llu", c->tag, (unsigned long long)atomic_load(&G->st_rd_catchup), (unsigned long long)atomic_load(&G->st_catchup));
    char ls[1800]; hv_pvg_lagfx_lockstat(G, ls, sizeof ls);
    printf("INFO host harness %s: load %.0f ms fence %u us: %llu held commands fed, %llu redriven; redrive calls by the worker %llu (%llu of those inside its catch-up), %llu calls made no progress (dependency not met); worker runs %llu, worker catch-up polls %llu, all catch-up polls %llu, tick polls %llu skipped %llu;"
           " vCPU accesses %llu: mean %.1f us max %.2f ms (>1ms %llu, >5ms %llu, >20ms %llu); lagfx_mu wait_max %.2f ms hold_max %.2f ms; worker release->retake gap n=%llu min %.2f us mean %.2f us max %.1f us; feeder inserts %llu; guest stamps %llu\n",
           c->tag, load_ms, c->fence_us, fed, cons, (unsigned long long)atomic_load(&rd_calls_worker), (unsigned long long)atomic_load(&rd_calls_cu), (unsigned long long)atomic_load(&rd_noprog), (unsigned long long)atomic_load(&G->st_rd_run), (unsigned long long)atomic_load(&G->st_rd_catchup),
           (unsigned long long)atomic_load(&G->st_catchup), (unsigned long long)atomic_load(&G->st_polls), (unsigned long long)atomic_load(&G->st_skip),
           (unsigned long long)atomic_load(&vl_n), atomic_load(&vl_n) ? (double)atomic_load(&vl_sum) / 1e3 / (double)atomic_load(&vl_n) : 0.0, (double)atomic_load(&vl_max) / 1e6, (unsigned long long)atomic_load(&vl_gt1), (unsigned long long)atomic_load(&vl_gt5), (unsigned long long)atomic_load(&vl_gt20),
           (double)atomic_load(&G->st_wait_max_ns) / 1e6, (double)atomic_load(&G->st_hold_max_ns) / 1e6,
           (unsigned long long)atomic_load(&gap_n), atomic_load(&gap_n) ? (double)atomic_load(&gap_min_ns) / 1e3 : 0.0, atomic_load(&gap_n) ? (double)atomic_load(&gap_sum_ns) / 1e3 / (double)atomic_load(&gap_n) : 0.0, (double)atomic_load(&gap_max_ns) / 1e3,
           (unsigned long long)atomic_load(&feed_ops), (unsigned long long)atomic_load(&obs_n));
    printf("  %s", ls);
    /* (b) the hard bound: no vCPU gfx access may wait without limit under continuous work. A drain-class hold is ~fence (1 ms); allow generous slack for a loaded CI host, but a starved access would be unbounded */
    CHECK(atomic_load(&vl_max) < 500ull * 1000000ull, "%s: a vCPU gfx access took %.1f ms (starvation under continuous GPU work)", c->tag, (double)atomic_load(&vl_max) / 1e6);
    CHECK(atomic_load(&vl_n) > 100, "%s: the vCPUs completed only %llu accesses in %.0f ms (starved)", c->tag, (unsigned long long)atomic_load(&vl_n), load_ms);
    hv_pvg_lagfx_destroy(G);
}

/* (d) destroy while the worker is INSIDE g_catchup's poll (waiting on the mock fence): the worker is inside g_enter, so destroy waits for it, the device is freed only after, and the worker is joined. */
static void shutdown_catchup_test(int cycles) {
    unsigned long long hits = 0, after_close = 0; double worst_ms = 0;
    for (int cy = 0; cy < cycles; cy++) {
        new_world(1, HV_LK_NARROW_GPU);
        rd_reset(1500, 500, 1);                 /* every redrive leaves an owed poll: the worker always has a catch-up to pay */
        atomic_store(&feed_stop, 0); feed_depth = 6; feed_gap_us = 50;
        pthread_t tk, v0, v1, sg, gu[NSLOT], fd;
        for (int s = 0; s < NSLOT; s++) pthread_create(&gu[s], NULL, t_guest, (void *)(intptr_t)(SLOT0 + s));
        pthread_create(&tk, NULL, t_tick, NULL); pthread_create(&v0, NULL, t_vcpu_lat, (void *)(intptr_t)0); pthread_create(&v1, NULL, t_vcpu_lat, (void *)(intptr_t)1); pthread_create(&sg, NULL, t_signal, NULL);
        pthread_create(&fd, NULL, t_feeder, NULL);
        int seen = 0;
        for (int k = 0; k < 20000 && !seen; k++) { seen = atomic_load(&rd_in_cu); if (!seen) usleep(50); }   /* the worker is inside the catch-up redrive right now */
        if (cy % 3 == 1) usleep(200);           /* vary the phase a little */
        uint64_t t0 = hv_lk_now();
        hv_pvg_lagfx_destroy(G);
        double d_ms = (double)(hv_lk_now() - t0) / 1e6; if (d_ms > worst_ms) worst_ms = d_ms;
        CHECK(seen, "shutdown-catchup cycle %d: the worker never reached the catch-up redrive (test not exercising)", cy);
        CHECK(atomic_load(&G->inflight) == 0 && G->rd_on == 0 && G->dev == NULL, "shutdown-catchup cycle %d: after destroy inflight=%d rd_on=%d dev=%p (worker not joined / device not freed)", cy, atomic_load(&G->inflight), G->rd_on, (void *)G->dev);
        uint32_t c1[NSLOT], c2[NSLOT];
        for (int s = 0; s < NSLOT; s++) c1[s] = cell((uint32_t)(SLOT0 + s));
        usleep(30000);
        for (int s = 0; s < NSLOT; s++) c2[s] = cell((uint32_t)(SLOT0 + s));
        for (int s = 0; s < NSLOT; s++) CHECK(c1[s] == c2[s], "shutdown-catchup cycle %d slot %d: a stamp was written after destroy returned (%u -> %u)", cy, s, c1[s], c2[s]);
        atomic_store(&stop_all, 1); atomic_store(&feed_stop, 1);
        pthread_join(fd, NULL); pthread_join(tk, NULL); pthread_join(v0, NULL); pthread_join(v1, NULL); pthread_join(sg, NULL); for (int s = 0; s < NSLOT; s++) pthread_join(gu[s], NULL);
        CHECK(atomic_load(&works_released) == atomic_load(&works_made), "shutdown-catchup cycle %d: work objects made %llu, released %llu", cy, (unsigned long long)atomic_load(&works_made), (unsigned long long)atomic_load(&works_released));
        CHECK(atomic_load(&rd_ctx_bad) == 0, "shutdown-catchup cycle %d: %llu context violation(s)", cy, (unsigned long long)atomic_load(&rd_ctx_bad));
        hits += atomic_load(&rd_calls_cu); after_close += atomic_load(&rd_cu_after_close);
        feed_depth = 3; feed_gap_us = 100;
    }
    CHECK(after_close > 0, "shutdown-catchup: no catch-up redrive was still running when destroy set closing (%llu cycles): the race window was not hit", (unsigned long long)cycles);
    printf("INFO host harness shutdown-catchup: %d cycles, destroy issued while the worker sat inside the catch-up redrive (%llu catch-up redrives in total, %llu of them still running after `closing` was set); destroy took at most %.1f ms; worker joined, device freed, no stamp after destroy, every work object released once\n", cycles, hits, after_close, worst_ms);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    int iters = argc > 1 ? atoi(argv[1]) : 1;
    ram = aligned_alloc(0x4000, RSZ);
    if (!ram) return 2;
    lock_init();
    srand(7);
    alarm((unsigned)(120 + iters * 60));
    printf("test_lagfx_lock: %d iteration(s), TSan build: %s (the library itself is NOT instrumented)\n", iters, UNDER_TSAN ? "yes" : "no");
    for (int it = 0; it < iters; it++) {
        const char *only = getenv("LL_ONLY");   /* LL_ONLY=redrive: just the redrive-worker measurements (for comparing builds of the glue) */
        if (!only || !strstr(only, "redrive")) { hold_meaning_test(); st_max_test(); gl_budget_test(); catchup_once_test(); catchup_concurrent_test(); }
        { RdCfg a = { "redrive-continuous-1ms", 1000, 1500, 700 }, b = { "redrive-continuous-4ms", 4000, 3000, 700 }; redrive_storm(&a); redrive_storm(&b); }
        if (!only || !strstr(only, "redrive")) shutdown_catchup_test(UNDER_TSAN ? 8 : 16);
        for (int mode = 0; mode < 2 && !(only && strstr(only, "redrive")); mode++) {
            storm(mode, 150, 1500, 6000, "storm-long-fence");   /* drains hold lagfx_mu 1.5 ms; GPU work often outlives the drain: the tick / catch-up must retire it */
            storm(mode, 300, 0, 3000, "storm-async");           /* no wait inside the drain: completion is the tick's job only */
            stop_test(mode);
            lost_test(mode);
        }
        if (bad) break;
    }
    printf("%s test_lagfx_lock\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
