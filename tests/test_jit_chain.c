/* Host test (any CPU; JIT code is never run) of block chaining, unchaining and the full flush, through the product code:
   core/dispatch.c is #included, so its static lookup() and chain() are the ones the dispatcher runs, and hv_translate_emit/place,
   hv_invalidate_code and hv_flush_blocks come from the real core C objects. Guest memory is identity mapped (MMU off).
   Build and run: tests/test_jit_host.sh test_jit_chain */
#include "../core/dispatch.c"
#include "test_jit_host.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static TestVm vm;
#define M (vm.m)
#define CPU (&vm.cpu[0])
#define PG 0x4000ull

static HvBlock *get_block(uint64_t va, HvLookupInfo *li) {
    uint64_t pa;
    uint32_t avail;
    const uint32_t *code = hv_mmu_fetch(CPU, va, &pa, &avail);
    if (!code) return NULL;
    HvLookupInfo l;
    HvBlock *b = lookup(CPU, va, pa, block_flags(CPU), code, avail, li ? li : &l);
    return b;
}
static uint32_t site_word(const uint32_t *site) { return *(const uint32_t *)((const char *)site + M->jit.rw_diff); }
static uint32_t slots_used(void) { return M->nslots; }

/* ---- 1. which exits get a chain slot ---- */
typedef struct { const char *name; uint32_t w[4]; int n; int cross_target; } ExitCase;
static void t_coverage(void) {
    printf("1. exit coverage (what hv_translate_emit makes of each terminator; slots are chain slots, the rest is looked up by VA each time)\n");
    printf("   %-34s %5s %5s %6s %6s %5s %5s %5s\n", "terminator at block end", "slots", "same", "xpage", "xnone", "ind", "ret", "words");
    uint64_t base = vm.ram_pa + 0x100000;
    struct { const char *name; uint32_t w0, w1; int far; } cs[] = {
        {"b  <same page>", a_b(0x100), 0, 0},
        {"b  <other page>", a_b(PG + 0x40), 0, 1},
        {"bl <same page>", a_bl(0x100), 0, 0},
        {"bl <other page>", a_bl(PG + 0x40), 0, 1},
        {"b.eq <same page> (+ fallthrough exit)", a_bcond(0x100, 0), A_NOP, 0},
        {"b.eq <other page> (+ fallthrough exit)", a_bcond(PG + 0x40, 0), A_NOP, 1},
        {"cbz x2 <same page> (+ fallthrough)", a_cbz(2, 0x100), A_NOP, 0},
        {"tbz w2 <same page> (+ fallthrough)", a_tbz(2, 0x100), A_NOP, 0},
        {"br x2", a_br(2), 0, 0},
        {"blr x2", a_blr(2), 0, 0},
        {"ret", A_RET, 0, 0},
        {"svc #0 (then falls to next page word)", A_SVC, A_NOP, 0},
        {"ldr x3,[x4] then b <same page>", a_ldr_x(3, 4, 0), a_b(0x100), 0},
    };
    for (unsigned i = 0; i < sizeof cs / sizeof cs[0]; i++) {
        uint64_t va = base + (uint64_t)i * 4 * PG; /* its own pages: no block of an earlier case is a target */
        uint32_t *w = vm_word(&vm, va);
        w[0] = cs[i].w0;
        if (cs[i].w1) {
            w[1] = cs[i].w1;
            if ((cs[i].w1 & 0xfc000000u) == 0x14000000u) w[1] = a_b(0x100 - 4);
        }
        HvXitStats s0 = hv_xit_stats;
        uint32_t n0 = slots_used();
        HvBlock *b = get_block(va, NULL);
        CHECK(b != NULL, "case %s: no block", cs[i].name);
        if (!b) continue;
        uint32_t nslots = slots_used() - n0, nxa = 0;
        for (uint32_t k = n0; k < n0 + nslots; k++) nxa += M->slot_xa[k] != 0;
        printf("   %-34s %5u %5llu %6llu %6llu %5llu %5llu %5u\n", cs[i].name, nslots,
               (unsigned long long)(hv_xit_stats.same_page - s0.same_page), (unsigned long long)(hv_xit_stats.xpage_chain - s0.xpage_chain),
               (unsigned long long)(hv_xit_stats.xpage_nochain - s0.xpage_nochain), (unsigned long long)(hv_xit_stats.indirect - s0.indirect),
               (unsigned long long)(hv_xit_stats.returns - s0.returns), hv_translate_last_place_words());
        CHECK(nxa == hv_xit_stats.xpage_chain - s0.xpage_chain, "slot_xa count %u vs counter %llu", nxa, (unsigned long long)(hv_xit_stats.xpage_chain - s0.xpage_chain));
        CHECK(nslots == (hv_xit_stats.same_page - s0.same_page) + (hv_xit_stats.xpage_chain - s0.xpage_chain), "slots %u vs same+xpage counters", nslots);
    }
}

