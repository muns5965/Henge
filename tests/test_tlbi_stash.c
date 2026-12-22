/* TLBI x TLB-stash semantics, single-threaded, through the product code (hv_sysreg_sys, hv_tlbi_drop_remote_*, hv_tlb_switch_user,
   hv_tlb_refill, hv_mmu_access). Two CPUs; CPU 0 ("A") issues the TLBI, CPU 1 ("B") holds the translations, either live or
   put aside in a stash while it runs another address space. After the TLBI B is brought back to the address space and must
   not return the old page for a VA the TLBI covered. Passing test: part of the default list (tests/test_tlbi_host.sh).
   It narrows the hypothesis "the stash can resurrect an invalidated translation" for the single-threaded, parked-B case only;
   it says nothing about a race (see known_fail_tlbi_inflight_store.c for the in-flight case). */
#include "tlbi_host_common.h"

#define ASID_X 5
#define ASID_Y 6
static uint64_t rootX, rootY;
static const uint64_t VA1 = 0x100000000ull, VA2 = 0x100004000ull, VA3 = 0x100040000ull;
static uint64_t *pteX[3], *pteY1;

static void set_maps(int remapped) { /* remapped: X's va1, va2 now point at fresh pages (the guest freed + reused the old ones) */
    *pteX[0] = leaf(remapped ? 10 : 0);
    *pteX[1] = leaf(remapped ? 11 : 1);
    *pteX[2] = leaf(2);
    *pteY1 = leaf(20);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}
static int live(HvCpu *c, uint64_t va) {
    const HvTlbEntry *e = hv_tlb_ent(c, (uint32_t)(va >> HV_TLB_PAGE_BITS) & (HV_TLB_SIZE - 1), 0);
    return e->write_tag != HV_TLB_INVALID && e->write_tag + HV_TLB_ADJ == (va & ~(uint64_t)(PAGE16 - 1));
}
static uint64_t pa_of(HvCpu *c, uint64_t va) { /* what a store through B's TLB would hit: the entry if present, else a walk */
    if (live(c, va)) {
        const HvTlbEntry *e = hv_tlb_ent(c, (uint32_t)(va >> HV_TLB_PAGE_BITS) & (HV_TLB_SIZE - 1), 0);
        return (uint64_t)(uintptr_t)((const uint8_t *)(uintptr_t)(va + (uint64_t)e->addend) - vm.ram) + RAM_PA;
    }
    if (hv_tlb_refill(c, va, 1u << 9 | 1u) == 0) return pa_of(c, va);
    return 0;
}
static void switch_to(HvCpu *c, uint64_t ttbr) {
    uint64_t old = c->ttbr0_el1;
    c->ttbr0_el1 = ttbr;
    hv_tlb_switch_user(c, old, ttbr);
}

typedef enum { MAY, FRESH, STALE } Exp;
typedef struct {
    const char *name;
    uint32_t insn;
    uint64_t xt;
    int issuer_is_b; /* B itself (a local or IS TLBI of its own) instead of A */
    Exp e1, e2, e3;  /* va1, va2 (both remapped), va3 (not remapped: only MAY / presence info) */
} Case;

