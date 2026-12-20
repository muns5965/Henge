#ifndef HENGEVM_VM_H
#define HENGEVM_VM_H

#include <stddef.h>
#include <stdint.h>

#include "cpu.h" /* HvPanicHit, for hv_vm_panic_probe() below */
#include "disk.h"
#include "vmapple.h"

/* The virtual Mac as a host app drives it: build it from files, run it, feed
   it input, stop it. The macOS command-line tool and the iOS app both use this;
   graphics are the host's own business (Mac: hv_pvg_attach before starting). */
typedef struct HvVmConfig {
    const char *rom;          /* AVPBooter.vmapple2.bin */
    const char *disk, *aux;   /* the root disk image and the auxiliary storage */
    uint64_t aux_offset;      /* where the aux image's data starts (16 KB) */
    uint64_t ecid, seed;      /* the machine identity the disk was installed with */
    uint64_t ram_mb;
    int ncpus;
    int log;                  /* m->log */
    int no_net, no_sound;
    int installer;            /* boot the ROM in DFU mode with the USB device port (installing macOS) */
    /* Diagnostic-only, added 2026-11-20: expose that same virtual USB device port (devices/vmapple.c's
       existing hv_virtio_usb_create() -- the emulated guest-facing port, not host USB) on a boot that is
       otherwise NOT an installer boot: installer stays 0 here, and the ROM's own cfg region still reports
       run_installer1/run_installer2 as 0 (devices/cfg.h's HvCfgParams.usb_on_normal_boot, which carries
       this through, is deliberately not copied into that guest-visible region). This adds no USB-host,
       restore, or libirecovery code and does not by itself enable any of those. */
    int usb_on_normal_boot;
    /* [2026-11-21, explicitly approved, D2] Separate from usb_on_normal_boot on purpose: that one only decides
       whether the virtual USB device port EXISTS; this one decides whether anything on the host side actually
       talks to it. When set (and only once usb_on_normal_boot/installer has actually produced a board.vusb),
       host/vm.c's hv_vm_create() starts the SAME hv_usb_probe_start() (host/usb_host.c) that an installer boot
       already starts via the HV_VUSB_PROBE environment variable -- this field exists only because a caller like
       host/ui_runner_vm.c that deliberately scrubs every HV_* variable for its own unrelated reasons has no
       other way to ask for it. hv_usb_probe_start()'s probe() does a non-destructive USB enumeration (reset,
       GET_DESCRIPTOR device+config, GET_STATUS, GET_CONFIGURATION, and conditionally DFU GET_STATE/GET_STATUS
       only if a DFU interface is present) and explicitly never sends SET_CONFIGURATION, DNLOAD, ABORT or
       CLRSTATUS -- see that file's own comments. It does not link or enable host/libusb_shim.c (the real
       libirecovery/usbmuxd/idevicerestore passthrough), which stays absent from this binary either way. */
    int usb_probe_on_normal_boot;
    const char *disk_overlay; /* NULL (the default; every runner memsets the config) = the disk image is used as a plain raw file. Set: disk is a READ-ONLY copy-on-write base and this existing overlay (host/disk_cow.h) takes the guest's writes; needs writable storage. No runner sets it yet. */
    int overlay_fds_valid, overlay_base_fd, overlay_fd, overlay_lock_fd;   /* the same, from descriptors a runner already checked (host/cow_clone.h): base read-only, overlay read-write, lock file. vm.c dup()s them (the caller keeps its own). Needs disk_overlay == NULL. */
    int readonly_storage;     /* open the disk and the auxiliary storage read-only (the G0 test: any write the guest asks for is refused and counted) */
    /* JIT memory the host already has (iOS: granted by a debugger), or NULL to map it here. */
    void *jit_rx, *jit_rw;
    size_t jit_bytes;         /* 0: 768 MB */
} HvVmConfig;

