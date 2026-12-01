/* Staged frame capture (--frame-capture-dir, default OFF). Question it answers: for ONE moment, which stage first shows the broken picture?
     A  GPU image after the Vulkan render         (libapplegfx-vulkan; NOT produced by Henge: recorded as "not collected" until that library writes it)
     B  guest memory after the write-back          (libapplegfx-vulkan; same)
     C  the PVG surface as Henge reads it (raw 'RGhA' RGBA16Float bytes) and the same picture converted to BGRA8 (devices/pvg_lite.c hv_pvg_lite_capture)
     D  the Android shared-memory frame the app turns into its Bitmap (what the runner publishes; a hash of it proves it is the same picture as C)
     F  the boot_args framebuffer (what XNU's boot_args points at) at the same moment
   Everything of one capture is one folder "set-NNN" with one meta.txt: run_id, set number (frame_id), swap_id, mapping_id, a hash of the page list (surface generation), times, size, fourcc,
   pixel format, guest row pitch, page-map summary, the trigger, and the SHA-256 of every file. Stages are linked by swap_id + mapping_id + page_hash; D is linked to C by equal pixels (same_frame=yes/no),
   never by assumption.
   Limits: at most HV_FC_MAX_SETS sets and HV_FC_MAX_BYTES bytes in total; automatic triggers may use only HV_FC_AUTO_SETS of the sets so a manual capture is always possible. Nothing here touches
   the guest or the GPU; the cost is one extra read of the surface per capture (rare), and the write happens on the calling thread only after the pixels were copied.
   Header-only and free of runner state so tests/test_frame_capture.c can drive it; the runner (no file-creating call of its own, by its safety check) only calls these functions. */
#ifndef HV_FRAME_CAPTURE_H
#define HV_FRAME_CAPTURE_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#define HV_FC_MAX_SETS 8u
#define HV_FC_AUTO_SETS 6u
#define HV_FC_MAX_BYTES (400ull * 1024 * 1024)
#define HV_FC_MIN_AUTO_GAP_MS 3000u
#define HV_FC_GRID_W 32
#define HV_FC_GRID_H 18

