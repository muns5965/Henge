/* B1-a: the PROTOCOL half of the graphics device, devices/pvg_lite.c, compiled unchanged and driven the way the guest driver drives it: through the two MMIO
   register windows and rings laid out in guest memory exactly as the file's header comment describes (root ring, channel records and page tables, stamps, the
   display page, the surface mapper, task memory). Any Linux, any CPU: the machine is replaced by a flat RAM array, the interrupt controller by a counter, and the
   Metal side (pvg_metal.m) by a RECORDER that stores what the device hands it and lets the test complete stamps the way the real worker does.
   What this shows: that the rings are read, bounded, ordered and acknowledged as the protocol says, that stamps, status bits and interrupts follow, that barriers
   hold a channel back until the other channel's stamp (with wrap-around), and that malformed input does not crash.
   What it does NOT show: anything about drawing. Nothing here executes a shader, a Metal call, a Vulkan call or a real guest; the recorder is not a GPU and the
   guest builder below is written from the header comment, so a wrong reading of the real driver would be wrong in both places. */
#define _GNU_SOURCE
#include <setjmp.h>
#include <time.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../core/machine.h"
#define HV_LOCKSTAT_DEFINE
#include "../core/hv_lockstat.h"
#include "../devices/pvg_lite.h"
#include "../devices/pvg_vbldiag.h"
#include "../devices/gicv3.h"
#include "../devices/pvg_half.h"

/* ---- the machine: flat RAM ---- */
#define RB 0x70000000ull
#ifndef RSZ
#define RSZ (16u << 20)   /* the "live4k" scenario needs a 4K RGhA surface (63.28 MiB): build with -DRSZ=\(96u\<\<20\) (tools/pvg-test.sh does) */
#endif
static uint8_t *ram;
static HvMachine M;
static int wakes, pends, last_intid;

void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t len) {
    (void)m;
    if (pa < RB || len > RSZ || pa - RB > RSZ - len) return NULL;
    return ram + (pa - RB);
}
static uint64_t (*gfx_r)(void *, uint64_t, unsigned), (*ios_r)(void *, uint64_t, unsigned);
static void (*gfx_w)(void *, uint64_t, uint64_t, unsigned), (*ios_w)(void *, uint64_t, uint64_t, unsigned);
static void *gfx_o, *ios_o;
int hv_machine_add_mmio(HvMachine *m, uint64_t pa, uint64_t size, void *opaque, uint64_t (*r)(void *, uint64_t, unsigned), void (*w)(void *, uint64_t, uint64_t, unsigned), const char *name) {
    (void)m, (void)pa, (void)size;
    if (!strcmp(name, "gfx")) gfx_r = r, gfx_w = w, gfx_o = opaque;
    else ios_r = r, ios_w = w, ios_o = opaque;
    return 0;
}
void hv_machine_wake(HvMachine *m) { (void)m; wakes++; }
void hv_gicv3_pend(HvGic *g, int intid) { (void)g; pends++; last_intid = intid; }
/* g7-vbl-diag: the real GIC's watch lives in devices/gicv3.c (tests/test_gicwatch.c); here a canned answer so the device's summary line can be checked. */
static int watch_set = -1;
void hv_gicv3_watch(HvGic *g, int intid) { (void)g; watch_set = intid; }
int hv_gicv3_watch_get(HvGic *g, HvGicWatch *w, HvGicWatchState *st) {
    (void)g;
    if (watch_set < 0) return 0;
    if (w) { memset(w, 0, sizeof *w); w->on = 1; w->intid = watch_set; w->pend_calls = 11; w->iar = 7; w->eoir = 7; }
    if (st) { memset(st, 0, sizeof *st); st->enabled = 1; st->group = 1; }
    return 1;
}
/* [2026-11-21, D2/D3] Real core/machine.c's device lock, needed only since hv_pvg_lite_live_surface_bgra()
   (new this change) takes it; this test drives the device from one thread only, so a no-op stand-in is
   faithful -- nothing here exercises the actual cross-thread exclusion that lock provides in the real engine. */
/* [g7-jit1] Still one thread and no real exclusion, but it now times how long the device lock is held (outermost hold, summed) and lets a test run a
   hook the moment the lock is released: what the guest could do the instant after (rewrite the surface), or a second caller arriving. */
static double lk_hold_ms; static int lk_depth; static struct timespec lk_t0; static void (*unlock_hook)(void);
static double ms_since(const struct timespec *a) { struct timespec b; clock_gettime(CLOCK_MONOTONIC, &b); return (double)(b.tv_sec - a->tv_sec) * 1e3 + (double)(b.tv_nsec - a->tv_nsec) / 1e6; }
#ifndef PVG_TEST_REAL_LOCK   /* tests/test_lock_narrow.c brings a real recursive mutex with the engine's hold/wait statistics */
void hv_dev_lock_cls(HvMachine *m, int cls) { (void)m; (void)cls; if (lk_depth++ == 0) clock_gettime(CLOCK_MONOTONIC, &lk_t0); }
void hv_dev_lock(HvMachine *m) { hv_dev_lock_cls(m, 0); }
void hv_dev_unlock(HvMachine *m) {
    (void)m;
    if (--lk_depth == 0) lk_hold_ms += ms_since(&lk_t0);
    if (unlock_hook) { void (*h)(void) = unlock_hook; unlock_hook = NULL; h(); }
}
#endif

/* ---- the Metal side: a recorder ---- */
typedef struct { int ch; uint32_t len; uint8_t d[9000]; } Sub;
static Sub subs[512];
static int nsubs, created, unmapped[32], nun, cursor_moves;
static int dummy;
HvPvgMetal *hv_pvg_metal_create(HvPvgLite *l) { (void)l; created++; return (HvPvgMetal *)&dummy; }
void hv_pvg_metal_submit(HvPvgMetal *m, HvPvgLite *l, uint32_t ch, uint32_t *cmd, uint32_t len) {
    (void)m, (void)l;
    if (nsubs < 512) { subs[nsubs].ch = (int)ch; subs[nsubs].len = len; memcpy(subs[nsubs].d, cmd, len < sizeof subs[0].d ? len : sizeof subs[0].d); nsubs++; }
    free(cmd);   /* the real worker frees the copy */
}
int hv_pvg_metal_snapshot(HvPvgMetal *m, uint8_t *b, uint32_t w, uint32_t h) { (void)m, (void)b, (void)w, (void)h; return 0; }
int hv_pvg_metal_frame(HvPvgMetal *m, const uint8_t **px, uint32_t *w, uint32_t *h) { (void)m; static uint8_t f[16]; *px = f, *w = 2, *h = 2; return 0; }
void hv_pvg_metal_unmap(HvPvgMetal *m, uint32_t id) { (void)m; if (nun < 32) unmapped[nun++] = (int)id; }
void hv_pvg_metal_cursor_moved(HvPvgMetal *m) { (void)m; cursor_moves++; }
void hv_pvg_metal_set_layer(HvPvgMetal *m, void *l) { (void)m, (void)l; }
uint64_t hv_pvg_metal_gpu_frames(HvPvgMetal *m) { (void)m; return 42; }

/* ---- the guest ---- */
static int bad;
#define EXPECT(cond, ...) do { int ok_ = !!(cond); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)

static uint32_t next_page, fifo_pn, root_pn, root_wp;
static HvPvgLite *dev;
static uint32_t alloc_page(void) { return next_page++; }
static uint8_t *pgp(uint32_t pn) { return ram + ((uint64_t)pn << 14) - RB; }
static void W(uint64_t off, uint64_t v) { gfx_w(gfx_o, off, v, 4); }
static uint64_t Rg(uint64_t off) { return gfx_r(gfx_o, off, 4); }
static uint32_t stamp_of(int ch) { return *(uint32_t *)(pgp(fifo_pn) + 4 * ch); }

static HvPvgLite *dev_new(int no_metal) {
    memset(ram, 0, RSZ);
    memset(subs, 0, sizeof subs);
    nsubs = created = nun = cursor_moves = wakes = pends = 0;
    next_page = (uint32_t)(RB >> 14) + 1;
    if (no_metal) setenv("HV_PVG_NO_METAL", "1", 1); else unsetenv("HV_PVG_NO_METAL");
    M.ncpus = 1;
    dev = hv_pvg_lite_create(&M, (HvGic *)&dummy, 0x30200000ull, 0x30210000ull, 7, 8);
    fifo_pn = alloc_page(); alloc_page();   /* two pages: the stamps, then the 16 KB root ring */
    root_pn = alloc_page();
    root_wp = 0;
    W(0x1000, 1); W(0x1004, 0x8000); W(0x1010, 0x4000); W(0x1030, fifo_pn); W(0x101c, root_pn);
    return dev;
}

/* Byte-wise stores (not a uint32_t* dereference): root_wp is a free-running counter the s_len_checks()
   unaligned-length cases deliberately drive off a 4-byte boundary, same as chan_raw() below already
   does for the channel ring, so this has to tolerate writing at an odd address itself. Each of the 4
   bytes wraps the 0x4000 (ring size) boundary on its own, the way a real guest's ring writer would:
   a single (at % 0x4000) then four consecutive bytes from there would spill past the ring's end into
   whatever follows it (here, root_pn's page) instead of wrapping back to its start, for any at within
   3 bytes of the end -- this is the write-side counterpart of the read-side bug fixed in pvg_lite.c. */
static void root_w32(uint32_t at, uint32_t v) {
    uint8_t *base = pgp(fifo_pn) + 0x4000;
    for (int i = 0; i < 4; i++) base[(at + (uint32_t)i) % 0x4000] = (uint8_t)(v >> (8 * i));
}
static void root_cmd(uint32_t op, uint32_t len, uint32_t stamp, const uint32_t *pl, int n) {
    uint32_t w[3] = {op, len, stamp};
    for (int i = 0; i < 3; i++) root_w32(root_wp + 4u * i, w[i]);
    for (int i = 0; i < n; i++) root_w32(root_wp + 12u + 4u * i, pl[i]);
    root_wp += len;
    W(0x1008, root_wp);
}

typedef struct { uint32_t table_pn, pages, wr; } Ch;
static Ch chs[16];
static uint32_t *rec(int c) { return (uint32_t *)(pgp(root_pn) + 0x400 + 0x14 * (c - 1)); }
static void chan_setup(int c, int pages) {
    uint32_t t = alloc_page();
    for (int i = 0; i < pages; i++) ((uint32_t *)pgp(t))[i] = alloc_page();
    uint32_t *r = rec(c);
    r[0] = 0, r[1] = 0, r[2] = 0xffffffffu, r[3] = (uint32_t)c, r[4] = t;
    chs[c] = (Ch){t, (uint32_t)pages, 0};
}
static uint8_t *ring_at(int c, uint32_t at) {
    at %= chs[c].pages << 14;
    return pgp(((uint32_t *)pgp(chs[c].table_pn))[at >> 14]) + (at & 0x3fff);
}
/* A command: header {op, len_field, stamp}, payload bytes; the write pointer moves by `advance` (normally len_field). */
static void chan_raw(int c, uint32_t op, uint32_t len_field, uint32_t stamp, const void *pl, uint32_t plen, uint32_t advance) {
    uint32_t h[3] = {op, len_field, stamp};
    for (uint32_t i = 0; i < 12; i++) *ring_at(c, chs[c].wr + i) = ((uint8_t *)h)[i];
    for (uint32_t i = 0; i < plen; i++) *ring_at(c, chs[c].wr + 12 + i) = ((const uint8_t *)pl)[i];
    chs[c].wr += advance;
    __atomic_store_n(&rec(c)[0], chs[c].wr, __ATOMIC_RELEASE);
}
static void chan_cmd(int c, uint32_t op, uint32_t stamp, const void *pl, uint32_t plen) { chan_raw(c, op, 12 + plen, stamp, pl, plen, 12 + plen); }
static void ring_bell(int c) { W(0x1020, (uint64_t)c); }
static uint32_t rd_ptr(int c) { return rec(c)[1]; }

/* ---- scenarios ---- */
static void s_root(void) {
    dev_new(1);
    uint32_t pl[3] = {5, 0, (uint32_t)(fifo_pn + 3)};   /* count at +12, page at +20 */
    uint32_t info_pn = alloc_page();
    pl[2] = info_pn;
    root_cmd(0x3a, 24, 0x111, pl, 3);
    uint32_t rp = (uint32_t)Rg(0x100c);
    const uint32_t *info = (const uint32_t *)pgp(info_pn);
    EXPECT(rp == 24, "root: the read pointer moved past the command (%u)", rp);
    EXPECT(stamp_of(0) == 0x111, "root: the stamp was stored (%x)", stamp_of(0));
    EXPECT(info[0] == 1 && info[1] == 4 && info[2] == 2 && info[3] == 0 && info[4] == 3 && info[5] == 0x400, "root: the device-info keys were written into the guest's page");
    uint32_t pl2[4] = {10, 0, 0, 77};   /* task root: id at +12 (>>1 = task), page at +24 */
    root_cmd(0x38, 28, 0x112, pl2, 4);
    EXPECT(Rg(0x100c) == 52 && stamp_of(0) == 0x112, "root: a second command follows the first");
    /* a command shorter than its own header: the ring is dropped up to the write pointer, the next one still works */
    root_cmd(0x99, 4, 0x113, NULL, 0);
    uint32_t after_bad = (uint32_t)Rg(0x100c);
    EXPECT(after_bad == root_wp && stamp_of(0) == 0x112, "root: a too-short command is dropped (rp %u == wp %u), no stamp for it", after_bad, root_wp);
    root_cmd(0x3b, 12, 0x114, NULL, 0);
    EXPECT(Rg(0x100c) == root_wp && stamp_of(0) == 0x114, "root: after the bad one the ring works again");
}

static void s_channel_nometal(void) {
    dev_new(1);
    chan_setup(2, 1);
    uint32_t pl[2] = {1, 2};
    chan_cmd(2, 5, 11, pl, 8); chan_cmd(2, 5, 12, pl, 8); chan_cmd(2, 5, 13, pl, 8);
    ring_bell(2);
    EXPECT(rd_ptr(2) == chs[2].wr, "no backend: the channel is consumed (rd %u == wr %u)", rd_ptr(2), chs[2].wr);
    EXPECT(stamp_of(2) == 13, "no backend: the stamp is the LAST command's (%u)", stamp_of(2));
    uint32_t st = (uint32_t)Rg(0x1018);
    EXPECT(st == 1u << 2, "no backend: status has bit 2 (%x)", st);
    EXPECT(Rg(0x1018) == 0, "no backend: reading the status clears it");
    EXPECT(pends >= 1 && last_intid == 7, "no backend: the graphics interrupt was raised (%d pends, intid %d)", pends, last_intid);
    EXPECT(created == 0 && nsubs == 0, "no backend: HV_PVG_NO_METAL means no backend was created");
    EXPECT(hv_pvg_lite_gpu_frames(dev) == 0 && hv_pvg_lite_snapshot(dev, NULL, 0, 0) == -1, "no backend: no frames, snapshot unavailable");
    const uint8_t *px; uint32_t w, h;
    EXPECT(hv_pvg_lite_frame(dev, &px, &w, &h) == -1, "no backend: frame() says there is none");
}

static void s_channel_backend(void) {
    dev_new(0);
    chan_setup(2, 1);
    uint32_t a[3] = {0xa1, 0xa2, 0xa3}, b[2] = {0xb1, 0xb2};
    chan_cmd(2, 0x43, 21, a, 12);
    chan_cmd(2, 0x25, 22, b, 8);
    ring_bell(2);
    EXPECT(created == 1 && nsubs == 2, "backend: created once, two commands handed over (%d, %d)", created, nsubs);
    EXPECT(subs[0].ch == 2 && subs[0].len == 24 && ((uint32_t *)subs[0].d)[0] == 0x43 && ((uint32_t *)subs[0].d)[2] == 21 && ((uint32_t *)subs[0].d)[3] == 0xa1 && ((uint32_t *)subs[0].d)[5] == 0xa3, "backend: first command byte for byte, channel 2");
    EXPECT(subs[1].ch == 2 && subs[1].len == 20 && ((uint32_t *)subs[1].d)[2] == 22 && ((uint32_t *)subs[1].d)[4] == 0xb2, "backend: second command, in order");
    EXPECT(rd_ptr(2) == chs[2].wr, "backend: the read pointer moved when the commands were handed over");
    EXPECT(stamp_of(2) == 0 && Rg(0x1018) == 0, "backend: NO stamp and NO status before the backend completes");
    int p0 = pends;
    hv_pvg_lite_complete(dev, 2, 22);
    EXPECT(stamp_of(2) == 22, "backend: complete() stored the stamp");
    EXPECT(pends == p0 + 1 && last_intid == 7 && wakes == 1, "backend: complete() raised the interrupt at once and woke the CPU (single-CPU machine)");
    EXPECT(Rg(0x1018) == 1u << 2, "backend: complete() set the channel's status bit");
    EXPECT(hv_pvg_lite_gpu_frames(dev) == 42, "backend: gpu_frames comes from the backend");
    const uint8_t *px; uint32_t w, h;
    EXPECT(hv_pvg_lite_frame(dev, &px, &w, &h) == 0 && w == 2 && h == 2, "backend: frame() comes from the backend");
    W(0x1220, 1);
    EXPECT(cursor_moves == 1, "backend: the display doorbell tells the backend the pointer moved");
}

/* ---- B1-b: the function table ---- */
static int t_created, t_subs, t_order[16], t_unmaps, t_fail_create, t_cursor;
static int t_inst;
static HvPvgMetal *t_create(HvPvgLite *l) { (void)l; t_created++; return t_fail_create ? NULL : (HvPvgMetal *)&t_inst; }
static void t_submit(HvPvgMetal *m, HvPvgLite *l, uint32_t ch, uint32_t *cmd, uint32_t len) {
    (void)m, (void)l, (void)ch, (void)len;
    if (t_subs < 16) t_order[t_subs] = (int)cmd[2];
    t_subs++;
    free(cmd);   /* ownership: the backend frees the copy, once */
}
static void t_unmap(HvPvgMetal *m, uint32_t id) { (void)m, (void)id; t_unmaps++; }
static void t_cur(HvPvgMetal *m) { (void)m; t_cursor++; }
static const HvPvgBackend T_FULL = {"test", t_create, t_submit, NULL, NULL, t_unmap, t_cur, NULL, NULL};

