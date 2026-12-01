#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <sys/file.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "disk_cow.h"

/* Compiled as part of host/disk.c (it #includes this file), so every existing build list that names host/disk.c keeps working unchanged. */
#ifdef __APPLE__
#define HV_MTIM(st) ((st).st_mtimespec)
#else
#define HV_MTIM(st) ((st).st_mtim)
#endif

#define HDR_BYTES 4096u
#define HDR_MAGIC "HVCOWv01"
#define HDR_CRC_AT 88u

struct HvCow {
    int bfd, ofd;
    uint64_t offset, size, nblocks, bitmap_off, bitmap_bytes, data_off;
    uint8_t *bits;                   /* in memory; set with __atomic_fetch_or, read with acquire loads */
    uint64_t dirty_lo, dirty_hi;     /* bitmap byte range not yet written (lo > hi: clean); guarded by lock */
    uint64_t written;
    uint64_t b_size, b_mtime_s, b_mtime_ns;   /* the base as it was when the overlay was made: re-checked at every flush */
    pthread_mutex_t lock;            /* writers and flush; readers take none */
    uint8_t *scratch;                /* one block, for read-modify-write; guarded by lock */
};

static uint32_t crc32_of(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint64_t get64(const uint8_t *p) { uint64_t v = 0; for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i); return v; }
static uint32_t get32(const uint8_t *p) { uint32_t v = 0; for (int i = 0; i < 4; i++) v |= (uint32_t)p[i] << (8 * i); return v; }

