#include "../host/surface_hold.h"
#include <stdio.h>
static int fails;
#define CHECK(c, m) do { if (c) printf("PASS %s\n", m); else { printf("FAIL %s\n", m); fails++; } } while (0)
int main(void) {
    HvSurfaceHold s; memset(&s, 0, sizeof s); uint32_t w = 0, h = 0;
    CHECK(hv_surface_hold_get(&s, &w, &h) == NULL, "nothing held before any non-black frame");
    uint8_t a[4 * 4 * 4]; memset(a, 7, sizeof a);
    CHECK(hv_surface_hold_store(&s, a, 4, 4) == 0, "store 4x4");
    memset(a, 0, sizeof a);   /* the caller's buffer turns black: the held copy must be independent */
    const uint8_t *p = hv_surface_hold_get(&s, &w, &h);
    CHECK(p && w == 4 && h == 4 && p[0] == 7 && p[63] == 7, "held copy survives the source going black");
    uint8_t *big = calloc(1920 * 1080, 4); memset(big, 9, 1920 * 1080 * 4);
    CHECK(hv_surface_hold_store(&s, big, 1920, 1080) == 0, "a larger frame grows the copy");
    p = hv_surface_hold_get(&s, &w, &h); CHECK(p && w == 1920 && h == 1080 && p[1920 * 1080 * 4 - 1] == 9, "1080p held");
    CHECK(hv_surface_hold_store(&s, a, 4, 4) == 0 && (p = hv_surface_hold_get(&s, &w, &h)) && w == 4 && s.cap >= 1920u * 1080 * 4, "a smaller frame replaces it, capacity kept");
    CHECK(hv_surface_hold_store(&s, NULL, 4, 4) == -1 && hv_surface_hold_store(&s, a, 0, 4) == -1, "bad arguments refused, old copy kept");
    CHECK(s.stored == 3 && s.held_frames == 3, "counters");
    hv_surface_hold_free(&s); free(big);
    printf("%s test_surface_hold\n", fails ? "FAIL" : "PASS"); return fails != 0;
}
