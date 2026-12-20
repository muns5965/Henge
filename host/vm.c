#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1   /* pthread_setname_np (vCPU thread names) on glibc */
#endif
#include <errno.h>
#include "vm.h"
#include "pvg_lite.h"
#include "panic_latch.h"
#include "g7_fbprobe.h"
#include "g7_fb0.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <os/lock.h>
#include <pthread/qos.h>
#include <sys/ucontext.h>
#else
#include "platform.h" /* Linux, Android: stand-ins for the Apple lock and reference types */
#endif
#include <stdatomic.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>

#include "usb_host.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

#include "audio_mac.h"
#include "dispatch.h"
#include "translate.h" /* hv_translate_err_name (integ7b engine-fatal record) */
#include "net_slirp.h"

static HvMachine m;
static HvCpu cpus[HV_MAX_CPUS]; /* the board takes them as an array */
static int ncpus = 1;
static HvVmapple board;
/* UI display changes may arrive before or during the background machine creation. */
static os_unfair_lock display_lock = OS_UNFAIR_LOCK_INIT;
static CFTypeRef display_layer;
static int display_layer_set;
static _Atomic(HvPvgLite *) display_pvg; /* published only when the board is ready */
/* The pointer-moved doorbell as a wake-up (hv_vm_cursor_wake_open). The listener runs on the vCPU that wrote the doorbell: one atomic exchange and, at most once per
   drain, a one-byte write to a non-blocking pipe. Nothing else. */
static _Atomic int cursor_wake_fd = -1, cursor_wake_rd = -1, cursor_wake_pending;
static _Atomic uint64_t cursor_wakes;
static void vm_cursor_listener(void *ctx, int shown, int x, int y) {
    (void)ctx; (void)shown; (void)x; (void)y;
    int fd = atomic_load_explicit(&cursor_wake_fd, memory_order_relaxed);
    if (fd < 0 || atomic_exchange(&cursor_wake_pending, 1)) return;
    char b = 1;
    if (write(fd, &b, 1) == 1) atomic_fetch_add_explicit(&cursor_wakes, 1, memory_order_relaxed);
    else atomic_store(&cursor_wake_pending, 0);   /* full or failed: the next doorbell tries again */
}
int hv_vm_cursor_stats(uint64_t *doorbells, uint64_t *changed, uint64_t *wakes, int *last_x, int *last_y, int *last_flag) {
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    HvPvgCursorStats s;
    hv_pvg_lite_cursor_stats(pvg, &s);
    if (doorbells) *doorbells = s.doorbells;
    if (changed) *changed = s.changed;
    if (wakes) *wakes = atomic_load_explicit(&cursor_wakes, memory_order_relaxed);
    if (last_x) *last_x = s.last_x;
    if (last_y) *last_y = s.last_y;
    if (last_flag) *last_flag = s.last_flag;
    return pvg && s.seen ? 1 : 0;
}
int hv_vm_cursor_wake_open(void) {
    if (atomic_load(&cursor_wake_rd) >= 0) return atomic_load(&cursor_wake_rd);
    int fds[2];
    if (pipe(fds) != 0) return -1;
    for (int i = 0; i < 2; i++) { fcntl(fds[i], F_SETFL, fcntl(fds[i], F_GETFL, 0) | O_NONBLOCK); fcntl(fds[i], F_SETFD, FD_CLOEXEC); }
    atomic_store(&cursor_wake_rd, fds[0]);
    atomic_store(&cursor_wake_fd, fds[1]);
    return fds[0];
}
void hv_vm_cursor_wake_drain(void) {
    int rd = atomic_load(&cursor_wake_rd);
    if (rd < 0) return;
    atomic_store(&cursor_wake_pending, 0);   /* first, so a doorbell after this point writes again; the caller asks the pointer after the drain */
    char buf[64];
    while (read(rd, buf, sizeof buf) > 0) {}
}
static HvDisk disk, aux;
static void close_disks(void) { hv_disk_close(&disk); hv_disk_close(&aux); }   /* failed start: give back the descriptors and the copy-on-write locks (an unopened disk has fd -1) */
static int net_on;
static void (*extra_poll)(void);
static void (*exit_cb)(int);

HvMachine *hv_vm_machine(void) { return &m; }
HvVmapple *hv_vm_board(void) { return &board; }
HvCpu *hv_vm_cpu(int index) { return index >= 0 && index < ncpus ? &cpus[index] : NULL; }
int hv_vm_ncpus(void) { return ncpus; }

/* arm64 boot_args: {u16 Revision, u16 Version, u64 virtBase, physBase, memSize,
   topOfKernelData, Video {baseAddr, display, rowBytes, width, height, depth}, ...}.
   Found by scanning page starts for one whose physBase is the RAM base. */
/* [2026-11-21, explicitly approved, D3] hv_vm_boot_display()'s second-priority source (after a real GPU
   frame, before the boot_args RAM scan): the guest's own last-swapped PVG surface, copied into a buffer this
   function owns and reuses across calls -- grown once, lazily, only the first time a surface too big for the
   current capacity actually shows up, never malloc/free per call. 1920x1080 BGRA (~8.3 MB) is the one real
   size seen on this device so far (builds 187/188), so that is the starting capacity; devices/pvg_lite.c's
   decode_surface() refuses anything over 8192x8192 either way. */
#include "surface_hold.h"
#include "display_policy.h"
#include "display_select.h"
static const char *const ds_kind_name[] = { "none", "boot_framebuffer", "pvg", "pvg_black", "held_old_picture", "keep_previous" };
#include "scanout_hook.h"
static HvScanoutFilter scanout_filter;   /* NULL = no filter (every platform by default); set only by the lagfx glue under LAGFX_GAMMA_APPLY=1 */
void hv_vm_set_scanout_filter(HvScanoutFilter f) { scanout_filter = f; }
static HvSurfaceHold pvg_hold;   /* last non-black PVG surface (host/surface_hold.h) */
static HvDisplayPolicy display_policy;   /* host/display_policy.h; reset at every hv_vm_create */
static int (*gpu_lost_probe)(void);   /* optional: 1 when the GPU backend reports the device lost (no runner sets it yet) */
void hv_vm_set_gpu_lost_probe(int (*probe)(void)) { gpu_lost_probe = probe; }
unsigned long long hv_vm_display_policy_longest_read_failure_ms(void) { return display_policy.fail_longest_ms; }
void hv_vm_display_policy_extra(unsigned long *fresh, unsigned long *repeat, unsigned long *gone_resets, unsigned long *direct) { if (fresh) *fresh = display_policy.pvg_fresh; if (repeat) *repeat = display_policy.pvg_repeat; if (gone_resets) *gone_resets = display_policy.gone_resets; if (direct) *direct = display_policy.direct_frames; }
void hv_vm_display_policy_stats(int *state, int *valid_seen, unsigned long n[6], unsigned long *transitions) { if (state) *state = display_policy.state; if (valid_seen) *valid_seen = display_policy.valid_seen; if (n) for (int i = 0; i < HV_DP_ST_N; i++) n[i] = display_policy.n[i]; if (transitions) *transitions = display_policy.transitions; }
const char *hv_vm_display_policy_state_name(int s) { return hv_dp_state_name(s); }
static int pvg_hold_on = -1;     /* -1: from HV_HOLD_LAST_SURFACE (tests), else set by hv_vm_set_hold_last_surface */
void hv_vm_set_hold_last_surface(int on) { pvg_hold_on = on != 0; }
/* log only: hold state and how many displayed frames were the HELD picture instead of a freshly rendered one (held_frames) / how many surfaces were stored. */
void hv_vm_hold_stats(int *on, unsigned long *held_frames, unsigned long *stored) { if (on) *on = pvg_hold_on > 0; if (held_frames) *held_frames = pvg_hold.held_frames; if (stored) *stored = pvg_hold.stored; }
static int hold_enabled(void) { if (pvg_hold_on < 0) { const char *e = getenv("HV_HOLD_LAST_SURFACE"); pvg_hold_on = e && e[0] == '1' && !e[1]; } return pvg_hold_on; }
/* D16 (platform-compat audit): the "guest's last-swapped PVG surface" branch of hv_vm_boot_display() (an 8 MB malloc once, a copy and an all-black scan of the surface on every call) and the
   g7_boot_fb_tick() boot_args survey (log lines; PNG files only with LAGFX_ARM64_DUMP_DIR) exist because the Android runners have no GPU backend and so never get a "pvg_frame". They are ON only
   after hv_vm_set_pvg_surface_fallback(1), which the four Android ui_runner_vm*.c binaries call before hv_vm_create. Default OFF = origin/main: a PVG frame if the GPU has drawn one, else the boot_args
   framebuffer (the macOS / iOS app and the Linux tools). */
static int pvg_surface_fallback;
void hv_vm_set_pvg_surface_fallback(int on) { pvg_surface_fallback = on != 0; }
int hv_vm_pvg_surface_fallback(void) { return pvg_surface_fallback; }
static uint8_t *pvg_live_buf;
static size_t pvg_live_cap;
static void frame_boot_args_first(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride);
static void frame_pvg_series(const char *kind, const uint8_t *px, uint32_t w, uint32_t h);
static uint32_t pvg_last_w, pvg_last_h;
static void g7_fbp_src(unsigned id, const char *word, uint32_t w, uint32_t h);

/* The guest's own boot framebuffer (boot_args Video), found by scanning RAM. Split out of hv_vm_boot_display() so the PVG-surface branch can fall back to it. 0 on success, -1 if there is none. */
static unsigned h0(const uint8_t *p, int i) { uint16_t v; memcpy(&v, p + 2 * i, 2); return v; }   /* a 16-bit header field of boot_args (revision, version) */
static int boot_args_display(HvBootDisplay *d) {
    static uint64_t found; /* RAM offset of boot_args */
    uint8_t *ram = board.ram;
    uint64_t size = board.ram_size;
    if (!ram) return -1;
    static double last_scan;
    for (int pass = 0; pass < 2; pass++) {
        if (!found || pass) {
            /* A full scan at most every 2 s; boot_args sits low in RAM
               (iBoot puts it near 0x78ed0000), so the first GB is enough. */
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            double now = ts.tv_sec + ts.tv_nsec * 1e-9;
            if (now - last_scan < 2) return -1;
            last_scan = now;
            if (pass && found) found = 0;
            uint64_t limit = size < (1ull << 30) ? size : 1ull << 30;
            for (uint64_t off = 0; off + 0x1000 <= limit && !found; off += 0x4000) {
                const uint64_t *q = (const uint64_t *)(ram + off);
                const uint16_t *h = (const uint16_t *)(ram + off);
                if (h[0] < 2 || h[0] > 3 || h[1] < 1 || h[1] > 3) continue; /* boot_args: revision, version */
                if (q[1] >> 40 != 0xfffffe || q[2] < VMAPPLE_MEM || q[2] >= VMAPPLE_MEM + size || q[3] == 0 || q[3] > size) continue;
                uint64_t base = q[5], row = q[7], w = q[8], hh = q[9], depth = q[10];
                if (w < 320 || w > 8192 || hh < 200 || hh > 8192 || row < w * 4 || (depth & 0xff) != 32) continue;
                if (base < VMAPPLE_MEM || base - VMAPPLE_MEM + row * hh > size) continue;
                found = off;
            }
        }
        if (!found) return -1;
        const uint64_t *q = (const uint64_t *)(ram + found);
        {   /* once per boot_args found: the kernel's runtime virtual base, so a kernel address in the pc samples can be turned into a file address (slide = virtBase - the kernel file's __TEXT vmaddr) */
            static uint64_t logged;
            if (logged != found) { logged = found; fprintf(stderr, "hengevm: boot_args at ram+%#llx: virtBase=%#llx physBase=%#llx (kernel slide = virtBase minus the kernel file's __TEXT address; the file is not here)\n", (unsigned long long)found, (unsigned long long)q[1], (unsigned long long)q[2]);
                fprintf(stderr, "hengevm: boot_args video (log only; raw words, 8-byte slots 5..10 of boot_args): revision=%u version=%u baseAddr=%#llx display=%#llx rowBytes=%llu width=%llu height=%llu depth=%#llx (depth low byte = bits per pixel; width*4=%llu; baseAddr-RAM base=%#llx)\n",
                        (unsigned)h0(ram + found, 0), (unsigned)h0(ram + found, 1), (unsigned long long)q[5], (unsigned long long)q[6], (unsigned long long)q[7], (unsigned long long)q[8], (unsigned long long)q[9], (unsigned long long)q[10], (unsigned long long)q[8] * 4ull, (unsigned long long)(q[5] - VMAPPLE_MEM)); }
        }
        uint64_t base = q[5], row = q[7], w = q[8], hh = q[9];
        /* the same check the first search and g7_fb0 use (size, rowbytes >= width*4, 32-bit depth, base inside RAM): a boot_args page the guest rewrote must not be shown on a weaker test */
        if (q[1] >> 40 == 0xfffffe && strcmp(hv_fbp_video_check(q, VMAPPLE_MEM, size), "ok") == 0) {
            d->pixels = ram + (base - VMAPPLE_MEM);
            d->width = (uint32_t)w, d->height = (uint32_t)hh, d->stride = (uint32_t)row, d->source = HV_SCREEN_BOOT_ARGS;
            g7_fbp_src(5, "boot_args_used", d->width, d->height);
            frame_boot_args_first(d->pixels, d->width, d->height, d->stride);   /* file only, bounded, written by a worker thread */
            return 0;
        }
    }
    return -1;
}

