#ifndef HENGEVM_IDLEDIAG_H
#define HENGEVM_IDLEDIAG_H
/* DIAGNOSTIC ONLY (INSTR-001): what is a guest vCPU waiting for while it sits in WFI, and where does it run when it is not asleep.
   It changes no behaviour: nothing here is read back by the engine, no event or timer is forced, no lock is taken, nothing the guest can see is touched.
   Header-only; the tables are weak definitions so every translation unit that includes this header shares one copy (same scheme as core/waitdiag.h).

   Three things are recorded, each by the thread that owns the data and each with relaxed atomic loads/stores only:
     1. WFI (core/dispatch.c wait_for_interrupt): per vCPU, entries / exits / why the sleep ended, and at every entry the guest's own timer state:
          until   = the engine's effective next timer deadline (m->tick's return value: the earlier of the enabled, unmasked, not-yet-fired CNTV / CNTP timers) minus the host counter
          cntv    = CNTV_CVAL_EL0 - (host counter - CNTVOFF)   (what the guest's virtual counter still has to count; only while CNTV_CTL.ENABLE is set)
          cntp    = CNTP_CVAL_EL0 - host counter                (same for the physical timer)
        all in 24 MHz ticks internally, reported in ms. min / max / last are over the entries since the previous report. A WFI sleeps at most 10 ms by itself (the engine's cap), so a
        30 s guest gap shows up as ~3000 entries whose `until` stays large (or has no timer at all: no_timer): that is the evidence this records.
     2. Per-vCPU PC histogram: every HV_IDL_PC_EVERY-th dispatcher iteration of a vCPU (the existing per-CPU counter in dispatch.c, no clock read) the guest PC is put into a bucket of
        2^HV_IDL_PC_SHIFT bytes (16 MiB) of guest virtual address, separately for EL0 / EL1, and the PC at each WFI entry is counted the same way (flag wfi). Sampled per DISPATCH, not per
        unit of time: a vCPU that spins inside one chained block or sleeps in WFI is under-represented in the samples; the WFI entry counts cover the sleeping side.
     3. Guest virtual time against host time (hv_idl_vtime_line): the guest's virtual counter is the host's 24 MHz counter minus CNTVOFF (core/sysreg.c), there is no scaling, so the
        ratio is 1.000 by construction unless the host counter or CNTVOFF itself jumped; the line proves that on the device instead of assuming it.
   Clock: every ms stamp in the lines below is CLOCK_MONOTONIC (mono_ms = ms since the boot of the host, the same for every thread and every process). The runner's t=<s>s is seconds since the
   start of its main loop; `t_ms` in the INJECT lines is ms since the runner's start. mono_ms is the one key to join all of them (host/ui_runner_vm_clone.c, devices/pvg_lite.c, devices/pvg_lagfx.c).

   Knobs (read once by hv_idl_configure() from the environment AFTER the runner's HV_* scrub, so the names are G7_*): G7_DIAG_WFI, G7_DIAG_PCHIST, G7_DIAG_VMCLK; "0" turns one off, anything else
   or unset = the default (all ON: a WFI entry already costs a mutex and a timed condvar wait, the PC sample is one AND and a branch per dispatch plus a few stores every 1024th). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dispatch.h"   /* machine.h, cpu.h */

#define HV_IDL_CPUS HV_MAX_CPUS
#define HV_IDL_PC_SHIFT 24            /* 16 MiB buckets */
#define HV_IDL_PC_EVERY 1024u         /* one sample per this many dispatcher iterations of a vCPU (power of two) */
#define HV_IDL_PC_SLOTS 64            /* distinct (bucket, el, wfi) keys per vCPU; more are counted in `overflow` */
#define HV_IDL_TT_SLOTS 32            /* distinct (TTBR0 base, ASID) keys per vCPU for the same samples; more are counted in `tt_overflow` */
#define HV_IDL_LINE_MAX 6144
#define HV_IDL_TICKS_PER_MS 24000.0

__attribute__((weak)) int hv_idl_wfi_on = 1;
__attribute__((weak)) int hv_idl_pc_on = 1;
__attribute__((weak)) int hv_idl_vmclk_on = 1;

