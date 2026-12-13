#ifndef HENGEVM_G7_HOSTCPU_H
#define HENGEVM_G7_HOSTCPU_H
/* The G7 runner's host CPU line (compiled into host/g7_runner_real.c only; header-only so that tests/test_g7_hostcpu.c can include the same code).
   ONE line, written once at the start of the run, so that a crash export of a run on any phone shows which Arm features THAT phone's CPU reports:
     g7-hostcpu: hwcap=0x<hex> hwcap2=0x<hex> cores=<implementer>:<part>x<count>,... have=<feature names> guest_ids_missing_on_host=<feature names | none>
   hwcap and hwcap2 are the kernel's getauxval(AT_HWCAP) and getauxval(AT_HWCAP2) words (what the kernel says the CPU implements and lets user space use); cores come from the
   "CPU implementer" and "CPU part" lines of /proc/cpuinfo (one pair per core, counted); have is the decoded list of the bits that matter to this engine.
   guest_ids_missing_on_host: core/sysreg.c answers the guest's reads of ID_AA64PFR0/ISAR0/ISAR1 with a FIXED Apple-like set (HV_G7C_GUEST_* below, a copy that
   tools/g7-hostcpu-test.sh compares with core/sysreg.c), and the translator copies most guest data-processing and SIMD instructions to the host unchanged (core/translate.c,
   HV_INSN_COPY). The list names every feature the guest is told it has that the kernel does not report for this host: a guest that uses one of those instructions would
   raise SIGILL on this host. It is evidence for the next crash, not a decision: nothing here refuses, disables or changes anything.
   Numbers and fixed words only: no path, no identifier, no serial. A word the kernel does not give is printed as ? (or an empty list), never as a guess. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <sys/auxv.h>
#endif

/* the ID registers core/sysreg.c shows the guest (copy; tools/g7-hostcpu-test.sh fails if core/sysreg.c differs) */
#define HV_G7C_GUEST_PFR0  0x1100000001110011ull
#define HV_G7C_GUEST_ISAR0 0x0011100110212120ull
#define HV_G7C_GUEST_ISAR1 0x0000001110211011ull

typedef struct { uint64_t hwcap, hwcap2; int have; } HvG7Cpu;   /* have: 1 when the words came from the kernel, 0 when they could not be read */

/* One feature: its name, the guest ID field that advertises it (reg 0 = PFR0, 1 = ISAR0, 2 = ISAR1; the field is 4 bits at `shift`, advertised when its value >= `min`),
   and where the kernel reports it (word 1 = AT_HWCAP, 2 = AT_HWCAP2, bit). Bit numbers: the Linux arm64 uapi asm/hwcap.h. A feature with reg -1 is listed for the host only. */
typedef struct { const char *name; int reg, shift; unsigned min; int word; unsigned bit; } HvG7CapDef;

static const HvG7CapDef HV_G7C_DEFS[] = {
    {"fp",        -1,  0, 0, 1,  0}, {"asimd",     -1,  0, 0, 1,  1},
    {"fphp",       0, 16, 1, 1,  9}, {"asimdhp",    0, 20, 1, 1, 10},
    {"aes",        1,  4, 1, 1,  3}, {"pmull",      1,  4, 2, 1,  4},
    {"sha1",       1,  8, 1, 1,  5}, {"sha2",       1, 12, 1, 1,  6}, {"sha512",    1, 12, 2, 1, 21},
    {"crc32",      1, 16, 1, 1,  7}, {"atomics",    1, 20, 2, 1,  8}, {"asimdrdm",  1, 28, 1, 1, 12},
    {"sha3",       1, 32, 1, 1, 17}, {"asimddp",    1, 44, 1, 1, 20}, {"asimdfhm",  1, 48, 1, 1, 23},
    {"flagm",      1, 52, 1, 1, 27},
    {"dcpop",      2,  0, 1, 1, 16}, {"paca",       2,  4, 1, 1, 30}, {"jscvt",     2, 12, 1, 1, 13},
    {"fcma",       2, 16, 1, 1, 14}, {"lrcpc",      2, 20, 1, 1, 15}, {"ilrcpc",    2, 20, 2, 1, 26},
    {"pacg",       2, 28, 1, 1, 31}, {"frint",      2, 32, 1, 2,  8}, {"sb",        2, 36, 1, 1, 29},
    /* listed for the host only (the guest is not told it has them, so they are not a reason for a SIGILL, but they show what the CPU is) */
    {"dit",       -1,  0, 0, 1, 24}, {"ssbs",      -1,  0, 0, 1, 28}, {"flagm2",   -1,  0, 0, 2,  7},
    {"bf16",      -1,  0, 0, 2, 14}, {"i8mm",      -1,  0, 0, 2, 13}, {"bti",      -1,  0, 0, 2, 17},
    {"mte",       -1,  0, 0, 2, 18}, {"sve",       -1,  0, 0, 1, 22}, {"sve2",     -1,  0, 0, 2,  1},
};
#define HV_G7C_NDEFS ((int)(sizeof HV_G7C_DEFS / sizeof HV_G7C_DEFS[0]))

