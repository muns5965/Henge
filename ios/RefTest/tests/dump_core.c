/* Dump of the C core (Core/rt_s3.c, Core/rt_bundle.c ZIP writer) for the equivalence check against the Swift port (App/RTCoreSwift.swift): dump_core.swift prints the same text.
 * Usage: dump_core <zip out> > dump.txt. Built and compared by tests/run_equiv.sh. Every line format here has a twin in dump_core.swift: change both together. */
#include "../Core/rt_s3.h"
#include "../Core/rt_bundle.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void hexb(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", p[i]); }
static void dbits(double d) { if (d != d) { printf("nan"); return; } uint64_t u; memcpy(&u, &d, 8); printf("%016llx", (unsigned long long)u); }
static void fbits(float f) { if (f != f) { printf("nan"); return; } uint32_t u; memcpy(&u, &f, 4); printf("%08x", u); }
static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

static void f16from(double v) { printf("f16from "); dbits(v); printf(" %04x\n", rt_f16_from_double(v)); }

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    /* ---- sha256 ---- */
    for (int n = 0; n <= 300; n++) { uint8_t *b = malloc(n + 1); for (int i = 0; i < n; i++) b[i] = (uint8_t)((i * 7 + 3) & 255); char h[65]; rt_sha256_hex(b, (size_t)n, h); printf("sha %d %s\n", n, h); free(b); }
    { int big[] = { 1000, 4096, 65535, 65536, 100003 }; for (int k = 0; k < 5; k++) { int n = big[k]; uint8_t *b = malloc(n); for (int i = 0; i < n; i++) b[i] = (uint8_t)((i * 7 + 3) & 255); char h[65]; rt_sha256_hex(b, (size_t)n, h); printf("sha %d %s\n", n, h); free(b); } }
    /* ---- half -> double, all 65536 ---- */
    for (int h = 0; h < 65536; h++) { printf("f16to %04x ", h); dbits(rt_f16_to_double((uint16_t)h)); printf("\n"); }
    /* ---- double -> half: exact values, midpoints and their neighbours, boundaries, special values, random ---- */
    for (int h = 0; h < 0x7c00; h++) {
        double a = rt_f16_to_double((uint16_t)h), b = rt_f16_to_double((uint16_t)(h + 1));
        double m = (a + b) / 2;
        f16from(a); f16from(-a); f16from(m); f16from(-m); f16from(nextafter(m, 0)); f16from(nextafter(m, INFINITY)); f16from(-nextafter(m, 0)); f16from(-nextafter(m, INFINITY));
    }
    { double sp[] = { 0.0, -0.0, INFINITY, -INFINITY, NAN, -NAN, 65504.0, 65519.0, 65519.99999999999, 65520.0, 65520.00000000001, 65536.0, 1e30, -1e30, 1e-30, -1e-30,
        ldexp(1.0, -14), nextafter(ldexp(1.0, -14), 0), nextafter(ldexp(1.0, -14), 1), ldexp(1.0, -24), ldexp(1.0, -25), nextafter(ldexp(1.0, -25), 0), nextafter(ldexp(1.0, -25), 1), ldexp(1.0, -26),
        ldexp(1.0, -24) * 1.5, ldexp(1.0, -24) * 2.5, ldexp(1023.5, -24), ldexp(1023.0, -24), ldexp(1024.0, -24) - ldexp(1.0, -40), 4.9e-324, 1.0, 0.1, 1.0 / 3.0, 2047.5, 2048.5, 4095.0, 4097.0 };
      for (size_t i = 0; i < sizeof sp / sizeof sp[0]; i++) f16from(sp[i]); }
    for (int i = 0; i < 20000; i++) { uint64_t u = rnd(); double d; if (i % 2) { u &= 0xffffffffull; d = ldexp((double)u / 4294967296.0, (int)(rnd() % 50) - 30); if (rnd() & 1) d = -d; } else { memcpy(&d, &u, 8); } f16from(d); }
    /* ---- comparison ---- */
    { static const char *E[] = { "u8", "u8", "u8", "f16", "f16", "f16", "f32", "f32", "u32", "bytes", "f32", "u8", "u8", "f16", "u8", "u32", "u16", "f16" };
      static const char *T[] = { "exact", "lsb:1", "lsb:3", "ulp:1", "ulp:4", "exact", "abs:0.5", "exact", "exact", "exact", "lsb:1", "ulp:1", "lsb:x", "ulp:-1", "lsb:0", "ulp:1", "exact", "ulp:1" };
      static const uint16_t H[] = { 0x0000, 0x8000, 0x0001, 0x8001, 0x3c00, 0x3c01, 0x3bff, 0x7bff, 0xfbff, 0x7c00, 0xfc00, 0x7c01, 0x7e00, 0xfe00, 0xffff, 0x03ff, 0x0400, 0x83ff };
      static const uint32_t F[] = { 0x00000000, 0x80000000, 0x3f800000, 0x3f800001, 0x3fc00000, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00000, 0x00000001, 0x7f7fffff, 0x3f000000, 0xbf000000, 0x40000000 };
      for (int t = 0; t < 18; t++) for (int rep = 0; rep < 40; rep++) {
        size_t nb = (t == 17 && rep % 2) ? 7 : 64; uint8_t a[64], b[64];
        for (size_t i = 0; i < 64; i++) { a[i] = (uint8_t)rnd(); b[i] = (rnd() % 3) ? a[i] : (uint8_t)(a[i] + (rnd() % 7) - 3); }
        if (!strcmp(E[t], "f16") || t == 17) for (int i = 0; i < 32; i++) { uint16_t x = H[rnd() % 18], y = (rnd() % 2) ? x : H[rnd() % 18]; if (rnd() % 4 == 0) y = (uint16_t)(x + 1); a[i * 2] = (uint8_t)x; a[i * 2 + 1] = (uint8_t)(x >> 8); b[i * 2] = (uint8_t)y; b[i * 2 + 1] = (uint8_t)(y >> 8); }
        if (!strcmp(E[t], "f32")) for (int i = 0; i < 16; i++) { uint32_t x = F[rnd() % 14], y = (rnd() % 2) ? x : F[rnd() % 14]; for (int k = 0; k < 4; k++) { a[i * 4 + k] = (uint8_t)(x >> (8 * k)); b[i * 4 + k] = (uint8_t)(y >> (8 * k)); } }
        if (rep % 4 == 0) memcpy(b, a, 64); else if (rep % 4 == 1) { memcpy(b, a, 64); b[rnd() % nb] += 1; }
        rt_s3_cmp_t r; int rc = rt_s3_compare(a, b, nb, E[t], T[t], &r);
        printf("cmp %s %s n=%zu rc=%d elems=%zu ndiff=%zu first=%zu max=%.17g\n", E[t], T[t], nb, rc, r.n_elems, r.ndiff, r.first_diff, r.max_diff);
      } }
    /* ---- expected-value derivations ---- */
    printf("blendcount %d grid %d %d\n", rt_s3_blend_config_count(), rt_s3_blend_grid(0), rt_s3_blend_grid(1));
    { float bc[4]; rt_s3_blend_color(bc); printf("blendcolor "); for (int i = 0; i < 4; i++) { fbits(bc[i]); printf(" "); } printf("\n"); }
    for (int mode = 0; mode < 2; mode++) { float S[64], D[64]; int n = rt_s3_blend_grid(mode); rt_s3_blend_tables(mode, S, D); printf("blendtab %d ", mode); for (int i = 0; i < n * 4; i++) { fbits(S[i]); printf(" "); fbits(D[i]); printf(" "); } printf("\n"); }
    for (int i = -1; i <= 36; i++) { int sf = -7, df = -7, op = -7; int rc = rt_s3_blend_config(i, &sf, &df, &op); printf("blendcfg %d rc=%d %d %d %d unorm=%d\n", i, rc, rc ? 0 : sf, rc ? 0 : df, rc ? 0 : op, rt_s3_blend_unorm_subset(i)); }
    for (int mode = 0; mode < 2; mode++) for (int bgra = 0; bgra < 2; bgra++) for (int i = 0; i < 37; i++) {
        uint8_t out[2048]; memset(out, 0xAA, sizeof out); int ties = -5; size_t w = rt_s3_blend_expect(i, mode, bgra, out, sizeof out, &ties);
        printf("blendexp %d %d %d wrote=%zu ties=%d ", mode, bgra, i, w, w ? ties : 0); hexb(out, w); printf("\n"); }
    { uint8_t o[16]; size_t w = rt_s3_blend_expect(0, 0, 0, o, 16, NULL); printf("blendexp-small wrote=%zu\n", w); }
    { uint8_t t[24 * 24 * 4]; rt_s3_ring_texture(t); printf("ringtex "); hexb(t, sizeof t); printf("\n"); }
    for (int b = 0; b < 2; b++) { float q[32]; int n = rt_s3_ring_quads(b, q); printf("ringquads %d n=%d ", b, n); for (int i = 0; i < n * 8; i++) { fbits(q[i]); printf(" "); } printf("\n"); }
    for (int f = -1; f < 4; f++) { static uint8_t o[32 * 32 * 8]; size_t w = rt_s3_ring_expect(f, o, sizeof o); printf("ringexp %d wrote=%zu ", f, w); hexb(o, w); printf("\n"); }
    printf("clearcount %d\n", rt_s3_clear_fmt_count());
    for (int f = 0; f < 8; f++) for (int k = 0; k < rt_s3_clear_color_count(f); k++) {
        double c[4]; rt_s3_clear_color(f, k, c); uint8_t px[16]; memset(px, 0, sizeof px); int cls = -1; char tol[24]; memset(tol, 0, sizeof tol);
        int n = rt_s3_clear_expect(f, k, px, &cls, tol);
        printf("clear %d %d name=%s elem=%s bpp=%d col=", f, k, rt_s3_clear_fmt_name(f), rt_s3_clear_elem(f), rt_s3_clear_bpp(f)); for (int i = 0; i < 4; i++) { dbits(c[i]); printf(" "); } printf("n=%d cls=%d tol=%s px=", n, cls, tol); hexb(px, 16); printf("\n"); }
    for (int w = 0; w < 2; w++) { uint8_t p[256]; rt_s3_ls_pattern(w, p); printf("lspat %d ", w); hexb(p, 256); printf("\n"); }
    for (int lm = 0; lm < 3; lm++) for (int sm = 0; sm < 2; sm++) for (int pat = 0; pat < 2; pat++) {
        uint8_t o[256]; memset(o, 0x55, sizeof o); size_t n = rt_s3_ls_expect(lm, sm, pat, o); printf("lsexp %d %d %d cls=%d n=%zu ", lm, sm, pat, rt_s3_ls_class(lm, sm), n); hexb(o, n); printf("\n"); }
    printf("samplecount %d views %d points %d\n", rt_s3_sample_fmt_count(), rt_s3_view_count(), RT_S3_SMP_POINTS);
    { float p[40]; rt_s3_sample_points(p); printf("samplepts "); for (int i = 0; i < 40; i++) { fbits(p[i]); printf(" "); } printf("\n"); for (int i = -1; i <= 20; i++) printf("inside %d %d\n", i, rt_s3_sample_point_inside(i)); }
    for (int f = 0; f < 5; f++) { uint8_t t[64]; memset(t, 0, sizeof t); rt_s3_sample_texels(f, t); printf("sample %d name=%s bpp=%d texels=", f, rt_s3_sample_fmt_name(f), rt_s3_sample_bpp(f)); hexb(t, 16 * (size_t)rt_s3_sample_bpp(f)); printf("\n");
        for (int addr = 0; addr < 4; addr++) for (int lin = 0; lin < 2; lin++) { float o[80]; rt_s3_sample_expect(f, addr, lin, o); printf("sampleexp %d %d %d ", f, addr, lin); for (int i = 0; i < 80; i++) { fbits(o[i]); printf(" "); } printf("\n"); } }
    for (int v = -1; v <= 11; v++) { int bf = -1, swz[4] = { -1, -1, -1, -1 }, kind = -1; int rc = rt_s3_view_info(v, &bf, swz, &kind); printf("view %d rc=%d bf=%d swz=%d,%d,%d,%d kind=%d", v, rc, rc ? 0 : bf, rc ? 0 : swz[0], rc ? 0 : swz[1], rc ? 0 : swz[2], rc ? 0 : swz[3], rc ? 0 : kind);
        if (!rc) { float o[20]; rt_s3_view_expect(v, o); printf(" name=%s exp=", rt_s3_view_name(v)); for (int i = 0; i < 20; i++) { fbits(o[i]); printf(" "); } } printf("\n"); }
    printf("covcount %d\n", rt_s3_cov_count());
    for (int i = -1; i < 33; i++) {
        char id[64]; double vp[4]; int hs = -1, sc[4]; float v[256]; int nv = -1; int rc = rt_s3_cov_get(i, id, vp, &hs, sc, v, &nv);
        uint8_t bm[256]; int ties = -1; int cls = rt_s3_cov_expect(i, bm, &ties);
        printf("cov %d rc=%d cls=%d", i, rc, cls); if (rc == 0) { printf(" id=%s vp=", id); for (int k = 0; k < 4; k++) { dbits(vp[k]); printf(","); } printf(" hs=%d sc=%d,%d,%d,%d nv=%d v=", hs, sc[0], sc[1], sc[2], sc[3], nv); for (int k = 0; k < nv * 2; k++) { fbits(v[k]); printf(","); } printf(" ties=%d bm=", ties); hexb(bm, 256); } printf("\n"); }
    for (int c1 = 0; c1 < 2; c1++) { uint32_t o[64]; rt_s3_fbf_expect(c1, o); int same = 1; for (int k = 1; k < 64; k++) if (o[k] != o[0]) same = 0; printf("fbf %d %08x same=%d\n", c1, o[0], same); }
    { size_t c, b; rt_s3_plan(&c, &b); printf("plan %zu %zu\n", c, b); }
    /* ---- manifest ---- */
    {
        rt_s3_man_t *m = rt_s3_man_new();
        rt_s3_man_set(m, 1, "device_name", "Test \"Pad\" \\ \xc3\xbc\n\t\x01", 0); rt_s3_man_set(m, 1, "family_apple9", "true", 1); rt_s3_man_set(m, 1, "max_buffer_length", "1234567", 1); rt_s3_man_set(m, 1, "family_apple9", "false", 1);
        rt_s3_man_set(m, 0, "app_version", "1.0 (1)", 0); rt_s3_man_set(m, 0, "seconds", "12", 1); rt_s3_man_set(m, 0, "provenance", "one device", 0);
        printf("addcompile %d\n", rt_s3_man_add_compile(m, "s3_blend", "abcd", "fastMathEnabled=false languageVersion=3.0 macros=[]", 1, ""));
        printf("addcompile %d\n", rt_s3_man_add_compile(m, "s3_fill", "", "opts", 0, "error: \"x\"\nline2\ttab \\ \xc3\xbc"));
        uint8_t a8[16], e8[16], e8b[16]; for (int i = 0; i < 16; i++) { a8[i] = (uint8_t)(i * 3); e8[i] = a8[i]; e8b[i] = (uint8_t)(a8[i] + (i == 5 ? 2 : 0)); }
        uint8_t h1[16] = { 0x00, 0x3c, 0x01, 0x3c, 0x00, 0x7e, 0x00, 0x7c, 0, 0, 0, 0, 0, 0, 0, 0 }, h2[16] = { 0x01, 0x3c, 0x03, 0x3c, 0x01, 0x7e, 0x00, 0x7c, 0, 0, 0, 0, 0, 0, 0, 0 };
        float fa[4] = { 1.0f, 2.0f, 3.0f, NAN }, fe[4] = { 1.0f, 2.25f, 3.0f, NAN };
        printf("case %d\n", rt_s3_man_add_case(m, "match-1", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "stage3/t1blend/match-1.bin", a8, 16, e8, 16, 1, "note a"));
        printf("case %d\n", rt_s3_man_add_case(m, "mismatch-1", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "stage3/t1blend/mismatch-1.bin", a8, 16, e8b, 16, 0, "note \"b\""));
        printf("case %d\n", rt_s3_man_add_case(m, "lsb-1", "t4clear", 1, "r8unorm", 4, 4, 4, "u8", "lsb:2", "stage3/t4clear/lsb-1.bin", a8, 16, e8b, 16, -1, ""));
        printf("case %d\n", rt_s3_man_add_case(m, "und-1", "t4loadstore", 2, "rgba8unorm", 8, 8, 32, "u8", "exact", "stage3/t4loadstore/und-1.bin", a8, 16, e8, 16, 1, "undefined with expected"));
        printf("case %d\n", rt_s3_man_add_case(m, "noexp-1", "t3sample", 1, "r16float", 2, 2, 4, "f16", "ulp:1", "stage3/t3sample/noexp-1.bin", h1, 8, NULL, 0, 1, "no expected"));
        printf("case %d\n", rt_s3_man_add_case(m, "f16-ulp", "t3sample", 0, "r16float", 2, 2, 4, "f16", "ulp:1", "stage3/t3sample/f16-ulp.bin", h1, 8, h2, 8, 1, "ulp"));
        printf("case %d\n", rt_s3_man_add_case(m, "f32-abs", "t3sample", 0, "r32float", 2, 2, 8, "f32", "abs:0.1", "stage3/t3sample/f32-abs.bin", (uint8_t *)fa, 16, (uint8_t *)fe, 16, 0, "abs"));
        printf("case %d\n", rt_s3_man_add_case(m, "size-diff", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "stage3/t1blend/size-diff.bin", a8, 16, e8, 8, 1, ""));
        printf("case %d\n", rt_s3_man_add_case(m, "badspec", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "ulp:1", "stage3/t1blend/badspec.bin", a8, 16, e8, 16, 1, ""));
        printf("case %d\n", rt_s3_man_add_case(m, "match-1", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "x.bin", a8, 16, e8, 16, 1, "duplicate id"));
        printf("case %d\n", rt_s3_man_add_case(m, "bad id", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "x.bin", a8, 16, e8, 16, 1, "space"));
        printf("case %d\n", rt_s3_man_add_case(m, "../up", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "x.bin", a8, 16, e8, 16, 1, "dotdot"));
        printf("case %d\n", rt_s3_man_add_case(m, "badclass", "t1blend", 3, "rgba8unorm", 2, 2, 8, "u8", "exact", "x.bin", a8, 16, e8, 16, 1, "cls 3"));
        printf("case %d\n", rt_s3_man_add_case(m, "empty-data", "t1blend", 1, "none", 0, 0, 0, "bytes", "exact", "stage3/t1blend/empty-data.bin", NULL, 0, NULL, 0, -1, "empty"));
        printf("skipped %d\n", rt_s3_man_add_skipped(m, "skip-1", "t5fbfetch", 1, "no \"fb fetch\" here"));
        printf("skipped %d\n", rt_s3_man_add_skipped(m, "skip-1", "t5fbfetch", 1, "duplicate"));
        printf("count %d\n", rt_s3_man_case_count(m));
        char *j = rt_s3_man_json(m), *cj = rt_s3_man_cap_json(m), *hs = rt_s3_man_hashes(m);
        printf("MANIFEST-BEGIN\n%sMANIFEST-END\nCAP-BEGIN\n%sCAP-END\nHASHES-BEGIN\n%sHASHES-END\n", j, cj, hs); free(j); free(cj); free(hs); rt_s3_man_free(m);
    }
    /* ---- ZIP: the same files through the stored and the deflated writer; contents, not bytes, are compared (tests/run_equiv.sh) ---- */
    {
        rt_zipw_t *w = rt_zipw_new(); int sizes[] = { 0, 1, 100, 65536, 100000 };
        for (int i = 0; i < 5; i++) { uint8_t *d = malloc(sizes[i] + 1); for (int j = 0; j < sizes[i]; j++) d[j] = (uint8_t)((j * 31 + i * 7 + 5) & 255); char nm[64]; snprintf(nm, sizeof nm, "stage3/t%d/file-%d.bin", i, i);
            printf("zipadd %s %d\n", nm, rt_zipw_add_deflated(w, nm, d, (size_t)sizes[i])); free(d); }
        { uint8_t d[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 }; const char *bad[] = { "../x", "a b", "/abs", "", "ok-name_1.txt" }; for (int i = 0; i < 5; i++) printf("zipadd %s %d\n", bad[i], rt_zipw_add(w, bad[i], d, 10)); }
        uint8_t *out = NULL; size_t n = 0; int rc = rt_zipw_finish(w, &out, &n); printf("zipfinish %d\n", rc);
        FILE *f = fopen(argv[1], "wb"); if (!f || fwrite(out, 1, n, f) != n) return 3; fclose(f); free(out);
    }
    return 0;
}
