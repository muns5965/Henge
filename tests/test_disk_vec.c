/* One vectored host I/O per guest request (host/disk.c hv_disk_readv/writev, host/disk_cow.c hv_cow_readv/writev, devices/virtio_blk.c seg_io_v), against the earlier one-call-per-segment path.
   Linux, temporary files, no machine. Parts:
     A  randomized equivalence at the disk level (raw and copy-on-write, with a hidden offset), with EINTR and short-transfer injection through the HvDiskSys seam:
        per-segment hv_disk_write/read vs ONE hv_disk_writev/readv: the same results and byte-identical files (cow: byte-identical overlay incl. bitmap after a flush)
     B  the same through virtio-blk's handle() (devices/virtio_blk.c is compiled into this test with stubs for the guest-memory calls): status, bytes written to the guest, hv_dma_written
        per segment, disk contents
     C  copy-on-write ordering (data of a run is in the overlay file before ANY of its bits is visible), hard errors, a vector longer than one syscall can take, trace-observer fallback
     D  syscall count per request, old vs new ("measure" argument: only that part, for strace). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* virtio_blk.c compiled into this unit; the guest-memory and ring calls it makes are stubs here */
#include "../devices/virtio_blk.c"
#include "../host/disk_cow.h"

int hv_knob[HV_K_COUNT];
static int g_fail;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---- stubs for virtio_blk.c ---- */
#define RAM_SZ (1u << 20)
static uint8_t g_ram[RAM_SZ];
#define MAXLOG 4096
typedef struct { uint64_t pa, len; } DmaRec;
static DmaRec g_dma[MAXLOG];
static int g_ndma;
void hv_virtio_init(HvVirtio *v, HvMachine *m, int device_id, uint32_t class_code, int nq, uint64_t features) { (void)device_id; (void)class_code; (void)nq; (void)features; memset(v, 0, sizeof *v); v->m = m; }
int hv_pcie_attach(HvPcie *bus, HvPciDev *dev) { (void)bus; (void)dev; return 0; }
int hv_virtq_pop(HvVirtio *v, int q, HvVirtqElem *e) { (void)v; (void)q; (void)e; return 0; }
int hv_virtq_push(HvVirtio *v, int q, const HvVirtqElem *e, uint32_t written) { (void)v; (void)q; (void)e; (void)written; return 0; }
void hv_virtio_interrupt(HvVirtio *v) { (void)v; }
void hv_machine_wake(HvMachine *m) { (void)m; }
void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t len) { (void)m; return pa + len <= RAM_SZ && pa + len >= pa ? g_ram + pa : NULL; }
void hv_dma_written(HvMachine *m, uint64_t pa, uint64_t len) { (void)m; if (g_ndma < MAXLOG) { g_dma[g_ndma].pa = pa; g_dma[g_ndma].len = len; g_ndma++; } }
static uint32_t cp(const HvVirtqElem *e, int want_write, uint32_t off, void *buf, uint32_t len, int to_buf) {
    uint32_t done = 0;
    for (int s = 0; s < e->nseg && done < len; s++) {
        const HvVirtqSeg *g = &e->seg[s];
        if (g->write != want_write) continue;
        if (off >= g->len) { off -= g->len; continue; }
        uint32_t n = g->len - off; if (n > len - done) n = len - done;
        if (to_buf) memcpy((uint8_t *)buf + done, g_ram + g->addr + off, n); else memcpy(g_ram + g->addr + off, (const uint8_t *)buf + done, n);
        done += n; off = 0;
    }
    return done;
}
uint32_t hv_virtq_read(HvVirtio *v, const HvVirtqElem *e, uint32_t off, void *buf, uint32_t len) { (void)v; return cp(e, 0, off, buf, len, 1); }
uint32_t hv_virtq_write(HvVirtio *v, const HvVirtqElem *e, uint32_t off, const void *buf, uint32_t len) { (void)v; return cp(e, 1, off, (void *)buf, len, 0); }
uint32_t hv_virtq_writable(const HvVirtqElem *e) { uint32_t n = 0; for (int s = 0; s < e->nseg; s++) if (e->seg[s].write) n += e->seg[s].len; return n; }
uint32_t hv_virtq_peek_written(HvVirtio *v, const HvVirtqElem *e, uint32_t off, void *buf, uint32_t len) { (void)v; return cp(e, 1, off, buf, len, 1); }