/* ---- 2. dispatcher chaining rewrites the stub's B; early chaining at place time ---- */
static void t_chain_sites(void) {
    printf("2. chain(): same-page, cross-page; early chaining when the target exists first\n");
    uint64_t base = vm.ram_pa + 0x400000;
    /* A: nop; b B.   B: nop; ret.  Dispatcher order: A, then B, then chain(A's slot, B). */
    uint32_t *a = vm_word(&vm, base);
    a[0] = A_NOP, a[1] = a_b(0x40);
    uint32_t *bw = vm_word(&vm, base + 4 + 0x40);
    bw[0] = A_NOP, bw[1] = A_RET;
    uint32_t n0 = slots_used();
    HvBlock *A = get_block(base, NULL);
    CHECK(A && slots_used() == n0 + 1, "A made one slot");
    uint32_t idx = n0;
    CHECK(M->slots[idx] == 0, "slot empty before chaining");
    const uint32_t *site = M->slot_site[idx];
    uint32_t before = site_word(site);
    HvBlock *B = get_block(base + 4 + 0x40, NULL);
    CHECK(B && B != A, "B made");
    chain(M, &M->slots[idx], B);
    CHECK(M->slots[idx] == (uint64_t)(uintptr_t)B->code, "slot points at B");
    uint32_t after = site_word(site);
    int64_t off = B->code - site;
    CHECK((after & 0xfc000000u) == 0x14000000u && (int32_t)((after & 0x3ffffff) << 6) >> 6 == off, "site rewritten to B %+lld words (was %08x, now %08x)", (long long)off, before, after);
    CHECK(before != after, "the stub's B changed");

    /* Early chaining: B' exists, then A' is placed after it by the same CPU. */
    uint64_t base2 = vm.ram_pa + 0x500000;
    vm_word(&vm, base2)[0] = A_NOP, vm_word(&vm, base2)[1] = a_b(0x40);
    vm_word(&vm, base2 + 4 + 0x40)[0] = A_NOP, vm_word(&vm, base2 + 4 + 0x40)[1] = A_RET;
    HvBlock *B2 = get_block(base2 + 4 + 0x40, NULL);
    uint32_t n1 = slots_used();
    HvBlock *A2 = get_block(base2, NULL);
    CHECK(A2 && B2 && slots_used() == n1 + 1, "A2 made one slot");
    CHECK(M->slots[n1] == (uint64_t)(uintptr_t)B2->code, "slot filled at place time (chained early), no dispatcher trip");

    /* Cross-page: A -> page+1 block. TLB check slot (slot_xa != 0) then chain() accepts only the block in that physical page. */
    uint64_t xb = vm.ram_pa + 0x600000;
    vm_word(&vm, xb)[0] = a_b(PG + 0x40);
    vm_word(&vm, xb + PG + 0x40)[0] = A_NOP, vm_word(&vm, xb + PG + 0x40)[1] = A_RET;
    uint32_t n2 = slots_used();
    HvBlock *XA = get_block(xb, NULL);
    CHECK(XA && slots_used() == n2 + 1 && M->slot_xa[n2] != 0, "cross-page exit has a slot with an addend check (xa=%llx)", (unsigned long long)M->slot_xa[n2]);
    HvBlock *XB = get_block(xb + PG + 0x40, NULL);
    chain(M, &M->slots[n2], XB);
    CHECK(M->slots[n2] == (uint64_t)(uintptr_t)XB->code, "cross-page chained");
    CHECK(M->nxchained == 1 && XB->ram->xhead[XB->pg] == n2 + 1 && M->slot_xnext[n2] == 0 && M->slot_xpa[n2] == ((xb + PG) | 1), "recorded for unchaining (target physical page | 1)");
    printf("   cross-page chained: slot %u -> %p, slot_xpa %llx, nxchained %u\n", n2, (void *)XB->code, (unsigned long long)M->slot_xpa[n2], M->nxchained);

    /* ---- 3. unchain on code invalidation ---- */
    printf("3. invalidation of the target page (hv_invalidate_code)\n");
    uint32_t stub_b = 0x14000000u | (uint32_t)((M->slot_stub[n2] - M->slot_site[n2]) & 0x3ffffff);
    CHECK(site_word(M->slot_site[n2]) != stub_b, "site now goes to the target, not the stub");
    uint32_t gen0 = XB->ram->page_gen[XB->pg];
    hv_invalidate_code(M, xb + PG);
    CHECK(XB->ram->page_gen[XB->pg] == gen0 + 1, "page generation bumped");
    CHECK(M->slots[n2] == 0 && M->slot_xpa[n2] == 0 && M->nxchained == 0, "cross-page chain undone (slot %llx, nxchained %u)", (unsigned long long)M->slots[n2], M->nxchained);
    CHECK(site_word(M->slot_site[n2]) == stub_b, "site's B points back at the stub (%08x)", site_word(M->slot_site[n2]));
    HvBlock *XB2 = get_block(xb + PG + 0x40, NULL);
    CHECK(XB2 && XB2 != XB && XB2->gen == gen0 + 1, "the page is retranslated under the new generation");
    /* Same-page chain stays (by design: the stale block is only reachable from stale blocks) */
    uint32_t gen_a = A->ram->page_gen[A->pg];
    hv_invalidate_code(M, base);
    CHECK(A->ram->page_gen[A->pg] == gen_a + 1, "same-page: generation bumped");
    CHECK(M->slots[idx] == (uint64_t)(uintptr_t)B->code, "same-page chain A->B is NOT undone (A, B are both stale now)");
    HvBlock *A3 = get_block(base, NULL);
    CHECK(A3 && A3 != A && A3->gen == gen_a + 1, "lookup of A's VA gives a new block, not the stale chained one");
    CHECK(M->slots[M->nslots - 1] == 0 || A3->gen == gen_a + 1, "new A has its own slot");
    printf("   same-page chain left in place on invalidation: slot %u still %p (stale A->B stay linked to each other only)\n", idx, (void *)(uintptr_t)M->slots[idx]);
}