typedef struct { int64_t min, max, last; uint64_t n; } HvIdlWin;   /* written only by the owning vCPU thread; reset there on request */

typedef struct {
    uint64_t key;     /* 0 = free; else ((pc >> HV_IDL_PC_SHIFT) << 3) | 4 | (wfi << 1) | el1 */
    uint64_t count;
} HvIdlPcSlot;

typedef struct {
    /* cumulative counters (only this vCPU's thread writes) */
    uint64_t in, imm, out, out_timeout, out_woken, out_irq, no_timer, masked_timer, sleep_ticks;
    /* window state */
    uint32_t reset_req;                  /* set by the reader after it read the window; the owning thread clears the window at its next WFI entry */
    HvIdlWin until, cntv, cntp;
    uint64_t sleep_max_ticks;
    uint64_t last_v_ctl, last_v_cval, last_p_ctl, last_p_cval, last_pc;
    /* PC histogram */
    uint64_t pc_samples, pc_overflow;
    HvIdlPcSlot pc[HV_IDL_PC_SLOTS];
    /* address space of the same PC samples (TTBR0_EL1 base + ASID); written only at the sampled dispatch, from the cpu struct's own copy of the registers (no system register is executed, no lock) */
    uint64_t tt_overflow;
    HvIdlPcSlot tt[HV_IDL_TT_SLOTS];   /* key = (TTBR0_EL1 & 0x0000fffffffffffe) | asid << 48 | 1 */
} __attribute__((aligned(128))) HvIdlCpu;

__attribute__((weak)) HvIdlCpu hv_idl_cpu[HV_IDL_CPUS];

#define HV_IDL_LD(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define HV_IDL_ST(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELAXED)
#define HV_IDL_INC(x, d) HV_IDL_ST(x, HV_IDL_LD(x) + (uint64_t)(d))   /* single writer: no locked instruction */

static inline int hv_idl_env_flag(const char *name) { const char *e = getenv(name); return !(e && e[0] == '0' && !e[1]); }
/* Reads the three knobs. Call once, before the machine starts (single thread). */
static inline void hv_idl_configure(void) {
    hv_idl_wfi_on = hv_idl_env_flag("G7_DIAG_WFI");
    hv_idl_pc_on = hv_idl_env_flag("G7_DIAG_PCHIST");
    hv_idl_vmclk_on = hv_idl_env_flag("G7_DIAG_VMCLK");
}

/* CLOCK_MONOTONIC in ms: the common key of every diagnostic line that carries a time. */
static inline uint64_t hv_idl_mono_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec; }
static inline uint64_t hv_idl_mono_ms(void) { return hv_idl_mono_ns() / 1000000ull; }

static inline void hv_idl_win_add(HvIdlWin *w, int64_t v) {
    uint64_t n = HV_IDL_LD(w->n);
    if (!n) { HV_IDL_ST(w->min, v); HV_IDL_ST(w->max, v); }
    else { if (v < w->min) HV_IDL_ST(w->min, v); if (v > w->max) HV_IDL_ST(w->max, v); }
    HV_IDL_ST(w->last, v);
    HV_IDL_ST(w->n, n + 1);
}

/* WFI entered with an interrupt line already up (the engine returns at once, nothing sleeps). */
static inline void hv_idl_wfi_imm(HvCpu *cpu) {
    if (!hv_idl_wfi_on || cpu->index >= HV_IDL_CPUS) return;
    HvIdlCpu *s = &hv_idl_cpu[cpu->index];
    HV_IDL_INC(s->in, 1); HV_IDL_INC(s->imm, 1);
}

