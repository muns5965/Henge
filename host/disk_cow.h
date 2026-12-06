#ifndef HENGEVM_DISK_COW_H
#define HENGEVM_DISK_COW_H

#include <stdint.h>
#include <sys/uio.h>

/* Copy-on-write layer under HvDisk (host/disk.c). A read-only BASE raw image plus a sparse OVERLAY file that holds only the blocks the guest wrote.
   Nothing here touches the base except to read it: it is opened O_RDONLY, and its size and mtime are recorded in the overlay header and checked on every open,
   so a base that changed (for example because it was booted directly) is refused instead of silently giving a mixed disk.
   A block the guest wrote is tracked in an explicit bitmap, so a block overwritten with zeros is not the same thing as a block never written.
   Overlay layout: 4 KiB header | bitmap (1 bit per block) | data area (sparse; block n lives at data_off + n * block_size, so there is no remap table).
   Durability: hv_cow_flush syncs the data area first and only then writes and syncs the bitmap, so a bit on disk always has its data behind it; a crash between two flushes
   leaves some unflushed blocks reading as the base, the same freedom a normal disk has for unflushed writes.
   Errors set errno: ESTALE base changed since the overlay was made (size, mtime, hidden offset or the 3-sample content fingerprint), EINVAL bad or foreign overlay header or overlay path is the base itself (same inode: symlink, hard link),
   EEXIST create refused on an existing file, EWOULDBLOCK the overlay is already open (flock, any process). A flush also re-checks the base's size and mtime and fails with ESTALE if it changed while the disk was open.
   create builds the overlay under "<overlay>.new", syncs it and puts it in place with link/rename, so replacing (force=1) never truncates the old overlay and a failure leaves it as it was. */

#define HV_COW_BLOCK (64u * 1024u)

typedef struct HvCow HvCow;

/* Make a new empty overlay for `base` (visible bytes = base size - offset). force=0 refuses to replace an existing overlay file; force=1 replaces it (a reset to the base state).
   Returns 0 or -1. The base is only stat'ed. */
int hv_cow_create(const char *base, const char *overlay, uint64_t offset, int force);
/* Open base (read-only) and an existing overlay (read-write). Returns 0 and fills *out, or -1. */
int hv_cow_open(HvCow **out, const char *base, const char *overlay, uint64_t offset);
/* The same from descriptors the caller already checked (host/clone_dir.h keeps verified files open and hands out descriptors, not paths): base read-only, overlay read-write, lock file read-write.
   Ownership of all three passes to this call (closed on failure; hv_cow_close closes them). The lock file is flocked here; the same errno values as hv_cow_open. */
int hv_cow_open_fds(HvCow **out, int base_fd, int overlay_fd, int lock_fd, uint64_t offset);
void hv_cow_close(HvCow *c);

uint64_t hv_cow_size(const HvCow *c);              /* bytes visible to the guest */
int hv_cow_base_fd(const HvCow *c);                /* the base's read-only descriptor (for fstat only) */
int hv_cow_read(HvCow *c, uint64_t off, void *buf, uint64_t len);          /* 0, or -1 on error / past the end */
int hv_cow_write(HvCow *c, uint64_t off, const void *buf, uint64_t len);   /* 0, or -1 on error / past the end */
/* The same for one contiguous range given as `n` buffers (struct iovec, <sys/uio.h>): runs of blocks from the same source go in one preadv; the data of consecutive blocks goes in one pwritev, and
   the bits are set only after the data of their run is written (the order of hv_cow_write, batched). Edge blocks that are only partly written and not yet owned are still read-modify-write. */
int hv_cow_readv(HvCow *c, uint64_t off, const struct iovec *iov, int n);
int hv_cow_writev(HvCow *c, uint64_t off, const struct iovec *iov, int n);
int hv_cow_flush(HvCow *c);                        /* data, then bitmap, each synced; 0 or -1 */

typedef struct HvCowInfo {
    int overlay_fd_locked;                               /* always 1 for an open disk (flock held) */
    uint64_t block_size, blocks_total, blocks_written;   /* blocks_written: bits set (including unflushed ones) */
    uint64_t sys_reads, sys_writes;                      /* pread/preadv and pwrite/pwritev calls made for guest data (not flush/open) */
    uint64_t overlay_bytes_allocated;                    /* st_blocks * 512 of the overlay file; 0 when unknown */
} HvCowInfo;
void hv_cow_info(HvCow *c, HvCowInfo *i);

#endif
