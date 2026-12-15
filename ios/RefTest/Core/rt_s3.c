/* Henge Reference Test stage 3, plain-C part. See rt_s3.h. Written fresh (MIT); formulas are the public definitions (premultiplied blend equations, sRGB transfer function,
 * IEEE half conversion, top-left fill rule of the common rasterisation convention). */
#include "rt_s3.h"
#include "rt_bundle.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *rt_s3_class_name(int c) { return c == RT_S3_DOCUMENTED ? "documented" : c == RT_S3_OBSERVED ? "observed-hardware" : c == RT_S3_UNDEFINED ? "undefined" : "invalid"; }

/* ============================ SHA-256 ============================ */
static const uint32_t K256[64] = {
 0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
 0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
 0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
 0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(uint32_t h[8], const uint8_t *p) {
    uint32_t w[64], a, b, c, d, e, f, g, hh;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) { uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10); w[i] = w[i - 16] + s0 + w[i - 7] + s1; }
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = hh + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i], t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}
void rt_sha256_hex(const void *data, size_t n, char hex[65]) {
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    const uint8_t *p = data; size_t i = 0;
    for (; i + 64 <= n; i += 64) sha_block(h, p + i);
    uint8_t t[128]; size_t r = n - i; if (r) memcpy(t, p + i, r);
    t[r++] = 0x80; size_t tl = (r + 8 <= 64) ? 64 : 128; memset(t + r, 0, tl - r);
    uint64_t bits = (uint64_t)n * 8; for (int k = 0; k < 8; k++) t[tl - 1 - k] = (uint8_t)(bits >> (8 * k));
    sha_block(h, t); if (tl == 128) sha_block(h, t + 64);
    for (int k = 0; k < 8; k++) sprintf(hex + k * 8, "%08x", h[k]);
    hex[64] = 0;
}

/* ============================ half floats ============================ */
double rt_f16_to_double(uint16_t h) {
    int s = h >> 15, e = (h >> 10) & 31, m = h & 1023; double v;
    if (e == 0) v = ldexp((double)m, -24); else if (e == 31) v = m ? NAN : INFINITY; else v = ldexp((double)(m + 1024), e - 25);
    return s ? -v : v;
}
uint16_t rt_f16_from_double(double v) {
    uint16_t s = signbit(v) ? 0x8000 : 0; if (isnan(v)) return 0x7e00; v = fabs(v);
    if (isinf(v) || v >= 65520.0) return (uint16_t)(s | 0x7c00);
    if (v < ldexp(1.0, -14)) { double q = nearbyint(ldexp(v, 24)); return (uint16_t)(s | (uint16_t)q); }   /* subnormal; q == 1024 becomes the smallest normal */
    int e = ilogb(v); double m = ldexp(v, -e); double q = nearbyint((m - 1.0) * 1024.0);
    if (q >= 1024.0) { q = 0; e++; }
    if (e > 15) return (uint16_t)(s | 0x7c00);
    return (uint16_t)(s | (uint16_t)((e + 15) << 10) | (uint16_t)q);
}

/* ============================ comparison ============================ */
static uint32_t f16key(uint16_t b) { return (b & 0x8000) ? (uint32_t)(0x8000 - (b & 0x7fff)) : (uint32_t)(0x8000 + b); }
int rt_s3_compare(const uint8_t *a, const uint8_t *b, size_t nb, const char *elem, const char *tol, rt_s3_cmp_t *o) {
    rt_s3_cmp_t z = { 0, 0, 0, 0 }; if (!o) o = &z; *o = z;
    size_t es = !strcmp(elem, "u8") || !strcmp(elem, "bytes") ? 1 : !strcmp(elem, "f16") ? 2 : (!strcmp(elem, "u32") || !strcmp(elem, "f32")) ? 4 : 0;
    if (!es || nb % es) return -1;
    int exact = !strcmp(tol, "exact"); double lim = 0; int kind = 0;   /* 1 lsb, 2 ulp, 3 abs */
    if (!exact) {
        if (!strncmp(tol, "lsb:", 4) && !strcmp(elem, "u8")) kind = 1; else if (!strncmp(tol, "ulp:", 4) && !strcmp(elem, "f16")) kind = 2; else if (!strncmp(tol, "abs:", 4) && !strcmp(elem, "f32")) kind = 3; else return -1;
        char *end; lim = strtod(tol + 4, &end); if (*end || lim < 0 || !(lim == lim)) return -1;
    }
    o->n_elems = nb / es; int first = 1;
    for (size_t i = 0; i < o->n_elems; i++) {
        const uint8_t *pa = a + i * es, *pb = b + i * es; double d = 0; int bad;
        if (exact || kind == 0) { bad = memcmp(pa, pb, es) != 0; d = bad; }
        else if (kind == 1) { d = fabs((double)*pa - (double)*pb); bad = d > lim; }
        else if (kind == 2) { uint16_t x = (uint16_t)(pa[0] | pa[1] << 8), y = (uint16_t)(pb[0] | pb[1] << 8); int nx = (x & 0x7fff) > 0x7c00, ny = (y & 0x7fff) > 0x7c00;
            if (nx || ny) { bad = !(nx && ny); d = bad ? 65536 : 0; } else { uint32_t kx = f16key(x), ky = f16key(y); d = kx > ky ? kx - ky : ky - kx; bad = d > lim; } }
        else { float x, y; memcpy(&x, pa, 4); memcpy(&y, pb, 4);
            if (x != x || y != y) { bad = !(x != x && y != y); d = bad ? INFINITY : 0; } else { d = fabs((double)x - (double)y); bad = d > lim; } }
        if (d > o->max_diff) o->max_diff = d;
        if (bad) { o->ndiff++; if (first) { o->first_diff = i; first = 0; } }
    }
    return o->ndiff == 0;
}

