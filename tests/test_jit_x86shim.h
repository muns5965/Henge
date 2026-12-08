/* Host-only shim (tests/test_jit_*, bench_jit_*): lets the REAL core C sources (machine.c, dispatch.c, translate.c,
   sysreg.c) build on an x86-64 host. Their only arm64-specific parts are single inline-asm instructions (SEV/WFE/YIELD/
   MRS/MSR/LDAXR/CLREX) on paths the tests never run (the translator only EMITS arm64 words; it never executes them).
   Each mnemonic is defined as an empty assembler macro at file scope, so no product source is edited or copied.
   Never include this in an arm64 build. Use: clang -std=gnu11 -include tests/test_jit_x86shim.h ... */
#if defined(__x86_64__)
__asm__(".macro sev\n.endm\n.macro sevl\n.endm\n.macro wfe\n.endm\n.macro yield\n.endm\n.macro clrex\n.endm\n"
        ".macro mrs a:vararg\n.endm\n.macro msr a:vararg\n.endm\n"
        ".macro ldaxr a:vararg\n.endm\n.macro ldaxrb a:vararg\n.endm\n.macro ldaxrh a:vararg\n.endm\n");
#endif
