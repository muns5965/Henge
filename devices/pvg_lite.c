/* The guest driver's view of the graphics device, worked out from its symbols
   and from tracing ParavirtualizedGraphics.framework (HV_PVG_TRACE=2):

   gfx registers
     +1000 enable, +1004 FIFO buffer size, +1010 ring offset in it (0x4000),
     +1030 FIFO buffer page (<< 14), +101c root page (<< 14)
     +1008 root ring write pointer (doorbell), +100c read pointer
     +1020 channel doorbell (the value is the channel)
     +1018 stamps-updated bits (1 << channel), +1014 display bits, +102c faults
     +1034 protocol version (the driver offers one, the device answers),
     +122c number of displays

   FIFO buffer: a control area where stamp[channel] is at +4 * channel, then
   the root ring. Root page: channel records at 0x400 + 0x14 * (channel - 1)
   of {write, read, -1, id, page table page}; the table lists the ring's 16 KB
   pages as 32-bit page numbers, zero after the last.

   Every command, on every ring, starts {op, length, stamp}. It is complete
   when the device has stored its stamp and moved the read pointer.

   Display: channel 4 op 1 names a shared state page the device fills in
   (modes, seq at +200, ack pending at +fa9, state at +fc0); the guest reads
   +100 once it has set its mask at +104, acks with op 2. Swaps are op 8:
   {port, 0, u64 mapping id, u64 gamma offset, u64 gamma length, count, sum},
   and the device counts them at +f98 with the mapping id at +fb0.

   A command with bit 16 of its op set first carries a barrier: {channel, stamp}.

   iosurface mapper: +1028 queue count, +1030 enable, +1000 ring, +1010
   descriptor table, +1008 size, +1018 submitted index, +1020 completed index.
   Ring entries are {op (1 map, 2 unmap, 3 test), mapping id, result, 0}. */

#include <unistd.h>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <os/lock.h>
#else
#include "../host/platform.h"
#endif
#include <stdatomic.h>
#include "pvg_half.h"
#include "pvg_vbldiag.h"
#include "gicv3.h"
#include "pvg_lite.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../core/machine.h"
#include "../core/hv_lockstat.h"
#include "../core/hv_wbguard.h"

#define MAX_CHANNELS 16

#ifdef HV_WITH_LAGFX
#include "pvg_lagfx.h"
#endif

struct HvPvgLite {
    HvMachine *m;
    HvGic *gic;
#ifdef HV_WITH_LAGFX
    HvPvgLagfx *lagfx;   /* non-NULL: the gfx window belongs to libapplegfx-vulkan (opt-in, see hv_pvg_lite_create) */
#endif
    int gfx_irq, iosfc_irq;
    int log;
    uint32_t regs[0x1000 / 4]; /* +1000.. */
    uint64_t io_regs[0x40 / 8];
    uint32_t root_rp, status, chan_pending;
    int root_pending, iosfc_pending;
    uint64_t cursor_db, cursor_changed, cursor_no_page, cursor_hidden, cursor_calls;   /* log-only counters of the +0x1220 doorbell (hv_pvg_lite_cursor_stats) */
    uint32_t cursor_last_word, cursor_last_flag; int cursor_seen;
    uint64_t cfb_changes, cfb_last_change_ns, cfb_last_log_ns, cfb_skipped, cfb_lines;   /* INSTR-001, log-only: when the guest's pointer feedback word (+0xe00) changed, see cursor_fb_note */
    HvPvgCursorListener cursor_fn; void *cursor_ctx;
    uint64_t display_pa;
    uint64_t ev_bit[4];   /* [g7-vbl, research/g7-hjit2] bits delivered into the page's +0x100 by this device: bit0/bit3 by the tick, bit1 by a swap, bit2 by the mode-change flag (counters only) */
    uint64_t ev_tick_suppressed, ev_swap_or2_skipped; int ev_bit3_sent; uint64_t ev_bit3_enable_swaps;   /* LAGFX_VBL_EXP bookkeeping (all zero unless an experiment is selected) */
    HvVblDiag vbl;   /* diagnostics only (pvg_vbldiag.h): bounded log lines and counters, no effect on delivery */
    uint64_t swaps;
    uint64_t display_epoch;   /* announcements of a DIFFERENT display page than the previous one (the first one counts): a same-page re-announce is not a new display */
    uint64_t display_announces;   /* every display_set_page() call (log only) */
    uint64_t last_mapping; /* the most recent display_swap()'s mapping id, for hv_pvg_lite_tally_surface() */
    /* hv_pvg_lite_live_surface_bgra(): a private copy of an RGhA surface's raw bytes, taken under the device lock and converted after it is
       released (the conversion is most of the work). One caller at a time owns it (live_busy 0 -> 1); another one at the same moment uses the
       old in-lock path. Never freed: the device has no destroy. */
    uint8_t *live_scratch;
    size_t live_scratch_cap;
    _Atomic int live_busy;
    _Atomic uint64_t live_narrow;   /* frames copied OUTSIDE the device lock (HV_LOCK_NARROW bit 1) */
    /* The narrow path's private frame snapshot (HV_LOCK_NARROW bit 1 or 2): the copy outside dev_mu goes into THIS buffer, is validated against the write-back guard (core/hv_wbguard.h) and only then
       copied into the caller's buffer, so a frame that was written to while it was copied is discarded and no shared buffer ever holds a torn frame. Owned by whoever holds live_busy; freed by that
       owner once narrow_off is set (VM stop or GPU lost). */
    uint8_t *snap; size_t snap_cap;
    HvWbGuard wbg;
    _Atomic int narrow_off;   /* VM stopped or GPU lost: the narrow path is retired, the in-lock path serves; the snapshot is freed */
    _Atomic int gpu_lost;
    _Atomic uint64_t live_snap_ok, live_snap_open, live_snap_torn;   /* frames published from the snapshot / refused because a write-back group was open / discarded because one overlapped the copy */
    int gfx_selflocked;   /* HV_LOCK_NARROW bit 2: the lagfx gfx window runs under lagfx_mu, not dev_mu */
    _Atomic uint64_t live_staged, live_inlock; /* calls by path (staged copy, all in the lock), for the tests */
    /* The last stamp handed to the worker per channel, and who is being drained. */
    uint32_t submitted[MAX_CHANNELS];
    uint32_t draining;
    uint32_t barrier_waits[MAX_CHANNELS];
    /* Diagnostic only (hv_pvg_lite_chan_diag): doorbells rung per channel (0: the root ring's +0x1008) and the host time of the latest. Relaxed atomics, written by the ringing CPU. */
    uint64_t db_count[MAX_CHANNELS], db_last_ns[MAX_CHANNELS];
    uint64_t barriers, barrier_drains, barrier_retries, barrier_timeouts;
    CFTypeRef layer; /* retained until replaced; layer_lock serializes lazy replay handoff */
    os_unfair_lock layer_lock;
    int layer_set; /* an explicit NULL also overrides the renderer's Mac test layer */
    uint32_t task_root[512]; /* page of each task's root, by the id in commands */
    uint64_t task_objects[512], task_placement[512]; /* task offsets of its object lists */
    int old_driver; /* macOS 14's GPU driver (no object list command): object lists at a fixed place, compact 0x200-byte surface descriptions (unverified offsets, from upstream's probing) */
    uint8_t obj_seen[512][8192];
    int tally;
    uint64_t counts[6][256];
    uint64_t execs, bad;
    double last_tally;
    _Atomic(HvPvgMetal *) metal; /* release-published after the cached layer is applied */
    int metal_tried;
    const HvPvgBackend *be;   /* never NULL after create: Apple's table unless set_backend replaced it */
    int be_state;
    uint32_t stamps_pending; /* channels Metal finished, for the next poll */
};

/* What the guest's GetDeviceInfo asks for: key, value pairs, as the framework
   answers on an Apple GPU. */
static const uint32_t device_info[][2] = {
    {0x01, 4},      {0x02, 0},     {0x03, 0x400},  {0x04, 0x400},  {0x05, 0x400},  {0x06, 0x8000}, {0x07, 1},
    {0x08, 1},      {0x09, 1},     {0x0a, 8},      {0x0b, 0x1ff},  {0x0c, 1},      {0x0d, 0x10},   {0x0e, 1},
    {0x0f, 0x100},  {0x10, 1},     {0x11, 1},      {0x12, 0x20007}, {0x13, 1},     {0x14, 2},      {0x15, 1},
    {0x16, 2},      {0x17, 1},     {0x18, 1},      {0x19, 1},      {0x1a, 1},      {0x1b, 1},      {0x1c, 7},
    {0x21, 0xfff},  {0x24, 0xffffffff}, {0x1d, 0x400}, {0x1e, 0x1f}, {0x1f, 0x10000}, {0x20, 0x10}, {0x22, 5},
    {0x29, 7},      {0x23, 0x800}, {0x25, 0x3f1},  {0x28, 0x10},
};

static uint32_t *guest32(HvPvgLite *p, uint64_t pa) { return hv_phys_ptr(p->m, pa, 4); }

/* Reads a little-endian 32-bit value at a root-ring logical offset (do_root() only). `at` has already
   been wrapped once by the caller for the word as a whole (at % ring), but a plain guest32()-style
   uint32_t* dereference from that single physical address would (a) be undefined behavior in C if the
   address is not 4-byte aligned -- a ring position after a bad-command resync can land on any byte --
   and (b) take 4 CONSECUTIVE bytes from that one address, which is wrong if the word straddles the
   ring's end: those bytes would spill past it into whatever guest memory happens to follow, instead of
   wrapping back to the ring's start. This instead wraps each of the 4 bytes individually at the ring
   boundary and assembles them by hand -- well defined for any address, and exactly as ring_read()
   already does for payload copies, instead of once for the whole word. *ok is set to 0 (and the
   corresponding byte treated as missing, reading as 0) if any of the 4 bytes falls outside guest RAM. */
static uint32_t root_ring32(HvPvgLite *p, uint64_t buf, uint32_t off, uint32_t ring, uint32_t at, int *ok) {
    uint8_t v[4];
    for (int i = 0; i < 4; i++) {
        uint8_t *b = hv_phys_ptr(p->m, buf + off + (uint64_t)((at + (uint32_t)i) % ring), 1);
        if (!b) *ok = 0;
        v[i] = b ? *b : 0;
    }
    return (uint32_t)v[0] | (uint32_t)v[1] << 8 | (uint32_t)v[2] << 16 | (uint32_t)v[3] << 24;
}

static int display_events_on(void);
static void display_cause(HvPvgLite *p, uint32_t bits);
/* [g7-vbl, research/g7-hjit2] VBL experiment switches, env LAGFX_VBL_EXP (default unset/"0" = the behaviour before this change, byte for byte). See hv_pvg_lite_set_vbl_exp. */
enum { VBL_EXP_NONE = 0, VBL_EXP_TICK_NONE, VBL_EXP_BIT3_ONCE, VBL_EXP_SWAP_NO_OR2, VBL_EXP_BIT3_ON_ENABLE, VBL_EXP_UPSTREAM, VBL_EXP_N };   /* integ7b: bit3_on_enable appended (the earlier values keep their numbers) */
static int vbl_exp(void);
static uint32_t reg(HvPvgLite *p, uint32_t off) { return p->regs[(off - 0x1000) / 4]; }

/* Diagnostic only: a doorbell was rung on `ch` (0: root ring). Two relaxed stores; no lock, no effect on the device. */
static void note_doorbell(HvPvgLite *p, uint32_t ch) {
    if (ch >= MAX_CHANNELS) return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    __atomic_add_fetch(&p->db_count[ch], 1, __ATOMIC_RELAXED);
    __atomic_store_n(&p->db_last_ns[ch], (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec, __ATOMIC_RELAXED);
}

/* Diagnostic only, read-only, callable from any thread (the runner's 10 s line): one compact line, "gfx-ch: root wp=<hex> rp=<hex> db=<n> age_ms=<n> | ch<N> wr=<hex> rd=<hex> pend=<hex> db=<n> age_ms=<n> | ...",
   channels that were never rung and never written are left out. wr / rd are the free-running pointers in the guest's channel record (the same fields do_channel() uses; with the library's
   gfx window (HV_WITH_LAGFX) it is the library that advances rd in that record). A channel whose rd stays put while wr is ahead and its doorbell age grows is stuck. root rp is this device's own
   root_rp, which stays 0 when the library owns the window. The values are read without a lock, so one may be a moment old. Returns the length. */
size_t hv_pvg_lite_chan_diag(HvPvgLite *p, char *out, size_t cap) {
    size_t len = 0;
    if (!p || !out || !cap) return 0;
    out[0] = 0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#define CHD_APPEND(...) do { if (len + 1 < cap) { int k_ = snprintf(out + len, cap - len, __VA_ARGS__); if (k_ > 0) len = len + (size_t)k_ < cap ? len + (size_t)k_ : cap - 1; } } while (0)
    uint64_t n0 = __atomic_load_n(&p->db_count[0], __ATOMIC_RELAXED), t0 = __atomic_load_n(&p->db_last_ns[0], __ATOMIC_RELAXED);
    uint32_t rwp = __atomic_load_n(&p->regs[(0x1008 - 0x1000) / 4], __ATOMIC_RELAXED), rrp = __atomic_load_n(&p->root_rp, __ATOMIC_RELAXED);
#ifdef HV_WITH_LAGFX
    if (p->lagfx) hv_pvg_lagfx_root_ptrs(p->lagfx, &rwp, &rrp);   /* the library owns the root ring here */
#endif
    CHD_APPEND("gfx-ch: root wp=%x rp=%x db=%llu age_ms=%llu", rwp, rrp,
               (unsigned long long)n0, (unsigned long long)(t0 && now > t0 ? (now - t0) / 1000000 : 0));
    uint64_t root = (uint64_t)__atomic_load_n(&p->regs[(0x101c - 0x1000) / 4], __ATOMIC_RELAXED) << 14;
    for (uint32_t ch = 1; ch < MAX_CHANNELS; ch++) {
        uint64_t n = __atomic_load_n(&p->db_count[ch], __ATOMIC_RELAXED), t = __atomic_load_n(&p->db_last_ns[ch], __ATOMIC_RELAXED);
        uint32_t *rec = root ? hv_phys_ptr(p->m, root + 0x400 + 0x14 * (ch - 1), 0x14) : NULL;
        uint32_t wr = rec ? __atomic_load_n(&rec[0], __ATOMIC_RELAXED) : 0, rd = rec ? __atomic_load_n(&rec[1], __ATOMIC_RELAXED) : 0;
        if (!n && !wr && !rd) continue;
        CHD_APPEND(" | ch%u wr=%x rd=%x pend=%x db=%llu age_ms=%llu", ch, wr, rd, wr - rd, (unsigned long long)n, (unsigned long long)(t && now > t ? (now - t) / 1000000 : 0));
    }
    CHD_APPEND("\n");
#ifdef HV_WITH_LAGFX
    if (p->lagfx && len + 1 < cap) len += hv_pvg_lagfx_lockstat(p->lagfx, out + len, cap - len);   /* g7-lagfx-mu: lagfx_mu acquisitions / waits, the tick's trylock skips */
    if (p->lagfx) hv_pvg_lagfx_wshadow_print(p->lagfx, 0);   /* LAGFX_ARM64_WRITE_SHADOW=1 only (default off: returns at once): the ledger's new lines go to stdout, not into `out` (its buffer is sized for the other lines) */
#endif
    {
        uint64_t so = 0, st = 0, ok = hv_pvg_lite_snap_stats(p, &so, &st);
        if (ok || so || st) CHD_APPEND("g7-pump-snap: ok=%llu refused_open=%llu discarded_torn=%llu held=%d narrow_off=%d\n", (unsigned long long)ok, (unsigned long long)so, (unsigned long long)st, p->snap != NULL, atomic_load(&p->narrow_off));
    }
#undef CHD_APPEND
    return len;
}

/* D9 (platform-compat audit): a command whose length is not a multiple of 4 is dropped only when this is on. Default OFF = the behaviour of origin/main (macOS/iOS/Linux):
   such a length is accepted and the ring keeps walking (the header reads are byte-wise, so a non-4-aligned position is safe). The Android clone runner turns it on. The other checks
   in do_root/do_channel (pending >= 12, length <= bytes pending) stay unconditional: without them rp could be moved past wp and the walk would run through ~4 GiB of stale ring. */
static int g_strict_len4;
void hv_pvg_lite_set_strict_len4(int on) { g_strict_len4 = on != 0; }
int hv_pvg_lite_strict_len4(void) { return g_strict_len4; }

static void do_root(HvPvgLite *p) {
    uint64_t buf = (uint64_t)reg(p, 0x1030) << 14;
    uint32_t off = reg(p, 0x1010), size = reg(p, 0x1004), wp = reg(p, 0x1008);
    if (!buf || size <= off) return;
    uint32_t ring = size - off;
    /* The pointers are free-running 32-bit counters. What is pending is wp - rp; a guest that never has more than the ring's worth in flight keeps it <= ring. More than that,
       or a command that is not entirely inside what is pending, is not a command: the rest is dropped, so the walk below always ends (each step moves rp by >= 12 and never past wp). */
    if ((uint32_t)(wp - p->root_rp) > ring) {
        fprintf(stderr, "hengevm: pvg-lite: root ring: %x bytes pending in a %x-byte ring; dropped\n", (unsigned)(wp - p->root_rp), ring);
        p->root_rp = wp;
        return;
    }
    while (p->root_rp != wp) {
        uint32_t pending = wp - p->root_rp;
        uint32_t at = p->root_rp % ring, hdr[3] = {0, 0, 0};
        if (pending >= 12)
            for (int i = 0; i < 3; i++) { int ok = 1; hdr[i] = root_ring32(p, buf, off, ring, at + 4u * i, &ok); }
        if (pending < 12 || hdr[1] < 12 || hdr[1] > pending || ((hdr[1] & 3) && g_strict_len4)) {
            fprintf(stderr, "hengevm: pvg-lite: bad root command %x length %x (%x bytes pending)\n", hdr[0], hdr[1], pending);
            p->root_rp = wp;
            break;
        }
        if (p->log) fprintf(stderr, "hengevm: pvg-lite: root op %x len %x stamp %x\n", hdr[0], hdr[1], hdr[2]);
        if ((hdr[0] & 0xffff) == 0x38 && hdr[1] >= 28) {
            int ok = 1;
            uint32_t id = root_ring32(p, buf, off, ring, at + 12, &ok), page = root_ring32(p, buf, off, ring, at + 24, &ok);
            if (ok && id >> 1 < 512) p->task_root[id >> 1] = page;
        }
        if ((hdr[0] & 0xffff) == 0x3a && hdr[1] >= 24) {
            int ok = 1;
            uint32_t count = root_ring32(p, buf, off, ring, at + 12, &ok), page = root_ring32(p, buf, off, ring, at + 20, &ok);
            if (ok) {
                uint32_t *dst = hv_phys_ptr(p->m, (uint64_t)page << 14, sizeof device_info);
                if (dst) {
                    uint32_t n = sizeof device_info / sizeof device_info[0];
                    memcpy(dst, device_info, sizeof device_info);
                    if (p->log) fprintf(stderr, "hengevm: pvg-lite: device info: %u keys (asked %u)\n", n, count);
                }
            }
        }
        p->root_rp += hdr[1];
        uint32_t *stamp = guest32(p, buf);
        if (stamp) __atomic_store_n(stamp, hdr[2], __ATOMIC_RELEASE);
    }
}

/* Reads a command's bytes out of a ring made of scattered pages. */
static void ring_read(HvPvgLite *p, const uint32_t *table, uint32_t size, uint32_t at, void *to, uint32_t n) {
    uint8_t *d = to;
    while (n) {
        uint32_t o = at % size, c = 0x4000 - (o & 0x3fff);
        if (c > n) c = n;
        uint8_t *q = hv_phys_ptr(p->m, ((uint64_t)table[o >> 14] << 14) + (o & 0x3fff), c);
        if (q) memcpy(d, q, c);
        else memset(d, 0, c);
        d += c, at += c, n -= c;
    }
}

/* The one mode the display offers. macOS takes the size it is given at boot. */
static uint32_t display_w = 1920, display_h = 1080;
/* The panel's real size, when known: macOS works out the pixel density from it and
   picks HiDPI (2x) for a Retina-dense panel, as on a real Mac. 0 = the old 400 mm. */
static uint32_t display_mm_w, display_mm_h;

void hv_pvg_lite_set_size_mm(uint32_t width_mm, uint32_t height_mm) {
    display_mm_w = width_mm;
    display_mm_h = height_mm;
}

void hv_pvg_lite_set_mode(uint32_t width, uint32_t height) {
    display_w = width;
    display_h = height;
}

/* Read-only: the mode the guest is told (the pixel space of its pointer). */
void hv_pvg_lite_mode(uint32_t *width, uint32_t *height) {
    if (width) *width = display_w;
    if (height) *height = display_h;
}

/* Diagnostic only (display-mode timeline for the (480,270) layout question, ledger 394): when the host told the guest its mode and when the guest acked it, relative to the swaps
 * already presented. Two lines per announce/ack; no value of the announced mode is changed by this. */
static uint64_t disp_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); static uint64_t t0; uint64_t n = (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u; if (!t0) t0 = n; return n - t0; }
static uint64_t disp_abs_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u; }
static void display_set_page(HvPvgLite *p, uint64_t pa) {
    uint8_t *d = hv_phys_ptr(p->m, pa, 0x4000);
    if (!d) return;
    p->display_announces++;
    fprintf(stderr, "g7-display-mode: event=announce t_ms=%llu abs_ms=%llu announce_n=%llu display_page_pa=%#llx new_page=%d advertised=%ux%u physical_mm=%ux%u mode_count=1 mode_index=0 hz=%u swap_id=%llu (host-observed: the values the host wrote into the page; the guest's own choice is NOT visible here)\n", (unsigned long long)disp_ms(), (unsigned long long)disp_abs_ms(), (unsigned long long)p->display_announces, (unsigned long long)pa, p->display_pa != pa, display_w, display_h, display_mm_w && display_mm_h ? display_mm_w : 400u, display_mm_w && display_mm_h ? display_mm_h : 400u * display_h / display_w, getenv("HV_HZ") && atoi(getenv("HV_HZ")) > 0 ? (unsigned)atoi(getenv("HV_HZ")) : 60u, (unsigned long long)p->swaps);
    if (p->display_pa != pa || !p->display_epoch) p->display_epoch++;   /* host/display_policy.h: a new display page; the same page announced again does not drop what was valid */
    p->display_pa = pa;
#define PUT32(off, v) (*(uint32_t *)(d + (off)) = (uint32_t)(v))
#define PUTF(off, v) (*(float *)(d + (off)) = (v))
    PUT32(0x00, 1);
    uint32_t width_mm = 400, height_mm = 400 * display_h / display_w; /* the same pixel density at any shape */
    if (display_mm_w && display_mm_h) width_mm = display_mm_w, height_mm = display_mm_h;
    PUT32(0x14, height_mm << 16 | width_mm);
    PUT32(0x18, 0x01000100);
    PUT32(0x1c, 0x400);
    PUT32(0x20, 3);
    PUTF(0x24, (float)width_mm);
    PUTF(0x28, (float)height_mm);
    PUT32(0x208, 1); /* one mode: */
    PUT32(0x210, display_h << 16 | display_w);
    {   /* m4 fork: 120 Hz on ProMotion (HV_HZ), so WindowServer animates at the panel's rate */
        const char *hz = getenv("HV_HZ");
        uint32_t r = hz && atoi(hz) > 0 ? (uint32_t)atoi(hz) : 60;
        PUT32(0x214, r << 16);
    }
    PUTF(0xa10, 1.0f); /* identity colour matrix */
    PUTF(0xa24, 1.0f);
    PUTF(0xa38, 1.0f);
    d[0xa73] = 1;
    PUT32(0x200, 1); /* the mode list's sequence number, which the guest acks */
    d[0xfa9] = 1;    /* ack pending */
    PUT32(0xfc0, 1); /* state: told the guest, waiting for the ack */
    __atomic_store_n((uint32_t *)(d + 0x100), 4, __ATOMIC_RELEASE); /* mode change: read when the guest sets its mask */
    p->ev_bit[2]++;
#undef PUT32
#undef PUTF
}

