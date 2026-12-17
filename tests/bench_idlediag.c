/* Host micro-benchmark of the INSTR-001 hooks (core/idlediag.h): cost per call with the knob OFF and ON, in ns, on THIS machine (x86 or arm64, not the phone).
   Build/run: cc -std=gnu11 -D_GNU_SOURCE -O2 -Icore -Ihost -Idevices tests/bench_idlediag.c -o bench_idlediag && ./bench_idlediag
   It says nothing about the device: the numbers are an order of magnitude for the hook itself, taken single-threaded with warm caches. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/idlediag.h"

static double now_ns(void) { return (double)hv_idl_mono_ns(); }
static volatile uint64_t sink;

int main(void) {
    HvCpu *c = calloc(1, sizeof *c);
    if (!c) return 2;
    c->index = 0; c->cntvoff = 1000; c->cntv_ctl = 1; c->cntv_cval = 5000000; c->pc = 0xfffffe0010123456ull; c->el = 1;
    const uint64_t N = 20000000, M = 2000000;
    double t0, base;
    t0 = now_ns(); for (uint64_t i = 0; i < N; i++) sink += i; base = (now_ns() - t0) / (double)N;
    printf("loop floor (sink += i): %.2f ns/iter\n", base);
    for (int on = 0; on <= 1; on++) {
        hv_idl_wfi_on = on; hv_idl_pc_on = on;
        t0 = now_ns(); for (uint64_t i = 0; i < N; i++) { hv_idl_pc_sample(c, i); sink += i; }
        double pc = (now_ns() - t0) / (double)N - base;
        t0 = now_ns(); for (uint64_t i = 0; i < M; i++) { hv_idl_wfi_enter(c, 6000000, 3000000 + i); hv_idl_wfi_exit(c, 240000, 240000, (int)(i & 1), 0); }
        double wf = (now_ns() - t0) / (double)M;
        printf("knobs %s: pc_sample (1 call per dispatch, 1/%u sampled): +%.2f ns/dispatch | wfi enter+exit: %.1f ns per WFI\n", on ? "ON " : "OFF", HV_IDL_PC_EVERY, pc, wf);
    }
    hv_idl_wfi_on = hv_idl_pc_on = 1;
    char out[HV_IDL_LINE_MAX];
    t0 = now_ns(); for (int i = 0; i < 20000; i++) { hv_idl_wfi_report(out, sizeof out, 10, 1, 4); hv_idl_pc_report(out, sizeof out, 10, 1, 4); }
    printf("reports (wfi + pc-hist for 4 vCPUs, every 10 s): %.2f us per pair\n", (now_ns() - t0) / 20000.0 / 1000.0);
    FILE *dn = fopen("/dev/null", "w");
    const char *ln = "g7-mem: t=10s rss=1MiB peak=2MiB\n";
    for (int on = 0; on <= 1; on++) { hv_idl_vmclk_on = on; t0 = now_ns(); for (int i = 0; i < 1000000; i++) hv_idl_put_stamped(ln, dn); printf("mono stamp %s: %.1f ns per line (fprintf to /dev/null)\n", on ? "ON " : "OFF", (now_ns() - t0) / 1e6); }
    fclose(dn); free(c);
    return 0;
}
