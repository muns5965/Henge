/* Host concurrency test for the device-lock (dev_mu) narrowing stage "frame pump copy outside the lock" (HV_LOCK_NARROW bit 1) and for the hold/wait statistics
   (core/hv_lockstat.h). HOST HARNESS, not the device: x86_64 or any Linux, a real recursive pthread mutex standing in for HvMachine.dev_mu, the REAL devices/pvg_lite.c
   (through tests/test_pvg.c's flat-RAM machine and recording Metal stub), real threads:
     - 1 "GPU" thread: guest ring writes (outside the lock), then the doorbell through the gfx window UNDER the lock (class gpu_doorbell), swapping between two 1920x1080 surfaces;
       a simulated drain time (a sleep while holding the lock; labelled simulated) stands in for the library's drain.
     - 2 "vCPU" threads: short MMIO accesses to virtio / xhci / generic windows under the lock.
     - 1 "tick" thread: the CPU-0 tick shape (lock class tick, hv_pvg_lite_poll, timed sub-sections).
     - 1 "pump" thread: hv_pvg_lite_live_surface_bgra at a steady rate (the real function, the switch under test).
     - 1 monitor: reads the channel's stamp word continuously (monotonic check).
   Checks per run: no deadlock (progress watchdog + alarm), every stamp the GPU thread issued is published exactly in order (final stamp == last issued, never decreasing,
   never 0), every swap counted, every pump frame is EXACTLY surface A or surface B when the guest does not write the surfaces (bytes identical to the reference), the final frame equals
   the reference of the last swapped surface, the nesting depth ends at 0 on every thread, hold-time counters are consistent. A second phase (not under TSan, the race is the point)
   has a guest writer thread rewriting the surface pages and flipping a page-list present bit while the pump copies: frames may be torn (every byte is one of the two patterns) or discarded,
   never a crash, never a state change; afterwards a quiet frame is exact again.
   Stage 2 additions (the frame pump's snapshot + write-back guard, core/hv_wbguard.h, and the stop / GPU-lost retirement of the narrow path): a "library writer" thread rewrites a whole surface
   inside one write-back group (hv_wbg_write ... hv_wbg_section_end, exactly the calls the glue's write_memory callback and lagfx_mu release make), with or without dev_mu around the group;
   with the guard every frame the pump returns must be a whole, uniform surface (never torn), every refused / discarded frame leaves the caller's buffer byte-for-byte untouched, and
   frames still get through; an UNGUARDED writer is the negative control (tears are counted and reported, not required). Then the narrow path is retired by hv_pvg_lite_gpu_lost_note and by
   hv_pvg_lite_stop: the private snapshot buffer is released, frames keep coming through the in-lock path.
   Usage: test_lock_narrow [iterations] [tsan]    (build: tools/lock-narrow-test.sh) */
#define PVG_TEST_REAL_LOCK
#define PVG_TEST_NO_MAIN
#ifndef RSZ
#define RSZ (64u << 20)
#endif
#include "test_pvg.c"

#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>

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

/* ---- the lock: the same code path as core/machine.c's hv_dev_lock_cls / hv_dev_unlock around the same hv_lockstat.h calls (the engine adds only wait-site diagnostics) ---- */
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

/* ---- the scene ---- */
#define FW 1920
#define FH 1080
#define CH 4
static uint8_t *surf_p0[2];            /* first data page (as a pointer) of surface A (mapping 3) and B (mapping 4) */
static uint32_t surf_list[2];          /* list page numbers */
static uint32_t surf_npg;
static uint32_t surf_fourcc;
static uint8_t *ref[2];                /* reference BGRA frames of A and B */
static uint32_t g_stamp_issued;        /* last stamp the GPU thread wrote into a command */
static _Atomic int stop, gpu_done;
static _Atomic uint64_t progress;
static int bad_local;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); bad++; bad_local++; } } while (0)

static uint8_t *data_at(int s, uint64_t off) { return pgp((uint32_t)((surf_p0[s] - ram + RB) >> 14) + (uint32_t)(off >> 14)) + (off & 0x3fff); }

