/* hv_jit_release (host/jit_region.c, audit D65): the dead code region's pages go back to the system.
   Runs on any Linux host (x86 too): no generated code is executed, only the memfd split mapping is written, released and read.
   Prints the process's own resident/shared numbers (host/g7_mem.h) before and after, so the effect is a measured host number, not a claim about a phone.
   Does NOT prove: that the engine's flush calls it correctly (the engine does not run here), that a phone's kernel treats the freed pages as hoped, or any speed effect. */
#define _GNU_SOURCE
#include "../host/jit_region.h"
#include "../host/g7_mem.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Pages of [p, p+len) that are in memory (mincore on the shared mapping reports shmem pages in the page cache). */
static size_t resident(const void *p, size_t len) {
    long pg = sysconf(_SC_PAGESIZE);
    size_t n = (len + pg - 1) / pg, hit = 0;
    unsigned char *v = malloc(n);
    if (mincore((void *)p, len, v) != 0) { free(v); return (size_t)-1; }
    for (size_t i = 0; i < n; i++) hit += v[i] & 1;
    free(v);
    return hit * (size_t)pg;
}
static uint64_t shmem_kb(void) { HvG7Mem m; hv_g7m_sample(&m); return m.shmem_kb; }

int main(void) {
    const size_t MB = 1u << 20, bytes = 64 * MB, words = bytes / 4;
    long pg = sysconf(_SC_PAGESIZE);
    HvJitRegion r;
    CHECK(hv_jit_region_open(&r, bytes) == 0, "open");
    if (fails) return 1;
    uint8_t *rw = (uint8_t *)r.base + r.rw_diff;
    CHECK(r.rw_diff != 0, "split mapping expected");
    uint64_t s0 = shmem_kb();
    for (size_t i = 0; i < words; i++) ((uint32_t *)rw)[i] = 0xA5A5A5A5u ^ (uint32_t)i;
    uint64_t s1 = shmem_kb();
    size_t res_full = resident(rw, bytes);
    CHECK(res_full == bytes, "all pages should be resident after the fill (%zu of %zu)", res_full, bytes);

    /* 1. Release a deliberately unaligned range: words [3, words - 5). Only whole pages inside it may go. */
    long got = hv_jit_release(&r, 3, words - 5);
    size_t first = ((3 * 4 + pg - 1) / pg) * pg, last = ((words - 5) * 4) / pg * pg;
    CHECK(got == (long)(last - first), "released %ld, expected %zu", got, last - first);
    uint64_t s2 = shmem_kb();
    CHECK(resident(rw, bytes) == bytes - (last - first), "resident after release %zu, expected %zu", resident(rw, bytes), bytes - (last - first));
    /* boundary pages untouched, released pages read zero through BOTH views */
    CHECK(((uint32_t *)rw)[0] == (0xA5A5A5A5u ^ 0), "word 0 (first, partial page) changed");
    CHECK(((uint32_t *)rw)[words - 1] == (0xA5A5A5A5u ^ (uint32_t)(words - 1)), "last word changed");
    const uint32_t *rx = (const uint32_t *)(const void *)r.base;
    size_t fw = first / 4, lw = last / 4;
    CHECK(((uint32_t *)rw)[fw] == 0 && ((uint32_t *)rw)[lw - 1] == 0 && ((uint32_t *)rw)[(fw + lw) / 2] == 0, "RW view of the released range is not zero");
    CHECK(rx[fw] == 0 && rx[lw - 1] == 0 && rx[(fw + lw) / 2] == 0, "RX view of the released range is not zero");
    CHECK(rx[fw - 1] == (0xA5A5A5A5u ^ (uint32_t)(fw - 1)) && rx[lw] == (0xA5A5A5A5u ^ (uint32_t)lw), "RX view next to the released range changed");

    /* 2. Rewriting works and both views see it (a fresh page is allocated on write). */
    uint32_t *at = r.base + fw;
    static const uint32_t body[4] = {0xd2800540, 0xd65f03c0, 1, 2};
    hv_jit_write(&r, at, body, sizeof body);
    CHECK(((uint32_t *)rw)[fw + 1] == 0xd65f03c0 && rx[fw] == 0xd2800540, "rewrite after release not visible");

    /* 3. Ranges that release nothing. */
    CHECK(hv_jit_release(&r, 0, 0) == 0, "empty range");
    CHECK(hv_jit_release(&r, 5, 5 + (size_t)pg / 8) == 0, "sub-page range");
    CHECK(hv_jit_release(&r, words + 10, words + 20) == 0, "range past the end");
    long again = hv_jit_release(&r, fw + 4, lw);      /* already-released pages: nothing left in memory, the call still succeeds */
    CHECK(again >= 0, "second release over holes failed (%ld)", again);

    /* 4. Whole region, past-capacity clamp. */
    long all = hv_jit_release(&r, 0, words * 4);
    CHECK(all == (long)bytes, "whole-region release %ld", all);
    CHECK(resident(rw, bytes) == 0, "pages still resident after the whole release: %zu", resident(rw, bytes));
    uint64_t s3 = shmem_kb();

    printf("shmem (RssShmem of this process, both views counted): start %lluMiB, after fill %lluMiB, after partial release %lluMiB, after whole release %lluMiB\n",
           (unsigned long long)(s0 >> 10), (unsigned long long)(s1 >> 10), (unsigned long long)(s2 >> 10), (unsigned long long)(s3 >> 10));
    CHECK(s1 >= s0 + 60 * 1024, "fill did not show in RssShmem");
    CHECK(s3 + 60 * 1024 <= s1, "whole release did not show in RssShmem (%llu -> %llu kB)", (unsigned long long)s1, (unsigned long long)s3);
    hv_jit_region_close(&r);

    /* 5. A region this file did not map (attach): never touched. */
    void *mem = mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    HvJitRegion a;
    CHECK(hv_jit_region_attach(&a, mem, mem, 1 << 20) == 0, "attach");
    ((uint32_t *)mem)[100] = 7;
    CHECK(hv_jit_release(&a, 0, a.capacity) == 0 && ((uint32_t *)mem)[100] == 7, "attached region must not be released");
    munmap(mem, 1 << 20);

    printf(fails ? "JITREL FAIL (%d)\n" : "JITREL OK\n", fails);
    return fails != 0;
}