/* ASID of the running address space: TCR_EL1.A1 (bit 22) says which of TTBR0 / TTBR1 holds it; TCR_EL1.AS (bit 36) 0 = only the low 8 bits are an ASID. */
static inline uint64_t hv_idl_tt_key(const HvCpu *cpu) {
    uint64_t tcr = cpu->tcr_el1, src = (tcr >> 22) & 1 ? cpu->ttbr1_el1 : cpu->ttbr0_el1, asid = (src >> 48) & ((tcr >> 36) & 1 ? 0xffffull : 0xffull);
    return (cpu->ttbr0_el1 & 0x0000fffffffffffeull) | (asid << 48) | 1ull;
}
static inline void hv_idl_tt_add(HvIdlCpu *s, uint64_t key) {
    uint32_t h = (uint32_t)((key * 0x9e3779b97f4a7c15ull) >> 59);   /* 5 bits = HV_IDL_TT_SLOTS */
    for (uint32_t i = 0; i < 8; i++) {
        HvIdlPcSlot *sl = &s->tt[(h + i) & (HV_IDL_TT_SLOTS - 1)];
        uint64_t k = __atomic_load_n(&sl->key, __ATOMIC_RELAXED);
        if (k == key) { HV_IDL_INC(sl->count, 1); return; }
        if (!k) { HV_IDL_ST(sl->count, 1); __atomic_store_n(&sl->key, key, __ATOMIC_RELEASE); return; }
    }
    HV_IDL_INC(s->tt_overflow, 1);
}

static inline void hv_idl_pc_note_wfi(HvIdlCpu *s, HvCpu *cpu);

/* WFI is about to sleep. `deadline` = what m->tick returned (host counter units, 0 = no armed, unmasked timer), `now` = the host counter just read by the caller. */
static inline void hv_idl_wfi_enter(HvCpu *cpu, uint64_t deadline, uint64_t now) {
    if (!hv_idl_wfi_on || cpu->index >= HV_IDL_CPUS) return;
    HvIdlCpu *s = &hv_idl_cpu[cpu->index];
    if (HV_IDL_LD(s->reset_req)) {
        HV_IDL_ST(s->reset_req, 0);
        HV_IDL_ST(s->until.n, 0); HV_IDL_ST(s->cntv.n, 0); HV_IDL_ST(s->cntp.n, 0); HV_IDL_ST(s->sleep_max_ticks, 0);
    }
    HV_IDL_INC(s->in, 1);
    uint64_t vct = now - cpu->cntvoff;
    uint64_t vc = cpu->cntv_ctl, vv = cpu->cntv_cval, pcx = cpu->cntp_ctl, pv = cpu->cntp_cval;
    HV_IDL_ST(s->last_v_ctl, vc); HV_IDL_ST(s->last_v_cval, vv); HV_IDL_ST(s->last_p_ctl, pcx); HV_IDL_ST(s->last_p_cval, pv); HV_IDL_ST(s->last_pc, cpu->pc);
    if (vc & 1) hv_idl_win_add(&s->cntv, (int64_t)(vv - vct));
    if (pcx & 1) hv_idl_win_add(&s->cntp, (int64_t)(pv - now));
    if (((vc & 3) == 3) || ((pcx & 3) == 3)) HV_IDL_INC(s->masked_timer, 1);   /* enabled but IMASK set: it can fire in the compare but raises no interrupt */
    if (!deadline) HV_IDL_INC(s->no_timer, 1);
    else hv_idl_win_add(&s->until, (int64_t)(deadline - now));
    /* the PC of the WFI itself goes into the histogram too (flag wfi); hv_idl_pc_add is defined below, so this is a forward use through the helper */
    hv_idl_pc_note_wfi(s, cpu);
}

/* The key of a PC. */
static inline uint64_t hv_idl_pc_key(uint64_t pc, uint32_t el, int wfi) { return ((pc >> HV_IDL_PC_SHIFT) << 3) | 4u | ((uint64_t)(wfi ? 1 : 0) << 1) | (el ? 1u : 0u); }

