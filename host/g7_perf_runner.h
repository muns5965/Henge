#ifndef HENGEVM_G7_PERF_RUNNER_H
#define HENGEVM_G7_PERF_RUNNER_H
/* The reading side of host/g7_perf.h for host/ui_runner_vm_clone.c: copies the counters the engine, the devices and the OS already keep into a G7PerfSample. READ-ONLY: it takes no lock, starts no
   thread, makes no system call except one getrusage() and, per vCPU, an open/read/close of /proc/self/task/<tid>/schedstat (stat as fallback), and changes nothing the machine does. A reading that is not available is simply not set (CSV empty / JSON null).
   Included by the runner only (it needs the machine and board types); the file writing and formatting live in host/g7_perf.h. */
#include <sys/resource.h>

#include "g7_perf.h"
#include "g7_mem.h"
#include "hv_lockstat.h"
#include "pvg_lite.h"
#include "runner_vm_core.h"
#include "vm.h"

extern uint64_t hv_net_tx_frames, hv_net_rx_frames, hv_net_tx_bytes, hv_net_rx_bytes;
extern int hv_net_counters_live(void);   /* host/net_slirp.c (guest-network build) or host/stubs_portable.c (0) */

/* The engine's tick is 1/24 MHz (host/platform.h): ns = ticks * 125 / 3. */
static inline uint64_t g7perf_ticks_ns(uint64_t t) { return (uint64_t)(((unsigned __int128)t * 125u) / 3u); }
static inline void g7perf_kb(G7PerfSample *s, int id, uint64_t kb) { if (kb != HV_G7M_UNKNOWN) g7perf_set(s, id, kb); }