/* ============================ manifest ============================ */
typedef struct { char *k, *v; int raw; } kv_t;
typedef struct { char *id, *test, *format, *elem, *tol, *file, *sha, *esha, *cmp, *note, *reason; int cls, verdict, det, skipped; uint32_t w, h, bpr; size_t bytes; } case_t;
typedef struct { char *name, *sha, *options, *error; int ok; } comp_t;
struct rt_s3_man { kv_t *meta; int nmeta; kv_t *cap; int ncap; case_t *c; int nc; comp_t *cp; int ncp; };
static char *dup(const char *s) { size_t n = strlen(s ? s : "") + 1; char *p = malloc(n); if (p) memcpy(p, s ? s : "", n); return p; }
rt_s3_man_t *rt_s3_man_new(void) { return calloc(1, sizeof(rt_s3_man_t)); }
void rt_s3_man_free(rt_s3_man_t *m) {
    if (!m) return;
    for (int i = 0; i < m->nmeta; i++) { free(m->meta[i].k); free(m->meta[i].v); } free(m->meta);
    for (int i = 0; i < m->ncap; i++) { free(m->cap[i].k); free(m->cap[i].v); } free(m->cap);
    for (int i = 0; i < m->nc; i++) { case_t *c = &m->c[i]; free(c->id); free(c->test); free(c->format); free(c->elem); free(c->tol); free(c->file); free(c->sha); free(c->esha); free(c->cmp); free(c->note); free(c->reason); } free(m->c);
    for (int i = 0; i < m->ncp; i++) { free(m->cp[i].name); free(m->cp[i].sha); free(m->cp[i].options); free(m->cp[i].error); } free(m->cp);
    free(m);
}
int rt_s3_man_set(rt_s3_man_t *m, int capability, const char *key, const char *value, int raw) {
    kv_t **arr = capability ? &m->cap : &m->meta; int *n = capability ? &m->ncap : &m->nmeta;
    for (int i = 0; i < *n; i++) if (!strcmp((*arr)[i].k, key)) { free((*arr)[i].v); (*arr)[i].v = dup(value); (*arr)[i].raw = raw; return 0; }
    kv_t *p = realloc(*arr, (size_t)(*n + 1) * sizeof(kv_t)); if (!p) return -1; *arr = p;
    p[*n].k = dup(key); p[*n].v = dup(value); p[*n].raw = raw; (*n)++; return 0;
}
int rt_s3_man_add_compile(rt_s3_man_t *m, const char *name, const char *sha, const char *options, int ok, const char *error) {
    comp_t *p = realloc(m->cp, (size_t)(m->ncp + 1) * sizeof(comp_t)); if (!p) return -1; m->cp = p;
    comp_t *c = &p[m->ncp++]; c->name = dup(name); c->sha = dup(sha); c->options = dup(options); c->ok = ok; c->error = dup(error); return 0;
}
static int id_ok(const char *s) { if (!s || !*s || strlen(s) > 80) return 0; for (; *s; s++) if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' || *s == '_' || *s == '-' || *s == '/')) return 0; return 1; }
static case_t *new_case(rt_s3_man_t *m, const char *id, const char *test, int cls) {
    if (!id_ok(id) || cls < 0 || cls > 2 || strstr(id, "..") || id[0] == '/') return NULL;
    for (int i = 0; i < m->nc; i++) if (!strcmp(m->c[i].id, id)) return NULL;
    case_t *p = realloc(m->c, (size_t)(m->nc + 1) * sizeof(case_t)); if (!p) return NULL; m->c = p;
    case_t *c = &p[m->nc++]; memset(c, 0, sizeof *c); c->id = dup(id); c->test = dup(test); c->cls = cls; c->verdict = -1; c->det = -1;
    c->format = dup(""); c->elem = dup(""); c->tol = dup(""); c->file = dup(""); c->sha = dup(""); c->esha = dup(""); c->cmp = dup(""); c->note = dup(""); c->reason = dup(""); return c;
}
static void setstr(char **d, const char *s) { free(*d); *d = dup(s); }
int rt_s3_man_add_case(rt_s3_man_t *m, const char *id, const char *test, int cls, const char *format, uint32_t w, uint32_t h, uint32_t bpr, const char *elem, const char *tol,
                       const char *file, const uint8_t *data, size_t n, const uint8_t *expected, size_t en, int det, const char *note) {
    case_t *c = new_case(m, id, test, cls); if (!c) return -9;
    setstr(&c->format, format); setstr(&c->elem, elem); setstr(&c->tol, tol); setstr(&c->file, file); setstr(&c->note, note);
    c->w = w; c->h = h; c->bpr = bpr; c->bytes = n; c->det = det;
    char hex[65]; rt_sha256_hex(data ? data : (const uint8_t *)"", n, hex); setstr(&c->sha, hex);
    if (cls != RT_S3_UNDEFINED && expected && en) {   /* an undefined case never carries an expected value, whatever the caller passes */
        rt_sha256_hex(expected, en, hex); setstr(&c->esha, hex);
        if (en != n) { c->verdict = 0; setstr(&c->cmp, "size differs from expected"); }
        else { rt_s3_cmp_t r; int rc = rt_s3_compare(data, expected, n, elem, tol, &r); char t[160];
            if (rc < 0) { c->verdict = 0; setstr(&c->cmp, "bad element/tolerance spec"); }
            else { c->verdict = rc; snprintf(t, sizeof t, "elements %zu, outside tolerance %zu, first %zu, max diff %.6g", r.n_elems, r.ndiff, r.first_diff, r.max_diff); setstr(&c->cmp, t); } }
    }
    return c->verdict;
}
int rt_s3_man_add_skipped(rt_s3_man_t *m, const char *id, const char *test, int cls, const char *reason) {
    case_t *c = new_case(m, id, test, cls); if (!c) return -9; c->skipped = 1; setstr(&c->reason, reason); return 0;
}
int rt_s3_man_case_count(const rt_s3_man_t *m) { return m->nc; }

typedef struct { char *p; size_t n, cap; } sb_t;
static void sbf(sb_t *s, const char *f, ...) {
    va_list a; va_start(a, f); char t[512]; int k = vsnprintf(t, sizeof t, f, a); va_end(a);
    char *src = t, *big = NULL;
    if (k >= (int)sizeof t) { big = malloc((size_t)k + 1); if (!big) return; va_start(a, f); vsnprintf(big, (size_t)k + 1, f, a); va_end(a); src = big; }
    if (k < 0) { free(big); return; }
    if (s->n + (size_t)k + 1 > s->cap) { size_t nc = (s->cap + (size_t)k + 1) * 2; char *q = realloc(s->p, nc); if (!q) { free(big); return; } s->p = q; s->cap = nc; }
    memcpy(s->p + s->n, src, (size_t)k + 1); s->n += (size_t)k; free(big);
}
static void sbs(sb_t *s, const char *v) { char *e = rt_json_escape(v ? v : ""); sbf(s, "\"%s\"", e ? e : ""); free(e); }
static void kvs(sb_t *s, const kv_t *a, int n) { sbf(s, "{"); for (int i = 0; i < n; i++) { sbf(s, "%s", i ? "," : ""); sbs(s, a[i].k); sbf(s, ":"); if (a[i].raw) sbf(s, "%s", a[i].v); else sbs(s, a[i].v); } sbf(s, "}"); }
char *rt_s3_man_cap_json(const rt_s3_man_t *m) { sb_t s = { malloc(256), 0, 256 }; if (!s.p) return NULL; s.p[0] = 0; kvs(&s, m->cap, m->ncap); sbf(&s, "\n"); return s.p; }
char *rt_s3_man_json(const rt_s3_man_t *m) {
    sb_t s = { malloc(4096), 0, 4096 }; if (!s.p) return NULL; s.p[0] = 0;
    int nm = 0, nf = 0, nsk = 0, nu = 0, nd = 0, nobs = 0, nund = 0;
    for (int i = 0; i < m->nc; i++) { const case_t *c = &m->c[i];
        if (c->cls == RT_S3_DOCUMENTED) nd++; else if (c->cls == RT_S3_OBSERVED) nobs++; else nund++;
        if (c->skipped) { nsk++; continue; }
        if (c->verdict == 1) nm++; else if (c->verdict == 0) nf++; else nu++; }
    sbf(&s, "{\"format\":\"henge-reftest-stage3-manifest-1\",\n\"class_meaning\":{\"documented\":\"rule stated by public documentation; mismatch is informative\",\"observed-hardware\":\"not fixed by documentation; device value only recorded\",\"undefined\":\"documented as undefined; never compared, never an expected value\"},\n\"harness\":");
    kvs(&s, m->meta, m->nmeta); sbf(&s, ",\n\"capability\":"); kvs(&s, m->cap, m->ncap);
    sbf(&s, ",\n\"totals\":{\"cases\":%d,\"skipped\":%d,\"match\":%d,\"mismatch\":%d,\"not_compared\":%d,\"class_documented\":%d,\"class_observed\":%d,\"class_undefined\":%d},\n\"compiles\":[", m->nc, nsk, nm, nf, nu, nd, nobs, nund);
    for (int i = 0; i < m->ncp; i++) { const comp_t *c = &m->cp[i]; sbf(&s, "%s\n{\"name\":", i ? "," : ""); sbs(&s, c->name); sbf(&s, ",\"source_sha256\":"); sbs(&s, c->sha); sbf(&s, ",\"options\":"); sbs(&s, c->options); sbf(&s, ",\"ok\":%s,\"error\":", c->ok ? "true" : "false"); sbs(&s, c->error); sbf(&s, "}"); }
    sbf(&s, "],\n\"cases\":[");
    for (int i = 0; i < m->nc; i++) {
        const case_t *c = &m->c[i]; sbf(&s, "%s\n{\"id\":", i ? "," : ""); sbs(&s, c->id); sbf(&s, ",\"test\":"); sbs(&s, c->test); sbf(&s, ",\"class\":\"%s\"", rt_s3_class_name(c->cls));
        if (c->skipped) { sbf(&s, ",\"skipped\":true,\"reason\":"); sbs(&s, c->reason); sbf(&s, "}"); continue; }
        sbf(&s, ",\"skipped\":false,\"normative\":%s,\"format\":", (c->cls == RT_S3_DOCUMENTED && c->verdict >= 0) ? "true" : "false"); sbs(&s, c->format);
        sbf(&s, ",\"width\":%u,\"height\":%u,\"bytes_per_row\":%u,\"element\":", c->w, c->h, c->bpr); sbs(&s, c->elem); sbf(&s, ",\"tolerance\":"); sbs(&s, c->tol);
        sbf(&s, ",\"file\":"); sbs(&s, c->file); sbf(&s, ",\"bytes\":%zu,\"sha256\":\"%s\",\"determinism\":\"%s\",\"verdict\":\"%s\"", c->bytes, c->sha, c->det == 1 ? "identical" : c->det == 0 ? "DIFFERS" : "not-run",
            c->verdict == 1 ? "match" : c->verdict == 0 ? "mismatch" : "not-compared");
        sbf(&s, ",\"expected_sha256\":"); if (c->esha[0]) sbf(&s, "\"%s\"", c->esha); else sbf(&s, "null");
        sbf(&s, ",\"comparison\":"); sbs(&s, c->cmp); sbf(&s, ",\"note\":"); sbs(&s, c->note); sbf(&s, "}");
    }
    sbf(&s, "]}\n"); return s.p;
}
char *rt_s3_man_hashes(const rt_s3_man_t *m) {
    sb_t s = { malloc(256), 0, 256 }; if (!s.p) return NULL; s.p[0] = 0;
    for (int i = 0; i < m->nc; i++) if (!m->c[i].skipped) sbf(&s, "%s  %s\n", m->c[i].sha, m->c[i].file);
    return s.p;
}

/* ============================ T1 blend ============================ */
static const uint8_t S8[16][4] = { {0,0,0,0},{255,255,255,255},{255,0,0,128},{0,255,0,221},{0,0,255,1},{128,128,128,128},{200,100,50,254},{10,20,30,40},
    {255,128,0,255},{1,2,3,0},{64,191,32,96},{250,250,250,250},{17,34,51,68},{221,221,221,221},{127,129,255,127},{255,255,0,200} };
static const uint8_t D8[16][4] = { {0,0,0,0},{255,255,255,255},{0,0,255,255},{21,21,21,255},{255,128,0,128},{100,150,200,50},{0,0,0,255},{255,0,0,1},
    {64,64,64,64},{200,200,200,200},{3,6,9,12},{250,5,128,254},{128,128,128,255},{90,60,30,255},{1,1,1,1},{240,200,160,120} };
static const float SH[8][4] = { {0,0,0,0},{1,1,1,1},{0.5f,0.25f,0.125f,0.5f},{2,-0.5f,1.5f,0.75f},{0.875f,0.875f,0.875f,0.875f},{-1,0.5f,3,0.25f},{0.25f,0.5f,1,1},{4,4,4,0.5f} };
static const float DH[8][4] = { {0,0,0,0},{1,1,1,1},{0.5f,0.5f,0.5f,0.5f},{-0.5f,2,1.5f,1},{0.125f,0.25f,0.375f,0.5f},{8,0.5f,-2,0.75f},{1,0,0,1},{0.0625f,0.9375f,0.5f,0.25f} };
int rt_s3_blend_config_count(void) { return 36; }
int rt_s3_blend_config(int i, int *sf, int *df, int *op) {
    static const int dsw[14] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14 };
    if (i < 0 || i >= 36) return -1;
    if (i < 15) { *sf = i; *df = 0; *op = 0; } else if (i < 29) { *sf = 0; *df = dsw[i - 15]; *op = 0; } else if (i < 34) { *sf = 1; *df = 1; *op = i - 29; }
    else if (i == 34) { *sf = 1; *df = 5; *op = 0; } else { *sf = 4; *df = 5; *op = 0; }
    return 0;
}
int rt_s3_blend_unorm_subset(int i) { return i >= 29; }
void rt_s3_blend_color(float bc[4]) { bc[0] = 0.25f; bc[1] = 0.5f; bc[2] = 0.75f; bc[3] = 0.125f; }
int rt_s3_blend_grid(int mode) { return mode ? 8 : 16; }
void rt_s3_blend_tables(int mode, float *S, float *D) {
    int n = rt_s3_blend_grid(mode);
    for (int i = 0; i < n; i++) for (int c = 0; c < 4; c++) { S[i * 4 + c] = mode ? SH[i][c] : S8[i][c] / 255.0f; D[i * 4 + c] = mode ? DH[i][c] : D8[i][c] / 255.0f; }
}
static double bfac(int f, int c, const double s[4], const double d[4], const double bc[4]) {
    switch (f) { case 0: return 0; case 1: return 1; case 2: return s[c]; case 3: return 1 - s[c]; case 4: return s[3]; case 5: return 1 - s[3]; case 6: return d[c]; case 7: return 1 - d[c];
        case 8: return d[3]; case 9: return 1 - d[3]; case 10: return c == 3 ? 1 : fmin(s[3], 1 - d[3]); case 11: return bc[c]; case 12: return 1 - bc[c]; case 13: return bc[3]; case 14: return 1 - bc[3]; }
    return 0;
}
static double bop(int op, double a, double b, double sf, double df) {   /* a = source, b = destination */
    switch (op) { case 0: return a * sf + b * df; case 1: return a * sf - b * df; case 2: return b * df - a * sf; case 3: return fmin(a, b); default: return fmax(a, b); }
}
size_t rt_s3_blend_expect(int idx, int mode, int bgra, uint8_t *out, size_t cap, int *near_ties) {
    int sf, df, op, n = rt_s3_blend_grid(mode); if (rt_s3_blend_config(idx, &sf, &df, &op)) return 0;
    size_t need = (size_t)n * n * (mode ? 8 : 4); if (cap < need) return 0;
    float S[64], D[64], bcf[4]; rt_s3_blend_tables(mode, S, D); rt_s3_blend_color(bcf); double bc[4] = { bcf[0], bcf[1], bcf[2], bcf[3] }; int ties = 0;
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        double s[4], d[4], r[4];
        for (int c = 0; c < 4; c++) { s[c] = S[y * 4 + c]; d[c] = D[x * 4 + c]; }
        for (int c = 0; c < 4; c++) { r[c] = bop(op, s[c], d[c], bfac(sf, c, s, d, bc), bfac(df, c, s, d, bc)); }
        if (mode) { uint8_t *o = out + (size_t)(y * n + x) * 8; for (int c = 0; c < 4; c++) { uint16_t h = rt_f16_from_double(r[c]); o[c * 2] = (uint8_t)h; o[c * 2 + 1] = (uint8_t)(h >> 8); } }
        else { uint8_t *o = out + (size_t)(y * n + x) * 4; uint8_t v[4];
            for (int c = 0; c < 4; c++) { double t = fmin(fmax(r[c], 0.0), 1.0) * 255.0; if (fabs((t - floor(t)) - 0.5) < 1e-3) ties++; v[c] = (uint8_t)floor(t + 0.5); }
            if (bgra) { o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; o[3] = v[3]; } else memcpy(o, v, 4); }
    }
    if (near_ties) *near_ties = ties;
    return need;
}

