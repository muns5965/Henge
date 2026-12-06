/* core/hv_wbguard.h - write-back guard: lets a reader copy a guest surface OUTSIDE the device lock and know whether the library's write-back touched guest memory
   while it copied. Header-only, C11, portable (the engine and tests/test_lock_narrow.c use the same code).

   The problem it solves (tearing of the frame pump's narrow path): the GPU write-back (libapplegfx-vulkan's shell.write_memory calls, 16 KiB at a time, many calls for one
   surface) runs on the thread that holds the library lock (lagfx_mu); the frame pump copies the surface without dev_mu. A bare generation counter that only counts finished
   writes cannot tell "a write-back group is half done" from "done", so the guard works at the granularity of the library entry (one drain / one poll = one critical section of
   lagfx_mu, which is the unit the library writes a frame back in):
     - writer side (the shell's write_memory callback, single writer by construction: it always runs with lagfx_mu held): hv_wbg_write(len) BEFORE the bytes are stored. The first
       bulk write (len >= HV_WBG_BULK; stamp cells, ring words and info replies are small) of a critical section makes seq ODD ("a write-back group is open"); hv_wbg_section_end()
       is called at the outermost release of lagfx_mu, still holding it, and makes seq EVEN again (release store).
     - reader side: hv_wbg_read_begin() fails while seq is odd; otherwise it returns the even seq it saw. After the copy hv_wbg_read_end() (acquire fence, relaxed reload) says whether
       seq is unchanged. Unchanged means: no write-back group was open at the start, none was opened during the copy (a group that opens and closes inside the copy changes seq by 2).
       The caller copies into a PRIVATE buffer and publishes it only on success, so a failed validation leaves every shared buffer untouched.
   This is the classic seqlock (Boehm, "Can seqlocks get along with programming language memory models?"): the data reads are plain memcpy, racing with the writer's memcpy by
   design; a torn read is detected, never used. (ThreadSanitizer reports that race; tests skip it under TSan.)
   What it does NOT cover: writes made by the guest's own CPUs (not the library) into the same pages. Those cannot be excluded by any host-side guard; a surface the guest
   rewrites while the host copies it can still be torn. Memory-order requirements: the writer must be exactly one thread at a time. */
#ifndef HV_WBGUARD_H
#define HV_WBGUARD_H
#include <stdatomic.h>
#include <stdint.h>

#define HV_WBG_BULK 4096u   /* a write of at least this many bytes opens a group (a 16 KiB page of surface data does; a 4-byte stamp does not) */

typedef struct {
    _Atomic uint64_t seq;          /* even: no group open; odd: a group is open */
    _Atomic uint64_t groups;       /* groups opened (statistics) */
    _Atomic uint64_t rd_ok;        /* reader validations that succeeded */
    _Atomic uint64_t rd_open;      /* reader refused at the start: a group was open */
    _Atomic uint64_t rd_torn;      /* reader's copy overlapped a group: discarded */
} HvWbGuard;

static inline void hv_wbg_init(HvWbGuard *g) {
    atomic_store(&g->seq, 0); atomic_store(&g->groups, 0); atomic_store(&g->rd_ok, 0); atomic_store(&g->rd_open, 0); atomic_store(&g->rd_torn, 0);
}
/* writer: call before storing `len` bytes into guest memory. */
static inline void hv_wbg_write(HvWbGuard *g, uint64_t len) {
    if (!g || len < HV_WBG_BULK) return;
    uint64_t s = atomic_load_explicit(&g->seq, memory_order_relaxed);
    if (s & 1u) return;                                   /* already open in this critical section */
    /* an acq_rel read-modify-write: the odd value is visible before any of the data stores that follow (acquire half: they cannot move above it). No standalone fence: gcc's ThreadSanitizer rejects them. */
    atomic_fetch_add_explicit(&g->seq, 1, memory_order_acq_rel);
    atomic_fetch_add_explicit(&g->groups, 1, memory_order_relaxed);
}
/* writer: the outermost release of lagfx_mu, still holding it. */
static inline void hv_wbg_section_end(HvWbGuard *g) {
    if (!g) return;
    uint64_t s = atomic_load_explicit(&g->seq, memory_order_relaxed);
    if (s & 1u) atomic_store_explicit(&g->seq, s + 1, memory_order_release);   /* every data store of the group is visible before the even value */
}
/* reader: 1 and *s0 set if a copy may start. */
static inline int hv_wbg_read_begin(HvWbGuard *g, uint64_t *s0) {
    if (!g) { *s0 = 0; return 1; }
    uint64_t s = atomic_load_explicit(&g->seq, memory_order_acquire);
    if (s & 1u) { atomic_fetch_add_explicit(&g->rd_open, 1, memory_order_relaxed); return 0; }
    *s0 = s;
    return 1;
}
/* reader: 1 if nothing wrote during the copy that began with read_begin(*s0). */
static inline int hv_wbg_read_end(HvWbGuard *g, uint64_t s0) {
    if (!g) return 1;
    /* fetch_add(0, release): every data load above is complete before this read of seq (Boehm's "seqlock reader without a fence": a release RMW that changes nothing). */
    if (atomic_fetch_add_explicit(&g->seq, 0, memory_order_release) == s0) { atomic_fetch_add_explicit(&g->rd_ok, 1, memory_order_relaxed); return 1; }
    atomic_fetch_add_explicit(&g->rd_torn, 1, memory_order_relaxed);
    return 0;
}
#endif