static int full_pread(int fd, void *buf, size_t len, uint64_t off) {
    uint8_t *p = buf;
    while (len) {
        ssize_t n = pread(fd, p, len, (off_t)off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; off += (uint64_t)n; len -= (size_t)n;
    }
    return 0;
}
static int full_pwrite(int fd, const void *buf, size_t len, uint64_t off) {
    const uint8_t *p = buf;
    while (len) {
        ssize_t n = pwrite(fd, p, len, (off_t)off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; off += (uint64_t)n; len -= (size_t)n;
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
static uint64_t base_fingerprint(int bfd, uint64_t offset, uint64_t total) {
    uint8_t *buf = malloc(HV_COW_BLOCK);
    if (!buf) return 0;
    uint64_t at[3] = { 0, (total / 2) & ~(uint64_t)4095, total > HV_COW_BLOCK ? total - HV_COW_BLOCK : 0 };
    uint32_t c = 0;
    for (int i = 0; i < 3; i++) {
        size_t n = total - at[i] < HV_COW_BLOCK ? (size_t)(total - at[i]) : HV_COW_BLOCK;
        memset(buf, 0, HV_COW_BLOCK);
        if (full_pread(bfd, buf, n, offset + at[i]) != 0) { free(buf); return 0; }
        c = crc32_of(buf, HV_COW_BLOCK) ^ (c * 2654435761u);
    }
    free(buf);
    return ((uint64_t)c << 32) | (uint32_t)(total ^ (total >> 32));
}

static void fsync_dir_of(const char *path) {
    char d[4096]; size_t n = strlen(path);
    if (n >= sizeof d) return;
    memcpy(d, path, n + 1);
    char *sl = strrchr(d, '/');
    if (sl) { if (sl == d) sl[1] = 0; else *sl = 0; } else { d[0] = '.'; d[1] = 0; }
    int fd = open(d, O_RDONLY);
    if (fd >= 0) { (void)fsync(fd); close(fd); }
}

/* Builds the new overlay under a temporary name, syncs it, and only then puts it in place: an existing overlay is never truncated, so a failure (no space, I/O error) keeps it as it was.
   The overlay path, a symlink to it, or a hard link to it must not be the base file itself: that is checked by inode before anything is created or replaced. */
int hv_cow_create(const char *base, const char *overlay, uint64_t offset, int force) {
    struct stat bs, os;
    if (stat(base, &bs) != 0) return -1;
    if ((uint64_t)bs.st_size < offset) { errno = EINVAL; return -1; }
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
    uint64_t fp = base_fingerprint(bfd, offset, size);   /* guest-visible part only */
    close(bfd);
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
    fsync_dir_of(overlay);
    return 0;
}

int hv_cow_open(HvCow **out, const char *base, const char *overlay, uint64_t offset) {
    *out = NULL;
    int ofd = open(overlay, O_RDWR);
    if (ofd < 0) return -1;
    uint8_t h[HDR_BYTES];
    if (full_pread(ofd, h, sizeof h, 0) != 0 || memcmp(h, HDR_MAGIC, 8) != 0 || get32(h + HDR_CRC_AT) != crc32_of(h, HDR_CRC_AT) || get32(h + 8) != HV_COW_BLOCK) { close(ofd); errno = EINVAL; return -1; }
    int bfd = open(base, O_RDONLY);
    if (bfd < 0) { int e = errno; close(ofd); errno = e; return -1; }
    struct stat bs;
    if (fstat(bfd, &bs) != 0) { int e = errno; close(ofd); close(bfd); errno = e; return -1; }
    uint64_t size = get64(h + 16), nblocks, bbytes, doff;
    layout(size, &nblocks, &bbytes, &doff);
    if (get64(h + 48) != offset || (uint64_t)bs.st_size != get64(h + 24) || (uint64_t)HV_MTIM(bs).tv_sec != get64(h + 32) || (uint64_t)HV_MTIM(bs).tv_nsec != get64(h + 40)) { close(ofd); close(bfd); errno = ESTALE; return -1; }
    if (get64(h + 56) != nblocks || get64(h + 64) != HDR_BYTES || get64(h + 72) != doff || size != (uint64_t)bs.st_size - offset) { close(ofd); close(bfd); errno = EINVAL; return -1; }
    if (get64(h + 80) != base_fingerprint(bfd, offset, size)) { close(ofd); close(bfd); errno = ESTALE; return -1; }
    if (flock(ofd, LOCK_EX | LOCK_NB) != 0) { int e = errno; close(ofd); close(bfd); errno = e; return -1; }   /* a second opener (any process) gets EWOULDBLOCK; the lock goes with the descriptor */
    HvCow *c = calloc(1, sizeof *c);
    if (!c) { close(ofd); close(bfd); errno = ENOMEM; return -1; }
    c->b_size = (uint64_t)bs.st_size; c->b_mtime_s = (uint64_t)HV_MTIM(bs).tv_sec; c->b_mtime_ns = (uint64_t)HV_MTIM(bs).tv_nsec;
    c->bfd = bfd; c->ofd = ofd; c->offset = offset; c->size = size; c->nblocks = nblocks; c->bitmap_off = HDR_BYTES; c->bitmap_bytes = bbytes; c->data_off = doff;
    c->bits = calloc(1, (size_t)bbytes); c->scratch = malloc(HV_COW_BLOCK);
    c->dirty_lo = 1; c->dirty_hi = 0;
    if (!c->bits || !c->scratch || pthread_mutex_init(&c->lock, NULL) != 0) { free(c->bits); free(c->scratch); free(c); close(ofd); close(bfd); errno = ENOMEM; return -1; }
    if (full_pread(ofd, c->bits, (size_t)bbytes, HDR_BYTES) != 0) {   /* a short overlay (hole at the end) reads as a failure: create() sized it */
        int e = errno ? errno : EIO; pthread_mutex_destroy(&c->lock); free(c->bits); free(c->scratch); free(c); close(ofd); close(bfd); errno = e; return -1;
    }
    for (uint64_t i = 0; i < nblocks; i++) if (c->bits[i >> 3] & (1u << (i & 7))) c->written++;
    *out = c;
    return 0;
}

void hv_cow_close(HvCow *c) {
    if (!c) return;
    close(c->bfd); close(c->ofd);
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
        int rc = bit_get(c, blk) ? full_pread(c->ofd, p, (size_t)take, c->data_off + off)
                                 : full_pread(c->bfd, p, (size_t)take, c->offset + off);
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
            if (full_pwrite(c->ofd, p, (size_t)take, c->data_off + off) != 0) { rc = -1; break; }
        } else if (was) {                                  /* partial write into a block the overlay already owns */
            if (full_pwrite(c->ofd, p, (size_t)take, c->data_off + off) != 0) { rc = -1; break; }
        } else {                                           /* first partial write: take the base's block, merge, store the whole block */
            if (full_pread(c->bfd, c->scratch, (size_t)bl, c->offset + blk * HV_COW_BLOCK) != 0) { rc = -1; break; }
            memcpy(c->scratch + in, p, (size_t)take);
            if (full_pwrite(c->ofd, c->scratch, (size_t)bl, c->data_off + blk * HV_COW_BLOCK) != 0) { rc = -1; break; }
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

int hv_cow_flush(HvCow *c) {
    int rc = 0;
    struct stat bs;   /* the base must still be the file this overlay was made for; if not, nothing more is declared durable */
    if (fstat(c->bfd, &bs) != 0 || (uint64_t)bs.st_size != c->b_size || (uint64_t)HV_MTIM(bs).tv_sec != c->b_mtime_s || (uint64_t)HV_MTIM(bs).tv_nsec != c->b_mtime_ns) { errno = ESTALE; return -1; }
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
    i->block_size = HV_COW_BLOCK; i->blocks_total = c->nblocks;
    pthread_mutex_lock(&c->lock); i->blocks_written = c->written; pthread_mutex_unlock(&c->lock);
    struct stat st; i->overlay_bytes_allocated = fstat(c->ofd, &st) == 0 ? (uint64_t)st.st_blocks * 512u : 0;
}
