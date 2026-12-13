#include "rt_bundle.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define MAX_PART (64u << 20)
#define MAX_ENTRIES 20000
#define MAX_BUNDLES 64
#define FLD 160

static void errf(char *e, size_t c, const char *m) { if (e && c) snprintf(e, c, "%s", m); }
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

rt_blob_kind rt_classify(const uint8_t *p, size_t n) {
    if (!p || n == 0) return RT_BLOB_EMPTY;
    if (n >= 4 && !memcmp(p, "MTLB", 4)) return RT_BLOB_METALLIB;
    if (n >= 4 && p[0] == 'B' && p[1] == 'C' && p[2] == 0xC0 && p[3] == 0xDE) return RT_BLOB_BITCODE;
    if (n >= 4 && u32(p) == 0x0B17C0DEu) return RT_BLOB_BITCODE_WRAPPER;
    if (n >= 4 && (u32(p) == 0x07230203u || (p[0] == 0x07 && p[1] == 0x23 && p[2] == 0x02 && p[3] == 0x03))) return RT_BLOB_SPIRV;
    return RT_BLOB_OTHER;
}
const char *rt_blob_kind_name(rt_blob_kind k) {
    static const char *n[] = { "none", "empty", "metallib", "air-bitcode", "air-bitcode-wrapper", "spirv", "other" };
    return (unsigned)k < 7 ? n[k] : "?";
}

typedef struct { char *name; uint32_t method, crc, csize, usize, off; } zent_t;
typedef struct { char dir[256]; int part[RT_PART_COUNT]; char f[10][FLD]; int ndesc; } bun_t;
struct rt_import {
    uint8_t *d; size_t n; zent_t *e; int ne; bun_t b[MAX_BUNDLES]; int nb; int nseg; char run_id[64];
};
static const char *k_keys[10] = { "result", "translator", "origin", "vs_entry", "fs_entry", "vs_fn", "fs_fn", "vs_hash", "fs_hash", "dev_name" };
static const char *k_parts[RT_PART_COUNT] = { "state", "vs.spv", "fs.spv", "vs.bc", "fs.bc", "exec-failure.txt" };

static int safe_name(const char *s) {
    if (!*s || s[0] == '/' || strstr(s, "..") || strchr(s, '\\')) return 0;
    return 1;
}

static int inflate_entry(const rt_import_t *z, const zent_t *e, uint8_t **out, size_t *on, char *err, size_t cap) {
    if (e->usize > MAX_PART) { errf(err, cap, "entry too large"); return -2; }
    if ((size_t)e->off + 30 > z->n || u32(z->d + e->off) != 0x04034b50u) { errf(err, cap, "bad local header"); return -2; }
    size_t ds = (size_t)e->off + 30 + u16(z->d + e->off + 26) + u16(z->d + e->off + 28);
    if (ds > z->n || e->csize > z->n - ds) { errf(err, cap, "entry data outside the file"); return -2; }
    uint8_t *buf = malloc(e->usize ? e->usize : 1);
    if (!buf) { errf(err, cap, "out of memory"); return -2; }
    if (e->method == 0) {
        if (e->csize != e->usize) { free(buf); errf(err, cap, "stored size mismatch"); return -2; }
        memcpy(buf, z->d + ds, e->usize);
    } else if (e->method == 8) {
        z_stream s; memset(&s, 0, sizeof s);
        if (inflateInit2(&s, -15) != Z_OK) { free(buf); errf(err, cap, "inflateInit"); return -2; }
        s.next_in = z->d + ds; s.avail_in = e->csize; s.next_out = buf; s.avail_out = e->usize;
        int r = inflate(&s, Z_FINISH);
        uLong got = s.total_out; inflateEnd(&s);
        if ((r != Z_STREAM_END && !(r == Z_OK && e->usize == 0)) || got != e->usize) { free(buf); errf(err, cap, "inflate failed or size mismatch"); return -2; }
    } else { free(buf); errf(err, cap, "unsupported compression method"); return -2; }
    if ((uint32_t)crc32(0, buf, (uInt)e->usize) != e->crc) { free(buf); errf(err, cap, "CRC mismatch"); return -2; }
    *out = buf; *on = e->usize;
    return 0;
}