/* ============================ T2b ring ============================ */
void rt_s3_ring_texture(uint8_t *out) {
    for (int y = 0; y < RT_S3_RING_N; y++) for (int x = 0; x < RT_S3_RING_N; x++) {
        double px = x + 0.5 - 12.0, py = y + 0.5 - 12.0, qx = fabs(px) - (6.0 - 4.0), qy = fabs(py) - (6.0 - 4.0);   /* rounded rect: half size 6, corner radius 4, centre (12,12) */
        double sd = hypot(fmax(qx, 0.0), fmax(qy, 0.0)) + fmin(fmax(qx, qy), 0.0) - 4.0;
        int a = sd <= 0 ? 0 : (int)floor(224.0 * fmax(0.0, 1.0 - sd / 6.0) + 0.5);
        if (x == 1 || x == 22 || y == 1 || y == 22) { if (x >= 1 && x <= 22 && y >= 1 && y <= 22) a = 221; }   /* square hairline frame, corners included (the "ideal" input) */
        uint8_t *o = out + (y * RT_S3_RING_N + x) * 4; o[0] = o[1] = o[2] = 0; o[3] = (uint8_t)a;
    }
}
int rt_s3_ring_quads(int bands, float *q) {
    static const float one[8] = { 4, 4, 28, 28, 0, 0, 24, 24 };
    static const float four[32] = { 4, 4, 28, 12, 0, 0, 24, 8,  4, 20, 28, 28, 0, 16, 24, 24,  4, 12, 12, 20, 0, 8, 8, 16,  20, 12, 28, 20, 16, 8, 24, 16 };
    if (!bands) { memcpy(q, one, sizeof one); return 1; }
    memcpy(q, four, sizeof four); return 4;
}
size_t rt_s3_ring_expect(int fmt, uint8_t *out, size_t cap) {
    int T = RT_S3_RING_T; size_t px = fmt == 2 ? 8 : 4, need = (size_t)T * T * px; if (cap < need || fmt < 0 || fmt > 2) return 0;
    uint8_t tex[RT_S3_RING_N * RT_S3_RING_N * 4]; rt_s3_ring_texture(tex);
    double bg = 21.0 / 255.0; if (fmt != 2) bg = 21.0 / 255.0;   /* the 8-bit clear value is exactly 21; the half clear value is half(21/255) */
    double bgs = fmt == 2 ? rt_f16_to_double(rt_f16_from_double(bg)) : bg;
    for (int y = 0; y < T; y++) for (int x = 0; x < T; x++) {
        double a = 0; int in = x >= 4 && x < 28 && y >= 4 && y < 28; if (in) a = tex[((y - 4) * RT_S3_RING_N + (x - 4)) * 4 + 3] / 255.0;
        double r[4] = { bgs * (1 - a), bgs * (1 - a), bgs * (1 - a), a + 1.0 * (1 - a) };   /* premultiplied source (0,0,0,a) ONE / ONE_MINUS_SRC_ALPHA over opaque background */
        uint8_t *o = out + (size_t)(y * T + x) * px;
        if (fmt == 2) { for (int c = 0; c < 4; c++) { uint16_t h = rt_f16_from_double(r[c]); o[c * 2] = (uint8_t)h; o[c * 2 + 1] = (uint8_t)(h >> 8); } }
        else { uint8_t v[4]; for (int c = 0; c < 4; c++) v[c] = (uint8_t)floor(fmin(fmax(r[c], 0), 1) * 255.0 + 0.5); if (fmt == 1) { o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; o[3] = v[3]; } else memcpy(o, v, 4); }
    }
    return need;
}