/* True if every pixel's colour bytes are zero (alpha ignored: a black pixel may carry alpha 0xff). A surface the guest GPU never drew into stays all-zero. */
static int bgra_all_black(const uint8_t *px, uint32_t w, uint32_t h) {
    const uint64_t *q = (const uint64_t *)(const void *)px;   /* pvg_live_buf comes from malloc/realloc: 8-byte aligned */
    size_t n = (size_t)w * h / 2;                              /* two pixels per word */
    for (size_t i = 0; i < n; i++) if (q[i] & 0x00ffffff00ffffffull) return 0;
    if (((size_t)w * h) & 1) { uint32_t last = ((const uint32_t *)(const void *)px)[(size_t)w * h - 1]; if (last & 0x00ffffffu) return 0; }
    return 1;
}

/* DIAGNOSTIC (log only, no effect on what is shown): why the PVG surface counts as black or not. Once at the first surface and then about every 30 s of calls (the pump asks ~10x/s), it
   logs the surface size, how many pixels have a non-zero colour byte, the first such pixel and its value, and the largest colour byte. "boot-display-fallback-v2" also tells which build is running. */
static void display_diag(const uint8_t *px, uint32_t w, uint32_t h) {
    static unsigned calls;
    if (calls++ % 300) return;
    size_t n = (size_t)w * h, nz = 0, first = (size_t)-1;
    uint32_t firstv = 0, maxc = 0;
    const uint32_t *p = (const uint32_t *)(const void *)px;
    for (size_t i = 0; i < n; i++) {
        uint32_t v = p[i] & 0x00ffffffu;
        if (!v) continue;
        if (nz++ == 0) { first = i; firstv = p[i]; }
        uint32_t m = v & 0xff; if (((v >> 8) & 0xff) > m) m = (v >> 8) & 0xff; if (((v >> 16) & 0xff) > m) m = (v >> 16) & 0xff;
        if (m > maxc) maxc = m;
    }
    fprintf(stderr, "hengevm: display: boot-display-fallback-v2 surface %ux%u nonzero_pixels=%zu first=%zd (x=%zu y=%zu) first_value=0x%08x max_colour_byte=%u\n",
            w, h, nz, first == (size_t)-1 ? (ssize_t)-1 : (ssize_t)first, w ? (first == (size_t)-1 ? 0 : first % w) : 0, w ? (first == (size_t)-1 ? 0 : first / w) : 0, firstv, maxc);
}

/* DIAGNOSTIC (files only, no effect on what is shown): full-resolution frames as uncompressed PNGs next to the GPU dump (the folder the start dialog passes in LAGFX_ARM64_DUMP_DIR;
   nothing is written when it is not set). Two kinds, named so they cannot be mixed up:
     g7_frame_boot_args_first_<W>x<H>.png        the boot_args framebuffer (what XNU's boot_args points at), saved the first time it is found: as early as the engine can see it
     g7_frame_pvg_surface_<n>_t<S>s_<W>x<H>.png  the guest's PVG surface (hv_pvg_lite_live_surface_bgra), n = 0 first frame, 1..3 the first frame seen at or after +10 s, +30 s, +60 s after the first
                                                  one, and ..._last_... = the newest one when the runner stops (hv_vm_save_last_frame). (g7_frame_pvg_* for a real GPU frame, which Android never has.)
     g7_frame_pvg_surface_chg_<n>_v<runMs>_p<pvgMs>_s<swap>_m<mapping>_<W>x<H>.png  CHANGE SERIES: saved when the picture differs clearly from the last SAVED picture of any series (a 32x18 luma grid,
                                                  evaluated at most every 500 ms); v = ms since the runner process started, p = ms since the first PVG frame, s = swap count, m = mapping id of the last swap.
   BOUNDS: at most FRAME_MAX_FILES files and FRAME_MAX_BYTES of PNG in a run, no frame over FRAME_MAX_PX pixels, at most FRAME_MAX_INFLIGHT writers at a time.
   THREADS: the caller (the runner's frame pump, never a vCPU or the GPU thread) only copies the pixels (a memcpy, a few ms, a handful of times per run); the PNG encoding and the file write run on a
   short-lived worker thread. Stored deflate blocks, so no compression library is needed; written as .part and renamed, so a killed process never leaves a half file under the final name. */
/* FRAME-FILES-BEGIN (tools/g7-frames-test.sh compiles exactly this region on its own) */
#define FRAME_MAX_FILES 16   /* 6 before the boot-fb probe added two (first change, ~10 s), 8 before the g7-fb0 early observation added up to three */
#define FRAME_MAX_PX (4u << 20)
#define FRAME_MAX_BYTES (128u << 20)
#define FRAME_MAX_INFLIGHT 2
static uint32_t png_crc_table[256];
static void png_crc_init(void) {
    if (png_crc_table[1]) return;
    for (uint32_t n = 0; n < 256; n++) { uint32_t c = n; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; png_crc_table[n] = c; }
}
static uint32_t png_crc(uint32_t crc, const uint8_t *b, size_t n) { crc = ~crc; while (n--) crc = png_crc_table[(crc ^ *b++) & 0xff] ^ (crc >> 8); return ~crc; }
static void png_be32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24), o[1] = (uint8_t)(v >> 16), o[2] = (uint8_t)(v >> 8), o[3] = (uint8_t)v; }
static int png_chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n) {
    uint8_t h[8]; png_be32(h, n); memcpy(h + 4, type, 4);
    uint32_t c = png_crc(0, h + 4, 4); c = png_crc(c, data, n);
    uint8_t t[4]; png_be32(t, c);
    return fwrite(h, 1, 8, f) == 8 && (n == 0 || fwrite(data, 1, n, f) == n) && fwrite(t, 1, 4, f) == 4;
}
/* Writes bgra (w x h, tightly packed) as an RGB PNG with stored deflate blocks, streaming: no second copy of the picture is made. 1 ok. */
static int png_write_stored(FILE *f, const uint8_t *bgra, uint32_t w, uint32_t h) {
    const size_t rowlen = 1 + (size_t)w * 3, raw_n = (size_t)h * rowlen, nblk = (raw_n + 65534) / 65535, zn = 2 + raw_n + nblk * 5 + 4;
    uint8_t *blk = malloc(65535);
    if (!blk) return 0;
    png_crc_init();
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    uint8_t ihdr[13]; png_be32(ihdr, w); png_be32(ihdr + 4, h); ihdr[8] = 8, ihdr[9] = 2, ihdr[10] = 0, ihdr[11] = 0, ihdr[12] = 0;
    int ok = fwrite(sig, 1, 8, f) == 8 && png_chunk(f, "IHDR", ihdr, 13);
    uint8_t hd[8]; png_be32(hd, (uint32_t)zn); memcpy(hd + 4, "IDAT", 4);
    uint32_t crc = png_crc(0, hd + 4, 4), a = 1, b = 0;
    ok = ok && fwrite(hd, 1, 8, f) == 8;
#define EMIT(p, n) do { if (ok) { ok = fwrite((p), 1, (n), f) == (n); crc = png_crc(crc, (p), (n)); } } while (0)
    { static const uint8_t zh[2] = { 0x78, 0x01 }; EMIT(zh, 2); }
    size_t y = 0, c = 0, x = 0; int ch = 0;   /* the cursor into the raw scanlines: row, column in the raw row (0 = filter byte), pixel, colour channel */
    for (size_t off = 0; off < raw_n && ok; off += 65535) {
        size_t n = raw_n - off < 65535 ? raw_n - off : 65535;
        uint8_t bh[5] = { off + n >= raw_n ? 1 : 0, (uint8_t)n, (uint8_t)(n >> 8), (uint8_t)~n, (uint8_t)(~n >> 8) };
        EMIT(bh, 5);
        for (size_t i = 0; i < n; i++) {
            uint8_t v;
            if (c == 0) { v = 0; c = 1; x = 0; ch = 0; }
            else { v = bgra[(y * w + x) * 4 + (size_t)(2 - ch)]; if (++ch == 3) { ch = 0; x++; } if (++c == rowlen) { c = 0; y++; } }
            blk[i] = v; a = (a + v) % 65521u; b = (b + a) % 65521u;
        }
        EMIT(blk, n);
    }
    uint8_t ad[4]; png_be32(ad, (b << 16) | a); EMIT(ad, 4);
#undef EMIT
    uint8_t t[4]; png_be32(t, crc);
    ok = ok && fwrite(t, 1, 4, f) == 4 && png_chunk(f, "IEND", NULL, 0);
    free(blk);
    return ok;
}

/* CHANGE SERIES helpers (pure; tools/g7-frames-test.sh tests them). A coarse luma grid of the visible pixels (CHG_GW x CHG_GH cell means, at most 8x8 samples per cell) and two measures between two grids: the mean
   absolute difference (x100) and the number of cells that moved by CHG_CELL_DELTA levels or more. A picture is "significantly changed" at MAD >= 1.00 level or >= CHG_BIG_CELLS big cells. */
#define CHG_GW 32
#define CHG_GH 18
#define CHG_CELLS (CHG_GW * CHG_GH)
#define CHG_CELL_DELTA 24
#define CHG_BIG_CELLS 6
#define CHG_MAD_X100 100
#define CHG_MAX_FILES 40u
#define CHG_MAX_BYTES (160u << 20)
#define CHG_EVAL_MS 500
static void frame_grid(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride, uint8_t *g) {
    for (int cy = 0; cy < CHG_GH; cy++) for (int cx = 0; cx < CHG_GW; cx++) {
        uint32_t x0 = (uint32_t)((uint64_t)cx * w / CHG_GW), x1 = (uint32_t)((uint64_t)(cx + 1) * w / CHG_GW), y0 = (uint32_t)((uint64_t)cy * h / CHG_GH), y1 = (uint32_t)((uint64_t)(cy + 1) * h / CHG_GH);
        uint32_t sx = x1 - x0 > 8 ? (x1 - x0) / 8 : 1, sy = y1 - y0 > 8 ? (y1 - y0) / 8 : 1; uint64_t sum = 0, n = 0;
        for (uint32_t y = y0; y < y1; y += sy) for (uint32_t x = x0; x < x1; x += sx) { const uint8_t *p = px + (size_t)y * stride + (size_t)x * 4; sum += (uint64_t)(p[2] * 54u + p[1] * 183u + p[0] * 19u) >> 8; n++; }
        g[cy * CHG_GW + cx] = n ? (uint8_t)(sum / n) : 0;
    }
}
static unsigned frame_grid_mad_x100(const uint8_t *a, const uint8_t *b) { unsigned long s = 0; for (int i = 0; i < CHG_CELLS; i++) s += (unsigned long)(a[i] > b[i] ? a[i] - b[i] : b[i] - a[i]); return (unsigned)(s * 100 / CHG_CELLS); }
static unsigned frame_grid_big_cells(const uint8_t *a, const uint8_t *b) { unsigned c = 0; for (int i = 0; i < CHG_CELLS; i++) if ((a[i] > b[i] ? a[i] - b[i] : b[i] - a[i]) >= CHG_CELL_DELTA) c++; return c; }
static int frame_change_significant(const uint8_t *a, const uint8_t *b) { return frame_grid_mad_x100(a, b) >= CHG_MAD_X100 || frame_grid_big_cells(a, b) >= CHG_BIG_CELLS; }
/* Minimum time between two change saves: 0.5 s for the first 10, 3 s up to 25, then 10 s, so an animation cannot use the whole budget early. */
static unsigned frame_chg_gap_ms(unsigned saved) { return saved < 10 ? 500u : saved < 25 ? 3000u : 10000u; }
/* Seconds since boot at which a process started, from the text of /proc/<pid>/stat (field 22 in clock ticks, after the last ')' of the command name); -1 when it cannot be read. */
static double frame_parse_start_s(const char *stat, long hz) {
    const char *p = stat ? strrchr(stat, ')') : NULL; if (!p || hz <= 0) return -1;
    p++; for (int f = 3; f < 22; f++) { while (*p == ' ') p++; if (!*p) return -1; while (*p && *p != ' ') p++; }
    while (*p == ' ') p++;
    char *e; unsigned long long t = strtoull(p, &e, 10); return e == p ? -1 : (double)t / (double)hz;
}
static _Atomic unsigned frame_chg_files;
static _Atomic uint64_t frame_chg_bytes;

