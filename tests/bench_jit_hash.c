/* Host benchmark (any CPU) of the translated-block hash through the product functions hv_block_hash / hv_block_find (core/machine.h)
   and the real HvMachine::hash table: chain lengths with address patterns like a guest's (kernel text walked in order, block starts
   a few instructions apart, user pages with the same offsets in many address spaces), against what a random hash would give, and the
   cost of a lookup that misses the per-CPU front cache. Only insertion (2 lines, as lookup() in dispatch.c does it) is repeated here.
   Host-only numbers: compare two builds on one machine. Build and run: tests/test_jit_host.sh bench_jit_hash [blocks=1200000] */
#include "machine.h"
#include "test_jit_host.h"
#include <math.h>

void hv_debug_el0_in_kernel(HvCpu *cpu, const char *what) { (void)cpu; (void)what; } /* lives in dispatch.c, which this benchmark does not need */
uint64_t hv_diag_blocks(unsigned c) { (void)c; return 0; }
static HvMachine *m;
static HvBlock *pool;

static void fill(uint32_t n, int shape, uint64_t *seed) {
    memset(m->hash, 0, sizeof m->hash);
    uint64_t va = 0xfffffe0010000000ull, pa0 = 0x800000000ull;
    uint32_t user_blocks = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t pa;
        uint32_t flags = 1 | 4;
        if (shape == 0) { /* kernel text in order: block starts 1..16 instructions apart */
            *seed ^= *seed << 13, *seed ^= *seed >> 7, *seed ^= *seed << 17;
            va += 4 * (1 + (*seed & 15));
            pa = pa0 + (va & 0xffffffffull);
        } else if (shape == 1) { /* user code: 200 pages mapped in 5000 address spaces' worth of VAs, same PA pages, offsets distinct */
            uint32_t pg = i % 200, off = (i / 200) % 4096;
            va = 0x100000000ull + (uint64_t)pg * 0x4000 + (uint64_t)off * 4 % 0x4000 + (uint64_t)(i / (200 * 4096)) * 0x10000000ull;
            pa = pa0 + (uint64_t)((pg * 7) % 4096) * 0x4000 + (va & 0x3fff);
            flags = 0;
            user_blocks++;
        } else if (shape == 3) { /* the same physical code mapped at 64 VAs 16 MiB apart (shared library / kernel alias / many processes): VA bits 24..29 differ, PA and offset equal */
            uint32_t per = n / 64 ? n / 64 : 1, k = i % per, alias = (i / per) % 64;
            va = 0x100000000ull + (uint64_t)alias * 0x1000000ull + (uint64_t)k * 8;
            pa = pa0 + (uint64_t)k * 8;
            flags = 0;
        } else if (shape == 4) { /* 4 VAs 2 GiB apart (VA bits 31..32), and kernel/user halves of the same PA: high VA bits only */
            uint32_t per = n / 8 ? n / 8 : 1, k = i % per, alias = (i / per) % 8;
            va = (alias & 1 ? 0xfffffe0000000000ull : 0x100000000ull) + (uint64_t)(alias >> 1) * 0x80000000ull + (uint64_t)k * 8;
            pa = pa0 + (uint64_t)k * 8;
            flags = alias & 1 ? 1 : 0;
        } else { /* random */
            *seed ^= *seed << 13, *seed ^= *seed >> 7, *seed ^= *seed << 17;
            va = (*seed & 0xfffffffffffcull);
            pa = (*seed >> 3) & 0xfffffffffcull;
            flags = (uint32_t)(*seed >> 60) & 15;
        }
        HvBlock *b = &pool[i];
        b->va = va, b->pa = pa, b->flags = flags, b->gen = 0;
        uint32_t h = hv_block_hash(va, pa, flags);
        b->next = m->hash[h];
        m->hash[h] = b;
    }
}

static void stats(uint32_t n, const char *name) {
    uint64_t used = 0, maxlen = 0, sumsq = 0;
    for (uint32_t h = 0; h < HV_BLOCK_HASH; h++) {
        uint64_t len = 0;
        for (HvBlock *b = m->hash[h]; b; b = b->next) len++;
        used += len != 0, sumsq += len * len;
        if (len > maxlen) maxlen = len;
    }
    double alpha = (double)n / HV_BLOCK_HASH;
    /* mean chain walked by a hit at a random block: E[len^2]/n; for a random hash with load alpha: 1 + alpha (Poisson: E[L^2]/E[L] = 1 + alpha) */
    printf("  %-34s n=%8u load %.2f: buckets used %7llu (random: %7.0f), max chain %2llu, mean walk %.2f (random: %.2f)\n", name, n, alpha, (unsigned long long)used,
           HV_BLOCK_HASH * (1 - exp(-alpha)), (unsigned long long)maxlen, (double)sumsq / n, 1 + alpha);
}

int main(int argc, char **argv) {
    uint32_t n = argc > 1 ? (uint32_t)atoi(argv[1]) : 1200000;
    m = (HvMachine *)calloc(1, sizeof *m);
    pool = (HvBlock *)calloc(n, sizeof *pool);
    uint64_t seed = 88172645463325252ull;
    printf("block hash: %d buckets (%zu MiB of pointers)\n", HV_BLOCK_HASH, sizeof m->hash >> 20);
    static const char *names[] = {"kernel text in order, 1-16 insns", "user pages, same offsets, many spaces", "random VA/PA/flags", "PA aliased at 64 VAs, 16 MiB apart", "PA aliased: VA bits 31-32, halves"};
    for (int shape = 0; shape < 5; shape++) {
        fill(n, shape, &seed);
        stats(n, names[shape]);
        /* hit cost: look every block up through hv_block_find in an order unrelated to insertion (miss of the front cache) */
        uint32_t *order = (uint32_t *)malloc(sizeof(uint32_t) * n);
        for (uint32_t i = 0; i < n; i++) order[i] = i;
        for (uint32_t i = n - 1; i > 0; i--) { seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17; uint32_t j = (uint32_t)(seed % (i + 1)); uint32_t t = order[i]; order[i] = order[j]; order[j] = t; }
        double best = 1e30;
        uint64_t sink = 0;
        for (int rep = 0; rep < 5; rep++) {
            struct timespec c0, c1;
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c0);
            for (uint32_t i = 0; i < n; i++) {
                HvBlock *b = &pool[order[i]];
                HvBlock *f = hv_block_find(m, hv_block_hash(b->va, b->pa, b->flags), b->va, b->pa, b->flags, b->gen);
                sink += (uint64_t)(uintptr_t)f;
            }
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c1);
            double ns = ((double)(c1.tv_sec - c0.tv_sec) * 1e9 + (double)(c1.tv_nsec - c0.tv_nsec)) / n;
            if (ns < best) best = ns;
        }
        printf("     find (random order, cold caches): best %.1f ns/lookup%s\n", best, sink ? "" : " ");
        free(order);
    }
    return 0;
}