/* ============================ T4 clear and load/store ============================ */
static const char *CFN[8] = { "rgba8unorm", "bgra8unorm", "rgba8unorm_srgb", "rgb10a2unorm", "rgba16float", "r8unorm", "rg8unorm", "r32uint" };
static const int CBPP[8] = { 4, 4, 4, 4, 8, 1, 2, 4 };
int rt_s3_clear_fmt_count(void) { return 8; }
const char *rt_s3_clear_fmt_name(int f) { return CFN[f]; }
const char *rt_s3_clear_elem(int f) { return f == 4 ? "f16" : f == 3 || f == 7 ? "u32" : "u8"; }
int rt_s3_clear_bpp(int f) { return CBPP[f]; }
int rt_s3_clear_color_count(int f) { return f == 7 ? 5 : 6; }
void rt_s3_clear_color(int f, int k, double c[4]) {
    static const double fc[6][4] = { {0,0,0,0}, {1,1,1,1}, {0.25,0.75,0.125,1}, {0.1,0.2,0.3,0.4}, {1.5,-0.5,0.25,2}, {0.2,0.4,0.6,0.8} };
    static const double ic[5] = { 0, 1, 255, 65535, 4294967295.0 };
    if (f == 7) { c[0] = ic[k]; c[1] = c[2] = c[3] = 0; } else memcpy(c, fc[k], sizeof fc[k]);
}
static double srgb_enc(double l) { return l <= 0.0031308 ? 12.92 * l : 1.055 * pow(l, 1.0 / 2.4) - 0.055; }
static uint8_t u8r(double v) { v = fmin(fmax(v, 0.0), 1.0) * 255.0; return (uint8_t)floor(v + 0.5); }
static int tieish(double scaled) { double t = fmin(fmax(scaled, 0.0), 1e12); return fabs((t - floor(t)) - 0.5) < 1e-3; }
int rt_s3_clear_expect(int f, int k, uint8_t *px, int *cls, char tol[24]) {
    double c[4]; rt_s3_clear_color(f, k, c); int ties = 0, oor = 0;
    for (int i = 0; i < 4; i++) if (c[i] < 0 || c[i] > 1) oor = 1;
    strcpy(tol, "exact");
    switch (f) {
    case 0: case 1: case 2: {
        uint8_t v[4]; for (int i = 0; i < 4; i++) { v[i] = u8r(f == 2 && i < 3 ? srgb_enc(fmin(fmax(c[i], 0), 1)) : c[i]); if (f != 2 || i == 3) ties += tieish(c[i] * 255.0); }
        if (f == 1) { px[0] = v[2]; px[1] = v[1]; px[2] = v[0]; px[3] = v[3]; } else memcpy(px, v, 4);
        if (ties || f == 2) strcpy(tol, "lsb:1");
        *cls = (ties || oor || f == 2) ? RT_S3_OBSERVED : RT_S3_DOCUMENTED; return 4; }
    case 3: {
        uint32_t r[4]; const double sc[4] = { 1023, 1023, 1023, 3 };
        for (int i = 0; i < 4; i++) { double t = fmin(fmax(c[i], 0), 1) * sc[i]; r[i] = (uint32_t)floor(t + 0.5); ties += tieish(c[i] * sc[i]); }
        uint32_t w = r[0] | r[1] << 10 | r[2] << 20 | r[3] << 30; for (int i = 0; i < 4; i++) px[i] = (uint8_t)(w >> (8 * i));
        *cls = (ties || oor) ? RT_S3_OBSERVED : RT_S3_DOCUMENTED; return 4; }
    case 4: for (int i = 0; i < 4; i++) { uint16_t h = rt_f16_from_double(c[i]); px[i * 2] = (uint8_t)h; px[i * 2 + 1] = (uint8_t)(h >> 8); }
        strcpy(tol, "ulp:1"); *cls = RT_S3_OBSERVED; if (!oor) *cls = RT_S3_DOCUMENTED; return 8;   /* values outside 0..1 are kept by a float format; the double->half->hardware path may differ by one ulp */
    case 5: px[0] = u8r(c[0]); *cls = (tieish(c[0] * 255.0) || oor) ? RT_S3_OBSERVED : RT_S3_DOCUMENTED; if (tieish(c[0] * 255.0)) strcpy(tol, "lsb:1"); return 1;
    case 6: px[0] = u8r(c[0]); px[1] = u8r(c[1]); ties = tieish(c[0] * 255.0) + tieish(c[1] * 255.0); if (ties) strcpy(tol, "lsb:1");
        *cls = (ties || oor) ? RT_S3_OBSERVED : RT_S3_DOCUMENTED; return 2;
    default: { double v = fmin(fmax(c[0], 0.0), 4294967295.0); uint32_t u = (uint32_t)v; for (int i = 0; i < 4; i++) px[i] = (uint8_t)(u >> (8 * i)); *cls = RT_S3_OBSERVED; return 4; }   /* conversion of a double clear colour to an integer format: only integer-valued inputs are used */
    }
}
void rt_s3_ls_pattern(int which, uint8_t *o) {
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { uint8_t *p = o + (y * 8 + x) * 4;
        if (which == 0) { p[0] = (uint8_t)(x * 30 + 10); p[1] = (uint8_t)(y * 30 + 10); p[2] = 100; p[3] = 255; } else { p[0] = (uint8_t)(250 - x * 30); p[1] = 200; p[2] = (uint8_t)(y * 30 + 5); p[3] = 255; } }
}
int rt_s3_ls_class(int lm, int sm) { return (lm != 2 && sm == 0) ? RT_S3_DOCUMENTED : RT_S3_UNDEFINED; }
size_t rt_s3_ls_expect(int lm, int sm, int pat, uint8_t *out) {
    if (rt_s3_ls_class(lm, sm) == RT_S3_UNDEFINED) return 0;
    uint8_t p[256]; rt_s3_ls_pattern(pat, p);
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { uint8_t *o = out + (y * 8 + x) * 4;
        if (x >= 2 && x < 6 && y >= 2 && y < 6) { o[0] = 0; o[1] = 255; o[2] = 0; o[3] = 255; }   /* the covered 4x4 block: draw colour (0,1,0,1) */
        else if (lm == 0) { o[0] = 255; o[1] = 0; o[2] = 255; o[3] = 255; }                         /* clear colour (1,0,1,1) */
        else memcpy(o, p + (y * 8 + x) * 4, 4); }
    return 256;
}

