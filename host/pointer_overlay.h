#ifndef HENGEVM_POINTER_OVERLAY_H
#define HENGEVM_POINTER_OVERLAY_H
/* HOST-DRAWN pointer marker for the picture the app shows (default OFF, runner option --pointer-overlay).

   WHAT IT IS: a crosshair painted by the HOST into its own copy of the picture (the file the app previews), at the position the HOST believes it has put the guest's pointer:
   the injector's tracked pointer (host/input_inject.h -> host/touch_input.h), which is either the guest's own pointer feedback or dead reckoning of the moves the host sent.
   WHAT IT IS NOT: proof that the guest moved or drew its own cursor. If the guest ignores the virtual mouse, this marker still moves. It only shows where injected input is aimed.
   It labels itself: the letters "HOST" sit next to the crosshair, and the colour says where the position came from (green = guest pointer feedback, orange = host estimate only,
   i.e. dead reckoning or feedback judged frozen). An optional hollow square marks the current target.
   Pure: draws into a caller-supplied BGRA buffer, no I/O, no globals. Header-only (static) so no build list has to change. */
#include <stdint.h>

typedef struct {
    int x, y;              /* the host's pointer, in guest pixels of a dw x dh picture */
    int dw, dh;            /* the picture size x, y are in (0 = the buffer's own size) */
    int confirmed;         /* 1 = position came from the guest's pointer feedback (green); 0 = host estimate only (orange) */
    int has_target, tx, ty;/* target in the same pixels (drawn as a white hollow square) */
} HvOverlayPointer;

#define HV_OVERLAY_ARM 14   /* crosshair arm length in picture pixels (drawn size; the marker is never scaled) */

static inline void hv_ov_px(uint8_t *b, int w, int h, int stride, int x, int y, uint32_t rgb) {
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    uint8_t *p = b + (size_t)y * (size_t)stride + (size_t)x * 4;
    p[0] = (uint8_t)rgb; p[1] = (uint8_t)(rgb >> 8); p[2] = (uint8_t)(rgb >> 16); p[3] = 0xff;
}

/* One mark pixel; pass 0 paints its black outline, pass 1 the colour (two passes over the whole marker so a neighbour's outline never covers a colour pixel). */
static inline void hv_ov_dot(uint8_t *b, int w, int h, int stride, int x, int y, uint32_t c, int pass) {
    if (pass == 0) { for (int oy = -1; oy <= 1; oy++) for (int ox = -1; ox <= 1; ox++) if (ox || oy) hv_ov_px(b, w, h, stride, x + ox, y + oy, 0x000000); }
    else hv_ov_px(b, w, h, stride, x, y, c);
}

/* 3x5 glyphs of H O S T, one row per byte, bit 2 = left column. */
static const uint8_t hv_ov_glyph[4][5] = { {5, 5, 7, 5, 5}, {7, 5, 5, 5, 7}, {7, 4, 7, 1, 7}, {7, 2, 2, 2, 2} };

static inline void hv_ov_label(uint8_t *b, int w, int h, int stride, int x0, int y0, uint32_t c, int pass) {
    for (int g = 0; g < 4; g++) for (int r = 0; r < 5; r++) for (int col = 0; col < 3; col++) {
        if (!(hv_ov_glyph[g][r] & (4 >> col))) continue;
        int px = x0 + g * 8 + col * 2, py = y0 + r * 2;   /* 2x scale: each lit cell is a 2x2 block */
        for (int dy = 0; dy < 2; dy++) for (int dx = 0; dx < 2; dx++) hv_ov_dot(b, w, h, stride, px + dx, py + dy, c, pass);
    }
}

/* Draws the marker; returns 1 when anything was drawn (the position was inside the picture after scaling), 0 otherwise (nothing touched). */
static inline int hv_overlay_draw(uint8_t *bgra, int w, int h, int stride, const HvOverlayPointer *p) {
    if (!bgra || !p || w <= 0 || h <= 0 || stride < w * 4) return 0;
    int dw = p->dw > 0 ? p->dw : w, dh = p->dh > 0 ? p->dh : h;
    long x = (long)p->x * w / dw, y = (long)p->y * h / dh;
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    uint32_t bgr = p->confirmed ? 0x00ff00 : 0xff8000;   /* 0xRRGGBB: green / orange (hv_ov_px stores the low byte as blue) */
    if (p->has_target) {
        long tx = (long)p->tx * w / dw, ty = (long)p->ty * h / dh;
        for (int i = -4; i <= 4; i++) {
            hv_ov_px(bgra, w, h, stride, (int)tx + i, (int)ty - 4, 0xffffff); hv_ov_px(bgra, w, h, stride, (int)tx + i, (int)ty + 4, 0xffffff);
            hv_ov_px(bgra, w, h, stride, (int)tx - 4, (int)ty + i, 0xffffff); hv_ov_px(bgra, w, h, stride, (int)tx + 4, (int)ty + i, 0xffffff);
        }
    }
    int lx = (int)x + HV_OVERLAY_ARM + 4 < w - 34 ? (int)x + HV_OVERLAY_ARM + 4 : (int)x - HV_OVERLAY_ARM - 36, ly = (int)y + 4 < h - 12 ? (int)y + 4 : (int)y - 16;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = -HV_OVERLAY_ARM; i <= HV_OVERLAY_ARM; i++) {
            if (i > -3 && i < 3) continue;   /* a gap in the middle keeps the exact pixel visible */
            hv_ov_dot(bgra, w, h, stride, (int)x + i, (int)y, bgr, pass);
            hv_ov_dot(bgra, w, h, stride, (int)x, (int)y + i, bgr, pass);
        }
        hv_ov_label(bgra, w, h, stride, lx, ly, bgr, pass);
    }
    return 1;
}
#endif