/* ---- rng ---- */
static uint64_t g_rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { g_rs ^= g_rs << 13; g_rs ^= g_rs >> 7; g_rs ^= g_rs << 17; return (uint32_t)(g_rs >> 16); }
static uint32_t rr(uint32_t lo, uint32_t hi) { return lo + rnd() % (hi - lo + 1); }   /* inclusive */

/* ---- host-call injection through HvDiskSys ---- */
static int g_inj;                 /* 0 none; 1 EINTR + short transfers */
static int g_fail_next_write;     /* 1: the next pwrite/pwritev fails with EIO */
static unsigned long g_n_eintr, g_n_short;
static int cut_iov(const struct iovec *iov, int n, struct iovec *t) {   /* a random strict prefix of the bytes, cut inside a buffer when it falls there; 0 if only one byte */
    size_t tot = 0; for (int i = 0; i < n; i++) tot += iov[i].iov_len;
    if (tot < 2) return 0;
    size_t cut = rr(1, (uint32_t)tot - 1); int k = 0;
    for (int i = 0; i < n && cut; i++) { size_t l = iov[i].iov_len < cut ? iov[i].iov_len : cut; if (!l) continue; t[k].iov_base = iov[i].iov_base; t[k].iov_len = l; k++; cut -= l; }
    return k;
}
static ssize_t i_pwritev(int fd, const struct iovec *iov, int n, off_t off) {
    if (g_fail_next_write) { g_fail_next_write = 0; errno = EIO; return -1; }
    if (g_inj && rnd() % 5 == 0) { g_n_eintr++; errno = EINTR; return -1; }
    if (g_inj && rnd() % 3 == 0) { struct iovec t[64]; int k = cut_iov(iov, n, t); if (k) { g_n_short++; return pwritev(fd, t, k, off); } }
    return pwritev(fd, iov, n, off);
}
static ssize_t i_preadv(int fd, const struct iovec *iov, int n, off_t off) {
    if (g_inj && rnd() % 5 == 0) { g_n_eintr++; errno = EINTR; return -1; }
    if (g_inj && rnd() % 3 == 0) { struct iovec t[64]; int k = cut_iov(iov, n, t); if (k) { g_n_short++; return preadv(fd, t, k, off); } }
    return preadv(fd, iov, n, off);
}
static ssize_t i_pwrite(int fd, const void *b, size_t len, off_t off) {
    if (g_fail_next_write) { g_fail_next_write = 0; errno = EIO; return -1; }
    if (g_inj && rnd() % 5 == 0) { g_n_eintr++; errno = EINTR; return -1; }
    if (g_inj && len > 1 && rnd() % 3 == 0) { g_n_short++; return pwrite(fd, b, rr(1, (uint32_t)len - 1), off); }
    return pwrite(fd, b, len, off);
}
static ssize_t i_pread(int fd, void *b, size_t len, off_t off) {
    if (g_inj && rnd() % 5 == 0) { g_n_eintr++; errno = EINTR; return -1; }
    if (g_inj && len > 1 && rnd() % 3 == 0) { g_n_short++; return pread(fd, b, rr(1, (uint32_t)len - 1), off); }
    return pread(fd, b, len, off);
}
static void sys_inject(int on, int max_iov) {
    g_inj = on;
    HvDiskSys s = { i_pread, i_pwrite, i_preadv, i_pwritev, max_iov };
    hv_disk_set_sys(&s);
}

