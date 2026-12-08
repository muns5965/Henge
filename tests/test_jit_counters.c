/* Host test (any CPU) of the g7-jit4 retranslation counters: (1) the classification logic in core/jitstats.h against a
   ground-truth set, with the approximate bitmaps' false-positive rate measured; (2) the same counters as the dispatcher's real
   lookup() fills them (core/dispatch.c is #included), across a full flush and a change of state flags, with the exact seen-set on.
   Build and run: tests/test_jit_host.sh test_jit_counters */
#include <stdlib.h>
#include "../core/dispatch.c"
#include "test_jit_host.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ground truth: sorted-array sets of 64-bit keys */
typedef struct { uint64_t *k; size_t n, cap; } Set;
static int set_has(const Set *s, uint64_t key) {
    size_t lo = 0, hi = s->n;
    while (lo < hi) { size_t mid = (lo + hi) / 2; if (s->k[mid] < key) lo = mid + 1; else hi = mid; }
    return lo < s->n && s->k[lo] == key;
}
static void set_add(Set *s, uint64_t key) {
    size_t lo = 0, hi = s->n;
    while (lo < hi) { size_t mid = (lo + hi) / 2; if (s->k[mid] < key) lo = mid + 1; else hi = mid; }
    if (lo < s->n && s->k[lo] == key) return;
    if (s->n == s->cap) { s->cap = s->cap ? s->cap * 2 : 1024; s->k = (uint64_t *)realloc(s->k, s->cap * 8); }
    memmove(&s->k[lo + 1], &s->k[lo], (s->n - lo) * 8);
    s->k[lo] = key;
    s->n++;
}
static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static void t_classify(void) {
    /* An event stream over a small universe so every class happens: VAs from 4096 words, PAs from 3 pages, flags 0..3 */
    static uint64_t *bm_va, *bm_vapa, *bm_pa, *bm_vax;
    bm_vax = (uint64_t *)calloc(HV_JSTAT_BITMAP_WORDS, 8);
    bm_va = (uint64_t *)calloc(HV_JSTAT_BITMAP_WORDS, 8), bm_vapa = (uint64_t *)calloc(HV_JSTAT_BITMAP_WORDS, 8), bm_pa = (uint64_t *)calloc(HV_JSTAT_BITMAP_WORDS, 8);
    Set s_va = {0}, s_vapa = {0}, s_pa = {0};
    uint64_t got[HV_JCLASS_N] = {0}, want[HV_JCLASS_N] = {0}, old_again_va = 0, true_again_va = 0;
    for (int i = 0; i < 200000; i++) {
        uint64_t vi = rnd() % 4096, pi = rnd() % 3;
        uint64_t va = 0xfffffe0010000000ull + vi * 4, pa = 0x800000000ull + pi * 0x4000 + (va & 0x3fff);
        uint32_t fl = (uint32_t)(rnd() % 4);
        int a_va = hv_jstat_bitmap_test_set(bm_va, hv_jstat_hash_va(va, fl));
        int a_vapa = hv_jstat_bitmap_test_set(bm_vapa, hv_jstat_hash_vapa(va, pa, fl));
        int a_pa = hv_jstat_bitmap_test_set(bm_pa, hv_jstat_hash_vapa_nf(va, pa));
        got[hv_jstat_classify(hv_jstat_bitmap_test_set(bm_vax, hv_jstat_hash_va_x(va, fl)), a_vapa, a_pa)]++;
        old_again_va += (uint64_t)a_va;
        uint64_t k_va = vi * 4 + fl, k_vapa = (vi * 3 + pi) * 4 + fl, k_pa = vi * 3 + pi; /* distinct keys of the same three kinds */
        int t_va = set_has(&s_va, k_va), t_vapa = set_has(&s_vapa, k_vapa), t_pa = set_has(&s_pa, k_pa);
        set_add(&s_va, k_va), set_add(&s_vapa, k_vapa), set_add(&s_pa, k_pa);
        want[hv_jstat_classify(t_va, t_vapa, t_pa)]++;
        true_again_va += (uint64_t)t_va;
    }
    printf("classes over 200000 translations of a small universe: new %llu/%llu, again %llu/%llu, flags-only %llu/%llu, other-PA %llu/%llu (bitmap / ground truth)\n",
           (unsigned long long)got[0], (unsigned long long)want[0], (unsigned long long)got[1], (unsigned long long)want[1], (unsigned long long)got[2],
           (unsigned long long)want[2], (unsigned long long)got[3], (unsigned long long)want[3]);
    printf("  the old (VA, flags) hash says 'seen' %llu times, the truth is %llu: it conflates blocks 4/8 bytes apart under different flags (kept as is, see jitstats.h)\n",
           (unsigned long long)old_again_va, (unsigned long long)true_again_va);
    CHECK(old_again_va > true_again_va, "(documenting) the old hash over-reports");
    for (int c = 0; c < HV_JCLASS_N; c++) CHECK((got[c] > want[c] ? got[c] - want[c] : want[c] - got[c]) <= 100, "class %d: bitmap %llu truth %llu (approximate bitmaps: a few hash collisions in 2^24 bits are expected)", c, (unsigned long long)got[c], (unsigned long long)want[c]);
    CHECK(want[HV_JCLASS_FLAGS_ONLY] > 0 && want[HV_JCLASS_OTHER_PA] > 0 && want[HV_JCLASS_AGAIN] > 0, "the stream exercises every class");
    /* exclusivity and order on the truth table */
    CHECK(hv_jstat_classify(1, 1, 1) == HV_JCLASS_AGAIN && hv_jstat_classify(1, 0, 1) == HV_JCLASS_FLAGS_ONLY && hv_jstat_classify(1, 0, 0) == HV_JCLASS_OTHER_PA &&
          hv_jstat_classify(0, 0, 1) == HV_JCLASS_FLAGS_ONLY && hv_jstat_classify(0, 0, 0) == HV_JCLASS_NEW, "truth table");
    CHECK(hv_jstat_hash_vapa_nf(~0ull, ~0ull) < (1u << HV_JSTAT_BITMAP_BITS), "hash inside the bitmap");
    free(bm_vax), free(bm_va), free(bm_vapa), free(bm_pa), free(s_va.k), free(s_vapa.k), free(s_pa.k);
}

