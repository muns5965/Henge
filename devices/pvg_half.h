/* Half-float display surface ('RGhA', RGBA16Float, 8 bytes per pixel) to display bytes. Platform independent: no Metal, no Apple API.
   Shared by devices/pvg_metal.m (Apple) and devices/pvg_lite.c (the Android and plain-C display path), so the one colour policy of the original
   Henge applies to both.

   Policy (unchanged from the original, see the comment on hv_half_mode_get): WindowServer writes DISPLAY-ENCODED values (extended sRGB) into the
   surface, so mode 0 passes them through: clamp to [0, 1], times 255, rounded. A negative value, zero and NaN are 0; one or more (and +infinity)
   is 255. Mode 1 (HV_PVG_HALF=linear) treats the values as LINEAR light and applies the sRGB encode. No other gamma, no guessing of channel order:
   the surface is R, G, B, A in memory (16 bits each, little endian) and the output is B, G, R, 255. */
#ifndef HV_PVG_HALF_H
#define HV_PVG_HALF_H

#include <math.h> /* powf: only used where HV_HALF_HAVE_LINEAR is defined (below) */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HV_FOURCC_BGRA 0x42475241u /* 'BGRA' */
#define HV_FOURCC_RGHA 0x52476841u /* 'RGhA' */

/* How the half-float display surface is shown. WindowServer writes DISPLAY-ENCODED values there (extended sRGB: the guest's gray 128 is
   0.502, measured with the colour probe), so mode 0 passes them through. Mode 1 treats them as LINEAR light and applies the sRGB encode,
   which is what this code did before (and was only right for a linear display profile such as ACES CG Linear: with every other profile
   it encodes twice and the screen looks pale). HV_PVG_HALF=linear selects mode 1 at start; with the colour probe on, a file named
   mode-linear or mode-encoded in its folder switches it while running. */
static _Atomic int hv_half_mode = -1;
static inline int hv_half_mode_get(void) {
    int m = atomic_load(&hv_half_mode);
    if (m < 0) {
        const char *e = getenv("HV_PVG_HALF");
        m = e && !strcmp(e, "linear") ? 1 : 0;
        atomic_store(&hv_half_mode, m);
    }
    return m;
}
/* Mode 1 needs powf (libm). Apple always has it; the plain-C (Android) link lines of this project do not all link libm, and the runner removes HV_* variables so mode 1 cannot be
   selected there. So outside Apple, mode 1 is only built when the build says it links libm (-DHV_HALF_LIBM); otherwise it shows the values as mode 0 does. */
#if defined(__APPLE__) || defined(HV_HALF_LIBM)
#define HV_HALF_HAVE_LINEAR 1
#endif
static inline float hv_half_shown(float v, int mode) { /* what the screen shows for a half-float component */
    v = v < 0 ? 0 : v > 1 ? 1 : v;
#ifdef HV_HALF_HAVE_LINEAR
    return mode == 1 ? (v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1.0f / 2.4f) - 0.055f) : v;
#else
    (void)mode;
    return v;
#endif
}

/* IEEE 754 binary16 to float, exactly (every half value is representable), without a compiler half type (not every host has one). */
static inline float hv_half_to_float(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000u) << 16, e = (h >> 10) & 0x1f, m = h & 0x3ffu, bits;
    if (e == 0) {
        if (m == 0) bits = sign;
        else { /* subnormal: normalise */
            e = 1;
            while (!(m & 0x400u)) m <<= 1, e--;
            m &= 0x3ffu;
            bits = sign | ((e + 112u) << 23) | (m << 13);
        }
    } else if (e == 31) bits = sign | 0x7f800000u | (m << 13); /* infinity or NaN */
    else bits = sign | ((e + 112u) << 23) | (m << 13);
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

/* Every possible half-float value to a display byte, as the screen would show it in the current mode. Built once per mode. */
static inline const uint8_t *hv_half_to_byte_table(void) {
    static _Atomic(uint8_t *) tables[2];
    int mode = hv_half_mode_get();
    uint8_t *t = atomic_load(&tables[mode]);
    if (t) return t;
    t = malloc(65536);
    if (!t) return NULL;
    for (uint32_t i = 0; i < 65536; i++) {
        float v = hv_half_to_float((uint16_t)i);
        t[i] = !(v > 0) ? 0 : v >= 1 ? 255 : (uint8_t)(hv_half_shown(v, mode) * 255.0f + 0.5f);
    }
    uint8_t *none = NULL;
    if (!atomic_compare_exchange_strong(&tables[mode], &none, t)) { free(t); t = none; } /* another thread was first: use its table */
    return t;
}