/* ---- files ---- */
#define BLK HV_COW_BLOCK
#define DSZ ((uint64_t)(5 * BLK + 12345))   /* the last block is short on purpose */
static uint8_t base_byte(uint64_t i) { return (uint8_t)(1 + (i * 131u + (i >> 8)) % 250u); }
static void make_base(const char *path, uint64_t hidden) {
    FILE *f = fopen(path, "wb");
    for (uint64_t i = 0; i < DSZ + hidden; i++) fputc(i < hidden ? 0xEE : base_byte(i - hidden), f);
    fclose(f);
}
static uint32_t file_hash(const char *path, uint64_t skip, uint64_t *len) {   /* skip: the cow header (4096 bytes) holds the base's own mtime, different for every base file made here */
    FILE *f = fopen(path, "rb"); if (!f) return 0; uint32_t h = 2166136261u; int ch; uint64_t n = 0;
    if (skip) fseek(f, (long)skip, SEEK_SET);
    while ((ch = fgetc(f)) != EOF) { h ^= (uint8_t)ch; h *= 16777619u; n++; }
    fclose(f); if (len) *len = n; return h;
}
typedef struct { HvDisk d; char file[300]; char base[300]; } Disk;
static char g_dir[100];
static int open_disk(Disk *x, const char *tag, int cow, uint64_t hidden) {
    snprintf(x->base, sizeof x->base, "%s/base-%s-%d.img", g_dir, tag, cow);
    make_base(x->base, hidden);
    if (!cow) { snprintf(x->file, sizeof x->file, "%s", x->base); return hv_disk_open(&x->d, x->base, hidden, 0); }
    snprintf(x->file, sizeof x->file, "%s/ov-%s.cow", g_dir, tag);
    if (hv_cow_create(x->base, x->file, hidden, 1) != 0) return -1;
    return hv_disk_open_cow(&x->d, x->base, x->file, hidden);
}
static void close_disk(Disk *x) { hv_disk_close(&x->d); }
static int same_state(Disk *a, Disk *b) {
    static uint8_t ba[DSZ], bb[DSZ];
    if (hv_disk_read(&a->d, 0, ba, DSZ) || hv_disk_read(&b->d, 0, bb, DSZ) || memcmp(ba, bb, DSZ)) return 0;
    if (hv_disk_flush(&a->d) || hv_disk_flush(&b->d)) return 0;
    uint64_t la, lb;
    uint32_t ha = file_hash(a->file, a->d.cow ? 4096 : 0, &la), hb = file_hash(b->file, b->d.cow ? 4096 : 0, &lb);   /* raw: the image; cow: the overlay file with its bitmap */
    return ha == hb && la == lb;
}

/* a random request: nseg buffers of odd and aligned sizes (some empty), total within the disk */
typedef struct { int nseg; uint32_t len[8]; uint64_t off; } Req;
static Req gen_req(void) {
    Req r; r.nseg = (int)rr(1, 8);
    static const uint32_t pick[] = { 512, 1024, 4096, 16384, 16384, 16384, 8192, 65536 };
    uint64_t tot = 0;
    for (int i = 0; i < r.nseg; i++) {
        uint32_t k = rnd() % 10, l;
        l = k < 3 ? pick[rnd() % 8] : k < 5 ? 512 * rr(1, 100) : k < 8 ? rr(1, 40000) : (k == 8 ? rr(1, 9) : (rnd() % 12 == 0 ? 0 : 16384));
        r.len[i] = l; tot += l;
    }
    if (tot > DSZ) { r.len[0] = 1; r.nseg = 1; tot = 1; }
    r.off = rnd() % 2 ? (rnd() % ((DSZ - tot) / 512 + 1)) * 512 : rnd() % (DSZ - tot + 1);
    if (r.off + tot > DSZ) r.off = DSZ - tot;
    return r;
}