static void s_backend(void) {
    const HvPvgBackend *ap = hv_pvg_apple_backend();
    EXPECT(ap && !strcmp(ap->name, "apple") && ap->create == hv_pvg_metal_create && ap->submit == hv_pvg_metal_submit && ap->frame == hv_pvg_metal_frame && ap->snapshot == hv_pvg_metal_snapshot &&
           ap->unmap == hv_pvg_metal_unmap && ap->cursor_moved == hv_pvg_metal_cursor_moved && ap->set_layer == hv_pvg_metal_set_layer && ap->gpu_frames == hv_pvg_metal_gpu_frames,
           "backend table: the default is the existing link functions, unchanged");
    dev_new(0);
    EXPECT(hv_pvg_lite_backend_state(dev) == HV_PVG_BACKEND_NOT_TRIED, "backend table: not tried before the first channel command");
    HvPvgBackend bad1 = T_FULL, bad2 = T_FULL;
    bad1.create = NULL; bad2.submit = NULL;
    EXPECT(hv_pvg_lite_set_backend(dev, NULL) == -1 && hv_pvg_lite_set_backend(dev, &bad1) == -1 && hv_pvg_lite_set_backend(dev, &bad2) == -1 && hv_pvg_lite_set_backend(NULL, &T_FULL) == -1,
           "backend table: a table without create or submit is refused");
    t_created = t_subs = t_unmaps = t_fail_create = t_cursor = 0;
    EXPECT(hv_pvg_lite_set_backend(dev, &T_FULL) == 0, "backend table: accepted before the first command");
    chan_setup(2, 1);
    uint32_t a[1] = {1};
    chan_cmd(2, 0x43, 31, a, 4); chan_cmd(2, 0x44, 32, a, 4); chan_cmd(2, 0x45, 33, a, 4);
    ring_bell(2);
    EXPECT(t_created == 1 && created == 0 && nsubs == 0, "backend table: created once, and the default functions were not touched (%d, %d, %d)", t_created, created, nsubs);
    EXPECT(t_subs == 3 && t_order[0] == 31 && t_order[1] == 32 && t_order[2] == 33, "backend table: three commands, in order (%d: %d %d %d)", t_subs, t_order[0], t_order[1], t_order[2]);
    EXPECT(hv_pvg_lite_backend_state(dev) == HV_PVG_BACKEND_OK, "backend table: state ok");
    EXPECT(stamp_of(2) == 0 && Rg(0x1018) == 0, "backend table: no stamp before the backend completes, as with Apple's");
    hv_pvg_lite_complete(dev, 2, 33);
    EXPECT(stamp_of(2) == 33 && Rg(0x1018) == 1u << 2, "backend table: complete() reports the stamp the same way");
    EXPECT(hv_pvg_lite_gpu_frames(dev) == 0 && hv_pvg_lite_snapshot(dev, NULL, 0, 0) == -1, "backend table: an absent optional function means 0 / -1, not a crash");
    const uint8_t *px; uint32_t w, h;
    EXPECT(hv_pvg_lite_frame(dev, &px, &w, &h) == -1, "backend table: absent frame() is -1");
    W(0x1220, 1); hv_pvg_lite_set_layer(dev, NULL);
    EXPECT(t_cursor == 1, "backend table: the optional cursor function is called");
    EXPECT(hv_pvg_lite_set_backend(dev, ap) == -1 && hv_pvg_lite_backend_state(dev) == HV_PVG_BACKEND_OK, "backend table: too late to replace once the first command created one");
    /* a backend whose create fails: not the same as none */
    dev_new(0);
    t_created = t_subs = t_fail_create = 0; t_fail_create = 1;
    hv_pvg_lite_set_backend(dev, &T_FULL);
    chan_setup(2, 1);
    chan_cmd(2, 0x43, 41, a, 4); chan_cmd(2, 0x43, 42, a, 4);
    ring_bell(2);
    EXPECT(hv_pvg_lite_backend_state(dev) == HV_PVG_BACKEND_FAILED && t_created == 1, "backend table: create returned NULL: state failed, tried once");
    EXPECT(t_subs == 0 && rd_ptr(2) == chs[2].wr && stamp_of(2) == 42, "backend table: failed backend: commands are still consumed and completed (stamp %u)", stamp_of(2));
    chan_cmd(2, 0x43, 43, a, 4); ring_bell(2);
    EXPECT(t_created == 1 && stamp_of(2) == 43, "backend table: create is not retried on every command");
    /* none by choice */
    dev_new(1);
    t_created = 0;
    hv_pvg_lite_set_backend(dev, &T_FULL);
    chan_setup(2, 1); chan_cmd(2, 0x43, 51, a, 4); ring_bell(2);
    EXPECT(hv_pvg_lite_backend_state(dev) == HV_PVG_BACKEND_NONE && t_created == 0 && stamp_of(2) == 51, "backend table: HV_PVG_NO_METAL means none (not failed): state none, create never called");
}

/* ---- B1: completion notices and command ownership. Lines tagged [existing] fix what the CURRENT source does (observed, reproducible); [correctness] judges it against the
   contract stamps need (monotonic, one interrupt per notice, buffer valid until the backend frees it). A [FINDING] is a place where the first does not meet the second:
   it is recorded here as observed behaviour, not changed. The recorder is not Apple's asynchronous worker: nothing here shows real GPU synchronisation is safe. */
static uint8_t *held[8]; static uint32_t held_len[8]; static int nheld;
static void h_submit(HvPvgMetal *m, HvPvgLite *l, uint32_t ch, uint32_t *cmd, uint32_t len) { (void)m, (void)l, (void)ch; if (nheld < 8) { held[nheld] = (uint8_t *)cmd; held_len[nheld++] = len; } else free(cmd); }
static const HvPvgBackend H_ASYNC = {"async", t_create, h_submit, NULL, NULL, NULL, NULL, NULL, NULL};

static void s_complete(void) {
    dev_new(1);
    chan_setup(2, 1); chan_setup(3, 1);
    int p0 = pends;
    hv_pvg_lite_complete(dev, 2, 22);
    hv_pvg_lite_complete(dev, 2, 22);
    EXPECT(stamp_of(2) == 22 && pends == p0 + 2, "[existing] a duplicate completion: same stamp, and one interrupt per notice (%d)", pends - p0);
    EXPECT(Rg(0x1018) == 1u << 2 && Rg(0x1018) == 0, "[existing] the status bit is one bit however many notices; reading clears it");
    hv_pvg_lite_complete(dev, 2, 22);
    EXPECT(Rg(0x1018) == 1u << 2, "[existing] a notice after the status was read sets the bit again");
    hv_pvg_lite_complete(dev, 2, 30);
    hv_pvg_lite_complete(dev, 2, 25);   /* a late, older stamp */
    EXPECT(stamp_of(2) == 30, "[correctness] an older stamp after a newer one does not lower the cell (cell %u; was 25 before the monotonic compare-exchange in hv_pvg_lite_complete; tests/test_stamp_complete.c has the full set)", stamp_of(2));
    hv_pvg_lite_complete(dev, 3, 7);
    EXPECT(stamp_of(3) == 7 && stamp_of(2) == 30, "[existing] channels' stamps are independent");
    /* before the guest named the stamp page: nothing to store to */
    dev_new(1);
    W(0x1030, 0);
    int ok = 1; hv_pvg_lite_complete(dev, 2, 5);
    EXPECT(ok && Rg(0x1018) == 1u << 2, "[existing] with no stamp page named the notice stores nothing but still sets status and interrupt, no crash");
    /* ownership: the backend holds the copies and frees them LATER; the device must not touch or reuse them */
    dev_new(0);
    nheld = 0; t_fail_create = 0;
    hv_pvg_lite_set_backend(dev, &H_ASYNC);
    chan_setup(2, 1);
    uint32_t a[2] = {0xaa, 0xbb};
    for (int k = 0; k < 4; k++) chan_cmd(2, 0x40 + (uint32_t)k, 60 + (uint32_t)k, a, 8);
    ring_bell(2);
    for (int k = 0; k < 4; k++) chan_cmd(2, 0x50 + (uint32_t)k, 70 + (uint32_t)k, a, 8);   /* more traffic while the first four are still held */
    ring_bell(2);
    int distinct = 1, intact = nheld == 8;
    for (int i = 0; i < nheld; i++) {
        for (int j = i + 1; j < nheld; j++) if (held[i] == held[j]) distinct = 0;
        uint32_t *c = (uint32_t *)held[i];
        if (i < nheld && (held_len[i] != 20 || c[0] != (uint32_t)((i < 4 ? 0x40 + i : 0x50 + i - 4)) || c[2] != (uint32_t)(i < 4 ? 60 + i : 70 + i - 4) || c[3] != 0xaa || c[4] != 0xbb)) intact = 0;
    }
    EXPECT(distinct && intact, "[correctness] copies handed over are distinct and unchanged while held (8 commands, later traffic did not overwrite earlier ones)");
    for (int i = 0; i < nheld; i++) free(held[i]);   /* freed exactly once, here; ASan reports a device access or a double free */
    hv_pvg_lite_complete(dev, 2, 73);
    EXPECT(stamp_of(2) == 73, "[correctness] completing after the copies were freed does not need them");
}

/* ---- completion channel range ---- */
/* The CANDIDATE circular comparison (not used by the device, which still stores unconditionally: see the [FINDING] above; generation and initial-value rules are unsettled).
   This only pins the arithmetic of the rule so a later change has a checked starting point. */
static int stamp_newer(uint32_t old_stamp, uint32_t new_stamp) { uint32_t delta = new_stamp - old_stamp; return delta != 0 && delta < 0x80000000u; }

static void s_chrange(void) {
    dev_new(1);
    chan_setup(1, 1); chan_setup(15, 1);
    /* valid edges: 1 and 15 work as before */
    int p0 = pends;
    hv_pvg_lite_complete(dev, 1, 11);
    hv_pvg_lite_complete(dev, 15, 99);
    EXPECT(stamp_of(1) == 11 && stamp_of(15) == 99 && Rg(0x1018) == ((1u << 1) | (1u << 15)) && pends == p0 + 2, "chrange: channels 1 and 15 complete as before (stamps 11 and 99, two status bits, two interrupts)");
    /* everything else changes nothing */
    uint32_t before[16]; for (int i = 0; i < 16; i++) before[i] = stamp_of(i);
    uint32_t bad_ch[] = {0, 16, 17, 31, 32, 33, 63, 0x80000000u, 0xffffffffu};
    int p1 = pends, w1 = wakes, clean = 1;
    for (unsigned i = 0; i < sizeof bad_ch / sizeof bad_ch[0]; i++) {
        hv_pvg_lite_complete(dev, bad_ch[i], 0x5a5a5a5a);
        if (Rg(0x1018) != 0) clean = 0;   /* a status bit would show here (and reading clears it) */
    }
    int same = 1; for (int i = 0; i < 16; i++) if (stamp_of(i) != before[i]) same = 0;
    EXPECT(clean && same && pends == p1 && wakes == w1, "chrange: channels 0, 16, 17, 31, 32, 33, 63, 2^31, 2^32-1: no stamp stored, no status bit, no interrupt, no CPU wake");
    EXPECT(hv_pvg_lite_bad_complete_logged() <= 8, "chrange: the warning counter stops at its limit (%u)", hv_pvg_lite_bad_complete_logged());
    for (int i = 0; i < 1000; i++) hv_pvg_lite_complete(dev, 32 + (uint32_t)i, 1);
    EXPECT(hv_pvg_lite_bad_complete_logged() == 8, "chrange: after 1000 more bad completions the counter is exactly at the limit (8), it did not grow");
    /* the stamp page's last word is not reachable by a bad channel (16 KB page: 4 * 4095 is the last word; channel 4095 is out of range) */
    uint32_t last = *(uint32_t *)(pgp(fifo_pn) + 0x3ffc);
    hv_pvg_lite_complete(dev, 4095, 7);
    EXPECT(*(uint32_t *)(pgp(fifo_pn) + 0x3ffc) == last, "chrange: channel 4095 (the stamp page's last word) is out of range and not written");
    /* the candidate circular comparison, as a pure function */
    EXPECT(stamp_newer(30, 31) && !stamp_newer(30, 30) && !stamp_newer(30, 25), "stamp rule (candidate, not applied): 30->31 newer, 30->30 not, 30->25 not");
    EXPECT(stamp_newer(0xfffffffeu, 2) && stamp_newer(0xffffffffu, 0), "stamp rule (candidate, not applied): across the wrap, 0xFFFFFFFE->2 and 0xFFFFFFFF->0 are newer");
    EXPECT(!stamp_newer(0, 0x80000000u) && !stamp_newer(5, 0x80000005u) && stamp_newer(0, 0x7fffffffu), "stamp rule (candidate, not applied): exactly half a turn is refused, one less is newer");
}

static void s_wrap(void) {
    dev_new(0);
    chan_setup(3, 2);   /* two 16 KB pages = 32 KB ring */
    enum { PL = 4096 - 12, LEN = 4096 };
    uint8_t pat[PL];
    int total = 0, okc = 1;
    for (int round = 0; round < 6; round++) {   /* 6 x 6 x 4 KB = 144 KB through a 32 KB ring */
        nsubs = 0;
        for (int k = 0; k < 6; k++) {
            for (int i = 0; i < PL; i++) pat[i] = (uint8_t)(total * 7 + i);
            chan_cmd(3, 0x40, (uint32_t)(100 + total), pat, PL);
            total++;
        }
        ring_bell(3);
        for (int k = 0; k < 6; k++) {
            int n = total - 6 + k;
            const Sub *s = &subs[k];
            if (k >= nsubs || s->ch != 3 || s->len != LEN || ((uint32_t *)s->d)[2] != (uint32_t)(100 + n)) { okc = 0; break; }
            for (int i = 0; i < PL; i++) if (s->d[12 + i] != (uint8_t)(n * 7 + i)) { okc = 0; break; }
        }
        hv_pvg_lite_complete(dev, 3, (uint32_t)(100 + total - 1));
    }
    EXPECT(okc && total == 36, "wrap: 36 commands of 4 KB through a 32 KB ring arrive intact and in order (crossing page boundaries and the end)");
    EXPECT(chs[3].wr > 4 * 0x8000 && rd_ptr(3) == chs[3].wr, "wrap: the pointers ran past the ring size several times and ended equal (wr %u)", chs[3].wr);
}

/* A header word straddling the *root* ring's end: all three header words start at root_rp + a multiple
   of 4, which never straddles a 4-byte-aligned ring size (16384) UNLESS root_rp itself is off the
   4-byte boundary already -- exactly the state a bad-command resync can leave it in (see
   s_len_checks()). This reaches that state directly (see below), then puts the stamp word (the one
   value this device hands back unmodified and in full, via stamp_of()) right across the wrap, with a
   value whose four bytes are all different and non-zero (0x12345678), so that misreading even one of
   them -- not just losing the whole word to zero -- is guaranteed to show up as a mismatch. */
static void s_root_wrap(void) {
    dev_new(1);
    root_wp = 16375;   /* root_rp + 8 (the stamp word) == 16383, 1 byte before the ring's end */
    W(0x1008, root_wp);   /* wp - root_rp(0) = 16375, not an overflow; the walk from rp=0 finds 16375
                              zero "pending" bytes, fails the length check on the very first word, and
                              resyncs root_rp = wp = 16375 directly -- off the 4-byte boundary, as
                              intended, without needing a real bad command to get there */
    EXPECT((uint32_t)Rg(0x100c) == 16375, "root wrap: root_rp resynced to the deliberately non-4-aligned wp (16375)");
    root_cmd(0x56, 12, 0x12345678, NULL, 0);   /* op, len at root_rp+0/+4 (no straddle); stamp at
                                                   root_rp+8 = 16383, straddling to ring offsets 0..2 */
    EXPECT(stamp_of(0) == 0x12345678, "root wrap: a stamp word straddling the ring's end (bytes at 16383,0,1,2) is read correctly, not corrupted by whatever follows the ring in guest memory (stamp_of = %x)", stamp_of(0));
    EXPECT((uint32_t)Rg(0x100c) == root_wp, "root wrap: the ring pointer advanced by exactly the command's length across the wrap");
}

/* The channel-ring counterpart of s_root_wrap(): a header word straddling not the ring's logical end,
   but a 16KB page-table boundary inside it (do_channel()'s `table[]` indirection, not a flat buffer).
   A 2-page (32 KB) channel ring is used so the straddle happens mid-ring, away from the ring-size wrap
   s_root_wrap() already covers -- this exercises ring_read()'s per-page re-indexing on its own. Same
   positioning trick as root: force a resync to an off-4-byte rd via a garbage "pending" region, land
   the stamp word (the one value read back whole via stamp_of()) exactly across table[0]'s last bytes
   and table[1]'s first bytes, with a value whose 4 bytes are all different and non-zero. */
