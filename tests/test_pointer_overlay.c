/* host/pointer_overlay.h: pure drawing into a BGRA buffer. Says nothing about the guest; only where the HOST marker lands. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/pointer_overlay.h"

static int bad;
#define EXPECT(c, ...) do { int ok_ = !!(c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)
static uint32_t at(const uint8_t *b, int w, int x, int y) { const uint8_t *p = b + ((size_t)y * w + x) * 4; return (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }

int main(void) {
    enum { W = 200, H = 120 };
    uint8_t *b = calloc(1, W * H * 4), *ref = calloc(1, W * H * 4);
    HvOverlayPointer p = { .x = 100, .y = 60, .dw = 0, .dh = 0, .confirmed = 1 };
    EXPECT(hv_overlay_draw(b, W, H, W * 4, &p) == 1, "inside the picture: drawn");
    EXPECT(at(b, W, 100 + 8, 60) == 0x00ff00 && at(b, W, 100, 60 - 8) == 0x00ff00 && at(b, W, 100 - 8, 60) == 0x00ff00, "confirmed pointer: green crosshair arms right/up/left of the position");
    EXPECT(at(b, W, 100, 60) == 0, "the centre pixel is left open (gap) so the exact pixel is visible");
    p.confirmed = 0; memset(b, 0, W * H * 4);
    hv_overlay_draw(b, W, H, W * 4, &p);
    EXPECT(at(b, W, 108, 60) == 0xff8000, "host estimate only: orange (RGB ff8000)");
    { int lit = 0; for (int y = 64; y < 74; y++) for (int x = 100 + HV_OVERLAY_ARM + 4; x < 100 + HV_OVERLAY_ARM + 40 && x < W; x++) lit += at(b, W, x, y) == 0xff8000; EXPECT(lit > 20, "the HOST label is drawn beside the crosshair (%d lit pixels): the marker says it is a host overlay", lit); }
    /* scaling: pointer given in a 1920x1080 picture, buffer is 200x120 */
    memset(b, 0, W * H * 4); p = (HvOverlayPointer){ .x = 960, .y = 540, .dw = 1920, .dh = 1080, .confirmed = 1 };
    hv_overlay_draw(b, W, H, W * 4, &p);
    EXPECT(at(b, W, 100 + 8, 60) == 0x00ff00, "1920x1080 position 960,540 lands at 100,60 of a 200x120 picture");
    /* outside / bad arguments touch nothing */
    memset(b, 0, W * H * 4); memset(ref, 0, W * H * 4);
    p = (HvOverlayPointer){ .x = -1, .y = 5 }; EXPECT(hv_overlay_draw(b, W, H, W * 4, &p) == 0 && !memcmp(b, ref, W * H * 4), "negative x: nothing drawn");
    p = (HvOverlayPointer){ .x = W, .y = 5 }; EXPECT(hv_overlay_draw(b, W, H, W * 4, &p) == 0 && !memcmp(b, ref, W * H * 4), "x past the right edge: nothing drawn");
    EXPECT(hv_overlay_draw(NULL, W, H, W * 4, &p) == 0 && hv_overlay_draw(b, 0, H, 0, &p) == 0 && hv_overlay_draw(b, W, H, 4, &p) == 0, "NULL buffer, zero size, too-small stride: refused");
    /* corners: no write outside the buffer (ASan would catch it) and still drawn */
    int corners[4][2] = {{0, 0}, {W - 1, 0}, {0, H - 1}, {W - 1, H - 1}};
    for (int i = 0; i < 4; i++) { memset(b, 0, W * H * 4); p = (HvOverlayPointer){ .x = corners[i][0], .y = corners[i][1], .has_target = 1, .tx = corners[i][0], .ty = corners[i][1] }; EXPECT(hv_overlay_draw(b, W, H, W * 4, &p) == 1, "corner %d,%d: drawn, clipped, no overflow", corners[i][0], corners[i][1]); }
    /* target marker */
    memset(b, 0, W * H * 4); p = (HvOverlayPointer){ .x = 50, .y = 50, .has_target = 1, .tx = 150, .ty = 90, .confirmed = 1 };
    hv_overlay_draw(b, W, H, W * 4, &p);
    EXPECT(at(b, W, 150 + 4, 90) == 0xffffff && at(b, W, 150, 90 - 4) == 0xffffff, "target: white hollow square around 150,90");
    /* a stride larger than the row (padded rows) */
    { uint8_t *c = calloc(1, (W + 16) * 4 * H); p = (HvOverlayPointer){ .x = 20, .y = 20 }; EXPECT(hv_overlay_draw(c, W, H, (W + 16) * 4, &p) == 1 && c[(20 * (W + 16) + 28) * 4 + 1] == 0x80, "padded stride honoured"); free(c); }
    free(b); free(ref);
    printf("test_pointer_overlay: %s\n", bad ? "FAILED" : "all passed");
    return bad != 0;
}