/* Surface A and B: deterministic content; reference BGRA bytes computed independently of the code under test (BGRA is a plain copy; RGhA through pvg_half.h's table, as test_pvg does). */
static void build_scene(uint32_t fourcc) {
    hv_pvg_lite_set_mode(FW, FH);
    dev_new(1);
    chan_setup(CH, 1);
    surf_fourcc = fourcc;
    g_ss_stamp = 40; g_stamp_issued = 40;
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(CH, 1, ++g_stamp_issued, a1, 8); ring_bell(CH);
    uint32_t tabp = alloc_page(), descp = alloc_page();
    uint32_t bpp = fourcc == 0x52476841u ? 8 : 4;
    uint64_t bytes = (uint64_t)FW * bpp * FH;
    surf_npg = (uint32_t)((bytes + 0x3fff) >> 14);
    ((uint32_t *)pgp(tabp))[0] = (uint32_t)((((uint64_t)descp << 14) >> 12) | 1);
    ios_w(ios_o, 0x1010, (uint64_t)tabp << 14, 8);
    const uint8_t *lut = hv_half_to_byte_table();
    for (int s = 0; s < 2; s++) {
        surf_list[s] = alloc_page();
        uint32_t p0 = next_page;
        for (uint32_t i = 0; i < surf_npg; i++) ((uint32_t *)pgp(surf_list[s]))[i] = (alloc_page() << 2) | 1;
        surf_p0[s] = pgp(p0);
        put_desc(pgp(descp) + 0x400 * (3 + s), surf_list[s], fourcc, bytes, FW, FH, (uint64_t)FW * bpp, 0);
        uint32_t x = 777u + 31u * (uint32_t)s;
        for (uint64_t off = 0; off < bytes; off += 2) {
            x = x * 1664525u + 1013904223u;
            uint16_t h = (uint16_t)(x >> 16);
            if (fourcc == 0x52476841u && (x & 7) == 0) h = (uint16_t)(0x3800 + (h & 0x7ff));
            memcpy(data_at(s, off), &h, 2);
        }
        if (!ref[s]) ref[s] = malloc((size_t)FW * FH * 4);
        if (fourcc == 0x52476841u) for (int y = 0; y < FH; y++) hv_half_row_to_bgra((const uint16_t *)data_at(s, (uint64_t)y * FW * 8), ref[s] + (uint64_t)y * FW * 4, FW, lut);
        else for (int y = 0; y < FH; y++) memcpy(ref[s] + (uint64_t)y * FW * 4, data_at(s, (uint64_t)y * FW * 4), (size_t)FW * 4);
    }
}

static void gpu_ring_swap(int s, unsigned drain_us) {
    uint32_t sw[10] = {0, 0, (uint32_t)(3 + s), 0x5, 0, 0, 0, 0, 3, 0xabcd};
    chan_cmd(CH, 8, ++g_stamp_issued, sw, 40);   /* the guest's ring write: outside the lock */
    hv_dev_lock_cls(&M, HV_LK_GPU);              /* the MMIO dispatch: gfx window, class gpu_doorbell */
    ring_bell(CH);
    if (drain_us) usleep(drain_us);              /* SIMULATED library drain (the real one is the fence wait + write-back) */
    hv_dev_unlock(&M);
}

typedef struct { int swaps, drain_us, pump_every_us; _Atomic uint64_t vcpu_ops, vcpu_wait_max_ns, vcpu_wait_sum_ns, frames, frames_bad, frames_discarded, stamp_regress, ticks, frames_torn, buf_clobbered; int expect_exact, expect_pattern, expect_uniform; } Run;
static Run R;
static uint64_t shared_a, shared_b;   /* device state guarded by the lock: the invariant a == b must hold whenever the lock is free */
static uint32_t last_seen_stamp;

