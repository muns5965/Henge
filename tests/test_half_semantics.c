/* Host unit test (any Linux, NOT a device): the CURRENT semantics of Henge's FP16 -> 8-bit conversion of the guest display surface ('RGhA', RGBA16Float) in devices/pvg_half.h
   (hv_half_row_to_bgra + hv_half_to_byte_table), which devices/pvg_lite.c (surface_row_bgra, live_surface_narrow, the in-lock live path, last_surface_bgra, the capture) uses to turn the written-back
   pages into the BGRA frame that host/vm.c hands to the shared-memory ring / g7_frame.bin and the Android Bitmap. This test DOCUMENTS what the converter does; it does not judge it and nothing here
   changes it: no clamp is added to GPU data, NaN is not removed, nothing is tone-mapped.
   Expected values are hand-written constants (binary16 bit patterns and the byte they must give), not computed with the code under test; the half -> value correspondence of each pattern is the
   IEEE 754 binary16 definition (sign 1, exponent 5 bias 15, mantissa 10): 0x3800 = 0.5, 0x3c00 = 1.0, 0x3e00 = 1.5, 0x5eb6 = 2^8 * (1 + 694/1024) = 429.5 exactly, 0xb800 = -0.5, 0x7c00 = +Inf,
   0xfc00 = -Inf, 0x7e00 = quiet NaN.
   Build / run:  gcc -O1 -Wall -Wextra -o /tmp/ths tests/test_half_semantics.c -lm && /tmp/ths            (mode 0, what the Android build runs)
                 gcc -O1 -DHV_HALF_LIBM -o /tmp/ths tests/test_half_semantics.c -lm && /tmp/ths linear  (mode 1: HV_PVG_HALF=linear, Apple / HV_HALF_LIBM builds only)
   Exit 0 = every expectation holds. */
#include <stdio.h>
#include "../devices/pvg_half.h"

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

typedef struct { const char *name; uint16_t h; uint8_t mode0; uint8_t mode1; } V;
/* one channel value -> display byte. mode1 = HV_PVG_HALF=linear (sRGB encode of the clamped value, hand-evaluated: 0.5 -> 0.7354 * 255 = 187.5 -> 188). */
static const V VAL[] = {
    { "0.0",            0x0000,   0,   0 },
    { "-0.0",           0x8000,   0,   0 },
    { "0.5",            0x3800, 128, 188 },
    { "1.0",            0x3c00, 255, 255 },
    { "1.5",            0x3e00, 255, 255 },
    { "429.5",          0x5eb6, 255, 255 },
    { "65504 (max)",    0x7bff, 255, 255 },
    { "-0.5",           0xb800,   0,   0 },
    { "-1.0",           0xbc00,   0,   0 },
    { "-429.5",         0xdeb6,   0,   0 },
    { "NaN (quiet)",    0x7e00,   0,   0 },
    { "NaN (negative)", 0xfe00,   0,   0 },
    { "NaN (signalling payload 1)", 0x7c01, 0, 0 },
    { "+Inf",           0x7c00, 255, 255 },
    { "-Inf",           0xfc00,   0,   0 },
};
#define NV ((int)(sizeof VAL / sizeof VAL[0]))
static const uint16_t ALPHA[3] = { 0x0000, 0x3800, 0x3c00 };   /* 0, 0.5, 1 */