typedef struct { char path[640], label[96]; uint8_t *bgra; uint32_t w, h; size_t est; } FrameJob;
static _Atomic int frame_inflight;
static _Atomic unsigned frame_files;
static _Atomic uint64_t frame_bytes;
static void *frame_worker(void *arg) {
    FrameJob *j = arg;
    char part[sizeof j->path + 8]; snprintf(part, sizeof part, "%s.part", j->path);
    FILE *f = fopen(part, "wb");
    int ok = 0;
    if (f) { ok = png_write_stored(f, j->bgra, j->w, j->h); ok = (fclose(f) == 0) && ok; }
    if (ok) ok = rename(part, j->path) == 0;
    if (!ok) remove(part);
    fprintf(stderr, "hengevm: display: frame file %s src=%ux%u %s %s\n", j->label, j->w, j->h, ok ? "saved" : "FAILED", j->path);
    free(j->bgra); free(j);
    atomic_fetch_sub(&frame_inflight, 1);
    return NULL;
}
/* EARLY SERIES (diagnostic, only with the dump folder): the first seconds after the first PVG frame, where a window that moves is on screen only briefly. A frame is due at +0.5, +1, +2, +3 and +5 s after the first one;
   one that is pixel-identical to the last SAVED early frame is skipped (its slot is spent, the log says so). Pure helpers here so tools/g7-frames-test.sh can test them. */
#define EARLY_N 5
static const double early_at[EARLY_N] = { 0.5, 1.0, 2.0, 3.0, 5.0 };
static int early_due(double since, unsigned next) { return next < EARLY_N && since >= early_at[next]; }
/* FNV-1a 64 over the visible pixels only (w*4 bytes of every row; padding after a row is not part of the picture). */
static uint64_t frame_hash64(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride) {
    uint64_t v = 1469598103934665603ull;
    for (uint32_t y = 0; y < h; y++) { const uint8_t *r = px + (size_t)y * stride; for (uint32_t i = 0; i < w * 4u; i++) { v ^= r[i]; v *= 1099511628211ull; } }
    return v;
}
/* Starts one save. Returns 1 started, 0 not now (the writers are busy: the caller may try again), -1 never (no folder, or a bound reached: counted as spent by the caller). stride in bytes. */
static int frame_save_ex(const char *tag, const char *label, const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride, int chg) {
    const char *dir = getenv("LAGFX_ARM64_DUMP_DIR");
    if (!dir || !*dir || !px || !w || !h || (uint64_t)w * h > FRAME_MAX_PX || stride < w * 4u) return -1;
    size_t est = (size_t)h * (1 + (size_t)w * 3) + 200;
    if (chg) { if (atomic_load(&frame_chg_files) >= CHG_MAX_FILES || atomic_load(&frame_chg_bytes) + est > CHG_MAX_BYTES) { fprintf(stderr, "hengevm: display: frame file %s src=%ux%u NOT saved (change-series bound: %u files / %u MiB per run)\n", label, w, h, CHG_MAX_FILES, CHG_MAX_BYTES >> 20); return -1; } }
    else if (atomic_load(&frame_files) >= FRAME_MAX_FILES || atomic_load(&frame_bytes) + est > FRAME_MAX_BYTES) { fprintf(stderr, "hengevm: display: frame file %s src=%ux%u NOT saved (bound: %u files / %u MiB per run)\n", label, w, h, FRAME_MAX_FILES, FRAME_MAX_BYTES >> 20); return -1; }
    if (atomic_load(&frame_inflight) >= FRAME_MAX_INFLIGHT) return 0;
    FrameJob *j = calloc(1, sizeof *j);
    uint8_t *copy = malloc((size_t)w * h * 4);
    if (!j || !copy) { free(j); free(copy); return 0; }
    for (uint32_t y = 0; y < h; y++) memcpy(copy + (size_t)y * w * 4, px + (size_t)y * stride, (size_t)w * 4);
    j->bgra = copy; j->w = w; j->h = h; j->est = est;
    snprintf(j->label, sizeof j->label, "%s", label);
    snprintf(j->path, sizeof j->path, "%s/g7_frame_%s_%ux%u.png", dir, tag, w, h);
    atomic_fetch_add(&frame_inflight, 1);
    pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &at, frame_worker, j);
    pthread_attr_destroy(&at);
    if (rc != 0) { atomic_fetch_sub(&frame_inflight, 1); free(copy); free(j); return 0; }
    if (chg) { atomic_fetch_add(&frame_chg_files, 1); atomic_fetch_add(&frame_chg_bytes, est); } else { atomic_fetch_add(&frame_files, 1); atomic_fetch_add(&frame_bytes, est); }
    return 1;
}
static int frame_save_async(const char *tag, const char *label, const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride) { return frame_save_ex(tag, label, px, w, h, stride, 0); }
/* Waits (at most about 10 s) until every started save has finished: a process that exits first would lose the file being written. */
void hv_vm_frames_flush(void) {
    for (int i = 0; i < 1000 && atomic_load(&frame_inflight) > 0; i++) usleep(10000);
}

/* FRAME-FILES-END */
static double frame_mono(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }
/* The boot_args framebuffer, once: the first time it is found (the logo may not be drawn yet; the PVG series below is the later evidence). */
static void frame_boot_args_first(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride) {
    static int done;
    if (done) return;
    int r = frame_save_async("boot_args_first", "boot_args(first)", px, w, h, stride);
    if (r != 0) done = 1;   /* 0 = writers busy: try again at the next call */
}
/* The PVG surface time series: first frame, then the first frame at or after +10 s, +30 s, +60 s. */
static double pvg_t0; static unsigned pvg_next;
static uint8_t chg_base[CHG_CELLS]; static uint32_t chg_base_w, chg_base_h; static int chg_have, chg_off, chg_checked; static unsigned chg_n; static double chg_last_eval, chg_last_save;
static void chg_note_saved(const uint8_t *px, uint32_t w, uint32_t h);
static const double pvg_at[4] = { 0, 10, 30, 60 };
static void frame_pvg_series(const char *kind, const uint8_t *px, uint32_t w, uint32_t h) {
    double t = frame_mono();
    if (pvg_t0 == 0) pvg_t0 = t;
    if (pvg_next >= 4 || t - pvg_t0 < pvg_at[pvg_next]) return;
    char tag[96], label[96]; unsigned n = pvg_next;
    snprintf(tag, sizeof tag, "%s_%u_t%us", kind, n, (unsigned)(t - pvg_t0));
    snprintf(label, sizeof label, "%s(%u, +%.1fs)", kind, n, t - pvg_t0);
    int r = frame_save_async(tag, label, px, w, h, w * 4u);
    if (r != 0) pvg_next++;
    if (r == 1) chg_note_saved(px, w, h);
}
/* Early frames: the file name carries the milliseconds since the first frame, the log line the CLOCK_MONOTONIC time and the swap count at the moment of the copy (the same clock as mono_ms in the capture index), so a picture can be tied to the draws around it. */
static unsigned early_next; static uint64_t early_last; static int early_have;
static void frame_early_series(const uint8_t *px, uint32_t w, uint32_t h, unsigned long long swaps) {
    if (!pvg_t0 || !early_due(frame_mono() - pvg_t0, early_next)) return;
    double t = frame_mono(); uint64_t hv = frame_hash64(px, w, h, w * 4u);
    if (early_have && hv == early_last) { fprintf(stderr, "hengevm: display: early frame %u (+%.2fs mono=%.3f swap=%llu) identical to the last saved one: not saved\n", early_next, t - pvg_t0, t, swaps); early_next++; return; }
    char tag[96], label[128]; snprintf(tag, sizeof tag, "pvg_surface_early_%u_t%04ums", early_next, (unsigned)((t - pvg_t0) * 1000.0));
    snprintf(label, sizeof label, "pvg_surface(early %u, +%.2fs mono=%.3f swap=%llu)", early_next, t - pvg_t0, t, swaps);
    int r = frame_save_async(tag, label, px, w, h, w * 4u);
    if (r != 0) { early_next++; if (r == 1) { early_last = hv; early_have = 1; chg_note_saved(px, w, h); } }
}
/* The run clock of the change series: milliseconds since THIS PROCESS started (from /proc/self/stat and CLOCK_BOOTTIME, so it needs no hook in the start path); the app's "elapsed" display counts from just
   before it spawned the process, so the two agree to within about a second. Falls back to the first call when /proc cannot be read. */
static double frame_run_t0_mono(void) {
    static double t0;
    if (t0 != 0) return t0;
    double now = frame_mono(); t0 = now;
    FILE *f = fopen("/proc/self/stat", "r");
    if (f) {
        char buf[1024]; size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[n] = 0;
        double st = frame_parse_start_s(buf, sysconf(_SC_CLK_TCK)); struct timespec bt;
#ifdef CLOCK_BOOTTIME
        if (st >= 0 && clock_gettime(CLOCK_BOOTTIME, &bt) == 0) { double age = bt.tv_sec + bt.tv_nsec * 1e-9 - st; if (age >= 0 && age < 86400.0 * 30) t0 = now - age; }
#else
        (void)st; (void)bt;
#endif
    }
    return t0;
}
/* CHANGE SERIES: a picture that differs clearly from the last SAVED picture (of any series) is saved too, so a screen that appears and goes away between the fixed times (+10/+30/+60 s) is not missed.
   Cost: at most every CHG_EVAL_MS one 32x18 grid (about 40000 pixel reads), never a full-surface pass; a save needs a clear change (frame_change_significant), the spacing of frame_chg_gap_ms and room in the
   change-series budget (CHG_MAX_FILES files / CHG_MAX_BYTES, counted apart from the other series). */
static void chg_note_saved(const uint8_t *px, uint32_t w, uint32_t h) { frame_grid(px, w, h, w * 4u, chg_base); chg_base_w = w; chg_base_h = h; chg_have = 1; }
static void frame_change_series(const uint8_t *px, uint32_t w, uint32_t h, unsigned long long swaps, unsigned long long mapping) {
    if (chg_off) return;
    if (!chg_checked) { chg_checked = 1; const char *d = getenv("LAGFX_ARM64_DUMP_DIR"); if (!d || !*d) chg_off = 1; }   /* capture option off (no dump folder): decided once, then this function is one load and a return */
    if (chg_off || !pvg_t0) return;
    double t = frame_mono();
    if (chg_have && t - chg_last_eval < CHG_EVAL_MS / 1000.0) return;
    chg_last_eval = t;
    if (!chg_have) { chg_note_saved(px, w, h); return; }   /* nothing saved yet (a dump folder was set but the first save is still pending): the first picture is the baseline */
    if (chg_n > 0 && (t - chg_last_save) * 1000.0 < frame_chg_gap_ms(chg_n)) return;
    uint8_t g[CHG_CELLS]; frame_grid(px, w, h, w * 4u, g);
    if (w == chg_base_w && h == chg_base_h && !frame_change_significant(g, chg_base)) return;
    double t0 = frame_run_t0_mono();
    char tag[160], label[128];
    snprintf(tag, sizeof tag, "pvg_surface_chg_%02u_v%07llu_p%07llu_s%llu_m%llu", chg_n, (unsigned long long)((t - t0) * 1000.0), (unsigned long long)((t - pvg_t0) * 1000.0), swaps, mapping);
    snprintf(label, sizeof label, "pvg_surface(change %u, run %.2fs, pvg +%.2fs, swap=%llu mapping=%llu)", chg_n, t - t0, t - pvg_t0, swaps, mapping);
    int r = frame_save_ex(tag, label, px, w, h, w * 4u, 1);
    if (r == 1) { chg_n++; chg_last_save = t; memcpy(chg_base, g, sizeof g); chg_base_w = w; chg_base_h = h; }
    else if (r < 0) chg_off = 1;   /* no folder, or the change-series budget is spent */
}
static HvFbpState fbp;
static int fbp_png_first_pending, fbp_png_10s_pending, fbp_caps_said, fbp_final_done;
static const uint8_t *fbp_last_px; static uint32_t fbp_last_w, fbp_last_h, fbp_last_row;   /* the last valid boot framebuffer (a pointer into guest RAM, never freed) */
/* The newest PVG surface the pump read, saved as "..._last_..." (the runner calls it after it closed the display, before it stops the machine). Nothing if no PVG surface was ever read or no folder is set. */
void hv_vm_save_last_frame(void) {
    if (!fbp_final_done && fbp_last_px) {   /* g7-boot-fb kind=final: the state at VM stop (read-only) */
        char line[1024]; fbp_final_done = 1;
        if (hv_fbp_final(&fbp, frame_mono(), fbp_last_px, fbp_last_w, fbp_last_h, fbp_last_row, line, sizeof line)) fprintf(stderr, "%s\n", line);
    }
    if (!pvg_t0 || !pvg_live_buf || !pvg_last_w || !pvg_last_h) return;
    char tag[96], label[96]; double t = frame_mono() - pvg_t0;
    snprintf(tag, sizeof tag, "pvg_surface_last_t%us", (unsigned)t);
    snprintf(label, sizeof label, "pvg_surface(last, +%.1fs)", t);
    (void)frame_save_async(tag, label, pvg_live_buf, pvg_last_w, pvg_last_h, pvg_last_w * 4u);
}