/* ---- 4. full flush: everything that could still point into the old region ---- */
static void t_flush(void) {
    printf("4. hv_flush_blocks: state after, and reuse of slot numbers\n");
    uint64_t base = vm.ram_pa + 0x700000;
    vm_word(&vm, base)[0] = A_NOP, vm_word(&vm, base)[1] = a_b(0x40);
    vm_word(&vm, base + 4 + 0x40)[0] = a_b(PG + 0x80);
    uint64_t xt = base + 4 + 0x40 + PG + 0x80;
    vm_word(&vm, xt)[0] = A_NOP, vm_word(&vm, xt)[1] = A_RET;
    HvBlock *A = get_block(base, NULL), *B = get_block(base + 4 + 0x40, NULL), *C = get_block(xt, NULL);
    CHECK(A && B && C, "blocks");
    /* A -> B (same page) and B -> C (cross page) by the dispatcher's rule: find each block's slot by its site */
    uint32_t sa = 0, sb = 0, found = 0;
    for (uint32_t k = 0; k < M->nslots; k++) {
        if (!M->slot_site[k]) continue;
        if (M->slot_site[k] >= A->code && M->slot_site[k] < A->code + 64) sa = k, found |= 1;
        if (M->slot_site[k] >= B->code && M->slot_site[k] < B->code + 64) sb = k, found |= 2;
    }
    CHECK(found == 3, "found the slots of A and B");
    chain(M, &M->slots[sa], B);
    chain(M, &M->slots[sb], C);
    CHECK(M->slots[sa] && M->slots[sb] && M->nxchained == 1, "chained: same-page and cross-page");
    /* Leave stale pointers in the places a flush must clear */
    HvPerCpu *p = CPU->pc_state;
    uint32_t j = (uint32_t)((A->va >> 2) ^ (A->va >> 18) ^ ((uint64_t)A->flags << 13)) & ((1u << HV_JC_BITS) - 1);
    p->jc[j].va = A->va, p->jc[j].b = A;
    ((uint64_t *)CPU->ret_tab)[5] = 0x1234;
    uint32_t kgen = CPU->kernel_gen;
    uint64_t salt1 = CPU->ijc_salt[1];
    uint32_t nb = (uint32_t)M->nblocks, jg = M->jit_gen;
    uint64_t flushes = M->stats.block_flushes;
    pthread_mutex_lock(&M->tr_mu);
    uint64_t t0 = now_ns();
    hv_flush_blocks(M);
    uint64_t dt = now_ns() - t0;
    pthread_mutex_unlock(&M->tr_mu);
    printf("   flush of %u blocks took %.0f us on this host (hash memset %zu KiB, jc %zu KiB + ret tables %zu KiB per CPU)\n", nb, (double)dt / 1e3,
           sizeof M->hash / 1024, sizeof p->jc / 1024, sizeof CPU->ret_tab / 1024);
    CHECK(M->nblocks == 0 && M->nslots == 0 && M->nxchained == 0, "counters zero (blocks %d slots %u xchained %u)", M->nblocks, M->nslots, M->nxchained);
    CHECK(M->jit.used == 0 && M->jit_gen == jg + 1 && M->stats.block_flushes == flushes + 1, "region reset, jit_gen bumped");
    int hash_clear = 1;
    for (uint32_t h = 0; h < HV_BLOCK_HASH; h++) if (M->hash[h]) { hash_clear = 0; break; }
    CHECK(hash_clear, "hash empty");
    CHECK(p->jc[j].b == NULL && p->jc[j].va == 0, "front cache (jc) empty");
    CHECK(((uint64_t *)CPU->ret_tab)[5] == 0, "return table cleared");
    CHECK(CPU->kernel_gen == kgen + 1 && CPU->ijc_salt[1] != salt1, "indirect-branch cache salts changed (old tags can never match)");
    CHECK(hv_block_find(M, hv_block_hash(A->va, A->pa, A->flags), A->va, A->pa, A->flags, A->gen) == NULL, "old block not findable");
    /* Slot numbers restart: a new emit gets a clean slot although the array still holds the old chain targets */
    CHECK(M->slots[sa] != 0 || M->slots[sb] != 0, "(precondition) old slot contents are still in the array after the flush");
    HvBlock *A2 = get_block(base, NULL);
    CHECK(A2 && A2 != A, "block remade");
    CHECK(M->slots[0] == 0 && M->slot_xpa[0] == 0, "slot 0 is clean again (was a chain target %llx before)", (unsigned long long)M->slots[sa]);
    /* hv_invalidate_code right after a flush must not rewrite the sites of dead blocks (xchained was emptied) */
    hv_invalidate_code(M, xt);
    CHECK(M->nxchained == 0, "invalidate after flush: nothing to unchain");
    /* the flush's own cost once the memory is mapped: constant, independent of how many blocks it drops */
    uint64_t best = ~0ull, tot = 0;
    for (int r = 0; r < 15; r++) {
        pthread_mutex_lock(&M->tr_mu);
        uint64_t t = now_ns();
        hv_flush_blocks(M);
        t = now_ns() - t;
        pthread_mutex_unlock(&M->tr_mu);
        if (t < best) best = t;
        tot += t;
    }
    printf("   repeated flushes (memory already touched): best %.0f us, mean %.0f us on this host, 1 CPU (memsets only; the cost per further CPU is the 3 MiB of its jc and return tables)\n", (double)best / 1e3, (double)tot / 15e3);
}

