#ifndef HENGEVM_G7_PERF_H
#define HENGEVM_G7_PERF_H
/* Independent performance statistics of one clone-boot run, written to files that do NOT depend on the app log (which is capped at 2+6 MiB):
     <dir>/g7_perf.csv           one row per 10 s interval (appended; a fixed header), plus a final row at stop
     <dir>/g7_perf_summary.json  the newest sample as JSON, rewritten whole through <name>.tmp + rename() every interval AND at stop, so a run that is killed keeps the last complete one
   The directory comes from the runner option --perf-dir (default OFF: without it nothing here runs). Header-only so tests/test_g7_perf.c compiles the SAME code; the runner side that reads the
   engine / device counters is host/g7_perf_runner.h.

   What a value means (every field has exactly one kind, also printed in the JSON):
     counter    a count of events / bytes taken from a counter the engine or a device already keeps (relaxed atomics or plain counters), cumulative since the runner started
     measured   read from a clock or from the OS (time in ns, /proc/self/status, getrusage), cumulative or an instantaneous gauge
     predicted  the output of a model, NOT an observation (the WB_DIRTY mode-2 saving: what mode 1 WOULD save while mode 2 still copies everything)
   Nothing is estimated. A value that is not available in this build / this run is EMPTY in the CSV and null in the JSON (with a reason in the JSON), never 0 and never a guess.
   Cumulative fields (cum=1) also get an interval column name_d = this read - the previous read; it is empty when either read is missing, for the first row, or when the counter went backwards
   (the lock statistics move a count between classes under a reclass, so a read can briefly see one lower).
   GPU library fields (gpu_*, wb_*): read from libapplegfx-vulkan's lock-free snapshot (lagfx_device_perf_snapshot), cumulative since the library device was created; there is no reset, so an interval
   column is the work of that 10 s window. The row at stop carries the reading captured when the device was torn down (the library is stopped before the final row; one reading, the last one).
   A build without lagfx, a library without the symbol, or no device leaves them empty/null. wb_predicted_bytes / wb_rows_target_predicted / wb_saving_predicted_ppm exist only in LAGFX_WB_DIRTY=2
   and are predictions; the actual saving is wb_saving_actual_ppm (0 in mode 2: the copies stay full).
   Cost: this file is touched once per 10 s on the runner's main thread (one write() of the CSV row, one small file + rename for the JSON, no fsync, no allocation after open). Nothing in it is
   on a hot path; the hot-path side is the relaxed atomic adds that already exist (and the few added in devices/virtio_blk.c). It never touches the guest disks, their flushes or the COW ordering. */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "../devices/pvg_lagfx_perf.h"   /* plain integers only: the GPU library snapshot in Henge types (no library header needed) */

#define G7PERF_SCHEMA 2   /* 2: appended gpu_submit_n .. gpu_fb_full (22 columns) and then the vcpu0..3_* fields (32 columns): 191 fields in all (the first 137 fields and their order are schema 1; tests/test_g7_perf.c pins both headers) */
#define G7PERF_KIND_C 'c'
#define G7PERF_KIND_M 'm'
#define G7PERF_KIND_P 'p'

