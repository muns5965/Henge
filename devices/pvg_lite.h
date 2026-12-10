#ifndef HENGEVM_PVG_LITE_H
#define HENGEVM_PVG_LITE_H

#include <stddef.h>
#include <stdint.h>

#include "gicv3.h"
#include "../core/hv_wbguard.h"
#include "pvg_lagfx_perf.h"

/* HengeVM's own graphics device, for hosts without
   ParavirtualizedGraphics.framework (iOS). It speaks the protocol of Apple's
   guest driver (AppleParavirtGPU) so the driver starts and its commands
   complete; pvg_metal.m runs what they draw. */
typedef struct HvPvgLite HvPvgLite;

HvPvgLite *hv_pvg_lite_create(HvMachine *m, HvGic *gic, uint64_t gfx_pa, uint64_t iosfc_pa, int gfx_irq, int iosfc_irq);
/* Completes doorbells rung since the last call. Device lock held. */
void hv_pvg_lite_poll(HvPvgLite *p);
/* The newest frame, BGRA, width * 4 bytes per row, if drawing has produced one. Returns 0 if so. */
int hv_pvg_lite_frame(HvPvgLite *p, const uint8_t **pixels, uint32_t *width, uint32_t *height);

/* Diagnostic, default OFF: while on, every display_swap() whose surface is 'BGRA' and at least 320x200 gets a colour-bar picture with a per-swap
   counter written into its guest memory (see devices/pvg_lite.c). Set by the clone runner only when its marker file exists. Not thread-safe to flip
   while the machine runs: call before hv_vm_create. */
void hv_pvg_lite_set_test_pattern(int on);

/* Strict command-length check (default OFF = origin/main behaviour): when on, a ring command whose length is not a multiple of 4 is dropped like a too-short one. Process-wide; call before hv_vm_create. Set only by the Android clone runner. */
void hv_pvg_lite_set_strict_len4(int on);
int hv_pvg_lite_strict_len4(void);

/* Display-events experiment (VBL + display cause bit; see devices/pvg_lite.c). The clone runner scrubs every HV_* variable, so it passes its own request here (before
   hv_vm_create); without a call the device falls back to HV_PVG_DISPLAY_EVENTS. _applied returns what the device will actually use. */
void hv_pvg_lite_set_display_events(int on);
int hv_pvg_lite_display_events_applied(void);
/* VBL experiment switches (env LAGFX_VBL_EXP; unset/"0" = unchanged): 0 none, 1 tick_none, 2 bit3_once, 3 swap_no_or2. 4 bit3_on_enable (appended: a separate experiment, bit 3 once at the first tick with bit 3 enabled). hv_pvg_lite_vbl_exp_parse: -1 for an unrecognized name. set_vbl_exp(-1) = back to the environment. */
int hv_pvg_lite_vbl_exp_parse(const char *s);
void hv_pvg_lite_set_vbl_exp(int mode);
void hv_pvg_lite_vbl_exp_counters(const HvPvgLite *p, uint64_t bits[4], uint64_t *tick_suppressed, uint64_t *swap_or2_skipped);

/* Between the device and its Metal side (pvg_metal.m). */
typedef struct HvPvgMetal HvPvgMetal;
HvPvgMetal *hv_pvg_metal_create(HvPvgLite *lite);
void hv_pvg_metal_submit(HvPvgMetal *m, HvPvgLite *lite, uint32_t channel, uint32_t *command, uint32_t length);
int hv_pvg_metal_snapshot(HvPvgMetal *m, uint8_t *bgra, uint32_t width, uint32_t height);
int hv_pvg_lite_snapshot(HvPvgLite *p, uint8_t *bgra, uint32_t width, uint32_t height);
/* [diagnostic, default OFF: only the staged frame capture calls it] One read of the guest's last swapped surface together with the identity of THAT read: the swap number and mapping
   id the surface was decoded from, its fourcc, size, guest row pitch (bytes), page count and a hash of its page list (so two captures of the same mapping with a re-mapped page list
   differ), and the bytes before (raw, tight rows, w*bpp each; bpp 8 for 'RGhA' = RGBA16Float, 4 for 'BGRA') and after the conversion to BGRA8. Read-only, bounded like the live copy.
   *raw is a caller-owned malloc buffer (grown here, *raw_cap its size); bgra must hold w*h*4 (bgra_cap). 0 = filled, -1 = no surface / unsupported / unreadable, *need_out set when bgra_cap
   was too small. Does NOT touch the live-copy counters or the live scratch buffer. */