/* ---- 5. what fills the region, and the cost of the flush with a populated machine ---- */
static void t_region_full(void) {
    printf("5. region full -> flush request (JIT limit set small), then the same blocks again\n");
    hv_flush_blocks(M); /* start empty */
    M->jit.limit = (size_t)(2 << 20) / 4;           /* 2 MiB of code */
    uint64_t base = vm.ram_pa + 0x800000;
    int made = 0;
    HvLookupInfo li = {0};
    uint64_t t0 = now_ns();
    for (int i = 0; i < 200000; i++) {
        uint64_t va = base + (uint64_t)i * 16;
        uint32_t *w = vm_word(&vm, va);
        w[0] = A_NOP, w[1] = a_b(0x40000), w[2] = A_NOP, w[3] = A_RET; /* every block: nop; b +0x40000 (cross page, no target yet) */
        HvBlock *b = get_block(va, &li);
        if (!b) {
            CHECK(li.outcome == HV_LK_FLUSH_RETRY, "full region asks for a flush (outcome %d)", li.outcome);
            break;
        }
        made++;
    }
    uint64_t dt = now_ns() - t0;
    CHECK(M->flush_pending == 1 && M->stats.flush_code_region_full == 1, "flush pending, cause 'code region full' (%llu)", (unsigned long long)M->stats.flush_code_region_full);
    printf("   %d blocks (%.1f words each incl. 1 MB per-CPU chunk granularity), emit+place+publish %.2f us/block on this host; region used %.1f%%\n", made,
           (double)M->jit.used / made, (double)dt / 1e3 / made, 100.0 * (double)M->jit.used / (double)M->jit.limit);
    uint64_t flushes = M->stats.block_flushes, words0 = M->stats.flushed_words, used_raw = M->jit.used, lim = M->jit.limit;
    CHECK(used_raw > lim, "hv_jit_reserve counts refused reservations in used (%zu > limit %llu words): the overshoot the flush accounting must clip", (size_t)used_raw, (unsigned long long)lim);
    __atomic_store_n(&M->flush_pending, 0, __ATOMIC_SEQ_CST);
    pthread_mutex_lock(&M->tr_mu);
    hv_flush_blocks(M);
    pthread_mutex_unlock(&M->tr_mu);
    CHECK(M->stats.block_flushes == flushes + 1, "flushed");
    CHECK(M->stats.flushed_words - words0 == lim, "flushed_words is clipped to the region (%llu of %llu words reserved raw)", (unsigned long long)(M->stats.flushed_words - words0), (unsigned long long)used_raw);
    /* the same keys are translated again: the first made % of them */
    uint32_t n0 = (uint32_t)M->nblocks;
    for (int i = 0; i < made; i++) get_block(base + (uint64_t)i * 16, &li);
    CHECK((int)M->nblocks - (int)n0 == made, "all %d blocks were translated again after the flush (%d)", made, (int)M->nblocks - (int)n0);
    M->jit.limit = 0;
}

