/* core/hv_lockstat.h - per-holder-class hold and wait time of the machine-wide device lock (dev_mu). Header-only, C11, no platform headers: the engine
   (core/machine.c) and the host concurrency test (tests/test_lock_narrow.c) use the SAME code.

   What is measured (monotonic ns, clock_gettime; no per-call logging, only counters that a periodic stats line prints):
     hold: time from the OUTERMOST acquisition to the matching release on one thread (dev_mu is recursive: nested lock/unlock pairs add nothing), charged to the class
           given at the outermost acquisition (or later relabelled by hv_lk_reclass(), e.g. the PCIe window once it knows which device the access is for).
     wait: time a thread spent blocked in pthread_mutex_lock because the trylock failed (the uncontended path takes no wait timestamps).
   Classes: gpu_doorbell (gfx window MMIO: the whole library drain), tick (the CPU-0 tick; everything it polls is inside), pump_copy (live surface / capture copy of the
   frame pump), virtio / xhci (vCPU MMIO to those PCI devices), mmio (every other MMIO window), other (the rest: getters, tests).
   Sub-sections of the tick (tick/gpu_poll, tick/virtio, tick/xhci, tick/other) are timed INSIDE the tick's hold and are NOT additional hold time; they say what the tick spends it on.
   Cost: one clock read at the outermost acquire, one at the outermost release, a few relaxed loads/stores (the counters are written only by the lock holder, so no atomic RMW).
   A PCI window access is first counted as mmio and relabelled virtio/xhci once the device is known. The statistics are a process-wide singleton (one machine per process). Disabled (all calls become one branch) with HV_LOCK_STATS=0 / G7_LOCK_STATS=0.

   HV_LOCK_NARROW (also G7_LOCK_NARROW: the Android runner scrubs HV_*) is a bit mask of default-OFF narrowing stages:
     HV_LK_NARROW_PUMP (1): the frame pump copies the guest surface OUTSIDE dev_mu (page list snapshotted under it, copy into a private snapshot validated by core/hv_wbguard.h). See devices/pvg_lite.c.
     HV_LK_NARROW_GPU (2): the library's gfx window is self-locked: a doorbell / MMIO access runs under lagfx_mu (devices/pvg_lagfx.c), so the drain (submit, fence wait, GPU write-back) is
         OUTSIDE dev_mu; the display / surface hooks take dev_mu inside it; the tick polls with trylock. Lock order and the no-loss argument: devices/pvg_lagfx.c "Lock order".
   Exactly one TU defines HV_LOCKSTAT_DEFINE before including this header. */
#ifndef HV_LOCKSTAT_H
#define HV_LOCKSTAT_H
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { HV_LK_OTHER = 0, HV_LK_GPU, HV_LK_TICK, HV_LK_PUMP, HV_LK_VIRTIO, HV_LK_XHCI, HV_LK_MMIO, HV_LK_NCLS,
       HV_LK_SUB_GPUPOLL = HV_LK_NCLS, HV_LK_SUB_VIRTIO, HV_LK_SUB_XHCI, HV_LK_SUB_OTHER, HV_LK_NALL };
#define HV_LK_NARROW_PUMP 1u
#define HV_LK_NARROW_GPU 2u   /* the lagfx gfx window runs under the library lock lagfx_mu, not dev_mu (fence wait + write-back outside dev_mu); needs devices/pvg_lagfx.c */

typedef struct {
    _Atomic uint64_t n;          /* outermost acquisitions (sub-sections: timed sections) */
    _Atomic uint64_t contended;  /* acquisitions that had to wait */
    _Atomic uint64_t hold_ns, hold_max_ns, wait_ns, wait_max_ns;
} HvLkCell;

extern HvLkCell hv_lk[HV_LK_NALL];
extern __thread int hv_lk_depth;
extern __thread int hv_lk_cur;
extern __thread uint64_t hv_lk_t0;
extern __thread uint64_t hv_lk_w_ns;   /* the wait that preceded the outermost acquisition (moved with the label by hv_lk_reclass) */
extern __thread int hv_lk_w_cont;
extern _Atomic int hv_lk_on_;       /* -1 unread, 0 off, 1 on */
extern _Atomic int hv_lk_narrow_;   /* -1 unread, else the mask */