#define G7PERF_BLK(s, pfx, blk, dsk) do { \
    g7perf_set(s, G7PF_##pfx##_host_syscalls, (dsk).read_syscalls + (dsk).write_syscalls); \
    g7perf_set(s, G7PF_##pfx##_disk_write_calls, (dsk).write_calls); \
    g7perf_set(s, G7PF_##pfx##_host_write_bytes, (dsk).write_bytes); \
    g7perf_set(s, G7PF_##pfx##_flush_calls, (dsk).flush_calls); \
    if (blk) { HvBlkPerf bp_; hv_virtio_blk_perf(blk, &bp_); \
        g7perf_set(s, G7PF_##pfx##_guest_requests, bp_.guest_requests); g7perf_set(s, G7PF_##pfx##_guest_segments, bp_.guest_segments); \
        g7perf_set(s, G7PF_##pfx##_guest_read_bytes, bp_.guest_read_bytes); g7perf_set(s, G7PF_##pfx##_guest_write_bytes, bp_.guest_write_bytes); \
        g7perf_set(s, G7PF_##pfx##_io_ns, bp_.io_ns); g7perf_set(s, G7PF_##pfx##_service_ns, bp_.service_ns); g7perf_set(s, G7PF_##pfx##_service_max_ns, bp_.service_max_ns); \
        g7perf_set(s, G7PF_##pfx##_latency_ns, bp_.latency_ns); g7perf_set(s, G7PF_##pfx##_latency_max_ns, bp_.latency_max_ns); g7perf_set(s, G7PF_##pfx##_completed, bp_.completed); } \
} while (0)

/* m: the memory sample of the same 10 s step (NULL = none), rs: the runner's frame counters (NULL = none). */
static void g7perf_collect(G7PerfSample *s, const HvG7Mem *m, const HvRunnerStats *rs) {
    g7perf_clear(s);
    HvMachine *mc = hv_vm_machine();
    if (mc) {
        /* Per vCPU (core/machine.h HvVcpuPerf): each counter is written only by its own vCPU thread, so these are exact (relaxed loads here). The machine-wide vcpu_* fields below are their SUMS over the
           vCPUs of this run; they used to be taken from HvStats, whose fields several threads bump without a lock (increments can be lost) and which the device-lock / TLBI-sync counters filled only with
           --stats. HvStats is used here only for translate_ticks (a relaxed atomic add in the translator). Device-lock waits are those of vCPU threads (a device thread that waits is not a vCPU). */
        const HvStats *st = &mc->stats;
        uint64_t sum_blocks = 0, sum_wfi_n = 0, sum_wfi_t = 0, sum_dl_n = 0, sum_dl_t = 0, sum_sy_n = 0, sum_sy_t = 0, sum_run = 0;
        int nc = mc->ncpus > 0 ? mc->ncpus : 0, all_run = nc > 0;
        if (nc > HV_MAX_CPUS) nc = HV_MAX_CPUS;
        for (int i = 0; i < nc; i++) {
            const HvVcpuPerf *vp = &mc->percpu[i].perf;
            uint64_t blocks = mc->cpus[i] ? __atomic_load_n(&mc->cpus[i]->icount, __ATOMIC_RELAXED) : 0;   /* blocks the dispatcher entered: a plain ++ by the vCPU's own thread */
            uint64_t wn = __atomic_load_n(&vp->wfi_n, __ATOMIC_RELAXED), wt = g7perf_ticks_ns(__atomic_load_n(&vp->wfi_ticks, __ATOMIC_RELAXED));
            uint64_t dn = __atomic_load_n(&vp->devlock_n, __ATOMIC_RELAXED), dt = g7perf_ticks_ns(__atomic_load_n(&vp->devlock_ticks, __ATOMIC_RELAXED));
            uint64_t sn = __atomic_load_n(&vp->sync_n, __ATOMIC_RELAXED), sy = g7perf_ticks_ns(__atomic_load_n(&vp->sync_ticks, __ATOMIC_RELAXED));
            sum_blocks += blocks; sum_wfi_n += wn; sum_wfi_t += wt; sum_dl_n += dn; sum_dl_t += dt; sum_sy_n += sn; sum_sy_t += sy;
            uint64_t run = 0;
            int have_run = g7perf_thread_cpu_ns("/proc/self/task", (int)__atomic_load_n(&vp->tid, __ATOMIC_RELAXED), &run);
            if (have_run) sum_run += run; else all_run = 0;
            if (i >= G7PERF_MAXCPU) continue;   /* the runner accepts 1..4 vCPUs; the table has four */
            static const int first[G7PERF_MAXCPU] = { G7PF_vcpu0_run_cpu_ns, G7PF_vcpu1_run_cpu_ns, G7PF_vcpu2_run_cpu_ns, G7PF_vcpu3_run_cpu_ns };
            int f = first[i];   /* the eight fields of a vCPU are consecutive: run_cpu_ns, blocks, wfi_count, wfi_ns, devlock_waits, devlock_wait_ns, tlbi_sync_count, tlbi_sync_ns */
            if (have_run) g7perf_set(s, f + 0, run);
            g7perf_set(s, f + 1, blocks); g7perf_set(s, f + 2, wn); g7perf_set(s, f + 3, wt);
            g7perf_set(s, f + 4, dn); g7perf_set(s, f + 5, dt); g7perf_set(s, f + 6, sn); g7perf_set(s, f + 7, sy);
        }
        if (nc > 0) {
            g7perf_set(s, G7PF_vcpu_blocks_dispatched, sum_blocks);
            g7perf_set(s, G7PF_vcpu_wfi_count, sum_wfi_n); g7perf_set(s, G7PF_vcpu_wfi_ns, sum_wfi_t);
            g7perf_set(s, G7PF_vcpu_devlock_waits, sum_dl_n); g7perf_set(s, G7PF_vcpu_devlock_wait_ns, sum_dl_t);
            g7perf_set(s, G7PF_vcpu_tlbi_sync_count, sum_sy_n); g7perf_set(s, G7PF_vcpu_tlbi_sync_ns, sum_sy_t);
            if (all_run) g7perf_set(s, G7PF_vcpu_run_ns, sum_run);
        }
        g7perf_set(s, G7PF_vcpu_translate_ns, g7perf_ticks_ns(__atomic_load_n(&st->translate_ticks, __ATOMIC_RELAXED)));   /* all vCPUs together (no per-vCPU translate time exists) */
    }
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        g7perf_set(s, G7PF_proc_cpu_user_ns, (uint64_t)ru.ru_utime.tv_sec * 1000000000ull + (uint64_t)ru.ru_utime.tv_usec * 1000ull);
        g7perf_set(s, G7PF_proc_cpu_sys_ns, (uint64_t)ru.ru_stime.tv_sec * 1000000000ull + (uint64_t)ru.ru_stime.tv_usec * 1000ull);
        g7perf_set(s, G7PF_proc_majflt, (uint64_t)ru.ru_majflt);
    }
    if (hv_lk_on()) {
        HvLkSnap k[HV_LK_NALL];
        hv_lk_snapshot(k);
        _Static_assert(HV_LK_NALL == 11, "g7perf lock field table assumes 11 lock classes (core/hv_lockstat.h)");
        static const int first[HV_LK_NALL] = {
            G7PF_lk_other_n, G7PF_lk_gpu_doorbell_n, G7PF_lk_tick_n, G7PF_lk_pump_copy_n, G7PF_lk_virtio_n, G7PF_lk_xhci_n, G7PF_lk_mmio_n,
            G7PF_lk_tick_gpu_poll_n, G7PF_lk_tick_virtio_n, G7PF_lk_tick_xhci_n, G7PF_lk_tick_other_n };
        for (int i = 0; i < HV_LK_NALL; i++) {   /* the six fields of a class are consecutive: n, hold_ns, wait_ns, contended, hold_max_ns, wait_max_ns */
            int f = first[i];
            g7perf_set(s, f + 0, k[i].n); g7perf_set(s, f + 1, k[i].hold_ns); g7perf_set(s, f + 2, k[i].wait_ns);
            g7perf_set(s, f + 3, k[i].contended); g7perf_set(s, f + 4, k[i].hold_max_ns); g7perf_set(s, f + 5, k[i].wait_max_ns);
        }
    }
    /* GPU drain ledger, write-back (g7-gpu-hold, LAGFX_WB_DIRTY), pipeline and framebuffer counters: libapplegfx-vulkan's lock-free snapshot (one relaxed load per field, no lagfx_mu, never waits for a
       drain). hv_pvg_lite_lagfx_perf is -1 (fields stay empty / null) in a build without lagfx, with a library that lacks lagfx_device_perf_snapshot, or without a library device. After the VM stop the device
       is gone: the reading captured at its teardown is returned (is_final), so the row at stop still has the last values. */
    {
        HvVmapple *gb = hv_vm_board();
        HvPvgLagfxPerf lp;
        if (gb && gb->pvg && hv_pvg_lite_lagfx_perf(gb->pvg, &lp) >= 0) g7perf_set_lagfx(s, &lp);
    }
    {
        HvDiskStats dr, da;
        hv_vm_disk_stats(&dr, &da);
        HvVmapple *bd = hv_vm_board();
        HvVirtioBlk *rb = bd ? bd->root_blk : NULL, *ab = bd ? bd->aux_blk : NULL;
        G7PERF_BLK(s, disk_root, rb, dr);
        G7PERF_BLK(s, disk_aux, ab, da);
        if (bd && bd->pvg) {
            uint64_t staged = 0, inlock = 0;
            hv_pvg_lite_live_paths(bd->pvg, &staged, &inlock);
            g7perf_set(s, G7PF_frame_copy_staged, staged); g7perf_set(s, G7PF_frame_copy_inlock, inlock);
            g7perf_set(s, G7PF_frame_copy_narrow, hv_pvg_lite_live_narrow_count(bd->pvg));
        }
    }
    if (hv_net_counters_live()) {   /* the guest-network build with the network attached; the default build links stubs where this is 0 and the four fields stay null */
        g7perf_set(s, G7PF_net_tx_frames, __atomic_load_n(&hv_net_tx_frames, __ATOMIC_RELAXED)); g7perf_set(s, G7PF_net_rx_frames, __atomic_load_n(&hv_net_rx_frames, __ATOMIC_RELAXED));
        g7perf_set(s, G7PF_net_tx_bytes, __atomic_load_n(&hv_net_tx_bytes, __ATOMIC_RELAXED)); g7perf_set(s, G7PF_net_rx_bytes, __atomic_load_n(&hv_net_rx_bytes, __ATOMIC_RELAXED));
    }
    if (m) {
        g7perf_kb(s, G7PF_mem_rss_kb, m->rss_kb); g7perf_kb(s, G7PF_mem_swap_kb, m->swap_kb);
        g7perf_kb(s, G7PF_mem_peak_rss_kb, m->peak_kb); g7perf_kb(s, G7PF_sys_mem_available_kb, m->avail_kb);
    }
    if (rs) {
        g7perf_set(s, G7PF_frames_published, rs->frames_published); g7perf_set(s, G7PF_frames_from_pvg, rs->frames_from_pvg);
        g7perf_set(s, G7PF_frames_from_pvg_surface, rs->frames_from_pvg_surface);
    }
    g7perf_derive(s);
}

/* g7_wb_audit.json next to g7_perf.csv: only when LAGFX_WB_AUDIT=1 was asked for (the library keeps its cheap counters always; the hashing is what the variable turns on). Written whole through
   the same atomic temp-file path as g7_perf_summary.json at every perf interval and at stop, from the library's lock-free summary: no dev_mu, no lagfx_mu, one small buffer on the runner's own thread. Nothing here when the option is
   off, with a library that lacks lagfx_device_wb_audit_json, or without a device (the file is then simply not made, never an empty or invented one). Returns 1 written, 0 not applicable, -1 write error. */
static inline int g7perf_wb_audit_write(const G7Perf *p) {
    const char *e = getenv("LAGFX_WB_AUDIT");
    if (!p || !p->on || !e || strcmp(e, "1") != 0) return 0;
    HvVmapple *gb = hv_vm_board();
    if (!gb || !gb->pvg) return 0;
    static char buf[12288];
    size_t n = hv_pvg_lite_lagfx_wb_audit_json(gb->pvg, buf, sizeof buf);
    if (n == 0 || n >= sizeof buf) return 0;
    char path[sizeof p->json + 32]; snprintf(path, sizeof path, "%s", p->json);
    char *sl = strrchr(path, '/'); if (!sl) return 0;
    snprintf(sl + 1, sizeof path - (size_t)(sl + 1 - path), "g7_wb_audit.json");
    return g7perf_write_atomic(path, buf, n) == 0 ? 1 : -1;
}
#endif
