/* Host INTEGRATION test, REAL production path: devices/pvg_lite.c with -DHV_WITH_LAGFX whose gfx window belongs to the REAL libapplegfx-vulkan (p->lagfx set by hv_pvg_lite_create with HV_PVG_LAGFX=1,
   the production glue devices/pvg_lagfx.c, the library's own device on Mesa lavapipe). Question answered: does the display cause register +0x1014, read through the LIBRARY's real MMIO read
   (hv_pvg_lagfx_read), carry bit 1 on the 60 Hz tick and on a swap by default, and stay 0 under LAGFX_VBL_EXP=upstream (hv_pvg_lite_set_vbl_exp(5)), while page +0x100 still gets bit 3 and the GIC is pended?
   REAL: pvg_lite.c, pvg_lagfx.c (both #included below so p->lagfx / p->swaps are visible), the library's ARM64 ring decoder, its display_command forwarding (ring op 0x01 set-page and op 0x08 swap are
   pushed through the guest ring and the doorbell 0x1020 as a guest would), lagfx_device_signal_display / the 0x1014 read-and-clear in the library, the tick (hv_pvg_lite_poll).
   SYNTHETIC: the guest (flat RAM, hand-built ring / shared page, this file), the machine (hv_phys_ptr, MMIO table, dev_mu = a recursive mutex), the GIC (a pend counter), the Metal side (never reached: the
   library owns the window), the tick pacing (the test sleeps 20 ms between polls). One child process per mode (the device keeps process-wide statics). Says NOTHING about the phone or a real guest.
   Usage: test_pvg_lagfx_vbl [mode-substring]   exit 0 pass, 1 fail, 77 no Vulkan device (SKIPPED) */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../core/machine.h"
#include "../host/vm.h"
#define HV_LOCKSTAT_DEFINE
#include "../core/hv_lockstat.h"
#include "../devices/gicv3.h"
#include "../devices/pvg_lite.h"
#include "../devices/pvg_vbldiag.h"
#include "../devices/pvg_half.h"

#define HV_WITH_LAGFX 1
#include "protocol/state.h"
#include "device.h"
#include "vulkan/instance.h"

#define RB 0x70000000ull
#define RSZ (4u << 20)
#define PG 0x4000u
static uint8_t *ram;
static HvMachine M;
static int pends;
void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t len) {
    (void)m;
    if (pa < RB || len > RSZ || pa - RB > RSZ - len) return NULL;
    return ram + (pa - RB);
}
void hv_dma_written(HvMachine *m, uint64_t pa, uint64_t len) { (void)m, (void)pa, (void)len; }
void hv_vm_set_scanout_filter(HvScanoutFilter f) { (void)f; }
void hv_vm_set_gpu_lost_probe(int (*p)(void)) { (void)p; }
void hv_machine_wake(HvMachine *m) { (void)m; }
void hv_machine_mmio_set_self_locked(HvMachine *m, uint64_t pa) { (void)m, (void)pa; }
static uint64_t (*gfx_r)(void *, uint64_t, unsigned);
static void (*gfx_w)(void *, uint64_t, uint64_t, unsigned);
static void *gfx_o;
int hv_machine_add_mmio(HvMachine *m, uint64_t pa, uint64_t size, void *opaque, uint64_t (*r)(void *, uint64_t, unsigned), void (*w)(void *, uint64_t, uint64_t, unsigned), const char *name) {
    (void)m, (void)pa, (void)size;
    if (!strcmp(name, "gfx")) gfx_r = r, gfx_w = w, gfx_o = opaque;
    return 0;
}
static int watch_set = -1;
void hv_gicv3_watch(HvGic *g, int intid) { (void)g; watch_set = intid; }
int hv_gicv3_watch_get(HvGic *g, HvGicWatch *w, HvGicWatchState *st) { (void)g, (void)w, (void)st; return 0; }
void hv_gicv3_pend(HvGic *g, int intid) { (void)g, (void)intid; __atomic_fetch_add(&pends, 1, __ATOMIC_RELAXED); }

static pthread_mutex_t dev_mu;
void hv_dev_lock_cls(HvMachine *m, int cls) { (void)m, (void)cls; pthread_mutex_lock(&dev_mu); }
void hv_dev_lock(HvMachine *m) { hv_dev_lock_cls(m, 0); }
void hv_dev_unlock(HvMachine *m) { (void)m; pthread_mutex_unlock(&dev_mu); }