static inline int hv_g7c_host_has(const HvG7Cpu *c, const HvG7CapDef *d) {
    uint64_t w = d->word == 1 ? c->hwcap : c->hwcap2;
    return (int)((w >> d->bit) & 1u);
}

static inline int hv_g7c_guest_has(const HvG7CapDef *d, uint64_t pfr0, uint64_t isar0, uint64_t isar1) {
    if (d->reg < 0) return 0;
    uint64_t r = d->reg == 0 ? pfr0 : d->reg == 1 ? isar0 : isar1;
    return (unsigned)((r >> d->shift) & 0xfu) >= d->min;
}

/* The kernel's two words. On a system without getauxval (not Linux) have stays 0. */
static inline void hv_g7c_sample(HvG7Cpu *c) {
    memset(c, 0, sizeof *c);
#if defined(__linux__) && defined(__aarch64__)
    c->hwcap = (uint64_t)getauxval(AT_HWCAP);
    c->hwcap2 = (uint64_t)getauxval(AT_HWCAP2);
    c->have = 1;
#endif
}

/* "0x41:0xd05x6,0x41:0xd41x2" from the text of /proc/cpuinfo: every "CPU implementer" is paired with the next "CPU part"; equal pairs are counted, in order of first appearance.
   No such line (an x86 file, an empty file, NULL) gives "?". At most 8 distinct pairs are listed; more are folded into "+". */
static inline void hv_g7c_cores(const char *text, char *out, size_t cap) {
    if (!out || cap < 2) return;
    out[0] = 0;
    unsigned long imp[8], part[8]; int cnt[8]; int n = 0, extra = 0;
    unsigned long cur_imp = 0; int have_imp = 0;
    const char *p = text;
    while (p && *p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len < 200) {
            char ln[208]; memcpy(ln, p, len); ln[len] = 0;
            int is_imp = strncmp(ln, "CPU implementer", 15) == 0, is_part = strncmp(ln, "CPU part", 8) == 0;
            if (is_imp || is_part) {
                char *colon = strchr(ln, ':');
                if (colon) {
                    char *end = NULL; unsigned long v = strtoul(colon + 1, &end, 0);
                    if (end != colon + 1) {
                        if (is_imp) { cur_imp = v; have_imp = 1; }
                        else if (have_imp) {
                            int k = 0;
                            while (k < n && !(imp[k] == cur_imp && part[k] == v)) k++;
                            if (k < n) cnt[k]++;
                            else if (n < 8) { imp[n] = cur_imp; part[n] = v; cnt[n] = 1; n++; }
                            else extra++;
                            have_imp = 0;
                        }
                    }
                }
            }
        }
        p = eol ? eol + 1 : NULL;
    }
    if (n == 0) { snprintf(out, cap, "?"); return; }
    size_t used = 0;
    for (int k = 0; k < n; k++) {
        int w = snprintf(out + used, cap - used, "%s0x%lx:0x%lxx%d", k ? "," : "", imp[k], part[k], cnt[k]);
        if (w < 0 || (size_t)w >= cap - used) { out[cap - 1] = 0; return; }
        used += (size_t)w;
    }
    if (extra) snprintf(out + used, cap - used, "+");
}

/* The line (ends in one newline; shorter than 700 bytes). cpuinfo may be NULL. */
static inline int hv_g7c_line(char *out, size_t cap, const HvG7Cpu *c, const char *cpuinfo, uint64_t g_pfr0, uint64_t g_isar0, uint64_t g_isar1) {
    if (!out || cap < 16) return 0;
    char cores[160]; hv_g7c_cores(cpuinfo, cores, sizeof cores);
    char have[400], miss[300]; size_t hu = 0, mu = 0;
    have[0] = miss[0] = 0;
    for (int i = 0; i < HV_G7C_NDEFS; i++) {
        const HvG7CapDef *d = &HV_G7C_DEFS[i];
        if (!c->have) break;
        int host = hv_g7c_host_has(c, d);
        if (host && hu + strlen(d->name) + 2 < sizeof have) hu += (size_t)snprintf(have + hu, sizeof have - hu, "%s%s", hu ? "," : "", d->name);
        if (!host && hv_g7c_guest_has(d, g_pfr0, g_isar0, g_isar1) && mu + strlen(d->name) + 2 < sizeof miss) mu += (size_t)snprintf(miss + mu, sizeof miss - mu, "%s%s", mu ? "," : "", d->name);
    }
    int n;
    if (!c->have) n = snprintf(out, cap, "g7-hostcpu: hwcap=? hwcap2=? cores=%s have=? guest_ids_missing_on_host=?\n", cores);
    else n = snprintf(out, cap, "g7-hostcpu: hwcap=0x%llx hwcap2=0x%llx cores=%s have=%s guest_ids_missing_on_host=%s\n",
                      (unsigned long long)c->hwcap, (unsigned long long)c->hwcap2, cores, hu ? have : "none", mu ? miss : "none");
    if (n < 0) { out[0] = 0; return 0; }
    if ((size_t)n >= cap) { out[cap - 2] = '\n'; out[cap - 1] = 0; return (int)cap - 1; }
    return n;
}

#endif
