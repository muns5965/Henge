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
void hv_dev_lock_cls(HvMachine *m, int cls) {
    (void)m;
    if (pthread_mutex_trylock(&dev_mu) == 0) { hv_lk_acquired(cls, 0, 0); return; }
    uint64_t l0 = hv_lk_on() ? hv_lk_now() : 0;
    pthread_mutex_lock(&dev_mu);
    hv_lk_acquired(cls, 1, l0 ? hv_lk_now() - l0 : 0);
}
void hv_dev_lock(HvMachine *m) { hv_dev_lock_cls(m, HV_LK_OTHER); }
void hv_dev_unlock(HvMachine *m) { (void)m; hv_lk_releasing(); pthread_mutex_unlock(&dev_mu); }

#include "../devices/pvg_lagfx.c"   /* the production glue, compiled into this test so its statics are reachable */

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
    G = hv_pvg_lagfx_create(&M, NULL, 5, &why);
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
        for (int mode = 0; mode < 2; mode++) {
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