/* the Metal side is never reached (the library owns the window); the symbols only have to exist */
static int dummy;
HvPvgMetal *hv_pvg_metal_create(HvPvgLite *l) { (void)l; return (HvPvgMetal *)&dummy; }
void hv_pvg_metal_submit(HvPvgMetal *m, HvPvgLite *l, uint32_t ch, uint32_t *cmd, uint32_t len) { (void)m, (void)l, (void)ch, (void)len; free(cmd); }
int hv_pvg_metal_snapshot(HvPvgMetal *m, uint8_t *b, uint32_t w, uint32_t h) { (void)m, (void)b, (void)w, (void)h; return 0; }
int hv_pvg_metal_frame(HvPvgMetal *m, const uint8_t **px, uint32_t *w, uint32_t *h) { (void)m, (void)px, (void)w, (void)h; return 0; }
void hv_pvg_metal_unmap(HvPvgMetal *m, uint32_t id) { (void)m, (void)id; }
void hv_pvg_metal_cursor_moved(HvPvgMetal *m) { (void)m; }
void hv_pvg_metal_set_layer(HvPvgMetal *m, void *l) { (void)m, (void)l; }
uint64_t hv_pvg_metal_gpu_frames(HvPvgMetal *m) { (void)m; return 0; }

#include "../devices/pvg_lagfx.c"   /* the production glue (real) */
#include "../devices/pvg_lite.c"    /* the production device, built with HV_WITH_LAGFX (real) */

static int bad;
#define CHECK(c, ...) do { int ok_ = !!(c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)

/* ---- the guest ---- */
#define BP ((uint32_t)(RB >> 14))
#define PFN(l) (BP + (uint32_t)(l))
#define L_SHARED 1u
#define L_TABLE 2u
#define L_DISPLAY 3u
#define L_STAMP 9u
#define L_RING0 12u
#define NRING 2u
#define CHAN 1u
static uint8_t *lp(uint32_t l) { return ram + (uint64_t)l * PG; }
static uint32_t g_wp, g_n;
static void ring_push(uint16_t op, const uint32_t *words, uint32_t nwords, uint32_t stamp) {
    uint32_t len = 12u + nwords * 4u; uint8_t cmd[128]; memset(cmd, 0, sizeof cmd);
    memcpy(cmd, &op, 2); memcpy(cmd + 4, &len, 4); memcpy(cmd + 8, &stamp, 4); memcpy(cmd + 12, words, nwords * 4u);
    uint32_t off = g_wp, done = 0;
    while (done < len) { uint32_t pg = off >> 14, in = off & 0x3fff, c = PG - in < len - done ? PG - in : len - done; memcpy(lp(L_RING0 + pg) + in, cmd + done, c); off += c; done += c; }
    g_wp += len;
    __atomic_store_n((uint32_t *)(lp(L_SHARED) + 0x400), g_wp, __ATOMIC_RELEASE);
}
static uint32_t cell(void) { return __atomic_load_n((uint32_t *)(lp(L_STAMP)) + CHAN, __ATOMIC_ACQUIRE); }
static void gw(uint64_t off, uint64_t v) { hv_dev_lock_cls(&M, 0); gfx_w(gfx_o, off, v, 4); hv_dev_unlock(&M); }   /* the machine's MMIO write: pvg_lite's gfx_write_lagfx -> the library */
static int wait_stamp(uint32_t want) { for (int k = 0; k < 3000 && cell() != want; k++) usleep(1000); return cell() == want; }
static HvPvgLite *dev;
/* the library's REAL MMIO read of the gfx window (what the guest's ISR read of +0x1014 reaches inside libapplegfx-vulkan), with dev_mu held as the machine does */
static uint32_t libr(uint64_t off) { hv_dev_lock_cls(&M, 0); uint32_t v = (uint32_t)hv_pvg_lagfx_read(dev->lagfx, off); hv_dev_unlock(&M); return v; }
static void tick(void) { usleep(20000); hv_dev_lock_cls(&M, 0); hv_pvg_lite_poll(dev); hv_dev_unlock(&M); }   /* the production tick call, paced > 16.7 ms */