static void display_ack(HvPvgLite *p, uint32_t seq) {
    uint8_t *d = p->display_pa ? hv_phys_ptr(p->m, p->display_pa, 0x4000) : NULL;
    if (!d) return;
    fprintf(stderr, "g7-display-mode: event=guest_ack t_ms=%llu abs_ms=%llu guest_ack=%u announce_n=%llu advertised=%ux%u swap_id=%llu (host-observed: the guest acknowledged the mode list sequence; which mode / scale it then used is NOT in this command)\n", (unsigned long long)disp_ms(), (unsigned long long)disp_abs_ms(), seq, (unsigned long long)p->display_announces, display_w, display_h, (unsigned long long)p->swaps);
    *(uint32_t *)(d + 0xfbc) = seq;
    d[0xfa9] = 0;
    *(uint32_t *)(d + 0xfc0) = 2;
}

static int task_read(HvPvgLite *p, uint32_t task, uint64_t off, void *to, uint32_t n);

/* Reads `n` bytes starting at logical offset `off` into a mapped surface, through its page list exactly
   as makeMappedTexture() (pvg_metal.m) walks it: `off` is split into a 16 KB page index and an in-page
   offset, each page looked up in `pages` (physical >> 12, bit 0 present, one entry per 16 KB -- the same
   table hv_pvg_lite_surface()'s caller reads via hv_pvg_lite_phys()/hv_phys_ptr()), and never spans two of
   hv_phys_ptr()'s own calls past what one page holds. Returns -1 (nothing written beyond what already
   succeeded) for a page past `npages`, a page marked absent, or guest RAM that is not actually there --
   matching makeMappedTexture()'s "surface %llu has no pages" refusal instead of reading past it. */
static int surface_read(HvPvgLite *p, const uint32_t *pages, uint64_t npages, uint64_t off, void *to, uint64_t n) {
    uint8_t *d = to;
    while (n) {
        uint64_t pg = off >> 14, o = off & 0x3fff, c = 0x4000 - o;
        if (c > n) c = n;
        if (pg >= npages || !(pages[pg] & 1)) return -1;
        uint8_t *q = hv_phys_ptr(p->m, ((uint64_t)(pages[pg] & ~1u) << 12) + o, c);
        if (!q) return -1;
        memcpy(d, q, c);
        d += c, off += c, n -= c;
    }
    return 0;
}

/* Shared by tally_surface() and hv_pvg_lite_last_surface_bgra() below: decodes and bounds-checks a
   surface's descriptor (hv_pvg_lite_surface()) and fetches its guest page list, exactly as pvg_metal.m's
   makeMappedTexture() does -- page list at +0, fourcc at +4, allocation at +0x18, width at +0x20, height
   at +0x28, bytes-per-row at +0x30, first-page byte offset at +0x60 (that function's own comment and field
   offsets; this is a read-only duplicate of its decode, never its vm_remap/Metal path, so this works with
   no GPU backend at all -- the Android case). `mapping` is re-read fresh from the live mapper table on
   every call (hv_pvg_lite_surface() itself checks the table's present bit each time, not a cached result),
   so a mapping that has since been unmapped is caught here, not assumed valid because it once was. Returns
   0 and fills every *_out on success; -1 (nothing written to any *_out, one bounded diagnostic line printed
   under `when`) if there is no descriptor, its fields are outside what a real display surface could
   plausibly need (width/height/stride/allocation/page-count bounds, same as before), or its page list
   itself is not readable. */
static int decode_surface(HvPvgLite *p, uint64_t mapping, uint32_t *fourcc_out, uint64_t *sw_out, uint64_t *sh_out,
                           uint64_t *row_out, uint32_t *first_out, const uint32_t **pages_out, uint64_t *npages_out, const char *when) {
    const uint8_t *desc = hv_pvg_lite_surface(p, (uint32_t)mapping);
    if (!desc) { fprintf(stderr, "pvgpix %s mapping %llu: no descriptor\n", when, (unsigned long long)mapping); return -1; }
    uint32_t list, fourcc, first;
    uint64_t alloc, row, sw, sh;
    memcpy(&list, desc, 4);
    memcpy(&fourcc, desc + 4, 4);
    memcpy(&alloc, desc + 0x18, 8);
    memcpy(&sw, desc + 0x20, 8);
    memcpy(&sh, desc + 0x28, 8);
    memcpy(&row, desc + 0x30, 8);
    memcpy(&first, desc + 0x60, 4);
    uint64_t bpp = fourcc == HV_FOURCC_RGHA ? 8 : 4; /* RGhA is RGBA16Float: 8 bytes a pixel, so its row needs twice the bytes */
    if (!(list & 1) || !sw || !sh || sw > 8192 || sh > 8192 || row < sw * bpp || row > 0x10000 || alloc > 64ull * 1024 * 1024) {
        fprintf(stderr, "pvgpix %s mapping %llu: descriptor out of bounds (fourcc %08x alloc %llx w %llu h %llu row %llu)\n",
                when, (unsigned long long)mapping, fourcc, (unsigned long long)alloc, (unsigned long long)sw, (unsigned long long)sh, (unsigned long long)row);
        return -1;
    }
    uint64_t length = (alloc + first + 0x3fffull) & ~0x3fffull, npages = length >> 14;
    if (!npages || npages > 4096) {
        fprintf(stderr, "pvgpix %s mapping %llu: page count out of bounds (%llu)\n", when, (unsigned long long)mapping, (unsigned long long)npages);
        return -1;
    }
    /* The last pixel the copy touches (first + row * (height - 1) + width * bytes per pixel) must lie inside the pages the list holds. */
    if (first + row * (sh - 1) + sw * bpp > (npages << 14)) {
        fprintf(stderr, "pvgpix %s mapping %llu: the surface (%llux%llu, row %llu, %llu bytes a pixel, first %u) does not fit its %llu page(s)\n", when, (unsigned long long)mapping,
                (unsigned long long)sw, (unsigned long long)sh, (unsigned long long)row, (unsigned long long)bpp, first, (unsigned long long)npages);
        return -1;
    }
    const uint32_t *pages = hv_phys_ptr(p->m, (uint64_t)(list & ~1u) << 12, npages * 4);
    if (!pages) { fprintf(stderr, "pvgpix %s mapping %llu: page list unreadable\n", when, (unsigned long long)mapping); return -1; }
    *fourcc_out = fourcc, *sw_out = sw, *sh_out = sh, *row_out = row, *first_out = first, *pages_out = pages, *npages_out = npages;
    return 0;
}

/* A fourcc this code can turn into BGRA bytes: 'BGRA' as it is, 'RGhA' (half-float RGBA) through the original's table (pvg_half.h). */
static int fourcc_supported(uint32_t fourcc) { return fourcc == HV_FOURCC_BGRA || fourcc == HV_FOURCC_RGHA; }

/* One row (`y`) of a decoded surface as `sw` BGRA pixels in `out` (sw * 4 bytes). 'BGRA' is copied unchanged; 'RGhA' is read as sw * 8 bytes and converted.
   Any other fourcc is copied as 4 raw bytes a pixel (only the HV_PVG_TALLY diagnostic asks for that; the image paths refuse it before they get here).
   0, or -1 when a page of the row is missing (nothing is guessed). */
static int surface_row_bgra(HvPvgLite *p, const uint32_t *pages, uint64_t npages, uint32_t fourcc, uint32_t first, uint64_t row, uint64_t sw, uint64_t y, uint8_t *out) {
    if (fourcc == HV_FOURCC_RGHA) {
        uint16_t half[8192 * 4]; /* sw <= 8192 by decode_surface(); 64 KB on this thread's stack */
        if (surface_read(p, pages, npages, first + y * row, half, sw * 8)) return -1;
        const uint8_t *lut = hv_half_to_byte_table();
        if (!lut) return -1;
        hv_half_row_to_bgra(half, out, sw, lut);
        return 0;
    }
    return surface_read(p, pages, npages, first + y * row, out, sw * 4);
}

/* The same refusal line, once, and then only a running count: at the first one, at every 4096th after that, and again if the refused format changes (a screen refreshing
   thirty times a second printed it on every frame before). `kind` is "live" or "bgra". */
static void log_refused(const char *kind, uint64_t mapping, uint32_t fourcc) {
    static uint32_t last_fourcc[2];
    static uint64_t count[2];
    int k = kind[0] == 'l' ? 0 : 1;
    if (last_fourcc[k] != fourcc) last_fourcc[k] = fourcc, count[k] = 0;
    count[k]++;
    if (count[k] == 1 || count[k] % 4096 == 0)
        fprintf(stderr, "pvgpix %s mapping %llu: fourcc %08x is neither 'BGRA' (0x42475241) nor 'RGhA' (0x52476841); refusing to guess a channel order (%llu time(s) so far)\n",
                kind, (unsigned long long)mapping, fourcc, (unsigned long long)count[k]);
}

/* [2026-11-21, explicitly approved, read-only diagnostic, per the review chain's "decode the mapped
   surface's actual pixels" directive] HV_PVG_TALLY only: walks a decoded surface's guest page list
   (surface_read() above) over its full width x height region and reduces it to one bounded line, without
   ever printing a raw pixel or guest address: a non-black count over the whole 32-bit pixel (any of its 4
   raw bytes nonzero, so this needs no assumption about channel order) AND, separately, a non-black count
   and a distinct-value count over just its low 3 bytes -- for this surface's own fourcc, 0x42475241, the
   FourCharCode 'BGRA' (the same plain-integer comparison style pvg_metal.m already uses for surface->fourcc,
   e.g. `surface->fourcc == 'RGhA'`), alpha sits in the high byte of this native little-endian 32-bit word,
   so masking it off isolates exactly the three colour bytes (whatever their own internal order, which does
   not affect a zero test or a distinct-value count) -- plus a running hash over the raw 32-bit pixels, so
   that whether the surface holds real, varied colour content, or e.g. a single opaque colour whose alpha
   byte alone made the old all-32-bits test read "100% non-black", can be told apart without opening a BMP
   (an all-3-bytes-zero RGB with a nonzero alpha gives nonblack_rgb 0 and distinct_rgb 1, which this surface
   did not: see hv_pvg_lite_last_surface_bgra() for the actual image bytes on a 'BGRA' surface). For any
   other fourcc the low-24-bits mask may not actually isolate colour from alpha; this still reports whatever
   those bits are, since tally_surface() is a diagnostic over whatever the guest actually swapped, not only
   'BGRA' surfaces -- hv_pvg_lite_last_surface_bgra() below is the one that refuses non-'BGRA' surfaces
   rather than guess. Bounded throughout, same limits as decode_surface() above; a missing page is reported
   and skipped, never guessed at. */
static void tally_surface(HvPvgLite *p, uint64_t mapping, const char *when) {
    uint32_t fourcc, first;
    uint64_t sw, sh, row, npages;
    const uint32_t *pages;
    if (decode_surface(p, mapping, &fourcc, &sw, &sh, &row, &first, &pages, &npages, when) != 0) return;
    uint64_t nonblack = 0, nonblack_rgb = 0, distinct_rgb = 0, missing_rows = 0, hash = 1469598103934665603ull /* FNV-1a */;
    static uint8_t rowbuf[8192 * 4]; /* bounded by the w<=8192 check in decode_surface(); reused across calls, not shared off this thread */
    static uint32_t rgbseen[1u << 19]; /* one bit per possible 24-bit RGB value (alpha masked off), same reuse rule as rowbuf; cleared below each call */
    memset(rgbseen, 0, sizeof rgbseen);
    for (uint64_t y = 0; y < sh; y++) {
        if (surface_row_bgra(p, pages, npages, fourcc, first, row, sw, y, rowbuf)) { missing_rows++; continue; }   /* 'RGhA': the pixels as they are shown (converted) */
        for (uint64_t x = 0; x < sw; x++) {
            uint32_t px;
            memcpy(&px, rowbuf + x * 4, 4);
            if (px) nonblack++;
            hash = (hash ^ px) * 1099511628211ull;
            uint32_t rgb = px & 0x00ffffffu, word = rgb >> 5, bit = rgb & 31;
            if (rgb) nonblack_rgb++;
            if (!(rgbseen[word] & (1u << bit))) rgbseen[word] |= (1u << bit), distinct_rgb++;
        }
    }
    fprintf(stderr, "pvgpix %s mapping %llu %llux%llu fourcc %08x nonblack32 %llu/%llu nonblack_rgb %llu/%llu distinct_rgb %llu missing_rows %llu/%llu hash %016llx\n",
            when, (unsigned long long)mapping, (unsigned long long)sw, (unsigned long long)sh, fourcc, (unsigned long long)nonblack, (unsigned long long)sw * sh,
            (unsigned long long)nonblack_rgb, (unsigned long long)sw * sh, (unsigned long long)distinct_rgb, (unsigned long long)missing_rows, (unsigned long long)sh,
            (unsigned long long)hash);
}