/* ============================ T3 sampling ============================ */
static const char *SFN[5] = { "a8unorm", "r8unorm", "rg8unorm", "r16float", "rgba8unorm" };
static const int SBPP[5] = { 1, 1, 2, 2, 4 };
int rt_s3_sample_fmt_count(void) { return 5; }
const char *rt_s3_sample_fmt_name(int f) { return SFN[f]; }
int rt_s3_sample_bpp(int f) { return SBPP[f]; }
static int tv(int x, int y) { return 10 * (3 * x + 5 * y + 1); }
void rt_s3_sample_texels(int f, uint8_t *o) {
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) { int v = tv(x, y); uint8_t *p = o + (y * 4 + x) * SBPP[f];
        if (f <= 1) p[0] = (uint8_t)v; else if (f == 2) { p[0] = (uint8_t)v; p[1] = (uint8_t)(255 - v); }
        else if (f == 3) { uint16_t h = rt_f16_from_double(v / 32.0); p[0] = (uint8_t)h; p[1] = (uint8_t)(h >> 8); }
        else { p[0] = (uint8_t)v; p[1] = (uint8_t)(v + 1); p[2] = (uint8_t)(255 - v); p[3] = (uint8_t)(128 + 4 * x + y); } }
}
void rt_s3_sample_points(float *p) {
    static const float t[RT_S3_SMP_POINTS][2] = { {0.5f,0.5f},{3.5f,0.5f},{0.5f,3.5f},{3.5f,3.5f},{1.5f,2.5f}, {-1.5f,1.5f},{5.5f,1.5f},{1.5f,-1.5f},{1.5f,5.5f}, {-100.5f,1.5f},{100.5f,100.5f},
        {0,1.5f},{4,1.5f},{1.5f,0},{1.5f,4}, {0,0},{4,0},{0,4},{4,4}, {1.0f,1.5f} };
    memcpy(p, t, sizeof t);
}
int rt_s3_sample_point_inside(int i) { return i >= 0 && i < 5; }
static void decode(int f, int x, int y, double o[4]) {
    uint8_t t[16 * 4]; rt_s3_sample_texels(f, t); const uint8_t *p = t + (y * 4 + x) * SBPP[f]; double v = p[0] / 255.0;
    if (f == 0) { o[0] = o[1] = o[2] = 0; o[3] = v; } else if (f == 1) { o[0] = v; o[1] = o[2] = 0; o[3] = 1; } else if (f == 2) { o[0] = v; o[1] = p[1] / 255.0; o[2] = 0; o[3] = 1; }
    else if (f == 3) { o[0] = rt_f16_to_double((uint16_t)(p[0] | p[1] << 8)); o[1] = o[2] = 0; o[3] = 1; } else { o[0] = v; o[1] = p[1] / 255.0; o[2] = p[2] / 255.0; o[3] = p[3] / 255.0; }
}
static void fetch(int f, int x, int y, int addr, double o[4]) {
    if (x >= 0 && x < 4 && y >= 0 && y < 4) { decode(f, x, y, o); return; }
    o[0] = o[1] = o[2] = 0; o[3] = 0;
    if (addr == 0) o[3] = (f == 0 || f == 4) ? 0 : 1; else if (addr == 2) o[3] = 1; else if (addr == 3) o[0] = o[1] = o[2] = o[3] = 1;
}
void rt_s3_sample_expect(int f, int addr, int linear, float *out) {
    float pts[RT_S3_SMP_POINTS * 2]; rt_s3_sample_points(pts);
    for (int i = 0; i < RT_S3_SMP_POINTS; i++) {
        double u = pts[i * 2], v = pts[i * 2 + 1], r[4] = { 0, 0, 0, 0 };
        if (!linear) fetch(f, (int)floor(u), (int)floor(v), addr, r);
        else { double fu = u - 0.5, fv = v - 0.5; int x0 = (int)floor(fu), y0 = (int)floor(fv); double wx = fu - x0, wy = fv - y0;
            for (int dy = 0; dy < 2; dy++) for (int dx = 0; dx < 2; dx++) { double t[4], w = (dx ? wx : 1 - wx) * (dy ? wy : 1 - wy); fetch(f, x0 + dx, y0 + dy, addr, t); for (int c = 0; c < 4; c++) r[c] += w * t[c]; } }
        for (int c = 0; c < 4; c++) out[i * 4 + c] = (float)r[c];
    }
}
static const int VSW[11][4] = { {2,3,4,5}, {4,3,2,5}, {5,2,3,4}, {0,1,2,5}, {1,1,1,1}, {2,2,2,1}, {0,0,0,5}, {2,2,2,1}, {0,0,0,2}, {2,3,4,5}, {2,3,4,5} };
static const char *VNM[11] = { "rgba8-base", "rgba8-swz-bgra", "rgba8-swz-argb", "rgba8-swz-zero-one-r-a", "rgba8-swz-ones", "rgba8-swz-rrr1", "rgba8-swz-000a", "r8-swz-rrr1", "r8-swz-000r", "rgba8-view-bgra8", "rgba8-view-srgb" };
int rt_s3_view_count(void) { return 11; }
const char *rt_s3_view_name(int v) { return VNM[v]; }
int rt_s3_view_info(int v, int *bf, int *swz, int *kind) { if (v < 0 || v > 10) return -1; *bf = (v == 7 || v == 8) ? 1 : 4; for (int i = 0; i < 4; i++) swz[i] = VSW[v][i]; *kind = v == 9 ? 1 : v == 10 ? 2 : 0; return 0; }
void rt_s3_view_expect(int v, float *out) {
    static const int tx[5][2] = { {0,0}, {3,0}, {0,3}, {3,3}, {1,2} }; int bf, swz[4], kind; rt_s3_view_info(v, &bf, swz, &kind);
    for (int i = 0; i < 5; i++) {
        double b[4], s[6]; decode(bf, tx[i][0], tx[i][1], b);
        if (kind == 1) { double t = b[0]; b[0] = b[2]; b[2] = t; }
        if (kind == 2) for (int c = 0; c < 3; c++) b[c] = b[c] <= 0.04045 ? b[c] / 12.92 : pow((b[c] + 0.055) / 1.055, 2.4);
        s[0] = 0; s[1] = 1; s[2] = b[0]; s[3] = b[1]; s[4] = b[2]; s[5] = b[3];
        for (int c = 0; c < 4; c++) out[i * 4 + c] = (float)s[swz[c]];
    }
}