/* ---- A: disk level ---- */
static void part_a(int cow, uint64_t hidden, int inject, int max_iov, int rounds) {
    Disk o, n;   /* o: per-segment (the old shape), n: one vector */
    if (open_disk(&o, "o", cow, hidden) || open_disk(&n, "n", cow, hidden)) { CHECK(0, "A open"); return; }
    sys_inject(inject, max_iov);
    static uint8_t buf1[1 << 20], buf2[1 << 20];
    int bad = 0;
    unsigned long e0 = g_n_eintr, s0 = g_n_short;
    for (int it = 0; it < rounds && !bad; it++) {
        Req r = gen_req();
        uint64_t tot = 0; for (int i = 0; i < r.nseg; i++) tot += r.len[i];
        int is_write = rnd() % 2;
        struct iovec iov[8]; uint64_t p = 0;
        if (is_write) {
            for (uint64_t i = 0; i < tot; i++) buf1[i] = (uint8_t)rnd();
            uint64_t off = r.off; int ro = 0; p = 0;
            for (int i = 0; i < r.nseg; i++) { if (r.len[i] && hv_disk_write(&o.d, off, buf1 + p, r.len[i])) ro = -1; off += r.len[i]; p += r.len[i]; }
            p = 0;
            for (int i = 0; i < r.nseg; i++) { iov[i].iov_base = buf1 + p; iov[i].iov_len = r.len[i]; p += r.len[i]; }
            if (ro != hv_disk_writev(&n.d, r.off, iov, r.nseg)) bad = 1;
        } else {
            memset(buf1, 0xA5, tot); memset(buf2, 0xA5, tot);
            uint64_t off = r.off; int ro = 0; p = 0;
            for (int i = 0; i < r.nseg; i++) { if (r.len[i] && hv_disk_read(&o.d, off, buf1 + p, r.len[i])) ro = -1; off += r.len[i]; p += r.len[i]; }
            p = 0;
            for (int i = 0; i < r.nseg; i++) { iov[i].iov_base = buf2 + p; iov[i].iov_len = r.len[i]; p += r.len[i]; }
            int rn = hv_disk_readv(&n.d, r.off, iov, r.nseg);
            if (ro != rn || memcmp(buf1, buf2, tot)) bad = 1;
        }
        if (it % 97 == 96 && !bad && !same_state(&o, &n)) bad = 2;
    }
    if (!bad && !same_state(&o, &n)) bad = 3;
    CHECK(!bad, "A %s hidden=%llu inject=%d max_iov=%d: %d random requests, results and %s byte-identical (EINTR injected %lu, short transfers %lu)%s", cow ? "cow" : "raw", (unsigned long long)hidden, inject, max_iov, rounds,
          cow ? "overlay file + bitmap" : "image", g_n_eintr - e0, g_n_short - s0, bad ? " [DIVERGED]" : "");
    close_disk(&o); close_disk(&n);
    sys_inject(0, 0); hv_disk_set_sys(NULL);
}