static int find_part(const rt_import_t *z, const char *dir, const char *leaf) {
    char want[320]; snprintf(want, sizeof want, "%s%s", dir, leaf);
    for (int i = 0; i < z->ne; i++) if (!strcmp(z->e[i].name, want)) return i;
    return -1;
}

static void parse_state(const char *t, size_t n, bun_t *b) {
    const char *end = t + n;
    while (t < end) {
        const char *nl = memchr(t, '\n', (size_t)(end - t)); size_t l = nl ? (size_t)(nl - t) : (size_t)(end - t);
        if (l && t[0] != '#') {
            const char *sp = memchr(t, ' ', l); size_t kl = sp ? (size_t)(sp - t) : l;
            if (kl > 5 && !strncmp(t, "desc.", 5)) b->ndesc++;
            else if (kl == 8 && !strncmp(t, "dev.name", 8) && sp) snprintf(b->f[9], FLD, "%.*s", (int)(l - kl - 1 < FLD - 1 ? l - kl - 1 : FLD - 1), sp + 1);
            else for (int k = 0; k < 9; k++) if (strlen(k_keys[k]) == kl && !strncmp(t, k_keys[k], kl)) {
                size_t vl = sp ? l - kl - 1 : 0; if (vl > FLD - 1) vl = FLD - 1;
                if (sp) { memcpy(b->f[k], sp + 1, vl); }
                b->f[k][vl] = 0; break;
            }
        }
        t += l + (nl ? 1 : 0);
    }
}

rt_import_t *rt_import_open(const uint8_t *zip, size_t n, char *err, size_t cap) {
    if (!zip || n < 22) { errf(err, cap, "not a ZIP (too small)"); return NULL; }
    rt_import_t *z = calloc(1, sizeof *z);
    if (!z) { errf(err, cap, "out of memory"); return NULL; }
    z->d = malloc(n); if (!z->d) { free(z); errf(err, cap, "out of memory"); return NULL; }
    memcpy(z->d, zip, n); z->n = n;
    size_t eo = n - 22, lim = n > 22 + 65535 ? n - 22 - 65535 : 0; int found = 0;
    for (;; eo--) { if (u32(z->d + eo) == 0x06054b50u) { found = 1; break; } if (eo == lim) break; }
    if (!found) { errf(err, cap, "not a ZIP (no end-of-central-directory record)"); rt_import_close(z); return NULL; }
    uint32_t cnt = u16(z->d + eo + 10), cdsz = u32(z->d + eo + 12), cdoff = u32(z->d + eo + 16);
    if (cnt == 0xFFFF || cdoff == 0xFFFFFFFFu) { errf(err, cap, "ZIP64 is not supported"); rt_import_close(z); return NULL; }
    if (cnt > MAX_ENTRIES || (size_t)cdoff + cdsz > n) { errf(err, cap, "bad central directory"); rt_import_close(z); return NULL; }
    z->e = calloc(cnt ? cnt : 1, sizeof *z->e);
    if (!z->e) { errf(err, cap, "out of memory"); rt_import_close(z); return NULL; }
    size_t p = cdoff;
    for (uint32_t i = 0; i < cnt; i++) {
        if (p + 46 > n || u32(z->d + p) != 0x02014b50u) { errf(err, cap, "bad central directory entry"); rt_import_close(z); return NULL; }
        uint16_t fl = u16(z->d + p + 8), nl = u16(z->d + p + 28), xl = u16(z->d + p + 30), cl = u16(z->d + p + 32);
        if (p + 46 + nl + xl + cl > n) { errf(err, cap, "bad central directory entry"); rt_import_close(z); return NULL; }
        if (fl & 1) { errf(err, cap, "encrypted ZIP is not supported"); rt_import_close(z); return NULL; }
        zent_t *e = &z->e[z->ne];
        e->method = u16(z->d + p + 10); e->crc = u32(z->d + p + 16); e->csize = u32(z->d + p + 20); e->usize = u32(z->d + p + 24); e->off = u32(z->d + p + 42);
        e->name = malloc((size_t)nl + 1);
        if (!e->name) { errf(err, cap, "out of memory"); rt_import_close(z); return NULL; }
        memcpy(e->name, z->d + p + 46, nl); e->name[nl] = 0;
        if (nl && e->name[nl - 1] != '/' && safe_name(e->name)) z->ne++; else free(e->name), e->name = NULL;   /* directories and unsafe names are ignored */
        p += 46 + nl + xl + cl;
    }
    /* bundles = every directory prefix that holds a "state" file whose parent folder is pipefail_*, or a root-level state + spv */
    for (int i = 0; i < z->ne; i++) {
        const char *nm = z->e[i].name, *base = strrchr(nm, '/'); base = base ? base + 1 : nm;
        if (!strncmp(base, "segdump_", 8)) z->nseg++;
        if (!strcmp(nm, "export-info.txt") || (strlen(nm) > 16 && !strcmp(nm + strlen(nm) - 16, "/export-info.txt"))) {
            uint8_t *t; size_t tn;
            if (!z->run_id[0] && z->e[i].usize < 65536 && inflate_entry(z, &z->e[i], &t, &tn, NULL, 0) == 0) {
                const char *r = (const char *)t, *end = r + tn;
                while (r < end) { const char *nl2 = memchr(r, '\n', (size_t)(end - r)); size_t l = nl2 ? (size_t)(nl2 - r) : (size_t)(end - r);
                    if (l > 7 && !strncmp(r, "run_id=", 7)) { snprintf(z->run_id, sizeof z->run_id, "%.*s", (int)(l - 7 < 63 ? l - 7 : 63), r + 7); break; }
                    r += l + (nl2 ? 1 : 0); }
                free(t);
            }
        }
        if (strcmp(base, "state")) continue;
        size_t dl = (size_t)(base - nm);
        if (dl >= sizeof z->b[0].dir || z->nb >= MAX_BUNDLES) continue;
        bun_t *b = &z->b[z->nb];
        memcpy(b->dir, nm, dl); b->dir[dl] = 0;
        for (int k = 0; k < RT_PART_COUNT; k++) b->part[k] = find_part(z, b->dir, k_parts[k]);
        if (b->part[RT_PART_VS_SPV] < 0 && b->part[RT_PART_VS_BC] < 0 && b->part[RT_PART_FS_SPV] < 0 && b->part[RT_PART_FS_BC] < 0) continue;   /* not a bundle: a stray file called state */
        uint8_t *t; size_t tn;
        if (z->e[i].usize <= 64 * 1024 + 4096 && inflate_entry(z, &z->e[i], &t, &tn, NULL, 0) == 0) { parse_state((const char *)t, tn, b); free(t); }
        z->nb++;
    }
    return z;
}