static inline uint64_t hv_lk_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static inline int hv_lk_env_flag(const char *a, const char *b, int dflt) {
    const char *e = getenv(a);
    if (!e || !*e) e = getenv(b);
    return e && *e ? atoi(e) : dflt;
}
static inline int hv_lk_on(void) {
    int v = atomic_load_explicit(&hv_lk_on_, memory_order_relaxed);
    if (v < 0) { v = hv_lk_env_flag("HV_LOCK_STATS", "G7_LOCK_STATS", 1) != 0; atomic_store(&hv_lk_on_, v); }
    return v;
}
/* The narrowing mask; read once from the environment (after the runner's scrub, so G7_LOCK_NARROW is what reaches it on Android), or set by a test. */
static inline unsigned hv_lk_narrow(void) {
    int v = atomic_load_explicit(&hv_lk_narrow_, memory_order_relaxed);
    if (v < 0) { v = hv_lk_env_flag("HV_LOCK_NARROW", "G7_LOCK_NARROW", 0); if (v < 0) v = 0; atomic_store(&hv_lk_narrow_, v); }
    return (unsigned)v;
}
static inline void hv_lk_set_narrow(unsigned mask) { atomic_store(&hv_lk_narrow_, (int)mask); }
static inline void hv_lk_set_on(int on) { atomic_store(&hv_lk_on_, on != 0); }

/* Writers hold dev_mu (hold) or have just acquired it (wait), so a relaxed load + store is enough; readers only need an untorn 64-bit word. */
static inline void hv_lk_add(_Atomic uint64_t *a, uint64_t v) { atomic_store_explicit(a, atomic_load_explicit(a, memory_order_relaxed) + v, memory_order_relaxed); }
static inline void hv_lk_max(_Atomic uint64_t *a, uint64_t v) { if (v > atomic_load_explicit(a, memory_order_relaxed)) atomic_store_explicit(a, v, memory_order_relaxed); }

/* Call right AFTER the mutex was taken. wait_ns / contended describe how it was taken. */
static inline void hv_lk_acquired(int cls, int contended, uint64_t wait_ns) {
    if (!hv_lk_on()) return;
    if (hv_lk_depth++ > 0) return;   /* recursive re-entry: already counted */
    hv_lk_cur = cls; hv_lk_w_ns = wait_ns; hv_lk_w_cont = contended;
    HvLkCell *c = &hv_lk[cls];
    hv_lk_add(&c->n, 1);
    if (contended) { hv_lk_add(&c->contended, 1); hv_lk_add(&c->wait_ns, wait_ns); hv_lk_max(&c->wait_max_ns, wait_ns); }
    hv_lk_t0 = hv_lk_now();
}
/* Call right BEFORE the mutex is released (still the holder). */
static inline void hv_lk_releasing(void) {
    if (!hv_lk_on() || hv_lk_depth <= 0) return;
    if (--hv_lk_depth > 0) return;
    uint64_t d = hv_lk_now() - hv_lk_t0;
    HvLkCell *c = &hv_lk[hv_lk_cur];
    hv_lk_add(&c->hold_ns, d);
    hv_lk_max(&c->hold_max_ns, d);
}
/* The outermost hold on this thread (if any) is really for class `cls`: the caller learnt that only after taking the lock (PCI window -> which device). The acquisition count, the
   wait that preceded it and the hold all move to the new label (a max that was already recorded stays at the old label as well: maxima cannot be un-recorded). */
static inline void hv_lk_reclass(int cls) {
    if (!hv_lk_on() || hv_lk_depth != 1 || hv_lk_cur == cls) return;
    HvLkCell *o = &hv_lk[hv_lk_cur], *c = &hv_lk[cls];
    hv_lk_add(&o->n, (uint64_t)0 - 1); hv_lk_add(&c->n, 1);
    if (hv_lk_w_cont) {
        hv_lk_add(&o->contended, (uint64_t)0 - 1); hv_lk_add(&o->wait_ns, (uint64_t)0 - hv_lk_w_ns);
        hv_lk_add(&c->contended, 1); hv_lk_add(&c->wait_ns, hv_lk_w_ns); hv_lk_max(&c->wait_max_ns, hv_lk_w_ns);
    }
    hv_lk_cur = cls;
}