/* Returns 0, or -1 with a reason in err. */
int hv_vm_create(const HvVmConfig *cfg, char *err, size_t errlen);
HvMachine *hv_vm_machine(void);
HvVmapple *hv_vm_board(void);
HvCpu *hv_vm_cpu(int index);
extern void (*hv_prof_register)(void); /* debugging: each thread that will run guest code calls this */
/* Frames go to this CAMetalLayer, drawn by the GPU, instead of hv_vm_boot_display. */
void hv_vm_set_display_layer(void *layer);
uint64_t hv_vm_gpu_frames(void);
/* Diagnostic only: the gfx channels' ring pointers and doorbell counts as one line in out (empty before the display exists). Returns the length. */
size_t hv_vm_gfx_diag(char *out, size_t cap);
int hv_vm_ncpus(void);
/* "g7-net-status: ..." (host/net_status.h): OFF / REQUESTED / ATTACH_OK / ATTACH_FAILED(reason) + the DHCP/DNS/TCP/TLS stages the host saw. For the runner's status and end-of-run lines; no newline. Returns the length. */
int hv_vm_net_status(char *buf, size_t cap);

/* The boot framebuffer iBoot hands the kernel (XNU's boot_args video info):
   the Apple logo and progress bar while booting or installing, before a GPU
   driver takes the display. Host pointer to the pixels (32-bit BGRA), or NULL
   until the kernel has its boot_args. */
typedef struct HvBootDisplay {
    const uint8_t *pixels;
    uint32_t width, height, stride;
    /* [2026-11-21, explicitly approved, D3] Which of hv_vm_boot_display's three sources this frame actually
       came from -- HV_SCREEN_PVG, HV_SCREEN_PVG_SURFACE, or HV_SCREEN_BOOT_ARGS (the same enum
       hv_vm_capture_screen below uses) -- filled by hv_vm_boot_display() itself on every successful return.
       A plain pointer-range check (inside board.ram or not) can no longer tell these apart on its own: the
       new PVG-surface copy lives in its own host buffer, just like the GPU frame pointer does, so it is not
       "in board.ram" either. Left as whatever it was before the call on failure (-1 return); callers follow
       the existing contract of only reading pixels/width/height/stride (and now source) after success. */
    int source;
} HvBootDisplay;
int hv_vm_boot_display(HvBootDisplay *d);
/* Staged frame capture (host/frame_capture.h; the runner calls these only when --frame-capture-dir is given; read-only, no effect on the guest). Stage C: the guest's last swapped PVG surface,
   raw and converted, with the identity of that read (devices/pvg_lite.c hv_pvg_lite_capture). 0 = filled, -1 = no display / no surface / unsupported. */
struct HvPvgCapMeta;
int hv_vm_capture_stage_c(uint8_t **raw, size_t *raw_cap, uint8_t *bgra, size_t bgra_cap, struct HvPvgCapMeta *m, size_t *need);
/* The boot_args framebuffer on its own (the same bounded RAM scan as the display fallback), regardless of which source is on screen. 0 = found; pixels point INTO guest RAM, so copy at once. */
int hv_vm_capture_boot_args(HvBootDisplay *d);
/* Id of the display source the pump named last (0 GPU frame, 2 PVG surface shown, 3 surface all black, 5 boot_args framebuffer shown, -1 none yet): a cheap "which path is on screen" for the capture triggers. */
int hv_vm_last_display_src(void);
/* Returns the HvBootDisplay's own `source` field (HV_SCREEN_PVG, HV_SCREEN_PVG_SURFACE, or
   HV_SCREEN_BOOT_ARGS), or HV_SCREEN_NONE if d itself looks empty (zero size or a NULL pixels pointer).
   Does not call hv_vm_boot_display again or change anything; it only reads back what the HvBootDisplay the
   caller already has was filled with -- for a caller (such as host/install_g6.c's own periodic screen
   sample) that wants hv_vm_boot_display's full, unscaled frame AND to know which source it came from, which
   hv_vm_capture_screen cannot give together since it always scales to the caller's requested width x
   height. Only ever meaningful on a `d` that came from hv_vm_boot_display() itself -- not one a test or
   fake boot_display callback built by hand, which does not set `source` and is not expected to be passed
   here (none in this codebase are). */