/* DIAGNOSTIC (log lines "g7-boot-fb:" + at most two PNGs, no effect on what the guest or the display sees): where the boot framebuffer lives and whether anything is drawn into it.
   Line formats and caps: host/g7_fbprobe.h. It has its OWN relaxed scan of guest RAM (header + virtBase/physBase/memSize only, no Video checks) so that boot_args whose Video fields are zero or odd are still
   reported (the display path's boot_args_display() would skip them silently). Only reads guest RAM, from the display pump thread, at most once per 2 s (the scan: the first GiB at 16 KiB steps, as the display scan). */
static void g7_fbp_say(const char *line) { fprintf(stderr, "%s\n", line); }
static _Atomic int g_last_display_src = -1;   /* the id of the last source g7_fbp_src named (0 pvg_frame, 1 surface read, 2 surface non-black = shown, 3 surface black, 4 none, 5 boot_args shown); one relaxed store, read by the staged frame capture */
int hv_vm_last_display_src(void) { return atomic_load_explicit(&g_last_display_src, memory_order_relaxed); }
static void g7_fbp_src(unsigned id, const char *word, uint32_t w, uint32_t h) {
    char line[160];
    atomic_store_explicit(&g_last_display_src, (int)id, memory_order_relaxed);
    if (hv_fbp_src(&fbp, frame_mono(), id, word, w, h, line, sizeof line)) g7_fbp_say(line);
}
static void g7_boot_fb_tick(void) {
    static uint64_t found; static int have; static double last_scan; static uint64_t vid[6]; static int bl;
    uint8_t *ram = board.ram; uint64_t size = board.ram_size;
    if (!ram) return;
    double now = frame_mono();
    if (!have) {
        if (last_scan != 0 && now - last_scan < HV_FBP_PERIOD_S) return;
        last_scan = now;
        uint64_t limit = size < (1ull << 30) ? size : 1ull << 30;
        for (uint64_t off = 0; off + 0x1000 <= limit && !have; off += 0x4000) {
            const uint64_t *q = (const uint64_t *)(ram + off); const uint16_t *h = (const uint16_t *)(ram + off);
            if (h[0] < 2 || h[0] > 3 || h[1] < 1 || h[1] > 3) continue;
            if (q[1] >> 40 != 0xfffffe || q[2] < VMAPPLE_MEM || q[2] >= VMAPPLE_MEM + size || q[3] == 0 || q[3] > size) continue;
            found = off; have = 1;
        }
        if (!have) {
            if (fbp.scan_lines < HV_FBP_MAX_SCAN_LINES) { fbp.scan_lines++; if (fbp.t0 == 0) fbp.t0 = now; fprintf(stderr, "g7-boot-fb: scan none t=%.1fs\n", now - fbp.t0); }
            return;
        }
    }
    const uint64_t *q = (const uint64_t *)(ram + found);
    if (bl < 4 && (bl == 0 || memcmp(vid, q + 5, sizeof vid) != 0)) {   /* once, and again if the Video words change (at most 4 lines) */
        char line[512]; memcpy(vid, q + 5, sizeof vid); bl++;
        hv_fbp_boot_args_line(line, sizeof line, found, (const uint16_t *)(ram + found), q, VMAPPLE_MEM, size);
        g7_fbp_say(line);
    }
    {   /* log only: the kernel command line and device-tree words of that page (at most 4 lines: once, again if the text changes) */
        static uint64_t cl_hash; static int cl_lines;
        uint64_t hsh = 1469598103934665603ull;
        for (unsigned i = 0; i < 1132u; i++) hsh = (hsh ^ ram[found + i]) * 1099511628211ull;
        if (cl_lines < 4 && hsh != cl_hash && size - found >= 0x1000) {
            char cl[900]; cl_hash = hsh; cl_lines++;
            hv_fbp_cmdline_line(cl, sizeof cl, ram + found, 0x1000);
            g7_fbp_say(cl);
        }
    }
    uint64_t base = q[5], row = q[7], w = q[8], hh = q[9];
    if (strcmp(hv_fbp_video_check(q, VMAPPLE_MEM, size), "ok") != 0 || row > 0xffffffffu) return;
    const uint8_t *px = ram + (base - VMAPPLE_MEM);
    char line[1024]; int chg = 0, t10 = 0;
    fbp_last_px = px; fbp_last_w = (uint32_t)w; fbp_last_h = (uint32_t)hh; fbp_last_row = (uint32_t)row;
    if (hv_fbp_tick(&fbp, now, px, (uint32_t)w, (uint32_t)hh, (uint32_t)row, line, sizeof line, &chg, &t10)) {
        if (!fbp_caps_said) {   /* the PNG bounds are stated in the first line */
            fbp_caps_said = 1;
            const char *dir = getenv("LAGFX_ARM64_DUMP_DIR");
            size_t n = strlen(line);
            snprintf(line + n, sizeof line - n, " png: dump_dir=%s boot_fb_pngs=2(first change, ~10s) caps: max_files=%u(all frame kinds) max_bytes=%uMiB max_px=%u", dir && *dir ? "set" : "NOT set (no PNG)", FRAME_MAX_FILES, FRAME_MAX_BYTES >> 20, FRAME_MAX_PX);
        }
        g7_fbp_say(line);
        if (chg) fbp_png_first_pending = 1;
        if (t10) fbp_png_10s_pending = 1;
    }
    if (fbp_png_first_pending && frame_save_async("boot_fb_first_change", "boot_fb(first change)", px, (uint32_t)w, (uint32_t)hh, (uint32_t)row) != 0) fbp_png_first_pending = 0;
    if (fbp_png_10s_pending && frame_save_async("boot_fb_t10s", "boot_fb(~10s)", px, (uint32_t)w, (uint32_t)hh, (uint32_t)row) != 0) fbp_png_10s_pending = 0;
}

/* F1 (research/g7-hjit2): early boot-framebuffer observation, log lines "g7-fb0:" (format: host/g7_fb0.h) plus at most 3 dumps. Runs ONLY when the environment says G7_FB0=1 (the g7exec start dialog sets it; every other
   runner has no such thread). A detached thread of its own (never a vCPU, never the display pump): from the VM start, every HV_FB0_PERIOD_MS for HV_FB0_SECONDS, then it ends. It only READS guest RAM: the boot_args
   Video words when a boot_args page has appeared (same relaxed scan as g7_boot_fb_tick, once per second until found), else the fixed carveout window at HV_FB0_DEFAULT_BASE. No lock is taken, nothing is written to the guest. */
static void g7_fb0_dump(int n, int why, double t, int src, const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride, uint64_t winbytes) {
    const char *dir = getenv("LAGFX_ARM64_DUMP_DIR");
    char tag[64]; snprintf(tag, sizeof tag, "fb0_%d_%s_t%ums", n, why == 1 ? "first_nz" : "big_change", (unsigned)(t * 1000));
    if (!dir || !*dir) { fprintf(stderr, "g7-fb0: dump %s NOT saved (no dump folder: LAGFX_ARM64_DUMP_DIR is not set; enable the shader/pipeline dump on the start dialog)\n", tag); return; }
    if (src == 2) {
        int rc = 0; for (int k = 0; k < 5 && (rc = frame_save_async(tag, tag, px, w, h, stride)) == 0; k++) usleep(40000);
        fprintf(stderr, "g7-fb0: dump %s png %s\n", tag, rc == 1 ? "started" : "NOT saved (bound or no memory)");
        return;
    }
    size_t len = winbytes < HV_FB0_RAW_DUMP_MAX ? (size_t)winbytes : HV_FB0_RAW_DUMP_MAX;
    uint8_t *copy = malloc(len); char path[600], part[620];
    if (!copy) return;
    memcpy(copy, px, len);
    snprintf(path, sizeof path, "%s/g7_%s_raw%zuB.bin", dir, tag, len); snprintf(part, sizeof part, "%s.part", path);
    FILE *f = fopen(part, "wb"); int ok = f && fwrite(copy, 1, len, f) == len; if (f && fclose(f) != 0) ok = 0;
    if (ok) ok = rename(part, path) == 0; else if (f) remove(part);
    fprintf(stderr, "g7-fb0: dump %s raw %zu bytes %s\n", tag, len, ok ? "saved" : "NOT saved");
    free(copy);
}
static void *g7_fb0_thread(void *unused) {
    (void)unused;
    HvFb0State st; hv_fb0_init(&st);
    char line[700]; hv_fb0_start_line(line, sizeof line); fprintf(stderr, "%s\n", line);
    double t0 = frame_mono(), total = 0, mx = 0, last_scan = -10;
    uint64_t found = 0; int have = 0, said_bargs = 0, said_nowin = 0;
    for (;;) {
        double t = frame_mono() - t0;
        if (t > HV_FB0_SECONDS) break;
        uint8_t *ram = board.ram; uint64_t size = board.ram_size;
        if (ram) {
            if (!have && t - last_scan >= 1.0) {
                last_scan = t;
                uint64_t limit = size < (1ull << 30) ? size : 1ull << 30;
                for (uint64_t off = 0; off + 0x1000 <= limit && !have; off += 0x4000) {
                    const uint64_t *q = (const uint64_t *)(ram + off); const uint16_t *h = (const uint16_t *)(ram + off);
                    if (h[0] < 2 || h[0] > 3 || h[1] < 1 || h[1] > 3) continue;
                    if (q[1] >> 40 != 0xfffffe || q[2] < VMAPPLE_MEM || q[2] >= VMAPPLE_MEM + size || q[3] == 0 || q[3] > size) continue;
                    if (strcmp(hv_fbp_video_check(q, VMAPPLE_MEM, size), "ok") != 0) continue;
                    found = off; have = 1;
                }
            }
            int src = 1; uint64_t base = HV_FB0_DEFAULT_BASE; uint32_t w = 0, h = 0, row = 0;
            if (have) {
                const uint64_t *q = (const uint64_t *)(ram + found);
                if (strcmp(hv_fbp_video_check(q, VMAPPLE_MEM, size), "ok") == 0 && q[7] <= 0xffffffffull) { src = 2; base = q[5]; w = (uint32_t)q[8]; h = (uint32_t)q[9]; row = (uint32_t)q[7]; }
            }
            uint64_t winbytes = src == 2 ? (uint64_t)row * h : HV_FB0_DEFAULT_WINDOW;
            if (base < VMAPPLE_MEM || base - VMAPPLE_MEM >= size) winbytes = 0;
            else if (base - VMAPPLE_MEM + winbytes > size) winbytes = size - (base - VMAPPLE_MEM);
            if (winbytes < 4096) { if (!said_nowin) { said_nowin = 1; fprintf(stderr, "g7-fb0: t=%.2fs no window (base %#llx is outside guest RAM %#llx+%#llx)\n", t, (unsigned long long)base, (unsigned long long)VMAPPLE_MEM, (unsigned long long)size); } }
            else {
                if (src == 2 && !said_bargs) { said_bargs = 1; fprintf(stderr, "g7-fb0: boot_args t=%.2fs base=%#llx w=%u h=%u row=%u\n", t, (unsigned long long)base, w, h, row); }
                const uint8_t *px = ram + (base - VMAPPLE_MEM);
                HvFb0Sample s; double c0 = frame_mono();
                if (src == 2) hv_fb0_scan(px, w, h, row, &s); else hv_fb0_scan(px, (uint32_t)(winbytes / 4), 1, (uint32_t)winbytes, &s);
                double ms = (frame_mono() - c0) * 1000; total += ms; if (ms > mx) mx = ms;
                int dump = 0;
                if (hv_fb0_step(&st, t, &s, src, base, w, h, line, sizeof line, &dump)) fprintf(stderr, "%s\n", line);
                if (dump) g7_fb0_dump(st.dumps, dump, t, src, px, w, h, row, winbytes);
            }
        }
        usleep(HV_FB0_PERIOD_MS * 1000);
    }
    hv_fb0_end_line(&st, frame_mono() - t0, total, mx, line, sizeof line); fprintf(stderr, "%s\n", line);
    return NULL;
}
static void g7_fb0_maybe_start(void) {
    const char *e = getenv("G7_FB0");
    if (!e || strcmp(e, "1") != 0) return;
    pthread_t th; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, g7_fb0_thread, NULL) != 0) fprintf(stderr, "g7-fb0: sampler thread did not start (diagnostic only; the VM is unaffected)\n");
    pthread_attr_destroy(&at);
}

int hv_vm_capture_stage_c(uint8_t **raw, size_t *raw_cap, uint8_t *bgra, size_t bgra_cap, struct HvPvgCapMeta *m, size_t *need) {
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    return pvg ? hv_pvg_lite_capture(pvg, raw, raw_cap, bgra, bgra_cap, m, need) : -1;
}
int hv_vm_capture_boot_args(HvBootDisplay *d) {
    if (!atomic_load_explicit(&display_pvg, memory_order_acquire)) return -1;
    return boot_args_display(d) == 0 ? 0 : -1;
}