#define G7PF_WHY_GPU "the GPU library snapshot is not available: this build has no lagfx, or libapplegfx-vulkan lacks lagfx_device_perf_snapshot, or no device is up"
#define G7PF_WHY_WB "the write-back counters come from the GPU library snapshot (ARM64 device; none in a build without lagfx or with an older library)"
/* X(id, kind(C/M/P), cum(0/1), unit, reason-when-null) */
#define G7PERF_LK(X, c) \
    X(lk_##c##_n, C, 1, count, "device-lock statistics are off (HV_LOCK_STATS=0)") \
    X(lk_##c##_hold_ns, M, 1, ns, "device-lock statistics are off (HV_LOCK_STATS=0)") \
    X(lk_##c##_wait_ns, M, 1, ns, "device-lock statistics are off (HV_LOCK_STATS=0)") \
    X(lk_##c##_contended, C, 1, count, "device-lock statistics are off (HV_LOCK_STATS=0)") \
    X(lk_##c##_hold_max_ns, M, 0, ns, "device-lock statistics are off (HV_LOCK_STATS=0)") \
    X(lk_##c##_wait_max_ns, M, 0, ns, "device-lock statistics are off (HV_LOCK_STATS=0)")
/* Per vCPU (index 0..G7PERF_MAXCPU-1, the runner accepts 1..4). All empty/null for a vCPU that does not exist in this run. Written only by the vCPU's own thread (exact), except run_cpu_ns which is the OS's
   CPU time of that thread. wait/sleep time is NOT part of run_cpu_ns: run_cpu_ns + wfi_ns + devlock_wait_ns + tlbi_sync_ns are separate slices of a thread's life that need not add up to wall time
   (the rest is the big-lock queue, page faults, preemption and so on; none of that is measured per vCPU). */
#define G7PERF_VCPU(X, n) \
    X(vcpu##n##_run_cpu_ns, M, 1, ns, "vCPU " #n " does not exist, or its thread id is unknown (not Linux / not started) or /proc/self/task/<tid>/{schedstat,stat} is not readable") \
    X(vcpu##n##_blocks, C, 1, count, "vCPU " #n " does not exist in this run") \
    X(vcpu##n##_wfi_count, C, 1, count, "vCPU " #n " does not exist in this run") \
    X(vcpu##n##_wfi_ns, M, 1, ns, "vCPU " #n " does not exist in this run") \
    X(vcpu##n##_devlock_waits, C, 1, count, "vCPU " #n " does not exist in this run") \
    X(vcpu##n##_devlock_wait_ns, M, 1, ns, "vCPU " #n " does not exist in this run") \
    X(vcpu##n##_tlbi_sync_count, C, 1, count, "vCPU " #n " does not exist in this run") \
    X(vcpu##n##_tlbi_sync_ns, M, 1, ns, "vCPU " #n " does not exist in this run")
#define G7PERF_MAXCPU 4
#define G7PERF_DISK(X, d) \
    X(d##_guest_requests, C, 1, count, "this disk has no virtio-blk device") \
    X(d##_guest_segments, C, 1, count, "this disk has no virtio-blk device") \
    X(d##_host_syscalls, C, 1, count, "no disk") \
    X(d##_disk_write_calls, C, 1, count, "no disk") \
    X(d##_guest_read_bytes, C, 1, bytes, "this disk has no virtio-blk device") \
    X(d##_guest_write_bytes, C, 1, bytes, "this disk has no virtio-blk device") \
    X(d##_host_write_bytes, C, 1, bytes, "no disk") \
    X(d##_flush_calls, C, 1, count, "no disk") \
    X(d##_io_ns, M, 1, ns, "this disk has no virtio-blk device") \
    X(d##_service_ns, M, 1, ns, "this disk has no virtio-blk device") \
    X(d##_service_max_ns, M, 0, ns, "this disk has no virtio-blk device") \
    X(d##_latency_ns, M, 1, ns, "this disk has no virtio-blk device") \
    X(d##_latency_max_ns, M, 0, ns, "this disk has no virtio-blk device") \
    X(d##_completed, C, 1, count, "this disk has no virtio-blk device")

#define G7PERF_FIELDS(X) \
    X(vcpu_blocks_dispatched, C, 1, count, "no machine") \
    X(vcpu_wfi_count, C, 1, count, "no machine") \
    X(vcpu_wfi_ns, M, 1, ns, "no machine") \
    X(vcpu_devlock_waits, C, 1, count, "no machine") \
    X(vcpu_devlock_wait_ns, M, 1, ns, "no machine") \
    X(vcpu_tlbi_sync_count, C, 1, count, "no machine") \
    X(vcpu_tlbi_sync_ns, M, 1, ns, "no machine") \
    X(vcpu_translate_ns, M, 1, ns, "no machine") \
    X(vcpu_run_ns, M, 1, ns, "the vCPU threads' CPU time is not readable (see vcpuN_run_cpu_ns); it is the SUM of the vCPUs' own CPU time, set only when every vCPU of the run could be read") \
    X(proc_cpu_user_ns, M, 1, ns, "getrusage failed") \
    X(proc_cpu_sys_ns, M, 1, ns, "getrusage failed") \
    X(proc_majflt, C, 1, count, "getrusage failed") \
    G7PERF_LK(X, other) G7PERF_LK(X, gpu_doorbell) G7PERF_LK(X, tick) G7PERF_LK(X, pump_copy) G7PERF_LK(X, virtio) G7PERF_LK(X, xhci) G7PERF_LK(X, mmio) \
    G7PERF_LK(X, tick_gpu_poll) G7PERF_LK(X, tick_virtio) G7PERF_LK(X, tick_xhci) G7PERF_LK(X, tick_other) \
    X(gpu_drain_n, C, 1, count, G7PF_WHY_GPU) \
    X(gpu_drain_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_fence_wait_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_submit_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_wait_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_finish_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_wb_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_hook_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_free_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(wb_dirty_mode, M, 0, mode, G7PF_WHY_WB) \
    X(wb_count, C, 1, count, G7PF_WHY_WB) \
    X(wb_actual_bytes, C, 1, bytes, G7PF_WHY_WB) \
    X(wb_full_equiv_bytes, C, 1, bytes, G7PF_WHY_WB) \
    X(wb_ns, M, 1, ns, G7PF_WHY_WB) \
    X(wb_predicted_bytes, P, 1, bytes, "only LAGFX_WB_DIRTY=2 predicts (a model output, not an observation); " G7PF_WHY_WB) \
    X(wb_saving_actual_ppm, M, 0, ppm, "needs wb_actual_bytes and wb_full_equiv_bytes (saving = 1 - actual/full_equiv, in parts per million)") \
    X(wb_saving_predicted_ppm, P, 0, ppm, "only LAGFX_WB_DIRTY=2 predicts (PREDICTED, not an actual saving); needs wb_predicted_bytes and wb_full_equiv_bytes") \
    G7PERF_DISK(X, disk_root) G7PERF_DISK(X, disk_aux) \
    X(net_tx_frames, C, 1, count, "this runner build has no guest network (no libslirp), or the guest network was not attached") \
    X(net_rx_frames, C, 1, count, "this runner build has no guest network (no libslirp), or the guest network was not attached") \
    X(net_tx_bytes, C, 1, bytes, "this runner build has no guest network (no libslirp), or the guest network was not attached") \
    X(net_rx_bytes, C, 1, bytes, "this runner build has no guest network (no libslirp), or the guest network was not attached") \
    X(mem_rss_kb, M, 0, kb, "/proc/self/status VmRSS not readable") \
    X(mem_swap_kb, M, 0, kb, "/proc/self/status VmSwap not readable") \
    X(mem_peak_rss_kb, M, 0, kb, "/proc/self/status VmHWM not readable") \
    X(sys_mem_available_kb, M, 0, kb, "/proc/meminfo MemAvailable not readable (system-wide, not this process)") \
    X(frames_published, C, 1, count, "no runner") \
    X(frames_from_pvg, C, 1, count, "no runner") \
    X(frames_from_pvg_surface, C, 1, count, "no runner") \
    X(frame_copy_staged, C, 1, count, "this build has no pvg_lite display device (frame copies are done by the GPU library)") \
    X(frame_copy_inlock, C, 1, count, "this build has no pvg_lite display device (frame copies are done by the GPU library)") \
    X(frame_copy_narrow, C, 1, count, "this build has no pvg_lite display device (frame copies are done by the GPU library)") \
    X(gpu_submit_n, C, 1, count, G7PF_WHY_GPU) \
    X(gpu_phase_exec_end_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_resolve_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_pipe_build_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_phase_pipe_fail_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_pipe_create_n, C, 1, count, G7PF_WHY_GPU) \
    X(gpu_pipe_fail_n, C, 1, count, G7PF_WHY_GPU) \
    X(gpu_sub_decode_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_sub_sync_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_sub_record_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_sub_desc_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_sub_fb_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_sub_gmem_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_sub_log_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_sub_exec_end_ns, M, 1, ns, G7PF_WHY_GPU) \
    X(gpu_sub_other_ns, M, 1, ns, "derived: gpu_drain_ns - the eight gpu_sub_*_ns; empty when an input is missing or the sum exceeds the drain total (a drain was running between two reads)") \
    X(gpu_fb_created, C, 1, count, "no legacy render-pass framebuffer cache on this device (dynamic rendering has no framebuffers), or " G7PF_WHY_GPU) \
    X(gpu_fb_reuse_hits, C, 1, count, "no legacy render-pass framebuffer cache on this device (a reuse and a cache hit are the same event), or " G7PF_WHY_GPU) \
    X(gpu_fb_full, C, 1, count, "no legacy render-pass framebuffer cache on this device, or " G7PF_WHY_GPU) \
    X(wb_rows_full_equiv, C, 1, count, "rows are counted only with LAGFX_WB_DIRTY=1 or 2; " G7PF_WHY_WB) \
    X(wb_rows_target_actual, C, 1, count, "rows the dirty tracking selected and the copy really moved: LAGFX_WB_DIRTY=1 only; " G7PF_WHY_WB) \
    X(wb_rows_target_predicted, P, 1, count, "rows mode 1 WOULD copy: LAGFX_WB_DIRTY=2 only, a model output (the copies stay full); " G7PF_WHY_WB) \
    G7PERF_VCPU(X, 0) G7PERF_VCPU(X, 1) G7PERF_VCPU(X, 2) G7PERF_VCPU(X, 3)

enum {
#define X(id, k, cum, unit, why) G7PF_##id,
    G7PERF_FIELDS(X)
#undef X
    G7PF_N
};

typedef struct { const char *name; char kind; int cum; const char *unit; const char *why; } G7PerfDef;
static const G7PerfDef g7perf_def[G7PF_N] = {
#define X(id, k, cum, unit, why) { #id, G7PERF_KIND_##k, cum, #unit, why },
    G7PERF_FIELDS(X)
#undef X
};

/* One reading of every field. has[i] == 0 means "not available" (CSV empty, JSON null). */
typedef struct { uint8_t has[G7PF_N]; uint64_t v[G7PF_N]; } G7PerfSample;

static inline void g7perf_clear(G7PerfSample *s) { memset(s, 0, sizeof *s); }
static inline void g7perf_set(G7PerfSample *s, int id, uint64_t v) { s->has[id] = 1; s->v[id] = v; }
static inline const char *g7perf_kind_name(char k) { return k == 'c' ? "counter" : k == 'm' ? "measured" : "predicted"; }

/* Derived fields (integer arithmetic only): saving = 1 - actual/full_equiv, in ppm. The ACTUAL saving is computed from the bytes really copied; the PREDICTED one only in mode 2, from the
   bytes mode 1 would copy. Neither is computed when an input is missing or inconsistent (actual > full). */
static inline void g7perf_derive(G7PerfSample *s) {
    s->has[G7PF_wb_saving_actual_ppm] = s->has[G7PF_wb_saving_predicted_ppm] = 0;
    if (!s->has[G7PF_wb_full_equiv_bytes] || s->v[G7PF_wb_full_equiv_bytes] == 0) return;
    uint64_t full = s->v[G7PF_wb_full_equiv_bytes];
    if (s->has[G7PF_wb_actual_bytes] && s->v[G7PF_wb_actual_bytes] <= full)
        g7perf_set(s, G7PF_wb_saving_actual_ppm, (uint64_t)(((unsigned __int128)(full - s->v[G7PF_wb_actual_bytes]) * 1000000u) / full));
    if (s->has[G7PF_wb_dirty_mode] && s->v[G7PF_wb_dirty_mode] == 2 && s->has[G7PF_wb_predicted_bytes] && s->v[G7PF_wb_predicted_bytes] <= full)
        g7perf_set(s, G7PF_wb_saving_predicted_ppm, (uint64_t)(((unsigned __int128)(full - s->v[G7PF_wb_predicted_bytes]) * 1000000u) / full));
}

/* gpu_sub_other_ns = gpu_drain_ns - the eight exclusive sub-phases. The drain total is added when a drain ENDS while the sub-phases accrue during it, so a read that lands inside a drain can see
   sum > drain: that read gets NO value (empty), never a clamped one. */
static inline void g7perf_derive_gpu(G7PerfSample *s) {
    s->has[G7PF_gpu_sub_other_ns] = 0;
    if (!s->has[G7PF_gpu_drain_ns]) return;
    uint64_t sum = 0;
    for (int i = G7PF_gpu_sub_decode_ns; i <= G7PF_gpu_sub_exec_end_ns; i++) { if (!s->has[i]) return; sum += s->v[i]; }
    if (sum > s->v[G7PF_gpu_drain_ns]) return;
    g7perf_set(s, G7PF_gpu_sub_other_ns, s->v[G7PF_gpu_drain_ns] - sum);
}

/* Maps the GPU library snapshot into the sample: a group the library did not flag valid stays unset (empty / null). Counters are cumulative since the library device was created; the row at stop
   carries the last reading (is_final: captured when the device was torn down, which happens before the final row). gpu_fence_wait_ns and gpu_phase_wait_ns are the same measurement (x_wait). */
static inline void g7perf_set_lagfx(G7PerfSample *s, const HvPvgLagfxPerf *l) {
    if (!l) return;
    if (l->have_hold) {
        g7perf_set(s, G7PF_gpu_drain_n, l->drain_n); g7perf_set(s, G7PF_gpu_drain_ns, l->drain_ns);
        g7perf_set(s, G7PF_gpu_fence_wait_ns, l->fence_wait_ns); g7perf_set(s, G7PF_gpu_phase_wait_ns, l->fence_wait_ns);
        g7perf_set(s, G7PF_gpu_phase_submit_ns, l->submit_ns); g7perf_set(s, G7PF_gpu_submit_n, l->submit_n);
        g7perf_set(s, G7PF_gpu_phase_finish_ns, l->finish_ns); g7perf_set(s, G7PF_gpu_phase_wb_ns, l->f_wb_ns);
        g7perf_set(s, G7PF_gpu_phase_hook_ns, l->f_hook_ns); g7perf_set(s, G7PF_gpu_phase_free_ns, l->f_free_ns);
        g7perf_set(s, G7PF_gpu_phase_exec_end_ns, l->exec_end_ns); g7perf_set(s, G7PF_gpu_phase_resolve_ns, l->resolve_ns);
        g7perf_set(s, G7PF_gpu_phase_pipe_build_ns, l->pipe_build_ns); g7perf_set(s, G7PF_gpu_phase_pipe_fail_ns, l->pipe_fail_ns);
        g7perf_set(s, G7PF_gpu_pipe_create_n, l->pipe_create_n); g7perf_set(s, G7PF_gpu_pipe_fail_n, l->pipe_fail_n);
        for (int i = 0; i < 8; i++) g7perf_set(s, G7PF_gpu_sub_decode_ns + i, l->sub_ns[i]);   /* decode sync record desc fb gmem log exec_end: consecutive ids */
    }
    if (l->have_wb) {
        g7perf_set(s, G7PF_wb_count, l->wb_count); g7perf_set(s, G7PF_wb_actual_bytes, l->wb_actual_bytes);
        g7perf_set(s, G7PF_wb_full_equiv_bytes, l->wb_full_equiv_bytes); g7perf_set(s, G7PF_wb_ns, l->wb_ns);
    }
    if (l->have_wb_mode) g7perf_set(s, G7PF_wb_dirty_mode, l->wb_dirty_mode);
    if (l->have_wb_rows) {
        g7perf_set(s, G7PF_wb_rows_full_equiv, l->wb_rows_full_equiv);
        if (l->have_wb_mode && l->wb_dirty_mode == 1) g7perf_set(s, G7PF_wb_rows_target_actual, l->wb_rows_target);
        if (l->have_wb_mode && l->wb_dirty_mode == 2 && l->have_wb_predicted) g7perf_set(s, G7PF_wb_rows_target_predicted, l->wb_rows_target);
    }
    if (l->have_wb_predicted && l->have_wb_mode && l->wb_dirty_mode == 2) g7perf_set(s, G7PF_wb_predicted_bytes, l->wb_predicted_bytes);
    if (l->have_fb) { g7perf_set(s, G7PF_gpu_fb_created, l->fb_created); g7perf_set(s, G7PF_gpu_fb_reuse_hits, l->fb_reuse_hits); g7perf_set(s, G7PF_gpu_fb_full, l->fb_full); }
    g7perf_derive_gpu(s);
    g7perf_derive(s);
}

/* ---- one thread's CPU time from /proc ---- */
/* CPU ns of thread <tid> of this process: the first field of /proc/self/task/<tid>/schedstat (ns on a CPU; needs CONFIG_SCHED_INFO, absent on some kernels), else utime+stime of
   /proc/self/task/<tid>/stat in clock ticks (sysconf(_SC_CLK_TCK), usually 10 ms resolution) converted to ns. `root` is "/proc/self/task" (a test passes a fake tree). Returns 1 and *ns, or 0
   with nothing set (tid <= 0, file missing / unparsable: the thread ended, or not Linux). One open+read+close each, on the caller's thread, once per interval. */
static inline int g7perf_thread_cpu_ns(const char *root, int tid, uint64_t *ns) {
    char path[300], buf[1024];
    if (tid <= 0) return 0;
    for (int pass = 0; pass < 2; pass++) {
        if (snprintf(path, sizeof path, "%s/%d/%s", root, tid, pass ? "stat" : "schedstat") >= (int)sizeof path) return 0;
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        ssize_t n = read(fd, buf, sizeof buf - 1);
        close(fd);
        if (n <= 0) continue;
        buf[n] = 0;
        if (!pass) {
            char *e; unsigned long long v = strtoull(buf, &e, 10);
            if (e != buf && (*e == ' ' || *e == '\n')) { *ns = v; return 1; }
        } else {
            char *rp = strrchr(buf, ')');   /* the comm field may hold spaces and ')' : fields restart after the LAST ')' */
            if (!rp) continue;
            unsigned long long ut, st; char st_c;
            /* state ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime stime */
            if (sscanf(rp + 1, " %c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &st_c, &ut, &st) != 3) continue;
            long hz = sysconf(_SC_CLK_TCK);
            if (hz <= 0) continue;
            *ns = (uint64_t)(((unsigned __int128)(ut + st) * 1000000000u) / (uint64_t)hz);
            return 1;
        }
    }
    return 0;
}

/* ---- text output ---- */
#define G7PERF_LEAD_COLS "schema,seq,final,elapsed_ms,interval_ms"

static inline int g7perf_append(char *buf, size_t cap, size_t *o, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static inline int g7perf_append(char *buf, size_t cap, size_t *o, const char *fmt, ...) {
    if (*o >= cap) return -1;
    va_list ap; va_start(ap, fmt);
    int w = vsnprintf(buf + *o, cap - *o, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= cap - *o) { *o = cap; return -1; }   /* cut: the caller must not write this text */
    *o += (size_t)w;
    return 0;
}

/* The header line (with '\n'); returns its length, 0 when it does not fit. */
static inline size_t g7perf_csv_header(char *buf, size_t cap) {
    size_t o = 0;
    g7perf_append(buf, cap, &o, "%s", G7PERF_LEAD_COLS);
    for (int i = 0; i < G7PF_N; i++) {
        g7perf_append(buf, cap, &o, ",%s", g7perf_def[i].name);
        if (g7perf_def[i].cum) g7perf_append(buf, cap, &o, ",%s_d", g7perf_def[i].name);
    }
    g7perf_append(buf, cap, &o, "\n");
    return o >= cap ? 0 : o;
}
/* Interval difference of a cumulative field; 0 when it cannot be given. */
static inline int g7perf_delta(const G7PerfSample *cur, const G7PerfSample *prev, int i, uint64_t *d) {
    if (!prev || !g7perf_def[i].cum || !cur->has[i] || !prev->has[i] || cur->v[i] < prev->v[i]) return 0;
    *d = cur->v[i] - prev->v[i];
    return 1;
}
/* Number of cumulative fields that are present in both reads but went BACKWARDS. Within one runner process nothing resets a perf counter (a VM restart is a new process, a new first row with no
   previous sample), so a decrease here is a discontinuity, not a reset: its interval cell is already empty (g7perf_delta); the tick counts it and logs it, and the new read becomes the baseline. */
static inline int g7perf_discontinuities(const G7PerfSample *cur, const G7PerfSample *prev) {
    int n = 0; if (!cur || !prev) return 0;
    for (int i = 0; i < G7PF_N; i++) if (g7perf_def[i].cum && cur->has[i] && prev->has[i] && cur->v[i] < prev->v[i]) n++;
    return n;
}
static inline size_t g7perf_csv_row(char *buf, size_t cap, uint32_t seq, int final, uint64_t elapsed_ms, uint64_t interval_ms, const G7PerfSample *cur, const G7PerfSample *prev) {
    size_t o = 0;
    g7perf_append(buf, cap, &o, "%d,%u,%d,%llu,%llu", G7PERF_SCHEMA, (unsigned)seq, final ? 1 : 0, (unsigned long long)elapsed_ms, (unsigned long long)interval_ms);
    for (int i = 0; i < G7PF_N; i++) {
        if (cur->has[i]) g7perf_append(buf, cap, &o, ",%llu", (unsigned long long)cur->v[i]); else g7perf_append(buf, cap, &o, ",");
        if (g7perf_def[i].cum) { uint64_t d; if (g7perf_delta(cur, prev, i, &d)) g7perf_append(buf, cap, &o, ",%llu", (unsigned long long)d); else g7perf_append(buf, cap, &o, ","); }
    }
    g7perf_append(buf, cap, &o, "\n");
    return o >= cap ? 0 : o;
}
/* JSON string body: only printable ASCII, '"' and '\\' escaped, everything else '?' (labels are short fixed words; this is not a general encoder). */
static inline void g7perf_json_str(char *buf, size_t cap, size_t *o, const char *s) {
    g7perf_append(buf, cap, o, "\"");
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') g7perf_append(buf, cap, o, "\\%c", c);
        else if (c < 0x20 || c > 0x7e) g7perf_append(buf, cap, o, "?");
        else g7perf_append(buf, cap, o, "%c", c);
    }
    g7perf_append(buf, cap, o, "\"");
}
typedef struct { uint32_t seq; int final; const char *stop_kind; uint64_t elapsed_ms, interval_ms, started_unix_ms, pid; uint32_t write_errors; } G7PerfMeta;
static inline size_t g7perf_json(char *buf, size_t cap, const G7PerfMeta *m, const G7PerfSample *cur, const G7PerfSample *prev) {
    size_t o = 0;
    g7perf_append(buf, cap, &o, "{\n \"schema\": \"g7_perf_summary/%d\",\n \"final\": %s,\n \"stop_kind\": ", G7PERF_SCHEMA, m->final ? "true" : "false");
    if (m->final && m->stop_kind) g7perf_json_str(buf, cap, &o, m->stop_kind); else g7perf_append(buf, cap, &o, "null");
    g7perf_append(buf, cap, &o, ",\n \"seq\": %u,\n \"elapsed_ms\": %llu,\n \"interval_ms\": %llu,\n \"started_unix_ms\": %llu,\n \"pid\": %llu,\n \"write_errors\": %u,\n",
                  (unsigned)m->seq, (unsigned long long)m->elapsed_ms, (unsigned long long)m->interval_ms, (unsigned long long)m->started_unix_ms, (unsigned long long)m->pid, (unsigned)m->write_errors);
    g7perf_append(buf, cap, &o, " \"legend\": \"counter = event/byte count since the runner started, taken from an existing counter; measured = read from a clock or the OS; predicted = model output, NOT an observed saving. "
                                "interval = this value minus the previous interval's value (null for the first sample, when a read is missing, or when the counter went backwards). A null value means not available: it is never 0 and never a guess.\",\n");
    g7perf_append(buf, cap, &o, " \"fields\": {\n");
    for (int i = 0; i < G7PF_N; i++) {
        const G7PerfDef *d = &g7perf_def[i];
        g7perf_append(buf, cap, &o, "  \"%s\": {\"kind\": \"%s\", \"unit\": \"%s\", \"value\": ", d->name, g7perf_kind_name(d->kind), d->unit);
        if (cur->has[i]) g7perf_append(buf, cap, &o, "%llu", (unsigned long long)cur->v[i]); else g7perf_append(buf, cap, &o, "null");
        if (d->cum) { uint64_t dl; if (g7perf_delta(cur, prev, i, &dl)) g7perf_append(buf, cap, &o, ", \"interval\": %llu", (unsigned long long)dl); else g7perf_append(buf, cap, &o, ", \"interval\": null"); }
        if (!cur->has[i]) { g7perf_append(buf, cap, &o, ", \"reason\": "); g7perf_json_str(buf, cap, &o, d->why); }
        g7perf_append(buf, cap, &o, "}%s\n", i + 1 < G7PF_N ? "," : "");
    }
    g7perf_append(buf, cap, &o, " }\n}\n");
    return o >= cap ? 0 : o;
}

/* ---- files ---- */
/* Whole file through <path>.tmp and rename(): a reader (or a killed run) sees either the previous complete file or the new complete one. No fsync: the data is in the kernel's cache as soon as
   write() returns, which survives the death of this process (only a power cut could lose it, and an interval of statistics is not worth stalling the runner's main loop on storage). 0 / -1. */
static inline int g7perf_write_atomic(const char *path, const char *data, size_t len) {
    char tmp[600];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) { errno = ENAMETOOLONG; return -1; }
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0) { if (errno == EINTR) continue; int e = errno; close(fd); errno = e; return -1; }
        off += (size_t)w;
    }
    if (close(fd) != 0) return -1;
    return rename(tmp, path);
}
static inline int g7perf_mkdirs(const char *dir) {
    char p[460];
    if (!dir || !*dir || strlen(dir) >= sizeof p) { errno = EINVAL; return -1; }
    strcpy(p, dir);
    for (char *q = p + 1; *q; q++) {
        if (*q != '/') continue;
        *q = 0;
        if (mkdir(p, 0700) != 0 && errno != EEXIST) return -1;
        *q = '/';
    }
    if (mkdir(p, 0700) != 0 && errno != EEXIST) return -1;
    return 0;
}

#define G7PERF_BUF 65536
typedef struct {
    int on, csv_fd;
    char csv[480], json[480];
    char *rowbuf, *jsonbuf;
    uint64_t t0_ms, last_ms, started_unix_ms;
    int have_prev;
    G7PerfSample prev;
    uint32_t seq, errors, discont;
} G7Perf;

/* Opens (creating the folder if needed) the CSV for appending and writes the header when the file is new or empty. An existing file whose first line is a different header is moved aside
   to g7_perf.<unix s>.old.csv (never deleted, never overwritten), and a new one is started. 0 on success; -1 with errno, and the object stays off. */
static inline int g7perf_open(G7Perf *p, const char *dir, uint64_t mono_ms, uint64_t unix_ms) {
    memset(p, 0, sizeof *p);
    p->csv_fd = -1;
    if (g7perf_mkdirs(dir) != 0) return -1;
    if (snprintf(p->csv, sizeof p->csv, "%s/g7_perf.csv", dir) >= (int)sizeof p->csv || snprintf(p->json, sizeof p->json, "%s/g7_perf_summary.json", dir) >= (int)sizeof p->json) { errno = ENAMETOOLONG; return -1; }
    p->rowbuf = malloc(G7PERF_BUF); p->jsonbuf = malloc(G7PERF_BUF);
    if (!p->rowbuf || !p->jsonbuf) { free(p->rowbuf); free(p->jsonbuf); p->rowbuf = p->jsonbuf = NULL; errno = ENOMEM; return -1; }
    char hdr[G7PERF_BUF / 2];
    size_t hl = g7perf_csv_header(hdr, sizeof hdr);
    if (!hl) { free(p->rowbuf); free(p->jsonbuf); p->rowbuf = p->jsonbuf = NULL; errno = EOVERFLOW; return -1; }
    int fd = open(p->csv, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {   /* an older file: same header = keep appending; anything else = move it aside */
        char *first = malloc(hl + 1); ssize_t n = first ? read(fd, first, hl) : -1;   /* the header ends in '\n', so hl equal bytes = the same first line */
        int same = n == (ssize_t)hl && memcmp(first, hdr, hl) == 0, empty = n == 0;
        free(first); close(fd);
        if (!same && !empty) {
            char old[560];
            if (snprintf(old, sizeof old, "%s/g7_perf.%llu.old.csv", dir, (unsigned long long)(unix_ms / 1000)) >= (int)sizeof old || rename(p->csv, old) != 0) { free(p->rowbuf); free(p->jsonbuf); p->rowbuf = p->jsonbuf = NULL; return -1; }
        }
    }
    p->csv_fd = open(p->csv, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (p->csv_fd < 0) { int e = errno; free(p->rowbuf); free(p->jsonbuf); p->rowbuf = p->jsonbuf = NULL; errno = e; return -1; }
    struct stat st;
    if (fstat(p->csv_fd, &st) == 0 && st.st_size == 0 && write(p->csv_fd, hdr, hl) != (ssize_t)hl) { int e = errno; close(p->csv_fd); p->csv_fd = -1; free(p->rowbuf); free(p->jsonbuf); p->rowbuf = p->jsonbuf = NULL; errno = e; return -1; }
    p->t0_ms = p->last_ms = mono_ms; p->started_unix_ms = unix_ms;
    p->on = 1;
    return 0;
}
/* One interval (or the final one: final=1, stop_kind = the runner's stop kind). Appends the CSV row with one write() and rewrites the JSON. 0 when both succeeded, else -1 (errors counted;
   the previous complete JSON stays in place). */
static inline int g7perf_tick(G7Perf *p, uint64_t mono_ms, const G7PerfSample *cur, int final, const char *stop_kind) {
    if (!p || !p->on) return -1;
    uint64_t elapsed = mono_ms >= p->t0_ms ? mono_ms - p->t0_ms : 0, interval = mono_ms >= p->last_ms ? mono_ms - p->last_ms : 0;
    int bad = 0;
    size_t rl = g7perf_csv_row(p->rowbuf, G7PERF_BUF, p->seq, final, elapsed, interval, cur, p->have_prev ? &p->prev : NULL);
    if (!rl || write(p->csv_fd, p->rowbuf, rl) != (ssize_t)rl) bad = 1;   /* one write to an O_APPEND file: a row is never interleaved; a killed run can leave at most a short last line, which readers must ignore */
    G7PerfMeta m = {p->seq, final, stop_kind, elapsed, interval, p->started_unix_ms, (uint64_t)getpid(), p->errors + (uint32_t)bad};
    size_t jl = g7perf_json(p->jsonbuf, G7PERF_BUF, &m, cur, p->have_prev ? &p->prev : NULL);
    if (!jl || g7perf_write_atomic(p->json, p->jsonbuf, jl) != 0) bad = 1;
    p->errors += (uint32_t)bad;
    if (p->have_prev) { int dn = g7perf_discontinuities(cur, &p->prev); if (dn) { p->discont += (uint32_t)dn; fprintf(stderr, "g7-perf: counter discontinuity in %d field(s) at seq %u (interval cells left empty, new baseline)\n", dn, (unsigned)p->seq); } }
    p->prev = *cur; p->have_prev = 1; p->last_ms = mono_ms; p->seq++;
    return bad ? -1 : 0;
}
static inline void g7perf_close(G7Perf *p) {
    if (!p) return;
    if (p->csv_fd >= 0) close(p->csv_fd);
    free(p->rowbuf); free(p->jsonbuf);
    memset(p, 0, sizeof *p); p->csv_fd = -1;
}
#endif