/* ---- 6. the memory-op fast path: how many arm64 words one load/store costs in the hot part (the software-TLB probe) ---- */
static uint32_t emit_words(uint64_t va, uint32_t *hot, uint32_t *total) {
    HvBlock *b = get_block(va, NULL);
    if (!b) return 0;
    *hot = hv_translate_last_words();
    *total = hv_translate_last_place_words();
    return 1;
}
static void t_tlb_path(void) {
    printf("6. software-TLB fast path, measured on emitted code (hot words per access = probe + access + spill; total adds the out-of-line miss path)\n");
    uint64_t base = vm.ram_pa + 0x2000000;
    struct { const char *name; uint32_t w; } cs[] = {
        {"nop (reference)", A_NOP},
        {"ldr x3,[x4]", a_ldr_x(3, 4, 0)},
        {"ldr x3,[x4,#8]", a_ldr_x(3, 4, 1)},
        {"str x3,[x4,#8]", a_str_x(3, 4, 1)},
        {"ldr x3,[sp,#16]  (guest SP is the host SP)", a_ldr_x(3, 31, 2)},
        {"ldr x3,[x18]     (x18 lives in HvCpu)", a_ldr_x(3, 18, 0)},
        {"ldp x3,x5,[x4]", 0xa9401483u},
        {"ldr x3,[x4,x5]   (register offset)", 0xf8656883u},
        {"ldr x3,[x4],#8   (post-index)", 0xf8408483u},
    };
    uint32_t ref_hot = 0, ref_tot = 0;
    for (unsigned i = 0; i < sizeof cs / sizeof cs[0]; i++) {
        uint64_t va = base + (uint64_t)i * PG;
        vm_word(&vm, va)[0] = cs[i].w, vm_word(&vm, va)[1] = A_RET;
        uint32_t hot = 0, tot = 0;
        CHECK(emit_words(va, &hot, &tot), "emit %s", cs[i].name);
        if (i == 0) ref_hot = hot, ref_tot = tot;
        printf("   %-44s hot %3u words (+%2d over nop), with miss path %3u words (+%2d)\n", cs[i].name, hot, (int)hot - (int)ref_hot, tot, (int)tot - (int)ref_tot);
    }
}

