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
    /* the interval grows so that 60 files reach far past the first minute */
    hv_sh_init(&s, dir, 1000, 60, 1ull << 30); { uint64_t t = 0; unsigned n = 0; uint64_t h = 1;
        while (n < 60) { if (hv_sh_decide(&s, t, h)) { hv_sh_saved(&s, t, h, 1000); n++; h++; } t += 250; }
        EXPECT(t > 300000 && t < 450000, "60 files with a 1 s base cover the whole 300 s test (reached %llu ms)", (unsigned long long)t); }
    EXPECT(hv_sh_interval(&s) == 32000, "the interval stops growing at 32 s");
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