int hv_vm_boot_display_source(const HvBootDisplay *d);

/* Extra device work on CPU 0 each tick (Mac graphics). Set before hv_vm_start. */
void hv_vm_set_poll(void (*poll)(void));
/* 1: when the PVG surface reads all black, keep showing the last non-black PVG surface (the boot logo) instead of the boot framebuffer. Default 0; env HV_HOLD_LAST_SURFACE=1 when no runner set it. */
void hv_vm_set_hold_last_surface(int on);
/* 1 (Android runners): with no GPU frame, show the guest's last-swapped PVG surface before the boot_args framebuffer, and run the boot_args survey log (g7_boot_fb_tick). Default 0 = origin/main: GPU frame, else boot_args. Call before hv_vm_create. */
void hv_vm_set_pvg_surface_fallback(int on);
int hv_vm_pvg_surface_fallback(void);
/* Optional in-place filter on the PVG-surface scan-out picture (host/scanout_hook.h). NULL (the default, and what every platform keeps unless the lagfx glue sets it under LAGFX_GAMMA_APPLY=1) = no change. */
#include "scanout_hook.h"
void hv_vm_set_scanout_filter(HvScanoutFilter f);
void hv_vm_hold_stats(int *on, unsigned long *held_frames, unsigned long *stored);
/* The number of display swaps the guest has made so far (devices/pvg_lite.c, read under the device lock; 0 = none / no display). Log only. */
unsigned long long hv_vm_pvg_swaps(void);
/* host/display_policy.h: the display source state (log only). n[] has 6 entries: frames shown per state (boot_framebuffer, pvg_new, pvg_black, pvg_black_gpu_lost, held_old_picture, pvg_read_failed). */
void hv_vm_display_policy_stats(int *state, int *valid_seen, unsigned long n[6], unsigned long *transitions);
const char *hv_vm_display_policy_state_name(int s);
/* shown PVG frames from a new swap / from the same swap again, times a lasting read failure dropped the valid state, direct GPU frames (log only) */
unsigned long long hv_vm_display_policy_longest_read_failure_ms(void);
void hv_vm_display_policy_extra(unsigned long *fresh, unsigned long *repeat, unsigned long *gone_resets, unsigned long *direct);
void hv_vm_set_gpu_lost_probe(int (*probe)(void));

/* Runs CPU 0 on a new thread (unless the caller runs it: cpu0 = 0), the other
   CPUs and the 1 ms kicker. on_exit is called on CPU 0's thread when the
   machine stops (powered off, a fatal error, or hv_vm_stop), after the disks
   are flushed; reason is an HV_EXIT_* value. */
void hv_vm_start(int cpu0, void (*on_exit)(int reason));
/* 1 if the last hv_vm_start could not start every thread it needs (the machine was stopped); 0 otherwise. */
int hv_vm_start_failed(void);
/* Call on a thread before it runs guest code (hv_vm_start's threads do): see vm.c. */
void hv_vm_prepare_cpu_thread(void);
/* That, and the scheduling class the guest's CPUs run at. */
void hv_vm_cpu_qos(void);
/* Run CPU 0 on the calling thread (what hv_vm_start does on its own thread); returns its exit reason. */
int hv_vm_run_cpu0(void);
/* Stop at the next block; the CPUs' threads end. */
void hv_vm_stop(void);
/* After CPU 0 has left its run loop (the CPU 0 thread calls it before the flush and the exit callback): halt where no reason is recorded, join the other CPU threads and the
   kicker (bounded wait), stop the virtio-blk workers. 0, or -1 if a thread was not joined. */