/* One mode in the current process; returns the number of failed checks. mode < 0: LAGFX_VBL_EXP unset (default); else hv_pvg_lite_set_vbl_exp(mode). */
static int scenario(int mode, const char *logpath) {
    int upstream = mode == 5;
    setenv("HV_PVG_LAGFX", "1", 1); setenv("LAGFX_ARM64_EXEC", "1", 1); unsetenv("LAGFX_VBL_EXP"); unsetenv("HV_PVG_NO_METAL");
    hv_pvg_lite_set_display_events(1);
    hv_pvg_lite_set_vbl_exp(mode);
    hv_pvg_lite_set_mode(1920, 1080);
    memset(ram, 0, RSZ);
    M.ncpus = 1;
    dev = hv_pvg_lite_create(&M, (HvGic *)&dummy, 0x30200000ull, 0x30210000ull, 7, 8);
    if (!dev->lagfx || !gfx_r || gfx_r != gfx_read_lagfx || gfx_w != gfx_write_lagfx) { printf("FAIL the device did not take the library path (p->lagfx=%p): refusing to test anything else\n", (void *)dev->lagfx); return 1; }
    lagfx_device_t *dv = dev->lagfx->dev;
    if (!dv->vk || !dv->vk->initialized) { printf("SKIPPED test_pvg_lagfx_vbl: the library has no Vulkan device on this host: NOT RUN\n"); return -77; }
    printf("INFO mode=%s device=%s (real library, p->lagfx set)\n", mode < 0 ? "default (LAGFX_VBL_EXP unset)" : "upstream", dv->vk->phys_props.deviceName);
    /* guest rings (as tests/test_lagfx_real.c): one channel, ring descriptor in the shared page at +0x400 */
    uint8_t *d = lp(L_SHARED) + 0x400;
    memcpy(d + 0x0c, &(uint32_t){1}, 4); uint32_t t = PFN(L_TABLE); memcpy(d + 0x10, &t, 4);
    for (uint32_t i = 0; i < NRING; i++) { uint32_t v = PFN(L_RING0 + i); memcpy(lp(L_TABLE) + 4u * i, &v, 4); }
    gw(0x101c, PFN(L_SHARED)); gw(0x1030, PFN(L_STAMP));
    /* ring op 0x01: Display set-page (words {x, display page PFN}) through the library's decoder and display_command forwarding into pvg_lite */
    { uint32_t w[2] = { 0, PFN(L_DISPLAY) }; ring_push(1, w, 2, ++g_n); gw(0x1020, CHAN); }
    CHECK(wait_stamp(g_n), "set-page: the library completed the stamp (cell %u want %u)", cell(), g_n);
    uint8_t *pg = hv_pvg_lite_display_page(dev);
    CHECK(pg == lp(L_DISPLAY), "set-page reached pvg_lite through the library (display page %s)", pg ? "announced" : "NOT announced");
    if (pg != lp(L_DISPLAY)) return bad;
#define P32(o) (*(volatile uint32_t *)(pg + (o)))
    CHECK(libr(0x1014) == 0, "before anything: +0x1014 reads 0 through the library");
    P32(0x104) = 0xc; P32(0x100) = 0;   /* the guest arms enable 0xc */
    uint32_t or_ticks = 0; int nz_ticks = 0, p0 = pends;
    for (int i = 0; i < 4; i++) { tick(); uint32_t c = libr(0x1014); or_ticks |= c; nz_ticks += c != 0; }
    uint32_t w_pre = P32(0x100); int pend_pre = pends - p0;
    CHECK((w_pre & 8) && pend_pre >= 3, "ticks: page+0x100 got bit 3 (word %x) and the GIC pend count rose by %d", w_pre, pend_pre);
    if (upstream) CHECK(or_ticks == 0 && nz_ticks == 0, "upstream: +0x1014 read 0 after each of 4 ticks (OR %x)", or_ticks);
    else CHECK(or_ticks == 1 && nz_ticks == 4, "default: +0x1014 cause bit 1 observed after each of 4 ticks (OR %x, nonzero %d/4)", or_ticks, nz_ticks);
    P32(0x100) = 0;
    /* ring op 0x08: Display swap (10 words) through the same path */
    { uint32_t w[10] = { 0, 0, 3, 0x5, 0, 0, 0, 0, 3, 0xabcd }; ring_push(8, w, 10, ++g_n); gw(0x1020, CHAN); }
    CHECK(wait_stamp(g_n), "swap: the library completed the stamp (cell %u want %u)", cell(), g_n);
    CHECK(dev->swaps == 1 && *(uint32_t *)(pg + 0xf98) == 1 && (P32(0x100) & 2), "swap: reached pvg_lite through the library (swaps %llu, page+0xf98 %u, page+0x100 %x)", (unsigned long long)dev->swaps, *(uint32_t *)(pg + 0xf98), P32(0x100));
    uint32_t c_swap = libr(0x1014);
    if (upstream) CHECK(c_swap == 0, "upstream: +0x1014 reads 0 after the swap (%x)", c_swap);
    else CHECK(c_swap == 1, "default: +0x1014 cause bit 1 observed after the swap (%x)", c_swap);
    P32(0x100) = 0; p0 = pends;
    uint32_t or_post = 0;
    for (int i = 0; i < 4; i++) { tick(); or_post |= libr(0x1014); }
    CHECK((P32(0x100) & 8) && pends - p0 >= 3, "ticks after the swap: page+0x100 bit 3 (word %x), GIC pends +%d", P32(0x100), pends - p0);
    if (upstream) CHECK(or_post == 0, "upstream: +0x1014 stays 0 over the ticks after the swap (OR %x)", or_post);
    else CHECK(or_post == 1, "default: +0x1014 cause bit 1 observed on the ticks after the swap (OR %x)", or_post);
#undef P32
    fflush(stderr);
    FILE *f = fopen(logpath, "r"); static char log[1 << 18]; size_t got = f ? fread(log, 1, sizeof log - 1, f) : 0; if (f) fclose(f); log[got] = 0;
    int nt = 0, ok = 0; for (const char *s = log; (s = strstr(s, "vbl-diag tick #")); s++) { nt++; const char *e = strchr(s, '\n'); const char *c = strstr(s, " cause="); if (c && (!e || c < e) && c[7] == (upstream ? '0' : '1') && (c[8] == ' ' || c[8] == 0)) ok++; }
    CHECK(nt >= 1 && ok == nt, "vbl-diag tick lines say cause=%d (%d of %d lines)", upstream ? 0 : 1, ok, nt);
    CHECK(strstr(log, "gfx window -> libapplegfx-vulkan") != NULL, "log confirms the gfx window belongs to libapplegfx-vulkan");
    hv_pvg_lite_stop(dev);
    return bad;
}