typedef struct HvPvgCapMeta {
    uint64_t swap_id, mapping_id, row_bytes, first_off, npages, page_hash;
    uint32_t fourcc, width, height, raw_bpp, page0, page_last;
} HvPvgCapMeta;
int hv_pvg_lite_capture(HvPvgLite *p, uint8_t **raw, size_t *raw_cap, uint8_t *bgra, size_t bgra_cap, HvPvgCapMeta *m, size_t *need_out);
int hv_pvg_metal_frame(HvPvgMetal *m, const uint8_t **pixels, uint32_t *width, uint32_t *height);
int hv_pvg_lite_task_read(HvPvgLite *p, uint32_t task, uint64_t offset, void *to, uint32_t length);
uint32_t hv_pvg_lite_task_page(HvPvgLite *p, uint32_t task, uint64_t offset);
uint8_t *hv_pvg_lite_page(HvPvgLite *p, uint32_t guest_page);
void *hv_pvg_lite_phys(HvPvgLite *p, uint64_t pa, uint64_t length);
uint64_t hv_pvg_lite_task_objects(HvPvgLite *p, uint32_t task);
/* The guest's GPU driver is an older one (macOS 14 seen): no object list command, compact surface descriptions. Set the first time a task has a root and no list. */
int hv_pvg_lite_old_driver(HvPvgLite *p);
/* Bytes of descriptor hv_pvg_lite_surface() returns a pointer to: 0x400, or 0x200 for the old driver. */
uint32_t hv_pvg_lite_surface_size(HvPvgLite *p);
/* macOS 14's compact surface description -> the macOS 15 layout the library decodes (0x400 bytes out). is_compact: +0x24 (plane count) != 0 and +0x10 (allocation) != 0. */
int hv_pvg_lite_desc_is_compact(const uint8_t *d);
void hv_pvg_lite_desc_from_compact(const uint8_t *in, uint8_t *out);
/* A surface's descriptor (1 KB), or NULL if the mapper has none for it. */
const uint8_t *hv_pvg_lite_surface(HvPvgLite *p, uint32_t mapping);
void hv_pvg_metal_unmap(HvPvgMetal *m, uint32_t mapping);
void hv_pvg_metal_cursor_moved(HvPvgMetal *m);
/* Frames go to this CAMetalLayer from now on, drawn by the GPU. Any thread. */
void hv_pvg_metal_set_layer(HvPvgMetal *m, void *layer);
uint64_t hv_pvg_metal_gpu_frames(HvPvgMetal *m);
/* The function table between the device and whatever draws (B1-b). The device speaks the guest's protocol; the backend is handed what was drawn-for and runs it.
   Ownership: `command` passed to submit is a malloc'd copy that belongs to the backend from the call on; it frees it (or hands it on) exactly once, on any thread.
   Order: submit is called in the order the device accepted the commands (barriers already honoured); the backend completes work in that order and reports each
   stamp with hv_pvg_lite_complete(). `create` and `submit` are required, everything else may be NULL (then: nothing happens / -1 / 0). `create` returning NULL is
   a failed backend, which is not the same as no backend: see hv_pvg_lite_backend_state. The default is Apple's: pvg_metal.m, or host/pvg_metal_stub.c where there is no Metal. */
typedef struct HvPvgBackend {
    const char *name;
    HvPvgMetal *(*create)(HvPvgLite *lite);
    void (*submit)(HvPvgMetal *m, HvPvgLite *lite, uint32_t channel, uint32_t *command, uint32_t length);
    int (*snapshot)(HvPvgMetal *m, uint8_t *bgra, uint32_t width, uint32_t height);
    int (*frame)(HvPvgMetal *m, const uint8_t **pixels, uint32_t *width, uint32_t *height);
    void (*unmap)(HvPvgMetal *m, uint32_t mapping);
    void (*cursor_moved)(HvPvgMetal *m);
    void (*set_layer)(HvPvgMetal *m, void *layer);
    uint64_t (*gpu_frames)(HvPvgMetal *m);
} HvPvgBackend;
enum { HV_PVG_BACKEND_NOT_TRIED = 0, HV_PVG_BACKEND_NONE = 1, HV_PVG_BACKEND_FAILED = 2, HV_PVG_BACKEND_OK = 3 };
const HvPvgBackend *hv_pvg_apple_backend(void);
/* Before the first channel command only (the backend is made lazily on it). Returns 0, or -1 for a table without create/submit or when it is too late. */
int hv_pvg_lite_set_backend(HvPvgLite *p, const HvPvgBackend *backend);
/* NOT_TRIED until the first channel command; NONE if HV_PVG_NO_METAL is set; FAILED if create returned NULL; OK otherwise. */
int hv_pvg_lite_backend_state(HvPvgLite *p);
void hv_pvg_lite_task_pages(HvPvgLite *p, uint32_t task, uint64_t first, uint64_t n, uint32_t *out);
void hv_pvg_lite_set_layer(HvPvgLite *p, void *layer);
uint64_t hv_pvg_lite_gpu_frames(HvPvgLite *p);
void hv_pvg_lite_barrier_stats(HvPvgLite *p, uint64_t out[4]);
/* Diagnostic only: one line of per-channel ring pointers and doorbell counts (see devices/pvg_lite.c). Returns its length. */
size_t hv_pvg_lite_chan_diag(HvPvgLite *p, char *out, size_t cap);
/* The display's shared state page, or NULL before the guest named it. */
uint8_t *hv_pvg_lite_display_page(HvPvgLite *p);