/* [2026-11-21, explicitly approved, read-only diagnostic] HV_PVG_TALLY only: a malloc'd copy of the last
   swapped surface's actual pixels, in the BGRA byte order host/vmrun.c's write_bmp() already expects (byte
   0 = blue, 1 = green, 2 = red, 3 = alpha) -- which this surface's own fourcc, 0x42475241 ('BGRA'), already
   matches byte-for-byte on a little-endian host (see tally_surface()'s own comment above on why that
   integer, not the reversed-looking "ARGB" a raw byte-by-byte hex dump of it suggests, is the right reading
   -- pvg_metal.m's plain `fourcc == 'RGhA'`-style comparisons already rely on the same convention), so no
   channel reordering happens here: the bytes read off guest memory are written out unchanged. On success
   (0), *out is a buffer of *width * *height * 4 bytes the caller owns and must free(); *out is left NULL
   and -1 is returned, with nothing allocated, for no swap yet, an invalid or out-of-bounds descriptor (see
   decode_surface() above), an unreadable page, or any fourcc other than 'BGRA' -- reordering a format this
   code has not actually seen and verified would risk silently mislabelling colours, so it refuses instead
   of guessing. */
int hv_pvg_lite_last_surface_bgra(HvPvgLite *p, uint8_t **out, uint32_t *width, uint32_t *height) {
    *out = NULL;
    if (!p || !p->tally || !p->swaps) return -1;
    uint32_t fourcc, first;
    uint64_t sw, sh, row, npages;
    const uint32_t *pages;
    if (decode_surface(p, p->last_mapping, &fourcc, &sw, &sh, &row, &first, &pages, &npages, "bgra") != 0) return -1;
    if (!fourcc_supported(fourcc)) {
        log_refused("bgra", p->last_mapping, fourcc);
        return -1;
    }
    uint8_t *buf = malloc(sw * sh * 4);
    if (!buf) return -1;
    for (uint64_t y = 0; y < sh; y++) {
        if (surface_row_bgra(p, pages, npages, fourcc, first, row, sw, y, buf + y * sw * 4)) {
            fprintf(stderr, "pvgpix bgra mapping %llu: row %llu unreadable, aborting copy\n", (unsigned long long)p->last_mapping, (unsigned long long)y);
            free(buf);
            return -1;
        }
    }
    *out = buf, *width = (uint32_t)sw, *height = (uint32_t)sh;
    return 0;
}

/* Read-only: the last display_swap()'s surface, decoded exactly as tally_surface() above, for a caller
   (such as install_g6.c's final report) that wants one more check at some later point -- e.g. right before
   G6 finishes -- to see whether that same surface's content has changed since the swap that named it.
   `when` is only a label for the one log line this produces. No-op (nothing logged) if p is NULL, HV_PVG_TALLY
   was never set, or there has been no swap yet to check. */
void hv_pvg_lite_tally_surface(HvPvgLite *p, const char *when) {
    if (!p || !p->tally || !p->swaps) return;
    tally_surface(p, p->last_mapping, when);
}

/* [2026-11-21, explicitly approved, D2/D3: decouple the live display path from HV_PVG_TALLY] General-purpose
   counterpart to hv_pvg_lite_last_surface_bgra() above, for host/vm.c's hv_vm_boot_display() rather than a
   G6-only diagnostic: NOT gated by p->tally (p->swaps/p->last_mapping are already updated unconditionally in
   display_swap() below, regardless of HV_PVG_TALLY -- this needs no new tracking, only a caller that does not
   require the env var), and writes into the CALLER's own buffer instead of malloc'ing a fresh one every call
   -- host/vm.c's copy is reused across frames (a ~0.1 s cadence, per host/ui_runner_vm.c), not allocated and
   freed each time.

   Concurrency: decode_surface()'s descriptor/page-list validation and surface_read()'s page-by-page copy
   happen at different times, during which the guest's own vCPU thread could swap, unmap, or remap this exact
   mapping id. display_swap() and the mapper's unmap path both run under the machine's device lock (pvg_lite
   is not a self_locked device -- see core/machine.h/.c's hv_dev_lock/hv_dev_unlock and the MMIO dispatch that
   already holds it around every device but the GIC), so this function takes that same lock for its whole
   validate+copy: a racing guest-side change is then either fully before or fully after this call, never
   interleaved with it, the same guarantee the guest's own command processing already has.

   Returns 0 and fills width/height on success (buf, of buf_cap bytes, now holds the whole surface, unchanged
   byte order); -1, buf left untouched, for: no swap yet; an invalid/out-of-bounds descriptor or page list
   (decode_surface()'s own checks); a fourcc other than 'BGRA' (0x42475241 -- the only byte order this code
   has verified, same refusal as hv_pvg_lite_last_surface_bgra()); or a surface too large for buf_cap. In the
   too-small case only, *need_out (if non-NULL) is set to the bytes the caller's buffer would need
   (width*height*4) so it can grow once and retry -- 0 in every other failure case, since the size isn't yet
   known or isn't the problem. Never partially fills buf. */
/* The device lock is held only for what has to be atomic with the guest's display state: the descriptor checks and the copy of the guest's bytes.
   For 'RGhA' (8 bytes a pixel, half floats) that copy is a plain memcpy of the surface into a private buffer, and the conversion to BGRA (a table lookup
   per component, the larger part of the time) runs after the lock is released, so the vCPUs' device accesses are not held off by it (a 1920x1080 frame held
   the lock for ~9-20 ms about ten times a second). What the caller gets is the same bytes as before: the guest's pixels as they were at one moment inside the
   lock, converted. If the private buffer cannot be had, or another thread is in here, everything happens under the lock as it always did. */
static int live_surface_in_lock(HvPvgLite *p, uint8_t *buf, size_t buf_cap, uint32_t *width, uint32_t *height, size_t *need_out) {
    hv_dev_lock_cls(p->m, HV_LK_PUMP);
    int rc = -1;
    if (p->swaps) {
        uint32_t fourcc, first;
        uint64_t sw, sh, row, npages;
        const uint32_t *pages;
        if (decode_surface(p, p->last_mapping, &fourcc, &sw, &sh, &row, &first, &pages, &npages, "live") == 0) {
            if (!fourcc_supported(fourcc)) {
                log_refused("live", p->last_mapping, fourcc);
            } else if (sw * sh * 4 > buf_cap) {
                if (need_out) *need_out = (size_t)(sw * sh * 4);
            } else {
                int ok = 1;
                for (uint64_t y = 0; y < sh && ok; y++) {
                    if (surface_row_bgra(p, pages, npages, fourcc, first, row, sw, y, buf + y * sw * 4)) ok = 0;
                }
                if (ok) { *width = (uint32_t)sw, *height = (uint32_t)sh, rc = 0; }
                else fprintf(stderr, "pvgpix live mapping %llu: a row became unreadable mid-copy, discarding this frame\n", (unsigned long long)p->last_mapping);
            }
        }
    }
    hv_dev_unlock(p->m);
    return rc;
}

unsigned long long hv_pvg_lite_display_epoch(HvPvgLite *p) { if (!p) return 0; hv_dev_lock(p->m); unsigned long long n = p->display_epoch; hv_dev_unlock(p->m); return n; }
unsigned long long hv_pvg_lite_display_announces(HvPvgLite *p) { if (!p) return 0; hv_dev_lock(p->m); unsigned long long n = p->display_announces; hv_dev_unlock(p->m); return n; }
unsigned long long hv_pvg_lite_swaps(HvPvgLite *p) { if (!p) return 0; hv_dev_lock(p->m); unsigned long long n = p->swaps; hv_dev_unlock(p->m); return n; }
unsigned long long hv_pvg_lite_last_mapping(HvPvgLite *p) { if (!p) return 0; hv_dev_lock(p->m); unsigned long long n = p->last_mapping; hv_dev_unlock(p->m); return n; }

/* [HV_LOCK_NARROW bit 1, default OFF] The pump's frame copy outside the device lock.
   Under dev_mu (class pump_copy, short): the swap check, decode_surface() (descriptor + bounds checks), the size check, and a SNAPSHOT of the guest page list (npages <= 4096 words,
   16 KB). Outside dev_mu: the row copies (and, for RGhA, the conversion) from the guest's pages named by that snapshot, through hv_phys_ptr() (a fixed host mapping of guest RAM:
   a page address from the snapshot always points at memory that exists, whatever the guest does afterwards; this cannot read a freed or unmapped host page).
   Tearing (the first version of this path could return a frame that the library's write-back was half way through writing, and could leave partial rows in the caller's buffer on a failure):
     - the copy goes into the PRIVATE snapshot p->snap (owned through live_busy), never into the caller's buffer;
     - it is bracketed by the write-back guard (core/hv_wbguard.h): refused while a write-back group is open, discarded if one opened during the copy; only a validated snapshot is copied into the
       caller's buffer (one memcpy of an immutable buffer), so a discarded frame leaves the caller's buffer exactly as it was (the caller keeps its previous picture) and rc is -1.
   What stays: a guest CPU that rewrites the surface during the copy (the library is not the writer then) can still tear the frame; no host-side guard can exclude the guest's own stores. A page
   list changed after the snapshot makes the copy read the OLD pages (stale, never invalid). Neither corrupts any device state: nothing is written to guest memory, no device field is changed
   after the unlock except counters. A row whose page is absent in the snapshot discards the whole frame as before.
   Returns like the in-lock path. */
static int live_surface_narrow(HvPvgLite *p, uint8_t *buf, size_t buf_cap, uint32_t *width, uint32_t *height, size_t *need_out) {
    uint32_t plist[4096];
    uint32_t fourcc = 0, first = 0;
    uint64_t sw = 0, sh = 0, row = 0, npages = 0, mapping = 0;
    int have = 0;
    hv_dev_lock_cls(p->m, HV_LK_PUMP);
    if (p->swaps) {
        const uint32_t *pages;
        if (decode_surface(p, p->last_mapping, &fourcc, &sw, &sh, &row, &first, &pages, &npages, "live") == 0) {
            if (!fourcc_supported(fourcc)) {
                log_refused("live", p->last_mapping, fourcc);
            } else if (sw * sh * 4 > buf_cap) {
                if (need_out) *need_out = (size_t)(sw * sh * 4);
            } else {
                memcpy(plist, pages, (size_t)npages * 4);   /* npages <= 4096 (decode_surface) */
                mapping = p->last_mapping;
                have = 1;
            }
        }
    }
    hv_dev_unlock(p->m);
    if (!have) return -1;
    size_t bytes = (size_t)(sw * sh * 4);
    if (p->snap_cap < bytes) {
        uint8_t *n = realloc(p->snap, bytes);
        if (!n) return -1;   /* no private snapshot: no frame this time (the caller keeps its picture); the pump asks again */
        p->snap = n, p->snap_cap = bytes;
    }
    uint64_t s0;
    if (!hv_wbg_read_begin(&p->wbg, &s0)) { atomic_fetch_add(&p->live_snap_open, 1); return -1; }
    int ok = 1;
    if (fourcc == HV_FOURCC_RGHA) {
        size_t raw = (size_t)(sw * sh * 8);
        if (p->live_scratch_cap < raw) {
            uint8_t *n = realloc(p->live_scratch, raw);
            if (n) p->live_scratch = n, p->live_scratch_cap = raw;
        }
        if (p->live_scratch_cap >= raw) {
            for (uint64_t y = 0; y < sh && ok; y++)
                if (surface_read(p, plist, npages, first + y * row, p->live_scratch + y * sw * 8, sw * 8)) ok = 0;
            if (ok && !hv_wbg_read_end(&p->wbg, s0)) { atomic_fetch_add(&p->live_snap_torn, 1); return -1; }   /* the guest's bytes are all in the private scratch: validated BEFORE the conversion */
            if (ok) {
                const uint8_t *lut = hv_half_to_byte_table();
                if (!lut) ok = 0;
                else {
                    for (uint64_t y = 0; y < sh; y++) hv_half_row_to_bgra((const uint16_t *)(p->live_scratch + y * sw * 8), p->snap + y * sw * 4, sw, lut);
                    atomic_fetch_add(&p->live_staged, 1);
                }
            }
            goto done;
        }
        /* no private raw buffer: convert row by row into the snapshot, still outside the lock */
    }
    for (uint64_t y = 0; y < sh && ok; y++)
        if (surface_row_bgra(p, plist, npages, fourcc, first, row, sw, y, p->snap + y * sw * 4)) ok = 0;
    if (ok && !hv_wbg_read_end(&p->wbg, s0)) { atomic_fetch_add(&p->live_snap_torn, 1); return -1; }
done:
    if (!ok) { fprintf(stderr, "pvgpix live mapping %llu: a row became unreadable mid-copy, discarding this frame\n", (unsigned long long)mapping); return -1; }
    memcpy(buf, p->snap, bytes);   /* the validated, private snapshot: nobody modifies it */
    atomic_fetch_add(&p->live_snap_ok, 1);
    atomic_fetch_add(&p->live_narrow, 1);
    *width = (uint32_t)sw, *height = (uint32_t)sh;
    return 0;
}

/* The narrow path is retired (VM stopped / GPU lost) and its private snapshot buffers are released by the thread that owns live_busy. */
static void live_release_snapshot(HvPvgLite *p) {
    free(p->snap); p->snap = NULL; p->snap_cap = 0;
}
HvWbGuard *hv_pvg_lite_wbguard(HvPvgLite *p) { return p ? &p->wbg : NULL; }
void hv_pvg_lite_gpu_lost_note(HvPvgLite *p) { if (p) { atomic_store(&p->gpu_lost, 1); atomic_store(&p->narrow_off, 1); } }
/* VM stop: no vCPU thread is inside any more (hv_vm_quiesce joined them). Retire the narrow path, release the frame snapshot, and (library window) stop and free the library device, which waits
   for outstanding GPU work (bounded) and writes no stamps. Safe to call twice; the in-lock frame path keeps working afterwards (hv_vm_save_last_frame, captures). */
void hv_pvg_lite_stop(HvPvgLite *p) {
    if (!p) return;
    atomic_store(&p->narrow_off, 1);
#ifdef HV_WITH_LAGFX
    if (p->lagfx) hv_pvg_lagfx_destroy(p->lagfx);   /* closing flag first: a late tick / MMIO finds no device */
#endif
    int idle = 0;
    if (atomic_compare_exchange_strong(&p->live_busy, &idle, 1)) { live_release_snapshot(p); atomic_store(&p->live_busy, 0); }   /* else the pump frees it when it leaves (below) */
}
uint64_t hv_pvg_lite_snap_stats(HvPvgLite *p, uint64_t *open, uint64_t *torn) {
    if (open) *open = p ? atomic_load(&p->live_snap_open) : 0;
    if (torn) *torn = p ? atomic_load(&p->live_snap_torn) : 0;
    return p ? atomic_load(&p->live_snap_ok) : 0;
}
int hv_pvg_lite_snap_held(HvPvgLite *p) { return p && p->snap != NULL; }

uint64_t hv_pvg_lite_live_narrow_count(HvPvgLite *p) { return p ? atomic_load(&p->live_narrow) : 0; }
int hv_pvg_lite_lagfx_perf(HvPvgLite *p, HvPvgLagfxPerf *out) {
#ifdef HV_WITH_LAGFX
    return p && p->lagfx ? hv_pvg_lagfx_perf(p->lagfx, out) : -1;
#else
    (void)p; (void)out;
    return -1;
#endif
}

size_t hv_pvg_lite_lagfx_wb_audit_json(HvPvgLite *p, char *buf, size_t cap) {
#ifdef HV_WITH_LAGFX
    return p && p->lagfx ? hv_pvg_lagfx_wb_audit_json(p->lagfx, buf, cap) : 0;
#else
    (void)p; (void)buf; (void)cap;
    return 0;
#endif
}

/* [diagnostic, default OFF: HV_MARGIN_PROBE=1] raw RGhA margin statistics of the frame BEFORE hv_half_row_to_bgra forces A to 255 (see pvg_half.h hv_margin_probe).
   HV_MARGIN_RECT=x,y,w,h limits it to the window backing rect in surface coordinates. Logged: the first 64 frames, then when any probe statistic changes order of magnitude or every 256th. */
static void margin_probe_log(const char *path, const uint8_t *raw, uint64_t raw_cap, uint64_t sw, uint64_t sh, uint64_t swap, uint64_t mapping, uint64_t page_hash) {
    static _Atomic int en = -1; static uint32_t rect[4]; static _Atomic uint64_t frames, last_r;   /* last_r = hv_margin_sig of the previous frame */
    int e = atomic_load(&en);
    if (e < 0) {
        const char *v = getenv("HV_MARGIN_PROBE"); const char *r = getenv("HV_MARGIN_RECT");
        if (!v) v = getenv("G7_MARGIN_PROBE");   /* the Android runner removes every HV_* variable from its environment (hv_runner_scrub_env); the launcher sets the G7_* spelling */
        if (!r) r = getenv("G7_MARGIN_RECT");
        if (r) sscanf(r, "%u,%u,%u,%u", &rect[0], &rect[1], &rect[2], &rect[3]);
        e = v && v[0] == '1' && !v[1]; atomic_store(&en, e);
    }
    if (!e || !raw || !sw || !sh) return;
    HvMarginProbe m;
    if (!hv_margin_probe((uint32_t)sw, (uint32_t)sh, raw, sw * 8u, raw_cap, rect, &m)) return;
    uint64_t n = atomic_fetch_add(&frames, 1u) + 1u;
    uint64_t last = atomic_exchange(&last_r, hv_margin_sig(&m));   /* ALL probe statistics, not only r_gt0_a0 */
    if (n > 64u && hv_margin_sig(&m) == last && (n & 255u)) return;
    char line[1024]; hv_margin_line(&m, path, n, swap, mapping, page_hash, line, sizeof line);
    fprintf(stderr, "%s\n", line);
}