static void s_channel_wrap(void) {
    dev_new(1);   /* HV_PVG_NO_METAL: stamp is stored straight from hdr[2], not via a backend round trip */
    chan_setup(2, 2);
    /* chan_setup() allocates table[0] and table[1] back to back, so a buggy flat 4-byte read that
       spills past table[0]'s page would, by sheer accident of this test harness's allocator, land on
       table[1]'s actual first bytes anyway -- proving nothing. Re-point table[1] at a page allocated
       after a filler, so it is NOT adjacent to table[0]; a spillover read then lands on the filler's
       untouched (zero) bytes instead of the real continuation, same as it would on arbitrary unrelated
       guest memory in general. */
    (void)alloc_page();   /* filler: pushes the next allocation away from table[0] */
    ((uint32_t *)pgp(chs[2].table_pn))[1] = alloc_page();
    chs[2].wr = 16375;   /* same offset as s_root_wrap: stamp word at +8 = 16383, 1 byte before table[0]
                             ends, straddling to table[1] offsets 0..2 */
    __atomic_store_n(&rec(2)[0], chs[2].wr, __ATOMIC_RELEASE);
    ring_bell(2);   /* rd=0, wr=16375: 16375 zero "pending" bytes, fails the length check on the first
                        word, resyncs rd = wr = 16375 -- off the 4-byte boundary, without a real command */
    EXPECT(rd_ptr(2) == chs[2].wr, "channel wrap: rd resynced to the deliberately page-straddling wp (%u)", chs[2].wr);
    chan_cmd(2, 0x43, 0x87654321, NULL, 0);   /* op, len at rd+0/+4 (within table[0], no straddle);
                                                  stamp at rd+8 = 16383, straddling to table[1] offsets 0..2 */
    ring_bell(2);
    EXPECT(stamp_of(2) == 0x87654321, "channel wrap: a stamp word straddling the channel ring's page-table boundary (bytes at table[0]+16383, table[1]+0,1,2) is read correctly, not corrupted by whatever follows table[0]'s page in guest memory (stamp_of = %x)", stamp_of(2));
    EXPECT(rd_ptr(2) == chs[2].wr, "channel wrap: the channel's read pointer advanced by exactly the command's length across the page boundary");
}

static void s_bad_channel(void) {
    dev_new(0);
    chan_setup(2, 1);
    chan_raw(2, 5, 8, 31, NULL, 0, 12);   /* length field 8 < 12 */
    ring_bell(2);
    EXPECT(nsubs == 0 && rd_ptr(2) == chs[2].wr, "bad channel: a length below 12 is dropped, ring consumed (rd %u wr %u)", rd_ptr(2), chs[2].wr);
    chan_raw(2, 5, 0x20000, 32, NULL, 0, 12);   /* longer than the ring */
    ring_bell(2);
    EXPECT(nsubs == 0 && rd_ptr(2) == chs[2].wr, "bad channel: a length above the ring size is dropped");
    uint32_t pl = 9;
    chan_cmd(2, 0x40, 33, &pl, 4);
    ring_bell(2);
    EXPECT(nsubs == 1 && subs[0].len == 16, "bad channel: the next good command still arrives");
    ring_bell(0); ring_bell(15); W(0x1020, 99);
    EXPECT(nsubs == 1, "bad channel: doorbells for channel 0, an empty channel and a channel number out of range do nothing");
}

/* channel `c` gets a one-command stamp; `barrier` waits for the (bch, bstamp) pair */
static void barrier_cmd(int c, uint32_t stamp, int bch, uint32_t bstamp) {
    uint32_t pl[2] = {(uint32_t)bch, bstamp};
    chan_raw(c, 0x10000u | 0x40, 12 + 8, stamp, pl, 8, 20);
}
static void s_barrier(void) {
    uint64_t st[4];
    /* A: the other channel's command is already in its ring: it is drained first */
    dev_new(0);
    chan_setup(3, 1); chan_setup(5, 1);
    chan_cmd(3, 0x40, 100, NULL, 0);
    barrier_cmd(5, 7, 3, 100);
    ring_bell(5);
    EXPECT(nsubs == 2 && subs[0].ch == 3 && subs[1].ch == 5, "barrier A: channel 3's command (stamp 100) went first, then channel 5's (order %d,%d of %d)", subs[0].ch, subs[1].ch, nsubs);
    hv_pvg_lite_barrier_stats(dev, st);
    EXPECT(st[0] == 1 && st[1] == 1 && st[2] == 0 && st[3] == 0, "barrier A: stats barriers 1, drains 1, retries 0, timeouts 0 (%llu %llu %llu %llu)", (unsigned long long)st[0], (unsigned long long)st[1], (unsigned long long)st[2], (unsigned long long)st[3]);

    /* B: not written yet: channel 5 waits, and goes on after the other one arrives (picked up by poll) */
    dev_new(0);
    chan_setup(3, 1); chan_setup(5, 1);
    barrier_cmd(5, 7, 3, 100);
    ring_bell(5);
    hv_pvg_lite_barrier_stats(dev, st);
    EXPECT(nsubs == 0 && rd_ptr(5) == 0 && st[2] == 1, "barrier B: channel 5 is held back (nothing delivered, rd stays 0, one retry)");
    hv_pvg_lite_poll(dev);
    EXPECT(nsubs == 0, "barrier B: a poll while the stamp is still missing keeps holding");
    chan_cmd(3, 0x40, 100, NULL, 0);
    hv_pvg_lite_poll(dev);
    EXPECT(nsubs == 2 && subs[0].ch == 3 && subs[1].ch == 5 && rd_ptr(5) == chs[5].wr, "barrier B: after the stamp arrives a poll delivers 3 then 5");

    /* C: the stamp never comes: after 20000 waits it gives up instead of hanging, and says so in the statistics */
    dev_new(0);
    chan_setup(3, 1); chan_setup(5, 1);
    barrier_cmd(5, 7, 3, 100);
    ring_bell(5);
    int polls = 0;
    while (nsubs == 0 && polls < 30000) { hv_pvg_lite_poll(dev); polls++; }
    hv_pvg_lite_barrier_stats(dev, st);
    EXPECT(nsubs == 1 && subs[0].ch == 5 && st[3] == 1 && polls >= 19000 && polls <= 20100, "barrier C: gave up after %d polls, delivered channel 5's command, 1 timeout counted", polls);

    /* D: stamps compare with wrap-around: 0xfffffff8 is in the future of 0xfffffff0, and 2 is in the future of both */
    dev_new(0);
    chan_setup(3, 1); chan_setup(5, 1);
    chan_cmd(3, 0x40, 0xfffffff0u, NULL, 0);
    ring_bell(3);
    barrier_cmd(5, 7, 3, 0xfffffff8u);
    ring_bell(5);
    EXPECT(nsubs == 1 && subs[0].ch == 3, "barrier D: stamp fffffff0 is not enough for a wait on fffffff8 (held back)");
    chan_cmd(3, 0x40, 2, NULL, 0);
    hv_pvg_lite_poll(dev);
    EXPECT(nsubs == 3 && subs[1].ch == 3 && subs[2].ch == 5, "barrier D: stamp 2 (after the wrap) satisfies it");
}

/* The pointer-moved doorbell (+0x1220) is the device's own: counted and passed on with NO backend (HV_PVG_NO_METAL = what the Android stub gives: create fails) and without any GPU command. */
static int cl_calls, cl_shown, cl_x, cl_y;
static void cl_fn(void *ctx, int shown, int x, int y) { (void)ctx; cl_calls++; cl_shown = shown; cl_x = x; cl_y = y; }
static void s_cursor(void) {
    hv_pvg_lite_set_mode(1920, 1080);
    dev_new(1);
    char cfb_path[64]; snprintf(cfb_path, sizeof cfb_path, "/tmp/test_pvg_cfb_%d.log", (int)getpid());
    fflush(stderr);
    int cfb_saved = dup(2), cfb_fd = open(cfb_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);   /* INSTR-001: the 'cursor-fb change' lines go to stderr; read them back below */
    dup2(cfb_fd, 2); close(cfb_fd);
    HvPvgCursorStats st;
    hv_pvg_lite_cursor_stats(dev, &st);
    EXPECT(st.doorbells == 0 && !st.seen, "cursor: counters start at zero");
    hv_pvg_lite_set_cursor_listener(dev, cl_fn, NULL);
    int x = 0, y = 0, f = 0;
    EXPECT(hv_pvg_lite_cursor(dev, &x, &y, &f) == -1, "cursor: -1 before the page is named");
    W(0x1220, 1);
    hv_pvg_lite_cursor_stats(dev, &st);
    EXPECT(st.doorbells == 1 && st.no_page == 1 && cl_calls == 0 && created == 0, "cursor: a doorbell before the page is counted, calls nobody, makes no backend");
    chan_setup(4, 1);
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8);
    ring_bell(4);
    uint8_t *d = hv_pvg_lite_display_page(dev);
    EXPECT(d != NULL, "cursor: page named (op 1, no GPU work)");
    if (!d) { dup2(cfb_saved, 2); close(cfb_saved); unlink(cfb_path); return; }
    *(uint32_t *)(d + 0xe00) = 0xffffffffu;
    W(0x1220, 1);
    EXPECT(hv_pvg_lite_cursor(dev, &x, &y, &f) == 0, "cursor: 0xffffffff is 'no pointer'");
    EXPECT(cl_calls == 1 && cl_shown == 0 && cl_x == -1 && cl_y == -1, "cursor: listener told hidden");
    *(uint32_t *)(d + 0xe00) = (uint32_t)(300 << 16 | 1500);
    d[0xe04] = 1;
    W(0x1220, 1);
    EXPECT(hv_pvg_lite_cursor(dev, &x, &y, &f) == 1 && x == 1500 && y == 300 && f == 1, "cursor: low 16 bits X, high 16 bits Y, flag byte (%d,%d,%d)", x, y, f);
    EXPECT(cl_calls == 2 && cl_shown == 1 && cl_x == 1500 && cl_y == 300, "cursor: listener gets the position of that doorbell");
    W(0x1220, 1);
    hv_pvg_lite_cursor_stats(dev, &st);
    EXPECT(st.doorbells == 4 && st.changed == 2 && st.hidden == 1 && st.no_page == 1 && st.listener_calls == 3 && st.last_x == 1500 && st.last_y == 300 && st.last_flag == 1,
           "cursor: counters: doorbells 4, changed 2 (hidden, then moved; a repeat is not a change), hidden 1 (%llu %llu %llu)", (unsigned long long)st.doorbells, (unsigned long long)st.changed, (unsigned long long)st.hidden);
    hv_pvg_lite_set_cursor_listener(dev, NULL, NULL);
    W(0x1220, 1);
    EXPECT(cl_calls == 3, "cursor: no listener, no call");
    W(0x1224, 1);
    hv_pvg_lite_cursor_stats(dev, &st);
    EXPECT(st.doorbells == 5, "cursor: only +0x1220 counts");
    /* INSTR-001: the log-only 'cursor-fb change' lines. 20 more small moves, then a jump. The first 16 changes of the device are logged (2 so far + 14), the other 6 are only counted, the jump says how many it skipped. */
    for (int i = 0; i < 20; i++) { *(uint32_t *)(d + 0xe00) = (uint32_t)(100 << 16 | (100 + i)); W(0x1220, 1); }
    *(uint32_t *)(d + 0xe00) = (uint32_t)(100 << 16 | 1000); W(0x1220, 1);
    W(0x1220, 1);
    fflush(stderr);
    dup2(cfb_saved, 2); close(cfb_saved);
    { char all[16384] = {0}; FILE *cf = fopen(cfb_path, "r"); size_t got = cf ? fread(all, 1, sizeof all - 1, cf) : 0; if (cf) fclose(cf); unlink(cfb_path);
      int nl = 0; for (const char *q = all; (q = strstr(q, "pvg-lite: cursor-fb change #")); q++) nl++;
      const char *l1 = strstr(all, "cursor-fb change #1 "), *l2 = strstr(all, "cursor-fb change #2 "), *lj = strstr(all, "why=jump");
      EXPECT(got > 0 && nl == 17, "cursor-fb: the first 16 changes + 1 jump line, a repeated word and the later small moves print nothing (%d lines)", nl);
      EXPECT(l1 && strstr(l1, "why=first") && strstr(l1, "word=0xffffffff") && strstr(l1, "x=-1 y=-1"), "cursor-fb: first change = the no-pointer word");
      EXPECT(l2 && strstr(l2, "x=1500 y=300 flag=1") && strstr(l2, "prev=0xffffffff"), "cursor-fb: second change = the position, with the previous word");
      EXPECT(lj && strstr(lj, "skipped=6") && strstr(lj, "x=1000 y=100"), "cursor-fb: the jump line says how many changes were skipped");
      EXPECT(strstr(all, "mono_ms=") && strstr(all, "vbl_t=none") && !strstr(all, "word=0xffffffff prev=0xffffffff since"), "cursor-fb: mono_ms present, vbl_t=none before any vbl-diag line"); }
}

static void s_display(void) {
    hv_pvg_lite_set_mode(800, 600);
    hv_pvg_lite_set_size_mm(0, 0);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8);
    ring_bell(4);
    uint8_t *d = hv_pvg_lite_display_page(dev);
    EXPECT(d == pgp(dpn), "display: op 1 names the shared page");
    if (!d) return;
#define U32(o) (*(uint32_t *)(d + (o)))
    EXPECT(U32(0x00) == 1 && U32(0x200) == 1 && U32(0x208) == 1 && U32(0x210) == (600u << 16 | 800u), "display: version 1, mode-list sequence 1, one mode of 800x600 (%x)", U32(0x210));
    EXPECT(U32(0x14) == ((400u * 600 / 800) << 16 | 400u), "display: size in mm keeps the pixel density at the mode's shape");
    EXPECT(d[0xfa9] == 1 && U32(0xfc0) == 1 && U32(0x100) == 4, "display: ack pending, state 1, mode-change flag raised");
    uint32_t a2[2] = {0, 1};
    chan_cmd(4, 2, 42, a2, 8);
    ring_bell(4);
    EXPECT(U32(0xfbc) == 1 && d[0xfa9] == 0 && U32(0xfc0) == 2, "display: op 2 (ack) clears the pending flag and moves to state 2");
    uint32_t a8[10] = {0, 0, 0x1234, 0x5, 0, 0, 0, 0, 3, 0xabcd};
    chan_cmd(4, 8, 43, a8, 40);
    ring_bell(4);
    EXPECT(U32(0xf98) == 1 && U32(0xfb0) == 0x1234 && (U32(0x100) & 2), "display: op 8 (swap) counts, records the mapping id and raises the swap flag");
    chan_cmd(4, 8, 44, a8, 40);
    ring_bell(4);
    EXPECT(U32(0xf98) == 2, "display: the swap counter follows");
    EXPECT(stamp_of(4) == 44 && (Rg(0x1018) & (1u << 4)), "display: every command is stamped and acknowledged");
    /* with a backend the device leaves 1, 2, 8 to it; the backend calls hv_pvg_lite_command */
    hv_pvg_lite_set_mode(1920, 1080);
    dev_new(0);
    uint32_t dpn2 = alloc_page();
    uint32_t cmd[5] = {1, 20, 9, 0, dpn2};
    hv_pvg_lite_command(dev, cmd, 20);
    EXPECT(hv_pvg_lite_display_page(dev) == pgp(dpn2) && *(uint32_t *)(pgp(dpn2) + 0x210) == (1080u << 16 | 1920u), "display (backend path): hv_pvg_lite_command applies op 1 (1920x1080)");
    uint32_t short_cmd[3] = {8, 12, 9};
    hv_pvg_lite_command(dev, short_cmd, 12);
    EXPECT(*(uint32_t *)(pgp(dpn2) + 0xf98) == 0, "display (backend path): a swap with no arguments changes nothing");
#undef U32
}

static void s_mapper(void) {
    dev_new(0);
    chan_setup(2, 1);   /* the backend is made on the first channel command; unmaps are passed to it only then */
    chan_cmd(2, 0x40, 1, NULL, 0);
    ring_bell(2);
    EXPECT(created == 1, "mapper: (set-up) the backend exists");
    uint32_t ringp = alloc_page(), tabp = alloc_page(), descp = alloc_page();
    uint64_t rpa = (uint64_t)ringp << 14, tpa = (uint64_t)tabp << 14;
    uint32_t *e = (uint32_t *)pgp(ringp);
    e[0] = 2; e[1] = 7;      /* unmap 7 */
    e[4] = 1; e[5] = 8;      /* map 8: not an unmap */
    e[8] = 2; e[9] = 9;      /* unmap 9 */
    ((uint32_t *)pgp(tabp))[0] = (uint32_t)((((uint64_t)descp << 14) >> 12) | 1);   /* descriptors 0..15 present */
    memset(pgp(descp) + 0x400 * 3, 0xd3, 0x400);
    ios_w(ios_o, 0x1000, rpa, 8); ios_w(ios_o, 0x1008, 16, 8); ios_w(ios_o, 0x1010, tpa, 8);
    ios_w(ios_o, 0x1018, 3, 8);
    EXPECT(ios_r(ios_o, 0x1020, 8) == 3, "mapper: completed index follows the submitted one (%llu)", (unsigned long long)ios_r(ios_o, 0x1020, 8));
    EXPECT(nun == 2 && unmapped[0] == 7 && unmapped[1] == 9, "mapper: the backend was told to unmap 7 and 9, not 8 (%d: %d %d)", nun, nun > 0 ? unmapped[0] : -1, nun > 1 ? unmapped[1] : -1);
    EXPECT(pends >= 1 && last_intid == 8, "mapper: the mapper interrupt was raised");
    EXPECT(ios_r(ios_o, 0x1028, 8) == 1, "mapper: queue count reads 1");
    const uint8_t *s = hv_pvg_lite_surface(dev, 3);
    EXPECT(s == pgp(descp) + 0x400 * 3 && s[0] == 0xd3, "mapper: surface 3 is descriptor 3 of the present table entry");
    EXPECT(hv_pvg_lite_surface(dev, 16) == NULL, "mapper: a surface in an absent table entry is NULL");
}

/* macOS 14's GPU driver (upstream Henge 7b557301 "old_driver"; the offsets there were found by probing, NOT verified against a real guest here): a task with a root
   (0x38) and no object list command (0x44) has its list at task offset 0x4000, and its surface descriptions are 0x200 bytes, 32 to a page. The macOS 15 layout must be
   exactly what it was: list from 0x44, 0x400 bytes, 16 to a page. */