void rt_import_close(rt_import_t *z) {
    if (!z) return;
    for (int i = 0; i < z->ne; i++) free(z->e[i].name);
    free(z->e); free(z->d); free(z);
}
int rt_import_bundle_count(const rt_import_t *z) { return z ? z->nb : 0; }
const char *rt_import_bundle_dir(const rt_import_t *z, int b) { return z && b >= 0 && b < z->nb ? z->b[b].dir : ""; }
const char *rt_import_bundle_field(const rt_import_t *z, int b, const char *key) {
    if (!z || b < 0 || b >= z->nb) return "";
    for (int k = 0; k < 10; k++) if (!strcmp(k_keys[k], key)) return z->b[b].f[k];
    return "";
}
int rt_import_bundle_desc_count(const rt_import_t *z, int b) { return z && b >= 0 && b < z->nb ? z->b[b].ndesc : 0; }
int rt_import_segdump_count(const rt_import_t *z) { return z ? z->nseg : 0; }
int rt_import_entry_count(const rt_import_t *z) { return z ? z->ne : 0; }

int rt_import_part(const rt_import_t *z, int b, rt_part part, uint8_t **out, size_t *n, char *err, size_t cap) {
    if (!z || b < 0 || b >= z->nb || (unsigned)part >= RT_PART_COUNT || z->b[b].part[part] < 0) return -1;
    return inflate_entry(z, &z->e[z->b[b].part[part]], out, n, err, cap);
}
rt_blob_kind rt_import_part_kind(const rt_import_t *z, int b, rt_part part) {
    if (!z || b < 0 || b >= z->nb || (unsigned)part >= RT_PART_COUNT || z->b[b].part[part] < 0) return RT_BLOB_NONE;
    const zent_t *e = &z->e[z->b[b].part[part]];
    if (e->usize == 0) return RT_BLOB_EMPTY;
    uint8_t *t; size_t tn;
    if (inflate_entry(z, e, &t, &tn, NULL, 0) != 0) return RT_BLOB_OTHER;
    rt_blob_kind k = rt_classify(t, tn); free(t); return k;
}

