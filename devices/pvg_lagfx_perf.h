#ifndef HENGEVM_PVG_LAGFX_PERF_H
#define HENGEVM_PVG_LAGFX_PERF_H
/* Plain-integer copy of libapplegfx-vulkan's performance snapshot (lagfx_device_perf_snapshot), in Henge's own types so host/g7_perf.h can map it without the library's headers.
   Every group is valid only when its have_* flag is 1; a group that is 0 is "not available" (never 0-guessed). All counters are cumulative since the library device was created
   (the hold ledger: since the process loaded the library; one device per process, so the two start together). */
#include <stdint.h>

typedef struct HvPvgLagfxPerf {
    int is_final;                 /* 1: the device was already destroyed at stop; these are the values captured just before (the last reading), not a live one */
    uint32_t lib_version;         /* LAGFX_PERF_SNAPSHOT_VERSION of the library */
    int have_hold;                /* drain / phase / sub-phase / pipeline counters */
    int have_wb;                  /* wb_count / bytes actual / bytes full-equivalent (ARM64 protocol device) */
    int have_wb_mode;
    int have_wb_rows;             /* mode 1 or 2 */
    int have_wb_predicted;        /* mode 2: wb_bytes_predicted and rows_target are a MODEL output */
    int have_fb;                  /* the legacy render-pass framebuffer cache exists */
    uint64_t drain_n, drain_ns, exec_end_ns, submit_n, submit_ns, fence_wait_ns, finish_ns, f_wb_ns, f_hook_ns, f_free_ns, resolve_ns, pipe_build_ns, pipe_fail_ns;
    uint64_t sub_ns[8];           /* decode sync record desc fb gmem log exec_end (exclusive); "other" = drain_ns - sum, derived by the reader */
    uint64_t pipe_create_n, pipe_fail_n;
    uint64_t wb_count, wb_actual_bytes, wb_full_equiv_bytes, wb_ns, wb_dirty_mode, wb_rows_full_equiv, wb_rows_target, wb_predicted_bytes;
    uint64_t fb_created, fb_reuse_hits, fb_full;
} HvPvgLagfxPerf;

#endif