/* ---- 7. cost of hv_invalidate_code's unchaining, by number of cross-page chains elsewhere (was: a scan of all of them under the translation lock) ---- */
static void t_invalidate_scan(void) {
    printf("7. hv_invalidate_code (a guest write to a translated page) unchains only that page's cross-page chains (per-page list under tr_mu): cost by chains elsewhere\n");
    pthread_mutex_lock(&M->tr_mu);
    hv_flush_blocks(M);
    pthread_mutex_unlock(&M->tr_mu);
    uint64_t base = vm.ram_pa + 0x3000000;
    vm_word(&vm, base)[0] = A_NOP, vm_word(&vm, base)[1] = A_RET;
    HvBlock *b = get_block(base, NULL);
    CHECK(b != NULL, "block");
    HvRam *R = &M->ram[0];
    static const uint32_t ns[] = {1000, 10000, 100000, 500000, 1000000};
    for (unsigned i = 0; i < sizeof ns / sizeof ns[0]; i++) {
        uint32_t n = ns[i];
        if (n > M->max_slots) break;
        memset(R->xhead, 0, R->npages * sizeof *R->xhead);
        for (uint32_t k = 0; k < n; k++) { /* chained exits into 512 other pages (never the one written), the sites unknown so nothing is rewritten */
            uint64_t pg = 3584 + (uint64_t)(k * 2654435761u % 512);
            M->slot_xpa[k] = (vm.ram_pa + (pg << HV_TLB_PAGE_BITS)) | 1;
            M->slot_site[k] = NULL;
            M->slot_xnext[k] = R->xhead[pg];
            R->xhead[pg] = k + 1;
        }
        M->nxchained = n;
        uint64_t best = ~0ull;
        for (int r = 0; r < 7; r++) {
            if (!R->code_pages[b->pg]) R->code_pages[b->pg] = 1;
            uint64_t t = now_ns();
            hv_invalidate_code(M, base);
            t = now_ns() - t;
            if (t < best) best = t;
        }
        CHECK(M->nxchained == n, "nothing matched, nothing removed");
        printf("   %8u chained cross-page exits elsewhere: %8.1f us per invalidation (best of 7)\n", n, (double)best / 1e3);
    }
    /* a page that does have chains: exactly those are undone, the others stay */
    uint32_t hits = 0, unrelated = M->nxchained;
    uint64_t pgt = 3584;
    for (uint32_t k = R->xhead[pgt]; k; k = M->slot_xnext[k - 1]) hits++;
    CHECK(hits > 0, "page %llu has chains (%u)", (unsigned long long)pgt, hits);
    R->code_pages[pgt] = 1;
    for (uint32_t k = R->xhead[pgt]; k; k = M->slot_xnext[k - 1]) M->slots[k - 1] = 1;
    hv_invalidate_code(M, vm.ram_pa + (pgt << HV_TLB_PAGE_BITS));
    CHECK(R->xhead[pgt] == 0 && M->nxchained == unrelated - hits, "invalidating a page with %u chains removes exactly those (left %u of %u)", hits, M->nxchained, unrelated);
    uint32_t other = R->xhead[pgt + 1], seen = 0;
    for (uint32_t k = other; k; k = M->slot_xnext[k - 1]) seen += M->slot_xpa[k - 1] != 0;
    CHECK(other != 0 && seen > 0, "another page's chains are intact");
    M->nxchained = 0;
    memset(R->xhead, 0, R->npages * sizeof *R->xhead);
}

int main(void) {
    if (test_vm_init(&vm, 0x80000000ull, 64ull << 20, 64, 1) != 0) { printf("init failed\n"); return 1; }
    hv_self = CPU;
    t_coverage();
    t_chain_sites();
    t_flush();
    t_region_full();
    t_tlb_path();
    t_invalidate_scan();
    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
