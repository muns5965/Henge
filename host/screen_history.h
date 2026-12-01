/* Diagnostic screen history (--screen-history-dir): small pictures of what the machine showed, saved WHEN THE PICTURE CHANGED and at most once per interval, so a person (or a script) can see afterwards
   WHICH screen appeared WHEN (Apple logo, progress bar, Choose Startup Disk, Macintosh HD) without capturing the phone. It only reads the picture the runner already publishes into the shared frame file;
   it never touches the guest. Nothing here recognises screen contents: the files are the evidence, the first-picture / first-non-black times are plain pixel statistics.
   Header-only and free of runner state so tests/test_screen_history.c can drive it. Uses stored (uncompressed) deflate blocks: no zlib dependency; one 480x270 picture is about 390 KB, so the count and byte caps matter. */
#ifndef HV_SCREEN_HISTORY_H
#define HV_SCREEN_HISTORY_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/stat.h>

#define HV_SH_W 480
#define HV_SH_H 270
#define HV_SH_DEFAULT_INTERVAL_MS 1000
#define HV_SH_DEFAULT_MAX_FILES 60
#define HV_SH_DEFAULT_MAX_BYTES (32ull * 1024 * 1024)

typedef struct {
    char dir[900];
    unsigned interval_ms, max_files, saved;
    uint64_t max_bytes, bytes, last_hash, last_save_ms;
    int have_hash, have_save, full;
    unsigned failed, fail_streak; uint64_t last_fail_ms; int gave_up, final_saved;
} HvScreenHist;

static inline int hv_sh_init(HvScreenHist *s, const char *dir, unsigned interval_ms, unsigned max_files, uint64_t max_bytes) {
    memset(s, 0, sizeof *s);
    if (!dir || !dir[0] || strlen(dir) >= sizeof s->dir) return -1;
    memcpy(s->dir, dir, strlen(dir) + 1);
    s->interval_ms = interval_ms < 250 ? 250 : interval_ms > 600000 ? 600000 : interval_ms;
    s->max_files = max_files < 1 ? 1 : max_files > 500 ? 500 : max_files;
    s->max_bytes = max_bytes ? max_bytes : HV_SH_DEFAULT_MAX_BYTES;
    return 0;
}

/* The history folder (one level; 0700): 0 ok / already there, -1 error. Lives here, not in the runner source, which by its safety check has no file-creating call of its own. */
static inline int hv_sh_mkdir(const HvScreenHist *s) { return mkdir(s->dir, 0700) == 0 || errno == EEXIST ? 0 : -1; }

/* The interval grows as pictures are saved (base << (saved / 12), at most 32 s), so a fixed number of files covers a long run instead of being used up by the first minute: with 60 files and a 1 s base the
   history reaches about 370 s, with the early boot (when the screen changes fastest) in finest detail. The picture of the moment is what is saved, so a change between two saves can be missed: the files
   are a sample, not a recording. */
static inline unsigned hv_sh_interval(const HvScreenHist *s) {
    unsigned sh = s->saved / 12; if (sh > 5) sh = 5;
    unsigned long v = (unsigned long)s->interval_ms << sh; return v > 32000ul && s->interval_ms <= 32000 ? 32000u : (unsigned)v;
}
/* 1 = save this picture now: it differs from the last SAVED one, the (grown) interval since the last save has passed, the caps are not reached and saving has not been given up after repeated write failures.
   A changed picture inside the interval is not lost: the hash is only remembered when it is saved, so the next look after the interval saves it. */
static inline int hv_sh_decide(HvScreenHist *s, uint64_t now_ms, uint64_t hash) {
    if (s->full || s->gave_up) return 0;
    if (s->saved >= s->max_files || s->bytes >= s->max_bytes) { s->full = 1; return 0; }
    if (s->fail_streak && now_ms - s->last_fail_ms < 2000) return 0;   /* after a failed write wait before trying again */
    if (s->have_hash && hash == s->last_hash) return 0;
    if (s->have_save && now_ms - s->last_save_ms < hv_sh_interval(s)) return 0;
    return 1;
}
static inline void hv_sh_saved(HvScreenHist *s, uint64_t now_ms, uint64_t hash, uint64_t file_bytes) {
    s->saved++; s->bytes += file_bytes; s->last_hash = hash; s->have_hash = 1; s->last_save_ms = now_ms; s->have_save = 1; s->fail_streak = 0;
}
/* A write that failed is NOT a saved picture: nothing is counted as saved and the picture is tried again later; after 5 failures in a row saving is given up (the log says so). */
static inline void hv_sh_failed(HvScreenHist *s, uint64_t now_ms) { s->failed++; s->fail_streak++; s->last_fail_ms = now_ms; if (s->fail_streak >= 5) s->gave_up = 1; }
/* The last picture of the run is kept whatever the caps say (one extra file, once), unless it is the one already saved last or saving was given up. */
static inline int hv_sh_want_final(HvScreenHist *s, uint64_t hash) {
    if (s->final_saved || s->gave_up) return 0;
    if (s->have_hash && hash == s->last_hash) return 0;
    s->final_saved = 1; return 1;
}