/* ---- JSON ---- */
typedef struct { char *p; size_t n, cap; } sb_t;
static void sbf(sb_t *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void sbf(sb_t *s, const char *fmt, ...) {
    va_list a; va_start(a, fmt);
    for (;;) {
        va_list c; va_copy(c, a);
        int w = vsnprintf(s->p + s->n, s->cap - s->n, fmt, c); va_end(c);
        if (w < 0) break;
        if ((size_t)w < s->cap - s->n) { s->n += (size_t)w; break; }
        size_t nc = s->cap * 2 + (size_t)w + 64; char *np = realloc(s->p, nc);
        if (!np) break;
        s->p = np; s->cap = nc;
    }
    va_end(a);
}
char *rt_json_escape(const char *s) {
    size_t l = strlen(s); char *o = malloc(l * 6 + 1), *q = o; if (!o) return NULL;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { *q++ = '\\'; *q++ = (char)c; }
        else if (c == '\n') { *q++ = '\\'; *q++ = 'n'; } else if (c == '\r') { *q++ = '\\'; *q++ = 'r'; } else if (c == '\t') { *q++ = '\\'; *q++ = 't'; }
        else if (c < 0x20) q += sprintf(q, "\\u%04x", c);
        else *q++ = (char)c;
    }
    *q = 0; return o;
}
static void sbs(sb_t *s, const char *v) { char *e = rt_json_escape(v); sbf(s, "\"%s\"", e ? e : ""); free(e); }

char *rt_import_summary_json(const rt_import_t *z) {
    sb_t s = { malloc(1024), 0, 1024 }; if (!s.p) return NULL;
    sbf(&s, "{\"zip_entries\":%d,\"segdump_files\":%d,\"run_id\":", z->ne, z->nseg); sbs(&s, z->run_id);
    sbf(&s, ",\"bundles\":[");
    for (int i = 0; i < z->nb; i++) {
        sbf(&s, "%s{\"dir\":", i ? "," : ""); sbs(&s, z->b[i].dir);
        for (int k = 0; k < 10; k++) { sbf(&s, ",\"%s\":", k_keys[k]); sbs(&s, z->b[i].f[k]); }
        sbf(&s, ",\"desc_lines\":%d,\"parts\":{", z->b[i].ndesc);
        for (int k = 0; k < RT_PART_COUNT; k++) {
            int ix = z->b[i].part[k];
            sbf(&s, "%s\"%s\":", k ? "," : "", k_parts[k]);
            if (ix < 0) sbf(&s, "null"); else sbf(&s, "{\"bytes\":%u,\"kind\":\"%s\"}", z->e[ix].usize, rt_blob_kind_name(rt_import_part_kind(z, i, (rt_part)k)));
        }
        sbf(&s, "}}");
    }
    sbf(&s, "]}");
    return s.p;
}