static int stash_hits_seen;
static void run_case(const Case *k, int switched) {
    HvCpu *A = &vm.cpu[0], *B = &vm.cpu[1];
    uint64_t ttX = rootX | (uint64_t)ASID_X << 48, ttY = rootY | (uint64_t)ASID_Y << 48;
    set_maps(0);
    B->ttbr0_el1 = 0;
    hv_tlb_flush(B);
    B->ttbr0_el1 = ttX;
    A->ttbr0_el1 = ttX;
    CHECK(hv_tlb_refill(B, VA1, 1u << 9 | 1u) == 0 && hv_tlb_refill(B, VA2, 1u << 9 | 1u) == 0 && hv_tlb_refill(B, VA3, 1u << 9 | 1u) == 0, "%s: fills", k->name);
    uint64_t old1 = pa_of(B, VA1), old2 = pa_of(B, VA2);
    CHECK(old1 == data_pa(0) && old2 == data_pa(1), "%s: B filled with the old pages (%llx %llx)", k->name, (unsigned long long)old1, (unsigned long long)old2);
    if (switched) {
        switch_to(B, ttY);
        CHECK(hv_tlb_refill(B, VA1, 1u << 9 | 1u) == 0, "%s: Y fill", k->name);
        CHECK(!live(B, VA2), "%s: X's entries left the live TLB at the switch", k->name);
    }
    set_maps(1); /* the guest unmaps and reuses the pages, then TLBI + DSB */
    HvCpu *iss = k->issuer_is_b ? B : A;
    uint64_t saved_ttbr = iss->ttbr0_el1;
    (void)saved_ttbr;
    tlbi(iss, k->insn, k->xt);
    hv_cpu_process_requests(B); /* B "runs" again: what was posted to it is applied */
    if (switched) switch_to(B, ttX);
    struct { uint64_t va; Exp e; uint64_t oldpa, newpa; const char *n; } v[3] = {
        {VA1, k->e1, data_pa(0), data_pa(10), "va1"}, {VA2, k->e2, data_pa(1), data_pa(11), "va2"}, {VA3, k->e3, data_pa(2), data_pa(2), "va3"}};
    printf("  %-34s %-9s", k->name, switched ? "stashed" : "live");
    for (int i = 0; i < 3; i++) {
        int lv = live(B, v[i].va);
        uint64_t pa = pa_of(B, v[i].va);
        const char *what = pa == v[i].newpa && pa == v[i].oldpa ? "same" : pa == v[i].newpa ? "NEW" : pa == v[i].oldpa ? "OLD" : "??";
        printf(" %s:%s%s", v[i].n, lv ? "live+" : "refilled+", what);
        if (v[i].e == FRESH) CHECK(pa == v[i].newpa, "%s (%s): %s still maps the OLD page %llx after the TLBI (stale translation returned)", k->name, switched ? "stashed" : "live", v[i].n, (unsigned long long)pa);
        if (v[i].e == STALE) CHECK(pa == v[i].oldpa, "%s: control: %s was expected to stay OLD (test sensitivity), got %llx", k->name, v[i].n, (unsigned long long)pa);
    }
    printf("\n");
    if (switched && live(B, VA3) && k->e3 == MAY) stash_hits_seen++;
}

int main(void) {
    if (tc_setup(2) != 0) return 2;
    HvCpu *B = &vm.cpu[1];
    rootX = alloc_table();
    rootY = alloc_table();
    pteX[0] = map16(rootX, VA1, leaf(0));
    pteX[1] = map16(rootX, VA2, leaf(1));
    pteX[2] = map16(rootX, VA3, leaf(2));
    pteY1 = map16(rootY, VA1, leaf(20));
    tc_set_live(&vm.cpu[0], 0);
    tc_set_live(B, 0); /* parked: a post to it is applied at "run" (hv_cpu_sync does not wait for a parked CPU) */

    const Case cases[] = {
        {"TLBI VAE1IS  asid X, va1",      T_VAE1IS,   xt_va(VA1, ASID_X), 0, FRESH, MAY, MAY},
        {"TLBI VAAE1IS va1 (all ASIDs)",  T_VAAE1IS,  xt_va(VA1, 0),      0, FRESH, MAY, MAY},
        {"TLBI VAE1OS  asid X, va1",      T_VAE1OS,   xt_va(VA1, ASID_X), 0, FRESH, MAY, MAY},
        {"TLBI RVAE1IS 2 pages va1..va2", T_RVAE1IS,  xt_range(VA1, ASID_X, 0, 0), 0, FRESH, FRESH, MAY},
        {"TLBI RVAE1IS 64 pages (posted)", T_RVAE1IS, xt_range(VA1, ASID_X, 1, 0), 0, FRESH, FRESH, MAY},
        {"TLBI ASIDE1IS asid X",          T_ASIDE1IS, (uint64_t)ASID_X << 48, 0, FRESH, FRESH, MAY},
        {"TLBI VMALLE1IS",                T_VMALLE1IS, 0,                 0, FRESH, FRESH, MAY},
        {"TLBI VAE1 (local) issued by B", T_VAE1,     xt_va(VA1, ASID_X), 1, FRESH, MAY, MAY},
        {"TLBI VMALLE1 (local) by B",     T_VMALLE1,  0,                  1, FRESH, FRESH, MAY},
        {"control: TLBI VAE1 local on A (B keeps)", T_VAE1, xt_va(VA1, ASID_X), 0, STALE, STALE, MAY},
    };
    printf("single-threaded stash/TLBI semantics (B parked)\n");
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        run_case(&cases[i], 0);
        run_case(&cases[i], 1);
    }
    /* informational: wrong ASID against a stashed address space (architecturally the entry may stay) */
    {
        Case wrong = {"info: VAE1IS asid Y (wrong), va1", T_VAE1IS, xt_va(VA1, ASID_Y), 0, MAY, MAY, MAY};
        run_case(&wrong, 1);
    }
    CHECK(stash_hits_seen > 0, "positive control: some stashed entry (va3) came back live from the stash, so the stash path was exercised (%d)", stash_hits_seen);
    printf("%s: %d checks, %d failures\n", tc_fail ? "FAIL" : "PASS", tc_checks, tc_fail);
    return tc_fail != 0;
}
