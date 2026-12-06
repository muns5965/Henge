#ifndef HENGEVM_G7_PERF_RUNNER_H
#define HENGEVM_G7_PERF_RUNNER_H
/* The reading side of host/g7_perf.h for host/ui_runner_vm_clone.c: copies the counters the engine, the devices and the OS already keep into a G7PerfSample. READ-ONLY: it takes no lock, starts no
   thread, makes no system call except one getrusage(), and changes nothing the machine does. A reading that is not available is simply not set (CSV empty / JSON null).
   Included by the runner only (it needs the machine and board types); the file writing and formatting live in host/g7_perf.h. */
#include <sys/resource.h>

#include "g7_perf.h"
#include "g7_mem.h"
#include "hv_lockstat.h"
#include "pvg_lite.h"
#include "runner_vm_core.h"
#include "vm.h"

extern uint64_t hv_net_tx_frames, hv_net_rx_frames;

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
    if (mc) {   /* HvStats are plain counters bumped by the vCPU threads without a lock: a read may be a little behind and a concurrent increment may even be lost; they are counters, not exact totals */
        const HvStats *st = &mc->stats;
        g7perf_set(s, G7PF_vcpu_blocks_dispatched, st->blocks);
        g7perf_set(s, G7PF_vcpu_wfi_count, st->wfi);
        g7perf_set(s, G7PF_vcpu_wfi_ns, g7perf_ticks_ns(st->wfi_ticks));
        g7perf_set(s, G7PF_vcpu_devlock_waits, st->dev_waits);
        g7perf_set(s, G7PF_vcpu_devlock_wait_ns, g7perf_ticks_ns(st->dev_wait_ticks));
        g7perf_set(s, G7PF_vcpu_tlbi_sync_count, st->syncs);
        g7perf_set(s, G7PF_vcpu_tlbi_sync_ns, g7perf_ticks_ns(st->sync_ticks));
        g7perf_set(s, G7PF_vcpu_translate_ns, g7perf_ticks_ns(st->translate_ticks));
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
    g7perf_set(s, G7PF_net_tx_frames, hv_net_tx_frames); g7perf_set(s, G7PF_net_rx_frames, hv_net_rx_frames);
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
#endif
