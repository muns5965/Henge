/* Minimal AArch64 guest for host/kvm_probe.c. Written from the Arm architecture manual only (no Apple firmware, no XNU, no third-party VMM code).
   Linked at GPA 0x80000000, runs at EL1 with the MMU off. Results go to the probe's MMIO window at 0x10000000 (8-byte stores, slot = offset/8). */
    .text
    .global _start
_start:
    movz  x9, #0x1000, lsl #16          /* x9 = 0x10000000: result window */
    /* 1. integer and memory */
    mov   x0, #7
    mov   x1, #6
    mul   x2, x0, x1                    /* 42 */
    movz  x3, #0xffff
    add   x4, x2, x3                    /* 42 + 0xffff */
    str   x2, [x9, #0]
    str   x4, [x9, #8]
    adr   x5, data
    ldr   x6, [x5]
    add   x6, x6, #1
    str   x6, [x5]
    ldr   x7, [x5]                      /* reload from guest RAM */
    str   x7, [x9, #16]
    /* 2. FP / Advanced SIMD: the guest itself opens CPACR_EL1.FPEN (EL1 owns it) */
    mrs   x0, cpacr_el1
    orr   x0, x0, #(3 << 20)
    msr   cpacr_el1, x0
    isb
    fmov  d0, #1.5
    fmov  d1, #2.0
    fadd  d2, d0, d1                    /* 3.5 = 0x400c000000000000 */
    fmov  x10, d2
    str   x10, [x9, #24]
    movi  v3.4s, #5
    movi  v4.4s, #7
    add   v5.4s, v3.4s, v4.4s           /* every lane 12; v5 must survive the exits below */
    umov  w11, v5.s[3]
    str   x11, [x9, #32]
    /* 3. done marker, then PSCI SYSTEM_OFF */
    movz  x12, #0xd0e
    str   x12, [x9, #40]
    movz  w0, #0x0008
    movk  w0, #0x8400, lsl #16          /* PSCI 0.2 SYSTEM_OFF = 0x84000008 */
    hvc   #0
1:  wfi
    b     1b
    .balign 8
data:
    .quad 0x1122334455667788