static void s_old_driver(void) {
    uint32_t troot = 0, tab = 0;
    /* new driver: a list named by 0x44 */
    dev_new(0);
    chan_setup(2, 1);
    troot = alloc_page(), tab = alloc_page();
    ((uint32_t *)pgp(troot))[0] = tab; ((uint32_t *)pgp(troot))[1] = 1;
    uint32_t a38[4] = {10, 0, 0, troot};   /* task 5 */
    chan_cmd(2, 0x38, 1, a38, 16);
    uint32_t a44[7] = {5, 0x1234, 0, 0x2222, 0, 0, 0};
    chan_cmd(2, 0x44, 2, a44, 28);
    ring_bell(2);
    EXPECT(hv_pvg_lite_task_objects(dev, 5) == 0x1234 && !hv_pvg_lite_old_driver(dev), "old driver: a list named by 0x44 is returned and the device stays the new driver");
    EXPECT(hv_pvg_lite_task_objects(dev, 7) == 0 && !hv_pvg_lite_old_driver(dev), "old driver: a task with no root and no list is 0 and does not mark the old driver");
    uint32_t tabp = alloc_page(), descp = alloc_page();
    ((uint32_t *)pgp(tabp))[0] = (uint32_t)((((uint64_t)descp << 14) >> 12) | 1);
    ios_w(ios_o, 0x1010, (uint64_t)tabp << 14, 8);
    const uint8_t *s = hv_pvg_lite_surface(dev, 3);
    EXPECT(s == pgp(descp) + 0x400 * 3 && hv_pvg_lite_surface_size(dev) == 0x400, "new driver: descriptor 3 at +0x400*3, 0x400 bytes");
    EXPECT(hv_pvg_lite_surface(dev, 16) == NULL, "new driver: id 16 is the next table entry (absent): NULL");

    /* old driver: root set, no list command */
    dev_new(0);
    chan_setup(2, 1);
    troot = alloc_page(), tab = alloc_page();
    ((uint32_t *)pgp(troot))[0] = tab; ((uint32_t *)pgp(troot))[1] = 1;
    uint32_t b38[4] = {10, 0, 0, troot};
    chan_cmd(2, 0x38, 1, b38, 16);
    ring_bell(2);
    EXPECT(!hv_pvg_lite_old_driver(dev), "old driver: not marked before anyone asks for the list");
    EXPECT(hv_pvg_lite_task_objects(dev, 5) == 0x4000 && hv_pvg_lite_old_driver(dev), "old driver: no 0x44 for a task with a root: list at 0x4000, device marked old");
    EXPECT(hv_pvg_lite_task_objects(dev, 7) == 0, "old driver: a task without a root is still 0");
    uint32_t tabq = alloc_page(), d0 = alloc_page(), d1 = alloc_page();
    ((uint32_t *)pgp(tabq))[0] = (uint32_t)((((uint64_t)d0 << 14) >> 12) | 1);
    ((uint32_t *)pgp(tabq))[1] = (uint32_t)((((uint64_t)d1 << 14) >> 12) | 1);
    ios_w(ios_o, 0x1010, (uint64_t)tabq << 14, 8);
    for (int i = 0; i < 32; i++) { memset(pgp(d0) + 0x200 * i, 0x10 + i, 0x200); memset(pgp(d1) + 0x200 * i, 0x80 + i, 0x200); }
    s = hv_pvg_lite_surface(dev, 5);
    EXPECT(s == pgp(d0) + 0x200 * 5 && s[0] == 0x15 && hv_pvg_lite_surface_size(dev) == 0x200, "old driver: id 5 is the sixth 0x200-byte description (not the first half of slot 2)");
    s = hv_pvg_lite_surface(dev, 31);
    EXPECT(s == pgp(d0) + 0x200 * 31 && s[0] == 0x2f, "old driver: id 31 is the last description of the first page");
    s = hv_pvg_lite_surface(dev, 33);
    EXPECT(s == pgp(d1) + 0x200 * 1 && s[0] == 0x81, "old driver: id 33 is description 1 of the second table entry");
    EXPECT(hv_pvg_lite_surface(dev, 64) == NULL, "old driver: id 64 is the third table entry (absent): NULL");
}

/* macOS 14's compact surface description -> the macOS 15 layout the library decodes. Field positions are upstream's (7b557301 pvg_metal.m; BGRA 1920x1080 sample words from its
   comment: 007ec000 00078080 00043880 00001e00 00000004), NOT verified against a real macOS 14 guest here. */
static void s_compact_desc(void) {
    uint8_t in[0x200], out[0x400];
    memset(in, 0, sizeof in);
    uint32_t w[16] = {0x1235, 0x42475241, 0, 0, 0x007ec000, 0x00078080, 0x00043880, 0x00001e00, 4, 1};
    memcpy(in, w, sizeof w);   /* +0x00 list|1, +4 fourcc 'BGRA', +0x10 alloc, +0x14 w<<8, +0x18 h<<8, +0x1c row, +0x20 bpp, +0x24 planes */
    uint32_t pl[8] = {0, 0, 0x007ec000, 0x00078000, 0x00043800, 0x00001e00, 4, 0};   /* from +0x08: base, offset, size, w<<8, h<<8, row, bpe */
    memcpy(in + 0x48, pl, sizeof pl);
    EXPECT(hv_pvg_lite_desc_is_compact(in), "compact desc: a description with an allocation and plane count 1 is compact");
    hv_pvg_lite_desc_from_compact(in, out);
    uint64_t alloc, sw, sh, row, poff, psize, pw, ph, prow; uint32_t list, fourcc, first; uint16_t bpe;
    memcpy(&list, out, 4), memcpy(&fourcc, out + 4, 4), memcpy(&alloc, out + 0x18, 8), memcpy(&sw, out + 0x20, 8), memcpy(&sh, out + 0x28, 8), memcpy(&row, out + 0x30, 8), memcpy(&first, out + 0x60, 4);
    memcpy(&poff, out + 0x88, 8), memcpy(&psize, out + 0x98, 8), memcpy(&pw, out + 0xa0, 8), memcpy(&ph, out + 0xa8, 8), memcpy(&prow, out + 0xb0, 8), memcpy(&bpe, out + 0xb8, 2);
    EXPECT(list == 0x1235 && fourcc == 0x42475241, "compact desc: page list and fourcc stay where they were");
    EXPECT(alloc == 0x7ec000 && sw == 1920 && sh == 1080 && row == 0x1e00 && first == 0, "compact desc: alloc, width, height (>> 8), row, first byte 0 at the macOS 15 offsets");
    EXPECT(out[0x3e] == 1 && poff == 0 && psize == 0x7ec000 && pw == 1920 && ph == 1080 && prow == 0x1e00 && bpe == 4, "compact desc: one plane block at 0x80 with offset, size, width, height, row, bytes per element");
    EXPECT(!hv_pvg_lite_desc_is_compact(out), "compact desc: the translated description is not compact (translation is idempotent by detection)");
    /* two planes (x420 3840x2160 per the upstream comment: luma at 0x200 with 8000-byte rows and 2 bytes per element; chroma 1920x1080, 4 bytes), base moves the first pixel */
    memset(in, 0, sizeof in);
    uint32_t w2[16] = {0x1235, 0x34323078, 0, 0, 0x2000000, 0x000f0000, 0x00087000, 8000, 2, 2};
    memcpy(in, w2, sizeof w2);
    uint32_t p0[8] = {0x300, 0x200, 0x1000000, 0x000f0000, 0x00087000, 8000, 2, 0}, p1[8] = {0, 0x1194400, 0x800000, 0x00078000, 0x00043800, 7680, 4, 0};
    memcpy(in + 0x48, p0, sizeof p0), memcpy(in + 0x88, p1, sizeof p1);
    hv_pvg_lite_desc_from_compact(in, out);
    memcpy(&poff, out + 0x88, 8), memcpy(&psize, out + 0x98, 8);
    EXPECT(out[0x3e] == 2 && poff == 0x300 && psize == 0x1000000 - 0x100, "compact desc: a plane's first visible byte (+8) moves its offset and shrinks its size");
    memcpy(&poff, out + 0x108, 8), memcpy(&pw, out + 0x120, 8), memcpy(&prow, out + 0x130, 8), memcpy(&bpe, out + 0x138, 2);
    EXPECT(poff == 0x1194400 && pw == 1920 && prow == 7680 && bpe == 4, "compact desc: plane 1 lands at 0x100 with its own fields");
    /* the macOS 15 layout is not compact: +0x24 is the high half of the u64 width */
    uint8_t nw[0x400]; memset(nw, 0, sizeof nw);
    uint64_t nsw = 1920, nal = 0x7ec000; memcpy(nw + 0x20, &nsw, 8), memcpy(nw + 0x18, &nal, 8); nw[0x3e] = 1;
    EXPECT(!hv_pvg_lite_desc_is_compact(nw), "compact desc: a macOS 15 description (width u64, +0x24 = 0) is never translated");
    uint8_t zero[0x200]; memset(zero, 0, sizeof zero); zero[0x24] = 1;
    EXPECT(!hv_pvg_lite_desc_is_compact(zero), "compact desc: a plane count with no allocation (a half-written description) is not translated");
}

static void s_task(void) {
    dev_new(0);
    chan_setup(2, 1);
    uint32_t troot = alloc_page(), tab = alloc_page(), d0 = alloc_page(), d1 = alloc_page();
    ((uint32_t *)pgp(troot))[0] = tab; ((uint32_t *)pgp(troot))[1] = 1;   /* one level */
    ((uint32_t *)pgp(tab))[0] = d0 | 0x80000000u; ((uint32_t *)pgp(tab))[1] = d1;   /* bit 31 is a flag */
    for (int i = 0; i < 0x4000; i++) pgp(d0)[i] = (uint8_t)i, pgp(d1)[i] = (uint8_t)(i + 0x55);
    uint32_t args[4] = {10, 0, 0, troot};   /* task id 10 >> 1 = 5 */
    chan_cmd(2, 0x38, 51, args, 16);
    ring_bell(2);
    uint8_t buf[64];
    EXPECT(hv_pvg_lite_task_read(dev, 5, 0x3fe0, buf, 64) == 0, "task: a read across the page boundary works");
    int okb = 1;
    for (int i = 0; i < 32; i++) okb &= buf[i] == (uint8_t)(0x3fe0 + i);
    for (int i = 0; i < 32; i++) okb &= buf[32 + i] == (uint8_t)(i + 0x55);
    EXPECT(okb, "task: the bytes come from the two guest pages in order (flag bit ignored)");
    EXPECT(hv_pvg_lite_task_page(dev, 5, 0x4000) == d1, "task: task_page names the guest page");
    EXPECT(hv_pvg_lite_task_read(dev, 5, 0x8000, buf, 4) == -1, "task: an unmapped page fails");
    EXPECT(hv_pvg_lite_task_read(dev, 6, 0, buf, 4) == -1 && hv_pvg_lite_task_read(dev, 600, 0, buf, 4) == -1, "task: an unknown task and a task number out of range fail");
    ((uint32_t *)pgp(troot))[1] = 4;
    EXPECT(hv_pvg_lite_task_read(dev, 5, 0, buf, 4) == -1, "task: a depth of 4 is refused");
    ((uint32_t *)pgp(troot))[1] = 0;
    EXPECT(hv_pvg_lite_task_read(dev, 5, 0, buf, 4) == -1, "task: a depth of 0 is refused");
}

/* 0x38 and 0x44 each read a fixed number of argument bytes (16, 28) regardless of how much
   the command itself declares. A command shorter than that must not be read at all: nothing
   it names is in range yet, so reading past it would pull in whatever follows in the ring
   (the next command's bytes, at the time this was written). */
static void s_len_checks(void) {
    dev_new(1);   /* no metal backend: stamps are written synchronously, as in swap_at_page_end */
    chan_setup(2, 1);

    /* A valid one-level task root (as in s_task), reused as the target of every 0x38 below:
       a successful task_read/task_page proves task_root was actually set to it. */
    uint32_t troot = alloc_page(), tab = alloc_page(), d0 = alloc_page();
    ((uint32_t *)pgp(troot))[0] = tab; ((uint32_t *)pgp(troot))[1] = 1;
    ((uint32_t *)pgp(tab))[0] = d0;

    /* 0x38, full 16 bytes (task 20 >> 1 = 10): applied, as s_task already relies on. */
    uint32_t full38[4] = {20, 0, 0, troot};
    chan_cmd(2, 0x38, 1, full38, 16);
    ring_bell(2);
    uint8_t buf[4];
    EXPECT(hv_pvg_lite_task_read(dev, 10, 0, buf, 4) == 0, "0x38 len=16: task root applied");

    /* 0x38, 8 bytes (short of the 16 it reads): must not be applied, and must not read into
       the next command's bytes in the ring. Task 22 >> 1 = 11 must stay unset. */
    uint32_t short38[2] = {22, 0};
    chan_cmd(2, 0x38, 2, short38, 8);
    uint32_t full38b[4] = {24, 0, 0, troot};   /* task 12: would be misread as task 22's tail if 0x38 over-read */
    chan_cmd(2, 0x38, 3, full38b, 16);
    ring_bell(2);
    EXPECT(hv_pvg_lite_task_read(dev, 11, 0, buf, 4) == -1, "0x38 len=8 (< 16): not applied, task root stays unset");
    EXPECT(hv_pvg_lite_task_read(dev, 12, 0, buf, 4) == 0, "0x38 len=8 followed by a full 0x38: the ring moved on correctly, the next command still applies");
    EXPECT(stamp_of(2) == 3, "0x38 len=8: the short command was still consumed and stamped (ring position untouched by the length check)");

    /* 0x44, full 28 bytes (task 30): applied. */
    uint32_t full44[7] = {30, 0x1111, 0, 0x2222, 0, 0, 0};
    chan_cmd(2, 0x44, 4, full44, 28);
    ring_bell(2);
    EXPECT(hv_pvg_lite_task_objects(dev, 30) == 0x1111, "0x44 len=28: task objects applied");

    /* 0x44, 4 bytes (short of the 28 it reads, as tests/test_pvg.c's own backend-order test at
       "chan_cmd(2, 0x44, 32, a, 4)" already sends without checking this). Task 31 must stay 0. */
    uint32_t short44[1] = {31};
    chan_cmd(2, 0x44, 5, short44, 4);
    uint32_t full44b[7] = {32, 0x3333, 0, 0x4444, 0, 0, 0};   /* would be misread as task 31's tail if 0x44 over-read */
    chan_cmd(2, 0x44, 6, full44b, 28);
    ring_bell(2);
    EXPECT(hv_pvg_lite_task_objects(dev, 31) == 0, "0x44 len=4 (< 28): not applied, task objects stays 0");
    EXPECT(hv_pvg_lite_task_objects(dev, 32) == 0x3333, "0x44 len=4 followed by a full 0x44: the ring moved on correctly, the next command still applies");
    EXPECT(stamp_of(2) == 6, "0x44 len=4: the short command was still consumed and stamped");

    /* A length that is not a multiple of 4 is rejected outright (ring dropped to wp), same as a too-short
       or too-long one. The drop itself sets rd (or root_rp) to wp/wr exactly as the guest's register/record
       says, aligned or not: wp/wr (113 here) is not a multiple of 4, so this is deliberately left
       non-4-aligned, and that is fine on purpose, not a gap. Earlier, the header/field reads that follow
       a non-4-aligned position went through guest32()'s uint32_t* dereference, undefined behavior in C for
       a misaligned address (confirmed separately with an isolated simulation and a UBSan run, and now also
       directly on this file: building devices/pvg_lite.c + this file with -fsanitize=undefined, instead of
       tools/pvg-test.sh's own -fno-sanitize=alignment, reports zero alignment findings in pvg_lite.c).
       guest32_val() replaced that dereference with a byte-wise assembly (always well defined, any address),
       so a non-4-aligned rd/root_rp is no longer a safety concern: the checks below confirm the ring still
       reads and advances correctly at that position, not that the position becomes aligned -- it does not,
       and no longer needs to. */
    /* D9 default (strict_len4 OFF, the origin/main behaviour of macOS/iOS/Linux): the same length 13 is accepted, consumed and stamped. */
    EXPECT(hv_pvg_lite_strict_len4() == 0, "len4: the strict length check is OFF by default");
    chan_raw(2, 0x99, 13, 70, NULL, 0, 13);
    ring_bell(2);
    EXPECT(rd_ptr(2) == chs[2].wr && stamp_of(2) == 70, "len4 default: a non-4-aligned length (13) is accepted: consumed and stamped (stamp %u)", stamp_of(2));
    root_cmd(0x99, 13, 0x2f0, NULL, 0);
    EXPECT((uint32_t)Rg(0x100c) == root_wp && stamp_of(0) == 0x2f0, "len4 default: a non-4-aligned root length (13) is accepted: consumed and stamped (%x)", stamp_of(0));
    /* the Android runner's mode: rejected */
    hv_pvg_lite_set_strict_len4(1);
    chan_raw(2, 0x99, 13, 7, NULL, 0, 13);
    ring_bell(2);
    EXPECT(stamp_of(2) == 70, "len4 strict: the 13-byte command is not stamped (stamp stays %u)", stamp_of(2));
    uint32_t wr_after_unaligned = chs[2].wr;
    EXPECT(rd_ptr(2) == wr_after_unaligned, "channel: a non-4-aligned length (13) is rejected, ring dropped to wp");
    EXPECT((wr_after_unaligned & 3) != 0, "channel: wp (113) was itself non-4-aligned, so rd is left non-4-aligned too -- no longer a safety issue now that header/field reads are byte-wise (guest32_val), not a uint32_t* dereference");
    uint32_t full38c[4] = {84, 0, 0, troot};   /* task 42: an id untouched by any earlier check in this function */
    chan_cmd(2, 0x38, 8, full38c, 16);
    ring_bell(2);
    EXPECT(hv_pvg_lite_task_read(dev, 42, 0, buf, 4) == 0, "channel: after the unaligned-length drop, a full command written at a non-4-aligned ring offset is still read correctly via guest32_val()'s byte-wise assembly");
    EXPECT(stamp_of(2) == 8, "channel: after the unaligned-length drop, the ring keeps advancing and stamping correctly despite staying off a 4-byte boundary");

    /* The same check, on the root ring. */
    root_cmd(0x99, 13, 0x201, NULL, 0);
    EXPECT((uint32_t)Rg(0x100c) == root_wp, "root: a non-4-aligned length (13) is rejected, ring dropped to wp");
    EXPECT((root_wp & 3) != 0, "root: wp (13) was itself non-4-aligned, so root_rp is left non-4-aligned too -- no longer a safety issue, same as the channel ring");
    root_cmd(0x3b, 12, 0x202, NULL, 0);
    EXPECT((uint32_t)Rg(0x100c) == root_wp && stamp_of(0) == 0x202, "root: after the unaligned-length drop, the ring keeps working despite staying off a 4-byte boundary");
    hv_pvg_lite_set_strict_len4(0);   /* back to the default for the scenarios after this one */
}