int main(int argc, char **argv) {
    const char *only = argc > 1 ? argv[1] : NULL;
    ram = aligned_alloc(0x4000, RSZ);
    if (!ram) return 2;
    pthread_mutexattr_t ra; pthread_mutexattr_init(&ra); pthread_mutexattr_settype(&ra, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_init(&dev_mu, &ra);
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("test_pvg_lagfx_vbl: REAL libapplegfx-vulkan + devices/pvg_lite.c (HV_WITH_LAGFX) + devices/pvg_lagfx.c on the host Vulkan device; synthetic guest/machine/GIC; host harness only\n");
    static const struct { const char *name; int mode; } modes[] = { { "default", -1 }, { "upstream", 5 } };
    int rc = 0, skipped = 0;
    for (unsigned i = 0; i < 2; i++) {
        if (only && !strstr(modes[i].name, only)) continue;
        char path[64]; snprintf(path, sizeof path, "/tmp/test_pvg_lagfx_vbl_%d_%u.err", (int)getpid(), i);
        fflush(stdout);
        pid_t pid = fork();
        if (pid == 0) {
            int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600); dup2(fd, 2); close(fd);
            int r = scenario(modes[i].mode, path);
            fflush(stdout); _exit(r == -77 ? 77 : r ? 1 : 0);
        }
        int st = 0; waitpid(pid, &st, 0);
        int code = WIFEXITED(st) ? WEXITSTATUS(st) : 100 + WTERMSIG(st);
        if (code == 77) skipped = 1; else if (code) { printf("FAIL mode %s: child exit %d (stderr: %s)\n", modes[i].name, code, path); rc = 1; } else unlink(path);
    }
    if (rc) return 1;
    if (skipped) return 77;
    printf("PASS test_pvg_lagfx_vbl\n");
    return 0;
}
