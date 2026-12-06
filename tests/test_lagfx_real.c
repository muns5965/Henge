/* Host concurrency test, REAL drain on REAL Vulkan (docs/research/device-lock-narrowing-design.md, section 9): the production glue devices/pvg_lagfx.c (lagfx_mu, tick trylock, poll_owed, write_memory
   ordering, stop) on top of libapplegfx-vulkan.a, with a guest that issues REAL ARM64 ring commands (task define, display op 0x08, CmdExecIndirect 0x43 carrying a Blit "fill with a 32-bit pattern"
   on a flag-4 buffer) through the glue's MMIO entry points (doorbell 0x1020). The library records a real VkCommandBuffer, submits it with a real VkFence to Mesa lavapipe (the host device), waits on it
   (bounded), writes the buffer back into guest RAM through the glue's write_memory and then writes the stamp cell and raises the interrupt. Nothing of the GPU side is mocked.
   What IS synthetic: (1) the guest (flat RAM, a hand-built page table / ring / object table, this file), (2) dev_mu (a recursive pthread mutex standing in for HvMachine.dev_mu), (3) the GIC (a counter),
   (4) the completion DELAY: this file defines vkQueueSubmit / vkWaitForFences / vkGetFenceStatus / vkDestroyFence / vkResetFences in the TEST EXECUTABLE (symbol interposition; the real function is called
   through dlsym(RTLD_NEXT)): a submit records "this fence is ready at now+D" and the fence reports not-ready / times out until then, on top of the real completion. The library is unchanged; D = 0 is a pure
   pass-through. (5) DEVICE_LOST uses the library's OWN test seams (lagfx_vk_test_inject_submit_result / _fence_result, src/vulkan/command.c). (6) the surface callback (get_surface_desc) is called from
   inside a real drain by this file (the fixture has no mapped display surface); display_command IS reached through a real ring command.
   Modes: own_lock=0 (default: the machine holds dev_mu around every gfx access) and own_lock=1 (HV_LOCK_NARROW bit 2: no dev_mu around the library; the tick still holds it and trylocks lagfx_mu).
   Checks (every phase, both modes): no deadlock (progress watchdog + alarm); lock-order observation (a blocking dev_mu->lagfx_mu AND a blocking lagfx_mu->dev_mu in one run = inversion = FAIL; own_lock=1:
   no blocking dev_mu->lagfx_mu at all); stamp cell never 0, strictly increasing, written with lagfx_mu held; the write-back that precedes a stamp is complete in guest RAM when the stamp is written
   (program order, checked inside the write_memory callback) AND when a guest thread sees the stamp (acquire load, cross-thread); an exec's stamp is never written before the injected GPU completion time;
   the last IRQ is raised after the last stamp; every issued stamp is eventually visible (the tick's skipped polls lose nothing); own_lock=1: the doorbell drain's fence wait / write-back / stamp happen with
   dev_mu NOT held (counted; the tick's own retirements run under dev_mu by design and are counted separately); DEVICE_LOST (submit / fence / "fence never signals"): one lost-hook call, every stamp
   still completes; stop: destroy under load, no stamp after it returns.
   Build/run: tools/lagfx-real-test.sh <build dir>        Usage: test_lagfx_real [iterations] [phase-substring] */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

#include "../core/machine.h"
#include "../host/vm.h"
#define HV_LOCKSTAT_DEFINE
#include "../core/hv_lockstat.h"
#include "../devices/gicv3.h"

#define HV_WITH_LAGFX 1
#include "protocol/state.h"
#include "protocol/arm64_completion.h"
#include "protocol/arm64_resources.h"
#include "device.h"
#include "vulkan/instance.h"
#include "vulkan/command.h"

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
#define PG 0x4000u
static uint8_t *ram;
static HvMachine M;
void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t len) {
    (void)m;
    if (pa < RB || len > RSZ || pa - RB > RSZ - len) return NULL;
    return ram + (pa - RB);
}
void hv_dma_written(HvMachine *m, uint64_t pa, uint64_t len) { (void)m, (void)pa, (void)len; }
void hv_vm_set_scanout_filter(HvScanoutFilter f) { (void)f; }
void hv_vm_set_gpu_lost_probe(int (*p)(void)) { (void)p; }

static pthread_mutex_t dev_mu;
static void lock_init(void) {
    pthread_mutexattr_t ra;
    pthread_mutexattr_init(&ra);
    pthread_mutexattr_settype(&ra, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&dev_mu, &ra);
}

/* ---- lock-order observation: lagfx_mu ownership per thread (the glue's pthread_mutex_* calls on its mutex are routed through these) ---- */
static __thread int tl_lag;                 /* this thread's lagfx_mu depth */
static __thread int tl_kind;                /* 0 other, 1 an MMIO entry (vCPU / doorbell), 2 the tick */
static _Atomic(pthread_mutex_t *) lag_mu_ptr;   /* atomic: the glue's redrive worker (started inside hv_pvg_lagfx_create) reads it while the test sets it */
static _Atomic uint64_t ord_d2l_block, ord_l2d_block;   /* BLOCKING acquisitions: dev_mu held -> lagfx_mu wanted (and it was busy); lagfx_mu held (dev_mu not) -> dev_mu wanted */
static int lm_lock(pthread_mutex_t *m) {
    if (m == lag_mu_ptr && tl_lag == 0 && hv_lk_depth > 0) atomic_fetch_add(&ord_d2l_block, 1);
    int r = pthread_mutex_lock(m);
    if (m == lag_mu_ptr && r == 0) tl_lag++;
    return r;
}
static int lm_trylock(pthread_mutex_t *m) { int r = pthread_mutex_trylock(m); if (m == lag_mu_ptr && r == 0) tl_lag++; return r; }
static int lm_unlock(pthread_mutex_t *m) { if (m == lag_mu_ptr) tl_lag--; return pthread_mutex_unlock(m); }

void hv_dev_lock_cls(HvMachine *m, int cls) {
    (void)m;
    if (tl_lag > 0 && hv_lk_depth == 0) atomic_fetch_add(&ord_l2d_block, 1);   /* a hook inside a drain that does not already own dev_mu: counted when it has to block or not (the order, not the wait) */
    if (pthread_mutex_trylock(&dev_mu) == 0) { hv_lk_acquired(cls, 0, 0); return; }
    uint64_t l0 = hv_lk_on() ? hv_lk_now() : 0;
    pthread_mutex_lock(&dev_mu);
    hv_lk_acquired(cls, 1, l0 ? hv_lk_now() - l0 : 0);
}
void hv_dev_lock(HvMachine *m) { hv_dev_lock_cls(m, HV_LK_OTHER); }
void hv_dev_unlock(HvMachine *m) { (void)m; hv_lk_releasing(); pthread_mutex_unlock(&dev_mu); }

#define pthread_mutex_lock(m) lm_lock(m)
#define pthread_mutex_trylock(m) lm_trylock(m)
#define pthread_mutex_unlock(m) lm_unlock(m)
#include "../devices/pvg_lagfx.c"   /* the production glue, compiled into this test so its statics are reachable */
#undef pthread_mutex_lock
#undef pthread_mutex_trylock
#undef pthread_mutex_unlock

/* ---- bookkeeping ---- */
static _Atomic int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); bad++; } } while (0)
static _Atomic int stop_all;
static _Atomic uint64_t progress;
static _Atomic uint64_t irqs;
static _Atomic uint32_t irq_cell_max;       /* the highest stamp cell value any interrupt found when it was raised */
static _Atomic uint32_t issued_n;           /* the last ring command's stamp number pushed (before the doorbell) */
static _Atomic uint32_t observed_v;         /* the guest monitor's acknowledgement: the highest stamp it read AND verified */
static _Atomic uint32_t lastexec[1 << 14];  /* lastexec[v]: the stamp of the newest exec at or before ring command v */
static _Atomic uint64_t stamp_regress, wb_guest_bad, wb_prog_bad, lockless_stamp, early_stamp, obs_n, wb_checks, bulk_writes;
static _Atomic uint64_t stamp_dev_held, stamp_dev_free, wr_dev_held, wr_dev_free;     /* stamp writes / bulk write-back writes by MMIO entry threads (kind 1), with dev_mu held or not */
static _Atomic uint64_t tick_stamp_dev_held;                                          /* stamp writes by the tick (it holds dev_mu by design) */
static _Atomic uint64_t fw_dev_held, fw_dev_free, fw_tick, fw_total;                  /* fence waits (blocking, timeout > 0) by MMIO entries with / without dev_mu, by the tick */
static _Atomic uint64_t fw_ns_total;
static _Atomic int lost_armed;              /* a DEVICE_LOST / hang injection was made: the write-back / early-stamp checks stop */
static _Atomic int lost_calls;
static uint64_t disp_a_g, disp_b;           /* dev_mu-guarded: move together */
static _Atomic uint64_t disp_calls, surf_calls;
static _Atomic uint32_t cause_signalled, cause_read;
static HvPvgLagfx *G;
static HvWbGuard wbg;
static int own_lock;
static int deep_tsan;   /* TSan only: this phase runs at its real depth (commands held behind a pending exec); the guest monitor then does not read buffer B (a write-back for the next exec may be running: the benign race TSan would report)*/
static int depth_iters;
static _Atomic int submit_done;
static _Atomic uint64_t t_first_issue_ns, t_first_stamp_ns;
static uint32_t setup_n;
static pthread_mutex_t ring_mu;             /* the guest's ring / shared page / PFN table words are published with barriers on a real guest; here a leaf lock stands in for that edge */