static void *t_gpu(void *arg) {
    (void)arg;
    for (int i = 0; i < R.swaps; i++) { gpu_ring_swap(i & 1, (unsigned)R.drain_us); atomic_fetch_add(&progress, 1); }
    atomic_store(&gpu_done, 1);
    return NULL;
}
static void *t_vcpu(void *arg) {
    int id = (int)(intptr_t)arg;
    uint64_t n = 0;
    while (!atomic_load(&stop)) {
        uint64_t t0 = hv_lk_now();
        hv_dev_lock_cls(&M, HV_LK_MMIO);
        uint64_t w = hv_lk_now() - t0;
        hv_lk_reclass(id ? HV_LK_XHCI : HV_LK_VIRTIO);
        shared_a++; shared_b++;               /* "device register" update */
        if (shared_a != shared_b) { bad_local++; }
        hv_dev_unlock(&M);
        atomic_fetch_add(&R.vcpu_ops, 1);
        atomic_fetch_add(&R.vcpu_wait_sum_ns, w);
        uint64_t cur = atomic_load(&R.vcpu_wait_max_ns);
        while (w > cur && !atomic_compare_exchange_weak(&R.vcpu_wait_max_ns, &cur, w)) {}
        if ((++n & 15) == 0) usleep(50);
    }
    return NULL;
}
static void *t_tick(void *arg) {
    (void)arg;
    while (!atomic_load(&stop)) {
        hv_dev_lock_cls(&M, HV_LK_TICK);
        uint64_t s0 = hv_lk_sub_begin(); hv_pvg_lite_poll(dev); hv_lk_sub_end(HV_LK_SUB_GPUPOLL, s0);
        s0 = hv_lk_sub_begin(); shared_a++; shared_b++; hv_lk_sub_end(HV_LK_SUB_VIRTIO, s0);
        hv_dev_unlock(&M);
        atomic_fetch_add(&R.ticks, 1);
        usleep(1000);
    }
    return NULL;
}
static uint8_t *pump_buf;
static int frame_matches(const uint8_t *f, int s) { return !memcmp(f, ref[s], (size_t)FW * FH * 4); }
static uint8_t *pump_before;
static void *t_pump(void *arg) {
    (void)arg;
    uint32_t w, h; size_t need;
    while (!atomic_load(&stop)) {
        if (R.expect_uniform) memcpy(pump_before, pump_buf, (size_t)FW * FH * 4);   /* the caller's picture before the call */
        int rc = hv_pvg_lite_live_surface_bgra(dev, pump_buf, (size_t)FW * FH * 4, &w, &h, &need);
        if (R.expect_uniform && rc != 0 && memcmp(pump_before, pump_buf, (size_t)FW * FH * 4)) atomic_fetch_add(&R.buf_clobbered, 1);   /* a refused frame must leave the buffer exactly as it was */
        if (rc == 0 && R.expect_uniform) {
            int okp = 1;
            for (size_t i = 0; okp && i < (size_t)FW * FH * 4; i += 61) if (pump_buf[i] != pump_buf[0] || (pump_buf[0] != 0x11 && pump_buf[0] != 0x22)) okp = 0;
            if (!okp) atomic_fetch_add(&R.frames_torn, 1);
        }
        if (rc == 0) {
            atomic_fetch_add(&R.frames, 1);
            if (w != FW || h != FH) atomic_fetch_add(&R.frames_bad, 1);
            else if (R.expect_exact && !frame_matches(pump_buf, 0) && !frame_matches(pump_buf, 1)) atomic_fetch_add(&R.frames_bad, 1);
            else if (R.expect_pattern) {   /* torn is fine; garbage is not: every sampled byte is one of the two patterns the guest writes */
                int okp = 1;
                for (size_t i = 0; okp && i < (size_t)FW * FH * 4; i += 61) if (pump_buf[i] != 0x11 && pump_buf[i] != 0x22) okp = 0;
                if (!okp) atomic_fetch_add(&R.frames_bad, 1);
            }
        } else atomic_fetch_add(&R.frames_discarded, 1);
        if (R.pump_every_us) usleep((unsigned)R.pump_every_us);
    }
    return NULL;
}
static void *t_monitor(void *arg) {
    (void)arg;
    uint32_t prev = 0;
    while (!atomic_load(&stop)) {
        uint32_t v;
#if UNDER_TSAN
        hv_dev_lock_cls(&M, HV_LK_OTHER); v = stamp_of(CH); hv_dev_unlock(&M);   /* TSan: the device writes the stamp under the lock; the guest's unlocked read is exercised in the other builds */
#else
        v = __atomic_load_n((uint32_t *)(pgp(fifo_pn) + 4 * CH), __ATOMIC_ACQUIRE);   /* the guest polls its stamp cell without any lock */
#endif
        if (v < prev) atomic_fetch_add(&R.stamp_regress, 1);
        if (prev && v == 0) atomic_fetch_add(&R.stamp_regress, 1);
        prev = v;
        usleep(20);
    }
    return NULL;
}
/* the guest writer of phase 2: rewrites both surfaces with pattern 0x11 / 0x22 row chunks and, now and then, drops a present bit of a page-list entry for a moment */
static void *t_guest_writer(void *arg) {
    (void)arg;
    uint8_t pat = 0x11;
    while (!atomic_load(&stop)) {
        for (int s = 0; s < 2; s++) {
            for (uint32_t pg = 0; pg < surf_npg && !atomic_load(&stop); pg++) {
                memset(data_at(s, (uint64_t)pg << 14), pat, 0x4000);
                if ((pg & 63) == 17) { uint32_t *e = &((uint32_t *)pgp(surf_list[s]))[5]; uint32_t v = *e; *e = v & ~1u; *e = v; }
            }
        }
        pat = pat == 0x11 ? 0x22 : 0x11;
    }
    return NULL;
}

