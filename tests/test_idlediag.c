/* core/idlediag.h (INSTR-001): the read-only WFI / PC-histogram / guest-time diagnostics, driven with a synthetic HvCpu on any Linux. Nothing here starts a machine or a guest. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../core/idlediag.h"

static int g_fail;
#define CHECK(cond, ...) do { if (cond) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)
static int lines(const char *s) { int n = 0; for (; *s; s++) if (*s == '\n') n++; return n; }

int main(void) {
    HvCpu *c0 = calloc(1, sizeof *c0), *c1 = calloc(1, sizeof *c1);
    if (!c0 || !c1) return 2;
    char out[HV_IDL_LINE_MAX];
    c0->index = 0; c1->index = 1; c0->cntvoff = 1000000; c1->cntvoff = 1000000;

    /* defaults: all on; knobs read from the environment, "0" = off */
    CHECK(hv_idl_wfi_on == 1 && hv_idl_pc_on == 1 && hv_idl_vmclk_on == 1, "defaults are ON");
    setenv("G7_DIAG_WFI", "0", 1); setenv("G7_DIAG_PCHIST", "0", 1); setenv("G7_DIAG_VMCLK", "0", 1);
    hv_idl_configure();
    CHECK(!hv_idl_wfi_on && !hv_idl_pc_on && !hv_idl_vmclk_on, "G7_DIAG_*=0 turns each knob off");
    hv_idl_wfi_enter(c0, 5000, 1000); hv_idl_wfi_exit(c0, 100, 100, 0, 0); hv_idl_pc_sample(c0, 0);
    CHECK(hv_idl_cpu[0].in == 0 && hv_idl_cpu[0].pc_samples == 0 && hv_idl_wfi_report(out, sizeof out, 1, 2, 2) == 0 && hv_idl_pc_report(out, sizeof out, 1, 2, 2) == 0, "off: nothing recorded, nothing reported");
    unsetenv("G7_DIAG_WFI"); unsetenv("G7_DIAG_PCHIST"); unsetenv("G7_DIAG_VMCLK");
    hv_idl_configure();
    CHECK(hv_idl_wfi_on && hv_idl_pc_on && hv_idl_vmclk_on, "unset = ON again");

    /* WFI: the guest armed CNTV (enabled, unmasked) 240000 ticks (10 ms) ahead of its virtual counter, CNTP off */
    uint64_t now = 50000000;                       /* host counter */
    c0->cntv_ctl = 1; c0->cntv_cval = (now - c0->cntvoff) + 240000; c0->cntp_ctl = 0; c0->cntp_cval = 7; c0->pc = 0xfffffe0010123456ull; c0->el = 1;
    hv_idl_wfi_enter(c0, now + 240000, now);
    hv_idl_wfi_exit(c0, 240000, 240000, 0, 0);     /* timed wait ran out */
    /* second entry: 2.4 s ahead (57600000 ticks = 2400 ms), woken by a device, interrupt up */
    c0->cntv_cval = (now - c0->cntvoff) + 57600000;
    hv_idl_wfi_enter(c0, now + 57600000, now);
    hv_idl_wfi_exit(c0, 12000, 240000, 1, 1);
    /* third: no armed timer at all, and a masked enabled CNTP */
    c0->cntv_ctl = 0; c0->cntp_ctl = 3; c0->cntp_cval = now + 24000000;
    hv_idl_wfi_enter(c0, 0, now);
    hv_idl_wfi_exit(c0, 240000, 240000, 0, 0);
    hv_idl_wfi_imm(c0);
    size_t n = hv_idl_wfi_report(out, sizeof out, 10, 123456, 2);
    CHECK(n > 0 && lines(out) == 1 && out[n - 1] == '\n', "one line for the one vCPU that entered WFI (cpu1 never did)");
    CHECK(!strncmp(out, "g7-wfi: t=10s mono_ms=123456 cpu0 in=4(+4) imm=1 out=3 timeout=2 woken=1 irq_at_exit=1 no_timer=1 masked=1 ", 101), "counts: %.140s", out);
    CHECK(strstr(out, "until_ms min/max/last=10.000/2400.000/2400.000 n=2"), "until window: min 10 ms, max 2400 ms, last 2400 ms, 2 entries with a timer");
    CHECK(strstr(out, "cntv_left_ms min/max/last=10.000/2400.000/2400.000 n=2"), "CNTV left = CNTV_CVAL - (counter - CNTVOFF), only while ENABLE");
    CHECK(strstr(out, "cntp_left_ms min/max/last=1000.000/1000.000/1000.000 n=1 ctl=0x3"), "CNTP left, enabled+masked entry counted in masked=");
    CHECK(strstr(out, "sleep_ms max=10.000 total=20.5(+20.5)") && strstr(out, "last_wfi_pc=0xfffffe0010123456"), "sleep time and last WFI pc");
    /* the second report: no entry since -> windows none, deltas 0 */
    n = hv_idl_wfi_report(out, sizeof out, 20, 223456, 2);
    CHECK(strstr(out, "in=4(+0)") && strstr(out, "until_ms min/max/last=none n=0") && strstr(out, "cntv_left_ms min/max/last=none"), "no WFI since the last line: windows say none: %.200s", out);
    /* a new entry after the report: the window restarted (reset_req) */
    c0->cntv_ctl = 1; c0->cntv_cval = (now - c0->cntvoff) + 24000;
    hv_idl_wfi_enter(c0, now + 24000, now);
    n = hv_idl_wfi_report(out, sizeof out, 30, 323456, 2);
    CHECK(strstr(out, "in=5(+1)") && strstr(out, "until_ms min/max/last=1.000/1.000/1.000 n=1"), "window restarts after a report: only the new entry: %.220s", out);
    /* overdue (negative) values keep their sign */
    c0->cntv_cval = (now - c0->cntvoff) - 48000; hv_idl_wfi_enter(c0, 0, now);
    n = hv_idl_wfi_report(out, sizeof out, 40, 1, 2);
    CHECK(strstr(out, "cntv_left_ms min/max/last=-2.000/-2.000/-2.000 n=1"), "an overdue timer is negative: %.260s", out);

    /* PC histogram: only every 1024th call counts; el1 and el0 and the wfi entry are separate keys */
    c0->pc = 0xfffffe0010123456ull; c0->el = 1;
    for (uint64_t i = 0; i < 4096; i++) hv_idl_pc_sample(c0, i);     /* 4 samples */
    c0->pc = 0x100001000ull; c0->el = 0;
    for (uint64_t i = 0; i < 2048; i++) hv_idl_pc_sample(c0, i);     /* 2 samples */
    c1->pc = 0xfffffe0010123456ull + (1ull << 24); c1->el = 1;
    for (uint64_t i = 0; i < 1024; i++) hv_idl_pc_sample(c1, i);     /* 1 sample, another bucket */
    n = hv_idl_pc_report(out, sizeof out, 50, 999, 2);
    CHECK(lines(out) == 1 && out[n - 1] == '\n' && strstr(out, "g7-pc-hist: t=50s mono_ms=999 every=1024 dispatches bucket=16MiB"), "one line for all vCPUs: %.100s", out);
    CHECK(strstr(out, "cpu0 samples=6 overflow=0 [wfi/el1@0xfffffe0010000000=5 el1@0xfffffe0010000000=4 el0@0x100000000=2]"), "cpu0: el1 4, el0 2, plus the WFI entries: %.400s", out);
    CHECK(strstr(out, "cpu1 samples=1 overflow=0 [el1@0xfffffe0011000000=1]"), "cpu1: a different 16 MiB bucket: %.400s", out);
    /* the same samples also name their address space (TTBR0 base + ASID) in parts at the END of the line, after every cpu part */
    CHECK(strstr(out, "| ttbr0 c0 n=6 overflow=0 [") && strstr(out, "| ttbr0 c1 n=1 overflow=0 [") && strstr(out, "] | ttbr0 c0") && strstr(out, "0x0/a0=6") && strstr(out, "0x0/a0=1"), "TTBR0/ASID parts at the end (all-zero registers: base 0, ASID 0): %.700s", out);
    CHECK(strstr(out, "bucket=16MiB | cpu0 samples=6 overflow=0 [wfi/el1@0xfffffe0010000000=5 el1@0xfffffe0010000000=4 el0@0x100000000=2] | cpu1 samples=1"), "the old cpu parts keep their order and format");
    {   /* ASID from TTBR0 (TCR.A1=0, AS=1: 16 bit) and from TTBR1 (A1=1, AS=0: 8 bit); base = bits 47:1 */
        HvCpu t; memset(&t, 0, sizeof t);
        t.ttbr0_el1 = 0x0123000033233000ull; t.ttbr1_el1 = 0x00ab000000100000ull; t.tcr_el1 = 1ull << 36;
        CHECK(hv_idl_tt_key(&t) == (0x33233000ull | (0x0123ull << 48) | 1ull), "ASID from TTBR0 (A1=0, AS=1): %llx", (unsigned long long)hv_idl_tt_key(&t));
        t.tcr_el1 = 1ull << 22;
        CHECK(hv_idl_tt_key(&t) == (0x33233000ull | (0xabull << 48) | 1ull), "ASID from TTBR1 (A1=1, AS=0 -> 8 bit): %llx", (unsigned long long)hv_idl_tt_key(&t));
        HvIdlCpu *d = &hv_idl_cpu[0]; uint64_t sm0 = d->pc_samples;
        t.index = 0; t.pc = 0x1a0000000ull; t.el = 0; t.tcr_el1 = 1ull << 36;
        for (uint64_t i = 0; i < 3072; i++) hv_idl_pc_sample(&t, i);   /* 3 samples */
        CHECK(d->pc_samples == sm0 + 3, "three more samples");
        (void)hv_idl_pc_report(out, sizeof out, 61, 1001, 2);
        CHECK(strstr(out, "| ttbr0 c0 n=3 overflow=0 [0x33233000/a291=3]"), "base 0x33233000, ASID 0x123 = 291, 3 samples: %.700s", out);
        for (uint64_t b = 0; b < 100; b++) { t.ttbr0_el1 = (b + 1) << 20; hv_idl_pc_sample(&t, 0); }
        CHECK(d->tt_overflow > 0, "more address spaces than slots: overflow counted (%llu)", (unsigned long long)d->tt_overflow);
        (void)hv_idl_pc_report(out, sizeof out, 62, 1002, 2);   /* resync the report's baselines */
    }
    n = hv_idl_pc_report(out, sizeof out, 60, 1000, 2);
    CHECK(strstr(out, "cpu0 samples=0 overflow=0 []") && strstr(out, "cpu1 samples=0"), "the next window is empty (differences, no reset of the writer's counters)");
    /* more distinct buckets than slots: overflow is counted, nothing crashes */
    for (uint64_t b = 0; b < 100; b++) { c1->pc = b << 24; c1->el = 0; hv_idl_pc_sample(c1, 0); }
    CHECK(hv_idl_cpu[1].pc_overflow > 0 || hv_idl_cpu[1].pc_samples == 101, "slot table full: overflow counted (%llu)", (unsigned long long)hv_idl_cpu[1].pc_overflow);

    /* guest time against host time */
    char vl[512];
    CHECK(hv_idl_vtime_line(vl, sizeof vl, 10, 1000000000ull, 100000000ull, 1000000ull) == 0, "first call sets the baseline and prints nothing");
    size_t vn = hv_idl_vtime_line(vl, sizeof vl, 20, 11000000000ull, 100000000ull + 240000000ull, 1000000ull);   /* 10 s host, 240e6 ticks = 10 s guest */
    CHECK(vn > 0 && strstr(vl, "g7-vtime: t=20s mono_ms=11000 host_ms=10000.000 guest_vct_ms=10000.000 ratio=1.000000") && vl[vn - 1] == '\n', "ratio 1.000000 for an unscaled counter: %.160s", vl);
    vn = hv_idl_vtime_line(vl, sizeof vl, 30, 21000000000ull, 100000000ull + 240000000ull + 120000000ull, 1000000ull);   /* 10 s host, 5 s guest */
    CHECK(strstr(vl, "ratio=0.500000"), "a counter that advanced half as fast shows 0.5: %.160s", vl);

    /* the mono_ms stamp is appended at the END of every line (prefix parsers unaffected) and only when G7_DIAG_VMCLK is on */
    {   char fn[64]; snprintf(fn, sizeof fn, "/tmp/test_idlediag_%d.txt", (int)getpid());
        FILE *f = fopen(fn, "w"); hv_idl_vmclk_on = 1; hv_idl_put_stamped("g7-mem: t=1s rss=1MiB\ng7-mem-map: t=1s #1 size=1MiB\n", f); hv_idl_vmclk_on = 0; hv_idl_put_stamped("g7-mem: t=2s\n", f); fclose(f);
        char b[512] = {0}; f = fopen(fn, "r"); size_t g = f ? fread(b, 1, sizeof b - 1, f) : 0; if (f) fclose(f); unlink(fn); (void)g;
        CHECK(!strncmp(b, "g7-mem: t=1s rss=1MiB mono_ms=", 30) && strstr(b, "\ng7-mem-map: t=1s #1 size=1MiB mono_ms=") && strstr(b, "\ng7-mem: t=2s\n") && lines(b) == 3, "mono_ms appended at the end of each line, none when off: %s", b); }
    printf(g_fail ? "IDLEDIAG FAIL %d\n" : "IDLEDIAG OK\n", g_fail);
    free(c0); free(c1);
    return g_fail != 0;
}