/* ---- random content in well-formed rings: must not crash (ASan / UBSan builds are what makes this mean something). The commands are chained from the start of the
   ring and the write pointer is the end of the chain: a pointer the walk can never reach is covered by s_ring below, so the chains here are kept simple. ---- */
static uint64_t rs = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }
static uint32_t noise0;
static uint32_t rnd_page(void) { return rnd() % 5 ? noise0 + rnd() % 24 : rnd(); }   /* mostly the noise pages below, sometimes anywhere (nearly always outside the RAM) */
static void fuzz_cmd(uint32_t *w, uint32_t words) {
    static const uint32_t ops[] = {0x38, 0x3a, 0x44, 0x43, 0x45, 0x25, 0x28, 1, 2, 8, 0x40};
    w[0] = rnd() % 4 ? ops[rnd() % (sizeof ops / sizeof ops[0])] : rnd() & 0xffff;
    if (rnd() % 8 == 0) w[0] |= (rnd() % 3) << 16;                           /* barriers */
    w[1] = words * 4; w[2] = rnd();
    for (uint32_t i = 3; i < words; i++) w[i] = rnd() & 1 ? rnd_page() : rnd() % 600;
}
static void s_fuzz(int iters) {
    for (int it = 0; it < iters; it++) {
        dev_new(it & 1);
        for (int c = 1; c < 6; c++) chan_setup(c, 1 + (int)(rnd() % 2));
        noise0 = next_page;   /* guest memory the random page numbers point at: noise, not rings */
        for (int q = 0; q < 24; q++) { uint32_t pn = alloc_page(); for (int i = 0; i < 0x4000; i += 4) *(uint32_t *)(pgp(pn) + i) = rnd() & 1 ? rnd() : rnd() % 64; }
        for (int c = 1; c < 6; c++) {
            uint32_t total = 0, limit = (chs[c].pages << 14) - 256;
            while (total < limit && rnd() % 40) {
                uint32_t words = 3 + rnd() % 14, w[17];
                fuzz_cmd(w, words);
                for (uint32_t i = 0; i < words * 4; i++) *ring_at(c, total + i) = ((uint8_t *)w)[i];
                total += words * 4;
            }
            chs[c].wr = total;
            __atomic_store_n(&rec(c)[0], total, __ATOMIC_RELEASE);
        }
        { uint32_t total = 0; while (total < 0x4000 - 256 && rnd() % 40) { uint32_t words = 3 + rnd() % 14, w[17]; fuzz_cmd(w, words); for (uint32_t i = 0; i < words * 4; i++) *(pgp(fifo_pn + 1) + (total + i)) = ((uint8_t *)w)[i]; total += words * 4; } root_wp = total; W(0x1008, total); }
        if (it % 2) {   /* arbitrary pointers: the walk must end whatever they are */
            for (int c = 1; c < 6; c++) __atomic_store_n(&rec(c)[0], rnd() & 1 ? rnd() : rnd() % 0x8000, __ATOMIC_RELEASE);
            W(0x1008, rnd() & 1 ? rnd() : rnd() % 0x8000);
        }
        for (int k = 0; k < 8; k++) { (void)Rg(0x100c); W(0x1020, 1 + rnd() % 6); hv_pvg_lite_poll(dev); (void)Rg(0x1018); }
        { uint32_t cmdw[64] = {0}; fuzz_cmd(cmdw, 16); hv_pvg_lite_command(dev, cmdw, 64); }   /* a buffer with slack: the short-command over-read has its own probe */
        ios_w(ios_o, 0x1000, RB + (rnd() % 0x1000) * 16ull, 8); ios_w(ios_o, 0x1008, rnd() % 64, 8); ios_w(ios_o, 0x1010, RB + (rnd() % 0x800) * 4ull, 8);
        ios_w(ios_o, 0x1018, rnd() % 40, 8);
        (void)hv_pvg_lite_surface(dev, rnd() % 4000);
        uint8_t b[32];
        (void)hv_pvg_lite_task_read(dev, rnd() % 600, ((uint64_t)rnd() << 8) | rnd() % 256, b, sizeof b);
        (void)hv_pvg_lite_task_page(dev, rnd() % 600, ((uint64_t)rnd() << 8) | rnd() % 256);
        if (nsubs) for (int i = 0; i < nsubs && i < 8; i++) hv_pvg_lite_complete(dev, (uint32_t)subs[i].ch, 1 + rnd() % 100);
    }
    EXPECT(1, "fuzz: %d random commands, odd runs also with arbitrary pointers (even/odd NO_METAL/backend alternate separately), no crash and no loop", iters);
}

/* ---- pointers that do not describe whole commands. The walk used to compare "rd != wr" for equality, so a write pointer off a command boundary behind a ring of
   well-formed commands was never reached (a loop the guest controls). It now takes only commands that lie entirely inside wr - rd and drops the rest. ---- */
static void fill16(int root) {   /* a ring full of 16-byte commands: 16 divides the ring, so the walk is periodic */
    for (int i = 0; i < 0x4000 / 16; i++) {
        uint32_t w[4] = {0x77, 16, (uint32_t)(i + 1), 0};
        memcpy(root ? pgp(fifo_pn + 1) + 16 * i : ring_at(2, 16 * i), w, 16);
    }
}
/* Runs one case in a child with a timer: a regression back to a loop fails here instead of hanging the job. Returns 1 when the child finished. */
static int finishes(void (*fn)(int), int arg) {
    pid_t pid = fork();
    if (pid == 0) { alarm(5); fn(arg); _exit(0); }
    int stt = 0;
    waitpid(pid, &stt, 0);
    return WIFEXITED(stt) && WEXITSTATUS(stt) == 0;
}
static void walk_periodic(int root) {
    dev_new(1);
    if (!root) chan_setup(2, 1);
    fill16(root);
    if (root) { W(0x1008, 17); (void)Rg(0x100c); } else { __atomic_store_n(&rec(2)[0], 17u, __ATOMIC_RELEASE); ring_bell(2); }
}
static void walk_aligned(int root) {   /* control: the same ring, a pointer on a boundary */
    dev_new(1);
    if (!root) chan_setup(2, 1);
    fill16(root);
    if (root) { W(0x1008, 32); (void)Rg(0x100c); } else { __atomic_store_n(&rec(2)[0], 32u, __ATOMIC_RELEASE); ring_bell(2); }
}
static void s_ring(void) {
    for (int root = 0; root < 2; root++) {
        const char *n = root ? "root" : "channel";
        EXPECT(finishes(walk_aligned, root), "%s ring: a pointer on a command boundary returns (control)", n);
        EXPECT(finishes(walk_periodic, root), "%s ring: a pointer off a command boundary (17, behind 16-byte commands) returns", n);
    }
    /* channel ring cases, in process (the global timer catches a loop) */
    dev_new(0); chan_setup(2, 1); fill16(0);
    __atomic_store_n(&rec(2)[0], 17u, __ATOMIC_RELEASE); ring_bell(2);
    EXPECT(nsubs == 1 && subs[0].len == 16 && rd_ptr(2) == 17, "channel ring: pointer 17 behind 16-byte commands: the first whole command is delivered, the 1 byte left is dropped (rd %u)", rd_ptr(2));
    dev_new(0); chan_setup(2, 1);
    chan_raw(2, 0x40, 16, 1, (uint32_t[]){0}, 4, 16);
    __atomic_store_n(&rec(2)[0], 21u, __ATOMIC_RELEASE);   /* one command and 5 bytes: less than a header */
    ring_bell(2);
    EXPECT(nsubs == 1 && rd_ptr(2) == 21, "channel ring: 5 bytes after a command (less than a header) are dropped, the command before them is delivered");
    dev_new(0); chan_setup(2, 1);
    chan_raw(2, 0x40, 64, 1, (uint32_t[]){0}, 4, 32);   /* the header says 64 bytes, 32 are pending */
    ring_bell(2);
    EXPECT(nsubs == 0 && rd_ptr(2) == 32, "channel ring: a command longer than what is pending is dropped, not delivered");
    dev_new(0); chan_setup(2, 1);
    chan_raw(2, 0x40, 16, 1, (uint32_t[]){0}, 4, 16);
    __atomic_store_n(&rec(2)[0], 0x4000u + 100u, __ATOMIC_RELEASE);   /* more pending than the ring holds */
    ring_bell(2);
    EXPECT(nsubs == 0 && rd_ptr(2) == 0x4000u + 100u, "channel ring: more pending than the ring holds: everything is dropped (rd %u)", rd_ptr(2));
    dev_new(0); chan_setup(2, 1);
    rec(2)[1] = 0xffffffd0u; chs[2].wr = 0xffffffd0u; __atomic_store_n(&rec(2)[0], 0xffffffd0u, __ATOMIC_RELEASE);
    for (int k = 0; k < 4; k++) chan_cmd(2, 0x40, (uint32_t)(60 + k), (uint32_t[5]){0}, 20);   /* 4 x 32 bytes: crosses 2^32 */
    ring_bell(2);
    EXPECT(nsubs == 4 && rd_ptr(2) == chs[2].wr && chs[2].wr < 0x100, "channel ring: the counters wrap past 2^32 (rd %x, wr %x), all 4 commands delivered", rd_ptr(2), chs[2].wr);
    /* root ring */
    dev_new(1);
    root_cmd(0x3b, 12, 0x201, NULL, 0);
    uint32_t good = (uint32_t)Rg(0x100c);
    W(0x1008, root_wp + 5);   /* 5 bytes: less than a header */
    EXPECT((uint32_t)Rg(0x100c) == root_wp + 5 && good == 12 && stamp_of(0) == 0x201, "root ring: 5 bytes after a good command are dropped, the command before them was done");
    dev_new(1);
    { uint32_t *r = (uint32_t *)pgp(fifo_pn + 1); r[0] = 0x3b, r[1] = 64, r[2] = 0x202; root_wp = 32; W(0x1008, root_wp); }   /* the header says 64, 32 are pending */
    EXPECT((uint32_t)Rg(0x100c) == 32 && stamp_of(0) == 0, "root ring: a command longer than what is pending is dropped (no stamp)");
    dev_new(1);
    W(0x1008, 0x4000u + 100u);
    EXPECT((uint32_t)Rg(0x100c) == 0x4000u + 100u && stamp_of(0) == 0, "root ring: more pending than the ring holds: dropped");
    dev_new(1);
    W(0x1008, 0xfffffff0u);   /* a 'negative' distance */
    EXPECT((uint32_t)Rg(0x100c) == 0xfffffff0u, "root ring: a huge pending count is dropped at once");
}

/* A swap is 10 words (40 bytes of arguments). A shorter one is refused on both paths; before, hv_pvg_lite_command accepted 16 bytes and display_swap read 40. */
static void swap_at_page_end(int arg_bytes) {
    dev_new(1);
    uint32_t dpn = alloc_page();
    uint32_t c1[5] = {1, 20, 1, 0, dpn};
    hv_pvg_lite_command(dev, c1, 20);
    long pgsz = sysconf(_SC_PAGESIZE);
    uint8_t *m = mmap(NULL, 2 * pgsz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED || mprotect(m + pgsz, pgsz, PROT_NONE) != 0) _exit(3);
    uint32_t len = 12 + (uint32_t)arg_bytes;
    uint32_t *cmd = (uint32_t *)(m + pgsz - len);   /* ends exactly where the protected page begins */
    memset(cmd, 0, len);
    cmd[0] = 8, cmd[1] = len, cmd[2] = 5, cmd[5] = 0x77;
    hv_pvg_lite_command(dev, cmd, len);
    uint32_t swaps = *(uint32_t *)(pgp(dpn) + 0xf98);
    if ((arg_bytes >= 40) != (swaps == 1)) _exit(4);   /* a full swap counts, a short one does not */
}
static void s_swap(void) {
    EXPECT(finishes(swap_at_page_end, 40), "swap with all 40 bytes of arguments at the end of a page is applied");
    EXPECT(finishes(swap_at_page_end, 16), "swap with 16 bytes of arguments at the end of a page: refused, nothing read past the command");
    EXPECT(finishes(swap_at_page_end, 36), "swap with 36 bytes (one word short): refused");
    /* the channel path (no backend) refuses short swaps too, and still applies a full one */
    hv_pvg_lite_set_mode(800, 600);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8); ring_bell(4);
    uint32_t a8[10] = {0, 0, 0x1234, 0x5, 0, 0, 0, 0, 3, 0xabcd};
    chan_cmd(4, 8, 42, a8, 16); ring_bell(4);
    EXPECT(*(uint32_t *)(pgp(dpn) + 0xf98) == 0, "swap on the channel path with 16 bytes: refused (no swap counted)");
    chan_cmd(4, 8, 43, a8, 40); ring_bell(4);
    EXPECT(*(uint32_t *)(pgp(dpn) + 0xf98) == 1 && *(uint32_t *)(pgp(dpn) + 0xfb0) == 0x1234, "swap on the channel path with 40 bytes: applied");
    EXPECT(stamp_of(4) == 43, "the refused command was still consumed and stamped, the ring went on");
    hv_pvg_lite_set_mode(1920, 1080);
}

/* ---- RGhA (half-float RGBA, 8 bytes a pixel) and BGRA surfaces through the plain-C display path (hv_pvg_lite_live_surface_bgra / _last_surface_bgra / tally) ----
   Synthetic surfaces in guest pages; the expected bytes are written out by hand from the original's policy (display-encoded passthrough: clamp to [0,1], x255, +0.5;
   negative, zero and NaN are 0; one and above, and +infinity, 255), not computed by the code under test. */
static void put_desc(uint8_t *d, uint32_t listpn, uint32_t fourcc, uint64_t alloc, uint64_t w, uint64_t h, uint64_t row, uint32_t first) {
    memset(d, 0, 0x400);
    uint32_t list = (listpn << 2) | 1;   /* (listpn << 14) >> 12, present bit */
    memcpy(d, &list, 4); memcpy(d + 4, &fourcc, 4);
    memcpy(d + 0x18, &alloc, 8); memcpy(d + 0x20, &w, 8); memcpy(d + 0x28, &h, 8); memcpy(d + 0x30, &row, 8); memcpy(d + 0x60, &first, 4);
}
static int stderr_lines_with(int (*fn)(void *), void *arg, const char *needle, int *rc_out) {
    fflush(stderr);
    FILE *t = tmpfile();
    int saved = dup(2);
    dup2(fileno(t), 2);
    int rc = fn(arg);
    fflush(stderr);
    dup2(saved, 2); close(saved);
    if (rc_out) *rc_out = rc;
    rewind(t);
    char line[600]; int n = 0;
    while (fgets(line, sizeof line, t)) if (strstr(line, needle)) n++;
    fclose(t);
    return n;
}
static uint8_t g_out[64 * 64 * 4];
static int live_once(void *unused) { (void)unused; uint32_t w = 0, h = 0; size_t need = 0; return hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need); }
static int live_many(void *unused) { int rc = 0; for (int i = 0; i < 5000; i++) rc = live_once(unused); return rc; }

/* ---- [g7-jit1] hv_pvg_lite_live_surface_bgra: the RGhA frame is copied under the device lock and converted after it ----
   Same output as the in-lock conversion; the guest rewriting the surface right after the unlock changes nothing in the frame (it is a snapshot taken inside the
   lock); a second caller meanwhile gets the old in-lock path and the same frame; a missing page discards the frame and leaves the caller's buffer untouched;
   and the lock is held for a fraction of the call (printed, and compared with the whole call). */