static inline void hv_idl_pc_add(HvIdlCpu *s, uint64_t key) {
    uint32_t h = (uint32_t)((key * 0x9e3779b97f4a7c15ull) >> 58);   /* 6 bits = HV_IDL_PC_SLOTS */
    for (uint32_t i = 0; i < 8; i++) {
        HvIdlPcSlot *sl = &s->pc[(h + i) & (HV_IDL_PC_SLOTS - 1)];
        uint64_t k = __atomic_load_n(&sl->key, __ATOMIC_RELAXED);
        if (k == key) { HV_IDL_INC(sl->count, 1); return; }
        if (!k) { HV_IDL_ST(sl->count, 1); __atomic_store_n(&sl->key, key, __ATOMIC_RELEASE); return; }
    }
    HV_IDL_INC(s->pc_overflow, 1);
}

static inline void hv_idl_pc_note_wfi(HvIdlCpu *s, HvCpu *cpu) { if (hv_idl_pc_on) hv_idl_pc_add(s, hv_idl_pc_key(cpu->pc, cpu->el, 1)); }

/* Called by the dispatcher on its own per-CPU counter: `n` is that counter, so no clock is read and the test is one AND. */
static inline void hv_idl_pc_sample(HvCpu *cpu, uint64_t n) {
    if (!hv_idl_pc_on || (n & (HV_IDL_PC_EVERY - 1)) != 0 || cpu->index >= HV_IDL_CPUS) return;
    HvIdlCpu *s = &hv_idl_cpu[cpu->index];
    HV_IDL_INC(s->pc_samples, 1);
    hv_idl_pc_add(s, hv_idl_pc_key(cpu->pc, cpu->el, 0));
    hv_idl_tt_add(s, hv_idl_tt_key(cpu));
}

/* Back from the sleep. dt/wait are host ticks; woken = the wake flag was set (a device / GIC / other CPU woke it), else the timed wait ran out; irq = an interrupt line is up now. */
static inline void hv_idl_wfi_exit(HvCpu *cpu, uint64_t dt, uint64_t wait, int woken, int irq) {
    if (!hv_idl_wfi_on || cpu->index >= HV_IDL_CPUS) return;
    HvIdlCpu *s = &hv_idl_cpu[cpu->index];
    (void)wait;
    HV_IDL_INC(s->out, 1);
    if (woken) HV_IDL_INC(s->out_woken, 1); else HV_IDL_INC(s->out_timeout, 1);
    if (irq) HV_IDL_INC(s->out_irq, 1);
    HV_IDL_INC(s->sleep_ticks, dt);
    if (dt > HV_IDL_LD(s->sleep_max_ticks)) HV_IDL_ST(s->sleep_max_ticks, dt);
}

/* Writes `s` (one or more '\n'-ended lines) to f with " mono_ms=<CLOCK_MONOTONIC ms>" appended at the END of every line, so the existing prefix / field parsers of those lines are unaffected.
   Off (G7_DIAG_VMCLK=0): the text is written unchanged. The ms is read once per call, so all lines of one call share it. */
static inline void hv_idl_put_stamped(const char *s, FILE *f) {
    if (!hv_idl_vmclk_on) { fputs(s, f); return; }
    uint64_t ms = hv_idl_mono_ms();
    while (*s) {
        const char *e = strchr(s, '\n');
        if (!e) { fputs(s, f); return; }
        fwrite(s, 1, (size_t)(e - s), f);
        fprintf(f, " mono_ms=%llu\n", (unsigned long long)ms);
        s = e + 1;
    }
}

/* ---- reader (the runner's main thread, every 10 s) ---- */
#define HV_IDL_APPEND(...) do { if (len + 1 < cap) { int k_ = snprintf(out + len, cap - len, __VA_ARGS__); if (k_ > 0) len = len + (size_t)k_ < cap ? len + (size_t)k_ : cap - 1; } } while (0)

static inline int hv_idl_fmt_win(char *b, size_t cap, const HvIdlWin *w, uint64_t n_valid) {
    if (!n_valid) return snprintf(b, cap, "none");
    return snprintf(b, cap, "%.3f/%.3f/%.3f", (double)w->min / HV_IDL_TICKS_PER_MS, (double)w->max / HV_IDL_TICKS_PER_MS, (double)w->last / HV_IDL_TICKS_PER_MS);
}