/* ---- PNG ---- */
static void put32be(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8_t)v; }
static int chunk(uint8_t **o, size_t *n, size_t *cap, const char *type, const uint8_t *d, size_t dl) {
    if (*n + 12 + dl > *cap) { size_t nc = (*n + 12 + dl) * 2; uint8_t *np = realloc(*o, nc); if (!np) return -1; *o = np; *cap = nc; }
    put32be(*o + *n, (uint32_t)dl); memcpy(*o + *n + 4, type, 4); if (dl) memcpy(*o + *n + 8, d, dl);
    uLong c = crc32(0, (const Bytef *)type, 4);
    if (dl) c = crc32(c, d, (uInt)dl);   /* crc32(c, NULL, 0) would return 0 */
    put32be(*o + *n + 8 + dl, (uint32_t)c);
    *n += 12 + dl; return 0;
}
int rt_png_encode(const uint8_t *px, uint32_t w, uint32_t h, size_t stride, int bgra, uint8_t **out, size_t *on) {
    if (!px || !w || !h || w > 16384 || h > 16384 || stride < (size_t)w * 4) return -1;
    size_t raw = (size_t)h * (1 + (size_t)w * 4);
    uint8_t *rb = malloc(raw); if (!rb) return -1;
    for (uint32_t y = 0; y < h; y++) {
        uint8_t *d = rb + (size_t)y * (1 + (size_t)w * 4); const uint8_t *sr = px + (size_t)y * stride; d[0] = 0;
        for (uint32_t x = 0; x < w; x++) { d[1 + x * 4] = sr[x * 4 + (bgra ? 2 : 0)]; d[2 + x * 4] = sr[x * 4 + 1]; d[3 + x * 4] = sr[x * 4 + (bgra ? 0 : 2)]; d[4 + x * 4] = sr[x * 4 + 3]; }
    }
    uLongf cl = compressBound((uLong)raw); uint8_t *cb = malloc(cl);
    if (!cb || compress2(cb, &cl, rb, (uLong)raw, 6) != Z_OK) { free(rb); free(cb); return -1; }
    free(rb);
    size_t n = 0, cap = cl + 256; uint8_t *o = malloc(cap); if (!o) { free(cb); return -1; }
    memcpy(o, "\x89PNG\r\n\x1a\n", 8); n = 8;
    uint8_t ih[13]; put32be(ih, w); put32be(ih + 4, h); ih[8] = 8; ih[9] = 6; ih[10] = ih[11] = ih[12] = 0;
    int r = chunk(&o, &n, &cap, "IHDR", ih, 13) | chunk(&o, &n, &cap, "IDAT", cb, cl) | chunk(&o, &n, &cap, "IEND", NULL, 0);
    free(cb);
    if (r) { free(o); return -1; }
    *out = o; *on = n; return 0;
}
void rt_pixel_stats(const uint8_t *px, uint32_t w, uint32_t h, size_t stride, uint32_t bpp, rt_pixel_stats_t *s) {
    memset(s, 0, sizeof *s); s->fnv1a = 1469598103934665603ull;
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
        const uint8_t *p = px + (size_t)y * stride + (size_t)x * bpp; int nz = 0;
        for (uint32_t k = 0; k < bpp; k++) { s->fnv1a = (s->fnv1a ^ p[k]) * 1099511628211ull; if (p[k]) nz = 1; }
        s->nonzero_px += (uint64_t)nz;
        if (x == 0 && y == 0) memcpy(s->first, p, bpp < 4 ? bpp : 4);
        if (x == w / 2 && y == h / 2) memcpy(s->center, p, bpp < 4 ? bpp : 4);
    }
}