/* The guest's pointer, as the display's shared page holds it (the same words devices/pvg_metal.m's drawCursor and host/vm.c's hv_vm_pointer read):
   +0xe00 one word, low 16 bits X, high 16 bits Y, 0xffffffff = no pointer; +0xe04 the shown flag (pvg_metal.m reads it as a byte and draws when
   that byte or the op-5 "show" state is set). Returns 1 with *x, *y, *flag, 0 when the page says "no pointer" (flag still filled), -1 when the page
   is not named yet. Reads only. */
int hv_pvg_lite_cursor(HvPvgLite *p, int *x, int *y, int *flag);
/* A write to the display doorbell +0x1220 ("the pointer moved") is handled by the DEVICE, whatever backend there is: it is counted, the page is read, and the
   listener (if any) is called on the vCPU thread that wrote the doorbell. No GPU command, no VBL and no backend is involved, so it works where the backend
   is the stub (host/pvg_metal_stub.c: create returns NULL) and where the library owns the MMIO window (it logs the write as unhandled). The listener must be
   short and must not take a lock a vCPU can be holding; it gets what the page said at that moment. Set it before the guest runs; NULL removes it. */
typedef void (*HvPvgCursorListener)(void *ctx, int shown, int x, int y);
void hv_pvg_lite_set_cursor_listener(HvPvgLite *p, HvPvgCursorListener fn, void *ctx);
/* Log-only counters (never change behaviour). doorbells: writes to +0x1220. changed: doorbells after which the page's pointer words differed from the
   previous doorbell's. no_page: doorbells before the guest named the page. hidden: doorbells that found 0xffffffff. last_*: the words seen at the last doorbell. */
typedef struct { uint64_t doorbells, changed, no_page, hidden, listener_calls; int last_x, last_y, last_flag, seen; } HvPvgCursorStats;
void hv_pvg_lite_cursor_stats(HvPvgLite *p, HvPvgCursorStats *out);
void hv_pvg_lite_command(HvPvgLite *p, const uint32_t *command, uint32_t length);
/* Valid channels are 1 .. 15; anything else is ignored (no stamp, no status bit, no interrupt). */
void hv_pvg_lite_complete(HvPvgLite *p, uint32_t channel, uint32_t stamp);
/* How many ignored completions have been logged so far (stops at 8). */
uint32_t hv_pvg_lite_bad_complete_logged(void);

/* The size macOS is told its screen is. Set before the machine starts; default 1920 x 1080. */
void hv_pvg_lite_set_mode(uint32_t width, uint32_t height);
void hv_pvg_lite_mode(uint32_t *width, uint32_t *height);   /* read-only: the mode set above (default included) */
void hv_pvg_lite_set_size_mm(uint32_t width_mm, uint32_t height_mm);

/* HV_PVG_TALLY diagnostic (read-only; set at creation time, before hv_pvg_lite_create -- see p->tally in
   pvg_lite.c): a snapshot of the per-encoder-type command tally tally_exec()/tally_buffer() have accumulated
   since creation, for a caller that wants the final counts even if the run ends before tally_exec()'s own
   periodic (execs % 2000 == 0) dump ever fires -- which a short, bounded diagnostic run (such as one G6
   attempt) usually will. counts_out, if non-NULL, must point at 6*256 uint64_t (the same [type][opcode] shape
   tally_buffer() keeps internally: type 0 render, 1 compute, 2 blit, 4 info, per that function's own comment).
   All-zero (execs and bad left at 0) if p is NULL or HV_PVG_TALLY was never set (p->tally off): this does not
   turn tallying on, it only reads back what has already been counted. */
void hv_pvg_lite_tally_snapshot(HvPvgLite *p, uint64_t *execs, uint64_t *bad, uint64_t counts_out[6][256]);

/* HV_PVG_TALLY diagnostic (read-only; same gating as hv_pvg_lite_tally_snapshot above): decodes the most
   recent display_swap()'s surface descriptor and walks its guest page list the way pvg_metal.m's
   makeMappedTexture() does, logging one bounded line (non-black pixel count and a hash over the whole
   surface, never raw pixel bytes) under the label `when`. For a caller that wants to see whether a
   surface's actual guest-memory content changed between the swap that named it and some later point (e.g.
   right before a run ends). A no-op if p is NULL, HV_PVG_TALLY was never set, or there has been no swap
   yet. */