/* One line per vCPU that ever entered WFI (nothing when the knob is off):
     g7-wfi: t=<s>s mono_ms=<ms> cpu<i> in=<n>(+<d>) imm=<d> out=<d> timeout=<d> woken=<d> irq_at_exit=<d> no_timer=<d> masked=<d> | until_ms min/max/last=<..>|none n=<n> | cntv_left_ms min/max/last=<..>|none n=<n> ctl=0x<> cval=0x<> | cntp_left_ms min/max/last=<..>|none n=<n> ctl=0x<> cval=0x<> | sleep_ms max=<x> total=<x>(+<d>) | last_wfi_pc=0x<>
   (+<d> / bare <d> = since the previous line; until/cntv/cntp windows cover the entries since the previous line; `none` = no entry in that window had such a timer). */
static inline size_t hv_idl_wfi_report(char *out, size_t cap, uint64_t t_s, uint64_t mono_ms, int ncpus) {
    static uint64_t p_in[HV_IDL_CPUS], p_imm[HV_IDL_CPUS], p_out[HV_IDL_CPUS], p_to[HV_IDL_CPUS], p_wk[HV_IDL_CPUS], p_irq[HV_IDL_CPUS], p_nt[HV_IDL_CPUS], p_mk[HV_IDL_CPUS], p_sl[HV_IDL_CPUS];
    size_t len = 0;
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!hv_idl_wfi_on) return 0;
    for (int i = 0; i < ncpus && i < HV_IDL_CPUS; i++) {
        HvIdlCpu *s = &hv_idl_cpu[i];
        uint64_t in = HV_IDL_LD(s->in);
        if (!in) continue;
        uint64_t imm = HV_IDL_LD(s->imm), o = HV_IDL_LD(s->out), to = HV_IDL_LD(s->out_timeout), wk = HV_IDL_LD(s->out_woken), irq = HV_IDL_LD(s->out_irq), nt = HV_IDL_LD(s->no_timer), mk = HV_IDL_LD(s->masked_timer), sl = HV_IDL_LD(s->sleep_ticks);
        int fresh = in != p_in[i];   /* no WFI entry since the previous line: the windows hold old data */
        HvIdlWin u = s->until, v = s->cntv, p = s->cntp;
        uint64_t un = fresh ? HV_IDL_LD(s->until.n) : 0, vn = fresh ? HV_IDL_LD(s->cntv.n) : 0, pn = fresh ? HV_IDL_LD(s->cntp.n) : 0;
        char bu[96], bv[96], bp[96];
        hv_idl_fmt_win(bu, sizeof bu, &u, un); hv_idl_fmt_win(bv, sizeof bv, &v, vn); hv_idl_fmt_win(bp, sizeof bp, &p, pn);
        HV_IDL_APPEND("g7-wfi: t=%llus mono_ms=%llu cpu%d in=%llu(+%llu) imm=%llu out=%llu timeout=%llu woken=%llu irq_at_exit=%llu no_timer=%llu masked=%llu | until_ms min/max/last=%s n=%llu"
                      " | cntv_left_ms min/max/last=%s n=%llu ctl=0x%llx cval=0x%llx | cntp_left_ms min/max/last=%s n=%llu ctl=0x%llx cval=0x%llx | sleep_ms max=%.3f total=%.1f(+%.1f) | last_wfi_pc=0x%llx\n",
                      (unsigned long long)t_s, (unsigned long long)mono_ms, i, (unsigned long long)in, (unsigned long long)(in - p_in[i]), (unsigned long long)(imm - p_imm[i]), (unsigned long long)(o - p_out[i]),
                      (unsigned long long)(to - p_to[i]), (unsigned long long)(wk - p_wk[i]), (unsigned long long)(irq - p_irq[i]), (unsigned long long)(nt - p_nt[i]), (unsigned long long)(mk - p_mk[i]),
                      bu, (unsigned long long)un, bv, (unsigned long long)vn, (unsigned long long)HV_IDL_LD(s->last_v_ctl), (unsigned long long)HV_IDL_LD(s->last_v_cval),
                      bp, (unsigned long long)pn, (unsigned long long)HV_IDL_LD(s->last_p_ctl), (unsigned long long)HV_IDL_LD(s->last_p_cval),
                      (double)HV_IDL_LD(s->sleep_max_ticks) / HV_IDL_TICKS_PER_MS, (double)sl / HV_IDL_TICKS_PER_MS, (double)(sl - p_sl[i]) / HV_IDL_TICKS_PER_MS, (unsigned long long)HV_IDL_LD(s->last_pc));
        p_in[i] = in; p_imm[i] = imm; p_out[i] = o; p_to[i] = to; p_wk[i] = wk; p_irq[i] = irq; p_nt[i] = nt; p_mk[i] = mk; p_sl[i] = sl;
        HV_IDL_ST(s->reset_req, 1);   /* the owning thread clears its window at its next entry */
    }
    return len;
}