int hv_vm_quiesce(void);
/* What hv_vm_quiesce found: 1 every CPU thread and the kicker joined and the blk workers stopped, 0 a thread was not joined, -1 it did not run (the machine did not stop yet). */
int hv_vm_quiesced_ok(void);
void hv_vm_flush_disks(void);
int hv_vm_flush_disks_checked(void);   /* 0 when both flushes succeeded, -1 otherwise */
/* Writes the devices asked for on the root disk and the auxiliary storage (calls, and those refused). */
void hv_vm_disk_write_stats(uint64_t *calls, uint64_t *refused);
/* The same, split: the root disk and the auxiliary storage separately, with bytes written, failed writes and the flush results (counts and file size/mtime only; no contents). */
void hv_vm_disk_stats(HvDiskStats *root, HvDiskStats *aux);
/* The auxiliary-storage disk object of the running machine (NVRAM lives in it; host/g7_nvram.h observes and, opt-in, seeds it). Valid after hv_vm_create succeeded. */
HvDisk *hv_vm_aux_disk(void);
const char *hv_vm_reason_name(int reason);
/* 1 when the machine stopped because the guest reported a panic (pvpanic); the first halt reason wins, so a later host stop does not hide it. */
int hv_vm_guest_panic(void);
/* Which PSCI call halted the machine (SYSTEM_OFF 0x84000008 or SYSTEM_RESET 0x84000009), and the CPU/PC/LR
   captured at that call (core/exception.c's psci(), core/machine.h's psci_halt_* fields) -- not reconstructed
   from CPU state after the fact. Returns 0 (every out-param left untouched) when the machine has not halted
   via PSCI at all (still running, or stopped some other way: wfi, a fault, hv_vm_stop, a test's own stop_pc),
   OR when a writer has claimed the record but not yet finished filling it in (core/machine.h's psci_halt_valid
   comment: this is a three-state publish precisely so that half-written fields are never handed back, even
   when the CPU that fills them is not the one whose thread later tells host code the machine halted).
   Any out-param may be NULL. Independent of HV_PSCI_LOG and every other HV_* environment variable. */
int hv_vm_psci_halt_info(uint32_t *fn, uint32_t *cpu_index, uint64_t *pc, uint64_t *lr);

/* integ7b: 1 and a copy of the record when the engine stopped the machine because a block could not be translated (core/emitfail.h; the machine was halted with HV_HALT_ENGINE,
   every CPU stopped, the disks flushed by the usual exit path); 0 otherwise. Whatever exit reason CPU 0 reports (it usually sees the halt: HV_EXIT_HALT) this is the authority. out->cause_name is a
   static string. A runner that does not call it still gets the stop; it just cannot say why. */
typedef struct { uint32_t cpu, flags, gen, flushes; int rc; uint64_t va, pa; const char *cause_name; } HvVmEngineFatal;
int hv_vm_engine_fatal(HvVmEngineFatal *out);

/* A second accessor for the same captured halt (0 under the exact same conditions as hv_vm_psci_halt_info,
   and always 1 at the same time that one is, since both read the one psci_halt_valid publish) -- kept
   separate rather than widening hv_vm_psci_halt_info's signature, so existing callers of that one are
   untouched. sp and x26 are live-register reads, always meaningful once this returns 1. stack is filled
   with up to HV_PSCI_HALT_STACK_WORDS (core/machine.h; 16 as of this writing) uint64_t words of RAW guest
   memory read from [sp, sp+HV_PSCI_HALT_STACK_WORDS*8) with no guest-visible side effect (core/exception.c's
   psci_halt_peek_u64); *n_words says how many of those the caller actually wrote (fewer only if an early
   word's guest-virtual address did not resolve to plain, readable guest RAM). Interpreting any of those
   words (e.g. "offset 0x38 is an outer caller's saved return address") is specific to how the ROM being
   investigated happens to lay out its stack frames at the point captured; this call does not assume or
   compute that -- it hands back the bytes. stack must point at space for HV_PSCI_HALT_STACK_WORDS
   uint64_t; any of sp/x26/stack/n_words may be NULL. */
int hv_vm_psci_halt_stack(uint64_t *sp, uint64_t *x26, uint64_t *stack, int *n_words);

