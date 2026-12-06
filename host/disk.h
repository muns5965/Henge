#ifndef HENGEVM_DISK_H
#define HENGEVM_DISK_H

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <sys/uio.h>

/* A raw disk image file, optionally starting `offset` bytes in (QEMU's vmapple
   notes say the first 16 KB of auxiliary.bin is metadata the guest never sees). */
typedef struct HvDisk {
    int fd;
    int wfd;         /* writes, past the host's cache (F_NOCACHE); -1: through fd */
    uint64_t offset;
    uint64_t size;   /* bytes visible to the guest */
    int readonly;
    uint64_t write_calls, write_refused;   /* hv_disk_write calls, and those turned away (read-only or out of range); read with hv_disk_write_stats */
    uint64_t write_failed, write_bytes;    /* writes that passed the checks but whose pwrite failed; bytes pwrite reported written (not synced) */
    uint64_t flush_calls, flush_failed;    /* hv_disk_flush calls, and those whose sync failed */
    int flush_last;                        /* HV_FLUSH_* result of the newest hv_disk_flush call */
    void (*trace)(void *ctx, int op, uint64_t off, const void *buf, uint64_t len, int rc);   /* optional, read-only observer (host/g7_nvram.h); NULL = none. Set before the machine runs; never changes a request. */
    void *trace_ctx;
    uint64_t read_calls;                   /* hv_disk_read calls (a vectored read is ONE call) */
    uint64_t read_syscalls, write_syscalls; /* pread/preadv and pwrite/pwritev calls made for this disk's data (raw disks; copy-on-write disks add the overlay's own counts in hv_disk_stats); EINTR retries and short-transfer continuations count */
    uint64_t vec_reqs;                     /* hv_disk_readv / hv_disk_writev calls that took the one-vectored-I/O path (not the trace fallback) */
    struct HvCow *cow;   /* non-NULL: a copy-on-write disk (host/disk_cow.h); fd is then the base's read-only descriptor and wfd is -1 */
} HvDisk;
#define HV_DISK_TRACE_READ 0    /* buf holds what was read (valid when rc == 0) */
#define HV_DISK_TRACE_WRITE 1   /* buf holds what the guest asked to write; rc is the write's result */
#define HV_DISK_TRACE_FLUSH 2   /* buf NULL, len 0 */
/* Install an observer on one disk (offsets are guest-visible, i.e. after the hidden offset). It only looks at the bytes; the caller's buffers and results are untouched. */
void hv_disk_set_trace(HvDisk *d, void (*fn)(void *ctx, int op, uint64_t off, const void *buf, uint64_t len, int rc), void *ctx);
#define HV_FLUSH_NEVER (-1)     /* hv_disk_flush was never called */
#define HV_FLUSH_OK 0           /* a sync was done and succeeded */
#define HV_FLUSH_FAILED 1       /* the sync failed */
#define HV_FLUSH_SKIPPED 2      /* nothing was synced: read-only disk, or HV_FLUSH knob 1 */

int hv_disk_open(HvDisk *d, const char *path, uint64_t offset, int readonly);
/* A copy-on-write disk: `base` is only ever read, every guest write goes to the existing `overlay` (made by hv_cow_create). Same read/write/flush/stats calls as any other HvDisk.
   Refuses (-1, errno ESTALE) an overlay whose base changed since it was made. The plain hv_disk_open path is untouched by this. */
int hv_disk_open_cow(HvDisk *d, const char *base, const char *overlay, uint64_t offset);
/* The same from descriptors (ownership passes; see hv_cow_open_fds). */
int hv_disk_open_cow_fds(HvDisk *d, int base_fd, int overlay_fd, int lock_fd, uint64_t offset);
void hv_disk_close(HvDisk *d);
/* One vectored host I/O for the `n` buffers, which together cover the contiguous disk range starting at `off` (virtio-blk: all segments of one guest request). Same checks, results and counters
   as hv_disk_read/hv_disk_write, but write_calls/read_calls count ONE call for the whole vector. Partial transfers and EINTR are continued; more than the per-call iovec limit is split. When a
   trace observer is installed the call falls back to one hv_disk_read/write per buffer, so the observer sees exactly what it saw before. 0, or -1 on error / past the end. */
int hv_disk_readv(HvDisk *d, uint64_t off, const struct iovec *iov, int n);
int hv_disk_writev(HvDisk *d, uint64_t off, const struct iovec *iov, int n);
/* Test seam for the host calls under hv_disk_* (fault and EINTR injection). NULL restores libc. A NULL member keeps the libc call. max_iov > 0 lowers the per-call iovec chunk (default min(IOV_MAX, 64)). Not thread-safe against running I/O: set it while the disks are idle. */
typedef struct HvDiskSys {
    ssize_t (*pread)(int, void *, size_t, off_t);
    ssize_t (*pwrite)(int, const void *, size_t, off_t);
    ssize_t (*preadv)(int, const struct iovec *, int, off_t);
    ssize_t (*pwritev)(int, const struct iovec *, int, off_t);
    int max_iov;
} HvDiskSys;
void hv_disk_set_sys(const HvDiskSys *sys);
/* Return 0, or -1 on an I/O error or an access past the end. */
int hv_disk_read(HvDisk *d, uint64_t off, void *buf, uint64_t len);
int hv_disk_write(HvDisk *d, uint64_t off, const void *buf, uint64_t len);
int hv_disk_flush(HvDisk *d);
/* How many writes the guest's devices asked for since the disk was opened (any thread). */
void hv_disk_write_stats(const HvDisk *d, uint64_t *calls, uint64_t *refused);
/* Counters of one disk, for the runner's log. COUNTS and file metadata only: the file's contents are never read or hashed here. A write that the host accepted (pwrite) and a flush that returned success
   say what the HOST did with the file; they do not say that the guest's boot device kept anything. */
typedef struct HvDiskStats {
    uint64_t write_calls, write_refused, write_failed, write_bytes;
    uint64_t flush_calls, flush_failed;
    int flush_last;               /* HV_FLUSH_* */
    int cow;                      /* 1: copy-on-write disk; file_size/mtime_s are then the BASE's, and the three fields below describe the overlay */
    uint64_t cow_blocks_written, cow_block_size, cow_overlay_alloc;   /* overlay blocks the guest wrote (incl. unflushed); st_blocks*512 of the overlay file */
    uint64_t read_calls, read_syscalls, write_syscalls, vec_reqs;   /* syscalls per request = (write_syscalls+read_syscalls) / requests; for a copy-on-write disk the syscalls include the overlay's data I/O and the base reads of read-modify-write */
    uint64_t file_size, mtime_s;  /* fstat of the backing file (whole file, including any hidden offset); 0 when unknown */
} HvDiskStats;
void hv_disk_stats(const HvDisk *d, HvDiskStats *s);

#endif