static int boot_args_pic(void *ctx, HvDsPic *out) { (void)out; return boot_args_display((HvBootDisplay *)ctx); }
int hv_vm_boot_display(HvBootDisplay *d) {
    /* What the guest's GPU has drawn, once it has drawn anything. */
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    if (!pvg) return -1;
    if (pvg_surface_fallback) g7_boot_fb_tick();   /* log only; Android runners (D16) */
    const uint8_t *frame;
    uint32_t fw, fh;
    if (hv_pvg_lite_frame(pvg, &frame, &fw, &fh) == 0) {
        g7_fbp_src(0, "pvg_frame", fw, fh);
        if (pvg_surface_fallback) hv_dp_note_direct(&display_policy, hv_pvg_lite_display_epoch(pvg));   /* a direct GPU frame is a valid PVG picture too (only the runners that use the policy) */
        frame_pvg_series("pvg", frame, fw, fh);
        d->pixels = (uint8_t *)frame;
        d->width = fw, d->height = fh, d->stride = fw * 4, d->source = HV_SCREEN_PVG;
        return 0;
    }
    if (!pvg_surface_fallback) return boot_args_display(d);   /* macOS / iOS / Linux: origin/main's order (GPU frame, then the boot_args framebuffer) */
    /* No real GPU frame (certainly true on Android: host/pvg_metal_stub.c's hv_pvg_metal_frame() always
       returns -1 there) -- try the surface the guest itself last swapped before falling back to the raw
       boot_args scan below. Read-only and bounded exactly like that scan; see hv_pvg_lite_live_surface_bgra()'s
       own comment for the locking/ownership contract that makes this safe to call continuously while the
       guest keeps running. */
    if (!pvg_live_cap) {
        pvg_live_cap = 1920u * 1080u * 4u;
        pvg_live_buf = malloc(pvg_live_cap);
        if (!pvg_live_buf) pvg_live_cap = 0;
    }
    int surf_ok = 0;
    uint32_t surf_w = 0, surf_h = 0;
    unsigned long long surf_gen = hv_pvg_lite_swaps(pvg);   /* sampled before the copy (display_policy.h: fresh vs repeat, counters only) */
    if (pvg_live_buf) {
        uint32_t sw, sh;
        size_t need = 0;
        int rc = hv_pvg_lite_live_surface_bgra(pvg, pvg_live_buf, pvg_live_cap, &sw, &sh, &need);
        if (rc != 0 && need > pvg_live_cap) {
            uint8_t *grown = realloc(pvg_live_buf, need);
            if (grown) {
                pvg_live_buf = grown, pvg_live_cap = need;
                rc = hv_pvg_lite_live_surface_bgra(pvg, pvg_live_buf, pvg_live_cap, &sw, &sh, NULL);
            }
        }
        if (rc != 0) g7_fbp_src(4, "pvg_surface_none", 0, 0);
        if (rc == 0) {
            g7_fbp_src(1, "pvg_surface_read", sw, sh);
            display_diag(pvg_live_buf, sw, sh);
            pvg_last_w = sw; pvg_last_h = sh;
            frame_pvg_series("pvg_surface", pvg_live_buf, sw, sh);
            frame_early_series(pvg_live_buf, sw, sh, surf_gen);
            frame_change_series(pvg_live_buf, sw, sh, surf_gen, hv_pvg_lite_last_mapping(pvg));
            surf_ok = 1, surf_w = sw, surf_h = sh;
        }
    }
    /* Which picture: host/display_policy.h + host/display_select.h (a black frame after a valid PVG picture is the guest's output and is shown; the boot framebuffer is only for before the
       first valid picture or after the guest announced its display again; a read failure hands out no new frame). */
    HvDsIn in = { .pol = &display_policy, .hold = &pvg_hold, .hold_on = hold_enabled(), .gpu_lost = gpu_lost_probe ? gpu_lost_probe() != 0 : 0, .surf_ok = surf_ok, .surf = pvg_live_buf, .sw = surf_w, .sh = surf_h,
                  .gen = surf_gen, .now_ms = (unsigned long long)(frame_mono() * 1000.0), .epoch = hv_pvg_lite_display_epoch(pvg), .filter = scanout_filter, .boot = boot_args_pic, .ctx = d };
    HvDsPic pic;
    int rc2 = hv_display_select(&in, &pic);
    if (pic.changed && display_policy.transitions <= 64)
        fprintf(stderr, "hengevm: display-policy: mono=%.1fs state=%s valid_pvg_seen=%d surface=%s shown=%s hold=%s gpu_lost=%d swap=%llu [%ux%u] epoch=%llu announces=%llu\n", frame_mono(), hv_dp_state_name(display_policy.state), display_policy.valid_seen,
                surf_ok ? (pic.kind == HV_DS_PVG ? "nonblack" : "black_or_other") : "none", ds_kind_name[pic.kind], in.hold_on ? (pvg_hold.valid ? "on" : "on(empty)") : "off", in.gpu_lost, (unsigned long long)surf_gen, (unsigned)surf_w, (unsigned)surf_h, in.epoch, hv_pvg_lite_display_announces(pvg));
    switch (pic.kind) {
        case HV_DS_PVG: g7_fbp_src(2, "pvg_surface_nonblack", surf_w, surf_h); break;
        case HV_DS_PVG_BLACK: g7_fbp_src(3, "pvg_surface_black", surf_w, surf_h); g7_fbp_src(6, "pvg_black_shown", surf_w, surf_h); break;
        case HV_DS_HELD: g7_fbp_src(7, "held_old_picture_shown", pic.w, pic.h); break;
        case HV_DS_BOOT: if (surf_ok) g7_fbp_src(3, "pvg_surface_black", surf_w, surf_h); return 0;   /* boot_args_pic filled d (and named the source) */
        default: return -1;   /* KEEP (a short read failure after a valid picture: the screen keeps what it shows) or no picture at all */
    }
    (void)rc2;
    d->pixels = (uint8_t *)pic.px;
    d->width = pic.w, d->height = pic.h, d->stride = pic.stride, d->source = HV_SCREEN_PVG_SURFACE;
    return 0;
}
/* See the doc comment in vm.h: just reads back the `source` hv_vm_boot_display() itself already filled in,
   rather than re-deriving it from the pixel pointer -- a pointer-range check alone cannot any longer tell
   the GPU frame and the PVG-surface copy apart (host/vm.c's new pvg_live_buf), since neither lives in
   board.ram. */
int hv_vm_boot_display_source(const HvBootDisplay *d) {
    if (!d || !d->pixels || !d->width || !d->height || !d->stride) return HV_SCREEN_NONE;
    return d->source;
}
void hv_vm_set_poll(void (*poll)(void)) { extra_poll = poll; }

/* psci_halt_valid: 0 none, 1 a writer has claimed the slot and may still be filling it (never safe to
   read), 2 complete and published with a RELEASE store (core/exception.c's psci()) -- so this ACQUIRE
   load, on seeing 2, is guaranteed to see every field below too, even from a thread other than the one
   that wrote them (core/machine.h's comment on the field has the cross-CPU reason this matters). */
int hv_vm_engine_fatal(HvVmEngineFatal *out) {
    HvEngineFatal f;
    if (!hv_engfatal_get(&m.engine_fatal, &f)) return 0;
    if (out) {
        out->cpu = f.cpu, out->flags = f.flags, out->gen = f.gen, out->flushes = f.flushes, out->rc = f.rc, out->va = f.va, out->pa = f.pa;
        out->cause_name = f.rc ? hv_translate_err_name(f.rc) : "no block and nothing pending";
    }
    return 1;
}

int hv_vm_psci_halt_info(uint32_t *fn, uint32_t *cpu_index, uint64_t *pc, uint64_t *lr) {
    if (__atomic_load_n(&m.psci_halt_valid, __ATOMIC_ACQUIRE) != 2) return 0;
    if (fn) *fn = m.psci_halt_fn;
    if (cpu_index) *cpu_index = m.psci_halt_cpu;
    if (pc) *pc = m.psci_halt_pc;
    if (lr) *lr = m.psci_halt_lr;
    return 1;
}

int hv_vm_psci_halt_stack(uint64_t *sp, uint64_t *x26, uint64_t *stack, int *n_words) {
    if (__atomic_load_n(&m.psci_halt_valid, __ATOMIC_ACQUIRE) != 2) return 0;
    if (sp) *sp = m.psci_halt_sp;
    if (x26) *x26 = m.psci_halt_x26;
    if (n_words) *n_words = m.psci_halt_stack_words;
    if (stack) for (int i = 0; i < m.psci_halt_stack_words; i++) stack[i] = m.psci_halt_stack[i];
    return 1;
}

/* [C1-4] Android panic-entry probe (host/ui_runner_vm.c): same gate, same ACQUIRE/RELEASE pair, as the two
   accessors above -- see core/machine.h's panic_hits/panic_first/panic_last comment for what this does and does
   not cover (PSCI halts only; 0 hits is a real, reportable result, not a failure). */
int hv_vm_panic_probe(uint32_t *hits, HvPanicHit *first, HvPanicHit *last) {
    if (__atomic_load_n(&m.psci_halt_valid, __ATOMIC_ACQUIRE) != 2) return 0;
    if (hits) *hits = m.panic_hits;
    if (first) *first = m.panic_first;
    if (last) *last = m.panic_last;
    return 1;
}

/* 1 when the guest reported a panic through pvpanic, whatever it did next. Two ways: the first recorded halt reason is HV_HALT_PANIC (event bit 0, "panicked": the machine halts), OR any pvpanic event was written
   at all (board.panic_events != 0). The second matters because XNU reports "crash loaded" (event 2, bit 1), which does not halt the machine; the kernel then ends with a PSCI SYSTEM_RESET, which without this
   check was logged as an ordinary restart (S26 log 2026-12-01: "guest reported a panic (pvpanic event 2)", "rootvp not authenticated", then outcome=restart guest_panic=0). Read-only. */
int hv_vm_guest_panic(void) {
    if (hv_panic_latch_set(&board.panic_events)) return 1;
    for (int i = 0; i < m.ncpus; i++)
        if (m.cpus[i] && __atomic_load_n(&m.cpus[i]->halted, __ATOMIC_ACQUIRE) == HV_HALT_PANIC) return 1;
    return 0;
}

const char *hv_vm_reason_name(int r) {
    switch (r) {
    case HV_EXIT_HALT: return "halt";
    case HV_EXIT_WFI: return "wfi with nothing to wake it";
    case HV_EXIT_UNSUPPORTED: return "unsupported";
    case HV_EXIT_FAULT_LOOP: return "fault on the exception vector";
    default: return "other";
    }
}

/* Host-side device work on CPU 0's thread each tick. */
static void board_poll(void) {
    if (extra_poll) extra_poll();
    if (net_on) hv_net_poll();
}

static int fail(char *err, size_t n, const char *msg) {
    if (err && n) snprintf(err, n, "%s", msg);
    return -1;
}

/* A branch landing where no translation is (an illegal instruction, or a fault
   fetching one): say where, and which direct branches in translated code lead
   there, for a crash report cannot. */