void hv_pvg_lite_tally_surface(HvPvgLite *p, const char *when);

/* HV_PVG_TALLY diagnostic (read-only; same gating/validity rules as hv_pvg_lite_tally_surface above): a
   malloc'd BGRA copy (caller frees it) of the last swapped surface's actual pixels, for a caller that wants
   the real bytes -- e.g. to write them out as a BMP -- rather than tally_surface()'s one-line summary.
   Returns 0 and fills out, width and height on success; -1 (nothing allocated, out left NULL) if there has
   been no swap yet, the descriptor and page list do not check out, or the surface's fourcc is not 'BGRA'
   (0x42475241) -- the only format this has verified the byte order of; see pvg_lite.c's own comment on it. */
int hv_pvg_lite_last_surface_bgra(HvPvgLite *p, uint8_t **out, uint32_t *width, uint32_t *height);

/* General-purpose counterpart to hv_pvg_lite_last_surface_bgra() above, NOT gated by HV_PVG_TALLY: for a
   caller (host/vm.c's hv_vm_boot_display(), called roughly every frame of the live VM display) that wants
   this every tick without a malloc/free per call. Copies into the caller-owned buf (buf_cap bytes) instead
   of allocating one; takes the machine's device lock for the whole validate+copy, the same lock the guest's
   own swap/unmap already run under, so a racing guest-side remap cannot be read half-old/half-new -- see
   pvg_lite.c's own comment for the full concurrency and ownership contract. Returns 0 and fills width/height
   on success; -1 (buf untouched) if there has been no swap yet, the descriptor/page list do not check out,
   the fourcc is not 'BGRA', or buf_cap is too small for the current surface -- in that last case only,
   *need_out (if non-NULL) is set to the bytes needed (width*height*4) so the caller can grow once and retry;
   0 in every other failure case. */
int hv_pvg_lite_live_surface_bgra(HvPvgLite *p, uint8_t *buf, size_t buf_cap, uint32_t *width, uint32_t *height, size_t *need_out);
/* The number of swaps the guest has made so far (read under the device lock; 0 for NULL). Log / counters only. */
unsigned long long hv_pvg_lite_swaps(HvPvgLite *p);
/* The mapping id of the most recent display swap (0 before the first one): read under the device lock, for the file names of the diagnostic frame series. */
unsigned long long hv_pvg_lite_last_mapping(HvPvgLite *p);
/* How many times the guest's display driver has announced its display page (first start, a driver / guest restart, a new mode). Read under the device lock; 0 for NULL. */
unsigned long long hv_pvg_lite_display_epoch(HvPvgLite *p);
unsigned long long hv_pvg_lite_display_announces(HvPvgLite *p);   /* every display page announcement, same page included (log only) */
/* The GPU library's performance snapshot (devices/pvg_lagfx.c), lock-free, for host/g7_perf_runner.h. 0 live, 1 the last reading captured at the library device's teardown, -1 none (no lagfx in this build, an older
   library, no device, NULL): *out is then untouched. Takes no device or library lock. */
int hv_pvg_lite_lagfx_perf(HvPvgLite *p, HvPvgLagfxPerf *out);
size_t hv_pvg_lite_lagfx_wb_audit_json(HvPvgLite *p, char *buf, size_t cap);   /* 0 = unavailable (no lagfx build / older library / no device) */
uint64_t hv_pvg_lite_live_narrow_count(HvPvgLite *p); /* frames copied outside the device lock (HV_LOCK_NARROW bit 1, default off) */
/* Narrowing support (docs/research/device-lock-narrowing-design.md, stage 2). wbguard: the write-back guard the library glue writes and the frame pump's narrow path validates against.
   gpu_lost_note: the library latched the GPU lost (called once from the tick): the narrow path is retired and its frame snapshot released by the pump. stop: VM stop, after every CPU thread is
   joined: retire the narrow path, free the snapshot, stop and free the library device (bounded waits). snap_stats: frames published from the private snapshot, and the discards (a write-back
   group open at the start / overlapping the copy). snap_held: 1 while the private snapshot buffer exists. */
HvWbGuard *hv_pvg_lite_wbguard(HvPvgLite *p);
void hv_pvg_lite_gpu_lost_note(HvPvgLite *p);
void hv_pvg_lite_stop(HvPvgLite *p);
uint64_t hv_pvg_lite_snap_stats(HvPvgLite *p, uint64_t *open, uint64_t *torn);
int hv_pvg_lite_snap_held(HvPvgLite *p);
void hv_pvg_lite_live_paths(HvPvgLite *p, uint64_t *staged, uint64_t *in_lock); /* successful live copies: RGhA staged (lock held for the byte copy only) / done entirely under the lock */

#endif