/* ---- B: through virtio-blk handle() ---- */
static HvVirtioBlk g_b;
static uint64_t build_elem(HvVirtqElem *e, int type, uint64_t sector, const Req *r) {
    /* header (readable) | data segments | status (writable); data buffers spread in guest memory, not contiguous. Returns the end of the used guest memory. */
    memset(e, 0, sizeof *e);
    uint32_t h[4] = { (uint32_t)type, 0, (uint32_t)sector, (uint32_t)(sector >> 32) };
    memcpy(g_ram + 0x1000, h, 16);
    e->seg[0] = (HvVirtqSeg){ 0x1000, 16, 0 };
    e->nseg = 1;
    uint64_t pa = 0x10000;
    for (int i = 0; i < r->nseg; i++) {
        if (!r->len[i]) continue;
        e->seg[e->nseg++] = (HvVirtqSeg){ pa, r->len[i], type == T_IN };
        pa += r->len[i] + (rnd() % 3) * 4096;
    }
    e->seg[e->nseg++] = (HvVirtqSeg){ 0x2000, 1, 1 };
    return pa;
}
static void part_b(int cow, int inject, int rounds) {
    Disk o, n;
    if (open_disk(&o, "bo", cow, 16384) || open_disk(&n, "bn", cow, 16384)) { CHECK(0, "B open"); return; }
    sys_inject(inject, 0);
    int bad = 0, done = 0;
    static uint8_t ram_o[RAM_SZ], snap[RAM_SZ];
    for (int it = 0; it < rounds && !bad; it++) {
        Req r = gen_req();
        int type = rnd() % 2 ? T_OUT : T_IN;
        HvVirtqElem e; uint64_t end = build_elem(&e, type, r.off / 512, &r);
        if (end > RAM_SZ - 4096) continue;
        uint64_t tot = 0; for (int i = 1; i < e.nseg - 1; i++) tot += e.seg[i].len;
        if ((r.off / 512) * 512 + tot > DSZ) continue;
        for (int i = 1; i < e.nseg - 1; i++) for (uint32_t k = 0; k < e.seg[i].len; k++) g_ram[e.seg[i].addr + k] = (uint8_t)rnd();
        memcpy(snap, g_ram, end + 4096);
        uint32_t w_o = 0, w_n = 0;
        HvVirtioBlk bo = g_b, bn = g_b;
        bo.disk = &o.d; bo.vectored = 0; bn.disk = &n.d; bn.vectored = 1;
        g_ndma = 0; int rc_o = handle(&bo, &e, &w_o);
        int nd_o = g_ndma; static DmaRec dlog[MAXLOG]; memcpy(dlog, g_dma, sizeof(dlog[0]) * (size_t)nd_o);
        memcpy(ram_o, g_ram, end + 4096);
        memcpy(g_ram, snap, end + 4096);
        g_ndma = 0; int rc_n = handle(&bn, &e, &w_n);
        if (rc_o != rc_n || w_o != w_n || memcmp(ram_o, g_ram, end + 4096)) bad = 1;
        if (!bad && rc_o == 0 && rc_n == 0) {   /* HvBlkPerf (the perf files' disk counters): one request, the data segments, the bytes the guest asked for; the same on both paths */
            uint64_t sg = (uint64_t)(e.nseg - 2), rb = type == T_IN ? tot : 0, wb = type == T_OUT ? tot : 0; HvBlkPerf po, pn; hv_virtio_blk_perf(&bo, &po); hv_virtio_blk_perf(&bn, &pn);
            if (po.guest_requests != 1 || pn.guest_requests != 1 || po.guest_segments != sg || pn.guest_segments != sg || po.guest_read_bytes != rb || pn.guest_read_bytes != rb || po.guest_write_bytes != wb || pn.guest_write_bytes != wb || po.io_ns == 0 || pn.io_ns == 0) bad = 5;
        }
        if (g_ndma != nd_o) bad = 2;
        else for (int i = 0; i < nd_o; i++) if (dlog[i].pa != g_dma[i].pa || dlog[i].len != g_dma[i].len) { bad = 2; break; }
        if (it % 97 == 96 && !bad && !same_state(&o, &n)) bad = 3;
        done++;
    }
    if (!bad && !same_state(&o, &n)) bad = 4;
    CHECK(!bad && done > rounds / 2, "B virtio-blk %s inject=%d: %d random T_IN/T_OUT requests: status byte, bytes written to the guest, per-segment hv_dma_written and the disk match the per-segment path%s", cow ? "cow" : "raw", inject, done, bad ? " [DIVERGED]" : "");
    close_disk(&o); close_disk(&n); sys_inject(0, 0); hv_disk_set_sys(NULL);
}