#if defined(__APPLE__) /* the report reads Darwin's ucontext; a host crash report for Linux and Android is separate work */
static struct sigaction prior_ill, prior_bus, prior_segv;
static void on_ill(int sig, siginfo_t *info, void *ctx) {
    ucontext_t *uc = ctx;
    uint64_t pc = uc->uc_mcontext->__ss.__pc, rx = (uint64_t)(uintptr_t)m.jit.base, size = (uint64_t)m.jit.capacity * 4;
    uint64_t used = (uint64_t)m.jit.used * 4;
    int in_rx = pc >= rx && pc < rx + size;
    int fetch = (uint64_t)(uintptr_t)info->si_addr == pc;
    if (sig == SIGILL || in_rx || fetch) {
        fprintf(stderr, "hengevm: signal %d in translated code: pc %llx (rx %llx size %llx used %llx, pc is rx%+lld), full flushes %llu, lr %llx, addr %p\n",
                sig, (unsigned long long)pc, (unsigned long long)rx, (unsigned long long)size, (unsigned long long)used, (long long)(pc - rx),
                (unsigned long long)m.stats.block_flushes, (unsigned long long)uc->uc_mcontext->__ss.__lr, info->si_addr);
        for (int i = 0; i < 29; i++) fprintf(stderr, "x%d=%llx%c", i, (unsigned long long)uc->uc_mcontext->__ss.__x[i], i % 6 == 5 ? '\n' : ' ');
        fprintf(stderr, "\n");
        fprintf(stderr, "sp=%llx ram %llx size %llx\n", (unsigned long long)uc->uc_mcontext->__ss.__sp, (unsigned long long)(uintptr_t)board.ram, (unsigned long long)board.ram_size);
        {
            uint64_t x7 = uc->uc_mcontext->__ss.__x[7], x28 = uc->uc_mcontext->__ss.__x[28];
            if (x7 >= x28 && x7 < x28 + sizeof(HvCpu)) {
                const uint64_t *ent = (const uint64_t *)(uintptr_t)(x7 + 0x500);
                fprintf(stderr, "tlb entry at +%llx:", (unsigned long long)(x7 - x28));
                for (int i = 0; i < 16; i++) fprintf(stderr, " %llx", (unsigned long long)ent[i]);
                fprintf(stderr, "\n");
            }
        }
        for (int i = 0; i < ncpus; i++)
            fprintf(stderr, "  cpu %d: guest pc %llx el%u miss site %llx\n", i, (unsigned long long)cpus[i].pc, cpus[i].el, (unsigned long long)cpus[i].miss_site);
        if (in_rx) { /* the code it ran up to here, as it stands */
            uint64_t from = pc - 0x300 < rx ? rx : pc - 0x300;
            fprintf(stderr, "  words from rx+%llx:", (unsigned long long)(from - rx));
            for (uint64_t at = from; at < pc + 0x600 && at < rx + size; at += 4) {
                if (((at - from) & 0x1f) == 0) fprintf(stderr, "\n   ");
                fprintf(stderr, " %08x", *(const uint32_t *)(uintptr_t)at);
            }
            fprintf(stderr, "\n");
        }
        { /* x15 after a chained exit's check: the literal it loaded. Which exits, and where do they go now? */
            uint64_t x15 = uc->uc_mcontext->__ss.__x[15];
            const uint32_t *w15 = (const uint32_t *)(uintptr_t)rx;
            uint64_t n15 = used / 4 < m.jit.capacity ? used / 4 : m.jit.capacity;
            int shown = 0;
            for (uint64_t k = 0; k + 8 < n15 && shown < 12; k++) {
                if ((w15[k] & 0xff00001fu) != 0x5800000fu) continue; /* ldr x15, literal */
                int64_t lo = (int64_t)(int32_t)(w15[k] << 8) >> 13;
                uint64_t at = k + (uint64_t)lo;
                if (at + 1 >= n15) continue;
                uint64_t lit = w15[at] | (uint64_t)w15[at + 1] << 32;
                if (lit != x15) continue;
                /* eor x6; orr; cbnz; B */
                uint32_t b = w15[k + 4];
                if ((b & 0xfc000000u) != 0x14000000u) continue;
                int64_t off = (int64_t)(b << 6) >> 6;
                fprintf(stderr, "  exit at rx+%llx: B word %08x to rx+%llx\n", (unsigned long long)(k + 4) * 4, b, (unsigned long long)((int64_t)(k + 4) + off) * 4);
                shown++;
            }
        }
        if (!in_rx || pc >= rx + used) {
            /* Who branches there? */
            const uint32_t *w = (const uint32_t *)(uintptr_t)rx;
            int found = 0;
            uint64_t words = used / 4 < m.jit.capacity ? used / 4 : m.jit.capacity;
            for (uint64_t k = 0; k < words && found < 8; k++) {
                uint32_t i = w[k];
                int64_t off;
                if ((i & 0x7c000000u) == 0x14000000u) off = (int64_t)(i << 6) >> 6;
                else if ((i & 0xff000010u) == 0x54000000u || (i & 0x7e000000u) == 0x34000000u) off = (int64_t)(int32_t)(i << 8) >> 13;
                else if ((i & 0x7e000000u) == 0x36000000u) off = (int64_t)(int32_t)(i << 13) >> 18;
                else continue;
                if (rx + k * 4 + (uint64_t)(off * 4) != pc && rx + k * 4 + (uint64_t)(off * 4) != pc - 4) continue;
                found++;
                fprintf(stderr, "  branch at rx+%llx (word %08x) leads there; around it:", (unsigned long long)k * 4, i);
                for (int64_t d = -6; d <= 3; d++)
                    if ((int64_t)k + d >= 0 && (uint64_t)((int64_t)k + d) < words) fprintf(stderr, " %08x", w[k + d]);
                fprintf(stderr, "\n");
            }
            if (!found) fprintf(stderr, "  no direct branch in %llu MB of code leads there\n", (unsigned long long)(used >> 20));
            /* Which slot or cache entry holds it? */
            for (uint32_t k = 0; k < m.max_slots; k++)
                if (m.slots && m.slots[k] == pc) fprintf(stderr, "  chain slot %u holds it\n", k);
        }
        fflush(stderr);
    }
    struct sigaction *prior = sig == SIGILL ? &prior_ill : sig == SIGBUS ? &prior_bus : &prior_segv;
    sigaction(sig, prior, NULL);
}
#endif

void (*hv_prof_register)(void);

void hv_vm_set_display_layer(void *layer) {
    CFTypeRef retained = layer ? CFRetain(layer) : NULL;
    os_unfair_lock_lock(&display_lock);
    CFTypeRef previous = display_layer;
    display_layer = retained;
    display_layer_set = 1;
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    if (pvg) hv_pvg_lite_set_layer(pvg, layer);
    os_unfair_lock_unlock(&display_lock);
    if (previous) CFRelease(previous);
}

size_t hv_vm_gfx_diag(char *out, size_t cap) {   /* diagnostic only: see hv_pvg_lite_chan_diag */
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    if (out && cap) out[0] = 0;
    return pvg ? hv_pvg_lite_chan_diag(pvg, out, cap) : 0;
}

unsigned long long hv_vm_pvg_swaps(void) {   /* log only (INJECT lines: which swap the picture was at when the input was sent); 0 without a display device */
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    return pvg ? hv_pvg_lite_swaps(pvg) : 0;
}

uint64_t hv_vm_gpu_frames(void) {
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    return pvg ? hv_pvg_lite_gpu_frames(pvg) : 0;
}

int hv_vm_create(const HvVmConfig *c, char *err, size_t errlen) {
    if (!c->rom || !c->disk || !c->aux) return fail(err, errlen, "The ROM, disk and auxiliary storage are all needed.");
    hv_dp_reset(&display_policy); pvg_hold.valid = 0;   /* a new machine: no picture of an earlier one counts as valid or is held */
#if defined(__APPLE__)
    struct sigaction ill = {.sa_flags = SA_SIGINFO | SA_ONSTACK};
    ill.sa_sigaction = on_ill;
    sigaction(SIGILL, &ill, &prior_ill);
    sigaction(SIGBUS, &ill, &prior_bus);
    sigaction(SIGSEGV, &ill, &prior_segv);
#endif
    signal(SIGPIPE, SIG_IGN); /* a guest connection closing at the far end must not end the machine */
    if (c->overlay_fds_valid) {
        if (c->readonly_storage || c->disk_overlay) return fail(err, errlen, "A copy-on-write disk needs writable storage and one way of naming the overlay.");
        int bf = dup(c->overlay_base_fd), of = dup(c->overlay_fd), lf = dup(c->overlay_lock_fd);
        if (bf < 0 || of < 0 || lf < 0) { if (bf >= 0) close(bf); if (of >= 0) close(of); if (lf >= 0) close(lf); return fail(err, errlen, "Cannot duplicate the copy-on-write descriptors."); }
        if (hv_disk_open_cow_fds(&disk, bf, of, lf, 0) != 0)   /* takes the three descriptors, also on failure */
            return fail(err, errlen, errno == ESTALE ? "The copy-on-write base changed since the overlay was made." : errno == EWOULDBLOCK ? "The copy-on-write overlay or its base is already in use." : "Cannot open the copy-on-write disk.");
    } else if (c->disk_overlay) {
        if (c->readonly_storage) return fail(err, errlen, "A copy-on-write disk needs writable storage.");
        if (hv_disk_open_cow(&disk, c->disk, c->disk_overlay, 0) != 0)
            return fail(err, errlen, errno == ESTALE ? "The copy-on-write base changed since the overlay was made." : errno == EWOULDBLOCK ? "The copy-on-write overlay is already in use." : "Cannot open the copy-on-write disk.");
    } else
    if (hv_disk_open(&disk, c->disk, 0, c->readonly_storage ? 1 : 0) != 0) return fail(err, errlen, "Cannot open the disk image.");
    if (hv_disk_open(&aux, c->aux, c->aux_offset ? c->aux_offset : 16384, c->readonly_storage ? 1 : 0) != 0)
    { close_disks(); return fail(err, errlen, "Cannot open the auxiliary storage."); }
    size_t jit = c->jit_bytes ? c->jit_bytes : (size_t)768 << 20;
    int r = c->jit_rx ? hv_machine_init_jit(&m, c->jit_rx, c->jit_rw, jit) : hv_machine_init(&m, jit);
    if (r != 0) { close_disks(); return fail(err, errlen, "Cannot set up the JIT region."); }
    m.log = c->log;
    m.gen_checks = getenv("HV_JIT_POISON") != NULL;
    if (getenv("HV_SLOW_MEM")) m.slow_mem = 1; /* debugging: every load and store through the helper */
    ncpus = c->ncpus < 1 ? 1 : c->ncpus > HV_MAX_CPUS ? HV_MAX_CPUS : c->ncpus;
    m.big_lock_on = ncpus > 1 && getenv("HV_BIG_LOCK"); /* debugging: one CPU in guest code at a time */
    HvCfgParams cfg = {.nr_cpus = (uint32_t)ncpus, .ecid = c->ecid, .seed = c->seed, .mac_en0 = {0x02, 0x48, 0x56, 0x4d, 0x00, 0x01}};
    if (c->installer) cfg.run_installer1 = cfg.run_installer2 = 1;
    cfg.usb_on_normal_boot = c->usb_on_normal_boot; /* host/vm.h: diagnostic-only, does not touch run_installer1/2 */
    if (getenv("HV_RUN_INSTALLER")) { /* experiment: "a,b" for the two installer words */
        unsigned a = 0, b2 = 0;
        sscanf(getenv("HV_RUN_INSTALLER"), "%u,%u", &a, &b2);
        cfg.run_installer1 = a, cfg.run_installer2 = b2;
    }
    static const uint8_t mac[6] = {0x02, 0x48, 0x56, 0x4d, 0x00, 0x01};
    HV_STAGE("machine_ready");
    if (hv_vmapple_create(&board, &m, cpus, (c->ram_mb ? c->ram_mb : 2048) << 20, &disk, &aux, &cfg, mac) != 0)
    { close_disks(); return fail(err, errlen, "Cannot build the machine (not enough memory for the guest's RAM?)."); }
    HV_STAGE("board_created");
    if (hv_vmapple_load_rom(&board, c->rom) != 0) { close_disks(); return fail(err, errlen, "Cannot read the ROM (AVPBooter.vmapple2.bin)."); }
    hv_vmapple_reset_cpu(&board);
    /* Guest network status (host/net_status.h): OFF / REQUESTED / ATTACH_OK / ATTACH_FAILED(reason). A failed attach is never reported as success; the line below goes to the run log either way. */
    if (c->no_net) {
        hv_net_status_set(HV_NET_OFF, "no_net_in_config");
        /* Opt-in (HV_NET_LINK_DOWN_IF_OFF=1): with the guest network off the virtio-net device otherwise still reports LINK_UP and its TX is discarded, so macOS sees a connected network that goes nowhere.
           Link down tells it there is no network. Off by default: no guest-visible change for existing runs. */
        const char *ld = getenv("HV_NET_LINK_DOWN_IF_OFF");
        if (ld && *ld && *ld != '0' && board.net) hv_virtio_net_set_link(board.net, 0);
    }
    else if (!board.net) hv_net_status_set(HV_NET_ATTACH_FAILED, "board_has_no_virtio_net");
    else {
        hv_net_status_set(HV_NET_REQUESTED, "");
        if (hv_net_attach(&m, board.net) != 0) {
            fprintf(stderr, "hengevm: user-mode network unavailable\n");
            if (hv_net_state() != HV_NET_ATTACH_FAILED) hv_net_status_set(HV_NET_ATTACH_FAILED, "attach_returned_error");   /* a backend that failed without saying why */
        } else if (hv_net_state() != HV_NET_ATTACH_OK) hv_net_status_set(HV_NET_ATTACH_FAILED, "attach_returned_ok_but_state_not_ok");   /* never trust a 0 the status does not back */
        else net_on = 1;
    }
    { char nl[1024]; hv_net_status_line_get(nl, sizeof nl); fprintf(stderr, "%s\n", nl); fflush(stderr); }
    if (board.snd && !c->no_sound) hv_audio_attach(board.snd);
    board.poll = board_poll;
    if (board.vusb && (getenv("HV_VUSB_PROBE") || c->usb_probe_on_normal_boot)) hv_usb_probe_start(board.vusb);
    // The setter and publication share this lock: an older preboot target can
    // never overwrite a monitor change made while the board was being built.
    os_unfair_lock_lock(&display_lock);
    if (display_layer_set && board.pvg) hv_pvg_lite_set_layer(board.pvg, (void *)display_layer);
    if (board.pvg) hv_pvg_lite_set_cursor_listener(board.pvg, vm_cursor_listener, NULL);
    atomic_store_explicit(&display_pvg, board.pvg, memory_order_release);
    os_unfair_lock_unlock(&display_lock);
    return 0;
}