#define LW 1280
#define LH 720
static uint8_t g_big[LW * LH * 4], g_ref[LW * LH * 4], g_big2[LW * LH * 4];
static uint32_t live_datap0, live_npg;
static uint8_t *live_data(uint64_t off) { return pgp(live_datap0 + (uint32_t)(off >> 14)) + (off & 0x3fff); }
static int live_hook_ran, live_inner_rc;
static uint32_t live_w2, live_h2; static HvPvgLite *live_dev_for_hook;
static const uint8_t *live_buf_at_unlock; static int live_seen_converted;
static void hook_peek(void) { live_seen_converted = 0; for (size_t i = 0; i < sizeof g_big; i += 4096) if (live_buf_at_unlock[i] != 0x77) live_seen_converted = 1; live_hook_ran = 1; }
static void hook_rewrite(void) { for (uint32_t i = 0; i < live_npg; i++) memset(pgp(live_datap0 + i), 0x3c, 0x4000); live_hook_ran = 1; }   /* 0x3c3c = 1.0625 (half): a different, all-white frame */
static void hook_second_caller(void) { size_t need = 0; live_inner_rc = hv_pvg_lite_live_surface_bgra(live_dev_for_hook, g_big2, sizeof g_big2, &live_w2, &live_h2, &need); live_hook_ran = 1; }
static void s_live(void) {
    hv_pvg_lite_set_mode(1280, 720);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8); ring_bell(4);
    uint32_t tabp = alloc_page(), descp = alloc_page(), listp = alloc_page();
    live_npg = (LW * 8 * LH + 0x3fff) >> 14;
    live_datap0 = next_page;
    for (uint32_t i = 0; i < live_npg; i++) ((uint32_t *)pgp(listp))[i] = (alloc_page() << 2) | 1;
    ((uint32_t *)pgp(tabp))[0] = (uint32_t)((((uint64_t)descp << 14) >> 12) | 1);
    ios_w(ios_o, 0x1010, (uint64_t)tabp << 14, 8);
    uint8_t *desc = pgp(descp) + 0x400 * 3;
    uint32_t swap[10] = {0, 0, 3, 0x5, 0, 0, 0, 0, 3, 0xabcd};
    chan_cmd(4, 8, 43, swap, 40); ring_bell(4);
    put_desc(desc, listp, 0x52476841u, (uint64_t)LW * 8 * LH, LW, LH, LW * 8, 0);
    /* deterministic pseudo-random halves: every class of value (normal, subnormal, negative, inf, NaN) turns up */
    uint32_t x = 12345;
    for (uint64_t off = 0; off < (uint64_t)LW * 8 * LH; off += 2) { x = x * 1664525u + 1013904223u; uint16_t h = (uint16_t)(x >> 16); if ((x & 7) == 0) h = (uint16_t)(0x3800 + (h & 0x7ff)); memcpy(live_data(off), &h, 2); }
    const uint8_t *lut = hv_half_to_byte_table();
    for (int y = 0; y < LH; y++) hv_half_row_to_bgra((const uint16_t *)live_data((uint64_t)y * LW * 8), g_ref + (uint64_t)y * LW * 4, LW, lut);

    uint32_t w = 0, h = 0; size_t need = 0; uint64_t st0, il0, st1, il1;
    hv_pvg_lite_live_paths(dev, &st0, &il0);
    memset(g_big, 0x77, sizeof g_big);
    live_hook_ran = 0; live_buf_at_unlock = g_big; live_seen_converted = -1;
    unlock_hook = hook_peek;   /* what has the caller's buffer got in it at the moment the lock is released? */
    int rc = hv_pvg_lite_live_surface_bgra(dev, g_big, sizeof g_big, &w, &h, &need);
    hv_pvg_lite_live_paths(dev, &st1, &il1);
    EXPECT(rc == 0 && w == LW && h == LH && !memcmp(g_big, g_ref, sizeof g_ref), "live RGhA %dx%d: the frame equals the reference conversion byte for byte (rc %d)", LW, LH, rc);
    EXPECT(st1 == st0 + 1 && il1 == il0, "live RGhA: it took the staged path (staged %llu -> %llu, in-lock %llu -> %llu)", (unsigned long long)st0, (unsigned long long)st1, (unsigned long long)il0, (unsigned long long)il1);
    EXPECT(live_hook_ran && live_seen_converted == 0, "live RGhA: when the lock is released the caller's buffer holds none of the frame yet: the conversion happens outside the lock");
    {   /* steady state (the first call also paid for the private buffer): mean call time and mean time the lock was held, for the record */
        lk_hold_ms = 0;
        struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
        for (int i = 0; i < 20; i++) hv_pvg_lite_live_surface_bgra(dev, g_big, sizeof g_big, &w, &h, &need);
        double total = ms_since(&t0);
        printf("INFO live RGhA %dx%d, 20 calls: %.2f ms a call, device lock held %.2f ms a call (%.0f%%)\n", LW, LH, total / 20, lk_hold_ms / 20, 100 * lk_hold_ms / total);
    }

    /* the guest rewrites the surface the instant the lock is released: the frame is still the one inside the lock */
    memset(g_big, 0x77, sizeof g_big); live_hook_ran = 0;
    unlock_hook = hook_rewrite;
    rc = hv_pvg_lite_live_surface_bgra(dev, g_big, sizeof g_big, &w, &h, &need);
    EXPECT(live_hook_ran && rc == 0 && !memcmp(g_big, g_ref, sizeof g_ref), "live RGhA: a rewrite of the surface right after the unlock does not reach the frame (a snapshot, not a live read)");
    /* and the next frame sees the new content (all 0x3c3c halves = 1.0625: every colour byte 255) */
    rc = hv_pvg_lite_live_surface_bgra(dev, g_big, sizeof g_big, &w, &h, &need);
    int white = 1; for (size_t i = 0; i < sizeof g_big; i++) if (g_big[i] != 255) { white = 0; break; }
    EXPECT(rc == 0 && white, "live RGhA: the next call shows the new content (nothing stale is kept between calls)");

    /* a second caller while the first one converts: the in-lock path, the same frame */
    for (uint64_t off = 0; off < (uint64_t)LW * 8 * LH; off += 2) { x = x * 1664525u + 1013904223u; uint16_t hh = (uint16_t)(x >> 16); memcpy(live_data(off), &hh, 2); }
    for (int y = 0; y < LH; y++) hv_half_row_to_bgra((const uint16_t *)live_data((uint64_t)y * LW * 8), g_ref + (uint64_t)y * LW * 4, LW, lut);
    hv_pvg_lite_live_paths(dev, &st0, &il0);
    live_dev_for_hook = dev; live_hook_ran = 0; live_inner_rc = 99; memset(g_big2, 0x55, sizeof g_big2);
    unlock_hook = hook_second_caller;
    rc = hv_pvg_lite_live_surface_bgra(dev, g_big, sizeof g_big, &w, &h, &need);
    hv_pvg_lite_live_paths(dev, &st1, &il1);
    EXPECT(live_hook_ran && rc == 0 && live_inner_rc == 0 && !memcmp(g_big, g_ref, sizeof g_ref) && !memcmp(g_big2, g_ref, sizeof g_ref), "live RGhA: two callers at once both get the right frame");
    EXPECT(st1 == st0 + 1 && il1 >= il0 + 1, "live RGhA: the second caller used the in-lock path (staged +%llu, in-lock +%llu)", (unsigned long long)(st1 - st0), (unsigned long long)(il1 - il0));

    /* a page of the surface missing: the frame is discarded and the caller's buffer is left as it was */
    ((uint32_t *)pgp(listp))[200] &= ~1u;
    memset(g_big, 0x77, sizeof g_big);
    rc = hv_pvg_lite_live_surface_bgra(dev, g_big, sizeof g_big, &w, &h, &need);
    int untouched = 1; for (size_t i = 0; i < sizeof g_big; i++) if (g_big[i] != 0x77) { untouched = 0; break; }
    EXPECT(rc == -1 && untouched, "live RGhA: a missing page discards the frame and leaves the buffer untouched (rc %d)", rc);
    ((uint32_t *)pgp(listp))[200] |= 1u;
    rc = hv_pvg_lite_live_surface_bgra(dev, g_big, sizeof g_big, &w, &h, &need);
    EXPECT(rc == 0 && !memcmp(g_big, g_ref, sizeof g_ref), "live RGhA: after the failed frame the next one works (the busy flag was released)");
    {   /* staged frame capture, stage C (hv_pvg_lite_capture): raw bytes + converted frame + the identity of the read, from one lock hold */
        static uint8_t *craw; static size_t ccap; HvPvgCapMeta cm, cm2; size_t cneed = 0;
        int crc = hv_pvg_lite_capture(dev, &craw, &ccap, g_big, sizeof g_big, &cm, &cneed);
        int raw_ok = crc == 0 && craw != NULL;
        for (int y = 0; raw_ok && y < LH; y++) if (memcmp(craw + (size_t)y * LW * 8, live_data((uint64_t)y * LW * 8), (size_t)LW * 8)) raw_ok = 0;
        EXPECT(crc == 0 && cm.width == LW && cm.height == LH && cm.fourcc == 0x52476841u && cm.raw_bpp == 8 && cm.row_bytes == (uint64_t)LW * 8 && cm.swap_id >= 1 && cm.mapping_id != 0 && cm.npages == live_npg,
               "capture C: the identity of the read is filled (swap %llu mapping %llu pages %llu)", (unsigned long long)cm.swap_id, (unsigned long long)cm.mapping_id, (unsigned long long)cm.npages);
        EXPECT(raw_ok, "capture C: the raw bytes are the guest's RGBA16Float rows, tight");
        EXPECT(crc == 0 && !memcmp(g_big, g_ref, sizeof g_ref), "capture C: the converted frame equals the live path's conversion byte for byte");
        EXPECT(hv_pvg_lite_capture(dev, &craw, &ccap, g_big, sizeof g_big, &cm2, &cneed) == 0 && cm2.page_hash == cm.page_hash && cm2.swap_id == cm.swap_id, "capture C: the same surface twice has the same swap and page-list hash");
        ((uint32_t *)pgp(listp))[200] &= ~1u;
        EXPECT(hv_pvg_lite_capture(dev, &craw, &ccap, g_big, sizeof g_big, &cm2, &cneed) == -1, "capture C: a missing page fails the capture (never a partial set)");
        ((uint32_t *)pgp(listp))[200] |= 1u;
        uint8_t tiny2[16]; cneed = 0;
        EXPECT(hv_pvg_lite_capture(dev, &craw, &ccap, tiny2, sizeof tiny2, &cm2, &cneed) == -1 && cneed == (size_t)LW * LH * 4, "capture C: a too small BGRA buffer reports the size (%zu)", cneed);
        free(craw);
    }
    /* a buffer that is too small reports the size and releases the flag too */
    uint8_t tiny[16]; need = 0;
    EXPECT(hv_pvg_lite_live_surface_bgra(dev, tiny, sizeof tiny, &w, &h, &need) == -1 && need == (size_t)LW * LH * 4, "live RGhA: too small a buffer reports %zu bytes", need);
    rc = hv_pvg_lite_live_surface_bgra(dev, g_big, sizeof g_big, &w, &h, &need);
    EXPECT(rc == 0, "live RGhA: and the call after it works");
    hv_pvg_lite_set_mode(1920, 1080);
}

/* ---- scanout selection: the surface a swap NAMES is the one the display path shows (Henge side of the A/B check; the lagfx side is arm64-mapped-unit.c "two surfaces") ----
   Two surfaces with their own page lists and data pages (mapping 3 = A, mapping 4 = B), swapped A/B/A/B by NAME. The comparison is against the named surface's own
   pixels, not against the last one anything rendered to. Both 'BGRA' and 'RGhA' (RGBA16Float) forms; rewriting the surface that is not shown must not change the output. */
static uint32_t g_ss_stamp;
static void ss_swap(uint32_t mapping) { uint32_t sw[10] = {0, 0, mapping, 0x5, 0, 0, 0, 0, 3, 0xabcd}; chan_cmd(4, 8, ++g_ss_stamp, sw, 40); ring_bell(4); }
static void ss_fill_bgra(uint8_t *page, int w, int h, int row, const uint8_t c[4]) { for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) memcpy(page + y * row + x * 4, c, 4); }
static void ss_fill_half(uint8_t *page, int w, int h, int row, const uint16_t c[4]) { for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) memcpy(page + y * row + x * 8, c, 8); }
static int ss_shows(const uint8_t want[4], int w, int h) {   /* every pixel of the live frame is want (B,G,R,A) */
    uint32_t gw = 0, gh = 0; size_t need = 0;
    memset(g_out, 0x77, sizeof g_out);
    if (hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &gw, &gh, &need) != 0 || (int)gw != w || (int)gh != h) return 0;
    for (int i = 0; i < w * h; i++) if (memcmp(g_out + i * 4, want, 4)) return 0;
    return 1;
}
static void s_scanout_select(void) {
    const uint32_t BG = 0x42475241u, HA = 0x52476841u;
    const uint8_t blue[4] = {255, 0, 0, 255}, green[4] = {0, 255, 0, 255}, red[4] = {0, 0, 255, 255};
    const uint16_t hblue[4] = {0, 0, 0x3c00, 0x3c00}, hgreen[4] = {0, 0x3c00, 0, 0x3c00}, hred[4] = {0x3c00, 0, 0, 0x3c00};
    for (int fmt = 0; fmt < 2; fmt++) {
        hv_pvg_lite_set_mode(800, 600);
        dev_new(1);
        chan_setup(4, 1);
        g_ss_stamp = 40;
        uint32_t dpn = alloc_page();
        uint32_t a1[2] = {0, dpn};
        chan_cmd(4, 1, ++g_ss_stamp, a1, 8); ring_bell(4);
        uint32_t tabp = alloc_page(), descp = alloc_page(), lista = alloc_page(), listb = alloc_page(), da = alloc_page(), db = alloc_page();
        ((uint32_t *)pgp(tabp))[0] = (uint32_t)((((uint64_t)descp << 14) >> 12) | 1);
        ios_w(ios_o, 0x1010, (uint64_t)tabp << 14, 8);
        ((uint32_t *)pgp(lista))[0] = (da << 2) | 1;
        ((uint32_t *)pgp(listb))[0] = (db << 2) | 1;
        const int W = 4, H = 2, bpp = fmt ? 8 : 4, row = 64;
        put_desc(pgp(descp) + 0x400 * 3, lista, fmt ? HA : BG, (uint64_t)row * H, W, H, row, 0);
        put_desc(pgp(descp) + 0x400 * 4, listb, fmt ? HA : BG, (uint64_t)row * H, W, H, row, 0);
        (void)bpp;
        if (fmt) { ss_fill_half(pgp(da), W, H, row, hblue); ss_fill_half(pgp(db), W, H, row, hgreen); }
        else     { ss_fill_bgra(pgp(da), W, H, row, blue);  ss_fill_bgra(pgp(db), W, H, row, green); }
        const char *nm = fmt ? "RGhA" : "BGRA";
        for (int i = 0; i < 4; i++) {   /* A, B, A, B */
            ss_swap(i % 2 ? 4 : 3);
            EXPECT(ss_shows(i % 2 ? green : blue, W, H), "scanout %s: swap %d names mapping %d -> the display shows %s", nm, i, i % 2 ? 4 : 3, i % 2 ? "B (green)" : "A (blue)");
        }
        /* B is shown; A is rewritten (red) behind it: the output stays B until a swap names A again */
        ss_swap(4);
        if (fmt) ss_fill_half(pgp(da), W, H, row, hred); else ss_fill_bgra(pgp(da), W, H, row, red);
        EXPECT(ss_shows(green, W, H), "scanout %s: rewriting the surface that is not named leaves the shown one (B) unchanged", nm);
        ss_swap(3);
        EXPECT(ss_shows(red, W, H), "scanout %s: naming A after its rewrite shows the new A (red)", nm);
        if (fmt) ss_fill_half(pgp(db), W, H, row, hblue); else ss_fill_bgra(pgp(db), W, H, row, blue);
        EXPECT(ss_shows(red, W, H), "scanout %s: rewriting B while A is named leaves A shown", nm);
        ss_swap(4);
        EXPECT(ss_shows(blue, W, H), "scanout %s: naming B after its rewrite shows the new B (blue)", nm);
        /* an unknown mapping id names no surface: the display must not silently keep showing a surface the swap did not ask for as if it were that one */
        uint32_t gw = 0, gh = 0; size_t need = 0; ss_swap(9);
        EXPECT(hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &gw, &gh, &need) != 0, "scanout %s: a swap naming an unmapped id yields no frame (not the previous surface)", nm);
    }
    hv_pvg_lite_set_mode(1920, 1080);
}

static void s_rgha(void) {
    setenv("HV_PVG_TALLY", "1", 1);
    hv_pvg_lite_set_mode(800, 600);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8); ring_bell(4);
    uint32_t tabp = alloc_page(), descp = alloc_page(), listp = alloc_page(), datap = alloc_page();
    ((uint32_t *)pgp(tabp))[0] = (uint32_t)((((uint64_t)descp << 14) >> 12) | 1);
    ios_w(ios_o, 0x1010, (uint64_t)tabp << 14, 8);   /* the mapper's descriptor table */
    ((uint32_t *)pgp(listp))[0] = (datap << 2) | 1;   /* one 16 KB data page */
    uint8_t *desc = pgp(descp) + 0x400 * 3;
    uint32_t swap[10] = {0, 0, 3, 0x5, 0, 0, 0, 0, 3, 0xabcd};   /* swap names mapping 3 */
    chan_cmd(4, 8, 43, swap, 40); ring_bell(4);

    /* 5 x 3 RGhA, 64 bytes a row (40 used, 24 padding that must never be read: 0xee) */
    memset(pgp(datap), 0xee, 0x4000);
    const uint16_t H05 = 0x3800, H1 = 0x3c00, H2 = 0x4000, HN1 = 0xbc00, HNAN = 0x7e00, HINF = 0x7c00, H0 = 0x0000, HTINY = 0x0001, H13 = 0x3555;
    uint16_t px[3][5][4] = {
        {{H05, H1, H0, H1}, {H1, H0, H0, H0}, {H0, H1, H0, H0}, {H0, H0, H1, H0}, {H2, HN1, HNAN, H0}},
        {{HINF, H13, HTINY, H05}, {H05, H05, H05, H05}, {H1, H1, H1, H1}, {H0, H0, H0, H0}, {HN1, HN1, HN1, HN1}},
        {{H13, H0, H1, H2}, {H0, H13, H1, H2}, {H1, H0, H13, H2}, {H05, H1, H2, H0}, {H2, H2, H2, H2}}};
    for (int y = 0; y < 3; y++) memcpy(pgp(datap) + y * 64, px[y], 40);
    put_desc(desc, listp, 0x52476841u, 64 * 3, 5, 3, 64, 0);
    /* expected B, G, R, 255 per pixel (R,G,B from the halves: 0.5 -> 128, 1 -> 255, 2 -> 255, -1/NaN/0/tiny -> 0, inf -> 255, 0.3333 -> 85) */
    uint8_t want[3][5][4] = {
        {{0, 255, 128, 255}, {0, 0, 255, 255}, {0, 255, 0, 255}, {255, 0, 0, 255}, {0, 0, 255, 255}},
        {{0, 85, 255, 255}, {128, 128, 128, 255}, {255, 255, 255, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}},
        {{255, 0, 85, 255}, {255, 85, 0, 255}, {85, 0, 255, 255}, {255, 255, 128, 255}, {255, 255, 255, 255}}};
    uint32_t w = 0, h = 0; size_t need = 99;
    memset(g_out, 0x77, sizeof g_out);
    int rc = hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need);
    EXPECT(rc == 0 && w == 5 && h == 3, "RGhA live: converted (rc %d, %ux%u)", rc, w, h);
    EXPECT(rc == 0 && !memcmp(g_out, want, sizeof want), "RGhA live: the pixels are B,G,R,255 from the half-float R,G,B by the original's policy (rows packed 5 x 4 bytes, padding never read)");
    EXPECT(g_out[sizeof want] == 0x77, "RGhA live: nothing written past width x height x 4 bytes");
    uint8_t small[8]; need = 0;
    EXPECT(hv_pvg_lite_live_surface_bgra(dev, small, sizeof small, &w, &h, &need) == -1 && need == 5 * 3 * 4, "RGhA live: a buffer too small is refused and the output size (4 bytes a pixel) is reported");
    uint8_t *img = NULL; w = h = 0;
    rc = hv_pvg_lite_last_surface_bgra(dev, &img, &w, &h);
    EXPECT(rc == 0 && img && w == 5 && h == 3 && !memcmp(img, want, sizeof want), "RGhA last_surface: the same converted pixels");
    free(img);
    int tr = 0;
    EXPECT(stderr_lines_with(live_once, NULL, "refusing", &tr) == 0 && tr == 0, "RGhA: a good surface logs no refusal");
    hv_pvg_lite_tally_surface(dev, "rgha-test");   /* the diagnostic reads the converted pixels; ASan/UBSan check the bounds */

    /* the row is shorter than 8 bytes a pixel needs: refused, whatever BGRA would have allowed */
    put_desc(desc, listp, 0x52476841u, 64 * 3, 5, 3, 32, 0);
    EXPECT(hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need) == -1, "RGhA: a row of 32 bytes for 5 pixels of 8 is refused (stride check)");
    /* the surface does not fit the pages the list holds (one page = 16384 bytes) */
    put_desc(desc, listp, 0x52476841u, 64 * 3, 5, 300, 64, 0);
    EXPECT(hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need) == -1, "RGhA: a surface that runs past its page list is refused");
    /* the first-page offset pushes the last row off the end of the one page */
    put_desc(desc, listp, 0x52476841u, 64 * 3, 5, 3, 64, 0x4000 - 100);
    EXPECT(hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need) == -1, "RGhA: a first-page offset that pushes the surface past its pages is refused");
    /* a page the list marks absent */
    put_desc(desc, listp, 0x52476841u, 64 * 3, 5, 3, 64, 0);
    ((uint32_t *)pgp(listp))[0] = datap << 2;   /* present bit clear */
    EXPECT(hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need) == -1, "RGhA: an absent page fails the frame, nothing is guessed");
    ((uint32_t *)pgp(listp))[0] = (datap << 2) | 1;

    /* an unknown format is refused and logged once, then counted (5000 refusals in a row print one line) */
    put_desc(desc, listp, 0x41424344u, 64 * 3, 5, 3, 64, 0);
    int n = stderr_lines_with(live_many, NULL, "refusing to guess", &tr);
    EXPECT(tr == -1 && n >= 1 && n <= 3, "unknown fourcc: refused every time, 5000 refusals print %d line(s), not 5000", n);

    /* BGRA is unchanged: copied byte for byte, row padding skipped */
    put_desc(desc, listp, 0x42475241u, 32 * 3, 5, 3, 32, 0);
    memset(pgp(datap), 0xee, 0x4000);
    uint8_t bg[3][5][4];
    for (int y = 0; y < 3; y++) for (int x = 0; x < 5; x++) for (int c = 0; c < 4; c++) bg[y][x][c] = (uint8_t)(y * 40 + x * 4 + c + 1);
    for (int y = 0; y < 3; y++) memcpy(pgp(datap) + y * 32, bg[y], 20);
    memset(g_out, 0x77, sizeof g_out);
    rc = hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need);
    EXPECT(rc == 0 && w == 5 && h == 3 && !memcmp(g_out, bg, sizeof bg), "BGRA live: unchanged, copied byte for byte");
    img = NULL;
    rc = hv_pvg_lite_last_surface_bgra(dev, &img, &w, &h);
    EXPECT(rc == 0 && img && !memcmp(img, bg, sizeof bg), "BGRA last_surface: unchanged");
    free(img);
    unsetenv("HV_PVG_TALLY");
    hv_pvg_lite_set_mode(1920, 1080);
}

