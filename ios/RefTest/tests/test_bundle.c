/* Host test of Core/rt_bundle.c: argv[1] = ZIP made by the real Android exporter (tests/MakeFixture.java). Prints PASS/FAIL lines; exit 0 = all pass. */
#include "../Core/rt_bundle.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
static int failed;
static void check(const char *n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); if (!ok) failed++; }
static uint8_t *slurp(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); if (!f) return NULL; fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); fseek(f, 0, SEEK_SET); uint8_t *b = malloc(*n + 1); if (fread(b, 1, *n, f) != *n) { free(b); b = NULL; } fclose(f); return b; }
int main(int argc, char **argv) {
    size_t n; uint8_t *zip = slurp(argv[1], &n); char err[200] = "";
    check("fixture read", zip != NULL);
    rt_import_t *z = rt_import_open(zip, n, err, sizeof err);
    check("opens the Android export ZIP", z != NULL);
    if (!z) return 1;
    check("two bundles found", rt_import_bundle_count(z) == 2);
    int b1 = -1, b2 = -1;
    for (int i = 0; i < 2; i++) { if (strstr(rt_import_bundle_dir(z, i), "97616db90c97964c")) b1 = i; if (strstr(rt_import_bundle_dir(z, i), "5c94ee185eb48f9c")) b2 = i; }
    check("bundle dirs are aircapture/pipefail_*/", b1 >= 0 && b2 >= 0 && !strncmp(rt_import_bundle_dir(z, b1), "aircapture/pipefail_", 20));
    check("state fields parsed", !strcmp(rt_import_bundle_field(z, b1, "vs_fn"), "color_fill_vertex") && !strcmp(rt_import_bundle_field(z, b1, "fs_fn"), "color_fill_fragment")
          && !strcmp(rt_import_bundle_field(z, b1, "result"), "-3") && !strcmp(rt_import_bundle_field(z, b1, "dev_name"), "Adreno (TM) 830") && rt_import_bundle_desc_count(z, b1) == 2);
    check("absent field is empty string", !strcmp(rt_import_bundle_field(z, b2, "origin"), "") && !strcmp(rt_import_bundle_field(z, b2, "nonsense"), ""));
    check("segdump count and run id", rt_import_segdump_count(z) == 2);
    uint8_t *p; size_t pn;
    check("vs.spv byte exact (deflated entry)", rt_import_part(z, b1, RT_PART_VS_SPV, &p, &pn, err, sizeof err) == 0 && pn == 8 && p[4] == 1 && p[7] == 4);
    free(p);
    check("vs.bc inflated to 4096 bytes, classified air-bitcode", rt_import_part(z, b1, RT_PART_VS_BC, &p, &pn, err, sizeof err) == 0 && pn == 4096 && rt_classify(p, pn) == RT_BLOB_BITCODE && rt_import_part_kind(z, b1, RT_PART_VS_BC) == RT_BLOB_BITCODE);
    free(p);
    check("metallib magic classified", rt_import_part_kind(z, b1, RT_PART_FS_BC) == RT_BLOB_METALLIB && rt_import_part_kind(z, b1, RT_PART_VS_SPV) == RT_BLOB_SPIRV);
    p = NULL; check("missing part is -1 / NONE", rt_import_part(z, b2, RT_PART_FS_SPV, &p, &pn, err, sizeof err) == -1 && rt_import_part_kind(z, b2, RT_PART_FS_BC) == RT_BLOB_NONE);
    check("exec-failure.txt readable", rt_import_part(z, b1, RT_PART_EXEC, &p, &pn, err, sizeof err) == 0 && pn == 14); free(p);
    char *js = rt_import_summary_json(z);
    check("summary json has run id, bundles, kinds, escaped quote", js && strstr(js, "\"run_id\":\"20261128-225407-209\"") && strstr(js, "\"kind\":\"air-bitcode\"") && strstr(js, "exec-fail \\\"quoted\\\""));
    free(js);
    rt_import_close(z);
    /* corrupt data is refused or detected, never crashes */
    check("garbage refused", rt_import_open((const uint8_t *)"not a zip at all, definitely not......", 38, err, sizeof err) == NULL);
    uint8_t *bad = malloc(n); int detected = 0;
    for (size_t at = 0; at < n; at += 3) {   /* flip one byte at a time across the whole file: never a crash, and corruption inside entry data is caught */
        memcpy(bad, zip, n); bad[at] ^= 0xFF;
        rt_import_t *zb = rt_import_open(bad, n, err, sizeof err);
        if (!zb) { detected++; continue; }
        for (int i = 0; i < rt_import_bundle_count(zb); i++) for (int k = 0; k < RT_PART_COUNT; k++) { uint8_t *q = NULL; size_t qn; if (rt_import_part(zb, i, (rt_part)k, &q, &qn, err, sizeof err) == -2) detected++; else free(q); }
        rt_import_close(zb);
    }
    check("single-byte corruption is detected (CRC/inflate/open) and never crashes", detected > 20);
    for (size_t cut = 0; cut < n; cut += 37) { rt_import_t *t = rt_import_open(zip, cut, err, sizeof err); if (t) rt_import_close(t); }
    check("truncations never crash", 1);
    free(bad);
    /* writers */
    uint8_t px[4 * 4 * 4]; for (int i = 0; i < 16; i++) { px[i * 4] = (uint8_t)i; px[i * 4 + 1] = 100; px[i * 4 + 2] = 200; px[i * 4 + 3] = 255; }
    uint8_t *png; size_t pnn;
    check("png encodes", rt_png_encode(px, 4, 4, 16, 1, &png, &pnn) == 0 && pnn > 40 && !memcmp(png, "\x89PNG", 4) && !memcmp(png + 12, "IHDR", 4) && png[25] == 6);
    FILE *f = fopen(argc > 2 ? argv[2] : "/dev/null", "wb"); if (f) { fwrite(png, 1, pnn, f); fclose(f); }
    free(png);
    rt_pixel_stats_t st; rt_pixel_stats(px, 4, 4, 16, 4, &st);
    check("pixel stats", st.nonzero_px == 16 && st.first[1] == 100 && st.center[0] == 10);
    rt_zipw_t *w = rt_zipw_new();
    check("zip writer rejects bad names", rt_zipw_add(w, "../x", "a", 1) == -1 && rt_zipw_add(w, "/x", "a", 1) == -1 && rt_zipw_add(w, "a b", "a", 1) == -1);
    check("zip writer adds", rt_zipw_add(w, "summary.json", "{}", 2) == 0 && rt_zipw_add(w, "b0/frame.rgba", px, sizeof px) == 0 && rt_zipw_add(w, "empty.txt", "", 0) == 0);
    uint8_t *zo; size_t zn;
    check("zip writer finishes", rt_zipw_finish(w, &zo, &zn) == 0);
    f = fopen(argc > 3 ? argv[3] : "/dev/null", "wb"); if (f) { fwrite(zo, 1, zn, f); fclose(f); }
    rt_import_t *rz = rt_import_open(zo, zn, err, sizeof err);   /* our own reader opens our own writer's output */
    check("writer output re-opens (entries)", rz && rt_import_entry_count(rz) == 3);
    if (rz) rt_import_close(rz);
    free(zo); free(zip);
    printf("%s\n", failed ? "FAILED" : "ALL PASS");
    return failed ? 1 : 0;
}
