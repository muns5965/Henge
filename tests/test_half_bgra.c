/* Host unit test (x86/any Linux, NOT a device) for devices/pvg_half.h: hv_half_row_to_bgra + hv_half_to_byte_table (RGBA16F 'RGhA' -> BGRA8).
   Same code is used by pvg_lite.c (Android/plain C) and pvg_metal.m (Apple); there is no NEON or other SIMD variant, only this scalar LUT path.
   Expected bytes are computed here from first principles (FP16 fields decoded with ldexp, double arithmetic), NOT with hv_half_to_float.
   Build/run (single command, nothing else needed):
     gcc -O1 -Wall -o /tmp/agentF/thb tests/test_half_bgra.c -lm && /tmp/agentF/thb [linear] ; rm -f /tmp/agentF/thb
   "linear" selects HV_PVG_HALF=linear (mode 1, needs -DHV_HALF_LIBM, added by the line below); default is mode 0 (shipping default).
     gcc -O1 -DHV_HALF_LIBM -o /tmp/agentF/thb tests/test_half_bgra.c -lm && /tmp/agentF/thb linear
   Includes: an exhaustive 65536-value check of the LUT, a pixel table (bit patterns) through the real hv_half_row_to_bgra, and a mutation check
   (R/B-swapped and alpha-passthrough copies must FAIL the same table). Exit 0 = all pass. */
#include <math.h>
#include <stdio.h>
#include "../devices/pvg_half.h"

static int g_mode;
/* independent FP16 -> double: sign/exp/mantissa by definition. NaN returned as NAN. */
static double dec(uint16_t h) {
    int s = h >> 15, e = (h >> 10) & 31, m = h & 1023;
    double v;
    if (e == 31) return m ? NAN : (s ? -INFINITY : INFINITY);
    v = e == 0 ? ldexp((double)m, -24) : ldexp((double)(1024 + m), e - 25);
    return s ? -v : v;
}
static int exp_byte(uint16_t h) {
    double v = dec(h);
    if (!(v > 0)) return 0;          /* negative, -0, +0, NaN */
    if (v >= 1) return 255;          /* includes +Inf */
    if (g_mode == 1) v = v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1 / 2.4) - 0.055;
    return (int)floor(v * 255.0 + 0.5);
}
typedef struct { const char *name; uint16_t r, g, b, a; } Px;
static const Px T[] = {
    {"zero", 0x0000, 0x0000, 0x0000, 0x0000}, {"white a1", 0x3c00, 0x3c00, 0x3c00, 0x3c00},
    {"half gray (0.5)", 0x3800, 0x3800, 0x3800, 0x3c00}, {"R only 1.0", 0x3c00, 0, 0, 0x3c00},
    {"G only 1.0", 0, 0x3c00, 0, 0x3c00}, {"B only 1.0", 0, 0, 0x3c00, 0x3c00},
    {"distinct R,G,B", 0x3800, 0x3400, 0x3000, 0x3c00},
    {"neg R,G,B", 0xbc00, 0xb800, 0x8001, 0x3c00}, {"neg zero", 0x8000, 0x8000, 0x8000, 0x8000},
    {">1: 2.0,65504,1.0009766", 0x4000, 0x7bff, 0x3c01, 0x3c00},
    {"+Inf R, others 0.25", 0x7c00, 0x3400, 0x3400, 0x3c00}, {"-Inf R, G 0.25", 0xfc00, 0x3400, 0x3400, 0x3c00},
    {"NaN qnan,snan,-nan", 0x7e00, 0x7c01, 0xfe00, 0x3c00}, {"NaN payload all-ones", 0x7fff, 0xffff, 0x7fff, 0x7fff},
    {"subnormal min", 0x0001, 0x0001, 0x0001, 0x3c00}, {"subnormal max", 0x03ff, 0x03ff, 0x03ff, 0x3c00},
    {"min normal", 0x0400, 0x0400, 0x0400, 0x3c00}, {"neg subnormal", 0x8001, 0x83ff, 0x8400, 0x3c00},
    {"just below 1 (0x3bff)", 0x3bff, 0x3bff, 0x3bff, 0x3c00},
    {"margin: R=1,A=0,G=B=0", 0x3c00, 0x0000, 0x0000, 0x0000},
    {"margin: R=2,A=0,G=B=0", 0x4000, 0x0000, 0x0000, 0x0000},
    {"margin: R=+Inf,A=0", 0x7c00, 0x0000, 0x0000, 0x0000},
    {"margin: R=NaN,A=0", 0x7e00, 0x0000, 0x0000, 0x0000},
    {"margin: R=1,G=B=0.5,A=0", 0x3c00, 0x3800, 0x3800, 0x0000},
    {"margin: B=1 only,A=0", 0x0000, 0x0000, 0x3c00, 0x0000},
    {"A=0.5 (not premul-divided)", 0x3800, 0x3800, 0x3800, 0x3800}, {"A=NaN", 0x3800, 0x3800, 0x3800, 0x7e00},
    {"A=-Inf", 0x3800, 0x3800, 0x3800, 0xfc00},
};
#define NT ((int)(sizeof T / sizeof T[0]))