/* the library's write-back: a whole surface in ONE group. lib_guard: the glue's calls (core/hv_wbguard.h); lib_under_dev_mu: the old drain ran under dev_mu. Pattern 0x11 / 0x22 per group. */
static int lib_guard, lib_under_dev_mu;
static _Atomic uint64_t lib_groups;
static void *t_lib_writer(void *arg) {
    (void)arg;
    HvWbGuard *wg = hv_pvg_lite_wbguard(dev);
    uint8_t pat = 0x11;
    while (!atomic_load(&stop)) {
        for (int s = 0; s < 2 && !atomic_load(&stop); s++) {
            if (lib_under_dev_mu) hv_dev_lock_cls(&M, HV_LK_GPU);
            if (lib_guard) hv_wbg_write(wg, 0x4000);                      /* the first bulk write of the critical section opens the group */
            for (uint32_t pg = 0; pg < surf_npg; pg++) {
                memset(data_at(s, (uint64_t)pg << 14), pat, 0x4000);
                if ((pg & 15) == 0) sched_yield();                          /* widen the window: the pump copies while the group is open */
            }
            if (lib_guard) hv_wbg_section_end(wg);                          /* the outermost release of lagfx_mu */
            if (lib_under_dev_mu) hv_dev_unlock(&M);
            atomic_fetch_add(&lib_groups, 1);
            usleep(8000);   /* one frame write-back per ~16 ms at most (a 60 Hz guest); a writer that never pauses would starve the pump by design (counted as discards) */
        }
        pat = pat == 0x11 ? 0x22 : 0x11;
    }
    return NULL;
}

static void run_threads(int with_writer) {
    pthread_t g, v0, v1, tk, pm, mo, wr = 0;
    atomic_store(&stop, 0); atomic_store(&gpu_done, 0); atomic_store(&progress, 0);
    pthread_create(&mo, NULL, t_monitor, NULL);
    pthread_create(&v0, NULL, t_vcpu, (void *)(intptr_t)0);
    pthread_create(&v1, NULL, t_vcpu, (void *)(intptr_t)1);
    pthread_create(&tk, NULL, t_tick, NULL);
    pthread_create(&pm, NULL, t_pump, NULL);
    if (with_writer == 1) pthread_create(&wr, NULL, t_guest_writer, NULL);
    else if (with_writer == 2) pthread_create(&wr, NULL, t_lib_writer, NULL);
    pthread_create(&g, NULL, t_gpu, NULL);
    /* progress watchdog: a stuck GPU thread (lock cycle) must fail the run, never hang it */
    uint64_t last = 0; int stalled = 0;
    while (!atomic_load(&gpu_done)) {
        usleep(100000);
        uint64_t p = atomic_load(&progress);
        if (p == last) { if (++stalled > 100) { printf("FAIL no progress for 10 s: deadlock or livelock\n"); fflush(stdout); _exit(3); } } else stalled = 0;
        last = p;
    }
    pthread_join(g, NULL);
    usleep(20000);
    atomic_store(&stop, 1);
    pthread_join(pm, NULL); pthread_join(tk, NULL); pthread_join(v0, NULL); pthread_join(v1, NULL); pthread_join(mo, NULL);
    if (with_writer) pthread_join(wr, NULL);
}

static HvLkSnap snap0[HV_LK_NALL], snap1[HV_LK_NALL];
typedef struct { double pump_hold_ms, pump_max_ms, vc_wait_ms, vc_max_ms, gpu_hold_ms; uint64_t pump_n, vc_ops, frames; int runs; } Agg;
static Agg agg[2][2];   /* [narrow][RGhA] */
static double pump_hold_ms, pump_hold_max_ms, vcpu_wait_ms_sum, vcpu_wait_max_ms;
static double agg_guard_discard, agg_guard_frames;