/* Thread handles and "ended" flags are kept (as in the original Henge's host/vm.c) so the CPU 0 thread can join every other thread before it flushes the disks and
   reports the end: a secondary CPU or the kicker still running past the exit callback could touch memory the caller is about to release. */
static pthread_t secondary_threads[HV_MAX_CPUS], kicker;
static int secondary_started[HV_MAX_CPUS], kicker_started;
static _Atomic int secondary_ended[HV_MAX_CPUS], kicker_ended;
static _Atomic int kicker_stopped;

static void *kicker_thread(void *unused) {
    (void)unused;
    while (!atomic_load(&kicker_stopped)) {
        usleep(1000);
        hv_machine_kick_all(&m);
    }
    atomic_store(&kicker_ended, 1);
    return NULL;
}

/* A thread that runs guest code. While a block runs its SP register holds the
   guest's SP, a guest address, so the kernel must never push a signal frame
   there: other threads take the asynchronous signals, and a handler that does
   run here (a fault) gets a stack of its own. */
void hv_vm_prepare_cpu_thread(void) {
    static __thread int done;
    if (done) return;
    done = 1;
    if (hv_prof_register) hv_prof_register();
    stack_t ss = {.ss_sp = malloc(1u << 16), .ss_size = 1u << 16, .ss_flags = 0};
    if (ss.ss_sp) sigaltstack(&ss, NULL);
    sigset_t set;
    sigfillset(&set);
    sigdelset(&set, SIGSEGV), sigdelset(&set, SIGBUS), sigdelset(&set, SIGILL), sigdelset(&set, SIGTRAP), sigdelset(&set, SIGFPE);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
}

/* iOS parks default-QoS threads on efficiency cores readily; the guest's CPUs are what the user waits on. */
void hv_vm_cpu_qos(void) {
    hv_vm_prepare_cpu_thread();
#if defined(__APPLE__)
    /* HV_QOS=ui|init|default (testing): the class the guest's CPUs run at. */
    const char *q = getenv("HV_QOS");
#if TARGET_OS_IPHONE
    qos_class_t c = QOS_CLASS_USER_INITIATED;
#else
    qos_class_t c = QOS_CLASS_DEFAULT;
#endif
    if (q && !strcmp(q, "ui")) c = QOS_CLASS_USER_INTERACTIVE;
    else if (q && !strcmp(q, "init")) c = QOS_CLASS_USER_INITIATED;
    else if (q && !strcmp(q, "default")) c = QOS_CLASS_DEFAULT;
    if (c != QOS_CLASS_DEFAULT) pthread_set_qos_class_self_np(c, 0);
#endif /* no scheduling class off Apple yet: which cores the guest's CPUs should use is a device question */
}

/* The vCPU threads carry a name ("hv-vcpuN", at most 15 characters) so a thread listing / /proc/self/task/<tid>/comm tells them from the other threads. Linux/Android only; elsewhere the name is left alone. */
static void hv_vm_name_vcpu_thread(unsigned index) {
#if defined(__linux__)
    char nm[16];
    snprintf(nm, sizeof nm, "hv-vcpu%u", index);
    (void)pthread_setname_np(pthread_self(), nm);
#else
    (void)index;
#endif
}

/* CPUs 1 and up: run whenever PSCI CPU_ON starts them; the machine stops with CPU 0. */
static void *secondary_thread(void *arg) {
    HvCpu *c = arg;
    hv_vm_name_vcpu_thread(c->index);
    hv_vm_cpu_qos();
    int r = hv_run(c);
    if (!__atomic_load_n(&c->halted, __ATOMIC_ACQUIRE))
        fprintf(stderr, "hengevm: cpu %u stopped (%s) at pc %llx el%u\n", c->index, hv_vm_reason_name(r),
                (unsigned long long)c->pc, c->el);
    atomic_store(&secondary_ended[c->index], 1);
    return NULL;
}

int hv_vm_net_status(char *buf, size_t cap) { return hv_net_status_line_get(buf, cap); }

void hv_vm_flush_disks(void) {
    hv_disk_flush(&disk);
    hv_disk_flush(&aux);
}

/* Like hv_vm_flush_disks, but says whether BOTH flushes succeeded (0) or not (-1). A read-only disk reports 0. A confirmed machine stop is a separate fact from this. */
int hv_vm_flush_disks_checked(void) {
    int a = hv_disk_flush(&disk), b = hv_disk_flush(&aux);
    return (a == 0 && b == 0) ? 0 : -1;
}

void hv_vm_disk_write_stats(uint64_t *calls, uint64_t *refused) {
    uint64_t c1, r1, c2, r2;
    hv_disk_write_stats(&disk, &c1, &r1);
    hv_disk_write_stats(&aux, &c2, &r2);
    *calls = c1 + c2, *refused = r1 + r2;
}

HvDisk *hv_vm_aux_disk(void) { return &aux; }

void hv_vm_disk_stats(HvDiskStats *root, HvDiskStats *auxs) {
    hv_disk_stats(&disk, root);
    hv_disk_stats(&aux, auxs);
}

int hv_vm_run_cpu0(void) {
    return hv_run(&cpus[0]);
}

/* Join one thread, but not forever: a vCPU stuck in a host call must not keep the exit callback (and so the app's "the machine stopped") from ever being reported. The wait is
   bounded; a thread that has not ended by then is left running and said so, and the stop is still reported (the caller can see the message). */
#define HV_JOIN_WAIT_MS 5000
static int join_bounded(pthread_t t, _Atomic int *ended, const char *what) {
    for (int waited = 0; !atomic_load(ended); waited++) {
        if (waited >= HV_JOIN_WAIT_MS) {
            fprintf(stderr, "hengevm: %s did not end within %d ms after the stop; not joined\n", what, HV_JOIN_WAIT_MS);
            pthread_detach(t);
            return -1;
        }
        usleep(1000);
    }
    pthread_join(t, NULL);
    return 0;
}

/* After CPU 0 has left its run loop: stop every other CPU thread and the kicker, then finish the disk workers' DMA, so the flush that follows covers every write the
   guest was told had completed. Halts with HV_HALT "host" (3) only where no reason is recorded yet: a guest SYSTEM_OFF/RESET keeps its own. 0, or -1 if a thread was not joined. */
static int quiesce_result = -1;   /* -1 not run, 0 a thread was not joined, 1 every thread joined and the blk workers stopped */
int hv_vm_quiesced_ok(void) { return __atomic_load_n(&quiesce_result, __ATOMIC_ACQUIRE); }

int hv_vm_quiesce(void) {
    int bad = 0;
    hv_machine_halt(&m, HV_HALT_HOST);
    atomic_store(&kicker_stopped, 1);
    /* A handle is forgotten only for a thread that was joined: one that did not end stays recorded as still running. */
    for (int i = 1; i < ncpus; i++)
        if (secondary_started[i]) {
            if (join_bounded(secondary_threads[i], &secondary_ended[i], "a secondary CPU thread")) bad = 1;
            else secondary_started[i] = 0;
        }
    if (kicker_started) {
        if (join_bounded(kicker, &kicker_ended, "the kicker thread")) bad = 1;
        else kicker_started = 0;
    }
    /* Only with every CPU thread gone are the disk workers stopped: a CPU still running could submit a new request after its worker had ended, and that request would never be done. */
    if (!bad) {
        /* A DMA worker can still be writing after the guest CPUs have exited. */
        if (hv_virtio_blk_stop(board.root_blk) != 0) bad = 1;
        if (hv_virtio_blk_stop(board.aux_blk) != 0) bad = 1;
    }
    /* VM stop: with every CPU thread gone nothing can enter the GPU library any more. Retire the frame pump's narrow path, release its snapshot, stop and free the library device (bounded waits;
       outstanding GPU work is released, no stamps are written). Not run when a thread was not joined: it may still be inside the library, which is then left alone (hv_pvg_lagfx_destroy leaks rather than frees under a thread). */
    if (!bad && board.pvg) hv_pvg_lite_stop(board.pvg);
    /* The guest network: with the CPUs gone no frame comes or goes; end its thread and release libslirp (a thread that does not end is reported, not freed under). */
    if (!bad && net_on) (void)hv_net_detach();   /* a thread that does not end is said on stderr; it must not block the disk flush that follows */
    __atomic_store_n(&quiesce_result, bad ? 0 : 1, __ATOMIC_RELEASE);
    return bad ? -1 : 0;
}

static void *cpu0_thread(void *unused) {
    (void)unused;
    hv_vm_name_vcpu_thread(0);
    hv_vm_cpu_qos();
    int r = hv_vm_run_cpu0();
    /* When the other threads or the disk workers could not be stopped, nothing says the writes the guest was told had completed all reached the file: the flush is NOT run (and not
       reported as a success), and the end is still reported (hv_vm_quiesced_ok() says 0) so the caller can end the process and not restart it. */
    if (hv_vm_quiesce() == 0) hv_vm_flush_disks();
    if (exit_cb) exit_cb(r);
    return NULL;
}

static int start_failed;
int hv_vm_start_failed(void) { return __atomic_load_n(&start_failed, __ATOMIC_ACQUIRE); }

void hv_vm_start(int cpu0, void (*on_exit)(int reason)) {
    exit_cb = on_exit;
    __atomic_store_n(&start_failed, 0, __ATOMIC_RELEASE);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8u << 20);
    pthread_t t;
    /* A thread that did not start is not silent, and is not made up for: a guest on fewer CPUs than it was told (or without the tick that drives its timers) does not run
       as configured, so the machine is stopped instead of limping on. If CPU 0's own thread was the one that failed nobody else would report the end, so the exit callback is
       called here (reason HV_EXIT_NONE: not a halt, not a fault); in the other cases CPU 0's thread, stopped by hv_vm_stop(), reports it as it always does. */
    int rc, failed = 0, cpu0_failed = 0;
    atomic_store(&kicker_stopped, 0);
    atomic_store(&kicker_ended, 0);
    /* Every join handle is published before CPU 0 can reach its exit callback, so CPU 0 is created last (as in the original Henge). */
    for (int i = 1; i < ncpus; i++) {
        atomic_store(&secondary_ended[i], 0);
        secondary_started[i] = (rc = pthread_create(&secondary_threads[i], &attr, secondary_thread, &cpus[i])) == 0;
        if (!secondary_started[i]) fprintf(stderr, "hengevm: CPU %d thread did not start (error %d)\n", i, rc), failed = 1;
    }
    kicker_started = (rc = pthread_create(&kicker, NULL, kicker_thread, NULL)) == 0;
    if (!kicker_started) fprintf(stderr, "hengevm: kicker thread did not start (error %d)\n", rc), failed = 1;
    if (cpu0 && (rc = pthread_create(&t, &attr, cpu0_thread, NULL)) != 0) fprintf(stderr, "hengevm: CPU 0 thread did not start (error %d)\n", rc), failed = cpu0_failed = 1;
    HV_STAGE("vcpus_started");
    g7_fb0_maybe_start();
    if (failed) {
        __atomic_store_n(&start_failed, 1, __ATOMIC_RELEASE);   /* callers that can fail (the G7 runner) ask hv_vm_start_failed(); HV_EXIT_NONE alone is not an error code */
        hv_vm_stop();
        if (cpu0_failed) {
            hv_vm_quiesce();
            if (exit_cb) exit_cb(HV_EXIT_NONE);
        }
    }
}

/* A host stop records "3" only where no reason is recorded yet (hv_machine_halt compares against 0): a guest SYSTEM_OFF (1) / SYSTEM_RESET (2) or a pvpanic (4) that came
   first is not overwritten, so the first reason is what the runners report. It also wakes a CPU parked in PSCI CPU_OFF. */
void hv_vm_stop(void) {
    hv_machine_halt(&m, HV_HALT_HOST);
    hv_machine_kick_all(&m);
}

/* macOS's virtio mouse driver drops BTN_RIGHT, so the right button is a Control-click, with the right
   Control. The USB keyboard is read every 10 ms and the click goes over virtio, so Control goes down
   50 ms before the click and comes up 50 ms after it. The waits run on a serial queue that the pointer's
   moves and buttons all go through, so they stay in order and the caller (often the main thread) never
   waits. The guest's right Control and left button each have two owners, and stay down while either holds them. */
#define HID_RIGHT_CONTROL 0xe4
#define LINUX_KEY_RIGHTCTRL 97
static os_unfair_lock rctrl_lock = OS_UNFAIR_LOCK_INIT;
static int rctrl_user, rctrl_click;
static int left_user, left_click, left_sent; /* only the pointer queue touches these */