/* ============================ T2a coverage ============================ */
typedef struct { char id[64]; double vp[4]; int has_sc, sc[4]; float v[256]; int nv; } cov_t;
static void px2n(double px, double py, float *o) { o[0] = (float)(px / 8.0 - 1.0); o[1] = (float)(1.0 - py / 8.0); }
static void quad_ndc(cov_t *c, double x0, double y0, double x1, double y1) {   /* NDC rect -> two triangles; vertex order P0 P1 P2 | P1 P3 P2, diagonal P1-P2 internal */
    float *v = c->v + c->nv * 2; double P[4][2] = { {x0,y0}, {x1,y0}, {x0,y1}, {x1,y1} }; static const int ix[6] = { 0, 1, 2, 1, 3, 2 };
    for (int i = 0; i < 6; i++) { v[i * 2] = (float)P[ix[i]][0]; v[i * 2 + 1] = (float)P[ix[i]][1]; } c->nv += 6;
}
static void quad_px(cov_t *c, double x0, double y0, double x1, double y1) { double a[2], b[2]; float t[2]; px2n(x0, y0, t); a[0] = t[0]; a[1] = t[1]; px2n(x1, y1, t); b[0] = t[0]; b[1] = t[1]; quad_ndc(c, a[0], a[1], b[0], b[1]); }
static void tri_px(cov_t *c, double x0, double y0, double x1, double y1, double x2, double y2) { float *v = c->v + c->nv * 2; px2n(x0, y0, v); px2n(x1, y1, v + 2); px2n(x2, y2, v + 4); c->nv += 3; }
static void setid(cov_t *c, const char *s) { snprintf(c->id, sizeof c->id, "%s", s); }
#define COVN 31
static void cov_build(int i, cov_t *c) {
    memset(c, 0, sizeof *c); c->vp[2] = c->vp[3] = 16;
    #define VP(a, b, w, h) do { c->vp[0] = a; c->vp[1] = b; c->vp[2] = w; c->vp[3] = h; } while (0)
    #define SC(a, b, w, h) do { c->has_sc = 1; c->sc[0] = a; c->sc[1] = b; c->sc[2] = w; c->sc[3] = h; } while (0)
    switch (i) {
    case 0: setid(c, "vp-full"); quad_ndc(c, -1, -1, 1, 1); break;
    case 1: setid(c, "default-tl-quadrant"); quad_ndc(c, -1, 0, 0, 1); break;
    case 2: setid(c, "default-br-quadrant"); quad_ndc(c, 0, -1, 1, 0); break;
    case 3: setid(c, "vp-4-2-8x8-full"); VP(4, 2, 8, 8); quad_ndc(c, -1, -1, 1, 1); break;
    case 4: setid(c, "vp-4-2-8x8-tl"); VP(4, 2, 8, 8); quad_ndc(c, -1, 0, 0, 1); break;
    case 5: setid(c, "vp-6-9-8x6-br"); VP(6, 9, 8, 6); quad_ndc(c, 0, -1, 1, 0); break;
    case 6: setid(c, "vp-10-10-4x4-small"); VP(10, 10, 4, 4); quad_ndc(c, -0.5, -0.5, 0.5, 0.5); break;
    case 7: setid(c, "vp-4-2-8x8-sc-6-3-4x4"); VP(4, 2, 8, 8); SC(6, 3, 4, 4); quad_ndc(c, -1, -1, 1, 1); break;
    case 8: setid(c, "vp-full-sc-6-3-4x4"); SC(6, 3, 4, 4); quad_ndc(c, -1, -1, 1, 1); break;
    case 9: setid(c, "default-sc-6-3-4x4"); SC(6, 3, 4, 4); quad_ndc(c, -1, -1, 1, 1); break;
    case 10: setid(c, "vp-8-8-16x16-past"); VP(8, 8, 16, 16); quad_ndc(c, -1, -1, 1, 1); break;
    case 11: setid(c, "vp-8-8-16x16-past-tl"); VP(8, 8, 16, 16); quad_ndc(c, -1, 0, 0, 1); break;
    case 12: setid(c, "vp-neg-4-4-16x16"); VP(-4, -4, 16, 16); quad_ndc(c, -1, -1, 1, 1); break;
    case 13: setid(c, "vp-neg-4-4-16x16-br"); VP(-4, -4, 16, 16); quad_ndc(c, 0, -1, 1, 0); break;
    case 14: setid(c, "vp-frac-1.25-2.25-4x6"); VP(1.25, 2.25, 4, 6); quad_ndc(c, -1, -1, 1, 1); break;
    case 15: setid(c, "vp-frac-1.25-2.25-8.5x6-tl"); VP(1.25, 2.25, 8.5, 6); quad_ndc(c, -1, 0, 0, 1); break;
    case 16: setid(c, "vp-0-0-32x32-tl"); VP(0, 0, 32, 32); quad_ndc(c, -1, 0, 0, 1); break;
    case 17: setid(c, "vp-frac-2.5-2.5-8x8-edge-on-centre"); VP(2.5, 2.5, 8, 8); quad_ndc(c, -1, -1, 1, 1); break;
    case 18: setid(c, "sc-0-0-1x1"); SC(0, 0, 1, 1); quad_ndc(c, -1, -1, 1, 1); break;
    case 19: setid(c, "sc-15-15-1x1"); SC(15, 15, 1, 1); quad_ndc(c, -1, -1, 1, 1); break;
    case 20: setid(c, "sc-0-5-16x2"); SC(0, 5, 16, 2); quad_ndc(c, -1, -1, 1, 1); break;
    case 21: setid(c, "tie-left-edge-2.5"); quad_px(c, 2.5, 2, 12, 12); break;
    case 22: setid(c, "tie-right-edge-10.5"); quad_px(c, 2, 2, 10.5, 12); break;
    case 23: setid(c, "tie-top-edge-2.5"); quad_px(c, 2, 2.5, 12, 12); break;
    case 24: setid(c, "tie-bottom-edge-10.5"); quad_px(c, 2, 2, 12, 10.5); break;
    case 25: setid(c, "tie-diagonal-a"); tri_px(c, 0, 0, 16, 0, 0, 16); break;
    case 26: setid(c, "tie-diagonal-b"); tri_px(c, 0, 0, 16, 16, 0, 16); break;
    case 27: setid(c, "sweep-left-edge"); for (int k = 0; k < 13; k++) quad_px(c, 2 + (26 + k) / 64.0, k, 12, k + 1); break;
    case 28: setid(c, "sweep-right-edge"); for (int k = 0; k < 13; k++) quad_px(c, 0, k, 2 + (26 + k) / 64.0, k + 1); break;
    case 29: setid(c, "sweep-top-edge"); for (int k = 0; k < 13; k++) quad_px(c, k, 2 + (26 + k) / 64.0, k + 1, 12); break;
    default: setid(c, "sweep-bottom-edge"); for (int k = 0; k < 13; k++) quad_px(c, k, 0, k + 1, 2 + (26 + k) / 64.0); break;
    }
}
int rt_s3_cov_count(void) { return COVN; }
int rt_s3_cov_get(int i, char *id, double *vp, int *has_sc, int *sc, float *verts, int *nv) {
    cov_t c; if (i < 0 || i >= COVN) return -1;
    cov_build(i, &c); strcpy(id, c.id); memcpy(vp, c.vp, sizeof c.vp); *has_sc = c.has_sc; memcpy(sc, c.sc, sizeof c.sc); memcpy(verts, c.v, (size_t)c.nv * 2 * sizeof(float)); *nv = c.nv; return 0;
}
int rt_s3_cov_expect(int i, uint8_t *bm, int *tie_px) {
    cov_t c; if (i < 0 || i >= COVN) return -1;
    cov_build(i, &c); memset(bm, 0, 256);
    uint8_t tied[256]; memset(tied, 0, sizeof tied);
    int sx0 = 0, sy0 = 0, sx1 = 16, sy1 = 16;
    if (c.has_sc) { sx0 = c.sc[0]; sy0 = c.sc[1]; sx1 = c.sc[0] + c.sc[2]; sy1 = c.sc[1] + c.sc[3]; }
    if (sx0 < 0) sx0 = 0;
    if (sy0 < 0) sy0 = 0;
    if (sx1 > 16) sx1 = 16;
    if (sy1 > 16) sy1 = 16;
    for (int t = 0; t < c.nv / 3; t++) {
        double P[3][2];
        for (int k = 0; k < 3; k++) { P[k][0] = c.vp[0] + (c.v[(t * 3 + k) * 2] + 1.0) / 2.0 * c.vp[2]; P[k][1] = c.vp[1] + (1.0 - c.v[(t * 3 + k) * 2 + 1]) / 2.0 * c.vp[3]; }
        /* quads are emitted as (P0 P1 P2) (P1 P3 P2): the shared diagonal is edge 1 of the first and edge 2 of the second triangle; a lone triangle has no internal edge */
        int internal[3] = { 0, 0, 0 };
        if (c.nv != 3) internal[(t & 1) ? 2 : 1] = 1;
        double area = (P[1][0] - P[0][0]) * (P[2][1] - P[0][1]) - (P[1][1] - P[0][1]) * (P[2][0] - P[0][0]);
        if (area == 0) continue;
        double sg = area > 0 ? 1 : -1;
        for (int y = sy0; y < sy1; y++) for (int x = sx0; x < sx1; x++) {
            double px = x + 0.5, py = y + 0.5; int inside = 1, onedge = 0, outer = 0;
            for (int e = 0; e < 3; e++) {
                const double *a = P[e], *b = P[(e + 1) % 3];
                double w = sg * ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]));
                if (w < 0) { inside = 0; onedge = 0; outer = 0; break; }
                if (w == 0) {
                    double dx = sg * (b[0] - a[0]), dy = sg * (b[1] - a[1]);
                    int tl = dy < 0 || (dy == 0 && dx > 0);
                    if (!tl) inside = 0;
                    onedge = 1; if (!internal[e]) outer = 1;
                }
            }
            /* w >= 0 for every edge: the centre is inside or exactly on the triangle boundary; resolved by the top-left rule above */
            int geometric = 1;
            for (int e = 0; e < 3; e++) { const double *a = P[e], *b = P[(e + 1) % 3]; double w = sg * ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0])); if (w < 0) geometric = 0; }
            if (geometric && onedge && outer) tied[y * 16 + x] = 1;
            if (inside) bm[y * 16 + x] = 255;
        }
    }
    int ties = 0; for (int k = 0; k < 256; k++) ties += tied[k];
    if (tie_px) *tie_px = ties;
    return ties ? RT_S3_OBSERVED : RT_S3_DOCUMENTED;
}