static void one_config(uint32_t fourcc, unsigned narrow, int swaps, int drain_us, int with_writer, int verbose) {
    const char *fn = fourcc == 0x52476841u ? "RGhA" : "BGRA";
    hv_lk_set_narrow(narrow);
    build_scene(fourcc);
    memset(&R, 0, sizeof R);
    R.swaps = swaps; R.drain_us = drain_us; R.pump_every_us = 1500; R.expect_exact = !with_writer;
    shared_a = shared_b = 0;
    for (int c = 0; c < HV_LK_NALL; c++) { atomic_store(&hv_lk[c].hold_max_ns, 0); atomic_store(&hv_lk[c].wait_max_ns, 0); }   /* maxima are per configuration */
    hv_lk_snapshot(snap0);
    uint64_t narrow0 = hv_pvg_lite_live_narrow_count(dev);
    uint64_t t0 = hv_lk_now();
    run_threads(with_writer);
    double wall_ms = (double)(hv_lk_now() - t0) / 1e6;
    hv_lk_snapshot(snap1);
    const char *tag = with_writer ? "guest-writes" : "static-guest";
    CHECK(R.stamp_regress == 0, "%s %s narrow=%u: the stamp cell went backwards or to 0 %llu time(s)", fn, tag, narrow, (unsigned long long)R.stamp_regress);
    CHECK(stamp_of(CH) == g_stamp_issued, "%s %s narrow=%u: lost or unpublished stamp: cell %u, last issued %u", fn, tag, narrow, stamp_of(CH), g_stamp_issued);
    CHECK(hv_pvg_lite_swaps(dev) >= (unsigned long long)swaps, "%s %s narrow=%u: swaps counted %llu < %d issued", fn, tag, narrow, (unsigned long long)hv_pvg_lite_swaps(dev), swaps);
    CHECK(shared_a == shared_b, "%s %s narrow=%u: the lock-guarded device invariant broke (%llu != %llu)", fn, tag, narrow, (unsigned long long)shared_a, (unsigned long long)shared_b);
    CHECK(R.frames_bad == 0, "%s %s narrow=%u: %llu frame(s) not exactly A or B", fn, tag, narrow, (unsigned long long)R.frames_bad);
    CHECK(R.frames >= (UNDER_TSAN ? 1u : 2u), "%s %s narrow=%u: the pump made only %llu frames", fn, tag, narrow, (unsigned long long)R.frames);
    CHECK(hv_lk_depth == 0, "%s %s narrow=%u: main thread's lock depth is %d", fn, tag, narrow, hv_lk_depth);
    uint64_t narrow_frames = hv_pvg_lite_live_narrow_count(dev) - narrow0;
    if (narrow) CHECK(narrow_frames == R.frames, "%s %s narrow=%u: %llu frames, %llu through the narrow path", fn, tag, narrow, (unsigned long long)R.frames, (unsigned long long)narrow_frames);
    else CHECK(narrow_frames == 0, "%s %s: switch off but %llu frames took the narrow path", fn, tag, (unsigned long long)narrow_frames);
    if (!with_writer) {
        uint32_t w, h; size_t need;
        int last = (swaps - 1) & 1;
        int rc = hv_pvg_lite_live_surface_bgra(dev, pump_buf, (size_t)FW * FH * 4, &w, &h, &need);
        CHECK(rc == 0 && frame_matches(pump_buf, last), "%s %s narrow=%u: final frame is not the reference of the last swapped surface (rc %d)", fn, tag, narrow, rc);
    }
    pump_hold_ms = (double)(snap1[HV_LK_PUMP].hold_ns - snap0[HV_LK_PUMP].hold_ns) / 1e6;
    uint64_t pn = snap1[HV_LK_PUMP].n - snap0[HV_LK_PUMP].n;
    pump_hold_max_ms = (double)snap1[HV_LK_PUMP].hold_max_ns / 1e6;
    if (pn) { agg[narrow & 1][fourcc == 0x52476841u].pump_hold_ms += pump_hold_ms; agg[narrow & 1][fourcc == 0x52476841u].pump_n += pn; if (pump_hold_max_ms > agg[narrow & 1][fourcc == 0x52476841u].pump_max_ms) agg[narrow & 1][fourcc == 0x52476841u].pump_max_ms = pump_hold_max_ms; }
    { Agg *a = &agg[narrow & 1][fourcc == 0x52476841u]; a->vc_ops += R.vcpu_ops; a->vc_wait_ms += (double)R.vcpu_wait_sum_ns / 1e6; if ((double)R.vcpu_wait_max_ns / 1e6 > a->vc_max_ms) a->vc_max_ms = (double)R.vcpu_wait_max_ns / 1e6; a->gpu_hold_ms += (double)(snap1[HV_LK_GPU].hold_ns - snap0[HV_LK_GPU].hold_ns) / 1e6; a->frames += R.frames; a->runs++; }
    vcpu_wait_ms_sum = (double)R.vcpu_wait_sum_ns / 1e6; vcpu_wait_max_ms = (double)R.vcpu_wait_max_ns / 1e6;
    if (verbose)
        printf("INFO host harness %s %s narrow=%u: wall %.0f ms, %d swaps (simulated drain %d us), pump frames %llu (hold %.3f ms per pump_copy hold, %llu holds, sum %.1f ms), vCPU ops %llu, vCPU lock wait: mean %.1f us max %.2f ms, gpu_doorbell hold %.1f ms, tick hold %.1f ms\n",
               fn, tag, narrow, wall_ms, swaps, drain_us, (unsigned long long)R.frames, pn ? pump_hold_ms / (double)pn : 0.0, (unsigned long long)pn, pump_hold_ms,
               (unsigned long long)R.vcpu_ops, R.vcpu_ops ? (double)R.vcpu_wait_sum_ns / 1e3 / (double)R.vcpu_ops : 0.0, vcpu_wait_max_ms,
               (double)(snap1[HV_LK_GPU].hold_ns - snap0[HV_LK_GPU].hold_ns) / 1e6, (double)(snap1[HV_LK_TICK].hold_ns - snap0[HV_LK_TICK].hold_ns) / 1e6);
}