/* [C1-4] A third accessor for the same published halt (0 under the exact same conditions as the two above, and
   always 1 at the same time they are): host/ui_runner_vm.c's own panic-entry probe, a separate mechanism from
   HV_DIAG_PROBE/_CALLER above (those are host/vmrun.c only, and gated by HV_* environment variables that
   host/ui_runner_vm.c deliberately scrubs before creating the machine -- see hv_runner_scrub_env). When
   ui_runner_vm.c installs the engine's two stop_pc slots at a pair of known generic-panic-helper entry points in
   the AVPBooter ROM under investigation, this reports the first and the last time the cpu that made the PSCI
   call itself hit either one, and how many times in total (core/cpu.h's HvPanicHit/HvCpu.panic_first/panic_last/
   panic_hits, core/machine.h's published copy). *hits == 0 means that cpu never hit either installed address
   before this halt -- a real, reportable outcome (the panic path, if any, did not go through those two
   addresses), not a sign the probe failed to install or run; *first and *last are then left unset (zero) and
   should not be printed as if they were a hit. This is read-only on every path: no guest register, PC or memory
   is touched by the probe itself, only this cpu's own panic_first/panic_last/panic_hits (and only on the cpu
   that hit the probe address) are written, and this accessor only ever copies that CPU's own committed snapshot
   out after the machine has already halted via PSCI. Known gap, accepted for this investigation's scope: a panic
   that does not end in a PSCI halt (recovered from, or the machine stops some other way) never publishes here,
   even if the probe did record hits on some cpu -- see docs/boot-diagnostic-contract-2026-11-15.md. */
int hv_vm_panic_probe(uint32_t *hits, HvPanicHit *first, HvPanicHit *last);

/* Input from the host UI, any thread. Keys are Linux input codes (KEY_A = 30). */
void hv_vm_key(uint16_t code, int down);
void hv_vm_key_hid(uint8_t usage, int down); /* HID keyboard usage, which is what iOS reports for a hardware keyboard */
void hv_vm_mouse_move(int dx, int dy);
void hv_vm_mouse_button(int button, int down); /* 0 left, 1 right, 2 middle */
void hv_vm_mouse_wheel(int dy);
/* Absolute pointer at guest pixel x,y of a dw x dh display; does something only when the USB tablet is the pointer (--usb-tablet), otherwise nothing. */
unsigned hv_vm_tablet_pending(void);   /* USB tablet reports queued for the guest and not yet delivered (0 = none, or no tablet) */
uint64_t hv_vm_key_seq_queued(void);      /* newest queued keyboard report number (Tap experiment) */
uint64_t hv_vm_key_seq_delivered(void);   /* newest keyboard report number handed to the guest */
uint64_t hv_vm_usb_reset_gen(void);        /* xHCI controller reset generation (0 without a USB controller); changes when the guest/host reset the controller and its key/button state was cleared */
void hv_vm_key_release_all(void);         /* drop undelivered keyboard reports and release the pressed keys */
int hv_vm_mouse_abs(int x, int y, int dw, int dh);   /* 1 = report sent to the present USB tablet, 0 = no tablet (nothing sent) */
void hv_vm_mouse_hwheel(int dx);
/* Where the guest has its pointer, in display pixels. 0, or -1 before it has one. */
int hv_vm_pointer(int *x, int *y);
/* The pixel space the guest's pointer (hv_vm_pointer) is measured in: 0 and *w,*h set, or -1 while no display exists. */
int hv_vm_pointer_space(int *w, int *h);
/* The display doorbell +0x1220 ("the pointer moved", devices/pvg_lite.c) as a wake-up for a runner's loop: hv_vm_cursor_wake_open returns the read end of a
   non-blocking pipe (-1 if it cannot be made; call once, before the machine runs). A doorbell then writes ONE byte, and no more until hv_vm_cursor_wake_drain
   is called; the loop polls the fd, drains, and asks hv_vm_pointer. Nothing is sent to the GPU and no VBL is needed. Not opened = the doorbell only counts. */