/* ---- C ---- */
static Disk *g_hook_disk;
static int g_hook_armed, g_hook_ok, g_hook_called;
static uint8_t g_hook_before[DSZ];
static ssize_t hook_pwritev(int fd, const struct iovec *iov, int n, off_t off) {
    if (g_hook_armed) {   /* the overlay data write of the run (blocks 1 and 2) is about to happen: readers must still see the OLD content there (no bit visible yet) */
        static uint8_t now[DSZ];
        g_hook_armed = 0; g_hook_called++;
        hv_disk_read(&g_hook_disk->d, 0, now, DSZ);
        g_hook_ok = !memcmp(now + BLK, g_hook_before + BLK, 2 * BLK);
    }
    return pwritev(fd, iov, n, off);
}
static int g_nt; static uint64_t g_offs[8], g_lens[8];
static void trace_fn(void *c, int op, uint64_t off, const void *b, uint64_t len, int rc) { (void)c; (void)b; (void)rc; if (op == HV_DISK_TRACE_WRITE && g_nt < 8) { g_offs[g_nt] = off; g_lens[g_nt] = len; g_nt++; } }
static void part_c(void) {
    Disk c;
    if (open_disk(&c, "c", 1, 0)) { CHECK(0, "C open"); return; }
    /* ordering: [30000, +196544): head partial (RMW, block 0), blocks 1 and 2 whole (one run), partial tail (RMW, block 3) */
    static uint8_t src[4 * BLK];
    for (size_t i = 0; i < sizeof src; i++) src[i] = (uint8_t)rnd();
    struct iovec iov[8]; uint32_t ls[8] = { 5, 40000, 1, 65536, 70001, 20000, 1000, 1 }; uint64_t tot = 0;
    for (int i = 0; i < 8; i++) { iov[i].iov_base = src + tot; iov[i].iov_len = ls[i]; tot += ls[i]; }
    HvDiskSys hs = { NULL, NULL, NULL, hook_pwritev, 0 };
    hv_disk_set_sys(&hs);
    g_hook_disk = &c; g_hook_armed = 1; g_hook_ok = 0; g_hook_called = 0;
    hv_disk_read(&c.d, 0, g_hook_before, DSZ);
    CHECK(hv_disk_writev(&c.d, 30000, iov, 8) == 0, "C one writev over head partial + whole blocks + tail partial succeeds");
    CHECK(g_hook_called == 1 && g_hook_ok, "C cow order: while the data of a run is being written none of its bits is visible (readers still see the base)");
    static uint8_t got[DSZ], model[DSZ];
    for (uint64_t i = 0; i < DSZ; i++) model[i] = base_byte(i);
    memcpy(model + 30000, src, tot);
    hv_disk_read(&c.d, 0, got, DSZ);
    CHECK(!memcmp(got, model, DSZ), "C cow: content after the request is exactly base + request");
    HvCowInfo ci; hv_cow_info(c.d.cow, &ci);
    CHECK(ci.blocks_written == 4, "C cow: blocks 0..3 owned after the request (%llu)", (unsigned long long)ci.blocks_written);
    hv_disk_set_sys(NULL);
    CHECK(hv_disk_flush(&c.d) == 0, "C flush ok (data fsync, then bitmap, then fsync: unchanged code)");
    close_disk(&c);
    { HvDisk r; hv_disk_open_cow(&r, c.base, c.file, 0); hv_disk_read(&r, 0, got, DSZ);
      CHECK(!memcmp(got, model, DSZ), "C cow: after flush and reopen the request is there"); hv_disk_close(&r); }

    for (int cow = 0; cow < 2; cow++) {   /* hard errors */
        Disk e; open_disk(&e, "e", cow, 0);
        sys_inject(0, 0);
        uint8_t a[4096], b[4096]; memset(a, 1, 4096); memset(b, 2, 4096);
        struct iovec v[2] = { { a, 4096 }, { b, 4096 } };
        HvDiskStats s0, s1; hv_disk_stats(&e.d, &s0);
        g_fail_next_write = 1;
        CHECK(hv_disk_writev(&e.d, 8192, v, 2) == -1, "C %s: a host write error fails the whole request", cow ? "cow" : "raw");
        hv_disk_stats(&e.d, &s1);
        CHECK(s1.write_failed == s0.write_failed + 1 && s1.write_refused == s0.write_refused, "C %s: counted as failed, not refused", cow ? "cow" : "raw");
        CHECK(hv_disk_writev(&e.d, 8192, v, 2) == 0, "C %s: the next request works", cow ? "cow" : "raw");
        CHECK(hv_disk_writev(&e.d, DSZ - 100, v, 2) == -1, "C %s: a vector past the end is refused", cow ? "cow" : "raw");
        hv_disk_stats(&e.d, &s1);
        CHECK(s1.write_refused == s0.write_refused + 1, "C %s: refused counted once", cow ? "cow" : "raw");
        hv_disk_set_sys(NULL); close_disk(&e);
    }
    for (int cow = 0; cow < 2; cow++) {   /* a vector longer than one call takes: chunks of 3 buffers */
        Disk l, m; open_disk(&l, "l", cow, 0); open_disk(&m, "m", cow, 0);
        enum { NV = 200 }; static struct iovec v[NV]; static uint8_t data[NV * 300];
        int nonempty = 0;
        for (int i = 0; i < NV; i++) { v[i].iov_base = data + i * 300; v[i].iov_len = (size_t)(i % 7 == 0 ? 0 : 1 + (i * 37) % 299); nonempty += v[i].iov_len != 0; for (size_t k = 0; k < v[i].iov_len; k++) data[i * 300 + k] = (uint8_t)rnd(); }
        { uint8_t z = 9; hv_disk_write(&l.d, 0, &z, 1); hv_disk_write(&m.d, 0, &z, 1); }   /* block 0 owned: the vector is a plain run, not a read-modify-write */
        HvDiskSys hs3 = { NULL, NULL, NULL, NULL, 3 }; hv_disk_set_sys(&hs3);
        HvDiskStats s0, s1; hv_disk_stats(&l.d, &s0);
        int rc = hv_disk_writev(&l.d, 1000, v, NV);
        hv_disk_stats(&l.d, &s1);
        uint64_t calls = s1.write_syscalls - s0.write_syscalls, want = (uint64_t)(nonempty + 2) / 3;
        uint64_t off = 1000; for (int i = 0; i < NV; i++) if (v[i].iov_len) { hv_disk_write(&m.d, off, v[i].iov_base, v[i].iov_len); off += v[i].iov_len; }
        CHECK(rc == 0 && same_state(&l, &m), "C %s: a %d-buffer vector (%d non-empty) with chunks of 3 equals the per-buffer writes", cow ? "cow" : "raw", NV, nonempty);
        CHECK(calls == want, "C %s: %llu pwritev calls = ceil(%d/3) = %llu", cow ? "cow" : "raw", (unsigned long long)calls, nonempty, (unsigned long long)want);
        hv_disk_set_sys(NULL); close_disk(&l); close_disk(&m);
    }
    {   /* trace observer: one traced call per non-empty buffer, contiguous offsets, as before */
        Disk t; open_disk(&t, "t", 0, 0);
        g_nt = 0;
        hv_disk_set_trace(&t.d, trace_fn, NULL);
        uint8_t a[100] = {0}; struct iovec v[3] = { { a, 10 }, { a, 0 }, { a, 90 } };
        CHECK(hv_disk_writev(&t.d, 512, v, 3) == 0 && g_nt == 2 && g_offs[0] == 512 && g_lens[0] == 10 && g_offs[1] == 522 && g_lens[1] == 90, "C trace observer sees the same per-buffer calls as before");
        close_disk(&t);
    }
}

