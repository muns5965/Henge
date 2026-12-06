#ifndef HENGEVM_VIRTIO_BLK_H
#define HENGEVM_VIRTIO_BLK_H

#include "disk.h"
#include "virtio.h"

#include <pthread.h>

/* virtio-blk. The vmapple variant (QEMU's vmapple-virtio-blk-pci) uses Apple's
   PCI IDs and puts its role in the max_secure_erase_sectors config field. */
enum { HV_VBLK_PLAIN = 0, HV_VBLK_ROOT = 1, HV_VBLK_AUX = 2 };

/* Requests run on a worker thread, like a real controller doing DMA, so the
   CPU thread never waits on the host disk. The CPU thread takes requests off
   the virtqueue (notify) and publishes completions and the interrupt
   (hv_virtio_blk_poll, from the board's tick); the worker only touches the
   disk, guest buffers and these indices. */
#define HV_VBLK_RING 256

typedef struct HvVblkReq {
    HvVirtqElem e;
    int q;
    uint32_t written;
    uint64_t t_submit_ns; /* CLOCK_MONOTONIC ns when the CPU thread handed it to the workers (completion latency start; statistics only) */
    int done;            /* a worker finished it (CPU thread pushes it) */
    int pushed;          /* in the used ring (the slot is free once all before it are too) */
} HvVblkReq;

#define HV_VBLK_WORKERS 4 /* requests in flight at once: the guest queues many, and each waits on the host disk */

/* Per-device performance counters (host/g7_perf.h reads them every 10 s). All are written with relaxed atomic adds by the workers and read with relaxed loads: they are counters / clock
   measurements only and never influence a request. guest_* = what the guest asked for (counted when the request starts being handled, even if it later fails). io_ns = time inside the
   host data I/O of T_IN/T_OUT requests (pread/pwrite family). service_ns = whole handle() time of every request (incl. flushes). latency_ns = from the CPU thread handing the request over to the
   worker having finished handling it (queue wait + service; it does NOT include the used-ring publication or the guest's interrupt latency). *_max_ns are the largest single values since start. */
typedef struct HvBlkPerf {
    uint64_t guest_requests, guest_segments, guest_read_bytes, guest_write_bytes, flush_requests;
    uint64_t io_ns, service_ns, service_max_ns, latency_ns, latency_max_ns, completed;
} HvBlkPerf;

typedef struct HvVirtioBlk {
    HvVirtio vio;
    HvDisk *disk;
    uint64_t requests, errors;
    HvVblkReq *ring;
    uint32_t submitted;  /* CPU thread: requests handed to the worker */
    uint32_t completed;  /* workers: requests done (in any order) */
    uint32_t claimed;    /* workers: requests taken (under mu) */
    int inflight;        /* taken, not done */
    int fence;           /* a flush or barrier waits for everything before it: nothing else is taken meanwhile */
    pthread_cond_t done_cv;
    uint32_t published;  /* CPU thread: completions pushed to the used ring */
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t worker[HV_VBLK_WORKERS];
    int vectored;        /* 1: one hv_disk_readv/writev per request; 0: one call per descriptor segment (the earlier behaviour) */
    uint64_t io_reqs;    /* T_IN/T_OUT requests handled (atomic) */
    HvBlkPerf perf;      /* see HvBlkPerf; relaxed atomics */
    int stopping, workers_started, workers_exited, stop_failed;
} HvVirtioBlk;

HvVirtioBlk *hv_virtio_blk_create(HvMachine *m, HvPcie *bus, HvDisk *disk, int apple_variant);
/* CPU thread: publish finished requests and raise the interrupt. */
void hv_virtio_blk_poll(HvVirtioBlk *b);
/* Choose the host I/O shape per request (default: HV_BLK_VECTORED_DEFAULT, or the HV_BLK_VECTORED env at create). Set while the disk is idle. */
void hv_virtio_blk_set_vectored(HvVirtioBlk *b, int on);
/* Process-wide choice for disks created after the call (0 = per-segment path, 1 = vectored, -1 = leave the compiled default). Call before the machine exists. */
void hv_virtio_blk_set_default_vectored(int on);
/* A consistent-enough copy of the performance counters (each field a relaxed load; fields may be from slightly different instants). NULL b: all zero. */
void hv_virtio_blk_perf(const HvVirtioBlk *b, HvBlkPerf *out);
/* Tests: wait for the worker to finish everything submitted, then publish it. */
void hv_virtio_blk_drain(HvVirtioBlk *b);
/* After CPUs stop: finish submitted DMA and join workers before disk flush/free. */
/* 0, or -1 if a worker did not end within the time limit (not joined; a request may still be in flight). */
int hv_virtio_blk_stop(HvVirtioBlk *b);
int hv_virtio_blk_start(HvVirtioBlk *b);
int hv_virtio_blk_idle(HvVirtioBlk *b);
void hv_virtio_blk_destroy(HvVirtioBlk *b);

/* Disk-request counters, all devices together (read-only; for the G7 runner's watchdog): finished requests, requests in flight, age of the latest start (us, 0 if none), its virtio type (0 read, 1 write, 4 flush). */
void hv_vblk_diag(uint64_t *done, uint64_t *inflight, uint64_t *last_age_us, int *last_type);

#endif
