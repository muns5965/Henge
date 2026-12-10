#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <sys/file.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>
#include <sys/uio.h>
#include "disk.h"
#include "disk_cow.h"
#ifndef IOV_MAX   /* strict -std=c11 builds (the c1vm host test) do not expose it; Linux/Android limit is 1024, SYS_IOV_CHUNK caps it anyway */
#define IOV_MAX 1024
#endif

/* Compiled as part of host/disk.c (it #includes this file), so every existing build list that names host/disk.c keeps working unchanged. */
#ifdef __APPLE__
#define HV_MTIM(st) ((st).st_mtimespec)
#else
#define HV_MTIM(st) ((st).st_mtim)
#endif

#define HDR_BYTES 4096u
#define HDR_MAGIC "HVCOWv02"   /* v01 (CRC at 80, no fingerprint) was never shipped; a v01 file is refused as foreign */
#define HDR_CRC_AT 88u
#define RECHECK_NS 1000000000ull   /* the fingerprint is re-read at most once a second per flush stream */

struct HvCow {
    int bfd, ofd, lfd;               /* lfd: "<overlay>.lock", held for the whole life of the open disk */
    uint64_t b_fp, last_fp_ns;
    uint64_t offset, size, nblocks, bitmap_off, bitmap_bytes, data_off;
    uint8_t *bits;                   /* in memory; set with __atomic_fetch_or, read with acquire loads */
    uint64_t dirty_lo, dirty_hi;     /* bitmap byte range not yet written (lo > hi: clean); guarded by lock */
    uint64_t written;
    uint64_t b_size, b_mtime_s, b_mtime_ns;   /* the base as it was when the overlay was made: re-checked at every flush */
    pthread_mutex_t lock;            /* writers and flush; readers take none */
    uint8_t *scratch;                /* one block, for read-modify-write; guarded by lock */
    uint64_t sys_rd, sys_wr;         /* data I/O syscalls (atomic adds) */
};

static uint32_t crc_tab[256];
static pthread_once_t crc_once = PTHREAD_ONCE_INIT;
static void crc_init(void) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); crc_tab[i] = c; } }
static uint32_t crc32_of(const uint8_t *p, size_t n) {
    pthread_once(&crc_once, crc_init);
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = crc_tab[(c ^ p[i]) & 255u] ^ (c >> 8);
    return ~c;
}
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint64_t get64(const uint8_t *p) { uint64_t v = 0; for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i); return v; }
static uint32_t get32(const uint8_t *p) { uint32_t v = 0; for (int i = 0; i < 4; i++) v |= (uint32_t)p[i] << (8 * i); return v; }

/* Host calls, through a table so a test can inject EINTR / short transfers (hv_disk_set_sys); libc by default. */
static HvDiskSys g_sys = { pread, pwrite, preadv, pwritev, 0 };
void hv_disk_set_sys(const HvDiskSys *s) {
    HvDiskSys d = { pread, pwrite, preadv, pwritev, 0 };
    if (s) { if (s->pread) d.pread = s->pread; if (s->pwrite) d.pwrite = s->pwrite; if (s->preadv) d.preadv = s->preadv; if (s->pwritev) d.pwritev = s->pwritev; d.max_iov = s->max_iov; }
    g_sys = d;
}
#define SYS_IOV_CHUNK 64
static int sys_chunk(void) {
    int m = IOV_MAX < SYS_IOV_CHUNK ? IOV_MAX : SYS_IOV_CHUNK;
    return g_sys.max_iov > 0 && g_sys.max_iov < m ? g_sys.max_iov : m;
}
static void ctr_add(uint64_t *ctr) { if (ctr) __atomic_add_fetch(ctr, 1, __ATOMIC_RELAXED); }

