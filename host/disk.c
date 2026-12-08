#include <fcntl.h>
#include <errno.h>
#include <sys/file.h>
#include "../core/machine.h"
#include "disk.h"
#include "disk_cow.h"
#include "disk_cow.c"   /* one translation unit: no new file in any build list */
#include "../core/waitdiag.h"

/* F_NOCACHE and F_BARRIERFSYNC are Apple's. Elsewhere: no uncached writes (the
   caller treats that as "not available" and keeps writing through the cache),
   and the barrier flush is a plain fsync. */
#ifdef F_NOCACHE
#define HV_FD_NOCACHE(fd) fcntl((fd), F_NOCACHE, 1)
#else
#define HV_FD_NOCACHE(fd) (errno = ENOTSUP, -1)
#endif
#ifdef F_BARRIERFSYNC
#define HV_FD_BARRIER_FSYNC(fd) fcntl((fd), F_BARRIERFSYNC)
#else
#define HV_FD_BARRIER_FSYNC(fd) fsync(fd)
#endif

#include <fcntl.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <unistd.h>

#define DISK_IO_CHUNK (128u << 20)

int hv_disk_open(HvDisk *d, const char *path, uint64_t offset, int readonly) {
    d->wfd = -1;
    d->cow = NULL;
    d->trace = NULL; d->trace_ctx = NULL;
    d->fd = open(path, readonly ? O_RDONLY : O_RDWR);
    if (d->fd < 0) return -1;
    struct stat st;
    if (fstat(d->fd, &st) != 0 || (uint64_t)st.st_size < offset) {
        close(d->fd);
        d->fd = -1;   /* as the original: a failed open leaves no descriptor number behind that a later close could hit */
        return -1;
    }
    /* A writable open keeps an exclusive flock on the file for as long as the disk is open; hv_cow_open keeps a SHARED flock on its base. So the two conflict in BOTH orders: a copy-on-write disk cannot be opened
       on a base that is open for writing, and a base cannot be opened for writing while a copy-on-write disk uses it (several overlays may share one base). Closing the disk releases it. Cooperative, our own
       code paths only. A file system without flock just skips the check; two read-only opens never lock. */
    if (!readonly && flock(d->fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK) { close(d->fd); d->fd = -1; errno = EWOULDBLOCK; return -1; }
    d->offset = offset;
    d->size = (uint64_t)st.st_size - offset;
    d->readonly = readonly;
    d->write_calls = d->write_refused = d->write_failed = d->write_bytes = 0;
    d->read_calls = d->read_syscalls = d->write_syscalls = d->vec_reqs = 0;
    d->flush_calls = d->flush_failed = 0;
    d->flush_last = HV_FLUSH_NEVER;
    /* HV_WRITE_CACHE=0: writes skip the host's cache (F_NOCACHE), so a long run of them cannot pile up
       gigabytes of dirty pages; reads stay cached, and the kernel keeps the two coherent. Off by default:
       on the Mac bench big writes took 2-3x as long that way (2 GB + sync 4-6 s -> 9-17 s) and everyday
       work was no faster. The phone's installer turns it on for the restore, which writes ~15 GB at once. */
    const char *wc = getenv("HV_WRITE_CACHE");
    if (!readonly && wc && !atoi(wc)) {
        d->wfd = open(path, O_RDWR);
        if (d->wfd >= 0 && HV_FD_NOCACHE(d->wfd) == -1) {
            close(d->wfd);
            d->wfd = -1;
        }
    }
    return 0;
}

static void cow_disk_fill(HvDisk *d, HvCow *c) {
    d->cow = c;
    d->fd = hv_cow_base_fd(c);   /* owned by the cow object: hv_disk_close must not close it twice */
    d->offset = 0;               /* the cow layer applies the hidden offset itself */
    d->size = hv_cow_size(c);
    d->readonly = 0;
    d->write_calls = d->write_refused = d->write_failed = d->write_bytes = 0;
    d->read_calls = d->read_syscalls = d->write_syscalls = d->vec_reqs = 0;
    d->flush_calls = d->flush_failed = 0;
    d->flush_last = HV_FLUSH_NEVER;
}
int hv_disk_open_cow(HvDisk *d, const char *base, const char *overlay, uint64_t offset) {
    d->wfd = -1; d->fd = -1; d->trace = NULL; d->trace_ctx = NULL; d->cow = NULL;
    HvCow *c;
    if (hv_cow_open(&c, base, overlay, offset) != 0) return -1;
    cow_disk_fill(d, c);
    return 0;
}
int hv_disk_open_cow_fds(HvDisk *d, int base_fd, int overlay_fd, int lock_fd, uint64_t offset) {
    d->wfd = -1; d->fd = -1; d->trace = NULL; d->trace_ctx = NULL; d->cow = NULL;
    HvCow *c;
    if (hv_cow_open_fds(&c, base_fd, overlay_fd, lock_fd, offset) != 0) return -1;
    cow_disk_fill(d, c);
    return 0;
}

void hv_disk_close(HvDisk *d) {
    if (d->cow) { hv_cow_close(d->cow); d->cow = NULL; d->fd = d->wfd = -1; return; }
    if (d->fd >= 0) close(d->fd);
    if (d->wfd >= 0) close(d->wfd);
    d->fd = d->wfd = -1;
}

static int disk_read_impl(HvDisk *d, uint64_t off, void *buf, uint64_t len) {
    __atomic_add_fetch(&d->read_calls, 1, __ATOMIC_RELAXED);
    if (off > d->size || len > d->size - off) return -1;
    if (d->cow) return hv_cow_read(d->cow, off, buf, len);
    uint8_t *p = buf;
    while (len) {
        size_t count = len > DISK_IO_CHUNK ? DISK_IO_CHUNK : (size_t)len;
        __atomic_add_fetch(&d->read_syscalls, 1, __ATOMIC_RELAXED);
        ssize_t n = g_sys.pread(d->fd, p, count, (off_t)(d->offset + off));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n;
        off += (uint64_t)n;
        len -= (uint64_t)n;
    }
    return 0;
}

static int disk_write_impl(HvDisk *d, uint64_t off, const void *buf, uint64_t len) {
    __atomic_add_fetch(&d->write_calls, 1, __ATOMIC_RELAXED);
    if (d->readonly || off > d->size || len > d->size - off) {
        __atomic_add_fetch(&d->write_refused, 1, __ATOMIC_RELAXED);
        return -1;
    }
    if (d->cow) {
        if (hv_cow_write(d->cow, off, buf, len) != 0) { __atomic_add_fetch(&d->write_failed, 1, __ATOMIC_RELAXED); return -1; }
        __atomic_add_fetch(&d->write_bytes, len, __ATOMIC_RELAXED);
        return 0;
    }
    const uint8_t *p = buf;
    while (len) {
        size_t count = len > DISK_IO_CHUNK ? DISK_IO_CHUNK : (size_t)len;
        __atomic_add_fetch(&d->write_syscalls, 1, __ATOMIC_RELAXED);
        ssize_t n = g_sys.pwrite(d->wfd >= 0 ? d->wfd : d->fd, p, count, (off_t)(d->offset + off));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { __atomic_add_fetch(&d->write_failed, 1, __ATOMIC_RELAXED); return -1; }
        __atomic_add_fetch(&d->write_bytes, (uint64_t)n, __ATOMIC_RELAXED);
        p += n;
        off += (uint64_t)n;
        len -= (uint64_t)n;
    }
    return 0;
}

/* Diagnostic timing only (core/waitdiag.h): the pread / pwrite loops, bracketed around the unchanged bodies above. */
int hv_disk_read(HvDisk *d, uint64_t off, void *buf, uint64_t len) {
    uint64_t wd0 = hv_wd_begin(HV_WD_DISK_READ);
    int rc = disk_read_impl(d, off, buf, len);
    hv_wd_end(HV_WD_DISK_READ, wd0);
    if (d->trace) d->trace(d->trace_ctx, HV_DISK_TRACE_READ, off, buf, len, rc);
    return rc;
}

int hv_disk_write(HvDisk *d, uint64_t off, const void *buf, uint64_t len) {
    uint64_t wd0 = hv_wd_begin(HV_WD_DISK_WRITE);
    int rc = disk_write_impl(d, off, buf, len);
    hv_wd_end(HV_WD_DISK_WRITE, wd0);
    if (d->trace) d->trace(d->trace_ctx, HV_DISK_TRACE_WRITE, off, buf, len, rc);
    return rc;
}

/* One vectored I/O for all buffers of one request (see disk.h). The checks, the refusal / failure counters and the cow ordering are those of the single-buffer calls. */
static int disk_readv_impl(HvDisk *d, uint64_t off, const struct iovec *iov, int n) {
    uint64_t len = iov_total(iov, n);
    __atomic_add_fetch(&d->read_calls, 1, __ATOMIC_RELAXED);
    if (off > d->size || len > d->size - off) return -1;
    __atomic_add_fetch(&d->vec_reqs, 1, __ATOMIC_RELAXED);
    if (d->cow) return hv_cow_readv(d->cow, off, iov, n);
    IovCur cur = { iov, n, 0, 0 };
    return cur_xfer(0, d->fd, &cur, len, d->offset + off, &d->read_syscalls, NULL);
}
static int disk_writev_impl(HvDisk *d, uint64_t off, const struct iovec *iov, int n) {
    uint64_t len = iov_total(iov, n);
    __atomic_add_fetch(&d->write_calls, 1, __ATOMIC_RELAXED);
    if (d->readonly || off > d->size || len > d->size - off) {
        __atomic_add_fetch(&d->write_refused, 1, __ATOMIC_RELAXED);
        return -1;
    }
    __atomic_add_fetch(&d->vec_reqs, 1, __ATOMIC_RELAXED);
    if (d->cow) {
        if (hv_cow_writev(d->cow, off, iov, n) != 0) { __atomic_add_fetch(&d->write_failed, 1, __ATOMIC_RELAXED); return -1; }
        __atomic_add_fetch(&d->write_bytes, len, __ATOMIC_RELAXED);
        return 0;
    }
    IovCur cur = { iov, n, 0, 0 };
    uint64_t done = 0;
    int rc = cur_xfer(1, d->wfd >= 0 ? d->wfd : d->fd, &cur, len, d->offset + off, &d->write_syscalls, &done);
    __atomic_add_fetch(&d->write_bytes, done, __ATOMIC_RELAXED);
    if (rc != 0) __atomic_add_fetch(&d->write_failed, 1, __ATOMIC_RELAXED);
    return rc;
}
int hv_disk_readv(HvDisk *d, uint64_t off, const struct iovec *iov, int n) {
    if (d->trace) {   /* the observer takes one contiguous buffer per call: keep the per-buffer path for it */
        for (int i = 0; i < n; i++) {
            if (!iov[i].iov_len) continue;
            if (hv_disk_read(d, off, iov[i].iov_base, iov[i].iov_len) != 0) return -1;
            off += iov[i].iov_len;
        }
        return 0;
    }
    uint64_t wd0 = hv_wd_begin(HV_WD_DISK_READ);
    int rc = disk_readv_impl(d, off, iov, n);
    hv_wd_end(HV_WD_DISK_READ, wd0);
    return rc;
}
int hv_disk_writev(HvDisk *d, uint64_t off, const struct iovec *iov, int n) {
    if (d->trace) {
        for (int i = 0; i < n; i++) {
            if (!iov[i].iov_len) continue;
            if (hv_disk_write(d, off, iov[i].iov_base, iov[i].iov_len) != 0) return -1;
            off += iov[i].iov_len;
        }
        return 0;
    }
    uint64_t wd0 = hv_wd_begin(HV_WD_DISK_WRITE);
    int rc = disk_writev_impl(d, off, iov, n);
    hv_wd_end(HV_WD_DISK_WRITE, wd0);
    return rc;
}

/* HV_FLUSH: 0 fsync; 1 nothing here, what was written is safe in the host's cache as long as the
   host runs; 2 fcntl(F_BARRIERFSYNC). */
static int disk_flush_impl(HvDisk *d, int *state) {
    int rc;
    uint64_t wd0;
    *state = HV_FLUSH_OK;
    if (d->readonly) { *state = HV_FLUSH_SKIPPED; return 0; }
    if (d->cow) {   /* HV_FLUSH=1 does NOT apply here: the overlay bitmap is only in memory until this runs, so skipping it loses every guest write at the next start (tests/test_disk_cow.c, "HV_FLUSH=1 case") */ wd0 = hv_wd_begin(HV_WD_DISK_FSYNC); rc = hv_cow_flush(d->cow); hv_wd_end(HV_WD_DISK_FSYNC, wd0); if (rc != 0) *state = HV_FLUSH_FAILED; return rc; }
    switch (hv_knob[HV_K_FLUSH]) {
    case 1: *state = HV_FLUSH_SKIPPED; return 0;
    case 2: wd0 = hv_wd_begin(HV_WD_DISK_FSYNC); rc = HV_FD_BARRIER_FSYNC(d->fd) == -1 ? -1 : 0; hv_wd_end(HV_WD_DISK_FSYNC, wd0); break;
    default: wd0 = hv_wd_begin(HV_WD_DISK_FSYNC); rc = fsync(d->fd); hv_wd_end(HV_WD_DISK_FSYNC, wd0); break;
    }
    if (rc != 0) *state = HV_FLUSH_FAILED;
    return rc;
}
int hv_disk_flush(HvDisk *d) {
    int state, rc = disk_flush_impl(d, &state);
    __atomic_add_fetch(&d->flush_calls, 1, __ATOMIC_RELAXED);
    if (state == HV_FLUSH_FAILED) __atomic_add_fetch(&d->flush_failed, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&d->flush_last, state, __ATOMIC_RELAXED);
    if (d->trace) d->trace(d->trace_ctx, HV_DISK_TRACE_FLUSH, 0, NULL, 0, rc);
    return rc;
}

void hv_disk_set_trace(HvDisk *d, void (*fn)(void *ctx, int op, uint64_t off, const void *buf, uint64_t len, int rc), void *ctx) {
    d->trace_ctx = ctx;
    d->trace = fn;
}

void hv_disk_write_stats(const HvDisk *d, uint64_t *calls, uint64_t *refused) {
    *calls = __atomic_load_n(&d->write_calls, __ATOMIC_RELAXED);
    *refused = __atomic_load_n(&d->write_refused, __ATOMIC_RELAXED);
}

void hv_disk_stats(const HvDisk *d, HvDiskStats *s) {
    s->write_calls = __atomic_load_n(&d->write_calls, __ATOMIC_RELAXED);
    s->write_refused = __atomic_load_n(&d->write_refused, __ATOMIC_RELAXED);
    s->write_failed = __atomic_load_n(&d->write_failed, __ATOMIC_RELAXED);
    s->write_bytes = __atomic_load_n(&d->write_bytes, __ATOMIC_RELAXED);
    s->flush_calls = __atomic_load_n(&d->flush_calls, __ATOMIC_RELAXED);
    s->flush_failed = __atomic_load_n(&d->flush_failed, __ATOMIC_RELAXED);
    s->flush_last = __atomic_load_n(&d->flush_last, __ATOMIC_RELAXED);
    s->read_calls = __atomic_load_n(&d->read_calls, __ATOMIC_RELAXED);
    s->read_syscalls = __atomic_load_n(&d->read_syscalls, __ATOMIC_RELAXED);
    s->write_syscalls = __atomic_load_n(&d->write_syscalls, __ATOMIC_RELAXED);
    s->vec_reqs = __atomic_load_n(&d->vec_reqs, __ATOMIC_RELAXED);
    s->file_size = s->mtime_s = 0;
    s->cow = d->cow != NULL; s->cow_blocks_written = s->cow_block_size = s->cow_overlay_alloc = 0;
    if (d->cow) { HvCowInfo ci; hv_cow_info(d->cow, &ci); s->cow_blocks_written = ci.blocks_written; s->cow_block_size = ci.block_size; s->cow_overlay_alloc = ci.overlay_bytes_allocated; s->read_syscalls += ci.sys_reads; s->write_syscalls += ci.sys_writes; }
    struct stat st;
    if (d->fd >= 0 && fstat(d->fd, &st) == 0) { s->file_size = (uint64_t)st.st_size; s->mtime_s = (uint64_t)st.st_mtime; }
}