/* One row of `w` RGhA pixels (w * 4 uint16: R, G, B, A) to `w` BGRA pixels (B, G, R, 255), exactly as the original's software path does. */
static inline void hv_half_row_to_bgra(const uint16_t *in, uint8_t *out, uint64_t w, const uint8_t *lut) {
    for (uint64_t x = 0; x < w; x++, in += 4, out += 4) out[0] = lut[in[2]], out[1] = lut[in[1]], out[2] = lut[in[0]], out[3] = 255;
}

/* ---- raw RGhA margin probe (diagnostic, default OFF: HV_MARGIN_PROBE=1) ----
 * The frames that reach the bitmap are already converted by hv_half_row_to_bgra, which forces A = 255, so a transparent margin pixel (R > 0, A == 0) cannot be told
 * from an opaque red one afterwards. This looks at the raw half-float frame BEFORE the conversion. Counts use the half BITS, never a float: R > 0 = sign clear, magnitude
 * non-zero, <= 0x7c00 (so +Inf counts, NaN does not); A == 0 = +0 or -0. Rect (x, y, w, h) in surface coordinates, 0 w/h = to the surface edge. */
typedef struct { uint32_t w, h, rx, ry, rw, rh, a0, r_gt0_a0, r_only_a0, r_sat, r_gt1, r_dom, a_tiny, nan_c[4], inf_c[4], minx, miny, maxx, maxy; struct { uint32_t x, y; uint16_t v[4]; } px[8]; } HvMarginProbe;
static inline int hv_margin_rpos(uint16_t r) { return !(r & 0x8000u) && (r & 0x7fffu) != 0 && (r & 0x7fffu) <= 0x7c00u; }
static inline int hv_margin_zero(uint16_t v) { return (v & 0x7fffu) == 0; }
static inline int hv_margin_probe(uint32_t w, uint32_t h, const void *rgha, uint64_t row_bytes, uint64_t buf_bytes, const uint32_t rect[4], HvMarginProbe *o) {
    memset(o, 0, sizeof *o);
    o->minx = o->miny = UINT32_MAX;
    if (!rgha || !w || !h || row_bytes < (uint64_t)w * 8u) return 0;
    {   /* the whole image must lie inside the caller's buffer; division form, no multiplication that can wrap */
        const uint64_t row = (uint64_t)w * 8u;
        if (buf_bytes < row) return 0;
        if (h > 1u && row_bytes > (buf_bytes - row) / (uint64_t)(h - 1u)) return 0;
    }
    uint32_t x0 = rect ? rect[0] : 0, y0 = rect ? rect[1] : 0, rw = rect && rect[2] ? rect[2] : w, rh = rect && rect[3] ? rect[3] : h;
    if (x0 >= w || y0 >= h) return 0;
    if (rw > w - x0) rw = w - x0;
    if (rh > h - y0) rh = h - y0;
    o->w = w, o->h = h, o->rx = x0, o->ry = y0, o->rw = rw, o->rh = rh;
    const uint8_t *b = (const uint8_t *)rgha;
    for (uint32_t y = y0; y < y0 + rh; y++) for (uint32_t x = x0; x < x0 + rw; x++) {
        uint16_t t[4];
        memcpy(t, b + (uint64_t)y * row_bytes + (uint64_t)x * 8u, 8);
        const int a0 = hv_margin_zero(t[3]);
        if (a0) o->a0++;
        for (int c = 0; c < 4; c++) { if ((t[c] & 0x7fffu) > 0x7c00u) o->nan_c[c]++; else if ((t[c] & 0x7fffu) == 0x7c00u) o->inf_c[c]++; }
        {   /* alpha-independent statistics: same rules as lagfx_a64_cap_margin_probe (tests/test_margin_probe.c re-runs the lagfx cases; the magnitude signature below is Henge-only) */
            const float fr = hv_half_to_float(t[0]), fg = hv_half_to_float(t[1]), fb = hv_half_to_float(t[2]), fa = hv_half_to_float(t[3]);
            if (fr >= 1.0f) o->r_sat++;
            if (fr > 1.0f) o->r_gt1++;
            if (fr > 0.0f && fr > fg && fr > fb) o->r_dom++;
            if (!hv_margin_zero(t[3]) && fa == fa && (fa < 0 ? -fa : fa) < (0.5f / 255.0f)) o->a_tiny++;
        }
        if (a0 && hv_margin_rpos(t[0])) {
            o->r_gt0_a0++;
            if (hv_margin_zero(t[1]) && hv_margin_zero(t[2])) o->r_only_a0++;
            if (x < o->minx) o->minx = x;
            if (y < o->miny) o->miny = y;
            if (x > o->maxx) o->maxx = x;
            if (y > o->maxy) o->maxy = y;
        }
    }
    const uint32_t sx[8] = { x0, x0 + rw - 1, x0, x0 + rw - 1, x0 + rw / 2, x0 + rw / 2, x0, x0 + rw - 1 };
    const uint32_t sy[8] = { y0, y0, y0 + rh - 1, y0 + rh - 1, y0, y0 + rh - 1, y0 + rh / 2, y0 + rh / 2 };
    for (int i = 0; i < 8; i++) { o->px[i].x = sx[i], o->px[i].y = sy[i]; memcpy(o->px[i].v, b + (uint64_t)sy[i] * row_bytes + (uint64_t)sx[i] * 8u, 8); }
    return 1;
}
/* Log-filter signature: for every statistic that matters (not only r_gt0_a0) the order of magnitude (0 = none, else 1 + floor(log2)), so a frame whose red or NaN count appears, vanishes or
 * jumps by a factor of two is logged even when r_gt0_a0 did not change. Henge-only: lagfx has the statistics but no signature function. */