static int full_pread_c(uint64_t *ctr, int fd, void *buf, size_t len, uint64_t off) {
    uint8_t *p = buf;
    while (len) {
        ctr_add(ctr);
        ssize_t n = g_sys.pread(fd, p, len, (off_t)off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; off += (uint64_t)n; len -= (size_t)n;
    }
    return 0;
}
static int full_pwrite_c(uint64_t *ctr, int fd, const void *buf, size_t len, uint64_t off) {
    const uint8_t *p = buf;
    while (len) {
        ctr_add(ctr);
        ssize_t n = g_sys.pwrite(fd, p, len, (off_t)off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; off += (uint64_t)n; len -= (size_t)n;
    }
    return 0;
}
static int full_pread(int fd, void *buf, size_t len, uint64_t off) { return full_pread_c(NULL, fd, buf, len, off); }
static int full_pwrite(int fd, const void *buf, size_t len, uint64_t off) { return full_pwrite_c(NULL, fd, buf, len, off); }

/* A position in a vector of buffers. */
typedef struct { const struct iovec *iov; int n, i; size_t skip; } IovCur;
static void cur_norm(IovCur *c) { while (c->i < c->n && c->iov[c->i].iov_len == c->skip) { c->i++; c->skip = 0; } }
static void cur_adv(IovCur *c, uint64_t k) {
    while (k && c->i < c->n) {
        uint64_t av = c->iov[c->i].iov_len - c->skip;
        if (k >= av) { k -= av; c->i++; c->skip = 0; } else { c->skip += (size_t)k; k = 0; }
    }
    cur_norm(c);
}
/* copy `len` bytes out of the cursor (advancing it) */
static void cur_copy_out(IovCur *c, uint8_t *dst, uint64_t len) {
    cur_norm(c);
    while (len && c->i < c->n) {
        uint64_t av = c->iov[c->i].iov_len - c->skip, t = av < len ? av : len;
        memcpy(dst, (const uint8_t *)c->iov[c->i].iov_base + c->skip, (size_t)t);
        dst += t; len -= t; cur_adv(c, t);
    }
}
static uint64_t iov_total(const struct iovec *iov, int n) { uint64_t t = 0; for (int i = 0; i < n; i++) t += iov[i].iov_len; return t; }

/* Move exactly `len` bytes between the file at `off` and the cursor with preadv / pwritev: EINTR retried, short transfers continued with the rest of the buffers, at most sys_chunk() buffers per
   call. `ctr` counts calls, `done` (optional) the bytes the host reported moved. 0, or -1 (error, or a transfer of 0 bytes). */
static int cur_xfer(int wr, int fd, IovCur *c, uint64_t len, uint64_t off, uint64_t *ctr, uint64_t *done) {
    struct iovec loc[SYS_IOV_CHUNK];
    int cap = sys_chunk();
    cur_norm(c);
    while (len) {
        int k = 0;
        uint64_t left = len;
        for (int j = c->i; j < c->n && k < cap && left; j++) {
            size_t sk = j == c->i ? c->skip : 0, l = c->iov[j].iov_len - sk;
            if (!l) continue;
            if (l > left) l = (size_t)left;
            loc[k].iov_base = (uint8_t *)c->iov[j].iov_base + sk;
            loc[k].iov_len = l;
            k++; left -= l;
        }
        if (!k) return -1;
        ctr_add(ctr);
        ssize_t r = wr ? g_sys.pwritev(fd, loc, k, (off_t)off) : g_sys.preadv(fd, loc, k, (off_t)off);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        if (done) *done += (uint64_t)r;
        cur_adv(c, (uint64_t)r); off += (uint64_t)r; len -= (uint64_t)r;
    }
    return 0;
}

static void layout(uint64_t size, uint64_t *nblocks, uint64_t *bitmap_bytes, uint64_t *data_off) {
    *nblocks = (size + HV_COW_BLOCK - 1) / HV_COW_BLOCK;
    uint64_t raw = (*nblocks + 7) / 8;
    *bitmap_bytes = (raw + 4095) / 4096 * 4096;
    *data_off = HDR_BYTES + *bitmap_bytes;
}

/* A cheap identity of the base beyond size and mtime: crc of three 64 KiB samples (start, middle, end) plus the size. A replaced file of equal size and a restored mtime still has to match here. */
static int base_fingerprint(int bfd, uint64_t offset, uint64_t total, uint64_t *out) {   /* 0 ok (the value in *out, which may legitimately be anything), -1 could not be read */
    uint8_t *buf = malloc(HV_COW_BLOCK);
    if (!buf) return -1;
    uint64_t at[3] = { 0, (total / 2) & ~(uint64_t)4095, total > HV_COW_BLOCK ? total - HV_COW_BLOCK : 0 };
    uint32_t c = 0;
    for (int i = 0; i < 3; i++) {
        size_t n = total - at[i] < HV_COW_BLOCK ? (size_t)(total - at[i]) : HV_COW_BLOCK;
        memset(buf, 0, HV_COW_BLOCK);
        if (full_pread(bfd, buf, n, offset + at[i]) != 0) { free(buf); return -1; }
        c = crc32_of(buf, HV_COW_BLOCK) ^ (c * 2654435761u);
    }
    free(buf);
    *out = ((uint64_t)c << 32) | (uint32_t)(total ^ (total >> 32));
    return 0;
}

static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }

/* The lifecycle lock: a separate "<overlay>.lock" file (its inode never changes, so replacing the overlay by rename cannot slip past it). Held by an open disk, and by create while it replaces the overlay:
   a running overlay cannot be reset, and two creates cannot race on "<overlay>.new". Returns the locked descriptor, or -1 with errno (EWOULDBLOCK: in use). */
static int life_lock(const char *overlay) {
    char lp[4096];
    if (snprintf(lp, sizeof lp, "%s.lock", overlay) >= (int)sizeof lp) { errno = ENAMETOOLONG; return -1; }
    int fd = open(lp, O_RDWR | O_CREAT, 0600);
    if (fd < 0) return -1;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) { int e = errno; close(fd); errno = e; return -1; }
    return fd;
}