#if defined(__APPLE__)
static dispatch_queue_t pointer_queue(void) {
    static dispatch_queue_t q;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ q = dispatch_queue_create("henge.pointer", DISPATCH_QUEUE_SERIAL); });
    return q;
}
static void pointer_post(void (*fn)(void *), void *ctx) { dispatch_async_f(pointer_queue(), ctx, fn); }
#else
/* The same serial queue: one worker thread that runs the posted jobs in order. */
typedef struct PointerJob {
    void (*fn)(void *);
    void *ctx;
} PointerJob;
#define POINTER_JOBS 256
static PointerJob pointer_jobs[POINTER_JOBS];
static unsigned pointer_head, pointer_tail;
static pthread_mutex_t pointer_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pointer_cv = PTHREAD_COND_INITIALIZER;

static void *pointer_worker(void *unused) {
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&pointer_mu);
        while (pointer_head == pointer_tail) pthread_cond_wait(&pointer_cv, &pointer_mu);
        PointerJob job = pointer_jobs[pointer_head++ % POINTER_JOBS];
        pthread_mutex_unlock(&pointer_mu);
        job.fn(job.ctx);
    }
    return NULL;
}

static void pointer_post(void (*fn)(void *), void *ctx) {
    static int started;
    pthread_mutex_lock(&pointer_mu);
    if (!started) {
        pthread_t t;
        if (pthread_create(&t, NULL, pointer_worker, NULL) == 0) pthread_detach(t), started = 1;
    }
    if (pointer_tail - pointer_head < POINTER_JOBS) pointer_jobs[pointer_tail++ % POINTER_JOBS] = (PointerJob){fn, ctx};
    pthread_cond_signal(&pointer_cv);
    pthread_mutex_unlock(&pointer_mu);
}
#endif

static void rctrl_hold(int *owner, int down) {
    os_unfair_lock_lock(&rctrl_lock);
    *owner = down;
    hv_xhci_key(board.usb, HID_RIGHT_CONTROL, rctrl_user || rctrl_click);
    os_unfair_lock_unlock(&rctrl_lock);
}

void hv_vm_key(uint16_t code, int down) {
    if (code == LINUX_KEY_RIGHTCTRL) rctrl_hold(&rctrl_user, down);
    else hv_xhci_key_linux(board.usb, code, down);
}

void hv_vm_key_hid(uint8_t usage, int down) {
    if (usage == HID_RIGHT_CONTROL) rctrl_hold(&rctrl_user, down);
    else hv_xhci_key(board.usb, usage, down);
}

/* The USB tablet (devices/xhci.c, absolute pointer on the xHCI's second port) is the pointer ONLY when the controller was built with it (runner flag --usb-tablet, default OFF; D55 in
   docs/research/platform-compat-audit.md): then the relative moves the touch closed loop sends are integrated into an absolute position (one pixel = 0x7fff / (display width - 1)) and the
   virtio-input mouse gets nothing, so the guest never sees two pointers move. Without the tablet every path below is exactly the virtio one it always was. */
static int tablet_pointer(void) { return board.usb && hv_xhci_tablet_ready(board.usb); }   /* present AND configured by the guest: a tablet the guest never enumerated would swallow every move, so until it is ready the relative virtio mouse keeps working (the same pointer path as without --usb-tablet) */

/* The pointer path in use. While a button is held the path is LATCHED: the press and the release (and the moves of a drag) go to the same device, even if the tablet becomes ready or stops being ready in between (a press on one device and a release on the other would leave the first button held in the guest). With no button held the path follows tablet_pointer(). */
static int mid_sent, g_path_tablet;   /* left_sent is declared with the other pointer-queue state above */
static int use_tablet(void) {
    if (left_sent || mid_sent) return g_path_tablet;
    return g_path_tablet = tablet_pointer();
}
/* The injector's absolute path (only wired when the USB tablet is the pointer): guest pixel x,y of a dw x dh display -> the tablet's 0..0x7fff space in one report. */
unsigned hv_vm_tablet_pending(void) { return board.usb ? hv_xhci_tablet_pending(board.usb) : 0; }
/* Injector Tap hooks (experiment G7_INJECT_TAP): sequence number of the newest queued / delivered keyboard report, and a cancel that drops undelivered reports and releases the keys. 0 without a controller. */
uint64_t hv_vm_key_seq_queued(void) { return board.usb ? hv_xhci_key_seq_queued(board.usb) : 0; }
uint64_t hv_vm_key_seq_delivered(void) { return board.usb ? hv_xhci_key_seq_delivered(board.usb) : 0; }
uint64_t hv_vm_usb_reset_gen(void) { return board.usb ? hv_xhci_reset_gen(board.usb) : 0; }
void hv_vm_key_release_all(void) { if (board.usb) hv_xhci_key_release_all(board.usb); }

int hv_vm_mouse_abs(int x, int y, int dw, int dh) {
    if (!use_tablet() || dw < 2 || dh < 2) return 0;
    x = x < 0 ? 0 : x > dw - 1 ? dw - 1 : x;
    y = y < 0 ? 0 : y > dh - 1 ? dh - 1 : y;
    hv_xhci_tablet_abs(board.usb, hv_xhci_tablet_scale(x, dw), hv_xhci_tablet_scale(y, dh));   /* round to nearest (was truncation: up to 1 unit low, so a guest that floors the decode landed 1 px short); corners stay 0 and 0x7fff */
    return 1;
}

static void move_now(void *ctx) {
    int64_t packed = (int64_t)(intptr_t)ctx;
    int32_t dx = (int32_t)(packed >> 32), dy = (int32_t)packed;
    if (use_tablet()) {
        uint32_t dw = 0, dh = 0;
        hv_pvg_lite_mode(&dw, &dh);   /* the mode the guest was told: the pixel space of its pointer (hv_vm_pointer) */
        hv_xhci_tablet_move_rel(board.usb, dx, dy, (int)dw, (int)dh);
        return;
    }
    /* One atomic group (REL_X, REL_Y, SYN): the wheel path runs on the caller's thread and must not land between them. */
    HvVinputEvent g[3]; unsigned n = 0;
    if (dx) g[n++] = (HvVinputEvent){HV_EV_REL, HV_REL_X, dx};
    if (dy) g[n++] = (HvVinputEvent){HV_EV_REL, HV_REL_Y, dy};
    g[n++] = (HvVinputEvent){HV_EV_SYN, 0, 0};
    hv_virtio_input_send_group(board.mouse, g, n);
}

void hv_vm_mouse_move(int dx, int dy) {
    int64_t packed = (int64_t)((uint64_t)(uint32_t)dx << 32 | (uint32_t)dy);
    pointer_post(move_now, (void *)(intptr_t)packed);
}

static void left_update(void) {
    int down = left_user || left_click;
    if (down == left_sent) return;
    int tab = use_tablet();   /* decided before left_sent changes: a press picks the path, the release uses the same one */
    left_sent = down;
    if (tab) { hv_xhci_tablet_button(board.usb, 0, down); return; }
    HvVinputEvent g[2] = {{HV_EV_KEY, HV_BTN_LEFT, down}, {HV_EV_SYN, 0, 0}};
    hv_virtio_input_send_group(board.mouse, g, 2);
}

static void button_now(void *ctx) {
    intptr_t v = (intptr_t)ctx;
    int button = (int)(v >> 1), down = (int)(v & 1);
    if (button == 0) {
        left_user = down;
        left_update();
    } else if (button == 1 && down != left_click) {
        if (down) {
            rctrl_hold(&rctrl_click, 1);
            usleep(50000);
        }
        left_click = down;
        left_update();
        if (!down) {
            usleep(50000);
            rctrl_hold(&rctrl_click, 0);
        }
    } else if (button == 2) {
        int tab = use_tablet(); mid_sent = down;
        if (tab) { hv_xhci_tablet_button(board.usb, 2, down); return; }
        HvVinputEvent g[2] = {{HV_EV_KEY, HV_BTN_MIDDLE, down}, {HV_EV_SYN, 0, 0}};
        hv_virtio_input_send_group(board.mouse, g, 2);
    }
}

void hv_vm_mouse_button(int button, int down) {
    if (button < 0 || button > 2) return;
    pointer_post(button_now, (void *)(intptr_t)(button << 1 | !!down));
}

/* The guest takes a wheel event as 8 bits: -200 arrives as +56, the wrong way. So big moves go in pieces. */
static void wheel(uint16_t axis, int amount) {
    if (use_tablet()) {   /* the tablet has a vertical wheel only (QEMU usb-tablet's report); hv_xhci_tablet_wheel clamps one report to +-127 */
        if (axis == HV_REL_WHEEL) while (amount) { int piece = amount > 100 ? 100 : amount < -100 ? -100 : amount; hv_xhci_tablet_wheel(board.usb, piece); amount -= piece; }
        return;
    }
    while (amount) {
        int piece = amount > 100 ? 100 : amount < -100 ? -100 : amount;
        HvVinputEvent g[2] = {{HV_EV_REL, axis, piece}, {HV_EV_SYN, 0, 0}};
        hv_virtio_input_send_group(board.mouse, g, 2);
        amount -= piece;
    }
}

void hv_vm_mouse_wheel(int dy) { wheel(HV_REL_WHEEL, dy); }
void hv_vm_mouse_hwheel(int dx) { wheel(HV_REL_HWHEEL, dx); }

int hv_vm_pointer(int *x, int *y) {
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    const uint8_t *page = pvg ? hv_pvg_lite_display_page(pvg) : NULL;
    if (!page) return -1;
    uint32_t at = *(const volatile uint32_t *)(page + 0xe00);
    if (at == 0xffffffff) return -1;
    /* 0,0 is also what an untouched (zeroed) page reads as: until the guest has reported any other position at least once, 0,0 is "the guest never wrote it", not a real origin, so it is
       not offered as feedback (the pointer then runs on dead reckoning, honestly marked as an estimate). Once a non-zero position was seen, 0,0 is a real top-left again. */
    static atomic_int ever_written; static _Atomic(const void *) ever_page;   /* tied to the display page: a new page (VM / display re-created) starts over */
    if (atomic_exchange_explicit(&ever_page, (const void *)page, memory_order_relaxed) != (const void *)page) atomic_store_explicit(&ever_written, 0, memory_order_relaxed);
    if (at != 0) atomic_store_explicit(&ever_written, 1, memory_order_relaxed);
    else if (!atomic_load_explicit(&ever_written, memory_order_relaxed)) return -1;
    *x = (int)(at & 0xffff), *y = (int)(at >> 16);
    return 0;
}

/* The pixel space of the guest's pointer (the display mode the guest was told): what hv_vm_pointer's x,y are measured in. -1 until the display exists. */
int hv_vm_pointer_space(int *w, int *h) {
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    if (!pvg) return -1;
    uint32_t dw = 0, dh = 0; hv_pvg_lite_mode(&dw, &dh);
    if (dw < 16 || dh < 16 || dw > 16384 || dh > 16384) return -1;
    *w = (int)dw; *h = (int)dh; return 0;
}

int hv_vm_snapshot(uint8_t *bgra, int width, int height) {
    HvPvgLite *pvg = atomic_load_explicit(&display_pvg, memory_order_acquire);
    if (!pvg || width <= 0 || height <= 0) return -1;
    return hv_pvg_lite_snapshot(pvg, bgra, (uint32_t)width, (uint32_t)height);
}

int hv_vm_capture_screen(uint8_t *bgra, int width, int height, int *source, HvScreenCaptureInfo *info) {
    if (source) *source = HV_SCREEN_NONE;
    if (info) memset(info, 0, sizeof *info);
    if (width <= 0 || height <= 0) return -1;
    if (hv_vm_snapshot(bgra, width, height) == 0) {
        if (source) *source = HV_SCREEN_PVG;
        return 0;
    }
    HvBootDisplay d;
    if (hv_vm_boot_display(&d) != 0 || !d.pixels || !d.width || !d.height || !d.stride) return -1;
    if (info) info->orig_width = d.width, info->orig_height = d.height, info->orig_stride = d.stride;
    /* Henge: scale the WHOLE source frame to exactly fill width x height (nearest-neighbor, independently on each
       axis) rather than copying only its top-left width x height corner -- see the doc comment in vm.h for why. */
    for (uint32_t y = 0; y < (uint32_t)height; y++) {
        uint32_t sy = (y * d.height) / (uint32_t)height;
        if (sy >= d.height) sy = d.height - 1; /* guards the single case y==height-1 could round past d.height-1 */
        const uint8_t *srow = d.pixels + (size_t)sy * d.stride;
        uint8_t *drow = bgra + (size_t)y * (size_t)width * 4;
        for (uint32_t x = 0; x < (uint32_t)width; x++) {
            uint32_t sx = (x * d.width) / (uint32_t)width;
            if (sx >= d.width) sx = d.width - 1;
            memcpy(drow + (size_t)x * 4, srow + (size_t)sx * 4, 4);
        }
    }
    /* hv_vm_boot_display() now fills d.source itself (HV_SCREEN_PVG, HV_SCREEN_PVG_SURFACE, or
       HV_SCREEN_BOOT_ARGS) -- a pointer-range check alone could no longer tell the GPU frame and the new
       PVG-surface copy apart, since neither lives in board.ram; see host/vm.h's doc comment on HvBootDisplay. */
    if (source) *source = d.source;
    return 0;
}
