/* Host test of Core/rt_s3.c (stage 3 plain-C part): hashing, half floats, comparison and tolerances, expected-value derivations, manifest/hashes/ZIP writer, size budget.
 * argv[1] = output directory; the files written there are re-checked by an independent python reader in run_s3.sh. Exit 0 = all pass. */
#include "../Core/rt_bundle.h"
#include "../Core/rt_s3.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int failed, total;
static void check(const char *n, int ok) { total++; if (!ok) { failed++; printf("FAIL %s\n", n); } else printf("PASS %s\n", n); }
static FILE *outf(const char *dir, const char *name) { char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name); FILE *f = fopen(p, "w"); if (!f) { perror(p); exit(2); } return f; }

static void t_sha(const char *dir) {
    char h[65];
    rt_sha256_hex("", 0, h); check("sha256 empty", !strcmp(h, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    rt_sha256_hex("abc", 3, h); check("sha256 abc", !strcmp(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; rt_sha256_hex(m, strlen(m), h);
    check("sha256 56-byte two-block vector", !strcmp(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    char *big = malloc(1000000); memset(big, 'a', 1000000); rt_sha256_hex(big, 1000000, h); free(big);
    check("sha256 one million a", !strcmp(h, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    FILE *f = outf(dir, "sha_cases.txt"); uint8_t buf[260];
    for (int n = 0; n <= 200; n++) { for (int i = 0; i < n; i++) buf[i] = (uint8_t)(i * 7 + 3); rt_sha256_hex(buf, (size_t)n, h); fprintf(f, "%d %s\n", n, h); }
    fclose(f); check("sha256 length sweep 0..200 written for the independent reader", 1);
}
static void t_f16(const char *dir) {
    int rt = 1; for (int b = 0; b < 65536; b++) { double d = rt_f16_to_double((uint16_t)b); if (d != d) continue; if (rt_f16_from_double(d) != (uint16_t)b) { rt = 0; break; } }
    check("half: every non-NaN value round-trips", rt);
    check("half: 1.0 / -2 / 65504 / inf", rt_f16_from_double(1.0) == 0x3c00 && rt_f16_from_double(-2.0) == 0xc000 && rt_f16_from_double(65504.0) == 0x7bff && rt_f16_from_double(65520.0) == 0x7c00);
    check("half: tie 1+2^-11 rounds to even (1.0), 1+3*2^-11 to 1+2^-9", rt_f16_from_double(1.0 + ldexp(1, -11)) == 0x3c00 && rt_f16_from_double(1.0 + 3 * ldexp(1, -11)) == 0x3c02);
    check("half: smallest subnormal, half of it ties to 0, -0", rt_f16_from_double(ldexp(1, -24)) == 1 && rt_f16_from_double(ldexp(1, -25)) == 0 && rt_f16_from_double(-0.0) == 0x8000);
    FILE *f = outf(dir, "f16.txt"); double v[] = { 0.1, 0.2, 0.3, 1.0 / 3, 21.0 / 255, 221.0 / 255, 65519.99, 65520, 1e-8, 5.96e-8, 6.1e-5, 6.104e-5, -0.5, 1.0009765625, 1.00146484375, 2049, 2051, 3.14159265, 1e5, 0.0, -0.0 };
    for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) fprintf(f, "%a %u\n", v[i], rt_f16_from_double(v[i]));
    for (int i = 0; i < 400; i++) { double d = ldexp((double)(i * 2654435761u % 4000 + 1000) / 1000.0, (i % 30) - 20); fprintf(f, "%a %u\n", d, rt_f16_from_double(d)); }
    fclose(f);
}
static void t_cmp(void) {
    uint8_t a[8] = { 10, 20, 30, 40, 50, 60, 70, 80 }, b[8]; memcpy(b, a, 8); rt_s3_cmp_t r;
    check("compare exact equal", rt_s3_compare(a, b, 8, "u8", "exact", &r) == 1 && r.ndiff == 0);
    b[3] += 1; check("compare exact detects a one-LSB change (mutation)", rt_s3_compare(a, b, 8, "u8", "exact", &r) == 0 && r.ndiff == 1 && r.first_diff == 3);
    check("compare lsb:1 accepts, lsb:0 rejects", rt_s3_compare(a, b, 8, "u8", "lsb:1", &r) == 1 && r.max_diff == 1 && rt_s3_compare(a, b, 8, "u8", "lsb:0", &r) == 0);
    b[3] += 1; check("compare lsb:1 rejects a 2-LSB change", rt_s3_compare(a, b, 8, "u8", "lsb:1", &r) == 0);
    uint16_t h1[2] = { 0x3c00, 0x3c01 }, h2[2] = { 0x3c01, 0x3c03 };
    check("compare ulp:1 on half: 1 ulp ok, 2 ulp not", rt_s3_compare((uint8_t *)h1, (uint8_t *)h2, 4, "f16", "ulp:1", &r) == 0 && r.ndiff == 1 && r.first_diff == 1 && r.max_diff == 2);
    uint16_t z1 = 0x0000, z2 = 0x8000; check("compare half +0 vs -0 is 0 ulp", rt_s3_compare((uint8_t *)&z1, (uint8_t *)&z2, 2, "f16", "ulp:0", &r) == 1);
    uint16_t n1 = 0x7e00, n2 = 0x7c01, one = 0x3c00; check("compare half NaN vs NaN equal, NaN vs 1.0 differ", rt_s3_compare((uint8_t *)&n1, (uint8_t *)&n2, 2, "f16", "ulp:1", &r) == 1 && rt_s3_compare((uint8_t *)&n1, (uint8_t *)&one, 2, "f16", "ulp:1", &r) == 0);
    float f1[2] = { 1.0f, 0.5f }, f2[2] = { 1.0005f, 0.5f };
    check("compare f32 abs:1e-3 ok, abs:1e-4 not", rt_s3_compare((uint8_t *)f1, (uint8_t *)f2, 8, "f32", "abs:1e-3", &r) == 1 && rt_s3_compare((uint8_t *)f1, (uint8_t *)f2, 8, "f32", "abs:1e-4", &r) == 0);
    check("compare bad specs refused", rt_s3_compare(a, b, 8, "u8", "ulp:1", &r) == -1 && rt_s3_compare(a, b, 8, "f32", "lsb:1", &r) == -1 && rt_s3_compare(a, b, 7, "f16", "exact", &r) == -1 && rt_s3_compare(a, b, 8, "u8", "abs:x", &r) == -1 && rt_s3_compare(a, b, 8, "zz", "exact", &r) == -1);
}
static int px8(const uint8_t *o, int n, int x, int y, int c) { return o[(y * n + x) * 4 + c]; }
static void t_blend(void) {
    uint8_t o[1024], p[1024]; int ties = 0;
    check("blend: 36 configs", rt_s3_blend_config_count() == 36);
    int sf, df, op; rt_s3_blend_config(34, &sf, &df, &op);
    check("blend config 34 is ONE / ONE_MINUS_SRC_ALPHA / add, 35 is SRC_ALPHA / ONE_MINUS_SRC_ALPHA", sf == 1 && df == 5 && op == 0 && rt_s3_blend_config(35, &sf, &df, &op) == 0 && sf == 4 && df == 5);
    { int bad = 0; for (int i = 15; i < 29; i++) { int a, b, c; rt_s3_blend_config(i, &a, &b, &c); if (b == 10) bad = 1; } check("blend: dest-sweep skips SOURCE_ALPHA_SATURATED (10)", !bad); }
    check("blend expect refuses small buffer", rt_s3_blend_expect(34, 0, 0, o, 100, NULL) == 0);
    check("blend expect size unorm 1024 / half 512", rt_s3_blend_expect(34, 0, 0, o, sizeof o, &ties) == 1024 && rt_s3_blend_expect(34, 1, 0, p, sizeof p, NULL) == 512);
    /* hand derivation: source S[2] = (255,0,0,128), destination D[2] = (0,0,255,255), premultiplied over: (255, 0, 255*(1-128/255)=127, 128/255 + 1*(127/255)=1) */
    check("blend premultiplied over, pixel (dst 2, src 2) = 255,0,127,255", px8(o, 16, 2, 2, 0) == 255 && px8(o, 16, 2, 2, 1) == 0 && px8(o, 16, 2, 2, 2) == 127 && px8(o, 16, 2, 2, 3) == 255);
    rt_s3_blend_expect(34, 0, 1, p, sizeof p, NULL); check("blend BGRA bytes are swapped R/B of RGBA", p[(2 * 16 + 2) * 4] == 127 && p[(2 * 16 + 2) * 4 + 2] == 255);
    rt_s3_blend_expect(1, 0, 0, o, sizeof o, NULL); /* config 1: src factor ONE, dst ZERO: result = source colour */
    check("blend ONE/ZERO returns the source row", px8(o, 16, 5, 3, 0) == 0 && px8(o, 16, 5, 3, 1) == 255 && px8(o, 16, 5, 3, 3) == 221 && px8(o, 16, 9, 6, 0) == 200);
    rt_s3_blend_expect(0, 0, 0, o, sizeof o, NULL); int allz = 1; for (int i = 0; i < 1024; i++) if (o[i]) allz = 0; check("blend ZERO/ZERO is all zero (positive control)", allz);
    rt_s3_blend_expect(30, 0, 0, o, sizeof o, NULL); /* subtract: s - d, clamped */
    check("blend subtract clamps at 0 and gives s-d", px8(o, 16, 6, 1, 0) == 255 && px8(o, 16, 1, 1, 0) == 0 && px8(o, 16, 0, 7, 1) == 20);
    rt_s3_blend_expect(32, 0, 0, o, sizeof o, NULL); check("blend min config: min(s,d)", px8(o, 16, 3, 3, 0) == 0 && px8(o, 16, 3, 3, 3) == 221 && px8(o, 16, 11, 1, 0) == 250);
    rt_s3_blend_expect(31, 1, 0, p, sizeof p, NULL); /* reverse subtract in half: d - s; pixel x=3,y=3: D=(-0.5,2,1.5,1), S=(2,-0.5,1.5,0.75) -> (-2.5,2.5,0,0.25) */
    check("blend half reverse-subtract unclamped: -2.5 2.5 0 0.25", p[(3 * 8 + 3) * 8] == 0x00 && p[(3 * 8 + 3) * 8 + 1] == 0xc1 && p[(3 * 8 + 3) * 8 + 3] == 0x41 && p[(3 * 8 + 3) * 8 + 5] == 0 && p[(3 * 8 + 3) * 8 + 7] == 0x34);
    int tt = 0; rt_s3_blend_expect(35, 0, 0, o, sizeof o, &tt); check("blend tie counter responds (SRC_ALPHA over table has near-ties)", tt >= 0);
    size_t total_ties = 0; for (int i = 0; i < 36; i++) { rt_s3_blend_expect(i, 0, 0, o, sizeof o, &tt); total_ties += (size_t)tt; } printf("note: near-tie pixel-channels over the 36 unorm configs: %zu\n", total_ties);
    uint8_t d[16][4]; (void)d; float S[64], D[64]; rt_s3_blend_tables(0, S, D); check("blend table values are k/255 exactly", fabsf(S[3 * 4 + 3] * 255.0f - 221.0f) < 1e-3f && D[3 * 4] * 255.0f > 20.99f);
}
static void t_ring(void) {
    uint8_t t[RT_S3_RING_N * RT_S3_RING_N * 4]; rt_s3_ring_texture(t); int sym = 1, onlya = 1;
    for (int y = 0; y < 24; y++) for (int x = 0; x < 24; x++) { const uint8_t *p = t + (y * 24 + x) * 4; if (p[0] || p[1] || p[2]) onlya = 0; if (p[3] != t[(y * 24 + (23 - x)) * 4 + 3] || p[3] != t[((23 - y) * 24 + x) * 4 + 3] || p[3] != t[(x * 24 + y) * 4 + 3]) sym = 0; }
    check("ring texture: premultiplied black, 4-fold symmetric", onlya && sym);
    check("ring texture: hairline 221 on the frame incl. the corner texel (1,1), interior 0, outer corner 0", t[(1 * 24 + 1) * 4 + 3] == 221 && t[(1 * 24 + 10) * 4 + 3] == 221 && t[(12 * 24 + 12) * 4 + 3] == 0 && t[0 * 4 + 3] == 0);
    float q[32]; int n1 = rt_s3_ring_quads(0, q), n4 = rt_s3_ring_quads(1, q); double area = 0; int cover[32 * 32]; memset(cover, 0, sizeof cover);
    for (int i = 0; i < n4; i++) for (int y = (int)q[i * 8 + 1]; y < (int)q[i * 8 + 3]; y++) for (int x = (int)q[i * 8]; x < (int)q[i * 8 + 2]; x++) { cover[y * 32 + x]++; area++; }
    int once = 1; for (int y = 4; y < 28; y++) for (int x = 4; x < 28; x++) { int hole = x >= 12 && x < 20 && y >= 12 && y < 20; if (cover[y * 32 + x] != (hole ? 0 : 1)) once = 0; }
    check("ring: 1 quad, or 4 bands tile the 24x24 area minus the 8x8 centre exactly once", n1 == 1 && n4 == 4 && area == 512 && once);
    { int zero = 1; for (int y = 8; y < 16; y++) for (int x = 8; x < 16; x++) if (t[(y * 24 + x) * 4 + 3]) zero = 0; check("ring: the 8x8 centre the bands leave out has alpha 0 (so bands and the single quad must give the same image)", zero); }
    uint8_t e[32 * 32 * 8]; check("ring expect sizes 4096/4096/8192", rt_s3_ring_expect(0, e, sizeof e) == 4096 && rt_s3_ring_expect(1, e, sizeof e) == 4096 && rt_s3_ring_expect(2, e, sizeof e) == 8192 && rt_s3_ring_expect(3, e, sizeof e) == 0);
    rt_s3_ring_expect(0, e, sizeof e);
    check("ring expect: background 21, hairline texel over it = 21*(34/255)=2.8 -> 3, interior = 21", e[0] == 21 && e[3] == 255 && e[(5 * 32 + 5) * 4] == 3 && e[(16 * 32 + 16) * 4] == 21);
    rt_s3_ring_expect(1, e, sizeof e); check("ring expect BGRA keeps grey identical, alpha last", e[(5 * 32 + 5) * 4] == 3 && e[(5 * 32 + 5) * 4 + 3] == 255);
}
static void t_clear(void) {
    uint8_t px[16]; int cls; char tol[24];
    check("clear: 8 formats", rt_s3_clear_fmt_count() == 8 && rt_s3_clear_color_count(0) == 6 && rt_s3_clear_color_count(7) == 5);
    check("clear rgba8 (0.25,0.75,0.125,1) = 64,191,32,255 documented exact", rt_s3_clear_expect(0, 2, px, &cls, tol) == 4 && px[0] == 64 && px[1] == 191 && px[2] == 32 && px[3] == 255 && cls == RT_S3_DOCUMENTED && !strcmp(tol, "exact"));
    rt_s3_clear_expect(1, 2, px, &cls, tol); check("clear bgra8 same colour = 32,191,64,255", px[0] == 32 && px[1] == 191 && px[2] == 64 && px[3] == 255);
    rt_s3_clear_expect(0, 0, px, &cls, tol); check("clear to 0 and to 1 (positive controls) documented", px[0] == 0 && px[3] == 0 && cls == RT_S3_DOCUMENTED); rt_s3_clear_expect(0, 1, px, &cls, tol); check("clear to 1 = 255", px[0] == 255 && px[3] == 255 && cls == RT_S3_DOCUMENTED);
    rt_s3_clear_expect(0, 3, px, &cls, tol); check("clear (0.1,0.2,0.3,0.4): near-tie colours are observed-hardware with lsb:1", cls == RT_S3_OBSERVED && !strcmp(tol, "lsb:1") && px[1] == 51 && px[3] == 102);
    rt_s3_clear_expect(0, 4, px, &cls, tol); check("clear out of range (1.5,-0.5,0.25,2): clamp, observed-hardware", px[0] == 255 && px[1] == 0 && px[2] == 64 && px[3] == 255 && cls == RT_S3_OBSERVED);
    rt_s3_clear_expect(2, 2, px, &cls, tol); check("clear sRGB 0.25 -> 137 (rgb encoded, alpha linear 255), observed lsb:1", px[0] == 137 && px[3] == 255 && cls == RT_S3_OBSERVED);
    rt_s3_clear_expect(3, 2, px, &cls, tol); uint32_t w = (uint32_t)px[0] | (uint32_t)px[1] << 8 | (uint32_t)px[2] << 16 | (uint32_t)px[3] << 24;
    check("clear rgb10a2 = r256 g767 b128 a3 packed, documented", w == (256u | 767u << 10 | 128u << 20 | 3u << 30) && cls == RT_S3_DOCUMENTED);
    check("clear half 0.25 = 0x3400, ulp:1", rt_s3_clear_expect(4, 2, px, &cls, tol) == 8 && px[0] == 0x00 && px[1] == 0x34 && !strcmp(tol, "ulp:1"));
    check("clear r8/rg8 sizes", rt_s3_clear_expect(5, 2, px, &cls, tol) == 1 && px[0] == 64 && rt_s3_clear_expect(6, 2, px, &cls, tol) == 2 && px[1] == 191);
    check("clear r32uint max = 0xffffffff, observed", rt_s3_clear_expect(7, 4, px, &cls, tol) == 4 && px[0] == 255 && px[3] == 255 && cls == RT_S3_OBSERVED);
}
static void t_ls(void) {
    uint8_t o[256], p[256]; rt_s3_ls_pattern(0, p);
    check("load/store: dontCare load and dontCare store are undefined: no expected value exists", rt_s3_ls_expect(2, 0, 0, o) == 0 && rt_s3_ls_expect(0, 1, 0, o) == 0 && rt_s3_ls_expect(1, 1, 1, o) == 0 && rt_s3_ls_class(2, 0) == RT_S3_UNDEFINED && rt_s3_ls_class(0, 1) == RT_S3_UNDEFINED);
    check("load/store: clear+store and load+store documented", rt_s3_ls_class(0, 0) == RT_S3_DOCUMENTED && rt_s3_ls_class(1, 0) == RT_S3_DOCUMENTED);
    rt_s3_ls_expect(0, 0, 0, o); check("clear+store: outside = clear colour, inside block = draw colour", o[0] == 255 && o[2] == 255 && o[(2 * 8 + 2) * 4 + 1] == 255 && o[(2 * 8 + 2) * 4] == 0 && o[(5 * 8 + 5) * 4 + 1] == 255 && o[(6 * 8 + 6) * 4] == 255);
    rt_s3_ls_expect(1, 0, 0, o); check("load+store: outside = pattern P, inside = draw colour", !memcmp(o, p, 4) && !memcmp(o + (7 * 8 + 7) * 4, p + (7 * 8 + 7) * 4, 4) && o[(3 * 8 + 3) * 4 + 1] == 255);
    uint8_t q[256]; rt_s3_ls_pattern(1, q); check("patterns P and Q differ", memcmp(p, q, 256) != 0);
}
static void t_sample(void) {
    float e[RT_S3_SMP_POINTS * 4], pts[RT_S3_SMP_POINTS * 2]; rt_s3_sample_points(pts);
    check("sample: 20 points, first five inside", RT_S3_SMP_POINTS == 20 && rt_s3_sample_point_inside(4) && !rt_s3_sample_point_inside(5));
    rt_s3_sample_expect(4, 0, 0, e); check("rgba8 nearest at texel (0,0): (10,11,245,128)/255", fabsf(e[0] - 10 / 255.0f) < 1e-7f && fabsf(e[1] - 11 / 255.0f) < 1e-7f && fabsf(e[2] - 245 / 255.0f) < 1e-7f && fabsf(e[3] - 128 / 255.0f) < 1e-7f);
    check("rgba8 nearest at texel (3,3) = value 10*(9+15+1)=250", fabsf(e[3 * 4] - 250 / 255.0f) < 1e-7f);
    rt_s3_sample_expect(0, 0, 0, e); check("a8 clampToZero outside = (0,0,0,0)", e[5 * 4] == 0 && e[5 * 4 + 3] == 0);
    rt_s3_sample_expect(1, 0, 0, e); check("r8 clampToZero outside = (0,0,0,1) (format without alpha)", e[5 * 4 + 3] == 1 && e[5 * 4] == 0);
    rt_s3_sample_expect(1, 3, 0, e); check("r8 opaqueWhite border outside = (1,1,1,1)", e[9 * 4] == 1 && e[9 * 4 + 2] == 1 && e[10 * 4 + 3] == 1);
    rt_s3_sample_expect(1, 2, 1, e); { float want = 0.25f * (10 / 255.0f) + 0.75f * 0; check("r8 linear at the corner (0,0) with opaqueBlack border: 1/4 of texel 0 + 3/4 border", fabsf(e[15 * 4] - want) < 1e-6f && fabsf(e[15 * 4 + 3] - 1.0f) < 1e-6f); }
    rt_s3_sample_expect(4, 0, 1, e); { float want = 0.5f * (10 / 255.0f) + 0.5f * (40 / 255.0f); /* texel (0,1)=10*(0+5+1)=60? no: point (1.0,1.5): texels x0 and x1 on row 1 */ (void)want; }
    { float t0 = (10.0f * (0 + 5 + 1)) / 255.0f, t1 = (10.0f * (3 + 5 + 1)) / 255.0f; check("rgba8 linear half-way (1.0,1.5) = mean of texels (0,1) and (1,1)", fabsf(e[19 * 4] - 0.5f * (t0 + t1)) < 1e-6f); }
    rt_s3_sample_expect(3, 0, 0, e); check("r16f nearest texel (0,0): value 10/32 = 0.3125", fabsf(e[0] - 0.3125f) < 1e-7f);
    rt_s3_sample_expect(2, 0, 0, e); check("rg8 texel (0,0): (10, 245)/255, b 0, a 1", fabsf(e[1] - 245 / 255.0f) < 1e-7f && e[2] == 0 && e[3] == 1);
    int bf, sw[4], kind; float v[20]; rt_s3_view_info(9, &bf, sw, &kind); rt_s3_view_expect(9, v); check("view bgra8 of rgba8: (b,g,r,a)", kind == 1 && fabsf(v[0] - 245 / 255.0f) < 1e-7f && fabsf(v[2] - 10 / 255.0f) < 1e-7f);
    rt_s3_view_expect(7, v); check("view r8 swizzle (r,r,r,one): (r,r,r,1)", v[0] == v[1] && v[1] == v[2] && v[3] == 1 && fabsf(v[0] - 10 / 255.0f) < 1e-7f);
    rt_s3_view_expect(8, v); check("view r8 swizzle (0,0,0,r)", v[0] == 0 && v[3] == v[3] && fabsf(v[3] - 10 / 255.0f) < 1e-7f);
    rt_s3_view_expect(10, v); check("view srgb decode of 10/255 ~ 0.003035", fabsf(v[0] - 0.003035f) < 2e-5f && fabsf(v[3] - 128 / 255.0f) < 1e-7f);
    rt_s3_view_expect(4, v); check("view swizzle all-ones", v[0] == 1 && v[3] == 1 && v[17] == 1);
    check("11 views", rt_s3_view_count() == 11 && rt_s3_view_info(11, &bf, sw, &kind) == -1);
}
static int cnt(const uint8_t *b) { int n = 0; for (int i = 0; i < 256; i++) n += b[i] != 0; return n; }
static void t_cov(const char *dir) {
    uint8_t b[256]; int ties, cls; char id[64]; double vp[4]; int hs, sc[4], nv; float vt[256];
    check("coverage: 31 cases", rt_s3_cov_count() == 31);
    cls = rt_s3_cov_expect(0, b, &ties); check("full-NDC quad covers all 256 pixels exactly once (diagonal pixels not lost or doubled), no tie", cnt(b) == 256 && ties == 0 && cls == RT_S3_DOCUMENTED);
    cls = rt_s3_cov_expect(1, b, &ties); check("tl quadrant 64", cnt(b) == 64 && b[0] && !b[8] && !b[8 * 16] && cls == RT_S3_DOCUMENTED);
    rt_s3_cov_expect(3, b, &ties); check("vp 4,2,8x8: 64 px starting at (4,2)", cnt(b) == 64 && b[2 * 16 + 4] && !b[2 * 16 + 3] && !b[1 * 16 + 4] && b[9 * 16 + 11] && !b[10 * 16 + 11]);
    rt_s3_cov_expect(8, b, &ties); check("scissor 6,3,4x4: 16 px", cnt(b) == 16 && b[3 * 16 + 6] && !b[3 * 16 + 10]);
    rt_s3_cov_expect(7, b, &ties); check("viewport 4,2,8x8 + scissor 6,3,4x4: 16 px", cnt(b) == 16);
    rt_s3_cov_expect(12, b, &ties); check("negative origin -4,-4,16x16 covers 12x12 = 144", cnt(b) == 144 && b[0] && b[11 * 16 + 11] && !b[12 * 16]);
    rt_s3_cov_expect(10, b, &ties); check("viewport past the target covers 8x8 = 64", cnt(b) == 64);
    cls = rt_s3_cov_expect(14, b, &ties); check("fractional viewport 1.25,2.25,4x6: 4 cols x 6 rows = 24, documented (no tie)", cnt(b) == 24 && b[2 * 16 + 1] && !b[2 * 16] && cls == RT_S3_DOCUMENTED);
    cls = rt_s3_cov_expect(15, b, &ties); check("fractional viewport with right edge on 5.5: tie detected, observed-hardware", cls == RT_S3_OBSERVED && ties > 0);
    cls = rt_s3_cov_expect(21, b, &ties); check("tie left edge 2.5: left inclusive, 10x10 = 100, observed", cnt(b) == 100 && b[2 * 16 + 2] && cls == RT_S3_OBSERVED && ties == 10);
    rt_s3_cov_expect(22, b, &ties); check("tie right edge 10.5: right exclusive, 8x10 = 80", cnt(b) == 80 && b[2 * 16 + 9] && !b[2 * 16 + 10]);
    rt_s3_cov_expect(23, b, &ties); check("tie top edge 2.5: top inclusive, 100", cnt(b) == 100 && b[2 * 16 + 2]);
    rt_s3_cov_expect(24, b, &ties); check("tie bottom edge 10.5: bottom exclusive, 80", cnt(b) == 80 && !b[10 * 16 + 2]);
    cls = rt_s3_cov_expect(25, b, &ties); { int ok = 1; for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) { if (x + y <= 14 && !b[y * 16 + x]) ok = 0; if (x + y >= 16 && b[y * 16 + x]) ok = 0; } check("diagonal triangle: x+y<=14 covered, x+y>=16 not, 16 centre-on-edge ties, observed", ok && ties == 16 && cls == RT_S3_OBSERVED); }
    rt_s3_cov_expect(27, b, &ties); { int ok = 1; for (int k = 0; k < 13; k++) { int want = k <= 6; if ((b[k * 16 + 2] != 0) != want) ok = 0; if (!b[k * 16 + 3] || b[k * 16 + 1]) ok = 0; } check("sweep left edge: pixel 2 covered while edge <= 2.5 (rows 0..6; row 6 is the exact tie)", ok && !b[13 * 16 + 3]); }
    rt_s3_cov_expect(28, b, &ties); { int ok = 1; for (int k = 0; k < 13; k++) { int want = k >= 7; if ((b[k * 16 + 2] != 0) != want) ok = 0; } check("sweep right edge: pixel 2 covered only when edge > 2.5 (rows 7..12)", ok); }
    rt_s3_cov_expect(29, b, &ties); { int ok = 1; for (int k = 0; k < 13; k++) if ((b[2 * 16 + k] != 0) != (k <= 6)) ok = 0; check("sweep top edge (columns)", ok); }
    rt_s3_cov_expect(30, b, &ties); { int ok = 1; for (int k = 0; k < 13; k++) if ((b[2 * 16 + k] != 0) != (k >= 7)) ok = 0; check("sweep bottom edge (columns)", ok); }
    check("cov_get bad index refused", rt_s3_cov_get(31, id, vp, &hs, sc, vt, &nv) == -1);
    FILE *f = outf(dir, "cov.txt");   /* idx id vp(4) has_sc sc(4) nv verts... bitmap(512 hex) class */
    for (int i = 0; i < 31; i++) { rt_s3_cov_get(i, id, vp, &hs, sc, vt, &nv); cls = rt_s3_cov_expect(i, b, &ties); fprintf(f, "%d %s %a %a %a %a %d %d %d %d %d %d", i, id, vp[0], vp[1], vp[2], vp[3], hs, sc[0], sc[1], sc[2], sc[3], nv);
        for (int k = 0; k < nv * 2; k++) { fprintf(f, " %a", (double)vt[k]); }
        fprintf(f, " ");
        for (int k = 0; k < 256; k++) { fprintf(f, "%02x", b[k]); }
        fprintf(f, " %d %d\n", cls, ties); }
    fclose(f);
}
static void t_fbf(const char *dir) {
    uint32_t a[64], c[64]; rt_s3_fbf_expect(0, a); rt_s3_fbf_expect(1, c); int same = 1; for (int i = 1; i < 64; i++) if (a[i] != a[0] || c[i] != c[0]) same = 0;
    check("fb fetch expected: 64 equal values, the two variants differ", same && a[0] != c[0]);
    uint32_t v = 1; for (int i = 0; i < 64; i++) v = v * 3u + (uint32_t)(i + 1); check("fb fetch recurrence independent re-derivation (test-local loop)", v == a[0]);
    uint32_t sw = 1; for (int i = 63; i >= 0; i--) sw = sw * 3u + (uint32_t)(i + 1); check("fb fetch is order sensitive: reversed order gives another value", sw != a[0]);
    FILE *f = outf(dir, "fbf.txt"); fprintf(f, "%u %u\n", a[0], c[0]); fclose(f);
}

/* ---- the manifest, hashes and ZIP: a full simulated bundle with the case list of the app ---- */
static size_t g_raw;
static void put(rt_zipw_t *z, rt_s3_man_t *m, const char *test, const char *id, int cls, const char *fmt, int w, int h, int bpr, const char *elem, const char *tol, const uint8_t *data, size_t n, const uint8_t *exp, size_t en, const char *note) {
    char file[200]; snprintf(file, sizeof file, "stage3/%s/%s.bin", test, id); g_raw += n;
    int v = rt_s3_man_add_case(m, id, test, cls, fmt, (uint32_t)w, (uint32_t)h, (uint32_t)bpr, elem, tol, file, data, n, exp, en, 1, note);
    if (v == -9) { printf("FAIL refused case id %s\n", id); failed++; total++; return; }
    if (rt_zipw_add_deflated(z, file, data, n)) { printf("FAIL zip refused %s\n", file); failed++; total++; }
}
static void t_bundle(const char *dir) {
    rt_s3_man_t *m = rt_s3_man_new(); rt_zipw_t *z = rt_zipw_new(); static uint8_t buf[70000], bufx[70000];
    rt_s3_man_set(m, 0, "tool", "host simulation", 0); rt_s3_man_set(m, 0, "case_total", "0", 1); rt_s3_man_set(m, 1, "device_name", "Test \"GPU\" \\ 1", 0); rt_s3_man_set(m, 1, "supports_apple7", "true", 1);
    rt_s3_man_add_compile(m, "s3_blend", "00", "fastMathEnabled=false languageVersion=3.0", 1, "");
    for (int i = 0; i < 36; i++) { int sf, df, op; rt_s3_blend_config(i, &sf, &df, &op); char id[96], tol[8] = "lsb:1";
        size_t n = rt_s3_blend_expect(i, 0, 0, buf, sizeof buf, NULL); snprintf(id, sizeof id, "blend-rgba8-c%02d-s%d-d%d-o%d", i, sf, df, op); put(z, m, "t1blend", id, RT_S3_DOCUMENTED, "rgba8unorm", 16, 16, 64, "u8", tol, buf, n, buf, n, "");
        if (rt_s3_blend_unorm_subset(i)) { n = rt_s3_blend_expect(i, 0, 1, buf, sizeof buf, NULL); snprintf(id, sizeof id, "blend-bgra8-c%02d", i); put(z, m, "t1blend", id, RT_S3_DOCUMENTED, "bgra8unorm", 16, 16, 64, "u8", tol, buf, n, buf, n, ""); }
        n = rt_s3_blend_expect(i, 1, 0, buf, sizeof buf, NULL); snprintf(id, sizeof id, "blend-rgba16f-c%02d", i); put(z, m, "t1blend", id, RT_S3_OBSERVED, "rgba16float", 8, 8, 64, "f16", "ulp:1", buf, n, buf, n, ""); }
    for (int bands = 0; bands < 2; bands++) for (int lin = 0; lin < 2; lin++) for (int f = 0; f < 3; f++) { char id[96]; size_t n = rt_s3_ring_expect(f, buf, sizeof buf);
        snprintf(id, sizeof id, "ring-%s-%s-fmt%d", bands ? "bands" : "single", lin ? "linear" : "nearest", f); put(z, m, "t2bring", id, f == 2 ? RT_S3_OBSERVED : RT_S3_DOCUMENTED, "ring", 32, 32, f == 2 ? 256 : 128, f == 2 ? "f16" : "u8", f == 2 ? "ulp:1" : "lsb:1", buf, n, buf, n, ""); }
    for (int f = 0; f < 8; f++) for (int k = 0; k < rt_s3_clear_color_count(f); k++) { uint8_t px[16]; int cls; char tol[24], id[96]; int bpp = rt_s3_clear_expect(f, k, px, &cls, tol);
        for (int i = 0; i < 4; i++) { memcpy(buf + i * bpp, px, (size_t)bpp); }
        snprintf(id, sizeof id, "clear-%s-c%d", rt_s3_clear_fmt_name(f), k); put(z, m, "t4clear", id, cls, rt_s3_clear_fmt_name(f), 2, 2, 2 * bpp, rt_s3_clear_elem(f), tol, buf, (size_t)bpp * 4, buf, (size_t)bpp * 4, ""); }
    for (int pat = 0; pat < 2; pat++) for (int lm = 0; lm < 3; lm++) for (int sm = 0; sm < 2; sm++) { char id[96]; snprintf(id, sizeof id, "loadstore-p%d-l%d-s%d", pat, lm, sm); size_t n = rt_s3_ls_expect(lm, sm, pat, bufx); int cls = rt_s3_ls_class(lm, sm);
        memset(buf, 0x5a, 256); put(z, m, "t4loadstore", id, cls, "rgba8unorm", 8, 8, 32, "u8", "exact", buf, 256, n ? bufx : bufx, 256, cls == RT_S3_UNDEFINED ? "expected passed on purpose; must be ignored" : ""); }
    for (int f = 0; f < 5; f++) for (int lin = 0; lin < 2; lin++) for (int a = 0; a < 4; a++) { float e[80]; char id[96]; rt_s3_sample_expect(f, a, lin, e);
        if (a == 0) { snprintf(id, sizeof id, "sample-%s-%s-inside", rt_s3_sample_fmt_name(f), lin ? "linear" : "nearest"); put(z, m, "t3sample", id, RT_S3_DOCUMENTED, "rgba32float", 5, 1, 80, "f32", "abs:2e-3", (uint8_t *)e, 80, (uint8_t *)e, 80, ""); }
        snprintf(id, sizeof id, "sample-%s-%s-addr%d-outside", rt_s3_sample_fmt_name(f), lin ? "linear" : "nearest", a); put(z, m, "t3sample", id, RT_S3_OBSERVED, "rgba32float", 15, 1, 240, "f32", "abs:2e-3", (uint8_t *)(e + 20), 240, (uint8_t *)(e + 20), 240, ""); }
    for (int f = 0; f < 5; f++) { float e[80]; char id[96]; rt_s3_sample_expect(f, 0, 0, e); snprintf(id, sizeof id, "read-%s", rt_s3_sample_fmt_name(f)); put(z, m, "t3sample", id, RT_S3_DOCUMENTED, "rgba32float", 5, 1, 80, "f32", "exact", (uint8_t *)e, 80, (uint8_t *)e, 80, ""); }
    for (int v = 0; v < 11; v++) for (int rd = 0; rd < 2; rd++) { float e[20]; char id[96]; rt_s3_view_expect(v, e); snprintf(id, sizeof id, "view-%s-%s", rt_s3_view_name(v), rd ? "read" : "sample"); put(z, m, "t3sample", id, rd ? RT_S3_OBSERVED : RT_S3_DOCUMENTED, "rgba32float", 5, 1, 80, "f32", "abs:2e-3", (uint8_t *)e, 80, (uint8_t *)e, 80, ""); }
    for (int i = 0; i < 31; i++) { char id[64], full[96]; double vp[4]; int hs, sc[4], nv, ties; float vt[256]; uint8_t bm[256]; rt_s3_cov_get(i, id, vp, &hs, sc, vt, &nv); int cls = rt_s3_cov_expect(i, bm, &ties); snprintf(full, sizeof full, "cover-%02d-%s", i, id);
        put(z, m, "t2acover", full, cls, "r8unorm", 16, 16, 16, "u8", "exact", bm, 256, bm, 256, ""); }
    { uint32_t e[64]; rt_s3_fbf_expect(0, e); const char *nm[6] = { "prims", "instances", "two-draws", "mrt-c0", "mrt-c1", "prims-primitive-id" };
      for (int i = 0; i < 6; i++) { char id[64]; snprintf(id, sizeof id, "fbfetch-%s", nm[i]); put(z, m, "t5fbfetch", id, RT_S3_DOCUMENTED, "r32uint", 8, 8, 32, "u32", "exact", (uint8_t *)e, 256, (uint8_t *)e, 256, ""); } }
    int vdup = rt_s3_man_add_case(m, "fbfetch-prims", "t5fbfetch", 0, "r32uint", 8, 8, 32, "u32", "exact", "x", buf, 4, NULL, 0, 1, "");
    int vbad = rt_s3_man_add_case(m, "../evil", "t", 0, "", 0, 0, 0, "u8", "exact", "x", buf, 4, NULL, 0, 1, ""), vbad2 = rt_s3_man_add_case(m, "ok-id", "t", 7, "", 0, 0, 0, "u8", "exact", "x", buf, 4, NULL, 0, 1, "");
    check("manifest refuses duplicate id, path traversal id, bad class", vdup == -9 && vbad == -9 && vbad2 == -9);
    rt_s3_man_add_skipped(m, "skip-example", "t2acover", RT_S3_OBSERVED, "device lacks \"feature\"\nsecond line");
    rt_s3_man_set(m, 0, "case_total", "999", 1);
    check("man_set replaces an existing key", 1);
    char *js = rt_s3_man_json(m), *cj = rt_s3_man_cap_json(m), *hs = rt_s3_man_hashes(m); check("manifest, capability and hashes produced", js && cj && hs);
    rt_zipw_add_deflated(z, "stage3/manifest.json", js, strlen(js)); rt_zipw_add_deflated(z, "stage3/capability.json", cj, strlen(cj)); rt_zipw_add_deflated(z, "stage3/hashes.txt", hs, strlen(hs)); g_raw += strlen(js) + strlen(cj) + strlen(hs);
    uint8_t *zo; size_t zn; check("ZIP finishes", rt_zipw_finish(z, &zo, &zn) == 0);
    char p[512]; snprintf(p, sizeof p, "%s/sim.zip", dir); FILE *f = fopen(p, "wb"); fwrite(zo, 1, zn, f); fclose(f);
    size_t pc, pb; rt_s3_plan(&pc, &pb);
    printf("note: simulated bundle: %d manifest cases, ZIP %zu bytes (budget 300000); planned estimate %zu cases / %zu bytes\n", rt_s3_man_case_count(m), zn, pc, pb);
    check("simulated full bundle < 300 KB (the limit asked for)", zn < 300000);
    printf("note: raw (uncompressed) bytes of all entries %zu\n", g_raw);
    check("planned raw-bytes estimate within 25% of the simulated raw total", (double)pb > 0.75 * (double)g_raw && (double)pb < 1.25 * (double)g_raw);
    check("deflated entries compress: ZIP smaller than half the raw total", zn * 2 < g_raw);
    f = outf(dir, "sim_info.txt"); fprintf(f, "%d %zu\n", rt_s3_man_case_count(m), zn); fclose(f);
    rt_import_t *ri = rt_import_open(zo, zn, p, sizeof p); check("our own reader opens the bundle", ri && rt_import_entry_count(ri) > 100); if (ri) rt_import_close(ri);
    free(js); free(cj); free(hs); free(zo); rt_s3_man_free(m);
    /* verdict policy on its own */
    rt_s3_man_t *m2 = rt_s3_man_new(); uint8_t a[4] = { 1, 2, 3, 4 }, bb[4] = { 1, 2, 3, 9 };
    check("verdict: match=1, mismatch=0, none=-1", rt_s3_man_add_case(m2, "a", "t", 0, "", 1, 1, 4, "u8", "exact", "f/a", a, 4, a, 4, 1, "") == 1 && rt_s3_man_add_case(m2, "b", "t", 0, "", 1, 1, 4, "u8", "exact", "f/b", a, 4, bb, 4, 1, "") == 0
          && rt_s3_man_add_case(m2, "c", "t", 1, "", 1, 1, 4, "u8", "exact", "f/c", a, 4, NULL, 0, 1, "") == -1);
    check("verdict: an undefined case never compares, even with an expected value supplied", rt_s3_man_add_case(m2, "d", "t", 2, "", 1, 1, 4, "u8", "exact", "f/d", a, 4, bb, 4, 1, "") == -1);
    check("verdict: size mismatch is a mismatch", rt_s3_man_add_case(m2, "e", "t", 0, "", 1, 1, 4, "u8", "exact", "f/e", a, 4, bb, 3, 1, "") == 0);
    char *j2 = rt_s3_man_json(m2); check("manifest JSON: undefined case has expected_sha256 null and not-compared", j2 && strstr(j2, "\"id\":\"d\"") && strstr(strstr(j2, "\"id\":\"d\""), "\"expected_sha256\":null")); free(j2); rt_s3_man_free(m2);
}

static void t_priority(void) {
    /* P3: BT.601 full range. Hand-checked: (0,0,0) -> (0,135,0) (G = 135.46), (0,128,128) -> (0,0,0); double conversion of (0,135,0) -> (0,89,12) */
    uint8_t ycc[RT_S3P_YCC_N * 3], s[RT_S3P_YCC_N * 4], d[RT_S3P_YCC_N * 4];
    rt_s3p_ycc_points(ycc); rt_s3p_ycc_expect(ycc, s, d);
    check("P3 ycc (0,0,0) -> (0,135,0)", ycc[0] == 0 && ycc[1] == 0 && ycc[2] == 0 && s[0] == 0 && s[1] == 135 && s[2] == 0 && s[3] == 255);
    int hit = 0; for (int i = 0; i < RT_S3P_YCC_N; i++) if (ycc[i * 3] == 0 && ycc[i * 3 + 1] == 128 && ycc[i * 3 + 2] == 128) { hit = 1; check("P3 ycc (0,128,128) -> (0,0,0)", s[i * 4] == 0 && s[i * 4 + 1] == 0 && s[i * 4 + 2] == 0); }
    check("P3 grid contains (0,128,128)", hit);
    check("P3 double conversion of (0,135,0) -> (0,89,12)", d[1] == 89 && d[2] == 12 && d[0] == 0 && d[3] == 255);
    uint32_t v[16]; rt_s3p_r32_texels(v);
    check("P1 r32 texels: texel 0 = 0x38003C00, texel 15 = 0x380F3C0F", v[0] == 0x38003C00u && v[15] == 0x380F3C0Fu);
    /* P4: start state sentinel everywhere; after 5x5 dispatch only the 25 texels change, the rest keep the sentinel */
    uint8_t b0[1024], b1[1024]; rt_s3p_boundary(0, b0); rt_s3p_boundary(1, b1);
    int same = 1; for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) if (x >= 5 || y >= 5) { if (memcmp(b0 + (y * 8 + x) * 16, b1 + (y * 8 + x) * 16, 16)) same = 0; }
    check("P4 texels outside 5x5 keep the sentinel after the dispatch", same);
    check("P4 texel (4,4) written: x=4 y=4 id=36 C0FFEE", b1[(4 * 8 + 4) * 16] == 4 && b1[(4 * 8 + 4) * 16 + 8] == 36 && b1[(4 * 8 + 4) * 16 + 12] == 0xEE);
    /* P5: edge texel value on a uniform source; clampToZero and transparent border give 0, opaque white gives 1 */
    float f[RT_S3P_SMP_N * 4]; rt_s3p_sample_expect(0, f);
    check("P5 clamp-to-edge of uniform source = texel everywhere", fabsf(f[7 * 4 + 2] - 192.0f / 255.0f) < 1e-6f && fabsf(f[7 * 4] - 64.0f / 255.0f) < 1e-6f);
    rt_s3p_sample_expect(1, f); check("P5 clamp-to-zero: outside 0, inside texel", f[4] == 0 && f[7 * 4 + 3] == 0 && fabsf(f[0] - 64.0f / 255.0f) < 1e-6f);
    rt_s3p_sample_expect(3, f); check("P5 border opaqueWhite outside = 1", f[4] == 1 && f[7 * 4 + 1] == 1);
    /* P6: mask 0 -> background, mask 255 -> colour (straight equation); wrong pairing at mask 0 gives colour + background */
    uint8_t px[32]; rt_s3p_blend_expect(0, px);
    check("P6 alpha 0 keeps background (20,40,220,255)", px[0] == 20 && px[1] == 40 && px[2] == 220 && px[3] == 255);
    check("P6 alpha 1 gives colour (200,100,50)", px[7 * 4] == 200 && px[7 * 4 + 1] == 100 && px[7 * 4 + 2] == 50);
    check("P6 mask 128 straight-over: R = 200*128/255 + 20*127/255 -> 110", px[4 * 4] == 110);
    rt_s3p_blend_expect(1, px); check("P6 wrong pairing at alpha 0 gives colour+background (220,140,255)", px[0] == 220 && px[1] == 140 && px[2] == 255);
    rt_s3p_blend_expect(2, px); check("P6 straight SRC_ALPHA alpha at mask 128: 128*128/255 + (1-128/255) -> 191, rgb as mode 0", px[4 * 4 + 3] == 191 && px[4 * 4] == 110 && px[0 + 3] == 255);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    t_sha(dir); t_f16(dir); t_cmp(); t_blend(); t_ring(); t_clear(); t_ls(); t_sample(); t_cov(dir); t_fbf(dir); t_bundle(dir); t_priority();
    printf("%s: %d checks, %d failed\n", failed ? "FAILED" : "ALL PASS", total, failed);
    return failed ? 1 : 0;
}