static int fsync_dir_of(const char *path) {
    int rc = -1;
    char d[4096]; size_t n = strlen(path);
    if (n >= sizeof d) return -1;
    memcpy(d, path, n + 1);
    char *sl = strrchr(d, '/');
    if (sl) { if (sl == d) sl[1] = 0; else *sl = 0; } else { d[0] = '.'; d[1] = 0; }
    int fd = open(d, O_RDONLY);
    if (fd >= 0) { rc = fsync(fd); close(fd); }
    return rc;
}

/* Builds the new overlay under a temporary name, syncs it, and only then puts it in place: an existing overlay is never truncated, so a failure (no space, I/O error) keeps it as it was.
   The overlay path, a symlink to it, or a hard link to it must not be the base file itself: that is checked by inode before anything is created or replaced. */
static int cow_create_locked(const char *base, const char *overlay, uint64_t offset, int force, const struct stat *bsp);
int hv_cow_create(const char *base, const char *overlay, uint64_t offset, int force) {
    struct stat bs, os;
    if (stat(base, &bs) != 0) return -1;
    if ((uint64_t)bs.st_size < offset) { errno = EINVAL; return -1; }
    char lp[4096];
    if (snprintf(lp, sizeof lp, "%s.lock", overlay) >= (int)sizeof lp) { errno = ENAMETOOLONG; return -1; }
    if (stat(lp, &os) == 0 && os.st_dev == bs.st_dev && os.st_ino == bs.st_ino) { errno = EINVAL; return -1; }
    int lfd = life_lock(overlay);
    if (lfd < 0) return -1;
    int rc = cow_create_locked(base, overlay, offset, force, &bs);
    int e0 = errno;
    close(lfd);   /* the .lock file stays: it is the stable thing to lock */
    errno = e0;
    return rc;
}