int hv_pvg_lite_live_surface_bgra(HvPvgLite *p, uint8_t *buf, size_t buf_cap, uint32_t *width, uint32_t *height, size_t *need_out) {
    if (need_out) *need_out = 0;
    if (!p || !buf || !width || !height) return -1;
    int idle = 0;
    if (!atomic_compare_exchange_strong(&p->live_busy, &idle, 1)) { /* another thread is in here, with the private buffer */
        atomic_fetch_add(&p->live_inlock, 1);
        return live_surface_in_lock(p, buf, buf_cap, width, height, need_out);
    }
    if (atomic_load(&p->narrow_off) && p->snap) live_release_snapshot(p);   /* stopped or GPU lost since the last frame */
    if ((hv_lk_narrow() & HV_LK_NARROW_PUMP) && !atomic_load(&p->narrow_off)) {
        int r = live_surface_narrow(p, buf, buf_cap, width, height, need_out);
        if (atomic_load(&p->narrow_off)) live_release_snapshot(p);   /* stop / lost arrived while this frame was copied */
        atomic_store(&p->live_busy, 0);
        return r;
    }
    int rc = -1, staged = 0; uint64_t pr_swap = 0, pr_map = 0;
    uint64_t sw = 0, sh = 0;
    hv_dev_lock_cls(p->m, HV_LK_PUMP);
    if (p->swaps) {
        uint32_t fourcc, first;
        uint64_t row, npages;
        const uint32_t *pages;
        if (decode_surface(p, p->last_mapping, &fourcc, &sw, &sh, &row, &first, &pages, &npages, "live") == 0) {
            if (!fourcc_supported(fourcc)) {
                log_refused("live", p->last_mapping, fourcc);
            } else if (sw * sh * 4 > buf_cap) {
                if (need_out) *need_out = (size_t)(sw * sh * 4);
            } else {
                size_t raw = (size_t)(sw * sh * (fourcc == HV_FOURCC_RGHA ? 8 : 4));
                if (fourcc == HV_FOURCC_RGHA && p->live_scratch_cap < raw) { /* sw, sh <= 8192 and the pages <= 64 MB, checked by decode_surface() */
                    uint8_t *n = realloc(p->live_scratch, raw);
                    if (n) p->live_scratch = n, p->live_scratch_cap = raw;
                }
                int ok = 1;
                if (fourcc == HV_FOURCC_RGHA && p->live_scratch_cap >= raw) { /* the guest's bytes now, the conversion after the unlock */
                    for (uint64_t y = 0; y < sh && ok; y++)
                        if (surface_read(p, pages, npages, first + y * row, p->live_scratch + y * sw * 8, sw * 8)) ok = 0;
                    if (ok) staged = 1, pr_swap = p->swaps, pr_map = p->last_mapping;
                } else { /* 'BGRA' is only a copy (into the caller's buffer, as before); RGhA without a private buffer is converted here */
                    for (uint64_t y = 0; y < sh && ok; y++)
                        if (surface_row_bgra(p, pages, npages, fourcc, first, row, sw, y, buf + y * sw * 4)) ok = 0;
                    if (ok) rc = 0;
                }
                if (!ok) fprintf(stderr, "pvgpix live mapping %llu: a row became unreadable mid-copy, discarding this frame\n", (unsigned long long)p->last_mapping);
            }
        }
    }
    hv_dev_unlock(p->m);
    if (staged) {
        const uint8_t *lut = hv_half_to_byte_table();
        if (!lut) fprintf(stderr, "pvgpix live mapping %llu: a row became unreadable mid-copy, discarding this frame\n", (unsigned long long)p->last_mapping);
        else {
            margin_probe_log("live", p->live_scratch, p->live_scratch_cap, sw, sh, pr_swap, pr_map, 0);
            for (uint64_t y = 0; y < sh; y++) hv_half_row_to_bgra((const uint16_t *)(p->live_scratch + y * sw * 8), buf + y * sw * 4, sw, lut);
            rc = 0;
        }
        atomic_fetch_add(&p->live_staged, 1);
    } else if (rc == 0) atomic_fetch_add(&p->live_inlock, 1);
    if (rc == 0) *width = (uint32_t)sw, *height = (uint32_t)sh;
    atomic_store(&p->live_busy, 0);
    return rc;
}

/* How many successful live copies took each path (the tests check that RGhA is staged). */
void hv_pvg_lite_live_paths(HvPvgLite *p, uint64_t *staged, uint64_t *in_lock) {
    if (staged) *staged = p ? atomic_load(&p->live_staged) : 0;
    if (in_lock) *in_lock = p ? atomic_load(&p->live_inlock) : 0;
}

/* Staged frame capture, stage C (see host/frame_capture.h): the raw surface bytes, the same bytes converted, and the identity of this read, all taken inside ONE hold of the device lock so
   they belong to one swap. The conversion runs after the unlock, as in the live copy. A page list that changes later cannot make the meta wrong: it is hashed inside the lock. */
int hv_pvg_lite_capture(HvPvgLite *p, uint8_t **raw, size_t *raw_cap, uint8_t *bgra, size_t bgra_cap, HvPvgCapMeta *m, size_t *need_out) {
    if (need_out) *need_out = 0;
    if (!p || !raw || !raw_cap || !bgra || !m) return -1;
    memset(m, 0, sizeof *m);
    int rc = -1, convert = 0;
    uint64_t sw = 0, sh = 0;
    hv_dev_lock_cls(p->m, HV_LK_PUMP);
    if (p->swaps) {
        uint32_t fourcc, first;
        uint64_t row, npages;
        const uint32_t *pages;
        if (decode_surface(p, p->last_mapping, &fourcc, &sw, &sh, &row, &first, &pages, &npages, "capture") == 0 && fourcc_supported(fourcc)) {
            uint32_t bpp = fourcc == HV_FOURCC_RGHA ? 8 : 4;
            size_t need = (size_t)(sw * sh * bpp);
            if (sw * sh * 4 > bgra_cap) { if (need_out) *need_out = (size_t)(sw * sh * 4); }
            else {
                if (*raw_cap < need) { uint8_t *n = realloc(*raw, need); if (n) *raw = n, *raw_cap = need; }
                if (*raw && *raw_cap >= need) {
                    int ok = 1;
                    for (uint64_t y = 0; y < sh && ok; y++)
                        if (surface_read(p, pages, npages, first + y * row, *raw + y * sw * bpp, sw * bpp)) ok = 0;
                    if (ok) {
                        uint64_t hh = 1469598103934665603ull;
                        for (uint64_t i = 0; i < npages; i++) { hh ^= pages[i]; hh *= 1099511628211ull; }
                        m->swap_id = p->swaps; m->mapping_id = p->last_mapping; m->fourcc = fourcc; m->width = (uint32_t)sw; m->height = (uint32_t)sh;
                        m->raw_bpp = bpp; m->row_bytes = row; m->first_off = first; m->npages = npages; m->page_hash = hh;
                        m->page0 = npages ? pages[0] : 0; m->page_last = npages ? pages[npages - 1] : 0;
                        convert = 1;
                    }
                }
            }
        }
    }
    hv_dev_unlock(p->m);
    if (!convert) return rc;
    if (m->fourcc == HV_FOURCC_RGHA) {
        const uint8_t *lut = hv_half_to_byte_table();
        if (!lut) return -1;
        margin_probe_log("capture", *raw, *raw_cap, sw, sh, m->swap_id, m->mapping_id, m->page_hash);
        for (uint64_t y = 0; y < sh; y++) hv_half_row_to_bgra((const uint16_t *)(*raw + y * sw * 8), bgra + y * sw * 4, sw, lut);
    } else memcpy(bgra, *raw, (size_t)(sw * sh * 4));
    return 0;
}

/* [2026-11-26 diagnostic, default OFF] The display-path test pattern: when hv_pvg_lite_set_test_pattern(1) was called (the clone runner does so only
   if the marker file <ecid-dir>/pvg_test_pattern exists), every display_swap() whose mapping decodes to a 'BGRA' surface of at least 320x200 gets a
   recognisable picture written INTO the surface's guest pages: 8 colour bars over the top 80% and, below, a 16-cell binary counter of the swap number
   (white = 1, grey = 0) that changes on every swap. It proves guest swap -> display_swap -> surface -> hv_pvg_lite_live_surface_bgra -> frame shown,
   independent of any GPU rendering. Never runs with the flag off. Called with the device lock held (display_swap's own context). */
static int g_test_pattern;
void hv_pvg_lite_set_test_pattern(int on) { g_test_pattern = on != 0; }

static int surface_write(HvPvgLite *p, const uint32_t *pages, uint64_t npages, uint64_t off, const void *from, uint64_t n) {
    const uint8_t *s = from;
    while (n) {
        uint64_t pg = off >> 14, o = off & 0x3fff, c = 0x4000 - o;
        if (c > n) c = n;
        if (pg >= npages || !(pages[pg] & 1)) return -1;
        uint8_t *q = hv_phys_ptr(p->m, ((uint64_t)(pages[pg] & ~1u) << 12) + o, c);
        if (!q) return -1;
        memcpy(q, s, c);
        s += c, off += c, n -= c;
    }
    return 0;
}

static void test_pattern_write(HvPvgLite *p, uint64_t mapping) {
    uint32_t fourcc, first;
    uint64_t sw, sh, row, npages;
    const uint32_t *pages;
    if (decode_surface(p, mapping, &fourcc, &sw, &sh, &row, &first, &pages, &npages, "pattern") != 0) return;
    if (fourcc != HV_FOURCC_BGRA || sw < 320 || sh < 200) return;
    static const uint32_t bars[8] = { 0xffffffffu, 0xffffff00u, 0xff00ffffu, 0xff00ff00u, 0xffff00ffu, 0xffff0000u, 0xff0000ffu, 0xff303030u }; /* BGRA as a little-endian word: A R G B */
    static uint32_t bar_row[8192], cnt_row[8192];
    for (uint64_t x = 0; x < sw; x++) bar_row[x] = bars[x * 8 / sw];
    uint32_t n = (uint32_t)p->swaps;
    for (uint64_t x = 0; x < sw; x++) {
        uint32_t bit = (uint32_t)(x * 16 / sw), on = (n >> (15 - bit)) & 1;
        uint64_t cell0 = (uint64_t)bit * sw / 16;
        cnt_row[x] = x - cell0 < 2 ? 0xff000000u : on ? 0xffffffffu : 0xff404040u; /* a 2-pixel black gap opens each cell */
    }
    uint64_t split = sh * 8 / 10;
    for (uint64_t y = 0; y < sh; y++)
        if (surface_write(p, pages, npages, first + y * row, y < split ? (const void *)bar_row : (const void *)cnt_row, sw * 4)) return;
    static int logged;
    if (logged < 3) {
        logged++;
        fprintf(stderr, "hengevm: display: test pattern written to mapping %llu %llux%llu\n", (unsigned long long)mapping, (unsigned long long)sw, (unsigned long long)sh);
    }
}

static void display_swap(HvPvgLite *p, uint64_t mapping, const uint32_t *args) {
    uint8_t *d = p->display_pa ? hv_phys_ptr(p->m, p->display_pa, 0x4000) : NULL;
    if (!d) return;
    { static uint64_t last_map = ~0ull; static unsigned n_changes;
      if (mapping != last_map && n_changes < 64u) { n_changes++; last_map = mapping;
        fprintf(stderr, "g7-display-mode: event=swap_mapping_change t_ms=%llu abs_ms=%llu mapping=%llu swap_id=%llu advertised=%ux%u port=%u (host-observed; at most 64 lines)\n", (unsigned long long)disp_ms(), (unsigned long long)disp_abs_ms(), (unsigned long long)mapping, (unsigned long long)p->swaps, display_w, display_h, args[0]); } }
    memcpy(d + 0xf80, args + 4, 16); /* gamma table offset, length */
    memcpy(d + 0xf90, args + 8, 8);  /* gamma entries, sum */
    {   /* m4 fork: say what the gamma table is whenever it changes (colour is washed out without it) */
        static uint32_t last[6];
        if (memcmp(last, args + 4, sizeof last)) {
            memcpy(last, args + 4, sizeof last);
            uint64_t off = (uint64_t)args[5] << 32 | args[4], len = (uint64_t)args[7] << 32 | args[6];
            fprintf(stderr, "hvgamma: swap %llu port %u w1 %#x off %#llx len %#llx count %u sum %#x\n",
                    (unsigned long long)p->swaps, args[0], args[1], (unsigned long long)off, (unsigned long long)len, args[8], args[9]);
            fprintf(stderr, "hvgamma: args");
            for (int i = 0; i < 10; i++) fprintf(stderr, " %08x", args[i]);
            fprintf(stderr, "\n");
            const uint8_t *g = off ? hv_phys_ptr(p->m, off, 64) : NULL;
            if (g) {
                fprintf(stderr, "hvgamma: phys@off");
                for (int i = 0; i < 64; i++) fprintf(stderr, "%s%02x", i % 4 ? "" : " ", g[i]);
                fprintf(stderr, "\n");
            }
            if (off && off + 64 <= 0x4000) {
                fprintf(stderr, "hvgamma: page@off");
                for (int i = 0; i < 64; i++) fprintf(stderr, "%s%02x", i % 4 ? "" : " ", d[off + i]);
                fprintf(stderr, "\n");
            }
            for (uint32_t t = 0, shown = 0; off && t < 512 && shown < 8; t++) {
                uint8_t g[96];
                if (task_read(p, t, off, g, sizeof g) != 0) continue;
                shown++;
                fprintf(stderr, "hvgamma: task %u@off", t);
                for (int i = 0; i < 96; i++) fprintf(stderr, "%s%02x", i % 4 ? "" : " ", g[i]);
                fprintf(stderr, "\n");
                uint8_t mid[48]; /* the middle and end of the table too, whatever its layout */
                if (task_read(p, t, off + 0x600, mid, sizeof mid) == 0) {
                    fprintf(stderr, "hvgamma: task %u@off+600", t);
                    for (int i = 0; i < 48; i++) fprintf(stderr, "%s%02x", i % 4 ? "" : " ", mid[i]);
                    fprintf(stderr, "\n");
                }
                if (task_read(p, t, off + 0xbf0, mid, sizeof mid) == 0) {
                    fprintf(stderr, "hvgamma: task %u@off+bf0", t);
                    for (int i = 0; i < 48; i++) fprintf(stderr, "%s%02x", i % 4 ? "" : " ", mid[i]);
                    fprintf(stderr, "\n");
                }
            }
            fprintf(stderr, "hvgamma: state a00..a80");
            for (int i = 0xa00; i < 0xa80; i += 4) fprintf(stderr, " %08x", *(uint32_t *)(d + i));
            fprintf(stderr, "\n");
        }
    }
    p->swaps++;
    p->last_mapping = mapping;
    if (g_test_pattern) test_pattern_write(p, mapping);
    *(uint32_t *)(d + 0xf98) = (uint32_t)p->swaps;
    *(uint32_t *)(d + 0xfb0) = (uint32_t)mapping;
    if (vbl_exp() != VBL_EXP_SWAP_NO_OR2) { __atomic_fetch_or((uint32_t *)(d + 0x100), 2, __ATOMIC_RELEASE); p->ev_bit[1]++; }   /* V4 (LAGFX_VBL_EXP=swap_no_or2) skips exactly this OR */
    else p->ev_swap_or2_skipped++;
    if (display_events_on() && vbl_exp() != VBL_EXP_UPSTREAM) display_cause(p, 1u);   /* the display cause bit: the ISR reads +0x1014 first (upstream mode: never set by this device) */
    if (p->log) fprintf(stderr, "hengevm: pvg-lite: swap %llu: mapping %llu\n", (unsigned long long)p->swaps, (unsigned long long)mapping);
    /* [2026-11-21, explicitly approved, read-only diagnostic] HV_PVG_TALLY only: one bounded line per swap
       connecting it to the command tally tally_exec()/tally_buffer() have accumulated so far (execs/bad, and
       the surface mapping this swap names) -- what a swap displayed, if anything, was built from the exec
       commands counted up to this point, so this is the join between "a swap happened" (already logged above,
       unconditionally) and "what GPU work preceded it" (tally_exec()'s own counts, otherwise only dumped every
       2000 execs or never for a run shorter than that). Printed only when p->tally is set (HV_PVG_TALLY), so a
       run with it off is completely unaffected; one line per swap, no raw command/object data, same bounded
       style as tally_exec()'s own periodic dump. */
    if (p->tally) fprintf(stderr, "pvgtally swap %llu mapping %llu port %u execs_so_far %llu bad_so_far %llu\n",
                           (unsigned long long)p->swaps, (unsigned long long)mapping, args[0], (unsigned long long)p->execs, (unsigned long long)p->bad);
    /* [2026-11-21, explicitly approved, read-only diagnostic] same gate as the line above: what the swap
       actually put on screen, decoded from the surface's own guest memory rather than from GPU commands. */
    if (p->tally) tally_surface(p, mapping, "swap");
}

/* Task memory: the root page holds {table page, depth}; each level has 4096
   32-bit page numbers, so one level maps 64 MB. Returns a host pointer valid
   to the end of the guest's 16 KB page. */
static uint8_t *task_ptr(HvPvgLite *p, uint32_t task, uint64_t off, uint32_t *avail) {
    if (task >= 512 || !p->task_root[task]) return NULL;
    uint32_t *root = hv_phys_ptr(p->m, (uint64_t)p->task_root[task] << 14, 0x4000);
    if (!root) return NULL;
    uint32_t page = root[0], depth = root[1];
    if (depth < 1 || depth > 3) return NULL;
    uint64_t vpn = off >> 14;
    for (int level = (int)depth - 1; level >= 0; level--) {
        uint32_t *t = page ? hv_phys_ptr(p->m, (uint64_t)page << 14, 0x4000) : NULL;
        if (!t) return NULL;
        page = t[(vpn >> (12 * level)) & 0xfff] & 0x7fffffff; /* bit 31 is a flag */
    }
    if (!page) return NULL;
    uint32_t in = (uint32_t)(off & 0x3fff);
    if (avail) *avail = 0x4000 - in;
    return hv_phys_ptr(p->m, ((uint64_t)page << 14) + in, 0x4000 - in);
}