/* One line, the PC histogram of the last window (since the previous call) for every vCPU, top HV_IDL_PC_TOP buckets each:
     g7-pc-hist: t=<s>s mono_ms=<ms> every=<N> dispatches bucket=16MiB | cpu<i> samples=<d> overflow=<d> [el1@0x<bucket base>=<d> wfi/el1@0x...=<d> el0@... ] | cpu<j> ...
   wfi/elN = counted at WFI entry (where the vCPU went to sleep), elN = counted at a dispatcher iteration.
   At the END of the line (after every cpu part) one part per vCPU names the address space of the same dispatcher samples (WFI entries are not in it):
     | ttbr0 c<i> n=<d> overflow=<d> [0x<TTBR0 base>/a<ASID>=<d> ...top HV_IDL_TT_TOP]
   base = TTBR0_EL1 bits 47:1 (as 0x<hex>), ASID per TCR_EL1.A1/AS; a kernel (EL1, TTBR1) sample carries the TTBR0 of the user task it ran for. A parser that splits on " | " and
   wants "cpu<i> samples=" is not affected (these parts start with "ttbr0 c"). */
#define HV_IDL_PC_TOP 5
#define HV_IDL_TT_TOP 5
static inline size_t hv_idl_pc_report(char *out, size_t cap, uint64_t t_s, uint64_t mono_ms, int ncpus) {
    static uint64_t prev_cnt[HV_IDL_CPUS][HV_IDL_PC_SLOTS], prev_samples[HV_IDL_CPUS], prev_over[HV_IDL_CPUS];
    size_t len = 0;
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!hv_idl_pc_on) return 0;
    HV_IDL_APPEND("g7-pc-hist: t=%llus mono_ms=%llu every=%u dispatches bucket=%uMiB", (unsigned long long)t_s, (unsigned long long)mono_ms, (unsigned)HV_IDL_PC_EVERY, 1u << (HV_IDL_PC_SHIFT - 20));
    for (int i = 0; i < ncpus && i < HV_IDL_CPUS; i++) {
        HvIdlCpu *s = &hv_idl_cpu[i];
        uint64_t smp = HV_IDL_LD(s->pc_samples), ov = HV_IDL_LD(s->pc_overflow);
        uint64_t d[HV_IDL_PC_SLOTS], k[HV_IDL_PC_SLOTS];
        for (int j = 0; j < HV_IDL_PC_SLOTS; j++) {
            k[j] = __atomic_load_n(&s->pc[j].key, __ATOMIC_ACQUIRE);
            uint64_t c = k[j] ? HV_IDL_LD(s->pc[j].count) : 0;
            d[j] = c >= prev_cnt[i][j] ? c - prev_cnt[i][j] : c;
            prev_cnt[i][j] = c;
        }
        HV_IDL_APPEND(" | cpu%d samples=%llu overflow=%llu [", i, (unsigned long long)(smp - prev_samples[i]), (unsigned long long)(ov - prev_over[i]));
        prev_samples[i] = smp; prev_over[i] = ov;
        for (int top = 0; top < HV_IDL_PC_TOP; top++) {
            int b = -1;
            for (int j = 0; j < HV_IDL_PC_SLOTS; j++) if (d[j] && (b < 0 || d[j] > d[b])) b = j;
            if (b < 0) break;
            HV_IDL_APPEND("%s%s%s@0x%llx=%llu", top ? " " : "", (k[b] & 2) ? "wfi/" : "", (k[b] & 1) ? "el1" : "el0", (unsigned long long)((k[b] >> 3) << HV_IDL_PC_SHIFT), (unsigned long long)d[b]);
            d[b] = 0;
        }
        HV_IDL_APPEND("]");
    }
    {   static uint64_t prev_tt[HV_IDL_CPUS][HV_IDL_TT_SLOTS], prev_tover[HV_IDL_CPUS];
        for (int i = 0; i < ncpus && i < HV_IDL_CPUS; i++) {
            HvIdlCpu *s = &hv_idl_cpu[i];
            uint64_t d[HV_IDL_TT_SLOTS], k[HV_IDL_TT_SLOTS], tot = 0, ov = HV_IDL_LD(s->tt_overflow);
            for (int j = 0; j < HV_IDL_TT_SLOTS; j++) {
                k[j] = __atomic_load_n(&s->tt[j].key, __ATOMIC_ACQUIRE);
                uint64_t c = k[j] ? HV_IDL_LD(s->tt[j].count) : 0;
                d[j] = c >= prev_tt[i][j] ? c - prev_tt[i][j] : c;
                prev_tt[i][j] = c; tot += d[j];
            }
            HV_IDL_APPEND(" | ttbr0 c%d n=%llu overflow=%llu [", i, (unsigned long long)tot, (unsigned long long)(ov - prev_tover[i]));
            prev_tover[i] = ov;
            for (int top = 0; top < HV_IDL_TT_TOP; top++) {
                int b = -1;
                for (int j = 0; j < HV_IDL_TT_SLOTS; j++) if (d[j] && (b < 0 || d[j] > d[b])) b = j;
                if (b < 0) break;
                HV_IDL_APPEND("%s0x%llx/a%llu=%llu", top ? " " : "", (unsigned long long)(k[b] & 0x0000fffffffffffeull), (unsigned long long)(k[b] >> 48), (unsigned long long)d[b]);
                d[b] = 0;
            }
            HV_IDL_APPEND("]");
        }
    }
    HV_IDL_APPEND("\n");
    return len;
}