/* Torn-frame tolerance, phase 2, on BGRA only: the writer thread rewrites both surfaces with 0x11 / 0x22 pages while the pump copies. Every byte of every returned frame must be
   0x11 or 0x22 (or the initial random content before the writer's first pass reaches it: only counted after the writer has covered everything once). */
static void torn_phase(unsigned narrow, int swaps) {
    hv_lk_set_narrow(narrow);
    build_scene(0x42475241u);
    memset(&R, 0, sizeof R);
    R.swaps = swaps; R.drain_us = 100; R.pump_every_us = 800; R.expect_exact = 0; R.expect_pattern = 1;
    atomic_store(&stop, 0);
    /* cover everything once with 0x11 first (quiet), so that each later byte is 0x11 or 0x22 */
    for (int s = 0; s < 2; s++) memset(surf_p0[s], 0x11, (size_t)surf_npg << 14);
    run_threads(1);
    CHECK(stamp_of(CH) == g_stamp_issued, "torn narrow=%u: lost stamp (%u vs %u)", narrow, stamp_of(CH), g_stamp_issued);
    CHECK(R.stamp_regress == 0, "torn narrow=%u: stamp regressed", narrow);
    CHECK(R.frames_bad == 0, "torn narrow=%u: %llu frame(s) with a byte that is neither pattern (garbage, not tearing)", narrow, (unsigned long long)R.frames_bad);
    CHECK(shared_a == shared_b, "torn narrow=%u: device invariant broke", narrow);
    /* a quiet frame is a whole, valid frame again: pages are uniform 0x11/0x22 per 16 KB page, so every byte is one of the two */
    uint32_t w, h; size_t need;
    int rc = hv_pvg_lite_live_surface_bgra(dev, pump_buf, (size_t)FW * FH * 4, &w, &h, &need);
    int okb = rc == 0 && w == FW && h == FH;
    for (size_t i = 0; okb && i < (size_t)FW * FH * 4; i += 61) if (pump_buf[i] != 0x11 && pump_buf[i] != 0x22) okb = 0;
    CHECK(okb, "torn narrow=%u: the quiet frame after the writer stopped is not valid (rc %d)", narrow, rc);
    /* the frames taken during the writes: pump kept a count; a per-byte check of those frames is done inline below through frames_bad == 0 requirement */
    printf("INFO host harness torn-phase narrow=%u: %llu frames copied while the guest rewrote the surfaces, %llu discarded (page present bit dropped), none crashed\n",
           narrow, (unsigned long long)R.frames, (unsigned long long)R.frames_discarded);
}


/* Guarded narrow copy against the library's write-back (a whole surface per write-back group). guard=1: the glue's hv_wbg calls are made; guard=0 is the negative control (tearing is
   possible and only reported). under_mu=1: the group runs inside dev_mu like a default-mode drain. */