static int task_read(HvPvgLite *p, uint32_t task, uint64_t off, void *to, uint32_t n) {
    uint8_t *d = to;
    while (n) {
        uint32_t avail = 0;
        uint8_t *q = task_ptr(p, task, off, &avail);
        if (!q) return -1;
        uint32_t c = n < avail ? n : avail;
        memcpy(d, q, c);
        d += c, off += c, n -= c;
    }
    return 0;
}

int hv_pvg_lite_task_read(HvPvgLite *p, uint32_t task, uint64_t offset, void *to, uint32_t length) {
    return task_read(p, task, offset, to, length);
}

uint32_t hv_pvg_lite_task_page(HvPvgLite *p, uint32_t task, uint64_t offset) {
    if (task >= 512 || !p->task_root[task]) return 0;
    uint32_t *root = hv_phys_ptr(p->m, (uint64_t)p->task_root[task] << 14, 0x4000);
    if (!root) return 0;
    uint32_t page = root[0], depth = root[1];
    if (depth < 1 || depth > 3) return 0;
    uint64_t vpn = offset >> 14;
    for (int level = (int)depth - 1; level >= 0; level--) {
        uint32_t *t = page ? hv_phys_ptr(p->m, (uint64_t)page << 14, 0x4000) : NULL;
        if (!t) return 0;
        page = t[(vpn >> (12 * level)) & 0xfff] & 0x7fffffff;
    }
    return page;
}

/* n pages' numbers from a task page on, 0 for those not mapped: a table at a time, for it is asked often. */
void hv_pvg_lite_task_pages(HvPvgLite *p, uint32_t task, uint64_t first, uint64_t n, uint32_t *out) {
    memset(out, 0, n * 4);
    if (task >= 512 || !p->task_root[task]) return;
    uint32_t *root = hv_phys_ptr(p->m, (uint64_t)p->task_root[task] << 14, 0x4000);
    if (!root) return;
    uint32_t top = root[0], depth = root[1];
    if (depth < 1 || depth > 3) return;
    for (uint64_t i = 0; i < n;) {
        uint64_t vpn = first + i;
        uint32_t page = top;
        for (int level = (int)depth - 1; level >= 1 && page; level--) {
            uint32_t *t = hv_phys_ptr(p->m, (uint64_t)page << 14, 0x4000);
            page = t ? t[(vpn >> (12 * level)) & 0xfff] & 0x7fffffff : 0;
        }
        uint32_t *leaf = page ? hv_phys_ptr(p->m, (uint64_t)page << 14, 0x4000) : NULL;
        uint64_t in = vpn & 0xfff, run = 4096 - in;
        if (run > n - i) run = n - i;
        if (leaf)
            for (uint64_t k = 0; k < run; k++) out[i + k] = leaf[in + k] & 0x7fffffff;
        i += run;
    }
}

uint8_t *hv_pvg_lite_page(HvPvgLite *p, uint32_t guest_page) {
    return hv_phys_ptr(p->m, (uint64_t)guest_page << 14, 0x4000);
}

void *hv_pvg_lite_phys(HvPvgLite *p, uint64_t pa, uint64_t length) {
    return hv_phys_ptr(p->m, pa, length);
}

/* macOS 15 and later name each task's object list with command 0x44. Older guest drivers (macOS 14 seen) never send it: their list is at task offset 0x4000, the same
   12-byte entries. Found by probing upstream (Henge 7b557301); NOT verified here against a real macOS 14 guest. A task whose list was never named but whose root was
   (command 0x38) marks the guest as the old driver, as upstream does. */
#define OLD_DRIVER_OBJECTS 0x4000
uint64_t hv_pvg_lite_task_objects(HvPvgLite *p, uint32_t task) {
    if (task >= 512) return 0;
    if (!p->task_objects[task] && p->task_root[task]) {
        if (!p->old_driver) {
            p->old_driver = 1;
            fprintf(stderr, "hengevm: pvg-lite: an older guest GPU driver (no object list command): its own layouts\n");
        }
        return OLD_DRIVER_OBJECTS;
    }
    return p->task_objects[task];
}

int hv_pvg_lite_old_driver(HvPvgLite *p) { return p->old_driver; }

/* A stamp Metal finished: the guest sees it and the next poll raises the interrupt. */
/* A completion for a channel the device does not have (channel 0 is the root ring's, and only 1 .. MAX_CHANNELS-1 are channels; 32 and up would shift past the status word)
   does nothing: no address into the guest's stamp page, no status bit, no interrupt. The warning is bounded: the counter stops at its limit. */
#define BAD_COMPLETE_LOG_LIMIT 8
static _Atomic uint32_t bad_complete_logged;
uint32_t hv_pvg_lite_bad_complete_logged(void) { return atomic_load(&bad_complete_logged); }
void hv_pvg_lite_complete(HvPvgLite *p, uint32_t ch, uint32_t stamp) {
    if (ch == 0 || ch >= MAX_CHANNELS) {
        uint32_t n = atomic_load(&bad_complete_logged);
        while (n < BAD_COMPLETE_LOG_LIMIT && !atomic_compare_exchange_weak(&bad_complete_logged, &n, n + 1)) {}
        if (n < BAD_COMPLETE_LOG_LIMIT) fprintf(stderr, "hengevm: pvg-lite: completion for channel %u ignored (valid: 1..%d)%s\n", ch, MAX_CHANNELS - 1, n + 1 == BAD_COMPLETE_LOG_LIMIT ? "; no more of these are logged" : "");
        return;
    }
    uint64_t buf = (uint64_t)reg(p, 0x1030) << 14;
    uint32_t *s = buf ? guest32(p, buf + 4 * ch) : NULL;
    if (s) {
        /* Monotonic (libapplegfx-vulkan CLAUDE.md "Stamps are monotonic. Never write 0 ... predicate >= target"; docs/arm64-litmus.md "wrap-aware >=, never backwards for an acquire reader").
           Metal completion handlers run on arbitrary threads, so a notice for an older stamp can arrive after a newer one: it must not lower the cell (a guest that already saw the newer
           stamp may have released what it covered, and one still waiting for a stamp in between would not be released by a lower value). A signed difference makes this wrap-aware; an equal
           stamp stores nothing (the status bit and the interrupt below are still raised for it). The library's own cell policy (src/protocol/stamp.c) never lowers the cell either. */
        uint32_t cur = __atomic_load_n(s, __ATOMIC_ACQUIRE);
        /* Never 0 (the cell's "not yet written" value): a signed difference alone would store 0 over 0xFFFFFF00 (+0x100), so a zero stamp is skipped explicitly. */
        while (stamp != 0 && (int32_t)(stamp - cur) > 0 && !__atomic_compare_exchange_n(s, &cur, stamp, 1, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {}
    }
    /* The interrupt now, from this thread: the GIC wakes the CPU it goes to. Left for
       CPU 0's next poll this could wait for its timer, up to 10 ms if it is idle, and
       the guest waits for this between the many batches of work in a frame. */
    __atomic_fetch_or(&p->status, 1u << ch, __ATOMIC_ACQ_REL);
    hv_gicv3_pend(p->gic, p->gfx_irq);
    if (p->m->ncpus == 1) hv_machine_wake(p->m);
}

const HvPvgBackend *hv_pvg_apple_backend(void) {
    static const HvPvgBackend apple = {"apple", hv_pvg_metal_create, hv_pvg_metal_submit, hv_pvg_metal_snapshot, hv_pvg_metal_frame,
                                       hv_pvg_metal_unmap, hv_pvg_metal_cursor_moved, hv_pvg_metal_set_layer, hv_pvg_metal_gpu_frames};
    return &apple;
}

int hv_pvg_lite_set_backend(HvPvgLite *p, const HvPvgBackend *backend) {
    if (!p || !backend || !backend->create || !backend->submit) return -1;
    os_unfair_lock_lock(&p->layer_lock);
    int ok = !p->metal_tried;
    if (ok) p->be = backend;
    os_unfair_lock_unlock(&p->layer_lock);
    return ok ? 0 : -1;
}

int hv_pvg_lite_backend_state(HvPvgLite *p) {
    if (!p) return HV_PVG_BACKEND_NOT_TRIED;
    os_unfair_lock_lock(&p->layer_lock);
    int st = p->be_state;
    os_unfair_lock_unlock(&p->layer_lock);
    return st;
}

void hv_pvg_lite_set_layer(HvPvgLite *p, void *layer) {
    if (!p) return;
    CFTypeRef retained = layer ? CFRetain(layer) : NULL;
    os_unfair_lock_lock(&p->layer_lock);
    CFTypeRef previous = p->layer;
    p->layer = retained;
    p->layer_set = 1;
    HvPvgMetal *metal = atomic_load_explicit(&p->metal, memory_order_acquire);
    if (metal && p->be->set_layer) p->be->set_layer(metal, layer);
    os_unfair_lock_unlock(&p->layer_lock);
    if (previous) CFRelease(previous);
}

void hv_pvg_lite_barrier_stats(HvPvgLite *p, uint64_t out[4]) {
    out[0] = p->barriers, out[1] = p->barrier_drains, out[2] = p->barrier_retries, out[3] = p->barrier_timeouts;
}

uint64_t hv_pvg_lite_gpu_frames(HvPvgLite *p) {
    return p && p->metal && p->be->gpu_frames ? p->be->gpu_frames(p->metal) : 0;
}

int hv_pvg_lite_snapshot(HvPvgLite *p, uint8_t *bgra, uint32_t width, uint32_t height) {
    return p && p->metal && p->be->snapshot ? p->be->snapshot(p->metal, bgra, width, height) : -1;
}

int hv_pvg_lite_frame(HvPvgLite *p, const uint8_t **pixels, uint32_t *width, uint32_t *height) {
    return p && p->metal && p->be->frame ? p->be->frame(p->metal, pixels, width, height) : -1;
}

static void tally_object(HvPvgLite *p, uint32_t task, uint32_t ref, const char *why) {
    if (task >= 512 || ref >= 8192 || !ref || p->obj_seen[task][ref]) return;
    p->obj_seen[task][ref] = 1;
    uint32_t e[3] = {0}, pl[6] = {0};
    if (task_read(p, task, p->task_objects[task] + ref * 12ull, e, 12)) return;
    task_read(p, task, p->task_placement[task] + ref * 24ull, pl, 24);
    uint64_t off = (uint64_t)e[2] << 32 | e[1];
    uint32_t d[36] = {0};
    int have = task_read(p, task, off, d, sizeof d) == 0;
    fprintf(stderr, "pvgobj %s task %u ref %u entry %08x %08x %08x placement %08x %08x %08x %08x %08x %08x data(%d)", why, task, ref, e[0], e[1], e[2], pl[0], pl[1], pl[2], pl[3], pl[4], pl[5], have);
    if (have) for (int i = 0; i < 36; i++) fprintf(stderr, " %08x", d[i]);
    fprintf(stderr, "\n");
}

/* HV_PVG_TALLY: which serialized commands the guest uses. Encoder types: 0
   render, 1 compute, 2 blit, 4 info. */
static void tally_buffer(HvPvgLite *p, uint32_t task, uint64_t off, uint64_t len) {
    uint32_t hdr[2];
    uint64_t at = off, end = off + len;
    if (task_read(p, task, at, hdr, 8)) {
        if (p->bad++ < 6) {
            uint32_t *root = task < 512 && p->task_root[task] ? hv_phys_ptr(p->m, (uint64_t)p->task_root[task] << 14, 0x4000) : NULL;
            uint32_t *t0 = root ? hv_phys_ptr(p->m, (uint64_t)root[0] << 14, 0x4000) : NULL;
            if (t0) {
                fprintf(stderr, "pvgtally top:");
                for (int i = 0; i < 8; i++) fprintf(stderr, " %x", t0[i]);
                uint32_t *t1 = t0[0] ? hv_phys_ptr(p->m, (uint64_t)(t0[0] & 0x7fffffff) << 14, 0x4000) : NULL;
                if (t1) {
                    fprintf(stderr, " leaf[%llx]:", (unsigned long long)(off >> 14));
                    for (int i = -2; i < 4; i++) fprintf(stderr, " %x", t1[(off >> 14) + i]);
                }
                fprintf(stderr, "\n");
            }
            fprintf(stderr, "pvgtally read failed: task %u off %llx len %llx root page %x root %x %x %x %x %x %x\n", task, (unsigned long long)off, (unsigned long long)len,
                    task < 512 ? p->task_root[task] : 0, root ? root[0] : 0, root ? root[1] : 0, root ? root[2] : 0, root ? root[3] : 0, root ? root[4] : 0, root ? root[5] : 0);
        }
        return;
    }
    at += 8;
    uint32_t type = hdr[1] & 0xff, cont = (hdr[1] >> 8) & 0xff;
    if (type == 5) { /* protection options, then the real header */
        at += 8;
        if (task_read(p, task, at, hdr, 8)) { p->bad++; return; }
        at += 8;
        type = hdr[1] & 0xff, cont = (hdr[1] >> 8) & 0xff;
    }
    if (type > 5) { p->bad++; return; }
    uint64_t seg_end = at + hdr[0];
    if (seg_end > end) seg_end = end;
    if (type == 0 && !cont) { /* a render pass description comes first: {tag, size} records until tag 0xffffffff? */
        uint32_t r[2];
        if (task_read(p, task, at, r, 8)) { p->bad++; return; }
        p->counts[5][r[0] & 0xff]++; /* its first word, to learn its shape */
        static int shown;
        if (shown++ < 3) {
            uint32_t w[72] = {0};
            task_read(p, task, at, w, sizeof w);
            fprintf(stderr, "pvgpass");
            for (int i = 0; i < 72; i++) fprintf(stderr, " %08x", w[i]);
            fprintf(stderr, "\n");
        }
    }
    while (at + 8 <= seg_end) {
        uint32_t r[2];
        if (task_read(p, task, at, r, 8)) { p->bad++; return; }
        if (r[1] < 8 || at + r[1] > seg_end) { p->bad++; break; }
        if (r[0] < 256) p->counts[type][r[0]]++;
        if (type == 0) { /* the objects it names */
            uint32_t a[32] = {0}, c = r[1] - 8 > sizeof a ? sizeof a : r[1] - 8;
            task_read(p, task, at + 8, a, c);
            if (r[0] == 116) tally_object(p, task, a[0], "pipeline");
            if (r[0] == 114 || r[0] == 161) for (uint32_t i = 0; i < a[1] && i < 16; i++) tally_object(p, task, a[2 + i], "texture");
            if (r[0] == 112) for (uint32_t i = 0; i < a[1] && i < 16; i++) tally_object(p, task, a[2 + i], "sampler");
            if (r[0] == 125 || r[0] == 110 || r[0] == 157)
                for (uint32_t i = 0; i < a[1] && i < 6; i++) tally_object(p, task, *(uint32_t *)((uint8_t *)a + 8 + i * 12), "buffer");
            if (r[0] == 7) tally_object(p, task, a[1], "indexbuf");
        }
        at += r[1];
    }
}

static void tally_exec(HvPvgLite *p, const uint32_t *table, uint32_t size, uint32_t rd, uint32_t len, uint32_t skip) {
    uint32_t a[3];
    ring_read(p, table, size, rd + 12 + skip, a, 12);
    uint32_t task = a[0], resources = a[1], buffers = a[2];
    if (buffers > 64 || 12 + skip + 12 + resources * 8 + buffers * 16 > len) { p->bad++; return; }
    for (uint32_t i = 0; i < buffers; i++) {
        uint64_t b[2];
        ring_read(p, table, size, rd + 12 + skip + 12 + resources * 8 + i * 16, b, 16);
        tally_buffer(p, task, b[0], b[1]);
    }
    p->execs++;
    if (p->execs % 2000 == 0) {
        fprintf(stderr, "pvgtally execs %llu bad %llu\n", (unsigned long long)p->execs, (unsigned long long)p->bad);
        for (int t = 0; t < 6; t++)
            for (int i = 0; i < 256; i++)
                if (p->counts[t][i]) fprintf(stderr, "pvgtally %d %d %llu\n", t, i, (unsigned long long)p->counts[t][i]);
    }
}

/* Commands that do something even without a GPU to run them. */
static void channel_command(HvPvgLite *p, const uint32_t *table, uint32_t size, uint32_t rd, const uint32_t *hdr) {
    uint32_t op = hdr[0] & 0xffff, args[32], skip = (hdr[0] >> 16) * 8; /* the barriers come first */
    uint32_t n = hdr[1] > 12 + skip ? hdr[1] - 12 - skip : 0;
    if (n > sizeof args) n = sizeof args;
    if (op == 0x38) {
        if (n < 16) return;   /* shorter than its own fixed arguments: not read, nothing updated (as with the op==8 swap below) */
        ring_read(p, table, size, rd + 12 + skip, args, 16);
        if (args[0] >> 1 < 512) p->task_root[args[0] >> 1] = args[3];
        return;
    }
    if (op == 0x44) {
        if (n < 28) return;   /* shorter than its own fixed arguments: not read, nothing updated */
        ring_read(p, table, size, rd + 12 + skip, args, 28);
        if (args[0] < 512) {
            p->task_objects[args[0]] = (uint64_t)args[2] << 32 | args[1];
            p->task_placement[args[0]] = (uint64_t)args[4] << 32 | args[3];
            if (p->tally) fprintf(stderr, "pvgobj list task %u objects %llx len %x placement %llx len %x\n", args[0], (unsigned long long)p->task_objects[args[0]], args[5], (unsigned long long)p->task_placement[args[0]], args[6]);
        }
        return;
    }
    /* pvg_metal.m's hv_pvg_metal_submit() treats 0x43 and 0x45 identically ([r exec:...] for both, same
       {task, resources, buffers} argument layout tally_exec() already parses) -- counting only 0x43 here
       would undercount real GPU exec commands by whichever of the two the guest happens to use. */
    if ((op == 0x43 || op == 0x45) && p->tally) tally_exec(p, table, size, rd, hdr[1], skip);
    if (p->metal) return; /* in order, on its worker */
    if (op != 1 && op != 2 && op != 8) return;
    if (op == 8 && n < 40) return;   /* as in hv_pvg_lite_command: a swap is 10 words; a shorter one is refused, not padded with zeros */
    memset(args, 0, sizeof args);
    ring_read(p, table, size, rd + 12 + skip, args, n);
    if (op == 1) display_set_page(p, (uint64_t)args[1] << 14);
    else if (op == 2) display_ack(p, args[1]);
    else display_swap(p, (uint64_t)args[3] << 32 | args[2], args);
}

/* The mapper's table: a u32 per 16 KB of descriptors (16 of them), physical
   address >> 12 with bit 0 meaning present. */
/* macOS 14's driver writes 0x200-byte descriptions, 32 to a 16 KB page; later ones 0x400, 16 to a page (upstream 7b557301, unverified here). The size of what the
   returned pointer covers is hv_pvg_lite_surface_size(). */
/* macOS 14's compact surface description (0x200 bytes, 0x40 header, 0x40 per plane) in the macOS 15 layout the library decodes (surface_writeback.c: u32 page list at 0, fourcc at 4,
   u64 alloc 0x18, width 0x20, height 0x28, row 0x30, plane count u8 0x3e, first byte u32 0x60, planes from 0x80 each 0x80: offset +8, size +0x18, width +0x20, height +0x28, row +0x30,
   bytes per element u16 +0x38). Field meanings are upstream's (Henge 7b557301 devices/pvg_metal.m newSurface / make_iosurface), NOT verified against a real macOS 14 guest:
   compact: alloc u32 +0x10, width << 8 u32 +0x14, height << 8 u32 +0x18, row u32 +0x1c, bytes per pixel u32 +0x20, plane count u32 +0x24 (a '1' for BGRA), no first-byte field (0);
   plane i at 0x40 + i * 0x40: +0x08 first visible byte, +0x0c offset, +0x10 size, +0x14 width << 8, +0x18 height << 8, +0x1c row, +0x20 bytes per element (a plane's first visible pixel
   moves its offset and size, as upstream does for video decoder buffers). */
int hv_pvg_lite_desc_is_compact(const uint8_t *d) {
    uint32_t planes, a;
    memcpy(&a, d + 0x10, 4), memcpy(&planes, d + 0x24, 4);
    /* In the new layout +0x24 is the high half of the u64 width (always 0); in the compact one it is the plane count. */
    return a != 0 && planes >= 1 && planes <= 4;
}

void hv_pvg_lite_desc_from_compact(const uint8_t *in, uint8_t *out /* 0x400 */) {
    memset(out, 0, 0x400);
    memcpy(out, in, 0x10);   /* page list, fourcc and the two words after it are the same place in both layouts */
    uint32_t a32, w32, h32, r32, planes;
    memcpy(&a32, in + 0x10, 4), memcpy(&w32, in + 0x14, 4), memcpy(&h32, in + 0x18, 4), memcpy(&r32, in + 0x1c, 4), memcpy(&planes, in + 0x24, 4);
    if (planes < 1) planes = 1;
    if (planes > 4) planes = 4;
    uint64_t alloc = a32, width = w32 >> 8, height = h32 >> 8, row = r32;
    memcpy(out + 0x18, &alloc, 8), memcpy(out + 0x20, &width, 8), memcpy(out + 0x28, &height, 8), memcpy(out + 0x30, &row, 8);
    out[0x3e] = (uint8_t)planes;
    for (uint32_t i = 0; i < planes; i++) {
        const uint8_t *cp = in + 0x40 + i * 0x40;
        uint8_t *pl = out + 0x80 + i * 0x80;
        uint32_t v[6], base;
        memcpy(v, cp + 0x0c, sizeof v), memcpy(&base, cp + 0x08, 4);
        uint64_t off = v[0], size = v[1], w = v[2] >> 8, h = v[3] >> 8, r = v[4];
        uint16_t bpe = (uint16_t)v[5];
        if (base > off && base - off < size) size -= base - off, off = base;
        memcpy(pl + 8, &off, 8), memcpy(pl + 0x18, &size, 8), memcpy(pl + 0x20, &w, 8), memcpy(pl + 0x28, &h, 8), memcpy(pl + 0x30, &r, 8), memcpy(pl + 0x38, &bpe, 2);
    }
}

uint32_t hv_pvg_lite_surface_size(HvPvgLite *p) { return p->old_driver ? 0x200 : 0x400; }
const uint8_t *hv_pvg_lite_surface(HvPvgLite *p, uint32_t mapping) {
    uint32_t per = p->old_driver ? 32 : 16, size = 0x4000 / per;
    uint64_t table = p->io_regs[0x10 / 8];
    uint32_t *e = table ? hv_phys_ptr(p->m, table + (mapping / per) * 4ull, 4) : NULL;
    if (!e || !(*e & 1)) return NULL;
    return hv_phys_ptr(p->m, ((uint64_t)(*e & ~1u) << 12) + (mapping % per) * (uint64_t)size, size);
}

uint8_t *hv_pvg_lite_display_page(HvPvgLite *p) {
    return p->display_pa ? hv_phys_ptr(p->m, p->display_pa, 0x4000) : NULL;
}

int hv_pvg_lite_cursor(HvPvgLite *p, int *x, int *y, int *flag) {
    const uint8_t *d = p ? hv_pvg_lite_display_page(p) : NULL;
    if (!d) return -1;
    uint32_t at = __atomic_load_n((const uint32_t *)(d + 0xe00), __ATOMIC_ACQUIRE);
    if (flag) *flag = d[0xe04];
    if (at == 0xffffffffu) return 0;
    if (x) *x = (int)(at & 0xffff);
    if (y) *y = (int)(at >> 16);
    return 1;
}

void hv_pvg_lite_set_cursor_listener(HvPvgLite *p, HvPvgCursorListener fn, void *ctx) {
    if (!p) return;
    p->cursor_ctx = ctx;
    __atomic_store_n(&p->cursor_fn, fn, __ATOMIC_RELEASE);
}

void hv_pvg_lite_cursor_stats(HvPvgLite *p, HvPvgCursorStats *o) {
    memset(o, 0, sizeof *o);
    if (!p) return;
    o->doorbells = __atomic_load_n(&p->cursor_db, __ATOMIC_RELAXED);
    o->changed = __atomic_load_n(&p->cursor_changed, __ATOMIC_RELAXED);
    o->no_page = __atomic_load_n(&p->cursor_no_page, __ATOMIC_RELAXED);
    o->hidden = __atomic_load_n(&p->cursor_hidden, __ATOMIC_RELAXED);
    o->listener_calls = __atomic_load_n(&p->cursor_calls, __ATOMIC_RELAXED);
    uint32_t w = __atomic_load_n(&p->cursor_last_word, __ATOMIC_RELAXED);
    o->seen = __atomic_load_n(&p->cursor_seen, __ATOMIC_RELAXED);
    o->last_flag = (int)__atomic_load_n(&p->cursor_last_flag, __ATOMIC_RELAXED);
    o->last_x = w == 0xffffffffu ? -1 : (int)(w & 0xffff);
    o->last_y = w == 0xffffffffu ? -1 : (int)(w >> 16);
}

/* INSTR-001 (DIAGNOSTIC ONLY, log only, G7_DIAG_CURSORFB=0 turns it off, default ON): WHEN the guest applied a pointer position. The guest's own feedback word at display page +0xe00
   (y << 16 | x, 0xffffffff = no pointer) is what hv_vm_pointer / the injector's closed loop read; a change of it seen at the +0x1220 doorbell is the moment the guest took a new position.
   Clock: CLOCK_MONOTONIC. mono_ms is the common key (the runner's INJECT / INPUT-POS lines carry the same mono_ms); vbl_t is the "t=+" clock of the vbl-diag lines (zero = the first vbl-diag
   note), printed as "none" when no vbl-diag line has been written yet. Lines are bounded: the first 16 changes, every change after >= 1000 ms without one (resume), a no-pointer <-> pointer
   change, a jump of >= 400 px in one doorbell (reset / teleport), and otherwise one line per 5 s that says how many changes were skipped; at most 400 lines per device.
     hengevm: pvg-lite: cursor-fb change #<n> why=<first|resume|visibility|jump|periodic> word=0x<hex> x=<n> y=<n> flag=<n> prev=0x<hex> since_prev_change_ms=<n> skipped=<n> mono_ms=<n> vbl_t=<+S.Xms|none> */
static int cursor_fb_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("G7_DIAG_CURSORFB"); v = !(e && e[0] == '0' && !e[1]); } return v; }
static void cursor_fb_note(HvPvgLite *p, uint32_t word, uint32_t prev, int flag, int first) {
    if (!cursor_fb_on()) return;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    uint64_t pc = __atomic_fetch_add(&p->cfb_changes, 1, __ATOMIC_RELAXED) + 1;
    uint64_t last = __atomic_exchange_n(&p->cfb_last_change_ns, now, __ATOMIC_RELAXED);
    uint64_t since_ms = last && now > last ? (now - last) / 1000000ull : 0;
    const char *why = NULL;
    if (pc <= 16 || first) why = "first";
    else if (since_ms >= 1000) why = "resume";
    else if ((word == 0xffffffffu) != (prev == 0xffffffffu)) why = "visibility";
    else if (word != 0xffffffffu && prev != 0xffffffffu) {
        int dx = (int)(word & 0xffff) - (int)(prev & 0xffff), dy = (int)(word >> 16) - (int)(prev >> 16);
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx >= 400 || dy >= 400) why = "jump";
    }
    uint64_t lastlog = __atomic_load_n(&p->cfb_last_log_ns, __ATOMIC_RELAXED);
    if (!why && now - lastlog >= 5000000000ull) why = "periodic";
    if (!why || __atomic_load_n(&p->cfb_lines, __ATOMIC_RELAXED) >= 400) { __atomic_fetch_add(&p->cfb_skipped, 1, __ATOMIC_RELAXED); return; }
    uint64_t skipped = __atomic_exchange_n(&p->cfb_skipped, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&p->cfb_last_log_ns, now, __ATOMIC_RELAXED);
    __atomic_fetch_add(&p->cfb_lines, 1, __ATOMIC_RELAXED);
    uint64_t e = __atomic_load_n(&p->vbl.epoch_ns, __ATOMIC_RELAXED);
    char vt[48];
    if (e && now >= e) snprintf(vt, sizeof vt, "+%llu.%llums", (unsigned long long)((now - e) / 1000000ull), (unsigned long long)(((now - e) / 100000ull) % 10ull)); else snprintf(vt, sizeof vt, "none");
    fprintf(stderr, "hengevm: pvg-lite: cursor-fb change #%llu why=%s word=0x%x x=%d y=%d flag=%d prev=0x%x since_prev_change_ms=%llu skipped=%llu mono_ms=%llu vbl_t=%s\n", (unsigned long long)pc, why, (unsigned)word,
            word == 0xffffffffu ? -1 : (int)(word & 0xffff), word == 0xffffffffu ? -1 : (int)(word >> 16), flag, (unsigned)prev, (unsigned long long)since_ms, (unsigned long long)skipped, (unsigned long long)(now / 1000000ull), vt);
}