int main(int argc, char **argv) {
    int want_mode = argc > 1 && !strcmp(argv[1], "linear") ? 1 : 0;
    if (want_mode) setenv("HV_PVG_HALF", "linear", 1);
    const int mode = hv_half_mode_get();
#ifdef HV_HALF_HAVE_LINEAR
    const int have_linear = 1;
#else
    const int have_linear = 0;
#endif
    /* a build without libm (the Android link lines) shows mode 1 exactly as mode 0 even when the variable is set: the expected column is mode 0 then */
    const int col = mode == 1 && have_linear ? 1 : 0;
    printf("pvg_half.h: hv_half_mode_get()=%d HV_HALF_HAVE_LINEAR=%d -> expectation column: mode %d\n", mode, have_linear, col);
    const uint8_t *lut = hv_half_to_byte_table();
    CHECK(lut != NULL, "no table");
    if (!lut) return 1;

    /* 1. the table, per channel value */
    for (int i = 0; i < NV; i++) {
        const uint8_t want = col ? VAL[i].mode1 : VAL[i].mode0;
        CHECK(lut[VAL[i].h] == want, "table[%s = 0x%04x] = %u, want %u", VAL[i].name, VAL[i].h, lut[VAL[i].h], want);
    }

    /* 2. through the real row function: every value in R, G and B (so the channel order B, G, R is visible: a pixel's three channels are different values), with alpha 0, 0.5, 1 */
    for (int a = 0; a < 3; a++) {
        uint16_t in[NV * 4]; uint8_t out[NV * 4];
        for (int i = 0; i < NV; i++) { in[i * 4] = VAL[i].h; in[i * 4 + 1] = VAL[(i + 1) % NV].h; in[i * 4 + 2] = VAL[(i + 2) % NV].h; in[i * 4 + 3] = ALPHA[a]; }
        hv_half_row_to_bgra(in, out, NV, lut);
        for (int i = 0; i < NV; i++) {
            const V *r = &VAL[i], *g = &VAL[(i + 1) % NV], *b = &VAL[(i + 2) % NV];
            const uint8_t e[4] = { col ? b->mode1 : b->mode0, col ? g->mode1 : g->mode0, col ? r->mode1 : r->mode0, 255 };
            CHECK(!memcmp(out + i * 4, e, 4), "alpha %d pixel %d (R=%s G=%s B=%s): BGRA = %u %u %u %u, want %u %u %u %u", a, i, r->name, g->name, b->name, out[i * 4], out[i * 4 + 1], out[i * 4 + 2], out[i * 4 + 3], e[0], e[1], e[2], e[3]);
        }
    }
    /* 3. alpha is DROPPED: the output alpha is 255 whatever the input alpha is (0, 0.5, 1, NaN, -Inf), and the colour is NOT divided by or multiplied with alpha */
    { static const uint16_t al[5] = { 0x0000, 0x3800, 0x3c00, 0x7e00, 0xfc00 };
      for (int k = 0; k < 5; k++) {
          const uint16_t in[4] = { 0x3800, 0x3c00, 0x0000, al[k] }; uint8_t out[4];
          hv_half_row_to_bgra(in, out, 1, lut);
          CHECK(out[3] == 255 && out[2] == (col ? 188 : 128) && out[1] == 255 && out[0] == 0, "alpha 0x%04x: BGRA = %u %u %u %u (want %u 255 0 255: colour untouched by alpha, alpha 255)", al[k], out[0], out[1], out[2], out[3], col ? 188 : 128); } }
    /* 4. the visible results the question asks about, as facts */
    { const uint16_t gray429[4] = { 0x5eb6, 0x5eb6, 0x5eb6, 0x3c00 }, redonly[4] = { 0x5eb6, 0, 0, 0x3c00 }, nanall[4] = { 0x7e00, 0x7e00, 0x7e00, 0x3c00 }, nanalpha0[4] = { 0x7e00, 0x7e00, 0x7e00, 0x0000 },
                      infall[4] = { 0x7c00, 0x7c00, 0x7c00, 0x3c00 }, ninf[4] = { 0xfc00, 0xfc00, 0xfc00, 0x3c00 }; uint8_t o[4];
      hv_half_row_to_bgra(gray429, o, 1, lut);   CHECK(o[0] == 255 && o[1] == 255 && o[2] == 255 && o[3] == 255, "R=G=B=429.5 -> BGRA %u %u %u %u (want 255 255 255 255, white)", o[0], o[1], o[2], o[3]);
      printf("FACT R=G=B=429.5, A=1   -> B,G,R,A = %u %u %u %u (white)\n", o[0], o[1], o[2], o[3]);
      hv_half_row_to_bgra(redonly, o, 1, lut);   CHECK(o[0] == 0 && o[1] == 0 && o[2] == 255 && o[3] == 255, "R=429.5,G=B=0 -> BGRA %u %u %u %u (want 0 0 255 255, pure red)", o[0], o[1], o[2], o[3]);
      printf("FACT R=429.5, G=B=0     -> B,G,R,A = %u %u %u %u (pure red)\n", o[0], o[1], o[2], o[3]);
      hv_half_row_to_bgra(nanall, o, 1, lut);    CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0 && o[3] == 255, "R=G=B=NaN -> BGRA %u %u %u %u (want 0 0 0 255, opaque black)", o[0], o[1], o[2], o[3]);
      printf("FACT R=G=B=NaN, A=1     -> B,G,R,A = %u %u %u %u (opaque black)\n", o[0], o[1], o[2], o[3]);
      hv_half_row_to_bgra(nanalpha0, o, 1, lut); CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0 && o[3] == 255, "R=G=B=NaN,A=0 -> BGRA %u %u %u %u (want 0 0 0 255)", o[0], o[1], o[2], o[3]);
      printf("FACT R=G=B=NaN, A=0     -> B,G,R,A = %u %u %u %u (opaque black: no transparency reaches the bitmap)\n", o[0], o[1], o[2], o[3]);
      hv_half_row_to_bgra(infall, o, 1, lut);    CHECK(o[0] == 255 && o[1] == 255 && o[2] == 255 && o[3] == 255, "R=G=B=+Inf -> BGRA %u %u %u %u (want white)", o[0], o[1], o[2], o[3]);
      printf("FACT R=G=B=+Inf, A=1    -> B,G,R,A = %u %u %u %u (white)\n", o[0], o[1], o[2], o[3]);
      hv_half_row_to_bgra(ninf, o, 1, lut);      CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0 && o[3] == 255, "R=G=B=-Inf -> BGRA %u %u %u %u (want opaque black)", o[0], o[1], o[2], o[3]);
      printf("FACT R=G=B=-Inf, A=1    -> B,G,R,A = %u %u %u %u (opaque black)\n", o[0], o[1], o[2], o[3]); }
    /* 5. classes over all 65536 patterns, counted by bit fields (independent of the table's own arithmetic; counts by hand: NaN 2 signs x 1023 mantissas = 2046, negative non-NaN 32768 - 1023 = 31745, >= 1: exponents 15..30 x 1024 + Inf = 16385): every NaN -> 0, every negative (incl. -Inf, -0) -> 0, every value >= 1 incl. +Inf -> 255 (mode 0) */
    { unsigned nan_n = 0, nan_bad = 0, neg_n = 0, neg_bad = 0, ge1_n = 0, ge1_bad = 0;
      for (uint32_t h = 0; h < 65536; h++) {
          const unsigned e = (h >> 10) & 31, m = h & 1023, s = h >> 15;
          if (e == 31 && m) { nan_n++; if (lut[h] != 0) nan_bad++; }
          else if (s) { neg_n++; if (lut[h] != 0) neg_bad++; }
          else if (e >= 15) { ge1_n++; if (lut[h] != 255) ge1_bad++; }   /* exponent >= 15 and sign clear: value >= 1.0 (e == 31, m == 0 is +Inf) */
      }
      CHECK(nan_n == 2046 && neg_n == 31745 && ge1_n == 16385 && nan_bad == 0 && neg_bad == 0 && ge1_bad == 0, "classes: NaN %u (bad %u), negative %u (bad %u), >=1 %u (bad %u)", nan_n, nan_bad, neg_n, neg_bad, ge1_n, ge1_bad);
      printf("FACT classes over 65536 patterns: %u NaN -> 0, %u negative (incl. -0, -Inf, excl. NaN) -> 0, %u values >= 1 (incl. +Inf) -> 255\n", nan_n, neg_n, ge1_n); }
    printf("%s (%d failed checks)\n", g_fail ? "FAIL" : "PASS: pvg_half.h FP16 -> 8-bit semantics", g_fail);
    return g_fail ? 1 : 0;
}