static inline uint64_t hv_margin_mag(uint32_t v) { uint64_t b = 0; while (v) { b++; v >>= 1; } return b; }
static inline uint64_t hv_margin_sig(const HvMarginProbe *m) {
    uint32_t nan = m->nan_c[0] + m->nan_c[1] + m->nan_c[2] + m->nan_c[3], inf = m->inf_c[0] + m->inf_c[1] + m->inf_c[2] + m->inf_c[3];
    const uint32_t v[8] = { m->r_gt0_a0, m->r_only_a0, m->r_sat, m->r_gt1, m->r_dom, m->a_tiny, nan, inf };
    uint64_t sig = 0;
    for (int i = 0; i < 8; i++) sig = sig << 6 | hv_margin_mag(v[i]);   /* 8 x 6 bits (max 33 fits) */
    return sig;
}
/* "g7-margin-probe: ... (same field names as the lagfx-side line). `path` = capture | live. Floats via hv_half_to_float, for reading only. */
static inline int hv_margin_line(const HvMarginProbe *m, const char *path, uint64_t frame, uint64_t swap, uint64_t mapping, uint64_t page_hash, char *buf, size_t n) {
    int o = snprintf(buf, n, "g7-margin-probe: path=%s frame=%llu swap=%llu mapping=%llu page_hash=%016llx surface=%ux%u rect=%u,%u,%u,%u a0=%u r_gt0_a0=%u r_only_a0=%u r_sat=%u r_gt1=%u r_dom=%u a_tiny=%u nan=%u/%u/%u/%u inf=%u/%u/%u/%u bbox=%u,%u-%u,%u",
                     path, (unsigned long long)frame, (unsigned long long)swap, (unsigned long long)mapping, (unsigned long long)page_hash, m->w, m->h, m->rx, m->ry, m->rw, m->rh,
                     m->a0, m->r_gt0_a0, m->r_only_a0, m->r_sat, m->r_gt1, m->r_dom, m->a_tiny,
                     m->nan_c[0], m->nan_c[1], m->nan_c[2], m->nan_c[3], m->inf_c[0], m->inf_c[1], m->inf_c[2], m->inf_c[3], m->r_gt0_a0 ? m->minx : 0u, m->r_gt0_a0 ? m->miny : 0u, m->r_gt0_a0 ? m->maxx : 0u, m->r_gt0_a0 ? m->maxy : 0u);
    for (int i = 0; i < 8 && o > 0 && (size_t)o < n; i++)
        o += snprintf(buf + o, n - (size_t)o, " px%d=(%u,%u):%04x,%04x,%04x,%04x", i, m->px[i].x, m->px[i].y, m->px[i].v[0], m->px[i].v[1], m->px[i].v[2], m->px[i].v[3]);
    return o;
}

#endif