/* ============================ T5 fb fetch ============================ */
void rt_s3_fbf_expect(int c1, uint32_t *o) { uint32_t v = 1; for (int i = 0; i < 64; i++) v = v * 3u + (uint32_t)(i + 1) + (c1 ? 7u : 0u); for (int k = 0; k < 64; k++) o[k] = v; }


/* ============================ priority batch P1-P6 ============================ */
static uint8_t s3p_u8(double v) { if (v != v) return 0; v = v < 0 ? 0 : v > 255 ? 255 : v; return (uint8_t)floor(v + 0.5); }
static void s3p_bt601(const uint8_t *in, uint8_t *out) {
    double y = in[0], cb = in[1] - 128.0, cr = in[2] - 128.0;
    out[0] = s3p_u8(y + 1.402 * cr); out[1] = s3p_u8(y - 0.344136 * cb - 0.714136 * cr); out[2] = s3p_u8(y + 1.772 * cb); out[3] = 255;
}
void rt_s3p_ycc_points(uint8_t *o) {
    static const uint8_t Y[5] = { 0, 16, 128, 235, 255 }, C[3] = { 0, 128, 255 };
    int k = 0; for (int a = 0; a < 5; a++) for (int b = 0; b < 3; b++) for (int c = 0; c < 3; c++) { o[k * 3] = Y[a]; o[k * 3 + 1] = C[b]; o[k * 3 + 2] = C[c]; k++; }
}
void rt_s3p_ycc_expect(const uint8_t *ycc, uint8_t *single, uint8_t *dbl) {
    for (int i = 0; i < RT_S3P_YCC_N; i++) { s3p_bt601(ycc + i * 3, single + i * 4); s3p_bt601(single + i * 4, dbl + i * 4); }
}
void rt_s3p_r32_texels(uint32_t v[16]) { for (int k = 0; k < 16; k++) v[k] = (0x3C00u + (uint32_t)k) | ((0x3800u + (uint32_t)k) << 16); }
void rt_s3p_sample_points(float *uv) {
    static const float P[RT_S3P_SMP_N * 2] = { 0.5f, 0.5f, -0.5f, 0.5f, -0.1f, 0.5f, 1.25f, 0.5f, 0.5f, -0.25f, 0.5f, 1.5f, 1.5f, 1.5f, -2.0f, -2.0f };
    memcpy(uv, P, sizeof P);
}
void rt_s3p_uniform_texel(uint8_t px[4]) { px[0] = 64; px[1] = 128; px[2] = 192; px[3] = 255; }
void rt_s3p_sample_expect(int addr, float *o) {
    uint8_t t[4]; rt_s3p_uniform_texel(t);
    for (int i = 0; i < RT_S3P_SMP_N; i++) {
        int inside = i == 0;   /* only point 0 lies inside [0,1]^2 */
        for (int c = 0; c < 4; c++) {
            float v = (float)t[c] / 255.0f;
            if (!inside && addr == 1) v = 0.0f;
            if (!inside && (addr == 2)) v = 0.0f;
            if (!inside && (addr == 3)) v = 1.0f;
            o[i * 4 + c] = v;
        }
    }
}
static void le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
void rt_s3p_boundary(int phase, uint8_t *o) {
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
        uint8_t *p = o + (y * 8 + x) * 16; uint32_t id = (uint32_t)(y * 8 + x);
        if (phase == 1 && x < 5 && y < 5) { le32(p, (uint32_t)x); le32(p + 4, (uint32_t)y); le32(p + 8, id); le32(p + 12, 0x00C0FFEEu); }
        else { le32(p, 0xA5A50000u | id); le32(p + 4, 0xA5A5A5A5u); le32(p + 8, 0x5A5A0000u | id); le32(p + 12, 0x0F0F0F0Fu); }
    }
}
void rt_s3p_mask8(uint8_t m[8]) { static const uint8_t M[8] = { 0, 32, 64, 96, 128, 160, 192, 255 }; memcpy(m, M, 8); }
void rt_s3p_blend_expect(int mode, uint8_t *o) {
    static const uint8_t BG[3] = { 20, 40, 220 }, COL[3] = { 200, 100, 50 };
    uint8_t m8[8]; rt_s3p_mask8(m8);
    for (int x = 0; x < 8; x++) {
        double a = m8[x] / 255.0;
        for (int c = 0; c < 3; c++) {
            double d = BG[c] / 255.0, s = COL[c] / 255.0;
            double r = mode == 1 ? s + d * (1.0 - a) : s * a + d * (1.0 - a);
            o[x * 4 + c] = s3p_u8(r * 255.0);
        }
        /* alpha: mode 0 and 1 use factor ONE for the source alpha: a + 1 * (1 - a) = 1; mode 2 uses SOURCE_ALPHA for it: a * a + 1 * (1 - a) */
        o[x * 4 + 3] = mode == 2 ? s3p_u8((a * a + (1.0 - a)) * 255.0) : 255;
    }
}