/* The +0x1220 doorbell, for every backend (including none) and for the library's window. Counts, reads the page words, calls the listener. */
static void cursor_doorbell(HvPvgLite *p) {
    __atomic_fetch_add(&p->cursor_db, 1, __ATOMIC_RELAXED);
    int x = 0, y = 0, flag = 0;
    int rc = hv_pvg_lite_cursor(p, &x, &y, &flag);
    if (rc < 0) { __atomic_fetch_add(&p->cursor_no_page, 1, __ATOMIC_RELAXED); return; }
    if (rc == 0) __atomic_fetch_add(&p->cursor_hidden, 1, __ATOMIC_RELAXED);
    uint32_t word = rc ? (uint32_t)y << 16 | (uint32_t)x : 0xffffffffu;
    if (!__atomic_load_n(&p->cursor_seen, __ATOMIC_RELAXED) || word != __atomic_load_n(&p->cursor_last_word, __ATOMIC_RELAXED) || (uint32_t)flag != __atomic_load_n(&p->cursor_last_flag, __ATOMIC_RELAXED))
        __atomic_fetch_add(&p->cursor_changed, 1, __ATOMIC_RELAXED);
    {   /* INSTR-001 log only: a change of the WORD (not of the flag byte) is "the guest applied a position" */
        int seen0 = __atomic_load_n(&p->cursor_seen, __ATOMIC_RELAXED); uint32_t prev0 = __atomic_load_n(&p->cursor_last_word, __ATOMIC_RELAXED);
        if (!seen0 || word != prev0) cursor_fb_note(p, word, seen0 ? prev0 : 0xffffffffu, flag, !seen0);
    }
    __atomic_store_n(&p->cursor_last_word, word, __ATOMIC_RELAXED);
    __atomic_store_n(&p->cursor_last_flag, (uint32_t)flag, __ATOMIC_RELAXED);
    __atomic_store_n(&p->cursor_seen, 1, __ATOMIC_RELAXED);
    HvPvgCursorListener fn = __atomic_load_n(&p->cursor_fn, __ATOMIC_ACQUIRE);
    if (fn) { __atomic_fetch_add(&p->cursor_calls, 1, __ATOMIC_RELAXED); fn(p->cursor_ctx, rc == 1, rc == 1 ? x : -1, rc == 1 ? y : -1); }
}

void hv_pvg_lite_command(HvPvgLite *p, const uint32_t *cmd, uint32_t len) {
    uint32_t op = cmd[0] & 0xffff, skip = (cmd[0] >> 16) * 8;
    uint32_t n = len > 12 + skip ? len - 12 - skip : 0;
    const uint32_t *args = (const uint32_t *)((const uint8_t *)cmd + 12 + skip);
    if (op == 1 && n >= 8) display_set_page(p, (uint64_t)args[1] << 14);
    else if (op == 2 && n >= 8) display_ack(p, args[1]);
    else if (op == 8 && n >= 40) display_swap(p, (uint64_t)args[3] << 32 | args[2], args);   /* display_swap reads 10 words: a shorter swap is not one (it used to read past the command) */
}