/* ---- D: syscall count per request ---- */
static void part_d(int cow, int vec, int reqs, uint64_t *sys_out, uint64_t *calls_out) {
    Disk x; open_disk(&x, "d", cow, 0);
    uint64_t g = g_rs; g_rs = 0x1234567;   /* the same request stream for old and new */
    static uint8_t buf[8 * 16384];
    for (size_t i = 0; i < sizeof buf; i++) buf[i] = (uint8_t)i;
    HvDiskStats s0; hv_disk_stats(&x.d, &s0);
    int wr = 0, rd = 0;
    for (int i = 0; i < reqs; i++) {
        uint32_t nseg = rnd() % 4 ? 8 : rr(1, 8);   /* Apple's driver mostly fills seg_max=8 */
        uint64_t tot = (uint64_t)nseg * 16384;
        uint64_t off = (uint64_t)(rnd() % ((DSZ - tot) / 512)) * 512;
        int w = rnd() % 4 != 0;
        struct iovec iov[8]; for (uint32_t k = 0; k < nseg; k++) { iov[k].iov_base = buf + k * 16384; iov[k].iov_len = 16384; }
        if (vec) { if (w) hv_disk_writev(&x.d, off, iov, (int)nseg); else hv_disk_readv(&x.d, off, iov, (int)nseg); }
        else for (uint32_t k = 0; k < nseg; k++) { if (w) hv_disk_write(&x.d, off + k * 16384ull, iov[k].iov_base, 16384); else hv_disk_read(&x.d, off + k * 16384ull, iov[k].iov_base, 16384); }
        w ? wr++ : rd++;
    }
    HvDiskStats s1; hv_disk_stats(&x.d, &s1);
    *sys_out = (s1.read_syscalls - s0.read_syscalls) + (s1.write_syscalls - s0.write_syscalls);
    *calls_out = (s1.write_calls - s0.write_calls) + (s1.read_calls - s0.read_calls);
    printf("MEASURED host number (x86_64 Linux test server, tmp files; NOT install-time data): %s %s: %d requests (%d writes, %d reads, mostly 8 x 16 KiB): hv_disk calls %llu, host syscalls %llu = %.2f per request\n",
           cow ? "cow" : "raw", vec ? "vectored" : "per-segment", reqs, wr, rd, (unsigned long long)*calls_out, (unsigned long long)*sys_out, (double)*sys_out / reqs);
    close_disk(&x); g_rs = g;
}