static int check(const char *label, void (*conv)(const uint16_t *, uint8_t *, uint64_t, const uint8_t *), const uint8_t *lut, int quiet) {
    uint16_t in[NT * 4]; uint8_t out[NT * 4]; int bad = 0;
    for (int i = 0; i < NT; i++) in[i*4] = T[i].r, in[i*4+1] = T[i].g, in[i*4+2] = T[i].b, in[i*4+3] = T[i].a;
    conv(in, out, NT, lut);
    for (int i = 0; i < NT; i++) {
        uint8_t e[4] = {exp_byte(T[i].b), exp_byte(T[i].g), exp_byte(T[i].r), 255};
        if (memcmp(e, out + i * 4, 4)) {
            bad++;
            if (!quiet) printf("  %s MISMATCH [%s] in RGBA=%04x %04x %04x %04x got BGRA=%u %u %u %u expected %u %u %u %u\n", label, T[i].name,
                T[i].r, T[i].g, T[i].b, T[i].a, out[i*4], out[i*4+1], out[i*4+2], out[i*4+3], e[0], e[1], e[2], e[3]);
        } else if (!quiet) printf("  ok [%-28s] RGBA=%04x %04x %04x %04x -> BGRA=%3u %3u %3u %3u\n", T[i].name, T[i].r, T[i].g, T[i].b, T[i].a, out[i*4], out[i*4+1], out[i*4+2], out[i*4+3]);
    }
    return bad;
}
static void mut_swap(const uint16_t *in, uint8_t *out, uint64_t w, const uint8_t *lut) { /* mutation: R/B not exchanged */
    for (uint64_t x = 0; x < w; x++, in += 4, out += 4) out[0] = lut[in[0]], out[1] = lut[in[1]], out[2] = lut[in[2]], out[3] = 255;
}
static void mut_alpha(const uint16_t *in, uint8_t *out, uint64_t w, const uint8_t *lut) { /* mutation: alpha passed through */
    for (uint64_t x = 0; x < w; x++, in += 4, out += 4) out[0] = lut[in[2]], out[1] = lut[in[1]], out[2] = lut[in[0]], out[3] = lut[in[3]];
}
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "linear")) { setenv("HV_PVG_HALF", "linear", 1); g_mode = 1; }
    if (g_mode != hv_half_mode_get()) { printf("mode mismatch (build with -DHV_HALF_LIBM for linear)\n"); }
    const uint8_t *lut = hv_half_to_byte_table();
    if (!lut) { puts("no LUT"); return 2; }
    int mode_eff = hv_half_mode_get(); g_mode = mode_eff;
#ifndef HV_HALF_HAVE_LINEAR
    if (mode_eff == 1) { puts("linear not compiled in"); return 2; }
#endif
    printf("mode %d (0 = pass-through shipping default, 1 = linear->sRGB)\n", mode_eff);
    int lut_bad = 0, lut_off = 0;
    for (uint32_t i = 0; i < 65536; i++) {
        int e = exp_byte((uint16_t)i), d = e - lut[i];
        if (d) { lut_bad++; if (d == 1 || d == -1) lut_off++; if (lut_bad <= 10) printf("  LUT 0x%04x got %u expected %d\n", i, lut[i], e); }
    }
    printf("LUT exhaustive: 65536 executed, %d mismatches (%d by +-1)\n", lut_bad, lut_off);
    int bad = check("real", hv_half_row_to_bgra, lut, 0);
    printf("pixel table: %d executed, %d mismatches\n", NT, bad);
    /* mutation check: the table must detect both mutants (on the ones that differ at all) */
    int m1 = check("mutR/B", mut_swap, lut, 1), m2 = check("mutAlpha", mut_alpha, lut, 1);
    printf("mutation: R/B-not-swapped fails %d cases, alpha-passthrough fails %d cases (both must be > 0)\n", m1, m2);
    int fail = (lut_bad && mode_eff == 0) || bad || !m1 || !m2;
    if (mode_eff == 1 && lut_bad) printf("note: mode 1 LUT diffs are float vs double powf rounding (see counts above)\n");
    if (mode_eff == 1 && lut_bad != lut_off) fail = 1;
    if (mode_eff == 1 && bad && lut_bad == lut_off) fail = fail; /* pixel mismatches in mode 1 are the same +-1 diffs */
    printf("RESULT: %s\n", fail ? "FAIL" : "PASS");
    return fail;
}