static TestVm vm;
#define M (vm.m)
#define CPU (&vm.cpu[0])
static HvBlock *get_block(uint64_t va) {
    uint64_t pa;
    uint32_t avail;
    HvLookupInfo li;
    const uint32_t *code = hv_mmu_fetch(CPU, va, &pa, &avail);
    return code ? lookup(CPU, va, pa, block_flags(CPU), code, avail, &li) : NULL;
}

static void t_dispatcher(void) {
    setenv("HV_STATS_EXACT", "64", 1); /* the exact seen-set, 64 thousand keys */
    M->stats_interval = 1;             /* the counters run only with --stats */
    uint64_t base = vm.ram_pa + 0x1000000;
    CPU->cpacr_el1 = 3ull << 20; /* FP/SIMD enabled: the reset value traps it, which is a state flag of its own */
    enum { N = 100 };
    for (int i = 0; i < N; i++) vm_word(&vm, base + (uint64_t)i * 0x40)[0] = A_NOP, vm_word(&vm, base + (uint64_t)i * 0x40)[1] = A_RET;
    uint64_t c0[HV_JCLASS_N];
    memcpy(c0, jstat_class, sizeof c0);
    for (int i = 0; i < N; i++) CHECK(get_block(base + (uint64_t)i * 0x40) != NULL, "translate");
    CHECK(jstat_class[HV_JCLASS_NEW] - c0[HV_JCLASS_NEW] == N, "100 new blocks counted new (%llu)", (unsigned long long)(jstat_class[HV_JCLASS_NEW] - c0[HV_JCLASS_NEW]));
    /* a full flush, then the same keys: 'same key again', with the exact set saying it was dropped by a flush (gap 1) */
    pthread_mutex_lock(&M->tr_mu);
    hv_flush_blocks(M);
    pthread_mutex_unlock(&M->tr_mu);
    for (int i = 0; i < N; i++) get_block(base + (uint64_t)i * 0x40);
    CHECK(jstat_class[HV_JCLASS_AGAIN] - c0[HV_JCLASS_AGAIN] == N, "after the flush %d blocks counted 'again' (%llu)", N, (unsigned long long)(jstat_class[HV_JCLASS_AGAIN] - c0[HV_JCLASS_AGAIN]));
    CHECK(M->stats.exact_again_same_gen == N && M->stats.exact_gap[1] == N, "exact set: %d again, page unchanged, one flush ago (%llu, gap1 %llu)", N, (unsigned long long)M->stats.exact_again_same_gen, (unsigned long long)M->stats.exact_gap[1]);
    /* FP/SIMD trapped (CPACR_EL1.FPEN = 0): the state flag changes, the code is the same */
    CPU->cpacr_el1 = 0;
    for (int i = 0; i < N; i++) get_block(base + (uint64_t)i * 0x40);
    CHECK(jstat_class[HV_JCLASS_FLAGS_ONLY] - c0[HV_JCLASS_FLAGS_ONLY] == N, "same code under other state flags counted as such (%llu)", (unsigned long long)(jstat_class[HV_JCLASS_FLAGS_ONLY] - c0[HV_JCLASS_FLAGS_ONLY]));
    /* the page is written: new generation, same key of VA/PA/flags */
    hv_invalidate_code(M, base);
    for (int i = 0; i < N; i++) get_block(base + (uint64_t)i * 0x40);
    CHECK(M->stats.exact_again_new_gen == N, "page changed: %d again with a new generation (%llu)", N, (unsigned long long)M->stats.exact_again_new_gen);
    /* lookup kinds: the translating path fills the front cache (like the hash-hit and duplicate paths), so the first revisit of a block
       just made is a front-cache hit, not a block-hash hit (it was a hash hit before the fill was added); with the front cache emptied
       it is a hash hit that fills it again */
    vm_word(&vm, base + 0x10000)[0] = A_NOP, vm_word(&vm, base + 0x10000)[1] = A_RET;
    get_block(base + 0x10000); /* made now */
    uint64_t j0 = lk_ct[0].jc_hit, h0 = lk_ct[0].hash_hit;
    get_block(base + 0x10000);
    CHECK(lk_ct[0].jc_hit == j0 + 1 && lk_ct[0].hash_hit == h0, "first revisit of a block just translated: front-cache hit (jc %llu->%llu, hash %llu->%llu)", (unsigned long long)j0, (unsigned long long)lk_ct[0].jc_hit, (unsigned long long)h0, (unsigned long long)lk_ct[0].hash_hit);
    get_block(base);
    CHECK(lk_ct[0].jc_hit == j0 + 2 && lk_ct[0].hash_hit == h0, "a block re-translated after the invalidation: front-cache hit too");
    memset(CPU->pc_state->jc, 0, sizeof CPU->pc_state->jc);
    get_block(base);
    CHECK(lk_ct[0].hash_hit == h0 + 1, "front cache emptied: block-hash hit");
    get_block(base);
    CHECK(lk_ct[0].jc_hit == j0 + 3 && lk_ct[0].hash_hit == h0 + 1, "and the hit refilled it");
    printf("dispatcher counters: new %llu, again %llu, flags-only %llu, other-PA %llu; exact: new %llu, again same-gen %llu new-gen %llu\n",
           (unsigned long long)jstat_class[0], (unsigned long long)jstat_class[1], (unsigned long long)jstat_class[2], (unsigned long long)jstat_class[3],
           (unsigned long long)M->stats.exact_new, (unsigned long long)M->stats.exact_again_same_gen, (unsigned long long)M->stats.exact_again_new_gen);
}