/* ============================ budget ============================ */
void rt_s3_plan(size_t *cases, size_t *bytes) {
    size_t nc = 0, nb = 0;
    for (int i = 0; i < 36; i++) { nc++; nb += 1024; nc++; nb += 512; if (rt_s3_blend_unorm_subset(i)) { nc++; nb += 1024; } }
    nc += 12; nb += 4 * (8192 + 4096 + 4096);
    for (int f = 0; f < 8; f++) for (int k = 0; k < rt_s3_clear_color_count(f); k++) { nc++; nb += (size_t)4 * CBPP[f]; }
    nc += 14; nb += 14 * 256;
    nc += 10 + 40 + 5 + 22; nb += 10 * 80 + 40 * 240 + 5 * 80 + 22 * 80;
    nc += COVN; nb += COVN * 256;
    nc += 6; nb += 6 * 256 + 512;
    nc += 2 + 2 + 2 + 1 + 5 + 3; nb += 2 * 80 + 2 * 180 + 2 * 180 + 1024 + 5 * 128 + 3 * 256;   /* priority batch P1-P6 (P2 skips are counted as cases) */
    *cases = nc; *bytes = nb + nc * 650;   /* raw (uncompressed) bytes: case data + manifest JSON (about 550 B per case) + hashes.txt line (about 110 B); the ZIP entries are deflated */
}
