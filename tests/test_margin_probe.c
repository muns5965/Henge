/* Host unit test (NOT a device) for hv_margin_probe / hv_margin_line in devices/pvg_half.h: the raw RGhA margin probe used to see (R>0, A==0) pixels
   BEFORE hv_half_row_to_bgra forces A to 255. Expected counts are derived by hand from the stated rule on half BITS, not from the code under test.
   Build/run:  gcc -O1 -Wall -o /tmp/mp_t tests/test_margin_probe.c -lm && /tmp/mp_t ; rm -f /tmp/mp_t
   Checks use explicit if/exit, not assert(), so NDEBUG cannot remove them. Exit 0 = all pass. */
#include <math.h>
#include <stdio.h>
#include "../devices/pvg_half.h"

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

#define W 6
#define H 4
static uint16_t F[H][W][4];
static void px(int x, int y, uint16_t r, uint16_t g, uint16_t b, uint16_t a) { F[y][x][0] = r; F[y][x][1] = g; F[y][x][2] = b; F[y][x][3] = a; }

/* mutated predicates, for the mutation check only */
static int mut_count(int nan_is_pos, int negzero_is_nonzero, int *only) {
    int n = 0; *only = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        uint16_t r = F[y][x][0], g = F[y][x][1], b = F[y][x][2], a = F[y][x][3];
        int a0 = negzero_is_nonzero ? a == 0 : (a & 0x7fffu) == 0;
        int rp = !(r & 0x8000u) && (r & 0x7fffu) != 0 && (r & 0x7fffu) <= (nan_is_pos ? 0x7fffu : 0x7c00u);
        if (a0 && rp) { n++; if ((g & 0x7fffu) == 0 && (b & 0x7fffu) == 0) (*only)++; }
    }
    return n;
}