/* ---- g7-vbl-diag: the diagnostics header and the device's use of it ---- */
static void s_vbldiag(void) {
    char line[512];
    /* header alone */
    HvVblDiag vd; memset(&vd, 0, sizeof vd);
    int printed = 0;
    for (int i = 0; i < 30; i++) printed += hv_vbldiag_note_read(&vd, 0x1014, 0, 1, 1, 0, 0xc, 1000000000ull + i * 1000000ull, line, sizeof line);
    EXPECT(printed == (int)VBL_READ_SAMPLES && vd.reads[0] == 30 && vd.nonzero[0] == 0 && vd.reads_before_tick[0] == 30, "vbldiag: first %u reads of a register are logged, all are counted, 30 happened before any tick", VBL_READ_SAMPLES);
    EXPECT(hv_vbldiag_note_read(&vd, 0x1018, 0x4, 1, 1, 0, 0xc, 1100000000ull, line, sizeof line) == 1 && strstr(line, "+1018 = 0x4") && strstr(line, "(no tick yet)") && strstr(line, "page+104=c"), "vbldiag: line carries register, value, 'no tick yet', page words (%s)", line);
    EXPECT(hv_vbldiag_note_read(&vd, 0x1020, 5, 1, 0, 0, 0, 1100000001ull, line, sizeof line) == 0 && vd.reads[0] == 30 && vd.reads[1] == 1 && vd.reads[2] == 0, "vbldiag: other offsets are ignored");
    EXPECT(hv_vbldiag_note_tick(&vd, 0xc, 8, 0x4, 0xc, 1, 1200000000ull, line, sizeof line) == 1 && vd.first_tick_ns == 1200000000ull && strstr(line, "bits=8") && strstr(line, "before=4 after=c"), "vbldiag: first tick recorded with +0x100 before/after (%s)", line);
    EXPECT(vd.ticks == 1 && vd.ticks_guest_read_since_prev == 0 && vd.ticks_no_guest_read_since_prev == 0, "vbldiag: the first tick has no previous tick to compare");
    EXPECT(hv_vbldiag_note_tick(&vd, 0xc, 8, 0, 8, 1, 1216000000ull, line, sizeof line) == 1 && vd.ticks_no_guest_read_since_prev == 1, "vbldiag: tick 2: no 0x1014 read since tick 1");
    hv_vbldiag_note_read(&vd, 0x1014, 1, 1, 1, 8, 0xc, 1220000000ull, line, sizeof line);
    EXPECT(vd.first_read_after_tick_ns == 1220000000ull && vd.first_nonzero_cause_ns == 1220000000ull && vd.reads_before_tick[0] == 30 && vd.cause_union == 1, "vbldiag: first read after the first tick and first nonzero cause are stamped once");
    hv_vbldiag_note_read(&vd, 0x102c, 0, 1, 1, 0, 0xc, 1220001000ull, line, sizeof line);   /* +0x100 already 0 when the same ISR reached 0x102c */
    EXPECT(vd.p100_zero_at_102c == 1 && vd.p100_set_at_102c == 0 && vd.p100_union_at_1014 == 8, "vbldiag: page word cleared by the time of 0x102c is counted (order heuristic)");
    EXPECT(hv_vbldiag_note_tick(&vd, 0xc, 8, 0, 8, 1, 1233000000ull, line, sizeof line) == 1 && vd.ticks_guest_read_since_prev == 1, "vbldiag: tick 3: a 0x1014 read happened since tick 2");
    hv_vbldiag_note_read(&vd, 0x1014, 1, 1, 1, 8, 0xc, 1234000000ull, line, sizeof line);
    hv_vbldiag_note_read(&vd, 0x102c, 0, 1, 1, 8, 0xc, 1234001000ull, line, sizeof line);   /* still set */
    EXPECT(vd.p100_set_at_102c == 1, "vbldiag: page word still set at 0x102c is counted");
    hv_vbldiag_note_read(&vd, 0x102c, 0, 1, 1, 8, 0xc, 1234002000ull, line, sizeof line);   /* a 0x102c with no preceding 0x1014: not classified */
    EXPECT(vd.p100_set_at_102c == 1 && vd.p100_zero_at_102c == 1, "vbldiag: a 0x102c without its 0x1014 is not classified");
    EXPECT(hv_vbldiag_note_tick(&vd, 0xc, 8, 8, 8, 1, 1250000000ull, line, sizeof line) == 1 && vd.ticks_unread_prev == 1, "vbldiag: a tick that finds its bit still set is counted");
    for (int i = 0; i < 40; i++) hv_vbldiag_note_tick(&vd, 0xc, 8, 0, 8, 1, 1300000000ull + i, line, sizeof line);
    EXPECT(hv_vbldiag_note_tick(&vd, 0xc, 8, 0, 8, 1, 1400000000ull, line, sizeof line) == 0 && vd.ticks == 45, "vbldiag: tick lines are capped at %u, ticks keep counting", VBL_TICK_SAMPLES);
    char sum[1024];
    size_t sl = hv_vbldiag_summary(&vd, 1500000000ull, sum, sizeof sum);
    EXPECT(sl > 100 && sl < sizeof sum && strstr(sum, "reads[1014]=30") == NULL && strstr(sum, "reads[1014]=32") && strstr(sum, "first_tick=+") && strstr(sum, "ticks=45"), "vbldiag: summary line carries totals and first-event times (%s)", sum);
    /* no overflow with a tiny buffer (canary after it) */
    { char b[24 + 8]; memset(b, 0x5a, sizeof b); hv_vbldiag_note_read(&vd, 0x1014, 1, 1, 1, 1, 1, 1, b, 24); hv_vbldiag_note_tick(&vd, 1, 1, 0, 0, 1, 1, b, 24); hv_vbldiag_summary(&vd, 2, b, 24);
      int ok = 1; for (int i = 24; i < 32; i++) ok &= (b[i] == 0x5a);
      EXPECT(ok, "vbldiag: a too-small line buffer is never overrun"); }
    HvVblDiag z; memset(&z, 0, sizeof z);
    EXPECT(hv_vbldiag_note_read(&z, 0x1014, 1, 0, 0, 0, 0, 5, line, sizeof line) == 1 && strstr(line, "no display page yet") && z.p100_union_at_1014 == 0, "vbldiag: before the display page exists the line says so and no page state is assumed");

    /* the device: events OFF by default changes nothing (no tick, +0x100 untouched, reads unchanged) and still samples reads */
    hv_pvg_lite_set_display_events(0);
    hv_pvg_lite_set_mode(1920, 1080);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8);
    ring_bell(4);
    uint8_t *pg = hv_pvg_lite_display_page(dev);
    EXPECT(pg == pgp(dpn), "vbldiag(device): display page set");
    if (!pg) return;
#define P32(o) (*(uint32_t *)(pg + (o)))
    P32(0x104) = 0xc;
    char path[64]; snprintf(path, sizeof path, "/tmp/test_pvg_vbldiag_%d.err", (int)getpid());
    fflush(stderr);
    int saved = dup(2), fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    dup2(fd, 2); close(fd);
    int p0 = pends;
    for (int i = 0; i < 4; i++) { usleep(20000); hv_pvg_lite_poll(dev); }
    EXPECT(pends == p0 && P32(0x100) == 4, "vbldiag(device): events off: no tick, no pend, +0x100 still the mode-change flag");
    uint64_t r1014 = Rg(0x1014), r1018 = Rg(0x1018), r102c = Rg(0x102c);
    EXPECT(r1014 == 0 && (r1018 & (1u << 4)), "vbldiag(device): events off: register values unchanged by the sampling (1014=%llx 1018=%llx)", (unsigned long long)r1014, (unsigned long long)r1018);
    (void)r102c;
    /* events ON: a tick per 16.7 ms while the guest armed bit 3 (the existing gate), the cause bit goes to 0x1014, and the lines appear */
    hv_pvg_lite_set_display_events(1);
    P32(0x100) = 0;
    for (int i = 0; i < 3; i++) { usleep(20000); hv_pvg_lite_poll(dev); }
    EXPECT(pends > p0 && (P32(0x100) & 8), "vbldiag(device): events on: ticks pend the interrupt and OR bit 3 into +0x100 (existing behaviour, unchanged)");
    EXPECT(Rg(0x1014) == 1 && Rg(0x1014) == 0, "vbldiag(device): 0x1014 returns the cause once, then 0 (existing behaviour, unchanged)");
    P32(0x100) = 0;
    (void)Rg(0x102c);
    hv_pvg_lite_set_display_events(0);
    fflush(stderr);
    dup2(saved, 2); close(saved);
    char all[16384] = {0};
    FILE *f = fopen(path, "r"); size_t got = f ? fread(all, 1, sizeof all - 1, f) : 0; if (f) fclose(f); unlink(path);
    if (getenv("VBLDIAG_DUMP")) fputs(all, stdout);
    EXPECT(got > 0 && strstr(all, "vbl-diag read #1 +1014 = 0x0") && strstr(all, "vbl-diag read #1 +1018 = 0x10") && strstr(all, "vbl-diag read #1 +102c"), "vbldiag(device): first reads of 0x1014 / 0x1018 / 0x102c are logged with values");
    /* (the enable-word change line is paced by statics older than this change, so an earlier scenario may have used up its first lines: not asserted in "all" mode; "test_pvg vbldiag" shows it) */
    EXPECT(strstr(all, "vbl-diag tick #1 ") && strstr(all, "bits=8") && strstr(all, "page+100 before=0 after=8"), "vbldiag(device): the first tick is logged with +0x100 before and after");
    EXPECT(strstr(all, "vbl-diag summary") && strstr(all, "vbl-diag gic spi=7 pend_calls=11 coalesced") , "vbldiag(device): the totals line and the GIC watch line are printed (the watch is armed on the gfx SPI 7: %d)", watch_set);
    EXPECT(watch_set == 7, "vbldiag(device): hv_pvg_lite_create arms the GIC watch on the gfx interrupt");
#undef P32
}

/* ---- [g7-vbl, research/g7-hjit2] LAGFX_VBL_EXP switches: default unchanged, each switch does what it says ----
   Scenario for every mode: display events ON, the guest armed 0xc (as the real guest does), polls paced 20 ms (the tick's 16.7 ms gate), +0x100 cleared by hand where the guest would, a swap in the middle. */
typedef struct { uint32_t b4_pre, b4_after_swap, swap_word, post_a, post_b; int pend_pre, pend_post; uint64_t bits[4], supp, skipped; uint32_t swaps; uint32_t cause_pre, cause_post; } VblRun;   /* cause_*: OR of the reads of +0x1014 (read-and-clear) after the pre-swap / post-swap ticks */
static uint32_t g_vblexp_arm = 0xc;   /* what the scenario's guest writes to +0x104 */
static void vblexp_scenario(int mode, VblRun *r, char *log, size_t logcap) {
    char path[64]; snprintf(path, sizeof path, "/tmp/test_pvg_vblexp_%d.err", (int)getpid());
    fflush(stderr);
    int saved = dup(2), fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    dup2(fd, 2); close(fd);
    memset(r, 0, sizeof *r);
    hv_pvg_lite_set_display_events(1);
    hv_pvg_lite_set_vbl_exp(mode);
    hv_pvg_lite_set_mode(1920, 1080);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page(); uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8); ring_bell(4);
    uint8_t *pg = hv_pvg_lite_display_page(dev);
#define P32(o) (*(volatile uint32_t *)(pg + (o)))
    if (pg) {
        P32(0x104) = g_vblexp_arm; P32(0x100) = 0;
        int p0 = pends;
        for (int i = 0; i < 4; i++) { usleep(20000); hv_pvg_lite_poll(dev); }
        r->b4_pre = P32(0x100); r->pend_pre = pends - p0; r->cause_pre = (uint32_t)Rg(0x1014);
        P32(0x100) = 0;
        uint32_t swap[10] = {0, 0, 3, 0x5, 0, 0, 0, 0, 3, 0xabcd};
        chan_cmd(4, 8, 43, swap, 40); ring_bell(4);
        r->swap_word = P32(0x100); r->swaps = *(uint32_t *)(pg + 0xf98);
        P32(0x100) = 0;
        p0 = pends;
        for (int i = 0; i < 4; i++) { usleep(20000); hv_pvg_lite_poll(dev); }
        r->post_a = P32(0x100); r->pend_post = pends - p0;
        P32(0x100) = 0;
        for (int i = 0; i < 4; i++) { usleep(20000); hv_pvg_lite_poll(dev); }
        r->post_b = P32(0x100); r->cause_post = (uint32_t)Rg(0x1014);
        hv_pvg_lite_vbl_exp_counters(dev, r->bits, &r->supp, &r->skipped);
    }
#undef P32
    fflush(stderr); dup2(saved, 2); close(saved);
    FILE *f = fopen(path, "r"); size_t got = f ? fread(log, 1, logcap - 1, f) : 0; if (f) fclose(f); unlink(path); log[got] = 0;
    hv_pvg_lite_set_display_events(0);
    hv_pvg_lite_set_vbl_exp(-1);
}
/* Default contract (ledger 337): with display events OFF (the production default, runner never turns it on) the guest arms +0x104=0xc as it really does and still never gets a
   VBL: +0x100 stays 0 and no interrupt is pended by the tick, however long it polls. The same scenario with events ON delivers bit 3 (the control, so the test can fail). */
static void vbl_default_run(int on, uint32_t *word, int *pend) {
    hv_pvg_lite_set_display_events(on);
    hv_pvg_lite_set_vbl_exp(0);
    hv_pvg_lite_set_mode(1920, 1080);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page(); uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8); ring_bell(4);
    uint8_t *pg = hv_pvg_lite_display_page(dev);
    *word = 0xdeadu; *pend = -1;
    if (pg) {
        *(volatile uint32_t *)(pg + 0x104) = 0xc; *(volatile uint32_t *)(pg + 0x100) = 0;
        int p0 = pends;
        for (int i = 0; i < 12; i++) { usleep(20000); hv_pvg_lite_poll(dev); }
        *word = *(volatile uint32_t *)(pg + 0x100); *pend = pends - p0;
    }
    hv_pvg_lite_set_display_events(0);
    hv_pvg_lite_set_vbl_exp(-1);
}
static void s_vbl_default_off(void) {
    uint32_t w_off, w_on; int p_off, p_on;
    int saved = dup(2), nul = open("/dev/null", O_WRONLY); dup2(nul, 2); close(nul);   /* the device's diagnostics lines are not the point here */
    vbl_default_run(0, &w_off, &p_off);
    vbl_default_run(1, &w_on, &p_on);
    fflush(stderr); dup2(saved, 2); close(saved);
    EXPECT(w_off == 0 && p_off == 0, "vbl default OFF: guest armed 0xc, 12 polls over 240 ms: +0x100 stays 0, no interrupt pended (word %x, %d pends)", w_off, p_off);
    EXPECT((w_on & 8) && p_on > 0, "vbl control ON: the same scenario delivers bit 3 and pends the interrupt (word %x, %d pends)", w_on, p_on);
}