static void do_channel(HvPvgLite *p, uint32_t ch) {
    uint64_t root = (uint64_t)reg(p, 0x101c) << 14, buf = (uint64_t)reg(p, 0x1030) << 14;
    if (!root || !buf || !ch) return;
    uint32_t *rec = hv_phys_ptr(p->m, root + 0x400 + 0x14 * (ch - 1), 0x14);
    if (!rec) return;
    uint32_t *table = hv_phys_ptr(p->m, (uint64_t)rec[4] << 14, 0x4000);
    if (!table) return;
    uint32_t pages = 0;
    while (pages < 0x1000 && table[pages]) pages++;
    if (!pages) return;
    if (ch >= MAX_CHANNELS || (p->draining & (1u << ch))) return; /* already being drained, further up */
    p->draining |= 1u << ch;
    uint32_t size = pages << 14, wr = __atomic_load_n(&rec[0], __ATOMIC_ACQUIRE), rd = rec[1], last = 0;
    int any = 0;
    /* As for the root ring: free-running counters, wr - rd is what is pending; more than the ring holds, or a command that does not fit in what is pending, drops the rest. */
    if ((uint32_t)(wr - rd) > size) {
        fprintf(stderr, "hengevm: pvg-lite: channel %u: %x bytes pending in a %x-byte ring; dropped\n", ch, (unsigned)(wr - rd), size);
        rd = wr;
    }
    while (rd != wr) {
        uint32_t pending = wr - rd, hdr[3] = {0, 0, 0};
        if (pending >= 12)
            for (int i = 0; i < 3; i++) {
                /* ring_read(), not a single (at>>14, at&0x3fff) split: that assumes the word never
                   straddles a boundary, but the channel table's per-16KB-page indirection can be
                   crossed by a 4-byte read near offset 0x3ffe. ring_read() already wraps and
                   re-indexes through the table one byte at a time, same as for payload copies. */
                uint8_t b4[4];
                ring_read(p, table, size, rd + 4u * i, b4, 4);
                hdr[i] = (uint32_t)b4[0] | (uint32_t)b4[1] << 8 | (uint32_t)b4[2] << 16 | (uint32_t)b4[3] << 24;
            }
        if (pending < 12 || hdr[1] < 12 || hdr[1] > pending || ((hdr[1] & 3) && g_strict_len4)) {
            fprintf(stderr, "hengevm: pvg-lite: channel %u: bad command %x length %x at %x (%x bytes pending)\n", ch, hdr[0], hdr[1], rd, pending);
            rd = wr;
            break;
        }
        if (p->log) fprintf(stderr, "hengevm: pvg-lite: ch %u op %x len %x stamp %x\n", ch, hdr[0], hdr[1], hdr[2]);
        {   /* HV_PVG_TRACE_FILE exists: the order commands reach the device in, with what a swap says */
            static const char *tf; static int tf_read;
            if (!tf_read) tf_read = 1, tf = getenv("HV_PVG_TRACE_FILE");
            if (tf && access(tf, F_OK) == 0) {
                uint32_t w[12] = {0};
                ring_read(p, table, size, rd + 12, w, hdr[1] - 12 < sizeof w ? hdr[1] - 12 : sizeof w);
                fprintf(stderr, "trace: dev ch %u op %x len %u stamp %x sub %x args %x %x %x %x %x %x %x %x\n", ch, hdr[0], hdr[1], hdr[2], p->submitted[ch], w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
            }
        }
        os_unfair_lock_lock(&p->layer_lock);
        if (!p->metal_tried) {
            p->metal_tried = 1;
            int none = getenv("HV_PVG_NO_METAL") != NULL;
            HvPvgMetal *metal = none ? NULL : p->be->create(p);
            p->be_state = none ? HV_PVG_BACKEND_NONE : metal ? HV_PVG_BACKEND_OK : HV_PVG_BACKEND_FAILED;
            if (metal && p->layer_set && p->be->set_layer) p->be->set_layer(metal, (void *)p->layer);
            atomic_store_explicit(&p->metal, metal, memory_order_release);
        }
        os_unfair_lock_unlock(&p->layer_lock);
        int blocked = 0;
        for (uint32_t k = 0; p->metal && k < hdr[0] >> 16 && !blocked; k++) {
            /* {channel, stamp}, as many as bits 31..16 say: this waits for that channel's
               work, such as a swap for the drawing of the frame it shows. All of it goes
               through one worker in order, so everything up to the stamp has to be handed
               over first, or the screen shows a frame half drawn. */
            uint32_t b[2] = {0, 0};
            ring_read(p, table, size, rd + 12 + 8 * k, b, 8);
            if (b[0] && b[0] < MAX_CHANNELS && b[0] != ch) {
                p->barriers++;
                if ((int32_t)(p->submitted[b[0]] - b[1]) < 0) {
                    p->barrier_drains++;
                    do_channel(p, b[0]);
                }
                if ((int32_t)(p->submitted[b[0]] - b[1]) < 0) {
                    if (++p->barrier_waits[ch] < 20000) { /* not written yet: this channel waits for a later poll */
                        p->barrier_retries++;
                        p->chan_pending |= 1u << ch;
                        blocked = 1;
                        break;
                    }
                    p->barrier_timeouts++;
                    fprintf(stderr, "hengevm: pvg-lite: channel %u gave up waiting for channel %u stamp %x (at %x)\n", ch, b[0], b[1], p->submitted[b[0]]);
                }
                p->barrier_waits[ch] = 0;
            }
        }
        if (blocked) break;
        channel_command(p, table, size, rd, hdr);
        p->submitted[ch] = hdr[2];
        if (p->metal) {
            uint32_t *copy = malloc(hdr[1]);
            ring_read(p, table, size, rd, copy, hdr[1]);
            p->be->submit(p->metal, p, ch, copy, hdr[1]);
        } else {
            last = hdr[2], any = 1;
        }
        rd += hdr[1];
    }
    __atomic_store_n(&rec[1], rd, __ATOMIC_RELEASE);
    p->draining &= ~(1u << ch);
    if (any) {
        uint32_t *stamp = guest32(p, buf + 4 * ch);
        if (stamp) __atomic_store_n(stamp, last, __ATOMIC_RELEASE);
        __atomic_fetch_or(&p->status, 1u << ch, __ATOMIC_ACQ_REL);
    }
}

#ifdef HV_WITH_LAGFX
/* LAGFX_ARM64_MAPPED_RELEASE=1 (op 2 -> the library) and LAGFX_ARM64_WRITE_SHADOW=1 (op 1 / op 2 -> the read-only ledger), both default off: with neither, hv_pvg_lagfx_mapper_wanted() is 0 and nothing below runs.
   The descriptor slot is read as it is NOW (at op 2 it may or may not still be there: unverified); the macOS 14 compact layout is converted as lagfx_surface_hook does. */
static void lagfx_mapper_events(HvPvgLite *p) {
    if (!p->lagfx || !hv_pvg_lagfx_mapper_wanted(p->lagfx)) return;
    uint64_t ring = p->io_regs[0], size = p->io_regs[0x8 / 8], want = p->io_regs[0x18 / 8];
    for (uint64_t i = p->io_regs[0x20 / 8]; i < want && size; i++) {
        uint32_t *e = hv_phys_ptr(p->m, ring + (i % size) * 16, 16);
        if (!e || (e[0] != 1 && e[0] != 2)) continue;
        uint64_t list = 0, alloc = 0; uint32_t first = 0;
        const uint8_t *d = hv_pvg_lite_surface(p, e[1]);
        if (d) {
            uint8_t snap[0x400], conv[0x400]; uint32_t n = hv_pvg_lite_surface_size(p);
            memset(snap, 0, sizeof snap); memcpy(snap, d, n < sizeof snap ? n : sizeof snap);
            if (hv_pvg_lite_desc_is_compact(snap)) { hv_pvg_lite_desc_from_compact(snap, conv); memcpy(snap, conv, sizeof snap); }
            uint32_t l; uint64_t a; memcpy(&l, snap, 4); memcpy(&a, snap + 0x18, 8); memcpy(&first, snap + 0x60, 4);
            if (l & 1u) list = (uint64_t)(l & ~1u) << 12, alloc = a;
        }
        hv_pvg_lagfx_mapper_event(p->lagfx, (int)e[0], e[1], list, alloc, first);
    }
}
#endif

/* The mapper's ring: surfaces coming and going. The guest waits for its interrupt. */
static void do_mapper(HvPvgLite *p) {
    if (p->tally) {
        uint64_t ring = p->io_regs[0], table = p->io_regs[0x10 / 8], size = p->io_regs[0x8 / 8], want = p->io_regs[0x18 / 8];
        for (uint64_t i = p->io_regs[0x20 / 8]; i < want && size; i++) {
            uint32_t *e = hv_phys_ptr(p->m, ring + (i % size) * 16, 16);
            uint32_t *t = table ? hv_phys_ptr(p->m, table, 64) : NULL;
            if (!e || !t) continue;
            fprintf(stderr, "pvgmap op %u id %u table %x %x %x %x\n", e[0], e[1], t[0], t[1], t[2], t[3]);
            uint32_t seg = e[1] / 16, idx = e[1] % 16;
            uint32_t *ta = hv_phys_ptr(p->m, table + seg * 4, 4);
            uint32_t *d = ta ? hv_phys_ptr(p->m, ((uint64_t)(*ta & ~1u) << 12) + idx * 0x400ull, 0x400) : NULL;
            if (d && e[0] == 1) {
                fprintf(stderr, "pvgdesc");
                for (int k = 0; k < 64; k++) fprintf(stderr, " %08x", d[k]);
                fprintf(stderr, "\n");
            }
        }
    }
    if (p->metal) {
        uint64_t ring = p->io_regs[0], size = p->io_regs[0x8 / 8], want = p->io_regs[0x18 / 8];
        for (uint64_t i = p->io_regs[0x20 / 8]; i < want && size; i++) {
            uint32_t *e = hv_phys_ptr(p->m, ring + (i % size) * 16, 16);
            if (e && e[0] == 2 && p->be->unmap) p->be->unmap(p->metal, e[1]);
        }
    }
#ifdef HV_WITH_LAGFX
    lagfx_mapper_events(p);
#endif
    p->io_regs[0x20 / 8] = p->io_regs[0x18 / 8];
    hv_gicv3_pend(p->gic, p->iosfc_irq);
}


/* [2026-11-26, EXPERIMENT, default OFF: HV_PVG_DISPLAY_EVENTS=1] Display event delivery as the public pvg-vulkan reference documents it (protocol facts only, no code):
   the shared page has a pending word at +0x100 the device ORs bits into and an enable word at +0x104 the guest owns (bit0 VBL, bit1 transaction/present complete,
   bit2 online, bit3 offline: never signalled); the guest's display ISR is entered through the display cause bit (1 << display index) of MMIO +0x1014, which reads
   and clears. This device never set +0x1014 (always read 0), and never signalled VBL, which the reference says paces WindowServer's frame production. With the
   flag on: a ~60 Hz VBL tick (only while the guest's enable word has bit0, and only that bit, as the reference requires) plus the cause bit on VBL and on swaps.
   Always on (flag or not, bounded): a line each time the guest's enable word changes, so the next log shows what the guest armed. Unverified on this guest. */
/* Requested by the runner (hv_pvg_lite_set_display_events, call before hv_vm_create): the clone runner scrubs every HV_* variable, so the env variable can never reach this
   device there. -1 = not set by a runner: fall back to HV_PVG_DISPLAY_EVENTS (tests, other runners). */
static int g_display_events = -1;
void hv_pvg_lite_set_display_events(int on) { g_display_events = on != 0; }
static int display_events_on(void) {
    static int v = -1;
    if (g_display_events >= 0) return g_display_events;
    if (v < 0) { const char *e = getenv("HV_PVG_DISPLAY_EVENTS"); v = e && *e && *e != '0'; }
    return v;
}
int hv_pvg_lite_display_events_applied(void) { return display_events_on(); }
/* Counters (only counted while the flag is on): VBL ticks sent, cause-bit signals (VBL + swap), guest reads of +0x1014 and how many of them returned a nonzero cause. */
static uint64_t c_vbl, c_cause, c_isr_reads, c_isr_nonzero;
static uint64_t c_vbl_b0, c_vbl_b3;   /* ticks sent per armed enable bit */
static uint64_t c_vbl_unread;   /* ticks sent while the same event bit was still set in +0x100 (the guest had not cleared the previous one): log only */
/* The display cause bit: with the library owning the MMIO window (HV_WITH_LAGFX and a device) +0x1014 is read from the library, so the bit goes there; otherwise into this device's own register. */
static void display_cause(HvPvgLite *p, uint32_t bits) {
    __atomic_fetch_add(&c_cause, 1, __ATOMIC_RELAXED);
#ifdef HV_WITH_LAGFX
    if (p->lagfx) { hv_pvg_lagfx_signal_display(p->lagfx, bits); return; }
#endif
    __atomic_fetch_or(&p->regs[(0x1014 - 0x1000) / 4], bits, __ATOMIC_RELEASE);
}
/* [2026-11-27, DIAGNOSTICS ONLY, g7-vbl-diag] See pvg_vbldiag.h. Everything below prints at most a fixed number of lines and changes nothing the guest can see. */
static uint64_t vbl_now_ns(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static void vbl_diag_read(HvPvgLite *p, uint64_t off, uint64_t v) {
    if (hv_vbldiag_reg_index(off) < 0) return;
    uint8_t *d = p->display_pa ? hv_phys_ptr(p->m, p->display_pa, 0x4000) : NULL;
    uint32_t p0 = 0, p100 = 0, p104 = 0;
    if (d) {
        p0 = __atomic_load_n((uint32_t *)(d + 0x0), __ATOMIC_ACQUIRE);
        p100 = __atomic_load_n((uint32_t *)(d + 0x100), __ATOMIC_ACQUIRE);
        p104 = __atomic_load_n((uint32_t *)(d + 0x104), __ATOMIC_ACQUIRE);
    }
    char line[256];
    if (hv_vbldiag_note_read(&p->vbl, off, (uint32_t)v, d != NULL, p0, p100, p104, vbl_now_ns(), line, sizeof line)) fprintf(stderr, "%s\n", line);
}
static void vbl_diag_tick(HvPvgLite *p, uint8_t *d, uint32_t en, uint32_t bits, uint32_t before, uint32_t cause, uint64_t now) {   /* cause = what this tick hands to the +0x1014 path (0 in the `upstream` experiment) */
    char line[320];
    uint32_t after = __atomic_load_n((uint32_t *)(d + 0x100), __ATOMIC_ACQUIRE);
    if (hv_vbldiag_note_tick(&p->vbl, en, bits, before, after, cause, now, line, sizeof line)) fprintf(stderr, "%s\n", line);
}
/* Totals plus the GIC's view of the gfx SPI, every ~5 s, at most 24 times (about 2 minutes), flag on or off (so an OFF run gives the baseline). */
static void vbl_diag_summary(HvPvgLite *p, uint64_t now) {
    HvVblDiag *v = &p->vbl;   /* per device, not static: a second device (a test) gets its own first line */
    if (v->sum_lines >= 24 || (v->sum_last_ns && now - v->sum_last_ns < 5000000000ull)) return;
    v->sum_last_ns = now; v->sum_lines++;
    char buf[900];
    hv_vbldiag_summary(&p->vbl, now, buf, sizeof buf);
    fprintf(stderr, "%s\n", buf);
    HvGicWatch w; HvGicWatchState s;
    if (p->gic && hv_gicv3_watch_get(p->gic, &w, &s)) {
        uint64_t e = __atomic_load_n(&p->vbl.epoch_ns, __ATOMIC_RELAXED);
#define REL(x) (unsigned long long)((x) > e ? ((x) - e) / 1000000ull : 0)
        fprintf(stderr, "hengevm: pvg-lite: vbl-diag gic spi=%d pend_calls=%llu coalesced(already latched)=%llu while_active=%llu while_disabled=%llu iar=%llu eoir=%llu dir=%llu clear_without_active=%llu "
                "active_ms[max=%llu avg=%llu n=%llu] first_pend=+%llums first_iar=+%llums last_pend=+%llums last_iar=+%llums last_eoir=+%llums "
                "now[latch=%u level=%u active=%u enabled=%u edge=%u group=%u prio=%u target_cpu=%d irq_line0=%d fiq_line0=%d pmr0=%llx ctlr0=%llx igrpen1_0=%llx depth0=%d]\n",
                w.intid, (unsigned long long)w.pend_calls, (unsigned long long)w.pend_coalesced, (unsigned long long)w.pend_while_active, (unsigned long long)w.pend_disabled,
                (unsigned long long)w.iar, (unsigned long long)w.eoir, (unsigned long long)w.dir, (unsigned long long)w.eoir_without_active,
                (unsigned long long)(w.active_ns_max / 1000000ull), (unsigned long long)(w.active_ns_n ? w.active_ns_sum / w.active_ns_n / 1000000ull : 0), (unsigned long long)w.active_ns_n,
                REL(w.first_pend_ns), REL(w.first_iar_ns), REL(w.last_pend_ns), REL(w.last_iar_ns), REL(w.last_eoir_ns),
                s.latch, s.level, s.active, s.enabled, s.edge, s.group, s.priority, s.target_cpu, s.irq_line_cpu0, s.fiq_line_cpu0,
                (unsigned long long)s.pmr_cpu0, (unsigned long long)s.icc_ctlr_cpu0, (unsigned long long)s.igrpen1_cpu0, s.depth_cpu0);
#undef REL
    }
}

/* LAGFX_VBL_EXP (read once; an explicit hv_pvg_lite_set_vbl_exp() wins, for tests). Unset, "" or "0" = 0 = unchanged. Names: tick_none (V3': the 60 Hz tick sends nothing: no +0x100 bit, no cause bit, no interrupt; everything
   else unchanged), bit3_once (V3'': the tick sends nothing except bit 3 exactly once, at the first tick after the first swap, only if the guest armed bit 3), swap_no_or2 (V4: a swap does not OR 0x2 into +0x100; the
   cause bit and everything else unchanged), bit3_on_enable (integ7b, a SEPARATE experiment from bit3_once: the tick sends nothing except bit 3 exactly once, at the first display tick at which the guest's enable word has bit 3 set,
   independent of any swap: the tick that follows the enable write, at most one 16.7 ms tick period after the poll sees it, not inside the MMIO write itself; bit3_once keeps its meaning: first tick after the first swap). "send 0x8 only" is deliberately NOT a mode: with the guest's enable mask 0xC the current tick (en & 9) is 0x8 already. upstream (reproduces the ORIGINAL upstream Henge, commit 0fa98dbb: at the same ~60 Hz pacing, while display events are ON and the guest enable word has bit 3, OR 8 into +0x100 and pend the GPU interrupt, nothing else: tick_bits = en & 8, no display_cause()/+0x1014 update on the tick, and none in the swap path either, so this device never sets +0x1014; the swap's |= 2 stays. NOTE: upstream describes 8 (bit 3) as the display REFRESH event, while the older comment near the display-events block calls bit 3 "offline"; the two readings conflict and this mode does not decide between them). An unrecognized value changes nothing and is said in the init line. */
static const char *const vbl_exp_names[VBL_EXP_N] = {"0", "tick_none", "bit3_once", "swap_no_or2", "bit3_on_enable", "upstream"};
int hv_pvg_lite_vbl_exp_parse(const char *s) {
    if (!s || !*s) return VBL_EXP_NONE;
    for (int i = 0; i < VBL_EXP_N; i++) if (!strcmp(s, vbl_exp_names[i])) return i;
    return -1;
}
static int g_vbl_exp = -1;
void hv_pvg_lite_set_vbl_exp(int mode) { g_vbl_exp = mode < 0 || mode >= VBL_EXP_N ? -1 : mode; }
static int vbl_exp(void) {
    static int v = -1;
    if (g_vbl_exp >= 0) return g_vbl_exp;
    if (v < 0) { int r = hv_pvg_lite_vbl_exp_parse(getenv("LAGFX_VBL_EXP")); v = r < 0 ? 0 : r; }
    return v;
}
static void vbl_exp_line(const HvPvgLite *p, const char *what) {
    const char *e = getenv("LAGFX_VBL_EXP");
    int r = g_vbl_exp >= 0 ? g_vbl_exp : hv_pvg_lite_vbl_exp_parse(e);
    char nm[80];
    if (r < 0) snprintf(nm, sizeof nm, "0 (UNRECOGNIZED value '%.40s', treated as 0)", e ? e : ""); else snprintf(nm, sizeof nm, "%s", vbl_exp_names[r]);
    fprintf(stderr, "g7-vbl: %s exp=%s display_events=%s delivered_bit0=%llu bit1=%llu bit2=%llu bit3=%llu tick_suppressed=%llu swap_or2_skipped=%llu swaps=%llu bit3_sent=%d bit3_sent_at_swaps=%llu (bits ORed into page+0x100 by this device; bit2 = the mode-change flag; LAGFX_VBL_EXP unset/0 = unchanged behaviour)\n",
            what, nm, display_events_on() ? "on" : "off",
            (unsigned long long)p->ev_bit[0], (unsigned long long)p->ev_bit[1], (unsigned long long)p->ev_bit[2], (unsigned long long)p->ev_bit[3], (unsigned long long)p->ev_tick_suppressed, (unsigned long long)p->ev_swap_or2_skipped, (unsigned long long)p->swaps, p->ev_bit3_sent, (unsigned long long)p->ev_bit3_enable_swaps);
}
static void vbl_exp_report(HvPvgLite *p, uint64_t now) {   /* every ~5 s, at most 40 lines, only while an experiment is selected */
    static uint64_t last; static int n;
    if (vbl_exp() == VBL_EXP_NONE || n >= 40 || (last && now - last < 5000000000ull)) return;
    last = now; n++; vbl_exp_line(p, "counters");
}
void hv_pvg_lite_vbl_exp_counters(const HvPvgLite *p, uint64_t bits[4], uint64_t *tick_suppressed, uint64_t *swap_or2_skipped) {
    if (!p) return;
    if (bits) for (int i = 0; i < 4; i++) bits[i] = p->ev_bit[i];
    if (tick_suppressed) *tick_suppressed = p->ev_tick_suppressed;
    if (swap_or2_skipped) *swap_or2_skipped = p->ev_swap_or2_skipped;
}

static void display_events_tick(HvPvgLite *p) {
    uint8_t *d = p->display_pa ? hv_phys_ptr(p->m, p->display_pa, 0x4000) : NULL;
    if (!d) return;
    static uint32_t last_en = 0xffffffffu; static unsigned logged;
    uint32_t en = __atomic_load_n((uint32_t *)(d + 0x104), __ATOMIC_ACQUIRE);
    if (display_events_on()) {   /* a bounded stats line every ~5 s while the experiment is on */
        struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
        static uint64_t last_stat; uint64_t n0 = (uint64_t)t0.tv_sec * 1000000000ull + (uint64_t)t0.tv_nsec;
        if (n0 - last_stat >= 5000000000ull) { last_stat = n0; fprintf(stderr, "hengevm: pvg-lite: display events: enable=%x vbl_sent=%llu cause_signals=%llu guest_cause_reads=%llu (nonzero %llu) ticks_with_event_still_set=%llu page+0=%x page+100=%x\n", (unsigned)en,
            (unsigned long long)c_vbl, (unsigned long long)c_cause, (unsigned long long)c_isr_reads, (unsigned long long)c_isr_nonzero, (unsigned long long)c_vbl_unread,
            (unsigned)__atomic_load_n((uint32_t *)(d + 0x0), __ATOMIC_ACQUIRE), (unsigned)__atomic_load_n((uint32_t *)(d + 0x100), __ATOMIC_ACQUIRE)); }
    }
    if (en != last_en && logged < 32) {
        fprintf(stderr, "hengevm: pvg-lite: display enable word +104 = %x (events %s)\n", (unsigned)en, display_events_on() ? "on" : "off");
        { uint64_t n = vbl_now_ns(); fprintf(stderr, "hengevm: pvg-lite: vbl-diag enable word change %x -> %x t=+%llu.%llums page+100=%x\n", (unsigned)last_en, (unsigned)en, VBL_MS_ARGS(hv_vbldiag_epoch(&p->vbl, n)), (unsigned)__atomic_load_n((uint32_t *)(d + 0x100), __ATOMIC_ACQUIRE)); }
        logged++;
    }
    vbl_diag_summary(p, vbl_now_ns());
    last_en = en;
    /* [2026-11-27, EXPERIMENT, unverified] The first experiment gated the tick on enable bit0 only; this guest armed 0xc (bits 2 and 3) for the whole run and never bit0, so that gate
       could never open (vbl_sent stayed 0). Which armed bit paces the display is not established from our own data, so a tick is now sent for each armed bit among {bit0, bit3}
       (the guest asked for it; nothing is forced for bits it did not arm). Bit2 (online) is the library's one-shot. Counters per bit are logged. */
    uint32_t tick_bits = vbl_exp() == VBL_EXP_UPSTREAM ? (en & 8u) : (en & 9u);   /* upstream: bit 3 only */
    if (vbl_exp() != VBL_EXP_NONE) { struct timespec rs; clock_gettime(CLOCK_MONOTONIC, &rs); vbl_exp_report(p, (uint64_t)rs.tv_sec * 1000000000ull + (uint64_t)rs.tv_nsec); }
    if (!display_events_on() || !tick_bits) return;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    static uint64_t last_ns; static uint64_t nvbl;
    if (now - last_ns < 16666667ull) return;
    last_ns = now;
    {   /* g7-vbl experiments: the tick's pacing above is untouched; only what it SENDS changes (nothing for tick_none; bit 3 once for bit3_once) */
        int ex = vbl_exp();
        if (ex == VBL_EXP_TICK_NONE) { p->ev_tick_suppressed++; return; }
        if (ex == VBL_EXP_BIT3_ON_ENABLE) {
            if (!p->ev_bit3_sent && (en & 8u)) { tick_bits = 8u; p->ev_bit3_sent = 1; p->ev_bit3_enable_swaps = p->swaps; }
            else { p->ev_tick_suppressed++; return; }
        }
        if (ex == VBL_EXP_BIT3_ONCE) {
            if (!p->ev_bit3_sent && p->swaps >= 1 && (en & 8u)) { tick_bits = 8u; p->ev_bit3_sent = 1; }
            else { p->ev_tick_suppressed++; return; }
        }
    }
    uint32_t before = __atomic_fetch_or((uint32_t *)(d + 0x100), tick_bits, __ATOMIC_RELEASE);
    if (before & tick_bits) __atomic_fetch_add(&c_vbl_unread, 1, __ATOMIC_RELAXED);
    vbl_diag_tick(p, d, en, tick_bits, before, vbl_exp() == VBL_EXP_UPSTREAM ? 0u : 1u, now);   /* diagnostics only: the page word around our OR, before the cause bit and the interrupt */
    if (vbl_exp() != VBL_EXP_UPSTREAM) display_cause(p, 1u);   /* upstream mode: no +0x1014 cause bit on the tick */
    hv_gicv3_pend(p->gic, p->gfx_irq);
    __atomic_fetch_add(&c_vbl, 1, __ATOMIC_RELAXED);
    if (tick_bits & 1u) __atomic_fetch_add(&c_vbl_b0, 1, __ATOMIC_RELAXED);
    if (tick_bits & 8u) __atomic_fetch_add(&c_vbl_b3, 1, __ATOMIC_RELAXED);
    if (tick_bits & 1u) p->ev_bit[0]++;
    if (tick_bits & 8u) p->ev_bit[3]++;
    if (++nvbl == 1 || nvbl % 600 == 0) fprintf(stderr, "hengevm: pvg-lite: display ticks sent: %llu (armed bits %x; bit0 %llu bit3 %llu)\n", (unsigned long long)nvbl, (unsigned)tick_bits, (unsigned long long)c_vbl_b0, (unsigned long long)c_vbl_b3);
}

/* Device work no doorbell took care of: a channel that had to wait for another one's work. */
void hv_pvg_lite_poll(HvPvgLite *p) {
    if (!p) return;
#ifdef HV_WITH_LAGFX
    if (p->lagfx) hv_pvg_lagfx_poll(p->lagfx);
#endif
    display_events_tick(p);
    uint32_t chans = p->chan_pending;
    if (chans) {
        p->chan_pending = 0;
        for (uint32_t ch = 1; ch < MAX_CHANNELS; ch++)
            if (chans & (1u << ch)) do_channel(p, ch);
        if (__atomic_load_n(&p->status, __ATOMIC_ACQUIRE)) hv_gicv3_pend(p->gic, p->gfx_irq);
    }
}

static uint64_t gfx_read(void *opaque, uint64_t off, unsigned size) {
    HvPvgLite *p = opaque;
    uint64_t v = 0;
    switch (off) {
    case 0x100c:
        do_root(p); /* the driver spins on this waiting for ring space */
        v = p->root_rp;
        break;
    case 0x1018:
        v = __atomic_exchange_n(&p->status, 0, __ATOMIC_ACQ_REL);
        break;
    case 0x1014:
        if (display_events_on()) { v = __atomic_exchange_n(&p->regs[(0x1014 - 0x1000) / 4], 0, __ATOMIC_ACQ_REL); __atomic_fetch_add(&c_isr_reads, 1, __ATOMIC_RELAXED); if (v) __atomic_fetch_add(&c_isr_nonzero, 1, __ATOMIC_RELAXED); break; }
        v = p->regs[(off - 0x1000) / 4];
        break;
    case 0x122c: v = 1; break;
    default:
        if (off >= 0x1000 && off < 0x2000) v = p->regs[(off - 0x1000) / 4];
        break;
    }
    (void)size;
    vbl_diag_read(p, off, v);   /* diagnostics only */
    return v;
}

static void gfx_write(void *opaque, uint64_t off, uint64_t v, unsigned size) {
    HvPvgLite *p = opaque;
    (void)size;
    if (off >= 0x1000 && off < 0x2000) p->regs[(off - 0x1000) / 4] = (uint32_t)v;
    if (off == 0x1008) note_doorbell(p, 0); else if (off == 0x1020 && v < MAX_CHANNELS) note_doorbell(p, (uint32_t)v);   /* diagnostic only */
    /* Doorbells are answered here, on the CPU that rang: no waiting for CPU 0 to come by. */
    if (off == 0x1008) {
        do_root(p);
        hv_gicv3_pend(p->gic, p->gfx_irq);
    } else if (off == 0x1020 && v < MAX_CHANNELS) {
        do_channel(p, (uint32_t)v);
        if (__atomic_load_n(&p->status, __ATOMIC_ACQUIRE)) hv_gicv3_pend(p->gic, p->gfx_irq);
    } else if (p->log && off != 0x1020) {
        fprintf(stderr, "hengevm: pvg-lite: write +%llx = %llx\n", (unsigned long long)off, (unsigned long long)v);
    }
    if (off == 0x1220) cursor_doorbell(p);   /* the display's doorbell: the pointer moved (device level: counted and passed on whatever the backend is) */
    if (off == 0x1220 && p->metal && p->be->cursor_moved) p->be->cursor_moved(p->metal);
}

static uint64_t iosfc_read(void *opaque, uint64_t off, unsigned size) {
    HvPvgLite *p = opaque;
    (void)size;
    if (off == 0x1028) return 1;
    return off >= 0x1000 && off < 0x1040 ? p->io_regs[(off - 0x1000) / 8] : 0;
}

static void iosfc_write(void *opaque, uint64_t off, uint64_t v, unsigned size) {
    HvPvgLite *p = opaque;
    (void)size;
    if (off >= 0x1000 && off < 0x1040) p->io_regs[(off - 0x1000) / 8] = v;
    if (off == 0x1018) do_mapper(p);
}

/* See the doc comment in pvg_lite.h. Pure read-back of p->execs/p->bad/p->counts under no lock: the same
   relaxed-read pattern tally_exec()'s own periodic dump already uses on these same fields from the device's
   single update thread -- this adds a second reader (the diagnostic report, after the run has ended and the
   device is quiescent), not a new field or a new write path. */
void hv_pvg_lite_tally_snapshot(HvPvgLite *p, uint64_t *execs, uint64_t *bad, uint64_t counts_out[6][256]) {
    if (execs) *execs = p ? p->execs : 0;
    if (bad) *bad = p ? p->bad : 0;
    if (counts_out) {
        if (p) memcpy(counts_out, p->counts, sizeof p->counts);
        else memset(counts_out, 0, 6 * 256 * sizeof(uint64_t));
    }
}

#ifdef HV_WITH_LAGFX
/* The gfx window handed to libapplegfx-vulkan (S7). Same shape as gfx_read/gfx_write; the library does the command decoding.
   Two modes. Default: the window is an ordinary device, the machine takes dev_mu around every access (the hv_dev_lock_cls calls below are then recursive no-ops).
   HV_LOCK_NARROW bit 2 (HV_LK_NARROW_GPU): the window is self_locked, the machine takes NO lock, and these functions take dev_mu only for the short sections that touch this device's
   own state (diagnostics, the cursor listener) and RELEASE it before the library call, which runs under the library's own lagfx_mu (devices/pvg_lagfx.c, "Lock order"). */
static uint64_t gfx_read_lagfx(void *opaque, uint64_t off, unsigned size) {
    HvPvgLite *p = opaque;
    (void)size;
    uint64_t v = hv_pvg_lagfx_read(p->lagfx, off);
    if (hv_vbldiag_reg_index(off) >= 0) { hv_dev_lock_cls(p->m, HV_LK_GPU); vbl_diag_read(p, off, v); hv_dev_unlock(p->m); }   /* diagnostics only: the library's value, unchanged */
    return v;
}

/* The library's Display ops (1/2/8) land in the same decoder the built-in device uses, so the shared page and the swapped surface are the ones
   hv_pvg_lite_live_surface_bgra() already reads. They arrive from inside a library entry (lagfx_mu held, possibly dev_mu not): the display state is dev_mu's, so dev_mu is taken here
   (recursive when the doorbell already holds it). The surface descriptor is COPIED under dev_mu into a per-thread buffer and that copy is returned: the pointer the library gets stays valid
   whatever the guest does to the mapper afterwards (it used to be a pointer into guest memory returned after the lock was released). */
static const uint8_t *lagfx_surface_hook(void *opaque, uint32_t mapping) {
    HvPvgLite *p = opaque;
    static __thread uint8_t snap[0x400];
    hv_dev_lock_cls(p->m, HV_LK_GPU);
    const uint8_t *d = hv_pvg_lite_surface(p, mapping);
    if (d) {
        uint32_t n = hv_pvg_lite_surface_size(p);
        memset(snap, 0, sizeof snap);
        memcpy(snap, d, n < sizeof snap ? n : sizeof snap);
        /* The library decodes the macOS 15 layout only. A macOS 14 (compact) description is translated here, decided by the description itself (hv_pvg_lite_desc_is_compact:
           +0x24 is 0 in the macOS 15 layout), because the library never tells this device which driver the guest has (see THREE_WAY_CONFLICTS_2.md). */
        if (hv_pvg_lite_desc_is_compact(snap)) { static __thread uint8_t conv[0x400]; hv_pvg_lite_desc_from_compact(snap, conv); memcpy(snap, conv, sizeof snap); }
    }   /* only what the mapper covers (0x200 for the old driver) */
    hv_dev_unlock(p->m);
    return d ? snap : NULL;
}

static void lagfx_display_hook(void *opaque, const uint32_t *cmd, uint32_t len) {
    HvPvgLite *p = opaque;
    hv_dev_lock_cls(p->m, HV_LK_GPU);
    hv_pvg_lite_command(p, cmd, len);
    hv_dev_unlock(p->m);
}

static void lagfx_lost_hook(void *opaque) { hv_pvg_lite_gpu_lost_note((HvPvgLite *)opaque); }

static void gfx_write_lagfx(void *opaque, uint64_t off, uint64_t v, unsigned size) {
    HvPvgLite *p = opaque;
    (void)size;
    hv_dev_lock_cls(p->m, HV_LK_GPU);   /* this device's own state only; released before the library runs */
    if (off == 0x1008) note_doorbell(p, 0); else if (off == 0x1020 && v < MAX_CHANNELS) note_doorbell(p, (uint32_t)v);   /* diagnostic only */
    /* Diagnostic mirror of the register window (hv_pvg_lite_chan_diag reads the shared-page PFN from it). Nothing else on the lagfx path reads p->regs. */
    if (off >= 0x1000 && off < 0x2000) __atomic_store_n(&p->regs[(off - 0x1000) / 4], (uint32_t)v, __ATOMIC_RELAXED);
    if (off == 0x1220) cursor_doorbell(p);   /* the library does not implement it (it logs "unhandled MMIO write"); the write is still forwarded, unchanged */
    hv_dev_unlock(p->m);
    hv_pvg_lagfx_write(p->lagfx, off, v);
}
#endif

HvPvgLite *hv_pvg_lite_create(HvMachine *m, HvGic *gic, uint64_t gfx_pa, uint64_t iosfc_pa, int gfx_irq, int iosfc_irq) {
    HvPvgLite *p = calloc(1, sizeof *p);
    p->layer_lock = OS_UNFAIR_LOCK_INIT;
    atomic_init(&p->metal, NULL);
    p->be = hv_pvg_apple_backend();
    p->m = m;
    p->gic = gic;
    p->gfx_irq = gfx_irq;
    p->iosfc_irq = iosfc_irq;
    p->log = getenv("HV_PVG_LITE_LOG") != NULL;
    vbl_exp_line(p, "init");   /* one line: which VBL experiment (if any) this run has, and the counters (zero here) */
    p->tally = getenv("HV_PVG_TALLY") != NULL;
    hv_gicv3_watch(gic, gfx_irq);   /* diagnostics only: counts pend / IAR / EOIR of this SPI, changes nothing */
#ifdef HV_WITH_LAGFX
    /* Opt-in only: built with HV_WITH_LAGFX AND HV_PVG_LAGFX set AND the library accepts the device. Anything else keeps the path below, byte for byte. */
#ifdef HV_PVG_LAGFX_DEFAULT_ON
    /* The lagfx-only clone runner: it scrubs every HV_* variable from its environment at start, so the switch cannot be an HV_ variable there; the build itself says "on". */
    if (1) {
#else
    if (getenv("HV_PVG_LAGFX")) {
#endif
        const char *why = NULL;
        p->lagfx = hv_pvg_lagfx_create(m, gic, gfx_irq, &why);
        if (p->lagfx) {
            fprintf(stderr, "hengevm: pvg-lite: gfx window -> libapplegfx-vulkan\n");
            hv_pvg_lagfx_set_display_hook(p->lagfx, lagfx_display_hook, p);
            hv_pvg_lagfx_set_surface_hook(p->lagfx, lagfx_surface_hook, p);
            hv_pvg_lagfx_set_lost_hook(p->lagfx, lagfx_lost_hook, p);
            hv_wbg_init(&p->wbg);
            if (hv_lk_narrow() & (HV_LK_NARROW_PUMP | HV_LK_NARROW_GPU)) hv_pvg_lagfx_set_wbguard(p->lagfx, &p->wbg);   /* only a narrow path that copies outside dev_mu needs the write-back guard */
            hv_machine_add_mmio(m, gfx_pa, 0x10000, p, gfx_read_lagfx, gfx_write_lagfx, "gfx");
            if (hv_lk_narrow() & HV_LK_NARROW_GPU) {
                hv_machine_mmio_set_self_locked(m, gfx_pa);
                p->gfx_selflocked = 1;
                fprintf(stderr, "hengevm: pvg-lite: HV_LOCK_NARROW bit 2: the gfx window runs under lagfx_mu, the drain is outside dev_mu\n");
            }
        } else {
            fprintf(stderr, "hengevm: pvg-lite: libapplegfx-vulkan refused (%s); using the built-in gfx device\n", why ? why : "no reason");
        }
    }
    if (!p->lagfx)
#endif
    hv_machine_add_mmio(m, gfx_pa, 0x10000, p, gfx_read, gfx_write, "gfx");
    hv_machine_add_mmio(m, iosfc_pa, 0x10000, p, iosfc_read, iosfc_write, "iosurface");
    return p;
}