/* Guest virtual time against host time since the previous call:
     g7-vtime: t=<s>s mono_ms=<ms> host_ms=<d> guest_vct_ms=<d> ratio=<guest/host> vct_ms=<abs> cntvoff_ticks=<n> (guest virtual counter = host 24 MHz counter - CNTVOFF, no scaling)
   `ticks` = the host counter (hv_counter()), `cntvoff` = cpu0's CNTVOFF, `mono_ns` = hv_idl_mono_ns() taken by the caller at the same moment. First call: only the baseline is set (nothing printed). */
static inline size_t hv_idl_vtime_line(char *out, size_t cap, uint64_t t_s, uint64_t mono_ns, uint64_t ticks, uint64_t cntvoff) {
    static uint64_t p_mono, p_vct;
    size_t len = 0;
    if (!out || !cap) return 0;
    out[0] = 0;
    uint64_t vct = ticks - cntvoff;
    if (!p_mono) { p_mono = mono_ns; p_vct = vct; return 0; }
    double host_ms = (double)(mono_ns - p_mono) / 1e6, guest_ms = (double)(vct - p_vct) / HV_IDL_TICKS_PER_MS;
    HV_IDL_APPEND("g7-vtime: t=%llus mono_ms=%llu host_ms=%.3f guest_vct_ms=%.3f ratio=%.6f vct_ms=%.1f cntvoff_ticks=%llu (guest virtual counter = host 24 MHz counter - CNTVOFF, no scaling)\n",
                  (unsigned long long)t_s, (unsigned long long)(mono_ns / 1000000ull), host_ms, guest_ms, host_ms > 0 ? guest_ms / host_ms : 0.0, (double)vct / HV_IDL_TICKS_PER_MS, (unsigned long long)cntvoff);
    p_mono = mono_ns; p_vct = vct;
    return len;
}
#undef HV_IDL_APPEND

#endif