int main(int argc, char **argv) {
    snprintf(g_dir, sizeof g_dir, "/tmp/hvvec-XXXXXX");
    if (!mkdtemp(g_dir)) return 2;
    int measure_only = argc > 1 && !strcmp(argv[1], "measure");
    if (!measure_only) {
        for (int cow = 0; cow < 2; cow++) {
            part_a(cow, 0, 0, 0, 3000);
            part_a(cow, 16384, 0, 0, 3000);
            part_a(cow, 16384, 1, 0, 3000);
            part_a(cow, 0, 1, 2, 2000);   /* injected, with chunks of 2 buffers */
        }
        for (int cow = 0; cow < 2; cow++) { part_b(cow, 0, 3000); part_b(cow, 1, 3000); }
        part_c();
    }
    uint64_t s[2], c[2];
    for (int cow = 0; cow < 2; cow++) {
        part_d(cow, 0, 20000, &s[0], &c[0]);
        part_d(cow, 1, 20000, &s[1], &c[1]);
        CHECK(s[1] < s[0] && c[1] < c[0], "D %s: vectored makes fewer host syscalls (%llu -> %llu) and fewer hv_disk calls (%llu -> %llu)", cow ? "cow" : "raw",
              (unsigned long long)s[0], (unsigned long long)s[1], (unsigned long long)c[0], (unsigned long long)c[1]);
    }
    char cmd[200]; snprintf(cmd, sizeof cmd, "rm -rf %s", g_dir); if (system(cmd)) {}
    printf(g_fail ? "DISK-VEC FAILED\n" : "DISK-VEC OK\n");
    return g_fail != 0;
}
