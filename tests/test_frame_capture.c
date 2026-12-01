/* host/frame_capture.h: SHA-256 vectors, trigger policy, caps, set writing (the wrapper tools/frame-capture-test.sh passes a scratch dir). */
#include "frame_capture.h"
#include <stdio.h>
static int bad;
#define EXPECT(c, ...) do { if (!(c)) { bad++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void fill(uint8_t *p, uint32_t w, uint32_t h, uint8_t v) { for (size_t i = 0; i < (size_t)w * h; i++) { p[4*i] = v; p[4*i+1] = v; p[4*i+2] = v; p[4*i+3] = 255; } }
int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/tmp/fc_test"; char hex[65];
    hv_fc_sha256_hex("", 0, hex);
    EXPECT(!strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"), "sha256 empty: %s", hex);
    hv_fc_sha256_hex("abc", 3, hex);
    EXPECT(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "sha256 abc: %s", hex);
    { char m[1000]; memset(m, 'a', 1000); HvSha256 s; hv_fc_sha_init(&s); for (int i = 0; i < 1000; i++) hv_fc_sha_update(&s, m, 1000); hv_fc_sha_hex(&s, hex);
      EXPECT(!strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"), "sha256 1M a: %s", hex); }
    { const char *s = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; hv_fc_sha256_hex(s, strlen(s), hex);
      EXPECT(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"), "sha256 56-byte: %s", hex); }
    HvFc f; EXPECT(hv_fc_init(&f, "", "r") != 0, "empty dir refused");
    hv_fc_init(&f, dir, "run-1"); EXPECT(hv_fc_mkdir(&f) == 0, "mkdir");
    uint8_t *a = malloc(64 * 36 * 4), *b = malloc(64 * 36 * 4); fill(a, 64, 36, 10); fill(b, 64, 36, 200);
    EXPECT(hv_fc_decide(&f, 0, 1, 0, a, 64, 36) == HV_FC_NONE, "a non-PVG first picture asks for nothing");
    EXPECT(hv_fc_decide(&f, 100, 2, 1, a, 64, 36) == HV_FC_FIRST_PVG, "first PVG output");
    EXPECT(hv_fc_decide(&f, 200, 2, 1, a, 64, 36) == HV_FC_NONE, "same picture again: nothing");
    EXPECT(hv_fc_decide(&f, 400, 2, 1, b, 64, 36) == HV_FC_NONE, "a big change inside the 3 s gap waits (and is not remembered as new)");
    EXPECT(hv_fc_decide(&f, 4000, 2, 1, a, 64, 36) == HV_FC_CHANGE, "large change after the gap");
    EXPECT(hv_fc_decide(&f, 8000, 3, 1, a, 64, 36) == HV_FC_TRANSITION, "path change");
    EXPECT(hv_fc_decide(&f, 12000, 3, 1, a, 32, 18) == HV_FC_TRANSITION, "resolution change");
    f.manual_pending = 1; EXPECT(hv_fc_decide(&f, 12001, 3, 1, a, 32, 18) == HV_FC_MANUAL, "manual wins, no gap needed");
    /* set writing */
    uint8_t raw[16]; for (int i = 0; i < 16; i++) raw[i] = (uint8_t)i;
    HvFcMeta m; memset(&m, 0, sizeof m); m.why = "manual"; m.pixel_format = "RGBA16Float"; m.d_same_frame = 1; m.swap_id = 7; m.mapping_id = 541; m.w = 2; m.h = 1; m.raw_bpp = 8;
    HvFcFile fl[3] = { { "gpu_render.raw", NULL, 0 }, { "pvg_rgba16f.raw", raw, 16 }, { "pvg_bgra.raw", raw, 8 } };
    f.manual_pending = 1; uint64_t n = hv_fc_write_set(&f, &m, fl, 3);
    EXPECT(n > 24 && f.sets == 1 && f.manual_pending == 0, "set written (%llu)", (unsigned long long)n);
    char p[1100]; snprintf(p, sizeof p, "%s/set-001/meta.txt", dir); FILE *fp = fopen(p, "r"); char buf[4096] = ""; if (fp) { size_t r = fread(buf, 1, sizeof buf - 1, fp); buf[r] = 0; fclose(fp); }
    EXPECT(strstr(buf, "swap_id=7") && strstr(buf, "mapping_id=541") && strstr(buf, "file gpu_render.raw=not collected") && strstr(buf, "same_frame_C_vs_D=yes"), "meta content: %s", buf);
    hv_fc_sha256_hex(raw, 16, hex); EXPECT(strstr(buf, hex) != NULL, "meta carries the file's sha256");
    /* caps */
    EXPECT(hv_fc_room(&f, 1000, 0) == 1, "room");
    f.sets = HV_FC_AUTO_SETS; EXPECT(hv_fc_room(&f, 1000, 0) == 0 && hv_fc_room(&f, 1000, 1) == 1, "auto stops at 6, manual still has 2");
    f.sets = HV_FC_MAX_SETS; EXPECT(hv_fc_room(&f, 1000, 1) == 0, "8 sets is the cap");
    f.sets = 1; f.bytes = HV_FC_MAX_BYTES - 10; EXPECT(hv_fc_room(&f, 11, 1) == 0 && hv_fc_room(&f, 10, 1) == 1, "byte cap is checked before writing");
    /* a write failure leaves nothing and counts no set */
    HvFc g; hv_fc_init(&g, "/nonexistent-dir-xyz/fc", "r"); EXPECT(hv_fc_write_set(&g, &m, fl, 3) == 0 && g.sets == 0 && g.failed == 1, "failed write counts no set");
    free(a); free(b); printf(bad ? "frame_capture: %d FAILED\n" : "frame_capture: all ok\n", bad); return bad != 0;
}