static int cow_create_locked(const char *base, const char *overlay, uint64_t offset, int force, const struct stat *bsp) {
    struct stat bs = *bsp, os;
    int exists = stat(overlay, &os) == 0;
    if (exists && os.st_dev == bs.st_dev && os.st_ino == bs.st_ino) { errno = EINVAL; return -1; }
    if (exists && !force) { errno = EEXIST; return -1; }
    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.new", overlay) >= (int)sizeof tmp) { errno = ENAMETOOLONG; return -1; }
    struct stat ts;
    if (lstat(tmp, &ts) == 0) {   /* a leftover from an interrupted create; never the base or the overlay itself */
        if ((ts.st_dev == bs.st_dev && ts.st_ino == bs.st_ino) || (exists && ts.st_dev == os.st_dev && ts.st_ino == os.st_ino)) { errno = EINVAL; return -1; }
        if (unlink(tmp) != 0) return -1;
    }
    uint64_t size = (uint64_t)bs.st_size - offset, nblocks, bbytes, doff;
    layout(size, &nblocks, &bbytes, &doff);
    int bfd = open(base, O_RDONLY);
    if (bfd < 0) return -1;
    uint64_t fp = 0;   /* guest-visible part only */
    int fprc = base_fingerprint(bfd, offset, size, &fp);
    close(bfd);
    if (fprc != 0) { errno = EIO; return -1; }
    int fd = open(tmp, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return -1;
    uint8_t h[HDR_BYTES]; memset(h, 0, sizeof h);
    memcpy(h, HDR_MAGIC, 8);
    put32(h + 8, HV_COW_BLOCK);
    put64(h + 16, size); put64(h + 24, (uint64_t)bs.st_size);
    put64(h + 32, (uint64_t)HV_MTIM(bs).tv_sec); put64(h + 40, (uint64_t)HV_MTIM(bs).tv_nsec);
    put64(h + 48, offset); put64(h + 56, nblocks); put64(h + 64, HDR_BYTES); put64(h + 72, doff); put64(h + 80, fp);
    put32(h + HDR_CRC_AT, crc32_of(h, HDR_CRC_AT));
    int e = 0;
    if (full_pwrite(fd, h, sizeof h, 0) != 0 || ftruncate(fd, (off_t)doff) != 0 || fsync(fd) != 0) e = errno ? errno : EIO;
    close(fd);
    if (!e && !exists) {   /* "create only if absent", atomic where hard links exist */
        if (link(tmp, overlay) == 0) unlink(tmp);
        else if (errno == EEXIST) e = EEXIST;
        else if (access(overlay, F_OK) == 0) e = EEXIST;
        else if (rename(tmp, overlay) != 0) e = errno;
    } else if (!e) {
        if (rename(tmp, overlay) != 0) e = errno;
    }
    if (e) { unlink(tmp); errno = e; return -1; }
    return fsync_dir_of(overlay) == 0 ? 0 : 1;   /* 1: in place, but the directory entry is not confirmed durable */
}

/* The core of both opens. Takes OWNERSHIP of the three descriptors (closed on failure, closed by hv_cow_close on success): base read-only, overlay read-write, lock file read-write.
   The lock file is flocked here (exclusive, non-blocking): EWOULDBLOCK = the overlay is in use. */
int hv_cow_open_fds(HvCow **out, int base_fd, int overlay_fd, int lock_fd, uint64_t offset) {
    *out = NULL;
    int e = 0, lfd = lock_fd, ofd = overlay_fd, bfd = base_fd;
    HvCow *c = NULL;
    uint8_t h[HDR_BYTES];
    struct stat bs;
    if (flock(lfd, LOCK_EX | LOCK_NB) != 0) { e = errno; goto fail; }   /* the COW paths fail CLOSED on any lock error (the raw hv_disk_open keeps its older tolerance for file systems without flock) */
    if (full_pread(ofd, h, sizeof h, 0) != 0 || memcmp(h, HDR_MAGIC, 8) != 0 || get32(h + HDR_CRC_AT) != crc32_of(h, HDR_CRC_AT) || get32(h + 8) != HV_COW_BLOCK) { e = EINVAL; goto fail; }
    if (fstat(bfd, &bs) != 0) { e = errno; goto fail; }
    { int fl = fcntl(bfd, F_GETFL); if (fl < 0 || (fl & O_ACCMODE) != O_RDONLY) { e = EBADF; goto fail; } }   /* the base is read-only by contract: a writable descriptor is refused (item #42) */
    uint64_t size = get64(h + 16), nblocks, bbytes, doff, fp;
    layout(size, &nblocks, &bbytes, &doff);
    if (get64(h + 48) != offset || (uint64_t)bs.st_size != get64(h + 24) || (uint64_t)HV_MTIM(bs).tv_sec != get64(h + 32) || (uint64_t)HV_MTIM(bs).tv_nsec != get64(h + 40)) { e = ESTALE; goto fail; }
    if (get64(h + 56) != nblocks || get64(h + 64) != HDR_BYTES || get64(h + 72) != doff || size != (uint64_t)bs.st_size - offset) { e = EINVAL; goto fail; }
    if (base_fingerprint(bfd, offset, size, &fp) != 0) { e = EIO; goto fail; }
    if (get64(h + 80) != fp) { e = ESTALE; goto fail; }
    if (flock(ofd, LOCK_EX | LOCK_NB) != 0) { e = errno; goto fail; }
    /* a shared advisory lock on the BASE: hv_disk_open of a writable disk probes it, so a plain writable boot of this base is refused while the overlay runs (cooperative: our own paths) */
    if (flock(bfd, LOCK_SH | LOCK_NB) != 0) { e = errno; goto fail; }
    c = calloc(1, sizeof *c);
    if (!c) { e = ENOMEM; goto fail; }
    c->bfd = bfd; c->ofd = ofd; c->lfd = lfd; c->offset = offset; c->size = size; c->nblocks = nblocks; c->bitmap_off = HDR_BYTES; c->bitmap_bytes = bbytes; c->data_off = doff;
    c->b_size = (uint64_t)bs.st_size; c->b_mtime_s = (uint64_t)HV_MTIM(bs).tv_sec; c->b_mtime_ns = (uint64_t)HV_MTIM(bs).tv_nsec; c->b_fp = fp; c->last_fp_ns = now_ns();
    c->bits = calloc(1, (size_t)bbytes); c->scratch = malloc(HV_COW_BLOCK);
    c->dirty_lo = 1; c->dirty_hi = 0;
    if (!c->bits || !c->scratch || pthread_mutex_init(&c->lock, NULL) != 0) { e = ENOMEM; free(c->bits); free(c->scratch); free(c); goto fail; }
    if (full_pread(ofd, c->bits, (size_t)bbytes, HDR_BYTES) != 0) {   /* a short overlay reads as a failure: create() sized it */
        e = errno ? errno : EIO; pthread_mutex_destroy(&c->lock); free(c->bits); free(c->scratch); free(c); goto fail;
    }
    for (uint64_t i = 0; i < nblocks; i++) if (c->bits[i >> 3] & (1u << (i & 7))) c->written++;
    *out = c;
    return 0;
fail:
    if (ofd >= 0) close(ofd);
    if (bfd >= 0) close(bfd);
    if (lfd >= 0) close(lfd);
    errno = e;
    return -1;
}

void hv_cow_close(HvCow *c) {
    if (!c) return;
    close(c->bfd); close(c->ofd); close(c->lfd);   /* closing releases the flocks */
    pthread_mutex_destroy(&c->lock);
    free(c->bits); free(c->scratch); free(c);
}

uint64_t hv_cow_size(const HvCow *c) { return c->size; }
int hv_cow_base_fd(const HvCow *c) { return c->bfd; }

static int bit_get(const HvCow *c, uint64_t blk) {
    return (__atomic_load_n(&c->bits[blk >> 3], __ATOMIC_ACQUIRE) >> (blk & 7)) & 1;
}
static uint64_t blk_len(const HvCow *c, uint64_t blk) {
    uint64_t start = blk * HV_COW_BLOCK;
    return c->size - start < HV_COW_BLOCK ? c->size - start : HV_COW_BLOCK;
}

int hv_cow_read(HvCow *c, uint64_t off, void *buf, uint64_t len) {
    if (off > c->size || len > c->size - off) return -1;
    uint8_t *p = buf;
    while (len) {
        uint64_t blk = off / HV_COW_BLOCK, in = off % HV_COW_BLOCK, take = HV_COW_BLOCK - in;
        if (take > len) take = len;
        int rc = bit_get(c, blk) ? full_pread_c(&c->sys_rd, c->ofd, p, (size_t)take, c->data_off + off)
                                 : full_pread_c(&c->sys_rd, c->bfd, p, (size_t)take, c->offset + off);
        if (rc != 0) return -1;
        p += take; off += take; len -= take;
    }
    return 0;
}

int hv_cow_write(HvCow *c, uint64_t off, const void *buf, uint64_t len) {
    if (off > c->size || len > c->size - off) return -1;
    const uint8_t *p = buf;
    int rc = 0;
    pthread_mutex_lock(&c->lock);
    while (len) {
        uint64_t blk = off / HV_COW_BLOCK, in = off % HV_COW_BLOCK, take = HV_COW_BLOCK - in, bl = blk_len(c, blk);
        if (take > len) take = len;
        int was = bit_get(c, blk);
        if (take == bl) {                                  /* the write covers the whole (possibly last, short) block */
            if (full_pwrite_c(&c->sys_wr, c->ofd, p, (size_t)take, c->data_off + off) != 0) { rc = -1; break; }
        } else if (was) {                                  /* partial write into a block the overlay already owns */
            if (full_pwrite_c(&c->sys_wr, c->ofd, p, (size_t)take, c->data_off + off) != 0) { rc = -1; break; }
        } else {                                           /* first partial write: take the base's block, merge, store the whole block */
            if (full_pread_c(&c->sys_rd, c->bfd, c->scratch, (size_t)bl, c->offset + blk * HV_COW_BLOCK) != 0) { rc = -1; break; }
            memcpy(c->scratch + in, p, (size_t)take);
            if (full_pwrite_c(&c->sys_wr, c->ofd, c->scratch, (size_t)bl, c->data_off + blk * HV_COW_BLOCK) != 0) { rc = -1; break; }
        }
        if (!was) {   /* the data is in the overlay file before the bit is visible to readers */
            uint64_t by = blk >> 3;
            __atomic_fetch_or(&c->bits[by], (uint8_t)(1u << (blk & 7)), __ATOMIC_RELEASE);
            c->written++;
            if (c->dirty_lo > c->dirty_hi) c->dirty_lo = c->dirty_hi = by;
            else { if (by < c->dirty_lo) c->dirty_lo = by; if (by > c->dirty_hi) c->dirty_hi = by; }
        }
        p += take; off += take; len -= take;
    }
    pthread_mutex_unlock(&c->lock);
    return rc;
}

static void cow_mark(HvCow *c, uint64_t blk) {   /* the data of `blk` is in the overlay file: make it visible to readers (caller holds the lock) */
    if (bit_get(c, blk)) return;
    uint64_t by = blk >> 3;
    __atomic_fetch_or(&c->bits[by], (uint8_t)(1u << (blk & 7)), __ATOMIC_RELEASE);
    c->written++;
    if (c->dirty_lo > c->dirty_hi) c->dirty_lo = c->dirty_hi = by;
    else { if (by < c->dirty_lo) c->dirty_lo = by; if (by > c->dirty_hi) c->dirty_hi = by; }
}

int hv_cow_readv(HvCow *c, uint64_t off, const struct iovec *iov, int n) {
    uint64_t len = iov_total(iov, n);
    if (off > c->size || len > c->size - off) return -1;
    IovCur cur = { iov, n, 0, 0 };
    while (len) {
        int src = bit_get(c, off / HV_COW_BLOCK);   /* 1: the overlay owns it. A run goes on while the next block has the same source */
        uint64_t o = off, rem = len, run = 0;
        for (;;) {
            uint64_t blk = o / HV_COW_BLOCK, take = HV_COW_BLOCK - o % HV_COW_BLOCK;
            if (run && bit_get(c, blk) != src) break;
            if (take > rem) take = rem;
            run += take; o += take; rem -= take;
            if (!rem) break;
        }
        if (cur_xfer(0, src ? c->ofd : c->bfd, &cur, run, src ? c->data_off + off : c->offset + off, &c->sys_rd, NULL) != 0) return -1;
        off += run; len -= run;
    }
    return 0;
}

int hv_cow_writev(HvCow *c, uint64_t off, const struct iovec *iov, int n) {
    uint64_t total = iov_total(iov, n);
    if (off > c->size || total > c->size - off) return -1;
    IovCur cur = { iov, n, 0, 0 };
    int rc = 0;
    pthread_mutex_lock(&c->lock);
    while (total) {
        uint64_t blk = off / HV_COW_BLOCK, in = off % HV_COW_BLOCK, bl = blk_len(c, blk), take = HV_COW_BLOCK - in;
        if (take > total) take = total;
        if (take != bl && !bit_get(c, blk)) {              /* first partial write into a block: take the base's block, merge, store the whole block (as hv_cow_write) */
            if (full_pread_c(&c->sys_rd, c->bfd, c->scratch, (size_t)bl, c->offset + blk * HV_COW_BLOCK) != 0) { rc = -1; break; }
            cur_copy_out(&cur, c->scratch + in, take);
            if (full_pwrite_c(&c->sys_wr, c->ofd, c->scratch, (size_t)bl, c->data_off + blk * HV_COW_BLOCK) != 0) { rc = -1; break; }
            cow_mark(c, blk);
            off += take; total -= take;
            continue;
        }
        /* a run of blocks that need no merge: whole blocks, and partial writes into blocks the overlay owns. Their data is contiguous in the overlay file: one pwritev, THEN the bits */
        uint64_t o = off, rem = total, run = 0, first = blk, last = blk;
        for (;;) {
            uint64_t b = o / HV_COW_BLOCK, t = HV_COW_BLOCK - o % HV_COW_BLOCK;
            if (t > rem) t = rem;
            if (run && t != blk_len(c, b) && !bit_get(c, b)) break;   /* a partial block that is not owned yet: merged on its own, next round */
            run += t; last = b; o += t; rem -= t;
            if (!rem) break;
        }
        if (cur_xfer(1, c->ofd, &cur, run, c->data_off + off, &c->sys_wr, NULL) != 0) { rc = -1; break; }
        for (uint64_t b = first; b <= last; b++) cow_mark(c, b);   /* the data of the whole run is in the overlay file before any of its bits is visible to readers */
        off += run; total -= run;
    }
    pthread_mutex_unlock(&c->lock);
    return rc;
}

int hv_cow_flush(HvCow *c) {
    int rc = 0;
    struct stat bs;   /* the base must still be the file this overlay was made for; if not, nothing more is declared durable */
    if (fstat(c->bfd, &bs) != 0 || (uint64_t)bs.st_size != c->b_size || (uint64_t)HV_MTIM(bs).tv_sec != c->b_mtime_s || (uint64_t)HV_MTIM(bs).tv_nsec != c->b_mtime_ns) { errno = ESTALE; return -1; }
    uint64_t t = now_ns();
    if (t - __atomic_load_n(&c->last_fp_ns, __ATOMIC_RELAXED) >= RECHECK_NS) {   /* the content samples, at most once a second: a base edited in place that kept size and mtime is still caught */
        uint64_t fp;
        if (base_fingerprint(c->bfd, c->offset, c->size, &fp) != 0) { errno = EIO; return -1; }
        if (fp != c->b_fp) { errno = ESTALE; return -1; }
        __atomic_store_n(&c->last_fp_ns, t, __ATOMIC_RELAXED);
    }
    pthread_mutex_lock(&c->lock);
    if (fsync(c->ofd) != 0) rc = -1;                       /* data first */
    else if (c->dirty_lo <= c->dirty_hi) {
        uint64_t lo = c->dirty_lo, n = c->dirty_hi - lo + 1;
        uint8_t *tmp = malloc((size_t)n);
        if (!tmp) rc = -1;
        else {
            for (uint64_t i = 0; i < n; i++) tmp[i] = __atomic_load_n(&c->bits[lo + i], __ATOMIC_ACQUIRE);
            if (full_pwrite(c->ofd, tmp, (size_t)n, c->bitmap_off + lo) != 0 || fsync(c->ofd) != 0) rc = -1;
            else { c->dirty_lo = 1; c->dirty_hi = 0; }
            free(tmp);
        }
    }
    pthread_mutex_unlock(&c->lock);
    return rc;
}

void hv_cow_info(HvCow *c, HvCowInfo *i) {
    i->sys_reads = __atomic_load_n(&c->sys_rd, __ATOMIC_RELAXED); i->sys_writes = __atomic_load_n(&c->sys_wr, __ATOMIC_RELAXED);
    i->block_size = HV_COW_BLOCK; i->blocks_total = c->nblocks;
    pthread_mutex_lock(&c->lock); i->blocks_written = c->written; pthread_mutex_unlock(&c->lock);
    struct stat st; i->overlay_bytes_allocated = fstat(c->ofd, &st) == 0 ? (uint64_t)st.st_blocks * 512u : 0;
}

/* By path: the overlay is "<overlay>.lock"-locked before it is looked at, so no create can be replacing it. */
int hv_cow_open(HvCow **out, const char *base, const char *overlay, uint64_t offset) {
    *out = NULL;
    int lfd = life_lock(overlay);
    if (lfd < 0) return -1;
    int ofd = open(overlay, O_RDWR);
    if (ofd < 0) { int e = errno; close(lfd); errno = e; return -1; }
    int bfd = open(base, O_RDONLY);
    if (bfd < 0) { int e = errno; close(ofd); close(lfd); errno = e; return -1; }
    return hv_cow_open_fds(out, bfd, ofd, lfd, offset);
}