static void guard_phase(unsigned narrow, int guard, int under_mu, int swaps) {
    hv_lk_set_narrow(narrow);
    build_scene(0x42475241u);
    memset(&R, 0, sizeof R);
    R.swaps = swaps; R.drain_us = 100; R.pump_every_us = 400; R.expect_exact = 0; R.expect_uniform = 1;
    lib_guard = guard; lib_under_dev_mu = under_mu; atomic_store(&lib_groups, 0);
    for (int s = 0; s < 2; s++) memset(surf_p0[s], 0x11, (size_t)surf_npg << 14);
    memset(pump_buf, 0x77, (size_t)FW * FH * 4);
    HvWbGuard *wg = hv_pvg_lite_wbguard(dev);
    uint64_t ok0 = 0, open0 = 0, torn0 = 0;
    ok0 = hv_pvg_lite_snap_stats(dev, &open0, &torn0);
    run_threads(2);
    uint64_t open1 = 0, torn1 = 0, ok1 = hv_pvg_lite_snap_stats(dev, &open1, &torn1);
    const char *tag = guard ? (under_mu ? "guarded,group inside dev_mu" : "guarded,group outside dev_mu") : "UNGUARDED negative control";
    CHECK(R.stamp_regress == 0 && stamp_of(CH) == g_stamp_issued, "guard-phase %s narrow=%u: stamp problem (cell %u issued %u)", tag, narrow, stamp_of(CH), g_stamp_issued);
    CHECK(shared_a == shared_b, "guard-phase %s narrow=%u: device invariant broke", tag, narrow);
    CHECK(atomic_load(&wg->seq) % 2 == 0, "guard-phase %s narrow=%u: a write-back group was left open", tag, narrow);
    CHECK(R.buf_clobbered == 0, "guard-phase %s narrow=%u: a refused frame changed the caller's buffer %llu time(s)", tag, narrow, (unsigned long long)R.buf_clobbered);
    if (guard) {
        CHECK(R.frames_torn == 0, "guard-phase %s narrow=%u: %llu torn frame(s) returned although the write-back was guarded", tag, narrow, (unsigned long long)R.frames_torn);
        if (narrow & 1u) CHECK(R.frames >= 1, "guard-phase %s narrow=%u: the pump never got a frame through (%llu discarded)", tag, narrow, (unsigned long long)R.frames_discarded);
    }
    printf("INFO host harness guard-phase [%s] narrow=%u: %llu write-back groups, pump frames returned %llu (torn %llu), refused/discarded %llu (snapshot path: ok %llu, refused-open %llu, discarded-torn %llu), caller buffer clobbered %llu times\n",
           tag, narrow, (unsigned long long)atomic_load(&lib_groups), (unsigned long long)R.frames, (unsigned long long)R.frames_torn, (unsigned long long)R.frames_discarded,
           (unsigned long long)(ok1 - ok0), (unsigned long long)(open1 - open0), (unsigned long long)(torn1 - torn0), (unsigned long long)R.buf_clobbered);
    if (guard && !under_mu) agg_guard_discard += (double)(R.frames_discarded);
    if (guard && !under_mu) agg_guard_frames += (double)R.frames;
}