/* hv_block_hash: every VA bit counts (the old mix dropped bits 23..30, so one PA mapped at several VAs collided) */
static void t_hash(void) {
    static unsigned char seen[HV_BLOCK_HASH / 8];
    for (int bit = 2; bit < 56; bit++) {
        uint64_t va = 0x100000000ull + 0x1234 * 4;
        CHECK(hv_block_hash(va, 0x80001230, 1) != hv_block_hash(va ^ (1ull << bit), 0x80001230, 1) || bit == 63, "VA bit %d changes the bucket", bit);
    }
    int distinct = 0;
    for (int k = 0; k < 64; k++) {
        uint32_t h = hv_block_hash(0x100000000ull + (uint64_t)k * 0x1000000ull, 0x80001230, 0);
        CHECK(h < HV_BLOCK_HASH, "bucket in range");
        if (!(seen[h >> 3] >> (h & 7) & 1)) distinct++;
        seen[h >> 3] |= 1 << (h & 7);
    }
    CHECK(distinct >= 62, "one PA at 64 VAs 16 MiB apart: %d distinct buckets (old hash: 1)", distinct);
    CHECK(hv_block_hash(0x100000000ull, 0x80001230, 0) != hv_block_hash(0x100000000ull, 0x80001230, 1), "flags change the bucket");
}

int main(void) {
    t_hash();
    t_classify();
    if (test_vm_init(&vm, 0x80000000ull, 64ull << 20, 64, 1) != 0) { printf("init failed\n"); return 1; }
    hv_self = CPU;
    t_dispatcher();
    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
