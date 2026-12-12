/* host/screen_history.h: the save policy (changed picture, interval, caps), the downscale, and the PNG writer (the shell wrapper tools/screen-history-test.sh decodes the PNG with Python). Usage: test_screen_history <dir> */
#include "screen_history.h"
#include <stdio.h>
static int bad;
#define EXPECT(c, ...) do { if (!(c)) { bad++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/tmp";
    HvScreenHist s; char p[1000];
    EXPECT(hv_sh_init(&s, "", 1000, 10, 0) != 0, "empty dir refused");
    EXPECT(hv_sh_init(&s, dir, 10, 0, 0) == 0 && s.interval_ms == 250 && s.max_files == 1, "interval and count are clamped");
    hv_sh_init(&s, dir, 1000, 3, 1ull << 30);
    EXPECT(hv_sh_decide(&s, 0, 111) == 1, "the first picture is saved");
    hv_sh_saved(&s, 0, 111, 1000);
    EXPECT(hv_sh_decide(&s, 500, 111) == 0, "the same picture is not saved again");
    EXPECT(hv_sh_decide(&s, 500, 222) == 0, "a changed picture inside the interval waits");
    EXPECT(hv_sh_decide(&s, 1000, 222) == 1, "...and is saved once the interval has passed (the change was not lost)");
    hv_sh_saved(&s, 1000, 222, 1000);
    hv_sh_saved(&s, 2000, 333, 1000);
    EXPECT(hv_sh_decide(&s, 5000, 444) == 0 && s.full, "the file cap stops saving");
    EXPECT(hv_sh_want_final(&s, 555) == 1 && hv_sh_want_final(&s, 666) == 0, "the final picture is still kept once, past the cap");
    hv_sh_init(&s, dir, 1000, 100, 1500); hv_sh_saved(&s, 0, 1, 1000); hv_sh_saved(&s, 1000, 2, 1000);
    EXPECT(hv_sh_decide(&s, 9000, 3) == 0 && s.full, "the byte cap stops saving");
    /* the interval grows so that 60 files reach far past the first minute; the last 8 of the 60 are the structural-change reserve, so ordinary saves stop at 52 */
    hv_sh_init(&s, dir, 1000, 60, 1ull << 30); { uint64_t t = 0; unsigned n = 0; uint64_t h = 1;
        while (!s.full && t < 2000000) { if (hv_sh_decide(&s, t, h)) { hv_sh_saved(&s, t, h, 1000); n++; h++; } t += 250; }
        EXPECT(n == 52 && s.full, "ordinary saves stop at 52, the reserve of 8 stays free (%u saved)", n);
        EXPECT(t > 200000 && t < 450000, "52 ordinary files with a 1 s base cover about 240 s (was about 370 s with 60) (reached %llu ms)", (unsigned long long)t); }
    EXPECT(hv_sh_interval(&s) == 16000 || hv_sh_interval(&s) == 32000, "the interval keeps growing (%u)", hv_sh_interval(&s));
    /* fine window: after the first picture, 30 s of changed pictures at the base interval, and the growth counts only what is saved after it */
    hv_sh_init(&s, dir, 1000, 60, 1ull << 30); hv_sh_first(&s, 5000);
    { unsigned n = 0; uint64_t h = 1; for (uint64_t t = 5000; t < 5000 + HV_SH_FINE_MS; t += 250) if (hv_sh_decide(&s, t, h)) { hv_sh_saved(&s, t, h, 1000); n++; h++; }
      EXPECT(n == 30 && s.coarse_saved == 0, "30 saves in the 30 s fine window, none counted for the growth (%u / %u)", n, s.coarse_saved);
      EXPECT(hv_sh_decide(&s, 5000 + HV_SH_FINE_MS + 100, h) == 1 && hv_sh_interval(&s) == 1000, "right after the window the interval still starts at the base"); }
    /* structural changes: reserve, cooldown, baseline, black <-> picture */
    { HvScreenHist k; HvShSig tl = {0, 0, 239, 135, 32000}, ce = {120, 67, 359, 202, 32000}, bl = {0, 0, 0, 0, 0}, same = {2, 3, 240, 134, 31000}; const uint32_t cv = 480 * 270;
      hv_sh_init(&k, dir, 1000, 60, 1ull << 30);
      EXPECT(!hv_sh_is_key(&k, &tl, cv, 0), "no baseline yet: the first picture is never structural");
      hv_sh_baseline(&k, &tl); k.saved = 1;
      EXPECT(!hv_sh_is_key(&k, &same, cv, 100), "a small shift of the same picture is not structural");
      EXPECT(hv_sh_is_key(&k, &ce, cv, 100), "the picture moving from the upper left to the centre is structural");
      hv_sh_key_saved(&k, 100, 9, &ce);
      EXPECT(!hv_sh_is_key(&k, &tl, cv, 300), "the 400 ms cooldown holds a quick flip back");
      EXPECT(hv_sh_is_key(&k, &tl, cv, 600), "...and lets it through afterwards");
      hv_sh_key_saved(&k, 600, 10, &tl);
      EXPECT(hv_sh_is_key(&k, &bl, cv, 1200), "picture -> black is structural"); hv_sh_key_saved(&k, 1200, 11, &bl);
      EXPECT(hv_sh_is_key(&k, &ce, cv, 1800), "black -> picture is structural"); hv_sh_key_saved(&k, 1800, 12, &ce);
      EXPECT(!hv_sh_is_key(&k, &ce, cv, 9000), "the same structure again is not saved again");
      HvScreenHist r; hv_sh_init(&r, dir, 1000, 60, 1ull << 30); hv_sh_baseline(&r, &tl);
      for (unsigned i = 0; i < 20; i++) { const HvShSig *g = (i & 1) ? &tl : &ce; if (hv_sh_is_key(&r, g, cv, 1000 + i * 1000ull)) hv_sh_key_saved(&r, 1000 + i * 1000ull, i, g); }
      EXPECT(r.key_saved == HV_SH_KEY_RESERVE && r.saved == HV_SH_KEY_RESERVE, "a flip-flop uses the reserve of %u and stops (%u)", HV_SH_KEY_RESERVE, r.key_saved);
      /* ordinary saves cannot eat the reserve, the total stays within max_files */
      HvScreenHist q; hv_sh_init(&q, dir, 1000, 20, 1ull << 30); hv_sh_baseline(&q, &tl); unsigned o = 0; uint64_t h = 100;
      for (uint64_t t = 0; t < 4000000; t += 250) { if (hv_sh_decide(&q, t, h)) { hv_sh_saved(&q, t, h, 10); o++; h++; } }
      EXPECT(o == 12, "20 files: 12 ordinary, 8 left for structural changes (%u)", o);
      unsigned kk = 0; for (unsigned i = 0; i < 30; i++) { const HvShSig *g = (i & 1) ? &tl : &ce; if (hv_sh_is_key(&q, g, cv, 5000000 + i * 1000ull)) { hv_sh_key_saved(&q, 5000000 + i * 1000ull, i, g); kk++; } }
      EXPECT(kk == 8 && q.saved == 20, "the reserve is usable and the total never exceeds max_files (%u keys, %u saved)", kk, q.saved);
      /* a boot progress bar (small nonblack growth in the same place) is not structural */
      HvShSig b1 = {100, 100, 380, 160, 20000}, b2 = {100, 100, 380, 160, 22000};
      EXPECT(!hv_sh_sig_differs(&b1, &b2, cv), "progress-bar-like growth is not structural");
      /* hv_sh_sig on a real buffer */
      static uint8_t img[480 * 270 * 3]; memset(img, 0, sizeof img);
      for (int y = 10; y < 50; y++) for (int x = 20; x < 100; x++) img[((size_t)y * 480 + x) * 3 + 1] = 200;
      HvShSig g; hv_sh_sig(img, 480, 270, &g);
      EXPECT(g.x0 == 20 && g.x1 == 99 && g.y0 == 10 && g.y1 == 49 && g.nb == 3200, "bounding box and count of the non-black part (%u..%u, %u..%u, %u)", g.x0, g.x1, g.y0, g.y1, g.nb); }
    /* a failed write is not a saved picture */
    hv_sh_init(&s, dir, 1000, 60, 1ull << 30);
    EXPECT(hv_sh_decide(&s, 0, 7) == 1, "picture due"); hv_sh_failed(&s, 0);
    EXPECT(s.saved == 0 && s.failed == 1 && s.bytes == 0 && !s.have_hash, "a failed write counts no saved picture and remembers no hash");
    EXPECT(hv_sh_decide(&s, 500, 7) == 0 && hv_sh_decide(&s, 2100, 7) == 1, "retried only after a pause");
    for (int i = 0; i < 4; i++) hv_sh_failed(&s, 2100);
    EXPECT(s.gave_up && hv_sh_decide(&s, 99999, 8) == 0 && hv_sh_want_final(&s, 9) == 0, "five failures in a row: saving is given up");
    /* downscale: a 4x2 BGRA picture, left half blue-ish, right half black -> 2x1 */
    uint8_t px[4 * 2 * 4]; memset(px, 0, sizeof px);
    for (int y = 0; y < 2; y++) for (int x = 0; x < 2; x++) { uint8_t *q = px + (y * 4 + x) * 4; q[0] = 200; q[1] = 100; q[2] = 50; q[3] = 255; }
    uint8_t rgb[2 * 3]; unsigned long nb = hv_sh_downscale(px, 4, 2, rgb, 2, 1);
    EXPECT(nb == 1 && rgb[0] == 50 && rgb[1] == 100 && rgb[2] == 200 && rgb[3] == 0, "downscale maps BGRA to RGB and counts non-black (%lu: %d %d %d / %d)", nb, rgb[0], rgb[1], rgb[2], rgb[3]);
    /* aspect ratio kept: a tall all-white 100x200 picture into 40x20 is a 10x20 white strip centred, black bars left and right */
    static uint8_t tall[100 * 200 * 4]; memset(tall, 255, sizeof tall);
    uint8_t lb[40 * 20 * 3]; unsigned long nbl = hv_sh_downscale(tall, 100, 200, lb, 40, 20);
    EXPECT(hv_sh_content_px(100, 200, 40, 20) == 10 * 20 && nbl * 1000000 / hv_sh_content_px(100, 200, 40, 20) == 1000000 && nbl * 1000000 / (40 * 20) == 250000 && nbl == 10 * 20 && lb[(10 * 40 + 0) * 3] == 0 && lb[(10 * 40 + 20) * 3] == 255 && lb[(10 * 40 + 39) * 3] == 0, "letterbox keeps the aspect (nonblack %lu of 800)", nbl);
    /* PNG: a 480x270 gradient */
    static uint8_t big[HV_SH_W * HV_SH_H * 3];
    for (int y = 0; y < HV_SH_H; y++) for (int x = 0; x < HV_SH_W; x++) { uint8_t *q = big + ((size_t)y * HV_SH_W + x) * 3; q[0] = (uint8_t)x; q[1] = (uint8_t)y; q[2] = (uint8_t)(x ^ y); }
    uint64_t fb = 0; snprintf(p, sizeof p, "%s/sh_test.png", dir);
    EXPECT(hv_sh_write_png(p, big, HV_SH_W, HV_SH_H, &fb) == 0 && fb > (uint64_t)HV_SH_W * HV_SH_H * 3, "PNG written (%llu bytes)", (unsigned long long)fb);
    EXPECT(hv_sh_write_png("/nonexistent-dir/x.png", big, 4, 4, NULL) != 0, "an unwritable path fails cleanly");
    printf("%s test_screen_history\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
