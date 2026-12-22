/* Shared scaffolding of tests/test_tlbi_stash.c, tests/known_fail_tlbi_inflight_store.c and tests/known_fail_excl_aba.c.
   Host tests (any CPU; build with tests/test_tlbi_host.sh): the REAL core objects (mmu.c, machine.c, sysreg.c, memop.c)
   are linked; translated code is NOT run (it is arm64 code). Where a test needs "a guest store through the TLB" it
   performs the same steps the emitted store sequence does (translate.c ~1060-1100: load write_tag, SUB, mask, then load
   addend, then the store) on the CPU's real HvTlbEntry, and the slow path is the real hv_tlb_refill. That one
   sequence is the only re-implemented part; everything else (walks, fills, TLBI, stash, sync) is product code. */
#ifndef TLBI_HOST_COMMON_H
#define TLBI_HOST_COMMON_H
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "machine.h"
#include "mmu.h"
#include "sysreg.h"
#include "test_jit_host.h" /* stand-ins for host/enter.S, TestVm */

#define RAM_PA 0x80000000ull
#define RAM_SZ (32u << 20)
#define PT_AREA (4u << 20) /* page tables live in the first 4 MB of RAM, data pages after */
#define PAGE16 0x4000ull

#define AF (1ull << 10)
#define NG (1ull << 11)
#define PAGE 3ull
#define AP(x) ((uint64_t)(x) << 6)

void hv_debug_el0_in_kernel(HvCpu *cpu, const char *what) { (void)cpu; (void)what; } /* dispatch.c's diagnostic; dispatch.c is not linked */
static TestVm vm;
static uint64_t pt_next;
static uint64_t *pt_host(uint64_t pa) { return (uint64_t *)(vm.ram + (pa - RAM_PA)); }
static uint64_t alloc_table(void) {
    uint64_t pa = RAM_PA + pt_next;
    pt_next += 65536;
    memset(pt_host(pa), 0, 65536);
    return pa;
}
/* 16 KB granule, 48-bit VA (4 levels): install the level 3 leaf, return a pointer to it. */
static uint64_t *map16(uint64_t root, uint64_t va, uint64_t desc) {
    uint64_t table = root;
    for (int level = 0;; level++) {
        int shift = 14 + 11 * (3 - level);
        int idx_bits = level == 0 ? 1 : 11;
        uint64_t *e = &pt_host(table)[(va >> shift) & ((1ull << idx_bits) - 1)];
        if (level == 3) { *e = desc; return e; }
        if (!(*e & 1)) *e = alloc_table() | 3;
        table = *e & 0x0000fffffffff000ull & ~((1ull << 14) - 1);
    }
}
static uint64_t data_pa(int n) { return RAM_PA + PT_AREA + (uint64_t)n * PAGE16; }
static uint8_t *data_host(int n) { return vm.ram + PT_AREA + (uint64_t)n * PAGE16; }
static uint64_t leaf(int data_page) { return data_pa(data_page) | PAGE | AF | NG | AP(1); } /* EL0 RW, non-global */

static int tc_fail, tc_checks;
#define CHECK(c, ...) do { tc_checks++; if (!(c)) { tc_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int tc_setup(int ncpu) {
    if (test_vm_init(&vm, RAM_PA, RAM_SZ, 1, ncpu) != 0) { printf("vm init failed\n"); return -1; }
    for (int i = 0; i < ncpu; i++) {
        HvCpu *c = &vm.cpu[i];
        c->mair_el1 = 0x00ff;
        c->tcr_el1 = 16 | 2u << 14 | 25u << 16 | 1u << 30 | 5ull << 32 | 1ull << 37; /* as tests/test_mmu.c: T0SZ 16, TG0 16K */
        c->sctlr_el1 |= 1;
        c->el = 1;
    }
    return 0;
}
static void tc_set_live(HvCpu *c, int live) {
    __atomic_store_n(&c->pc_state->active, live, __ATOMIC_SEQ_CST);
    __atomic_store_n(&c->pc_state->tlb_live, live, __ATOMIC_SEQ_CST);
}

/* The TLBI forms (hv_sysreg_sys, the handler of SYS instructions), rt = x1. */
enum { T_VAE1IS = 0xd5088321u, T_VAAE1IS = 0xd5088361u, T_ASIDE1IS = 0xd5088341u, T_VMALLE1IS = 0xd5088301u,
       T_RVAE1IS = 0xd5088221u, T_VAE1 = 0xd5088721u, T_VMALLE1 = 0xd5088701u, T_VAE1OS = 0xd5088121u };
static uint64_t xt_va(uint64_t va, int asid) { return (uint64_t)asid << 48 | ((va >> 12) & 0xfffffffffffull); }
/* range, 16 KB granule: ASID, TG=2, SCALE, NUM, BaseADDR in 16 KB units; (NUM+1) << (5*SCALE+1) pages */
static uint64_t xt_range(uint64_t va, int asid, int scale, int num) {
    return (uint64_t)asid << 48 | 2ull << 46 | (uint64_t)scale << 44 | (uint64_t)num << 39 | ((va >> 14) & 0x1fffffffffull);
}
static void tlbi(HvCpu *c, uint32_t insn, uint64_t xt) {
    c->x[1] = xt;
    hv_sysreg_sys(c, insn, 0);
    __atomic_thread_fence(__ATOMIC_SEQ_CST); /* the DSB ISH that follows a TLBI (translate.c emits the real one) */
}

/* The emitted store sequence for a 1-byte store at va, EL0 table 0, on c's own TLB. Returns 0 done, 1 refused.
   hook1 runs between the tag check and the addend load, hook2 between the addend load and the store (the points where
   the vCPU thread can be descheduled by the host). */
typedef void (*tc_hook)(void *);
static __thread uint8_t *tc_last_host; /* where the last fast_store stored (for the tests' bookkeeping) */
static int fast_store(HvCpu *c, uint64_t va, uint8_t val, tc_hook hook1, tc_hook hook2, void *arg) {
    for (int tries = 0; tries < 3; tries++) {
        HvTlbEntry *e = hv_tlb_ent(c, (uint32_t)(va >> HV_TLB_PAGE_BITS) & (HV_TLB_SIZE - 1), 0);
        uint64_t tag = e->write_tag; /* LDR U, [T, #8]  (a plain load in the emitted code) */
        if (((va - tag) >> HV_TLB_PAGE_BITS) == 0) { /* SUB; UBFM; CBNZ */
            if (hook1) hook1(arg);
            int64_t addend = e->addend; /* LDR, after the check */
            if (hook2) hook2(arg);
            tc_last_host = (uint8_t *)(uintptr_t)(va + (uint64_t)addend);
            *(volatile uint8_t *)(uintptr_t)(va + (uint64_t)addend) = val; /* STRB */
            return 0;
        }
        if (hv_tlb_refill(c, va, 1u << 9 | 1u) != 0) return 1; /* OOL_SLOW: the real refill (walk + fill) */
    }
    return 1;
}
static void spin_ns(uint64_t ns) {
    uint64_t t = now_ns();
    while (now_ns() - t < ns) __asm__ volatile("" ::: "memory");
}
#endif
