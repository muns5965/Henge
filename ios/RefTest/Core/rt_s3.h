/* Henge Reference Test stage 3: plain-C part (no Apple APIs; built into the app and host-tested by tests/run_s3.sh with zlib-free gcc/clang under ASan/UBSan).
 * Holds (1) SHA-256, half-float conversion, (2) the manifest / hashes / capability JSON writer, (3) the comparison logic with tolerances,
 * (4) the case definitions and the expected values, each derived from the public Metal documentation's definitions in plain arithmetic, never from another GPU.
 * An expected value here is a CLAIM TO BE TESTED against the device, not a measurement. Class meaning: documented = a rule the public documentation states (mismatch is
 * informative about either the device or this file); observed-hardware = the documentation does not fix it, the device value is only recorded; undefined = documented as
 * undefined, never compared and never an expected value anywhere. Written fresh for this project (MIT). */
#ifndef RT_S3_H
#define RT_S3_H
#include <stddef.h>
#include <stdint.h>

enum { RT_S3_DOCUMENTED = 0, RT_S3_OBSERVED = 1, RT_S3_UNDEFINED = 2 };
const char *rt_s3_class_name(int cls);

/* ---- hashing and half floats ---- */
void rt_sha256_hex(const void *p, size_t n, char hex[65]);
uint16_t rt_f16_from_double(double v);          /* round to nearest even, overflow to inf at >= 65520 */
double rt_f16_to_double(uint16_t h);

/* ---- comparison: elem "u8" "f16" "u32" "f32" "bytes"; tol "exact" | "lsb:N" (u8) | "ulp:N" (f16) | "abs:X" (f32) ---- */
typedef struct { size_t n_elems, ndiff, first_diff; double max_diff; } rt_s3_cmp_t;
int rt_s3_compare(const uint8_t *a, const uint8_t *b, size_t nbytes, const char *elem, const char *tol, rt_s3_cmp_t *out);   /* 1 within tolerance, 0 not, -1 bad spec */

/* ---- manifest ---- */
typedef struct rt_s3_man rt_s3_man_t;
rt_s3_man_t *rt_s3_man_new(void);
void rt_s3_man_free(rt_s3_man_t *);
int rt_s3_man_set(rt_s3_man_t *, int capability, const char *key, const char *value, int raw);   /* raw != 0: value is a JSON literal (number/true/false) */
int rt_s3_man_add_compile(rt_s3_man_t *, const char *name, const char *src_sha256, const char *options, int ok, const char *error);
/* Adds a case; compares data with expected when class != undefined and expected != NULL. Returns the verdict: 1 match, 0 mismatch, -1 none (nothing compared), -9 refused
 * (bad/duplicate id, bad class). determinism: 1 two runs identical, 0 differ, -1 not run. */
int rt_s3_man_add_case(rt_s3_man_t *, const char *id, const char *test, int cls, const char *format, uint32_t w, uint32_t h, uint32_t bytes_per_row, const char *elem,
                       const char *tol, const char *file, const uint8_t *data, size_t n, const uint8_t *expected, size_t en, int determinism, const char *note);
int rt_s3_man_add_skipped(rt_s3_man_t *, const char *id, const char *test, int cls, const char *reason);
int rt_s3_man_case_count(const rt_s3_man_t *);
char *rt_s3_man_json(const rt_s3_man_t *);          /* malloc'd */
char *rt_s3_man_cap_json(const rt_s3_man_t *);      /* malloc'd: the capability record alone */
char *rt_s3_man_hashes(const rt_s3_man_t *);        /* malloc'd: "<sha256>  <file>" per stored case, sha256sum -c format */

/* ---- T1: blend (16x16 grid, pixel (x,y): destination colour D[x], source colour S[y]; mode 0 = unorm8 16x16, mode 1 = RGBA16F 8x8) ---- */
int rt_s3_blend_config_count(void);                                                  /* 36 */
int rt_s3_blend_config(int idx, int *src_factor, int *dst_factor, int *op);         /* MTLBlendFactor / MTLBlendOperation raw values; returns 0 ok */
int rt_s3_blend_unorm_subset(int idx);                                               /* 1: also run on BGRA8 */
void rt_s3_blend_color(float bc[4]);
int rt_s3_blend_grid(int mode);                                                      /* 16 or 8 */
void rt_s3_blend_tables(int mode, float *S, float *D);                               /* grid*4 floats each */
size_t rt_s3_blend_expect(int idx, int mode, int bgra, uint8_t *out, size_t cap, int *near_ties);   /* bytes written (unorm: 4 B/px, half: 8 B/px); 0 on error */

/* ---- T2b: ring replica, 32x32 target, 24x24 premultiplied RGBA8 shadow-ring texture placed at (4,4), background 21/255 opaque ---- */
#define RT_S3_RING_N 24
#define RT_S3_RING_T 32
void rt_s3_ring_texture(uint8_t *out);                                               /* 24*24*4 */
int rt_s3_ring_quads(int bands, float *q);                                           /* per quad 8 floats: pixel x0,y0,x1,y1, texel u0,v0,u1,v1; returns quad count */
size_t rt_s3_ring_expect(int fmt, uint8_t *out, size_t cap);                        /* fmt 0 RGBA8, 1 BGRA8, 2 RGBA16F; bytes written */