/* ---------------------------------------------------------------- SHA-256 (FIPS 180-4) ---------------------------------------------------------------- */
typedef struct { uint32_t h[8]; uint64_t n; uint8_t buf[64]; size_t fill; } HvSha256;
static inline uint32_t hv_fc_ror(uint32_t x, int k) { return (x >> k) | (x << (32 - k)); }
static inline void hv_fc_sha_block(HvSha256 *s, const uint8_t *p) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = hv_fc_ror(w[i - 15], 7) ^ hv_fc_ror(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = hv_fc_ror(w[i - 2], 17) ^ hv_fc_ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (hv_fc_ror(e, 6) ^ hv_fc_ror(e, 11) ^ hv_fc_ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (hv_fc_ror(a, 2) ^ hv_fc_ror(a, 13) ^ hv_fc_ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static inline void hv_fc_sha_init(HvSha256 *s) {
    static const uint32_t i0[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(s->h, i0, sizeof i0); s->n = 0; s->fill = 0;
}
static inline void hv_fc_sha_update(HvSha256 *s, const void *data, size_t len) {
    const uint8_t *p = data; s->n += len;
    if (s->fill) { size_t c = 64 - s->fill; if (c > len) c = len; memcpy(s->buf + s->fill, p, c); s->fill += c; p += c; len -= c; if (s->fill == 64) { hv_fc_sha_block(s, s->buf); s->fill = 0; } }
    while (len >= 64) { hv_fc_sha_block(s, p); p += 64; len -= 64; }
    if (len) { memcpy(s->buf, p, len); s->fill = len; }
}
static inline void hv_fc_sha_hex(HvSha256 *s, char out[65]) {
    uint64_t bits = s->n * 8; uint8_t pad[72] = { 0x80 }; size_t padn = (s->fill < 56 ? 56 : 120) - s->fill;
    for (int i = 0; i < 8; i++) pad[padn + i] = (uint8_t)(bits >> (56 - 8 * i));
    hv_fc_sha_update(s, pad, padn + 8);
    for (int i = 0; i < 8; i++) snprintf(out + 8 * i, 9, "%08x", s->h[i]);
}
static inline void hv_fc_sha256_hex(const void *data, size_t len, char out[65]) { HvSha256 s; hv_fc_sha_init(&s); hv_fc_sha_update(&s, data, len); hv_fc_sha_hex(&s, out); }

/* ---------------------------------------------------------------- triggers + budget ---------------------------------------------------------------- */
typedef enum { HV_FC_NONE = 0, HV_FC_FIRST_PVG, HV_FC_TRANSITION, HV_FC_CHANGE, HV_FC_MANUAL } HvFcWhy;
static inline const char *hv_fc_why_name(HvFcWhy w) {
    return w == HV_FC_FIRST_PVG ? "first-pvg-output" : w == HV_FC_TRANSITION ? "path-or-resolution-transition" : w == HV_FC_CHANGE ? "large-content-change" : w == HV_FC_MANUAL ? "manual" : "none";
}
typedef struct {
    char dir[900], run_id[80];
    unsigned sets, failed; uint64_t bytes;
    int have_prev; uint32_t prev_w, prev_h; int prev_src; uint8_t prev_grid[HV_FC_GRID_W * HV_FC_GRID_H];
    uint64_t last_auto_ms; int have_auto, seen_pvg, full;
    int manual_pending;   /* set by the app's button (through the runner's stdin word), cleared when a capture is made */
    double cost_ms, cost_max_ms; unsigned cost_n;
} HvFc;

static inline int hv_fc_init(HvFc *f, const char *dir, const char *run_id) {
    memset(f, 0, sizeof *f);
    if (!dir || !dir[0] || strlen(dir) >= sizeof f->dir) return -1;
    memcpy(f->dir, dir, strlen(dir) + 1);
    snprintf(f->run_id, sizeof f->run_id, "%s", run_id && run_id[0] ? run_id : "unknown");
    return 0;
}
static inline int hv_fc_mkdir(const HvFc *f) { return mkdir(f->dir, 0700) == 0 || errno == EEXIST ? 0 : -1; }

/* A coarse luma signature of a BGRA picture: HV_FC_GRID_W x HV_FC_GRID_H cell means. */
static inline void hv_fc_grid(const uint8_t *bgra, uint32_t w, uint32_t h, uint8_t *g) {
    for (int cy = 0; cy < HV_FC_GRID_H; cy++) for (int cx = 0; cx < HV_FC_GRID_W; cx++) {
        uint32_t x0 = (uint32_t)((uint64_t)cx * w / HV_FC_GRID_W), x1 = (uint32_t)((uint64_t)(cx + 1) * w / HV_FC_GRID_W);
        uint32_t y0 = (uint32_t)((uint64_t)cy * h / HV_FC_GRID_H), y1 = (uint32_t)((uint64_t)(cy + 1) * h / HV_FC_GRID_H);
        uint64_t sum = 0, n = 0;
        for (uint32_t y = y0; y < y1; y += (y1 - y0 > 8 ? (y1 - y0) / 8 : 1)) for (uint32_t x = x0; x < x1; x += (x1 - x0 > 8 ? (x1 - x0) / 8 : 1)) {
            const uint8_t *p = bgra + ((size_t)y * w + x) * 4; sum += (uint64_t)(p[2] * 54 + p[1] * 183 + p[0] * 19) >> 8; n++;
        }
        g[cy * HV_FC_GRID_W + cx] = n ? (uint8_t)(sum / n) : 0;
    }
}
static inline unsigned hv_fc_grid_changed(const uint8_t *a, const uint8_t *b) {
    unsigned c = 0; for (int i = 0; i < HV_FC_GRID_W * HV_FC_GRID_H; i++) { int d = (int)a[i] - (int)b[i]; if (d < 0) d = -d; if (d > 32) c++; } return c;
}
/* The size a set will take (what the caller is about to write), checked against the caps BEFORE anything is written. */
static inline int hv_fc_room(const HvFc *f, uint64_t set_bytes, int manual) {
    if (f->sets >= HV_FC_MAX_SETS) return 0;
    if (!manual && f->sets >= HV_FC_AUTO_SETS) return 0;
    return f->bytes + set_bytes <= HV_FC_MAX_BYTES;
}
/* Which capture, if any, this picture asks for. src = which display path produced it (the vm.c source id), the picture is BGRA w x h. Remembers the picture as the previous one. A manual request wins
   and is consumed only when the caller reports the set written (hv_fc_written) or failed. Automatic triggers: the first PVG output, a change of path or resolution, and a LARGE content change
   (at least a quarter of the 32x18 cells moved by more than 32 luma levels); automatic captures are at least 3 s apart. */
static inline HvFcWhy hv_fc_decide(HvFc *f, uint64_t now_ms, int src, int is_pvg, const uint8_t *bgra, uint32_t w, uint32_t h) {
    uint8_t g[HV_FC_GRID_W * HV_FC_GRID_H]; hv_fc_grid(bgra, w, h, g);
    HvFcWhy why = HV_FC_NONE;
    if (f->manual_pending) why = HV_FC_MANUAL;
    else if (!f->full) {
        int spaced = !f->have_auto || now_ms - f->last_auto_ms >= HV_FC_MIN_AUTO_GAP_MS;
        if (spaced) {
            if (is_pvg && !f->seen_pvg) why = HV_FC_FIRST_PVG;
            else if (f->have_prev && (src != f->prev_src || w != f->prev_w || h != f->prev_h)) why = HV_FC_TRANSITION;
            else if (f->have_prev && hv_fc_grid_changed(g, f->prev_grid) * 4 >= (unsigned)(HV_FC_GRID_W * HV_FC_GRID_H)) why = HV_FC_CHANGE;
        }
    }
    if (is_pvg) f->seen_pvg = 1;
    f->have_prev = 1; f->prev_src = src; f->prev_w = w; f->prev_h = h; memcpy(f->prev_grid, g, sizeof g);
    if (why != HV_FC_NONE && why != HV_FC_MANUAL) { f->have_auto = 1; f->last_auto_ms = now_ms; }
    return why;
}

/* ---------------------------------------------------------------- one set ---------------------------------------------------------------- */
typedef struct { const char *name; const void *data; size_t len; } HvFcFile;   /* name e.g. "pvg_rgba16f.raw"; data NULL = not collected */
typedef struct {
    uint64_t t_ms, swap_id, mapping_id, page_hash, row_bytes, first_off, npages, d_seq;
    uint32_t w, h, fourcc, raw_bpp, page0, page_last, boot_w, boot_h, boot_stride, d_w, d_h;
    int d_same_frame;   /* 1 = D's pixels equal C's converted pixels, 0 = they differ, -1 = D not available */
    int src; double cost_ms;
    const char *why, *pixel_format;
} HvFcMeta;

/* Writes set-NNN/ with every non-NULL file, an "android_frame.png"-style picture is the caller's own file entry, and meta.txt (written last, so a folder without it is an unfinished set).
   Files get a SHA-256 line each. Returns the bytes written (>0) or 0 on failure (partial files removed). */
static inline uint64_t hv_fc_write_set(HvFc *f, const HvFcMeta *m, const HvFcFile *files, size_t nfiles) {
    char sd[1000], p[1100];
    snprintf(sd, sizeof sd, "%s/set-%03u", f->dir, f->sets + 1);
    if (mkdir(sd, 0700) != 0 && errno != EEXIST) { f->failed++; return 0; }
    char *meta = malloc(8192 + nfiles * 200); if (!meta) { f->failed++; return 0; }
    size_t k = 0; uint64_t total = 0; int bad = 0;
    k += (size_t)snprintf(meta + k, 8192, "run_id=%s\nframe_id=%u\nswap_id=%llu\nmapping_id=%llu\nsurface_generation=mapping:%llu+pages:%016llx\nt_ms=%llu\ntrigger=%s\n"
        "width=%u\nheight=%u\nfourcc=0x%08x\npixel_format=%s\nraw_bytes_per_pixel=%u\nguest_row_pitch_bytes=%llu\nguest_first_offset=%llu\npage_map=npages:%llu,first_page:%u,last_page:%u,page_size:16384,hash:%016llx\n"
        "display_src=%d\nboot_args_framebuffer=%ux%u stride=%u\nandroid_shm_frame=%ux%u seq=%llu\nsame_frame_C_vs_D=%s\ncapture_cost_ms=%.2f\n",
        f->run_id, f->sets + 1, (unsigned long long)m->swap_id, (unsigned long long)m->mapping_id, (unsigned long long)m->mapping_id, (unsigned long long)m->page_hash, (unsigned long long)m->t_ms, m->why,
        m->w, m->h, m->fourcc, m->pixel_format, m->raw_bpp, (unsigned long long)m->row_bytes, (unsigned long long)m->first_off, (unsigned long long)m->npages, m->page0, m->page_last, (unsigned long long)m->page_hash,
        m->src, m->boot_w, m->boot_h, m->boot_stride, m->d_w, m->d_h, (unsigned long long)m->d_seq, m->d_same_frame < 0 ? "unknown(D not read)" : m->d_same_frame ? "yes" : "NO", m->cost_ms);
    for (size_t i = 0; i < nfiles && !bad; i++) {
        if (!files[i].data) { k += (size_t)snprintf(meta + k, 200, "file %s=not collected\n", files[i].name); continue; }
        snprintf(p, sizeof p, "%s/%s", sd, files[i].name);
        FILE *fp = fopen(p, "wb");
        if (!fp) { bad = 1; break; }
        if (fwrite(files[i].data, 1, files[i].len, fp) != files[i].len) bad = 1;
        if (fclose(fp) != 0) bad = 1;
        if (bad) { remove(p); break; }
        char hex[65]; hv_fc_sha256_hex(files[i].data, files[i].len, hex);
        k += (size_t)snprintf(meta + k, 200, "file %s=%zu bytes sha256=%s\n", files[i].name, files[i].len, hex);
        total += files[i].len;
    }
    if (!bad) {
        snprintf(p, sizeof p, "%s/meta.txt", sd);
        FILE *fp = fopen(p, "wb");
        if (!fp || fwrite(meta, 1, k, fp) != k) bad = 1;
        if (fp && fclose(fp) != 0) bad = 1;
        total += k;
    }
    free(meta);
    if (bad) {   /* an unfinished set must not look like a finished one: remove what this call made */
        for (size_t i = 0; i < nfiles; i++) { snprintf(p, sizeof p, "%s/%s", sd, files[i].name); remove(p); }
        snprintf(p, sizeof p, "%s/meta.txt", sd); remove(p); rmdir(sd);
        f->failed++;
        return 0;
    }
    f->sets++; f->bytes += total; f->manual_pending = 0;
    if (f->sets >= HV_FC_MAX_SETS || f->bytes >= HV_FC_MAX_BYTES) f->full = 1;
    return total;
}
#endif