void hv_gicv3_pend(HvGic *g, int intid) {
    (void)g, (void)intid;
    atomic_fetch_add(&irqs, 1);
    if (tl_lag == 0) atomic_fetch_add(&lockless_stamp, 1);   /* an interrupt raised without lagfx_mu: the "IRQ after stamp" argument assumes the retire section's lock */
    uint32_t c = atomic_load_explicit((_Atomic uint32_t *)(ram + (uint64_t)(PG * 9u)) + 1, memory_order_acquire);
    uint32_t o = atomic_load(&irq_cell_max);
    while (c > o && !atomic_compare_exchange_weak(&irq_cell_max, &o, c)) {}
}

/* ---- the guest layout (local page numbers; absolute PFN = BP + local) ---- */
#define BP ((uint32_t)(RB >> 14))
#define PFN(l) (BP + (uint32_t)(l))
#define L_SHARED 1u
#define L_TABLE 2u
#define L_STAMP 9u
#define L_ROOT 16u
#define L_TOP 17u
#define L_LEAF 18u
#define L_DATA0 32u
#define L_RING0 112u
#define NRING 16u
#define NVPN 64u
#define VA_DESC (1u * PG)
#define VA_OBJ (2u * PG)
#define VPN_B 16u                  /* buffer B: 8 pages */
#define B_PAGES 8u
#define VPN_CMD0 40u               /* 8 command-buffer slots */
#define R_B 1u
#define CHAN 1u
static uint64_t lgpa(uint32_t l) { return RB + (uint64_t)l * PG; }
static uint8_t *lp(uint32_t l) { return ram + (uint64_t)l * PG; }
static uint32_t pfn_of(uint32_t v) { return PFN(L_DATA0 + v); }
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t cell(void) { return atomic_load_explicit((_Atomic uint32_t *)(lp(L_STAMP) + 4u * CHAN), memory_order_acquire); }
static const uint32_t *bwords(void) { return (const uint32_t *)lp(L_DATA0 + VPN_B); }
static int ring_gpa(uint64_t gpa) {
    if (gpa < RB) return 0;
    uint64_t l = (gpa - RB) / PG;
    return l == L_SHARED || l == L_TABLE || (l >= L_RING0 && l < L_RING0 + NRING);
}

static void va_write(uint64_t va, const void *src, uint32_t n) {
    const uint8_t *s = src;
    while (n) { uint32_t vpn = (uint32_t)(va >> 14), in = (uint32_t)(va & 0x3fff), c = PG - in < n ? PG - in : n; assert(vpn < NVPN); memcpy(lp(L_DATA0 + vpn) + in, s, c); va += c; s += c; n -= c; }
}
static void put_obj(uint32_t ref, uint32_t type, uint32_t size, uint64_t at) { uint32_t e[3] = { type | size << 8, (uint32_t)at, (uint32_t)(at >> 32) }; va_write(VA_OBJ + ref * 12u, e, 12); }
static void mk_buffer(uint32_t ref, uint32_t type, uint64_t len, uint32_t vpage) {
    uint8_t h[16]; memcpy(h, &len, 8); memcpy(h + 8, &vpage, 4); memset(h + 12, 0, 4);
    va_write(VA_DESC, h, 16); put_obj(ref, type, 16, VA_DESC);
}

/* ---- the ring: commands are written under ring_mu, the write pointer is the shared page's descriptor word ---- */
static uint32_t g_wp, g_n;                  /* guest-side only (submit thread, setup) */
static void ring_push(uint16_t op, const uint32_t *words, uint32_t nwords, uint32_t stamp) {
    uint32_t len = 12u + nwords * 4u;
    uint8_t cmd[512]; memset(cmd, 0, sizeof cmd);
    assert(len <= sizeof cmd);
    memcpy(cmd, &op, 2); memcpy(cmd + 4, &len, 4); memcpy(cmd + 8, &stamp, 4);
    if (nwords) memcpy(cmd + 12, words, nwords * 4u);
    uint32_t ring_size = NRING * PG;
    if (g_wp + len > ring_size) { fprintf(stderr, "test ring exhausted (fixture bug: too many commands for one world)\n"); abort(); }
    pthread_mutex_lock(&ring_mu);
    uint32_t off = g_wp, done = 0;
    while (done < len) { uint32_t pg = off >> 14, in = off & 0x3fff, c = PG - in < len - done ? PG - in : len - done; memcpy(lp(L_RING0 + pg) + in, cmd + done, c); off += c; done += c; }
    g_wp += len;
    __atomic_store_n((uint32_t *)(lp(L_SHARED) + 0x400), g_wp, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&ring_mu);
}

/* MMIO entries as the machine makes them. own_lock=0: dev_mu around the whole access. own_lock=1: dev_mu only for a short diagnostic section of a write (pvg_lite.c gfx_write_lagfx), released before the library call. */
static uint64_t mmio_read(uint64_t off) {
    tl_kind = 1;
    if (!own_lock) hv_dev_lock_cls(&M, HV_LK_GPU);
    uint64_t v = hv_pvg_lagfx_read(G, off);
    if (!own_lock) hv_dev_unlock(&M);
    tl_kind = 0;
    return v;
}
static void mmio_write(uint64_t off, uint64_t v) {
    tl_kind = 1;
    if (!own_lock) { hv_dev_lock_cls(&M, HV_LK_GPU); hv_pvg_lagfx_write(G, off, v); hv_dev_unlock(&M); }
    else { hv_dev_lock_cls(&M, HV_LK_GPU); hv_dev_unlock(&M); hv_pvg_lagfx_write(G, off, v); }
    tl_kind = 0;
}