/* A timed sub-section inside a hold (tick). */
static inline uint64_t hv_lk_sub_begin(void) { return hv_lk_on() ? hv_lk_now() : 0; }
static inline void hv_lk_sub_end(int sub, uint64_t t0) {
    if (!t0) return;
    uint64_t d = hv_lk_now() - t0;
    HvLkCell *c = &hv_lk[sub];
    hv_lk_add(&c->n, 1); hv_lk_add(&c->hold_ns, d); hv_lk_max(&c->hold_max_ns, d);
}

/* Class of an MMIO window by its registered name (PCI windows are relabelled per device by hv_lk_reclass). */
static inline int hv_lk_class_for_mmio(const char *name) {
    if (!name) return HV_LK_MMIO;
    if (!strcmp(name, "gfx")) return HV_LK_GPU;
    return HV_LK_MMIO;
}

static const char *const hv_lk_names[HV_LK_NALL] = {"other", "gpu_doorbell", "tick", "pump_copy", "virtio", "xhci", "mmio", "tick/gpu_poll", "tick/virtio", "tick/xhci", "tick/other"};

typedef struct { uint64_t n, contended, hold_ns, hold_max_ns, wait_ns, wait_max_ns; } HvLkSnap;
static inline void hv_lk_snapshot(HvLkSnap out[HV_LK_NALL]) {
    for (int i = 0; i < HV_LK_NALL; i++) {
        out[i].n = atomic_load_explicit(&hv_lk[i].n, memory_order_relaxed);
        out[i].contended = atomic_load_explicit(&hv_lk[i].contended, memory_order_relaxed);
        out[i].hold_ns = atomic_load_explicit(&hv_lk[i].hold_ns, memory_order_relaxed);
        out[i].hold_max_ns = atomic_load_explicit(&hv_lk[i].hold_max_ns, memory_order_relaxed);
        out[i].wait_ns = atomic_load_explicit(&hv_lk[i].wait_ns, memory_order_relaxed);
        out[i].wait_max_ns = atomic_load_explicit(&hv_lk[i].wait_max_ns, memory_order_relaxed);
    }
}
/* One line, cumulative since start, for the periodic stats print: "g7-lock: narrow=<mask> <class>=n/hold_ms/holdmax_ms/wait_ms/waitmax_ms ...". Returns the length. */
static inline size_t hv_lk_format(char *buf, size_t cap, uint64_t t_s) {
    HvLkSnap s[HV_LK_NALL];
    hv_lk_snapshot(s);
    size_t o = 0;
    int w = snprintf(buf, cap, "g7-lock: t=%llus narrow=%u stats=%d (per class: acquisitions/hold_ms/hold_max_ms/wait_ms/wait_max_ms/contended; tick/<sub> are inside the tick's hold)", (unsigned long long)t_s, hv_lk_narrow(), hv_lk_on());
    if (w < 0) return 0;
    o = (size_t)w < cap ? (size_t)w : cap - 1;
    for (int i = 0; i < HV_LK_NALL && o + 1 < cap; i++) {
        w = snprintf(buf + o, cap - o, " %s=%llu/%.1f/%.2f/%.1f/%.2f/%llu", hv_lk_names[i], (unsigned long long)s[i].n, (double)s[i].hold_ns / 1e6, (double)s[i].hold_max_ns / 1e6,
                     (double)s[i].wait_ns / 1e6, (double)s[i].wait_max_ns / 1e6, (unsigned long long)s[i].contended);
        if (w < 0) break;
        o += (size_t)w < cap - o ? (size_t)w : cap - o - 1;
    }
    if (o + 2 < cap) { buf[o++] = '\n'; buf[o] = 0; }
    return o;
}

#ifdef HV_LOCKSTAT_DEFINE
HvLkCell hv_lk[HV_LK_NALL];
__thread int hv_lk_depth;
__thread int hv_lk_cur;
__thread uint64_t hv_lk_t0;
__thread uint64_t hv_lk_w_ns;
__thread int hv_lk_w_cont;
_Atomic int hv_lk_on_ = -1;
_Atomic int hv_lk_narrow_ = -1;
#endif
#endif