/* ---- ZIP writer (stored) ---- */
struct rt_zipw { uint8_t *d; size_t n, cap; uint8_t *cd; size_t cn, ccap; uint32_t cnt; };
rt_zipw_t *rt_zipw_new(void) { return calloc(1, sizeof(rt_zipw_t)); }
void rt_zipw_free(rt_zipw_t *w) { if (w) { free(w->d); free(w->cd); free(w); } }
static int grow(uint8_t **p, size_t *cap, size_t need) {
    if (need <= *cap) return 0;
    size_t nc = need * 2; uint8_t *np = realloc(*p, nc); if (!np) return -1; *p = np; *cap = nc; return 0;
}
static void w16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = v >> 8; }
static void w32(uint8_t *p, uint32_t v) { w16(p, (uint16_t)v); w16(p + 2, v >> 16); }
int rt_zipw_add(rt_zipw_t *w, const char *name, const void *data, size_t n) {
    size_t nl = strlen(name);
    if (!nl || nl > 240 || name[0] == '/' || strstr(name, "..") || n > 0x7fffffffu || w->cnt >= 65000 || w->n + n > 0x7fffffffu) return -1;
    for (size_t i = 0; i < nl; i++) { char c = name[i]; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '/')) return -1; }
    uint32_t crc = (uint32_t)crc32(0, data, (uInt)n), off = (uint32_t)w->n;
    if (grow(&w->d, &w->cap, w->n + 30 + nl + n) || grow(&w->cd, &w->ccap, w->cn + 46 + nl)) return -2;
    uint8_t *h = w->d + w->n; memset(h, 0, 30);
    w32(h, 0x04034b50u); w16(h + 4, 20); w16(h + 6, 0x0800); w32(h + 14, crc); w32(h + 18, (uint32_t)n); w32(h + 22, (uint32_t)n); w16(h + 26, (uint16_t)nl);
    memcpy(h + 30, name, nl); if (n) memcpy(h + 30 + nl, data, n); w->n += 30 + nl + n;
    uint8_t *c = w->cd + w->cn; memset(c, 0, 46);
    w32(c, 0x02014b50u); w16(c + 4, 20); w16(c + 6, 20); w16(c + 8, 0x0800); w32(c + 16, crc); w32(c + 20, (uint32_t)n); w32(c + 24, (uint32_t)n); w16(c + 28, (uint16_t)nl); w32(c + 42, off);
    memcpy(c + 46, name, nl); w->cn += 46 + nl; w->cnt++;
    return 0;
}
/* Same as rt_zipw_add but the entry is raw-deflated (level 9; used by stage 3, whose manifest and rasters compress well). Added after stage 2: rt_zipw_add is unchanged. */
int rt_zipw_add_deflated(rt_zipw_t *w, const char *name, const void *data, size_t n) {
    size_t nl = strlen(name);
    if (!nl || nl > 240 || name[0] == '/' || strstr(name, "..") || n > 0x7fffffffu || w->cnt >= 65000 || w->n + n > 0x7fffffffu) return -1;
    for (size_t i = 0; i < nl; i++) { char c = name[i]; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '/')) return -1; }
    uint32_t crc = (uint32_t)crc32(0, data, (uInt)n), off = (uint32_t)w->n;
    z_stream zs; memset(&zs, 0, sizeof zs);
    if (deflateInit2(&zs, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return -2;
    size_t bound = (size_t)deflateBound(&zs, (uLong)n) + 16;
    if (grow(&w->d, &w->cap, w->n + 30 + nl + bound) || grow(&w->cd, &w->ccap, w->cn + 46 + nl)) { deflateEnd(&zs); return -2; }
    uint8_t *h = w->d + w->n; memset(h, 0, 30);
    zs.next_in = (Bytef *)(uintptr_t)(n ? data : (const void *)h); zs.avail_in = (uInt)n; zs.next_out = h + 30 + nl; zs.avail_out = (uInt)bound;
    if (deflate(&zs, Z_FINISH) != Z_STREAM_END) { deflateEnd(&zs); return -2; }
    uint32_t cl = (uint32_t)zs.total_out; deflateEnd(&zs);
    w32(h, 0x04034b50u); w16(h + 4, 20); w16(h + 6, 0x0800); w16(h + 8, 8); w32(h + 14, crc); w32(h + 18, cl); w32(h + 22, (uint32_t)n); w16(h + 26, (uint16_t)nl);
    memcpy(h + 30, name, nl); w->n += 30 + nl + cl;   /* the compressed bytes were already written right behind the name */
    uint8_t *c = w->cd + w->cn; memset(c, 0, 46);
    w32(c, 0x02014b50u); w16(c + 4, 20); w16(c + 6, 20); w16(c + 8, 0x0800); w16(c + 10, 8); w32(c + 16, crc); w32(c + 20, cl); w32(c + 24, (uint32_t)n); w16(c + 28, (uint16_t)nl); w32(c + 42, off);
    memcpy(c + 46, name, nl); w->cn += 46 + nl; w->cnt++;
    return 0;
}
int rt_zipw_finish(rt_zipw_t *w, uint8_t **out, size_t *on) {
    if (grow(&w->d, &w->cap, w->n + w->cn + 22)) return -2;
    uint32_t cdoff = (uint32_t)w->n;
    memcpy(w->d + w->n, w->cd, w->cn); w->n += w->cn;
    uint8_t *e = w->d + w->n; memset(e, 0, 22);
    w32(e, 0x06054b50u); w16(e + 8, (uint16_t)w->cnt); w16(e + 10, (uint16_t)w->cnt); w32(e + 12, (uint32_t)w->cn); w32(e + 16, cdoff);
    w->n += 22; *out = w->d; *on = w->n; w->d = NULL; rt_zipw_free(w); return 0;
}