/* ---- the GPU completion delay, by interposition (this executable only) ---- */
static _Atomic unsigned inj_delay_max_us;   /* each submit with a fence: ready at now + uniform(0..max) */
static _Atomic unsigned inj_delay_fixed_us;
static _Atomic int inj_never;               /* ready = never */
static _Atomic uint64_t last_ready_ns;      /* the latest ready time assigned (0: none); an exec's stamp must not be written before it */
static pthread_mutex_t fence_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { VkFence f; uint64_t ready; } ftab[512];
static uint64_t rng_state = 88172645463325252ull;
static VkResult (*real_submit)(VkQueue, uint32_t, const VkSubmitInfo *, VkFence);
static VkResult (*real_wait)(VkDevice, uint32_t, const VkFence *, VkBool32, uint64_t);
static VkResult (*real_status)(VkDevice, VkFence);
static void (*real_destroy_fence)(VkDevice, VkFence, const VkAllocationCallbacks *);
static VkResult (*real_reset)(VkDevice, uint32_t, const VkFence *);
static pthread_once_t sym_once = PTHREAD_ONCE_INIT;
static void sym_init(void) {
    real_submit = (VkResult (*)(VkQueue, uint32_t, const VkSubmitInfo *, VkFence))dlsym(RTLD_NEXT, "vkQueueSubmit");
    real_wait = (VkResult (*)(VkDevice, uint32_t, const VkFence *, VkBool32, uint64_t))dlsym(RTLD_NEXT, "vkWaitForFences");
    real_status = (VkResult (*)(VkDevice, VkFence))dlsym(RTLD_NEXT, "vkGetFenceStatus");
    real_destroy_fence = (void (*)(VkDevice, VkFence, const VkAllocationCallbacks *))dlsym(RTLD_NEXT, "vkDestroyFence");
    real_reset = (VkResult (*)(VkDevice, uint32_t, const VkFence *))dlsym(RTLD_NEXT, "vkResetFences");
    if (!real_submit || !real_wait || !real_status || !real_destroy_fence || !real_reset) { fprintf(stderr, "cannot resolve the real Vulkan entry points (dlsym RTLD_NEXT)\n"); _exit(2); }
}
static uint64_t ftab_ready(VkFence f) {   /* 0: no entry */
    uint64_t r = 0;
    pthread_mutex_lock(&fence_mu);
    for (unsigned i = 0; i < 512; i++) if (ftab[i].f == f && f) { r = ftab[i].ready; break; }
    pthread_mutex_unlock(&fence_mu);
    return r;
}
static void ftab_drop(VkFence f) {
    pthread_mutex_lock(&fence_mu);
    for (unsigned i = 0; i < 512; i++) if (ftab[i].f == f) { ftab[i].f = VK_NULL_HANDLE; ftab[i].ready = 0; }
    pthread_mutex_unlock(&fence_mu);
}
VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *si, VkFence f) {
    pthread_once(&sym_once, sym_init);
    VkResult r = real_submit(q, n, si, f);
    unsigned d = atomic_load(&inj_delay_fixed_us), mx = atomic_load(&inj_delay_max_us);
    if (r == VK_SUCCESS && f != VK_NULL_HANDLE && (d || mx || atomic_load(&inj_never))) {
        uint64_t ready;
        pthread_mutex_lock(&fence_mu);
        if (mx) { rng_state ^= rng_state << 13; rng_state ^= rng_state >> 7; rng_state ^= rng_state << 17; d += (unsigned)(rng_state % (mx + 1u)); }
        ready = atomic_load(&inj_never) ? UINT64_MAX : hv_lk_now() + (uint64_t)d * 1000u;
        for (unsigned i = 0; i < 512; i++) if (ftab[i].f == VK_NULL_HANDLE) { ftab[i].f = f; ftab[i].ready = ready; break; }
        pthread_mutex_unlock(&fence_mu);
        if (ready != UINT64_MAX) atomic_store(&last_ready_ns, ready);
    }
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL vkWaitForFences(VkDevice dv, uint32_t n, const VkFence *fs, VkBool32 all, uint64_t timeout) {
    pthread_once(&sym_once, sym_init);
    uint64_t t0 = hv_lk_now();
    VkResult r = real_wait(dv, n, fs, all, timeout);
    uint64_t need = 0; int have = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t rd = ftab_ready(fs[i]);
        if (rd) { have = 1; if (all ? rd > need : (need == 0 || rd < need)) need = rd; }
        else if (!all) { need = 0; have = 0; break; }
    }
    if (r == VK_SUCCESS && have && need) {
        uint64_t now = hv_lk_now();
        if (need > now) {
            uint64_t el = now - t0, left = timeout == UINT64_MAX ? UINT64_MAX : (timeout > el ? timeout - el : 0), rem = need == UINT64_MAX ? UINT64_MAX : need - now;
            if (left == 0 || rem > left) { if (left) { struct timespec ts = { (time_t)(left / 1000000000ull), (long)(left % 1000000000ull) }; nanosleep(&ts, NULL); } r = VK_TIMEOUT; }
            else { struct timespec ts = { (time_t)(rem / 1000000000ull), (long)(rem % 1000000000ull) }; nanosleep(&ts, NULL); }
        }
    }
    if (timeout) {   /* a blocking wait: who made it, and was dev_mu held */
        atomic_fetch_add(&fw_total, 1); atomic_fetch_add(&fw_ns_total, hv_lk_now() - t0);
        if (tl_kind == 2) atomic_fetch_add(&fw_tick, 1); else if (tl_kind == 1) atomic_fetch_add(hv_lk_depth > 0 ? &fw_dev_held : &fw_dev_free, 1);
    }
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL vkGetFenceStatus(VkDevice dv, VkFence f) {
    pthread_once(&sym_once, sym_init);
    VkResult r = real_status(dv, f);
    if (r == VK_SUCCESS) { uint64_t rd = ftab_ready(f); if (rd && rd > hv_lk_now()) r = VK_NOT_READY; }
    return r;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyFence(VkDevice dv, VkFence f, const VkAllocationCallbacks *a) { pthread_once(&sym_once, sym_init); ftab_drop(f); real_destroy_fence(dv, f, a); }
VKAPI_ATTR VkResult VKAPI_CALL vkResetFences(VkDevice dv, uint32_t n, const VkFence *fs) { pthread_once(&sym_once, sym_init); for (uint32_t i = 0; i < n; i++) ftab_drop(fs[i]); return real_reset(dv, n, fs); }

/* ---- the shell callbacks the library calls from inside a drain (they take dev_mu, exactly as devices/pvg_lite.c's do) ---- */
static void test_display_hook(void *opaque, const uint32_t *cmd, uint32_t len) {
    (void)opaque, (void)cmd, (void)len;
    hv_dev_lock_cls(&M, HV_LK_GPU);
    disp_a_g++; disp_b++;
    hv_dev_unlock(&M);
    atomic_fetch_add(&disp_calls, 1);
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

/* write_memory / read_memory wrappers (between the library and the glue's callbacks): ring protection, stamp / write-back checks, the surface callback from inside a drain */
static bool (*real_read)(void *, uint64_t, uint64_t, void *);
static bool (*real_write)(void *, uint64_t, uint64_t, const void *);
static uint32_t prev_stamp_written;         /* written only with lagfx_mu held */
static uint64_t stamp_gpa;
static _Atomic unsigned read_n;
static int wb_ok_now(uint32_t v) {          /* B's sampled words are >= the newest exec stamp at or before v */
    uint32_t e = atomic_load(&lastexec[v & ((1u << 14) - 1u)]);
    const uint32_t *b = bwords();
    for (uint32_t i = 0; i < B_PAGES * PG / 4; i += 97) if (__atomic_load_n(&b[i], __ATOMIC_RELAXED) < e) return 0;
    return 1;
}
static bool test_read_memory(void *opaque, uint64_t gpa, uint64_t len, void *dst) {
    bool r;
    if (ring_gpa(gpa)) { pthread_mutex_lock(&ring_mu); r = real_read(opaque, gpa, len, dst); pthread_mutex_unlock(&ring_mu); }
    else r = real_read(opaque, gpa, len, dst);
    if (tl_lag > 0 && (atomic_fetch_add(&read_n, 1) & 255u) == 0) {   /* a surface-descriptor request from inside the drain (lagfx_mu held, dev_mu taken by the hook) */
        lagfx_device_t *dv = G->dev; uint8_t d[0x400]; size_t n = 0;
        if (dv && dv->shell_ext.get_surface_desc && dv->shell_ext.get_surface_desc(dv->desc.shell.opaque, 3, d, sizeof d, &n)) atomic_fetch_add(&surf_calls, 1);
    }
    return r;
}
static bool test_write_memory(void *opaque, uint64_t gpa, uint64_t len, const void *src) {
    if (gpa == stamp_gpa && len == 4) {
        uint32_t v; memcpy(&v, src, 4);
        if (tl_lag == 0) atomic_fetch_add(&lockless_stamp, 1);
        if (v == 0 || v <= prev_stamp_written) atomic_fetch_add(&stamp_regress, 1);
        if (!atomic_load(&lost_armed)) {
            atomic_fetch_add(&wb_checks, 1);
            if (!wb_ok_now(v)) atomic_fetch_add(&wb_prog_bad, 1);
            uint32_t e = atomic_load(&lastexec[v & ((1u << 14) - 1u)]);
            if (e == v && hv_lk_now() + 2000000u < atomic_load(&last_ready_ns) && inj_delay_max_us + inj_delay_fixed_us > 0) atomic_fetch_add(&early_stamp, 1);   /* an exec's stamp before its GPU work was ready (2 ms clock slack) */
        }
        prev_stamp_written = v;
        if (tl_kind == 1) atomic_fetch_add(hv_lk_depth > 0 ? &stamp_dev_held : &stamp_dev_free, 1);
        else if (tl_kind == 2 || hv_lk_depth > 0) atomic_fetch_add(&tick_stamp_dev_held, 1);
    } else if (len >= 4096 && gpa >= lgpa(L_DATA0 + VPN_B) && gpa < lgpa(L_DATA0 + VPN_B + B_PAGES)) {
        atomic_fetch_add(&bulk_writes, 1);
        if (tl_kind == 1) atomic_fetch_add(hv_lk_depth > 0 ? &wr_dev_held : &wr_dev_free, 1);
    }
    if (ring_gpa(gpa)) { pthread_mutex_lock(&ring_mu); bool r = real_write(opaque, gpa, len, src); pthread_mutex_unlock(&ring_mu); return r; }
    return real_write(opaque, gpa, len, src);
}

/* ---- threads ---- */
typedef struct { int ncmd, depth, display; } SubArg;
static _Atomic uint64_t lat_n[2], lat_sum_ns[2], lat_max_ns[2];   /* guest read latency, entry to return (includes the wait for dev_mu in own_lock=0): [0] 0x1018, [1] 0x100c */
static _Atomic uint64_t mask_nonzero, mask_reads, bit_no_stamp;
static void note_lat(int k, uint64_t ns) {
    atomic_fetch_add(&lat_n[k], 1); atomic_fetch_add(&lat_sum_ns[k], ns);
    uint64_t c = atomic_load(&lat_max_ns[k]);
    while (ns > c && !atomic_compare_exchange_weak(&lat_max_ns[k], &c, ns)) {}
}
static _Atomic uint64_t call_max_ns[1];   /* longest doorbell write (0x1020) by the submitting guest CPU: a starved call shows here */
static uint32_t iter_stamp[4096];
static void *t_submit(void *arg) {
    SubArg *a = arg;
    for (int i = 0; i < a->ncmd && !atomic_load(&stop_all); i++) {
        if (i >= a->depth) {   /* the guest reuses nothing and keeps at most `depth` execs unacknowledged */
            uint32_t want = iter_stamp[i - a->depth];
            for (int k = 0; atomic_load(&observed_v) < want && !atomic_load(&stop_all) && k < 40000000; k++) usleep(50);
        }
        if (atomic_load(&stop_all)) break;
        uint32_t n;
        if (a->display) {
            n = ++g_n; atomic_store(&lastexec[n & ((1u << 14) - 1u)], atomic_load(&lastexec[(n - 1) & ((1u << 14) - 1u)]));
            uint32_t w[1] = { 0 }; ring_push(8, w, 1, n);
        }
        n = ++g_n;
        atomic_store(&lastexec[n & ((1u << 14) - 1u)], n);
        iter_stamp[i] = n;
        { /* the command buffer: one Blit segment with a 319 fill of all of B with the 32-bit pattern n */
            uint8_t seg[64]; memset(seg, 0, sizeof seg);
            uint32_t total = 8u + 32u; put32(seg, total); put32(seg + 4, 2);
            uint8_t *p = seg + 8; put32(p, 319); put32(p + 4, 32); uint8_t *q = p + 8; put32(q, R_B); uint64_t loc = 0, len = (uint64_t)B_PAGES * PG; memcpy(q + 4, &loc, 8); memcpy(q + 12, &len, 8); put32(q + 20, n);
            uint32_t vpn = VPN_CMD0 + (uint32_t)(i & 7);
            va_write((uint64_t)vpn << 14, seg, total);
            uint64_t off = (uint64_t)vpn << 14;
            uint32_t w[9] = { 1, 1, 1, R_B, 1u | 4u, (uint32_t)off, (uint32_t)(off >> 32), total, 0 };
            ring_push(0x43, w, 9, n);
        }
        atomic_store(&issued_n, n);
        if (i == 0) atomic_store(&t_first_issue_ns, hv_lk_now());
        { uint64_t w0 = hv_lk_now(); mmio_write(0x1020, CHAN); uint64_t d = hv_lk_now() - w0, cur = atomic_load(&call_max_ns[0]); while (d > cur && !atomic_compare_exchange_weak(&call_max_ns[0], &cur, d)) {} }
        atomic_fetch_add(&progress, 1);
    }
    atomic_store(&submit_done, 1);
    return NULL;
}
static void *t_tick(void *arg) {
    (void)arg;
    while (!atomic_load(&stop_all)) {
        tl_kind = 2;
        hv_dev_lock_cls(&M, HV_LK_TICK);
        hv_pvg_lagfx_poll(G);            /* the production tick call: dev_mu held, lagfx_mu by trylock only */
        hv_dev_unlock(&M);
        tl_kind = 0;
        usleep(500);
    }
    return NULL;
}
static void *t_vcpu(void *arg) {   /* a guest CPU: ISR-shaped reads (0x1018, 0x1014), the ring-space read 0x100c, capability reads, and ignored writes */
    unsigned seed = (unsigned)(uintptr_t)arg * 2654435761u + 1u;
    uint64_t n = 0;
    while (!atomic_load(&stop_all)) {
        seed = seed * 1103515245u + 12345u;
        unsigned pick = (seed >> 16) % 8u;
        uint64_t t0 = hv_lk_now();
        if (pick < 3) {
            uint32_t pre = cell();
            uint32_t m = (uint32_t)mmio_read(0x1018);
            note_lat(0, hv_lk_now() - t0);
            atomic_fetch_add(&mask_reads, 1);
            if (m) { atomic_fetch_add(&mask_nonzero, 1); if (cell() < pre || (m & (1u << CHAN) && cell() == 0)) atomic_fetch_add(&bit_no_stamp, 1); }
            (void)mmio_read(0x1014);
        } else if (pick < 5) { (void)mmio_read(0x100c); note_lat(1, hv_lk_now() - t0); }
        else if (pick == 5) { uint32_t v = (uint32_t)mmio_read(0x1014); if (v) atomic_fetch_or(&cause_read, v); }
        else if (pick == 6) (void)mmio_read(0x122c);
        else mmio_write(0x1024, seed);
        if ((++n & 3) == 0) usleep(30);
    }
    return NULL;
}
static _Atomic uint64_t dv_ops, dv_wait_sum_ns, dv_wait_max_ns;
static void *t_devvcpu(void *arg) {   /* another device's MMIO (xhci / virtio shape): short work under dev_mu; how long did it wait while GPU drains ran? */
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
    (void)arg;
    uint32_t last = setup_n;   /* the setup stamps are not "observed" again (the first exec may already be writing B) */
    while (!atomic_load(&stop_all)) {
        uint32_t v = cell();
        if (v < last || (last && v == 0)) atomic_fetch_add(&stamp_regress, 1);
        if (v != last) {
            /* under TSan only exec stamps are checked: the next exec is issued after the acknowledgement below, so no write-back runs while B is read (a display op's stamp can be seen while the exec behind it is writing: benign, but a reported race) */
            if (!atomic_load(&lost_armed) && !(UNDER_TSAN && deep_tsan) && (!UNDER_TSAN || atomic_load(&lastexec[v & ((1u << 14) - 1u)]) == v) && !wb_ok_now(v)) atomic_fetch_add(&wb_guest_bad, 1);
            atomic_fetch_add(&obs_n, 1);
            if (v > setup_n && atomic_load(&t_first_stamp_ns) == 0) atomic_store(&t_first_stamp_ns, hv_lk_now());
            last = v;
            atomic_store(&observed_v, v);
            atomic_fetch_add(&progress, 1);
        }
        usleep(40);
    }
    return NULL;
}

/* ---- one world ---- */
typedef enum { INJ_NONE, INJ_SUBMIT_LOST, INJ_FENCE_LOST, INJ_NEVER } Inj;
typedef struct {
    const char *name; int ncmd, depth, display; unsigned delay_fixed_us, delay_max_us, wait_ms, hard_ms; int nvcpu; Inj inj; unsigned inj_at_ms; int stop_inflight; unsigned stop_at_ms; int stop_joined; int settle_ms; unsigned tick_cap_pct;   /* > 0: own_lock=1 must keep the tick's dev_mu hold below this percentage of the injected GPU delay */
} Cfg;

static char devname[300];
static int rd_on_start;   /* the redrive worker was running when this world came up (own_lock=1 and a library with the retire-only poll) */
static void world_up(int lock_mode, const Cfg *c) {
    memset(ram, 0, RSZ);
    hv_lk_set_narrow(lock_mode ? HV_LK_NARROW_GPU : 0);
    atomic_store(&stop_all, 0); atomic_store(&progress, 0); atomic_store(&irqs, 0); atomic_store(&irq_cell_max, 0); atomic_store(&issued_n, 0); atomic_store(&observed_v, 0);
    for (unsigned i = 0; i < (1u << 14); i++) atomic_store(&lastexec[i], 0);
    atomic_store(&stamp_regress, 0); atomic_store(&wb_guest_bad, 0); atomic_store(&wb_prog_bad, 0); atomic_store(&lockless_stamp, 0); atomic_store(&early_stamp, 0); atomic_store(&obs_n, 0); atomic_store(&wb_checks, 0); atomic_store(&bulk_writes, 0);
    atomic_store(&stamp_dev_held, 0); atomic_store(&stamp_dev_free, 0); atomic_store(&wr_dev_held, 0); atomic_store(&wr_dev_free, 0); atomic_store(&tick_stamp_dev_held, 0);
    atomic_store(&fw_dev_held, 0); atomic_store(&fw_dev_free, 0); atomic_store(&fw_tick, 0); atomic_store(&fw_total, 0); atomic_store(&fw_ns_total, 0);
    atomic_store(&lost_armed, 0); atomic_store(&lost_calls, 0); disp_a_g = disp_b = 0; atomic_store(&disp_calls, 0); atomic_store(&surf_calls, 0); atomic_store(&cause_signalled, 0); atomic_store(&cause_read, 0);
    atomic_store(&ord_d2l_block, 0); atomic_store(&ord_l2d_block, 0);
    for (int k = 0; k < 2; k++) { atomic_store(&lat_n[k], 0); atomic_store(&lat_sum_ns[k], 0); atomic_store(&lat_max_ns[k], 0); }
    atomic_store(&mask_nonzero, 0); atomic_store(&mask_reads, 0); atomic_store(&bit_no_stamp, 0);
    atomic_store(&call_max_ns[0], 0); atomic_store(&dv_ops, 0); atomic_store(&dv_wait_sum_ns, 0); atomic_store(&dv_wait_max_ns, 0);
    atomic_store(&inj_delay_max_us, 0); atomic_store(&inj_delay_fixed_us, 0); atomic_store(&inj_never, 0); atomic_store(&last_ready_ns, 0);
    lagfx_vk_test_inject_submit_result(0x7fffffff); lagfx_vk_test_inject_fence_result(0x7fffffff);
    g_wp = 0; g_n = 0; prev_stamp_written = 0; own_lock = lock_mode;
    char ms[16]; snprintf(ms, sizeof ms, "%u", c->wait_ms ? c->wait_ms : 2000u); setenv("LAGFX_VK_WAIT_MS", ms, 1);
    if (c->hard_ms) { snprintf(ms, sizeof ms, "%u", c->hard_ms); setenv("LAGFX_GPU_HARD_TIMEOUT_MS", ms, 1); } else unsetenv("LAGFX_GPU_HARD_TIMEOUT_MS");
    setenv("LAGFX_ARM64_EXEC", "1", 1);
    const char *why = NULL;
    G = hv_pvg_lagfx_create(&M, NULL, 5, &why);
    if (!G) { printf("FAIL cannot create the library device: %s\n", why ? why : "?"); exit(2); }
    lag_mu_ptr = &G->mu;
    rd_on_start = G->rd_on;
    hv_wbg_init(&wbg);
    hv_pvg_lagfx_set_display_hook(G, test_display_hook, NULL);
    hv_pvg_lagfx_set_surface_hook(G, test_surface_hook, NULL);
    hv_pvg_lagfx_set_lost_hook(G, test_lost_hook, NULL);
    hv_pvg_lagfx_set_wbguard(G, &wbg);
    lagfx_device_t *dv = G->dev;
    if (!dv->vk || !dv->vk->initialized) { printf("SKIPPED test_lagfx_real: the library has no Vulkan device on this host (%s): the real-Vulkan drain was NOT RUN\n", "lagfx_device_new gave no vk state"); exit(77); }
    snprintf(devname, sizeof devname, "%s", dv->vk->phys_props.deviceName);
    real_read = dv->desc.shell.read_memory; real_write = dv->desc.shell.write_memory;
    dv->desc.shell.read_memory = test_read_memory; dv->desc.shell.write_memory = test_write_memory;
    stamp_gpa = lgpa(L_STAMP) + 4u * CHAN;
    /* the guest's rings and tables */
    uint8_t *d = lp(L_SHARED) + 0x400;
    put32(d + 0x0c, 1); put32(d + 0x10, PFN(L_TABLE));
    for (uint32_t i = 0; i < NRING; i++) put32(lp(L_TABLE) + 4u * i, PFN(L_RING0 + i));
    put32(lp(L_ROOT), PFN(L_TOP)); put32(lp(L_ROOT) + 4, 2);
    put32(lp(L_TOP), PFN(L_LEAF));
    for (uint32_t v = 0; v < NVPN; v++) put32(lp(L_LEAF) + 4u * v, pfn_of(v));
    mk_buffer(R_B, 1, (uint64_t)B_PAGES * PG, VPN_B);
    mmio_write(0x101c, PFN(L_SHARED));
    mmio_write(0x1030, PFN(L_STAMP));
    /* define task 1 and its object list through the real ring (setup commands complete without GPU work) */
    { uint32_t w[4] = { 2, 0, 0, PFN(L_ROOT) }; uint32_t n = ++g_n; ring_push(0x38, w, 4, n); atomic_store(&lastexec[n], 0); mmio_write(0x1020, CHAN); }
    { uint32_t l[7] = { 1, VA_OBJ, 0, 0x30000, 0, 0x3000, 0x1000 }; uint32_t n = ++g_n; ring_push(0x44, l, 7, n); atomic_store(&lastexec[n], 0); mmio_write(0x1020, CHAN); }
    atomic_store(&issued_n, g_n);
    for (int k = 0; k < 2000 && cell() != g_n; k++) usleep(1000);
    if (cell() != g_n) { printf("FAIL world setup: stamp cell %u after the setup commands, expected %u\n", cell(), g_n); exit(2); }
    atomic_store(&observed_v, g_n);
    setup_n = g_n; atomic_store(&submit_done, 0); atomic_store(&t_first_issue_ns, 0); atomic_store(&t_first_stamp_ns, 0);
}

static HvLkSnap lk0[HV_LK_NALL], lk1[HV_LK_NALL];
static void run_phase(int lock_mode, const Cfg *c) {
    world_up(lock_mode, c);
    for (int k = 0; k < HV_LK_NALL; k++) { atomic_store(&hv_lk[k].hold_max_ns, 0); atomic_store(&hv_lk[k].wait_max_ns, 0); }
    hv_lk_snapshot(lk0);
    atomic_store(&inj_delay_fixed_us, c->delay_fixed_us); atomic_store(&inj_delay_max_us, c->delay_max_us);
    if (c->inj == INJ_NEVER) { atomic_store(&inj_never, 1); atomic_store(&lost_armed, 1); }
    deep_tsan = c->tick_cap_pct != 0;
    int depth = UNDER_TSAN && !deep_tsan ? 1 : c->depth;
    SubArg sa = { c->ncmd, depth, c->display };
    pthread_t sub, tk, sg, gu, dvc, vc[8];
    int nv = c->nvcpu > 8 ? 8 : c->nvcpu;
    uint64_t t0 = hv_lk_now();
    pthread_create(&dvc, NULL, t_devvcpu, NULL); pthread_create(&gu, NULL, t_guest, NULL);
    pthread_create(&tk, NULL, t_tick, NULL); pthread_create(&sg, NULL, t_signal, NULL);
    for (int i = 0; i < nv; i++) pthread_create(&vc[i], NULL, t_vcpu, (void *)(uintptr_t)(i + 1));
    pthread_create(&sub, NULL, t_submit, &sa);
    uint32_t first_exec_cell_target = 0; (void)first_exec_cell_target;
    uint64_t t_destroy_ns = 0;
    int destroyed = 0;
    uint32_t cell_at_destroy[2] = {0, 0};
    if (c->inj != INJ_NONE && c->inj != INJ_NEVER) {
        usleep(c->inj_at_ms * 1000u);
        atomic_store(&lost_armed, 1);
        if (c->inj == INJ_SUBMIT_LOST) lagfx_vk_test_inject_submit_result(VK_ERROR_DEVICE_LOST); else lagfx_vk_test_inject_fence_result(VK_ERROR_DEVICE_LOST);
    }
    if (c->stop_inflight) {
        usleep(c->stop_at_ms * 1000u);
        uint64_t d0 = hv_lk_now();
        hv_pvg_lagfx_destroy(G);   /* the VM stops with drains, ticks and guest reads in flight (production joins the CPU threads first; this is the stricter case) */
        t_destroy_ns = hv_lk_now() - d0; destroyed = 1;
        cell_at_destroy[0] = cell();
        usleep(150000);
        cell_at_destroy[1] = cell();
        atomic_store(&stop_all, 1);
    } else if (c->stop_joined) {
        usleep(c->stop_at_ms * 1000u);
        atomic_store(&stop_all, 1);   /* every guest / vCPU / tick thread is joined first, as hv_vm_quiesce does; GPU work is still pending */
        pthread_join(sub, NULL); pthread_join(tk, NULL); pthread_join(sg, NULL); pthread_join(dvc, NULL); pthread_join(gu, NULL); for (int i = 0; i < nv; i++) pthread_join(vc[i], NULL);
        uint64_t d0 = hv_lk_now();
        hv_pvg_lagfx_destroy(G);
        t_destroy_ns = hv_lk_now() - d0; destroyed = 1;
        cell_at_destroy[0] = cell(); usleep(150000); cell_at_destroy[1] = cell();
    } else {
        /* the submitter first (with a progress watchdog), then every command is submitted and the tick and the catch-up alone must retire the rest */
        uint64_t lastp = atomic_load(&progress); int stalled = 0;
        while (!atomic_load(&submit_done)) {
            usleep(20000);
            uint64_t p = atomic_load(&progress);
            if (p == lastp) {
                if (++stalled * 20 > (c->inj == INJ_NEVER ? 20000 : 15000)) {
                    printf("FAIL %s: no progress for %d ms: deadlock or livelock (own_lock=%d): cell=%u issued=%u observed=%u lagfx_mu depth=%d irqs=%llu lock-order d2l=%llu l2d=%llu\n", c->name, stalled * 20, own_lock, cell(), atomic_load(&issued_n), atomic_load(&observed_v), G->depth, (unsigned long long)atomic_load(&irqs), (unsigned long long)atomic_load(&ord_d2l_block), (unsigned long long)atomic_load(&ord_l2d_block));
                    fflush(stdout); _exit(3);
                }
            } else stalled = 0;
            lastp = p;
        }
        int lim = c->settle_ms ? c->settle_ms : 20000;
        for (int k = 0; k < lim / 5; k++) { if (atomic_load(&issued_n) && cell() == atomic_load(&issued_n) && atomic_load(&observed_v) == atomic_load(&issued_n)) break; usleep(5000); }
        usleep(30000);
    }
    atomic_store(&stop_all, 1);
    if (!c->stop_joined) { pthread_join(sub, NULL); pthread_join(tk, NULL); pthread_join(sg, NULL); pthread_join(dvc, NULL); pthread_join(gu, NULL); for (int i = 0; i < nv; i++) pthread_join(vc[i], NULL); }
    double wall_ms = (double)(hv_lk_now() - t0) / 1e6;
    hv_lk_snapshot(lk1);
    const char *tag = c->name;
    const uint32_t last_stamp = atomic_load(&issued_n);
    const lagfx_a64_stats_t *S = NULL; lagfx_device_t *dv = G->dev; if (dv && dv->protocol_state && !destroyed) S = lagfx_a64_res_stats(dv->protocol_state);
    if (destroyed) printf("  (library execution statistics unavailable after destroy)\n");
    uint64_t gpu_timeout = S ? S->gpu_timeout : 0, gpu_fail = S ? S->gpu_fail : 0, blit_done = S ? S->blit_done : 0, blit_rej = S ? S->blit_rejected : 0;
    /* ---- invariants ---- */
    CHECK(atomic_load(&stamp_regress) == 0, "%s own_lock=%d: stamp cell went backwards / repeated / to 0 %llu time(s)", tag, lock_mode, (unsigned long long)atomic_load(&stamp_regress));
    CHECK(atomic_load(&lockless_stamp) == 0, "%s own_lock=%d: %llu stamp write(s) / interrupt(s) without lagfx_mu held", tag, lock_mode, (unsigned long long)atomic_load(&lockless_stamp));
    CHECK(atomic_load(&wb_prog_bad) == 0, "%s own_lock=%d: %llu stamp(s) written before their write-back completed (program order, in the write_memory callback)", tag, lock_mode, (unsigned long long)atomic_load(&wb_prog_bad));
    CHECK(atomic_load(&wb_guest_bad) == 0, "%s own_lock=%d: %llu stamp(s) were visible to the guest before their write-back (acquire load)", tag, lock_mode, (unsigned long long)atomic_load(&wb_guest_bad));
    CHECK(atomic_load(&early_stamp) == 0, "%s own_lock=%d: %llu exec stamp(s) written before the (injected) GPU completion time", tag, lock_mode, (unsigned long long)atomic_load(&early_stamp));
    CHECK(atomic_load(&bit_no_stamp) == 0, "%s own_lock=%d: %llu 0x1018 read(s) returned the stamp bit while the stamp cell was 0 / went backwards", tag, lock_mode, (unsigned long long)atomic_load(&bit_no_stamp));
    CHECK(G->depth == 0 || destroyed, "%s own_lock=%d: lagfx_mu depth %d at rest", tag, lock_mode, G->depth);
    CHECK(atomic_load(&ord_d2l_block) == 0 || atomic_load(&ord_l2d_block) == 0, "%s own_lock=%d: LOCK ORDER INVERSION observed: dev_mu->lagfx_mu blocked %llu time(s) AND lagfx_mu->dev_mu %llu time(s)", tag, lock_mode, (unsigned long long)atomic_load(&ord_d2l_block), (unsigned long long)atomic_load(&ord_l2d_block));
    if (lock_mode) CHECK(atomic_load(&ord_d2l_block) == 0, "%s own_lock=1: %llu BLOCKING lagfx_mu acquisition(s) with dev_mu held (only the tick's trylock may do that)", tag, (unsigned long long)atomic_load(&ord_d2l_block));
    if (lock_mode && !c->stop_inflight) CHECK(atomic_load(&stamp_dev_held) == 0 && atomic_load(&wr_dev_held) == 0 && atomic_load(&fw_dev_held) == 0, "%s own_lock=1: the doorbell drain held dev_mu during %llu fence wait(s) / %llu write-back(s) / %llu stamp write(s)", tag, (unsigned long long)atomic_load(&fw_dev_held), (unsigned long long)atomic_load(&wr_dev_held), (unsigned long long)atomic_load(&stamp_dev_held));
    if (!lock_mode && !destroyed) CHECK(atomic_load(&fw_dev_free) == 0 || atomic_load(&fw_total) == 0, "%s own_lock=0: a fence wait ran without dev_mu (the default mode must hold it)", tag);
    if (!c->stop_inflight && !c->stop_joined) {
        for (int pass = 0; pass < 1; pass++) {
            CHECK(cell() == last_stamp, "%s own_lock=%d: final stamp %u != last issued %u (a completion was lost / never retired)", tag, lock_mode, cell(), last_stamp);
            CHECK(atomic_load(&irq_cell_max) == last_stamp, "%s own_lock=%d: the highest stamp an interrupt saw is %u, final is %u (no interrupt after the last stamp)", tag, lock_mode, atomic_load(&irq_cell_max), last_stamp);
        }
        CHECK(atomic_load(&obs_n) > 0, "%s own_lock=%d: the guest observed no stamp", tag, lock_mode);
        if (c->inj == INJ_NONE) {
            CHECK(!c->display || (disp_a_g == disp_b && atomic_load(&disp_calls) == (uint64_t)c->ncmd && disp_a_g == (uint64_t)c->ncmd), "%s own_lock=%d: display ops: hook calls %llu, invariant a=%llu b=%llu, expected %d", tag, lock_mode, (unsigned long long)atomic_load(&disp_calls), (unsigned long long)disp_a_g, (unsigned long long)disp_b, c->ncmd);
            CHECK(blit_done == (uint64_t)c->ncmd && blit_rej == 0, "%s own_lock=%d: the library ran %llu blit commands (rejected %llu), expected exactly %d (more = an exec ran twice, fewer = one was lost; a fixture error would make this a test of nothing)", tag, lock_mode, (unsigned long long)blit_done, (unsigned long long)blit_rej, c->ncmd);
            CHECK(gpu_fail == 0, "%s own_lock=%d: %llu GPU failure(s) reported by the library without any injection", tag, lock_mode, (unsigned long long)gpu_fail);
            CHECK(atomic_load(&bulk_writes) >= (uint64_t)c->ncmd, "%s own_lock=%d: %llu bulk write-back writes for %d execs (the write-back did not run)", tag, lock_mode, (unsigned long long)atomic_load(&bulk_writes), c->ncmd);
        }
        if (c->inj == INJ_NEVER) CHECK(atomic_load(&lost_calls) <= 1, "%s own_lock=%d: the lost hook was called %d times (at most once)", tag, lock_mode, atomic_load(&lost_calls));
        else if (c->inj == INJ_SUBMIT_LOST || c->inj == INJ_FENCE_LOST) CHECK(atomic_load(&lost_calls) == 1 && hv_pvg_lagfx_lost_seen(G) == 1, "%s own_lock=%d: the lost hook was called %d time(s), expected exactly 1", tag, lock_mode, atomic_load(&lost_calls));
        else CHECK(atomic_load(&lost_calls) == 0, "%s own_lock=%d: the lost hook fired without an injection", tag, lock_mode);
        if (c->inj == INJ_NONE && c->delay_max_us + c->delay_fixed_us >= 1000) {
            unsigned long long skips = atomic_load(&G->st_skip);
            CHECK(!lock_mode || skips > 0, "%s own_lock=1: no tick poll ever failed the trylock although drains held lagfx_mu in fence waits (the owed-poll path was not exercised)", tag);
        }
        if (gpu_timeout > 0) CHECK(atomic_load(&G->st_catchup) + atomic_load(&G->st_polls) > 0 || atomic_load(&G->st_skip) == 0, "%s own_lock=%d: exec(s) went pending but neither the tick nor the catch-up ever polled them", tag, lock_mode);
        if (c->wait_ms && c->wait_ms < c->delay_max_us / 1000u) CHECK(gpu_timeout > 0, "%s own_lock=%d: the delay exceeds the wait bound (%u ms) but the library never counted a pending (timed-out) exec", tag, lock_mode, c->wait_ms);
    }
    /* P0-2: what the counters say about guest reads of 0x1018 / 0x100c while a drain holds lagfx_mu */
    if (!c->stop_inflight && !c->stop_joined && c->inj == INJ_NONE && c->delay_fixed_us >= 50000 && c->nvcpu > 0) {
        if (lock_mode) CHECK(atomic_load(&G->rd_1018.waited) > 0 && atomic_load(&G->rd_1018.wait_max_ns) >= 20000000ull && atomic_load(&G->rd_100c.waited) > 0, "%s own_lock=1: with %u us GPU waits inside the drain the counters show 0x1018 waited %llu time(s), max %.1f ms; 0x100c waited %llu time(s) (the stall is not visible)", tag, c->delay_fixed_us, (unsigned long long)atomic_load(&G->rd_1018.waited), (double)atomic_load(&G->rd_1018.wait_max_ns) / 1e6, (unsigned long long)atomic_load(&G->rd_100c.waited));
        else CHECK(atomic_load(&G->st_contended) == 0, "%s own_lock=0: lagfx_mu was contended %llu time(s) although every entry holds dev_mu first (the wait is on dev_mu)", tag, (unsigned long long)atomic_load(&G->st_contended));
    }
    /* design doc section 10: with the redrive worker the tick never waits for a fence (it retires finished work only; the redrive is the worker's, which does not hold dev_mu) */
    if (lock_mode && rd_on_start) CHECK(atomic_load(&fw_tick) == 0, "%s own_lock=1: the tick made %llu blocking fence wait(s) while holding dev_mu (the redrive must be the worker's)", tag, (unsigned long long)atomic_load(&fw_tick));
    if (!lock_mode) CHECK(!rd_on_start && atomic_load(&G->st_rd_defer) == 0 && atomic_load(&G->st_rd_run) == 0, "%s own_lock=0: the redrive worker exists / ran (rd_on %d, deferred %llu, run %llu): the default mode must not change", tag, rd_on_start, (unsigned long long)atomic_load(&G->st_rd_defer), (unsigned long long)atomic_load(&G->st_rd_run));
    { uint64_t mx = atomic_load(&call_max_ns[0]); if (atomic_load(&lat_max_ns[0]) > mx) mx = atomic_load(&lat_max_ns[0]); if (atomic_load(&lat_max_ns[1]) > mx) mx = atomic_load(&lat_max_ns[1]);
      CHECK(mx < 5000000000ull, "%s own_lock=%d: one guest call (doorbell write / 0x1018 / 0x100c) took %.0f ms: starvation", tag, lock_mode, (double)mx / 1e6); }
    if (lock_mode && c->tick_cap_pct && !c->stop_inflight && !c->stop_joined) {
        CHECK((double)atomic_load(&dv_wait_max_ns) / 1e6 < (double)(c->delay_fixed_us + c->delay_max_us) / 1000.0 * (double)c->tick_cap_pct / 100.0, "%s own_lock=1: another device waited %.2f ms for dev_mu while the tick faced a pending exec (cap %u%% of the GPU delay)", tag, (double)atomic_load(&dv_wait_max_ns) / 1e6, c->tick_cap_pct);
        double cap_ms = (double)(c->delay_fixed_us + c->delay_max_us) / 1000.0 * (double)c->tick_cap_pct / 100.0, th = (double)lk1[HV_LK_TICK].hold_max_ns / 1e6;
        CHECK(rd_on_start, "%s own_lock=1: the redrive worker is not running (library without lagfx_device_poll_completions_ex?)", tag);
        CHECK(th < cap_ms, "%s own_lock=1: the tick held dev_mu for %.2f ms, cap %.2f ms (%u%% of the %.0f ms injected GPU delay): the tick waited for a fence", tag, th, cap_ms, c->tick_cap_pct, (double)(c->delay_fixed_us + c->delay_max_us) / 1000.0);
        CHECK(gpu_timeout > 0, "%s own_lock=1: no exec ever went pending, the tick never faced one (the phase tested nothing)", tag);
        CHECK(atomic_load(&G->st_rd_defer) > 0 && atomic_load(&G->st_rd_run) > 0, "%s own_lock=1: the tick deferred %llu redrive(s), the worker ran %llu (the held-command path was not exercised)", tag, (unsigned long long)atomic_load(&G->st_rd_defer), (unsigned long long)atomic_load(&G->st_rd_run));
        printf("  tick vs pending exec: tick dev_mu hold max %.2f ms (cap %.2f ms = %u%% of %.0f ms GPU delay), tick fence waits %llu, redrives deferred %llu, run by the worker %llu\n", th, cap_ms, c->tick_cap_pct, (double)(c->delay_fixed_us + c->delay_max_us) / 1000.0, (unsigned long long)atomic_load(&fw_tick), (unsigned long long)atomic_load(&G->st_rd_defer), (unsigned long long)atomic_load(&G->st_rd_run));
    }
    /* the tick must never hold dev_mu for longer than the GPU work it can be made to wait for (it can redrive a held exec: reported below) */
    if (!c->stop_inflight && !c->stop_joined && c->inj == INJ_NONE) {
        double lim_ms = (double)(c->delay_fixed_us + c->delay_max_us) / 1000.0 + 300.0;
        CHECK((double)lk1[HV_LK_TICK].hold_max_ns / 1e6 <= lim_ms, "%s own_lock=%d: the tick held dev_mu for %.1f ms (GPU delay bound %.1f ms)", tag, lock_mode, (double)lk1[HV_LK_TICK].hold_max_ns / 1e6, lim_ms);
    }
    if (destroyed) {
        CHECK(cell_at_destroy[0] == cell_at_destroy[1], "%s own_lock=%d: a stamp was written after destroy returned (%u -> %u)", tag, lock_mode, cell_at_destroy[0], cell_at_destroy[1]);
        CHECK(hv_pvg_lagfx_read(G, 0x1014) == 0, "%s own_lock=%d: a read after destroy returned a value", tag, lock_mode);
    }
    if (c->inj == INJ_NEVER) {
        uint64_t a = atomic_load(&t_first_issue_ns), b = atomic_load(&t_first_stamp_ns);
        CHECK(a && b && b - a >= (uint64_t)c->hard_ms * 800000ull, "%s own_lock=%d: the first exec's stamp appeared %.0f ms after it was issued although its fence never signals (hard limit %u ms): a stamp for unfinished GPU work", tag, lock_mode, a && b ? (double)(b - a) / 1e6 : -1.0, c->hard_ms);
        printf("  never-signal: first exec stamp %.0f ms after issue (hard limit %u ms)\n", a && b ? (double)(b - a) / 1e6 : -1.0, c->hard_ms);
    }
    char ls[900]; ls[0] = 0; if (!destroyed || 1) hv_pvg_lagfx_lockstat(G, ls, sizeof ls);
    /* the library-side counters must agree with what this test did, exactly (P0-2 counters) */
    { uint64_t n1018 = atomic_load(&G->rd_1018.n), n100c = atomic_load(&G->rd_100c.n);
      if (!destroyed) CHECK(n1018 == atomic_load(&lat_n[0]) && n100c == atomic_load(&lat_n[1]), "%s own_lock=%d: read counters 0x1018 %llu / 0x100c %llu, the test made %llu / %llu", tag, lock_mode, (unsigned long long)n1018, (unsigned long long)n100c, (unsigned long long)atomic_load(&lat_n[0]), (unsigned long long)atomic_load(&lat_n[1])); }
    printf("INFO real-vulkan %s own_lock=%d dev=\"%s\": wall %.0f ms, %d execs (%s), depth %d, delay %u+rand(0..%u) us, wait bound %u ms; guest observed %llu stamps, irqs %llu, last stamp %u; library: blit_done %llu pending(timeouts) %llu gpu_fail %llu; bulk write-backs %llu, wb checks %llu, surface cb %llu, display cb %llu\n",
           tag, lock_mode, devname, wall_ms, c->ncmd, c->display ? "+display op each" : "no display op", depth, c->delay_fixed_us, c->delay_max_us, c->wait_ms ? c->wait_ms : 2000u, (unsigned long long)atomic_load(&obs_n), (unsigned long long)atomic_load(&irqs), last_stamp,
           (unsigned long long)blit_done, (unsigned long long)gpu_timeout, (unsigned long long)gpu_fail, (unsigned long long)atomic_load(&bulk_writes), (unsigned long long)atomic_load(&wb_checks), (unsigned long long)atomic_load(&surf_calls), (unsigned long long)atomic_load(&disp_calls));
    printf("  where it ran: fence waits (blocking) total %llu (%.1f ms summed): doorbell drain with dev_mu HELD %llu / FREE %llu, by the tick %llu; write-back writes by drains: dev_mu held %llu / free %llu; stamp writes by drains: dev_mu held %llu / free %llu, by the tick (dev_mu held by design) %llu\n",
           (unsigned long long)atomic_load(&fw_total), (double)atomic_load(&fw_ns_total) / 1e6, (unsigned long long)atomic_load(&fw_dev_held), (unsigned long long)atomic_load(&fw_dev_free), (unsigned long long)atomic_load(&fw_tick), (unsigned long long)atomic_load(&wr_dev_held), (unsigned long long)atomic_load(&wr_dev_free),
           (unsigned long long)atomic_load(&stamp_dev_held), (unsigned long long)atomic_load(&stamp_dev_free), (unsigned long long)atomic_load(&tick_stamp_dev_held));
    printf("  lock order: blocking dev_mu->lagfx_mu %llu, lagfx_mu->dev_mu %llu; dev_mu gpu_doorbell: %llu acq, hold sum %.1f ms max %.2f ms; tick hold max %.2f ms; other-device vCPU dev_mu wait: %llu ops mean %.1f us max %.2f ms\n",
           (unsigned long long)atomic_load(&ord_d2l_block), (unsigned long long)atomic_load(&ord_l2d_block), (unsigned long long)(lk1[HV_LK_GPU].n - lk0[HV_LK_GPU].n), (double)(lk1[HV_LK_GPU].hold_ns - lk0[HV_LK_GPU].hold_ns) / 1e6, (double)lk1[HV_LK_GPU].hold_max_ns / 1e6, (double)lk1[HV_LK_TICK].hold_max_ns / 1e6,
           (unsigned long long)atomic_load(&dv_ops), atomic_load(&dv_ops) ? (double)atomic_load(&dv_wait_sum_ns) / 1e3 / (double)atomic_load(&dv_ops) : 0.0, (double)atomic_load(&dv_wait_max_ns) / 1e6);
    printf("  guest read latency (entry to return, includes the dev_mu wait in own_lock=0): 0x1018 n=%llu mean %.2f ms max %.2f ms; 0x100c n=%llu mean %.2f ms max %.2f ms; 0x1018 nonzero masks %llu of %llu\n",
           (unsigned long long)atomic_load(&lat_n[0]), atomic_load(&lat_n[0]) ? (double)atomic_load(&lat_sum_ns[0]) / 1e6 / (double)atomic_load(&lat_n[0]) : 0.0, (double)atomic_load(&lat_max_ns[0]) / 1e6,
           (unsigned long long)atomic_load(&lat_n[1]), atomic_load(&lat_n[1]) ? (double)atomic_load(&lat_sum_ns[1]) / 1e6 / (double)atomic_load(&lat_n[1]) : 0.0, (double)atomic_load(&lat_max_ns[1]) / 1e6,
           (unsigned long long)atomic_load(&mask_nonzero), (unsigned long long)atomic_load(&mask_reads));
    printf("  starvation report: longest doorbell write %.2f ms, longest 0x1018 read %.2f ms, longest 0x100c read %.2f ms, lagfx_mu wait max %.2f ms, tick skips %llu (longest run %llu)\n", (double)atomic_load(&call_max_ns[0]) / 1e6, (double)atomic_load(&lat_max_ns[0]) / 1e6, (double)atomic_load(&lat_max_ns[1]) / 1e6, (double)atomic_load(&G->st_wait_max_ns) / 1e6, (unsigned long long)atomic_load(&G->st_skip), (unsigned long long)atomic_load(&G->st_skip_run_max));
    if (destroyed) printf("  stop: destroy took %.1f ms (%s)\n", (double)t_destroy_ns / 1e6, c->stop_inflight ? "drains, tick and guest reads in flight" : "every thread joined first, GPU work pending");
    printf("  %s", ls);
    if (!destroyed) {   /* the write-back audit summary the runner writes as g7_wb_audit.json: live (lock-free, no lagfx_mu) and, after destroy, the copy captured at teardown */
        char jb[12288], ja[12288]; size_t nl = hv_pvg_lagfx_wb_audit_json(G, jb, sizeof jb);
        CHECK(nl == 0 || (nl < sizeof jb && jb[0] == '{' && (jb[nl - 1] == '}' || jb[nl - 2] == '}')), "%s own_lock=%d: live audit summary is one JSON object (n=%zu)", tag, lock_mode, nl);
        hv_pvg_lagfx_destroy(G); destroyed = 1;
        size_t na = hv_pvg_lagfx_wb_audit_json(G, ja, sizeof ja);
        CHECK(nl == 0 || (na > 0 && ja[0] == '{'), "%s own_lock=%d: after destroy the summary captured at teardown is returned (live n=%zu, final n=%zu)", tag, lock_mode, nl, na);
        printf("  wb audit file text: live %zu bytes, after destroy %zu bytes%s\n", nl, na, nl == 0 ? " (the device has no summary here)" : "");
    }
    if (!destroyed) hv_pvg_lagfx_destroy(G);
    lagfx_vk_test_inject_submit_result(0x7fffffff); lagfx_vk_test_inject_fence_result(0x7fffffff);
    atomic_store(&inj_delay_fixed_us, 0); atomic_store(&inj_delay_max_us, 0); atomic_store(&inj_never, 0);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    int iters = argc > 1 ? atoi(argv[1]) : 1;
    const char *only = argc > 2 ? argv[2] : NULL;
    ram = aligned_alloc(0x4000, RSZ);
    if (!ram) return 2;
    lock_init();
    pthread_mutexattr_t ra; pthread_mutexattr_init(&ra); pthread_mutex_init(&ring_mu, &ra);
    alarm((unsigned)(300 + iters * 400));
    printf("test_lagfx_real: %d iteration(s), TSan build: %s (the library and Mesa are NOT instrumented), real Vulkan, delay by interposition\n", iters, UNDER_TSAN ? "yes" : "no");
    /*               name                   ncmd depth disp fixed  max  waitms hard vcpu inj               at_ms stop_in stop_at stop_join settle */
    const Cfg phases[] = {
        { "fast-real-gpu",                   300, 4, 1,     0,     0,     0,    0,  3, INJ_NONE,         0, 0, 0, 0, 0 },
        { "slow-gpu-in-bound-wait",          120, 2, 1,  1500,  4000,     0,    0,  3, INJ_NONE,         0, 0, 0, 0, 0 },
        { "slow-gpu-pending-path",            60, 2, 1,     0, 40000,     8,    0,  3, INJ_NONE,         0, 0, 0, 0, 0 },
        { "isr-reads-during-60ms-drain",      24, 1, 0, 60000,     0,  2000,    0,  3, INJ_NONE,         0, 0, 0, 0, 0 },
        { "device-lost-at-submit",           400, 3, 1,   500,  2000,     0,    0,  3, INJ_SUBMIT_LOST, 120, 0, 0, 0, 0 },
        { "device-lost-at-fence-wait",       400, 3, 1,  3000,  3000,     0,    0,  3, INJ_FENCE_LOST,  120, 0, 0, 0, 0 },
        { "fence-never-signals",               6, 1, 0,     0,     0,    20,  400,  2, INJ_NEVER,         0, 0, 0, 0, 12000 },
        { "stop-with-threads-in-flight",    1500, 3, 1, 30000,     0,  2000,    0,  3, INJ_NONE,         0, 1, 250, 0, 0 },
        { "stop-after-join-gpu-pending",    1500, 3, 1,     0, 60000,     8,    0,  2, INJ_NONE,         0, 0, 250, 1, 0 },
        /* tick vs drain at the same moment, execs go pending (2 ms bound) and are retired / redriven by tick, worker and drains: the library must have run exactly ncmd execs */
        { "tick-vs-drain-no-duplicate",      160, 4, 1,  2000,  4000,     2,    0,  3, INJ_NONE,         0, 0, 0, 0, 0 },
        /* tick vs MMIO: 8 guest CPUs hammer 0x1018 / 0x100c / 0x1014 while the tick and the worker retire; no command or event may be lost */
        { "tick-vs-mmio-no-lost",            200, 6, 1,  1000,  6000,     3,    0,  8, INJ_NONE,         0, 0, 0, 0, 0 },
        /* DEVICE_LOST while commands are held behind a pending exec (40 ms GPU, 8 ms bound): ownership returns, held commands complete as failed, one lost hook */
        { "device-lost-with-held",           300, 4, 1, 40000,     0,     8,    0,  3, INJ_FENCE_LOST,  150, 0, 0, 0, 0 },
        /* VM stop with threads in flight while commands are held (pending exec): nothing freed under the GPU, no stamp after destroy */
        { "stop-inflight-held",             1500, 4, 1, 60000,     0,     8,    0,  3, INJ_NONE,         0, 1, 300, 0, 0 },
        /* the tick faces a pending exec with held commands behind it: GPU 400 ms, the drain's wait bound 150 ms (so every exec goes pending and the ring commands behind it are held); own_lock=1 asserts the tick's dev_mu hold < 20 % of the delay */
        { "tick-vs-pending-exec",              8, 4, 0,400000,     0,   150,    0,  0, INJ_NONE,         0, 0, 0, 0, 0, 20 },
    };
    for (int it = 0; it < iters; it++) {
        for (int mode = 0; mode < 2; mode++)
            for (unsigned i = 0; i < sizeof phases / sizeof phases[0]; i++) {
                if (only && !strstr(phases[i].name, only)) continue;
                run_phase(mode, &phases[i]);
                if (bad) { printf("FAIL test_lagfx_real (first failing phase: %s own_lock=%d)\n", phases[i].name, mode); return 1; }
            }
    }
    printf("PASS test_lagfx_real\n");
    return 0;
}