/* The narrow path is retired by a GPU loss and by the VM stop: the snapshot buffer is released (by the pump, the owner), frames keep coming through the in-lock path. */
static void retire_phase(void) {
    hv_lk_set_narrow(1);
    build_scene(0x42475241u);
    memset(&R, 0, sizeof R);
    uint32_t w, h; size_t need;
    gpu_ring_swap(0, 0);   /* the guest's first swap: surface A is the current frame */
    int rc = hv_pvg_lite_live_surface_bgra(dev, pump_buf, (size_t)FW * FH * 4, &w, &h, &need);
    CHECK(rc == 0 || rc == -1, "retire: unexpected rc %d", rc);
    uint64_t n0 = hv_pvg_lite_live_narrow_count(dev);
    if (rc == 0) {
        CHECK(n0 >= 1, "retire: a frame did not take the narrow path before the loss");
        CHECK(hv_pvg_lite_snap_held(dev) == 1, "retire: no private snapshot while the narrow path is in use");
        hv_pvg_lite_gpu_lost_note(dev);
        rc = hv_pvg_lite_live_surface_bgra(dev, pump_buf, (size_t)FW * FH * 4, &w, &h, &need);
        CHECK(rc == 0 && frame_matches(pump_buf, 0), "retire: after GPU lost the in-lock path did not return the frame (rc %d)", rc);
        CHECK(hv_pvg_lite_snap_held(dev) == 0, "retire: the snapshot buffer was not released after GPU lost");
        CHECK(hv_pvg_lite_live_narrow_count(dev) == n0, "retire: a frame still took the narrow path after GPU lost");
    }
    hv_pvg_lite_stop(dev);   /* idempotent; built-in device (no library): releases the snapshot and retires the narrow path */
    hv_pvg_lite_stop(dev);
    CHECK(hv_pvg_lite_snap_held(dev) == 0, "retire: snapshot still held after stop");
    rc = hv_pvg_lite_live_surface_bgra(dev, pump_buf, (size_t)FW * FH * 4, &w, &h, &need);
    CHECK(rc == 0, "retire: the in-lock path stopped working after stop (rc %d)", rc);
    CHECK(hv_pvg_lite_snap_held(dev) == 0 && hv_pvg_lite_live_narrow_count(dev) == n0, "retire: narrow path active after stop");
    printf("INFO host harness retire-phase: GPU-lost and VM-stop both retire the narrow path, the snapshot buffer is released, frames still come through the in-lock path\n");
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    int iters = argc > 1 ? atoi(argv[1]) : 3;
    ram = aligned_alloc(0x4000, RSZ);
    pump_buf = aligned_alloc(64, (size_t)FW * FH * 4);
    pump_before = aligned_alloc(64, (size_t)FW * FH * 4);
    if (!ram || !pump_buf || !pump_before) return 2;
    lock_init();
    if (argc > 2 && !strcmp(argv[2], "overhead")) {   /* uncontended lock+unlock pair cost, statistics off vs on (single thread; the engine adds the same two clock reads per OUTERMOST hold) */
        const int N = 5000000;
        for (int rep = 0; rep < 3; rep++)
            for (int on = 0; on < 2; on++) {
                hv_lk_set_on(on);
                uint64_t t0 = hv_lk_now();
                for (int i = 0; i < N; i++) { hv_dev_lock_cls(&M, HV_LK_MMIO); hv_dev_unlock(&M); }
                printf("OVERHEAD host harness stats=%d: %.1f ns per uncontended lock+unlock pair\n", on, (double)(hv_lk_now() - t0) / N);
            }
        return 0;
    }
    alarm((unsigned)(60 + iters * 20));   /* absolute upper bound: a hang fails the run */
    printf("test_lock_narrow: %d iteration(s), TSan build: %s\n", iters, UNDER_TSAN ? "yes (guest-write phase skipped)" : "no");
    for (int it = 0; it < iters; it++) {
        int v = it == 0;
        unsigned order[2] = {it & 1 ? 1u : 0u, it & 1 ? 0u : 1u};
        for (int k = 0; k < 2; k++) {
            one_config(0x42475241u, order[k], 400, 400, 0, v);
            one_config(0x52476841u, order[k], 400, 400, 0, v);
        }
        if (!UNDER_TSAN) { torn_phase(1, 200); torn_phase(0, 200); }   /* guest-CPU writes: not guarded by anything on the host; may tear, never garbage */
        if (!UNDER_TSAN) {   /* the library's write-back, guarded (the race with the copy is the seqlock's by design: not run under TSan) */
            guard_phase(1, 1, 0, 300);   /* pump narrow, group outside dev_mu (stage 2 on: lagfx_mu) */
            guard_phase(1, 1, 1, 300);   /* pump narrow, group inside dev_mu (default-mode drain with the pump's narrow bit on) */
            guard_phase(0, 1, 1, 150);   /* old in-lock pump against a drain inside dev_mu: exact, nothing to discard */
            if (it == 0) guard_phase(1, 0, 0, 300);   /* negative control: the same without the guard */
        }
        retire_phase();
        if (bad_local) break;
    }
    /* the statistics: classes that ran must have counts and sane totals; nothing may be held at the end */
    HvLkSnap s[HV_LK_NALL];
    hv_lk_snapshot(s);
    for (int c = 0; c <= HV_LK_XHCI; c++) if (c != HV_LK_OTHER) CHECK(s[c].n > 0 && s[c].hold_ns > 0, "class %s was never counted", hv_lk_names[c]);
    CHECK(s[HV_LK_SUB_GPUPOLL].n > 0, "tick sub-section gpu_poll never counted");
    for (int f = 0; f < 2; f++) {
        printf("SUMMARY host harness %s, %d runs each (not the device): ", f ? "RGhA 1920x1080 (16.6 MB)" : "BGRA 1920x1080 (8.3 MB)", agg[0][f].runs);
        for (int n = 0; n < 2; n++) {
            Agg *a = &agg[n][f];
            printf("%s: pump_copy hold mean %.3f ms max %.2f ms over %llu holds | vCPU lock wait mean %.1f us max %.2f ms over %llu ops | frames %llu%s", n ? "NARROW" : "off   ",
                   a->pump_n ? a->pump_hold_ms / (double)a->pump_n : 0.0, a->pump_max_ms, (unsigned long long)a->pump_n, a->vc_ops ? a->vc_wait_ms * 1e3 / (double)a->vc_ops : 0.0, a->vc_max_ms,
                   (unsigned long long)a->vc_ops, (unsigned long long)a->frames, n ? "\n" : " || ");
        }
    }
    char line[1400]; hv_lk_format(line, sizeof line, 1);
    printf("%s", line);
    printf("%s test_lock_narrow\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