/* ---- T4: clear matrix and load/store ---- */
int rt_s3_clear_fmt_count(void);                                                     /* 8 */
const char *rt_s3_clear_fmt_name(int fmt);
const char *rt_s3_clear_elem(int fmt);
int rt_s3_clear_bpp(int fmt);
int rt_s3_clear_color_count(int fmt);
void rt_s3_clear_color(int fmt, int k, double c[4]);
/* expected bytes of ONE pixel; cls/tol/note set; returns bytes per pixel */
int rt_s3_clear_expect(int fmt, int k, uint8_t *px, int *cls, char tol[24]);
void rt_s3_ls_pattern(int which, uint8_t *out);                                      /* 8x8 RGBA8: 0 = P, 1 = Q */
size_t rt_s3_ls_expect(int loadmode, int storemode, int pat, uint8_t *out);          /* loadmode 0 clear 1 load 2 dontCare; storemode 0 store 1 dontCare; 0 = undefined, no expected value exists */
int rt_s3_ls_class(int loadmode, int storemode);

/* ---- T3: sampling (4x4 source texture, 20 points) ---- */
#define RT_S3_SMP_POINTS 20
int rt_s3_sample_fmt_count(void);                                                    /* 5: A8 R8 RG8 R16F RGBA8 */
const char *rt_s3_sample_fmt_name(int fmt);
int rt_s3_sample_bpp(int fmt);
void rt_s3_sample_texels(int fmt, uint8_t *out);                                     /* 16 texels */
void rt_s3_sample_points(float *pts);                                                /* texel units, 2 floats per point */
int rt_s3_sample_point_inside(int i);                                                /* 1 for points 0..4 */
void rt_s3_sample_expect(int fmt, int addr, int linear, float *out);                 /* addr 0 clampToZero 1 border transparentBlack 2 opaqueBlack 3 opaqueWhite; 20*4 floats */
int rt_s3_view_count(void);                                                          /* 11 */
const char *rt_s3_view_name(int v);
int rt_s3_view_info(int v, int *base_fmt, int *swz /*4 raw MTLTextureSwizzle*/, int *pixel_format_kind /*0 same 1 bgra8 2 rgba8 sRGB*/);
void rt_s3_view_expect(int v, float *out);                                           /* the first 5 points (inside), 4 floats each */

/* ---- T2a: coverage (16x16 target; bitmap of 0/255 bytes) ---- */
int rt_s3_cov_count(void);
/* id (cap 64), viewport vp[4], scissor sc[4] (valid when *has_sc), NDC triangle list verts (x,y pairs, cap 256 floats) */
int rt_s3_cov_get(int idx, char *id, double *vp, int *has_sc, int *sc, float *verts, int *nverts);
int rt_s3_cov_expect(int idx, uint8_t *bitmap256, int *tie_px);                      /* returns class (observed when a pixel centre lies exactly on an edge) */

/* ---- T5: framebuffer fetch order (8x8 R32Uint, 64 overlapping triangles, v = v*3 + tag) ---- */
void rt_s3_fbf_expect(int with_c1, uint32_t *out64);                                 /* with_c1: the multiple-target variant adds 7 per step */


/* ---- priority batch P1-P6 (docs/metal-stage3-priority.md). Expected values are CLAIMS from the stated equations, never measurements. ---- */
#define RT_S3P_YCC_N 45
void rt_s3p_ycc_points(uint8_t *ycc);                                                /* 45 x (Y, Cb, Cr) bytes: Y {0,16,128,235,255} x Cb {0,128,255} x Cr {0,128,255} */
void rt_s3p_ycc_expect(const uint8_t *ycc, uint8_t *single, uint8_t *dbl);           /* BT.601 full range, 45 x RGBA8 each; single = one conversion, dbl = the single output converted again */
void rt_s3p_r32_texels(uint32_t v[16]);                                              /* P1 r32Uint texels (also the control read) */
#define RT_S3P_SMP_N 8
void rt_s3p_sample_points(float *uv);                                                /* 8 x (u, v) normalised; point 0 inside, 1..7 outside the 4x4 texture */
void rt_s3p_uniform_texel(uint8_t px[4]);                                            /* P5 uniform rgba8 source: (64, 128, 192, 255) */
void rt_s3p_sample_expect(int addr, float *out);                                     /* addr 0 clampToEdge, 1 clampToZero, 2 border transparentBlack, 3 border opaqueWhite; 8 x RGBA float */
void rt_s3p_boundary(int phase, uint8_t *out);                                       /* P4 8x8 RGBA32Uint, 1024 bytes: phase 0 sentinel start state, phase 1 expected after a 5x5 dispatch */
void rt_s3p_mask8(uint8_t m[8]);                                                     /* P6 text-mask-like coverage: 0, 32, 64, 96, 128, 160, 192, 255 */
void rt_s3p_blend_expect(int mode, uint8_t *out);                                    /* P6, 8 pixels RGBA8. mode 0: premultiplied source, ONE / ONE_MINUS_SRC_ALPHA (rgb c*a + d*(1-a), alpha 1); mode 1: straight colour with ONE / ONE_MINUS_SRC_ALPHA (rgb c + d*(1-a)); mode 2: straight colour, SRC_ALPHA / ONE_MINUS_SRC_ALPHA (rgb as mode 0, alpha a*a + (1-a)) */

/* ---- size budget ---- */
void rt_s3_plan(size_t *cases, size_t *bytes);                                       /* planned case count and raw + ZIP overhead bytes */
#endif
