/* Host (x86-64 or arm64) scaffolding for tests/test_jit_chain.c and tests/bench_jit_dispatch.c.
   The test files #include "../core/dispatch.c" themselves, so the static lookup(), chain() and run_loop() are the PRODUCT code;
   the only things defined here are stand-ins for host/enter.S (translated code cannot run on this host) and small guest-code
   encoders. No translation, hashing or chaining logic is reimplemented. */
#ifndef TEST_JIT_HOST_H
#define TEST_JIT_HOST_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- stand-ins for host/enter.S ---- */
void hv_chain_thunk(void) {}
void hv_ijc_thunk(void) {}
void hv_xjump_thunk(void) {}
void hv_helper_entry(void) {}
void hv_helper_thunk(void) {}
void hv_exit(void) {}
void hv_fp_enter(HvCpu *cpu) { (void)cpu; }
void hv_fp_leave(HvCpu *cpu) { (void)cpu; }
/* The benchmark installs its own "guest": what the block does is decided here, not by running arm64 code. */
void (*test_enter_hook)(HvCpu *cpu, void *block);
void hv_enter(HvCpu *cpu, void *block) {
    if (test_enter_hook) test_enter_hook(cpu, block);
}

/* ---- guest code encoders (little-endian A64) ---- */
#define A_NOP 0xd503201fu
#define A_RET 0xd65f03c0u
#define A_SVC 0xd4000001u
static inline uint32_t a_b(int64_t off) { return 0x14000000u | (uint32_t)((off >> 2) & 0x3ffffff); }
static inline uint32_t a_bl(int64_t off) { return 0x94000000u | (uint32_t)((off >> 2) & 0x3ffffff); }
static inline uint32_t a_bcond(int64_t off, int cond) { return 0x54000000u | (uint32_t)(((off >> 2) & 0x7ffff) << 5) | (uint32_t)cond; }
static inline uint32_t a_cbz(int rt, int64_t off) { return 0xb4000000u | (uint32_t)(((off >> 2) & 0x7ffff) << 5) | (uint32_t)rt; }
static inline uint32_t a_tbz(int rt, int64_t off) { return 0x36000000u | (uint32_t)(((off >> 2) & 0x3fff) << 5) | (uint32_t)rt; }
static inline uint32_t a_br(int rn) { return 0xd61f0000u | (uint32_t)rn << 5; }
static inline uint32_t a_blr(int rn) { return 0xd63f0000u | (uint32_t)rn << 5; }
static inline uint32_t a_ldr_x(int rt, int rn, unsigned imm8) { return 0xf9400000u | (imm8 & 0xfff) << 10 | (uint32_t)rn << 5 | (uint32_t)rt; }
static inline uint32_t a_str_x(int rt, int rn, unsigned imm8) { return 0xf9000000u | (imm8 & 0xfff) << 10 | (uint32_t)rn << 5 | (uint32_t)rt; }
static inline uint32_t a_add_imm(int rd, int rn, unsigned imm) { return 0x91000000u | (imm & 0xfff) << 10 | (uint32_t)rn << 5 | (uint32_t)rd; }

static inline uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* One machine with guest RAM at ram_pa (identity-mapped: the CPU's MMU is off), `jit_mb` of JIT region. */
typedef struct {
    HvMachine *m;
    HvCpu *cpu;
    uint8_t *ram;
    uint64_t ram_pa, ram_size;
} TestVm;
static int test_vm_init(TestVm *vm, uint64_t ram_pa, uint64_t ram_size, size_t jit_mb, int ncpu) {
    vm->m = (HvMachine *)aligned_alloc(4096, (sizeof(HvMachine) + 4095) & ~4095ull);
    vm->cpu = (HvCpu *)aligned_alloc(4096, ((size_t)ncpu * sizeof(HvCpu) + 4095) & ~4095ull);
    if (!vm->m || !vm->cpu) return -1;
    if (hv_machine_init(vm->m, jit_mb << 20) != 0) return -1;
    vm->ram = (uint8_t *)aligned_alloc(1 << 14, ram_size);
    if (!vm->ram) return -1;
    memset(vm->ram, 0, ram_size);
    vm->ram_pa = ram_pa, vm->ram_size = ram_size;
    if (hv_machine_add_ram(vm->m, ram_pa, ram_size, vm->ram, 0) != 0) return -1;
    for (int i = 0; i < ncpu; i++) hv_cpu_reset_index(&vm->cpu[i], vm->m, (uint32_t)i);
    return 0;
}
static inline uint32_t *vm_word(TestVm *vm, uint64_t pa) { return (uint32_t *)(vm->ram + (pa - vm->ram_pa)); }
#endif