int hv_vm_cursor_wake_open(void);
void hv_vm_cursor_wake_drain(void);
/* Log-only: the counters of the doorbell (devices/pvg_lite.h HvPvgCursorStats): writes to +0x1220, how many of them found different page words than the one before,
   wake-up bytes written, and the words at the last one (x = y = -1: the page said "no pointer"). Returns 1 once a doorbell found the page, else 0 (all zero before the machine exists). */
int hv_vm_cursor_stats(uint64_t *doorbells, uint64_t *changed, uint64_t *wakes, int *last_x, int *last_y, int *last_flag);
/* A small picture of the display, BGRA, width * height * 4 bytes. 0, or -1 before anything shows. */
int hv_vm_snapshot(uint8_t *bgra, int width, int height);

/* Which of the independent sources (if any) produced the frame hv_vm_capture_screen below copied out, or
   hv_vm_boot_display above returned: HV_SCREEN_NONE neither has a frame yet; HV_SCREEN_PVG the GPU's own
   snapshot (hv_vm_snapshot's path, a Metal-rendered frame); HV_SCREEN_PVG_SURFACE [2026-11-21, explicitly
   approved, D3] the guest's last-swapped PVG surface, read back and copied by hv_vm_boot_display itself when
   there is no real GPU frame yet (certainly true on Android: host/pvg_metal_stub.c's hv_pvg_metal_frame()
   always returns -1 there) -- see devices/pvg_lite.c's hv_pvg_lite_live_surface_bgra() for how; HV_SCREEN_
   BOOT_ARGS the raw framebuffer XNU's boot_args points at in guest RAM (the Apple logo and progress bar
   while booting/installing, before any GPU driver takes the display -- hv_vm_boot_display's last-resort
   fallback). Diagnostic only: this classification is informational and gates nothing on its own. */
enum { HV_SCREEN_NONE = 0, HV_SCREEN_PVG = 1, HV_SCREEN_BOOT_ARGS = 2, HV_SCREEN_PVG_SURFACE = 3 };
/* The boot_args source frame's own size, before hv_vm_capture_screen scales it to the caller's width x height.
   Left all-zero when the frame came from hv_vm_snapshot (PVG) instead: that accessor already renders at exactly
   the requested size, so it has no separate "original" size of its own to report, and when *source comes back
   HV_SCREEN_NONE there was no frame to measure. */
typedef struct { uint32_t orig_width, orig_height, orig_stride; } HvScreenCaptureInfo;
/* Tries hv_vm_snapshot (PVG) first; only if that has nothing yet, falls back to hv_vm_boot_display's raw
   framebuffer, SCALED (nearest-neighbor on both axes, independently) to exactly fill width x height -- not
   cropped to its top-left corner: a boot logo is typically centered, so on a source larger than width x height a
   crop could miss content that a scale would still show, and this diagnostic snapshot only needs the content to
   be recognizable, not pixel-accurate or aspect-correct (there is no "correct" aspect ratio to preserve against a
   destination size that has nothing to do with the guest's actual resolution). *source reports which of the two
   sources (if either) actually supplied the frame; info, if non-NULL, reports the boot_args source frame's own
   width/height/stride (see HvScreenCaptureInfo above). Changes neither hv_vm_snapshot's nor hv_vm_boot_display's
   own behavior -- this only combines and scales their existing results. */
int hv_vm_capture_screen(uint8_t *bgra, int width, int height, int *source, HvScreenCaptureInfo *info);

/* DIAGNOSTIC frame files (only when LAGFX_ARM64_DUMP_DIR is set; see host/vm.c): hv_vm_save_last_frame saves the newest PVG surface the display pump read as g7_frame_pvg_surface_last_*.png
   (call it after hv_runner_close_display, before the machine is stopped; it only copies the pixels, a worker thread writes the file). hv_vm_frames_flush waits (at most ~10 s) until every file
   that was started is written, so the process may exit. Both do nothing when there is nothing to save. */
void hv_vm_save_last_frame(void);
void hv_vm_frames_flush(void);

#endif