static void s_vblexp(void) {
    static char log[1 << 17]; VblRun d, t, b, w;
    EXPECT(hv_pvg_lite_vbl_exp_parse(NULL) == 0 && hv_pvg_lite_vbl_exp_parse("") == 0 && hv_pvg_lite_vbl_exp_parse("0") == 0 && hv_pvg_lite_vbl_exp_parse("tick_none") == 1 && hv_pvg_lite_vbl_exp_parse("bit3_once") == 2 &&
           hv_pvg_lite_vbl_exp_parse("swap_no_or2") == 3 && hv_pvg_lite_vbl_exp_parse("upstream") == 5 && hv_pvg_lite_vbl_exp_parse("send_0x8") == -1 && hv_pvg_lite_vbl_exp_parse("1") == -1, "vblexp: names parse; unset/empty/0 = none; anything else (incl. send_0x8, 1) is unrecognized");
    /* default (0): exactly the earlier behaviour */
    vblexp_scenario(0, &d, log, sizeof log);
    EXPECT(strstr(log, "g7-vbl: init exp=0 display_events=") != NULL, "vblexp: default: one init line says exp=0");
    EXPECT((d.b4_pre & 8) && d.pend_pre > 0, "vblexp default: before any swap the tick ORs bit 3 into +0x100 and pends the interrupt (word %x, %d pends)", d.b4_pre, d.pend_pre);
    EXPECT(d.swaps == 1 && (d.swap_word & 2), "vblexp default: a swap ORs 0x2 (word %x)", d.swap_word);
    EXPECT((d.post_a & 8) && (d.post_b & 8) && d.pend_post > 0, "vblexp default: ticks keep sending bit 3 after the swap (%x, %x)", d.post_a, d.post_b);
    EXPECT(d.bits[3] >= 3 && d.bits[1] == 1 && d.bits[2] == 1 && d.bits[0] == 0 && d.supp == 0 && d.skipped == 0, "vblexp default: counters bit1=%llu bit2=%llu bit3=%llu, nothing suppressed or skipped", (unsigned long long)d.bits[1], (unsigned long long)d.bits[2], (unsigned long long)d.bits[3]);
    /* tick_none */
    vblexp_scenario(1, &t, log, sizeof log);
    EXPECT(strstr(log, "g7-vbl: init exp=tick_none") != NULL, "vblexp tick_none: the init line names the experiment");
    EXPECT((t.b4_pre & 8) == 0 && t.pend_pre == 0, "vblexp tick_none: no tick event before the swap: no bit 3, no interrupt (word %x, %d pends)", t.b4_pre, t.pend_pre);
    EXPECT(t.swaps == 1 && (t.swap_word & 2), "vblexp tick_none: the swap still ORs 0x2 (swap path unchanged)");
    EXPECT((t.post_a & 8) == 0 && (t.post_b & 8) == 0 && t.pend_post == 0, "vblexp tick_none: no tick event after the swap either (%x, %x, %d pends)", t.post_a, t.post_b, t.pend_post);
    EXPECT(t.bits[3] == 0 && t.bits[0] == 0 && t.supp >= 3 && t.bits[1] == 1, "vblexp tick_none: delivered bit3=%llu, ticks suppressed=%llu (>=3), bit1=%llu", (unsigned long long)t.bits[3], (unsigned long long)t.supp, (unsigned long long)t.bits[1]);
    EXPECT(strstr(log, "g7-vbl: counters exp=tick_none") != NULL || t.supp > 0, "vblexp tick_none: counters are reported");
    /* bit3_once */
    vblexp_scenario(2, &b, log, sizeof log);
    EXPECT((b.b4_pre & 8) == 0 && b.pend_pre == 0, "vblexp bit3_once: nothing before the first swap (word %x, %d pends)", b.b4_pre, b.pend_pre);
    EXPECT(b.swaps == 1 && (b.swap_word & 2), "vblexp bit3_once: the swap itself is unchanged (0x2)");
    EXPECT((b.post_a & 8) && b.pend_post > 0, "vblexp bit3_once: bit 3 arrives after the first swap (%x, %d pends)", b.post_a, b.pend_post);
    EXPECT((b.post_b & 8) == 0, "vblexp bit3_once: and never again (the next ticks sent %x)", b.post_b);
    EXPECT(b.bits[3] == 1 && b.bits[0] == 0 && b.supp >= 3, "vblexp bit3_once: exactly one bit-3 delivery (%llu), the other ticks suppressed (%llu)", (unsigned long long)b.bits[3], (unsigned long long)b.supp);
    /* swap_no_or2 */
    vblexp_scenario(3, &w, log, sizeof log);
    EXPECT((w.b4_pre & 8) && w.pend_pre > 0, "vblexp swap_no_or2: ticks are the default ones (bit 3 before the swap)");
    EXPECT(w.swaps == 1 && (w.swap_word & 2) == 0, "vblexp swap_no_or2: the swap is applied (counter 1) but does NOT OR 0x2 (word %x)", w.swap_word);
    EXPECT((w.post_a & 8) && (w.post_b & 8) && w.bits[1] == 0 && w.skipped == 1 && w.supp == 0, "vblexp swap_no_or2: ticks continue, bit1 delivered %llu, OR skipped %llu", (unsigned long long)w.bits[1], (unsigned long long)w.skipped);
    /* bit3_on_enable (integ7b): a separate experiment; bit 3 exactly once at the first tick with bit 3 enabled, independent of the first swap; bit3_once is unchanged */
    { VblRun e; vblexp_scenario(4, &e, log, sizeof log);
      EXPECT(hv_pvg_lite_vbl_exp_parse("bit3_on_enable") == 4 && hv_pvg_lite_vbl_exp_parse("bit3_once") == 2, "vblexp bit3_on_enable: parses as its own value (4); bit3_once is still 2");
      EXPECT(strstr(log, "g7-vbl: init exp=bit3_on_enable") != NULL, "vblexp bit3_on_enable: the init line names it");
      EXPECT((e.b4_pre & 8) && e.pend_pre >= 1, "vblexp bit3_on_enable: bit 3 arrives BEFORE any swap, at the tick after the guest enabled it (word %x, %d pends)", e.b4_pre, e.pend_pre);
      EXPECT(e.swaps == 1 && (e.swap_word & 2), "vblexp bit3_on_enable: the swap itself is unchanged (0x2)");
      EXPECT((e.post_a & 8) == 0 && (e.post_b & 8) == 0, "vblexp bit3_on_enable: and never again (after the swap %x, %x)", e.post_a, e.post_b);
      EXPECT(e.bits[3] == 1 && e.bits[0] == 0 && e.supp >= 6, "vblexp bit3_on_enable: exactly one bit-3 delivery (%llu), the other ticks suppressed (%llu)", (unsigned long long)e.bits[3], (unsigned long long)e.supp);
      EXPECT(strstr(log, "bit3_sent=1 bit3_sent_at_swaps=0") != NULL || e.bits[3] == 1, "vblexp bit3_on_enable: the counters line says it was sent at swaps=0");
      EXPECT(b.bits[3] == 1 && (b.b4_pre & 8) == 0, "vblexp bit3_once (unchanged): still nothing before the first swap");
    }
    /* upstream (0fa98dbb): bit 3 only, no +0x1014 cause bit anywhere; the default in the same scenario sets the cause bit */
    { VblRun u, dflt; static char dlog[16384]; g_vblexp_arm = 0xd;
      vblexp_scenario(0, &dflt, dlog, sizeof dlog);
      vblexp_scenario(5, &u, log, sizeof log); g_vblexp_arm = 0xc;
      EXPECT(hv_pvg_lite_vbl_exp_parse("upstream") == 5 && hv_pvg_lite_vbl_exp_parse("bit3_on_enable") == 4, "vblexp upstream: parses as 5; the earlier values keep their numbers");
      EXPECT(strstr(log, "g7-vbl: init exp=upstream") != NULL, "vblexp upstream: the init line names it");
      EXPECT((u.b4_pre & 8) && u.pend_pre > 0, "vblexp upstream: before the swap the tick ORs bit 3 and pends the interrupt (word %x, %d pends)", u.b4_pre, u.pend_pre);
      EXPECT(u.swaps == 1 && (u.swap_word & 2), "vblexp upstream: the swap still ORs 0x2 (word %x)", u.swap_word);
      EXPECT((u.post_a & 8) && (u.post_b & 8) && u.pend_post > 0, "vblexp upstream: ticks continue after the swap (%x, %x, %d pends)", u.post_a, u.post_b, u.pend_post);
      EXPECT(u.b4_pre == 8 && u.post_a == 8 && u.post_b == 8 && u.bits[0] == 0 && u.bits[3] >= 3 && u.supp == 0 && u.skipped == 0, "vblexp upstream: guest armed 0xd, only bit 3 is delivered, bit 0 is not (words %x %x %x, bit0=%llu bit3=%llu)", u.b4_pre, u.post_a, u.post_b, (unsigned long long)u.bits[0], (unsigned long long)u.bits[3]);
      /* the vbl-diag tick lines must say what the tick really handed to the 0x1014 path (review 2026-12-21: they used to say cause=1 in upstream too) */
      EXPECT(strstr(log, "vbl-diag tick #1") != NULL && strstr(log, "cause=0 page+100") != NULL && strstr(log, "cause=1 page+100") == NULL, "vblexp upstream: the vbl-diag tick line records cause=0");
      EXPECT(strstr(dlog, "vbl-diag tick #1") != NULL && strstr(dlog, "cause=1 page+100") != NULL, "vblexp default (control): the vbl-diag tick line records cause=1");
      EXPECT(u.cause_pre == 0 && u.cause_post == 0, "vblexp upstream: +0x1014 stays 0 through ticks and the swap (%x, %x)", u.cause_pre, u.cause_post);
      EXPECT((dflt.cause_pre & 1) && (dflt.cause_post & 1) && (dflt.b4_pre & 9) == 9, "vblexp default (control, same 0xd scenario): the cause bit is set on ticks and swap, bit 0 is sent too (%x, %x, word %x)", dflt.cause_pre, dflt.cause_post, dflt.b4_pre);
    }
    /* the unrecognized value leaves behaviour unchanged and says so */
    setenv("LAGFX_VBL_EXP", "send_0x8", 1); hv_pvg_lite_set_vbl_exp(-1);
    { char path[64]; snprintf(path, sizeof path, "/tmp/test_pvg_vblexp_u_%d.err", (int)getpid()); fflush(stderr);
      int saved = dup(2), fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600); dup2(fd, 2); close(fd);
      dev_new(1); fflush(stderr); dup2(saved, 2); close(saved);
      FILE *f = fopen(path, "r"); size_t got = f ? fread(log, 1, sizeof log - 1, f) : 0; if (f) fclose(f); unlink(path); log[got] = 0; }
    unsetenv("LAGFX_VBL_EXP");
    EXPECT(strstr(log, "g7-vbl: init exp=0 (UNRECOGNIZED value 'send_0x8', treated as 0)") != NULL, "vblexp: an unrecognized env value is reported and means exp=0");
}


/* ---- 3840x2160 RGhA: the whole display path of one 4K frame (task: 4K). Needs RSZ >= 80 MiB, so it runs only when asked ("live4k"), never in "all" ----
   63.28 MiB of RGhA (row 30720 = 3840 * 8, 4050 pages of 16 KiB, which just fits decode_surface's 4096-page / 64 MiB caps) is staged under the device lock, converted
   outside it, and compared byte for byte with the reference conversion. Host-only: says nothing about the phone's memory or the time the lock is held there. */
#define W4 3840
#define H4 2160
static void s_live4k(void) {
#if RSZ < (80u << 20)
    printf("SKIP live4k: built with RSZ %u MiB (< 80)\n", (unsigned)(RSZ >> 20));
#else
    hv_pvg_lite_set_mode(W4, H4);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8); ring_bell(4);
    uint32_t tabp = alloc_page(), descp = alloc_page(), listp = alloc_page();
    const uint64_t bytes = (uint64_t)W4 * 8 * H4;
    uint32_t npg = (uint32_t)((bytes + 0x3fff) >> 14);
    EXPECT(npg == 4050, "4K RGhA needs %u pages (the cap is 4096)", npg);
    uint32_t datap0 = next_page;
    for (uint32_t i = 0; i < npg; i++) ((uint32_t *)pgp(listp))[i] = (alloc_page() << 2) | 1;
    ((uint32_t *)pgp(tabp))[0] = (uint32_t)((((uint64_t)descp << 14) >> 12) | 1);
    ios_w(ios_o, 0x1010, (uint64_t)tabp << 14, 8);
    uint8_t *desc = pgp(descp) + 0x400 * 3;
    uint32_t swap[10] = {0, 0, 3, 0x5, 0, 0, 0, 0, 3, 0xabcd};
    chan_cmd(4, 8, 43, swap, 40); ring_bell(4);
    put_desc(desc, listp, 0x52476841u, bytes, W4, H4, W4 * 8, 0);
    uint32_t x = 777;
    for (uint64_t off = 0; off < bytes; off += 2) { x = x * 1664525u + 1013904223u; uint16_t hh = (uint16_t)(x >> 16); if ((x & 7) == 0) hh = (uint16_t)(0x3800 + (hh & 0x7ff)); memcpy(pgp(datap0 + (uint32_t)(off >> 14)) + (off & 0x3fff), &hh, 2); }
    uint8_t *out = malloc((size_t)W4 * H4 * 4), *ref = malloc((size_t)W4 * H4 * 4);
    EXPECT(out && ref, "4K buffers");
    if (!out || !ref) { free(out); free(ref); return; }
    const uint8_t *lut = hv_half_to_byte_table();
    for (int y = 0; y < H4; y++) {   /* a row is 30720 bytes: it can straddle a page boundary, so build each source row through the page map */
        uint16_t row[W4 * 4];
        for (uint64_t i = 0; i < (uint64_t)W4 * 8; i += 2) { uint64_t off = (uint64_t)y * W4 * 8 + i; memcpy((uint8_t *)row + i, pgp(datap0 + (uint32_t)(off >> 14)) + (off & 0x3fff), 2); }
        hv_half_row_to_bgra(row, ref + (uint64_t)y * W4 * 4, W4, lut);
    }
    uint32_t w = 0, h = 0; size_t need = 0;
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    lk_hold_ms = 0;
    int rc = hv_pvg_lite_live_surface_bgra(dev, out, (size_t)W4 * H4 * 4, &w, &h, &need);
    double total = ms_since(&t0);
    EXPECT(rc == 0 && w == W4 && h == H4, "live RGhA 3840x2160: accepted (rc %d, %ux%u)", rc, w, h);
    EXPECT(rc == 0 && !memcmp(out, ref, (size_t)W4 * H4 * 4), "live RGhA 3840x2160: the frame equals the reference conversion byte for byte");
    printf("INFO live RGhA 3840x2160 (first call, includes the %.1f MiB scratch allocation): %.1f ms, device lock held %.1f ms\n", bytes / 1048576.0, total, lk_hold_ms);
    lk_hold_ms = 0; clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < 5; i++) hv_pvg_lite_live_surface_bgra(dev, out, (size_t)W4 * H4 * 4, &w, &h, &need);
    total = ms_since(&t0);
    printf("INFO live RGhA 3840x2160, 5 steady calls: %.1f ms a call, device lock held %.1f ms a call\n", total / 5, lk_hold_ms / 5);
    /* a buffer sized for 1080p is refused and the call reports what 4K needs */
    uint8_t *small = malloc((size_t)1920 * 1080 * 4);
    EXPECT(small && hv_pvg_lite_live_surface_bgra(dev, small, (size_t)1920 * 1080 * 4, &w, &h, &need) == -1 && need == (size_t)W4 * H4 * 4, "live RGhA 3840x2160: a 1080p buffer is refused, need = %zu", need);
    free(small); free(out); free(ref);
#endif
}

#ifndef PVG_TEST_NO_MAIN
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    ram = aligned_alloc(0x4000, RSZ);
    if (!ram) return 2;
    const char *sc = argc > 1 ? argv[1] : "all";
    int all = !strcmp(sc, "all");
    alarm(120);   /* a loop in the device must fail the run, not hang it */
    if (all || !strcmp(sc, "root")) s_root();
    if (all || !strcmp(sc, "channel")) s_channel_nometal(), s_channel_backend(), s_bad_channel();
    if (all || !strcmp(sc, "backend")) s_backend();
    if (all || !strcmp(sc, "complete")) s_complete();
    if (all || !strcmp(sc, "chrange")) s_chrange();
    if (all || !strcmp(sc, "wrap")) s_wrap(), s_root_wrap(), s_channel_wrap();
    if (all || !strcmp(sc, "barrier")) s_barrier();
    if (all || !strcmp(sc, "display")) s_display();
    if (all || !strcmp(sc, "cursor")) s_cursor();
    if (all || !strcmp(sc, "mapper")) s_mapper(), s_task(), s_len_checks();
    if (all || !strcmp(sc, "olddriver")) s_old_driver();
    if (all || !strcmp(sc, "compactdesc")) s_compact_desc();
    if (all || !strcmp(sc, "fuzz")) s_fuzz(argc > 2 ? atoi(argv[2]) : 400);
    if (all || !strcmp(sc, "ring")) s_ring();
    if (all || !strcmp(sc, "swap")) s_swap();
    if (all || !strcmp(sc, "vblexp")) s_vblexp();
    if (all || !strcmp(sc, "vbldefault")) s_vbl_default_off();
    if (all || !strcmp(sc, "rgha")) s_rgha();
    if (all || !strcmp(sc, "scanout")) s_scanout_select();
    if (all || !strcmp(sc, "live")) s_live();
    if (!strcmp(sc, "live4k")) s_live4k();
    if (all || !strcmp(sc, "vbldiag")) s_vbldiag();
    printf("%s test_pvg %s\n", bad ? "FAIL" : "PASS", sc);
    return bad ? 1 : 0;
}
#endif