int main(void) {
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) px(x, y, 0, 0, 0, 0);
    px(0, 0, 0x3c00, 0, 0, 0);          /* 1.0, 0, 0, 0       : R>0, A==0, R-only          */
    px(5, 0, 0x3c00, 0x3800, 0, 0);     /* 1.0, 0.5, 0, 0     : R>0, A==0, NOT R-only      */
    px(2, 1, 0x7c00, 0, 0, 0x8000);     /* +Inf, 0, 0, -0     : R>0 (+Inf counts), A==-0 counts as zero, R-only */
    px(3, 1, 0x7e00, 0, 0, 0);          /* NaN R              : A==0 but R>0 is FALSE      */
    px(4, 2, 0xbc00, 0, 0, 0);          /* -1.0 R             : A==0 but R>0 is FALSE      */
    px(1, 3, 0x3c00, 0, 0, 0x3c00);     /* A = 1.0            : not A==0                   */
    px(5, 3, 0x0001, 0, 0, 0);          /* smallest subnormal : R>0, A==0, R-only          */
    HvMarginProbe m;
    CHECK(hv_margin_probe(W, H, F, W * 8, sizeof F, NULL, &m));
    /* hand count: 24 pixels, one has A=1.0 -> a0 = 23; R>0 && A==0: (0,0) (5,0) (2,1) (5,3) = 4; of those G==B==0: (0,0) (2,1) (5,3) = 3; bbox x 0..5, y 0..3 */
    CHECK(m.a0 == 23); CHECK(m.r_gt0_a0 == 4); CHECK(m.r_only_a0 == 3);
    /* alpha-independent stats, hand count: R>=1: (0,0) (5,0) (2,1)inf (1,3) = 4; R>1: inf = 1; R-dominant: those 4 + (5,3) subnormal = 5; NaN R: (3,1); Inf R: (2,1); no alpha in (0, 0.5/255) */
    CHECK(m.r_sat == 4 && m.r_gt1 == 1 && m.r_dom == 5 && m.a_tiny == 0 && m.nan_c[0] == 1 && m.inf_c[0] == 1 && m.nan_c[3] == 0);
    CHECK(m.minx == 0 && m.miny == 0 && m.maxx == 5 && m.maxy == 3);
    /* the eight raw samples: TL TR BL BR, top mid (x=3,y=0), bottom mid (3,3), left mid (0,2), right mid (5,2) */
    CHECK(m.px[0].x == 0 && m.px[0].y == 0 && m.px[0].v[0] == 0x3c00 && m.px[0].v[3] == 0);
    CHECK(m.px[1].x == 5 && m.px[1].y == 0 && m.px[1].v[0] == 0x3c00 && m.px[1].v[1] == 0x3800);
    CHECK(m.px[2].x == 0 && m.px[2].y == 3 && m.px[2].v[0] == 0);
    CHECK(m.px[3].x == 5 && m.px[3].y == 3 && m.px[3].v[0] == 0x0001);
    CHECK(m.px[4].x == 3 && m.px[4].y == 0); CHECK(m.px[5].x == 3 && m.px[5].y == 3);
    CHECK(m.px[6].x == 0 && m.px[6].y == 2); CHECK(m.px[7].x == 5 && m.px[7].y == 2);
    /* a sub-rect (x 1..3, y 1..2 = 6 pixels): all six have A==0 ((3,1) NaN R included); only (2,1) is R>0; bbox 2,1-2,1 */
    uint32_t rc[4] = { 1, 1, 3, 2 };
    CHECK(hv_margin_probe(W, H, F, W * 8, sizeof F, rc, &m));
    CHECK(m.a0 == 6 && m.r_gt0_a0 == 1 && m.r_only_a0 == 1 && m.minx == 2 && m.miny == 1 && m.maxx == 2 && m.maxy == 1);
    CHECK(m.rx == 1 && m.ry == 1 && m.rw == 3 && m.rh == 2);
    CHECK(m.r_sat == 1 && m.r_gt1 == 1 && m.r_dom == 1 && m.nan_c[0] == 1 && m.inf_c[0] == 1);
    /* a rect larger than the surface is clipped; a rect outside it fails */
    uint32_t big[4] = { 4, 2, 100, 100 };
    CHECK(hv_margin_probe(W, H, F, W * 8, sizeof F, big, &m) && m.rw == 2 && m.rh == 2);
    uint32_t out[4] = { 6, 0, 1, 1 };
    CHECK(!hv_margin_probe(W, H, F, W * 8, sizeof F, out, &m));
    CHECK(!hv_margin_probe(W, H, F, 7 * 8 - 9, sizeof F, NULL, &m));   /* row pitch smaller than a row */
    /* a pitch larger than the row (padding) reads the right pixels */
    static uint16_t P[H][W + 2][4];
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int c = 0; c < 4; c++) P[y][x][c] = F[y][x][c];
    for (int y = 0; y < H; y++) for (int x = W; x < W + 2; x++) { P[y][x][0] = 0x3c00; P[y][x][3] = 0; }   /* padding that WOULD count if read */
    CHECK(hv_margin_probe(W, H, P, (W + 2) * 8, sizeof P, NULL, &m) && m.r_gt0_a0 == 4 && m.a0 == 23);
    /* the log line */
    char line[1024]; HvMarginProbe full; hv_margin_probe(W, H, F, W * 8, sizeof F, NULL, &full);
    hv_margin_line(&full, "capture", 7, 9, 3, 0xabcdull, line, sizeof line);
    CHECK(strstr(line, "g7-margin-probe: path=capture frame=7 swap=9 mapping=3 page_hash=000000000000abcd surface=6x4 rect=0,0,6,4 a0=23 r_gt0_a0=4 r_only_a0=3 r_sat=4 r_gt1=1 r_dom=5 a_tiny=0 nan=1/0/0/0 inf=1/0/0/0 bbox=0,0-5,3 px0=(0,0):3c00,0000,0000,0000 px1=(5,0):3c00,3800,0000,0000"));
    /* buffer length contract: one byte short is refused, the exact size accepted */
    CHECK(!hv_margin_probe(W, H, F, W * 8, sizeof F - 1, NULL, &m));
    CHECK(hv_margin_probe(W, H, F, W * 8, sizeof F, NULL, &m));
    /* SHARED VECTORS with libapplegfx-vulkan tests/arm64-capture-unit.c (test_margin_probe): the same 5 raw pixels and the same expected numbers, so the two implementations cannot drift apart */
    {
        uint16_t t5[5][4] = { { 0x3c00, 0, 0, 0x1000 }, { 0x3c00, 0x2e66, 0x2e66, 0x3c00 }, { 0x7e00, 0, 0, 0 }, { 0x4000, 0, 0, 0 }, { 0x7c00, 0, 0, 0 } };
        CHECK(hv_margin_probe(5, 1, t5, 40, sizeof t5, NULL, &m));
        CHECK(m.a0 == 3 && m.r_gt0_a0 == 2 && m.r_only_a0 == 2);
        CHECK(m.r_sat == 4 && m.r_gt1 == 2 && m.r_dom == 4 && m.a_tiny == 1 && m.nan_c[0] == 1 && m.inf_c[0] == 1);
    }
    /* integer overflow: (h-1)*pitch + w*8 wraps to 0x18 for h=3, pitch=0x8000000000000008; the old multiplication form would accept a 64-byte buffer here */
    {
        uint16_t one[4] = { 0, 0, 0, 0 };
        CHECK(!hv_margin_probe(1, 3, one, 0x8000000000000008ull, 64, NULL, &m));
        CHECK(!hv_margin_probe(1, 0x80000001u, one, 0x20000000ull * 8u, 64, NULL, &m));
    }
    /* log-filter signature: the frames the old r_gt0_a0-only filter could not tell apart now differ */
    {
        static uint16_t clean[8][4], red[8][4], nanf[8][4];
        for (int i = 0; i < 8; i++) { clean[i][3] = 0x3c00; red[i][3] = 0x3c00; nanf[i][3] = 0x3c00; red[i][0] = 0x3c00; nanf[i][1] = 0x7e00; }   /* A=1 everywhere: r_gt0_a0 == 0 in all three */
        HvMarginProbe a, b, c;
        CHECK(hv_margin_probe(8, 1, clean, 64, sizeof clean, NULL, &a) && hv_margin_probe(8, 1, red, 64, sizeof red, NULL, &b) && hv_margin_probe(8, 1, nanf, 64, sizeof nanf, NULL, &c));
        CHECK(a.r_gt0_a0 == 0 && b.r_gt0_a0 == 0 && c.r_gt0_a0 == 0);
        CHECK(hv_margin_sig(&a) != hv_margin_sig(&b) && hv_margin_sig(&a) != hv_margin_sig(&c) && hv_margin_sig(&b) != hv_margin_sig(&c));
        CHECK(b.r_sat == 8 && c.nan_c[1] == 8 && a.r_sat == 0);
        HvMarginProbe d, e;
        red[0][0] = 0; CHECK(hv_margin_probe(8, 1, red, 64, sizeof red, NULL, &d));            /* 7 red pixels: bucket 3 */
        red[1][0] = red[2][0] = red[3][0] = 0; CHECK(hv_margin_probe(8, 1, red, 64, sizeof red, NULL, &e));   /* 4 red pixels: bucket 3, 8 pixels is bucket 4 */
        CHECK(hv_margin_sig(&d) == hv_margin_sig(&e) && hv_margin_sig(&d) != hv_margin_sig(&b));   /* same order of magnitude = no log spam; a factor 2 jump = logged */
    }
    /* MUTATION CHECK: a probe that counts NaN as R>0, or that treats -0 alpha as non-zero, gives a different answer on this frame, so the table above would fail it */
    int only;
    CHECK(mut_count(1, 0, &only) == 5);      /* NaN counted: 4 -> 5 */
    CHECK(mut_count(0, 1, &only) == 3);      /* -0 alpha not zero: (2,1) lost: 4 -> 3 */
    CHECK(mut_count(0, 0, &only) == 4 && only == 3);   /* the real rule */
    printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_n, g_fail);
    return g_fail ? 1 : 0;
}