/* BGRA (tightly packed w*h*4) -> RGB ow*oh by box sampling at the cell centre (cheap, no filtering). Returns the number of non-black pixels (any channel > 24) for the statistics. */
/* Pixels of the drawn picture inside the ow x oh canvas (the canvas minus the black bars); never 0. */
static inline unsigned long hv_sh_content_px(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh) {
    if (!w || !h) return 1;
    uint32_t dw, dh;
    if ((uint64_t)w * oh > (uint64_t)h * ow) { dw = ow; dh = (uint32_t)((uint64_t)h * ow / w); } else { dh = oh; dw = (uint32_t)((uint64_t)w * oh / h); }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    return (unsigned long)dw * dh;
}
/* Fits the picture into ow x oh KEEPING its aspect ratio (black bars around it); the count is of non-black pixels inside the drawn picture only. */
static inline unsigned long hv_sh_downscale(const uint8_t *bgra, uint32_t w, uint32_t h, uint8_t *rgb, uint32_t ow, uint32_t oh) {
    unsigned long nb = 0;
    memset(rgb, 0, (size_t)ow * oh * 3);
    if (!w || !h) return 0;
    uint32_t dw, dh;
    if ((uint64_t)w * oh > (uint64_t)h * ow) { dw = ow; dh = (uint32_t)((uint64_t)h * ow / w); } else { dh = oh; dw = (uint32_t)((uint64_t)w * oh / h); }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    uint32_t ox = (ow - dw) / 2, oy = (oh - dh) / 2;
    for (uint32_t y = 0; y < dh; y++) for (uint32_t x = 0; x < dw; x++) {
        uint64_t sx = (uint64_t)x * w / dw + w / (2 * dw), sy = (uint64_t)y * h / dh + h / (2 * dh);
        if (sx >= w) sx = w - 1;
        if (sy >= h) sy = h - 1;
        const uint8_t *p = bgra + (sy * w + sx) * 4; uint8_t *o = rgb + ((size_t)(y + oy) * ow + (x + ox)) * 3;
        o[0] = p[2]; o[1] = p[1]; o[2] = p[0];
        if (o[0] > 24 || o[1] > 24 || o[2] > 24) nb++;
    }
    return nb;
}

static inline uint32_t hv_sh_crc(uint32_t c, const uint8_t *d, size_t n) {
    static uint32_t t[256]; static int init;
    if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1; t[i] = v; } init = 1; }
    c = ~c; for (size_t i = 0; i < n; i++) c = t[(c ^ d[i]) & 0xff] ^ (c >> 8); return ~c;
}
static inline void hv_sh_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static inline int hv_sh_chunk(FILE *f, const char *type, const uint8_t *d, size_t n, uint64_t *bytes) {
    uint8_t h[8], c[4]; hv_sh_be32(h, (uint32_t)n); memcpy(h + 4, type, 4);
    uint32_t crc = hv_sh_crc(0, (const uint8_t *)type, 4); if (n) crc = hv_sh_crc(crc, d, n);   /* CRC of type+data (hv_sh_crc inverts on entry and exit, so feeding its result back continues the same CRC, as in zlib) */
    hv_sh_be32(c, crc);
    if (fwrite(h, 1, 8, f) != 8 || (n && fwrite(d, 1, n, f) != n) || fwrite(c, 1, 4, f) != 4) return -1;
    *bytes += 12 + n; return 0;
}
/* Writes an 8-bit RGB PNG with stored deflate blocks. 0 ok (file_bytes set), -1 error (the partial file is removed). */
static inline int hv_sh_write_png(const char *path, const uint8_t *rgb, uint32_t w, uint32_t h, uint64_t *file_bytes) {
    FILE *f = fopen(path, "wb"); if (!f) return -1;
    uint64_t total = 8; static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    int bad = fwrite(sig, 1, 8, f) != 8;
    uint8_t ih[13]; hv_sh_be32(ih, w); hv_sh_be32(ih + 4, h); ih[8] = 8; ih[9] = 2; ih[10] = ih[11] = ih[12] = 0;
    if (!bad) bad = hv_sh_chunk(f, "IHDR", ih, 13, &total);
    size_t raw = (size_t)h * (1 + (size_t)w * 3);
    uint8_t *z = malloc(2 + raw + (raw / 65535 + 1) * 5 + 4); if (!z) { fclose(f); remove(path); return -1; }
    size_t zn = 0; z[zn++] = 0x78; z[zn++] = 0x01;
    uint32_t a = 1, b = 0; size_t pos = 0;
    /* stream: the raw bytes are filter-byte + row; produce them row by row into stored blocks of up to 65535 bytes */
    uint8_t *rawbuf = malloc(raw); if (!rawbuf) { free(z); fclose(f); remove(path); return -1; }
    for (uint32_t y = 0; y < h; y++) { rawbuf[(size_t)y * (1 + (size_t)w * 3)] = 0; memcpy(rawbuf + (size_t)y * (1 + (size_t)w * 3) + 1, rgb + (size_t)y * w * 3, (size_t)w * 3); }
    for (size_t i = 0; i < raw; i++) { a = (a + rawbuf[i]) % 65521u; b = (b + a) % 65521u; }
    while (pos < raw) {
        size_t n = raw - pos > 65535 ? 65535 : raw - pos; int last = pos + n == raw;
        z[zn++] = (uint8_t)last; z[zn++] = (uint8_t)(n & 0xff); z[zn++] = (uint8_t)(n >> 8); z[zn++] = (uint8_t)(~n & 0xff); z[zn++] = (uint8_t)((~n >> 8) & 0xff);
        memcpy(z + zn, rawbuf + pos, n); zn += n; pos += n;
    }
    hv_sh_be32(z + zn, (b << 16) | a); zn += 4;
    if (!bad) bad = hv_sh_chunk(f, "IDAT", z, zn, &total);
    if (!bad) bad = hv_sh_chunk(f, "IEND", NULL, 0, &total);
    free(rawbuf); free(z);
    if (fclose(f) != 0) bad = 1;
    if (bad) { remove(path); return -1; }
    if (file_bytes) *file_bytes = total;
    return 0;
}
#endif
