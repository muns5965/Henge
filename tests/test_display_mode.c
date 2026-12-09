/* Host test: the experimental --mode choice of the clone runner (host/display_mode.h). Proves: the three listed 16:9 sizes parse to exactly their numbers; everything else is refused
   and leaves the outputs untouched (other sizes, other aspect, trailing text, leading space, sign, zero, uppercase X, empty, NULL). Does NOT prove anything about the guest's own choice
   of logical resolution or the (480,270) shift. */
#include "../host/display_mode.h"
#include <stdio.h>
static int fails;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)
static int ok(const char *s, uint32_t ew, uint32_t eh) { uint32_t w = 7, h = 9; int r = hv_display_mode_parse(s, &w, &h); return r == 1 && w == ew && h == eh; }
static int bad(const char *s) { uint32_t w = 7, h = 9; int r = hv_display_mode_parse(s, &w, &h); return r == 0 && w == 7 && h == 9; }
int main(void) {
    CHECK(ok("1920x1080", 1920, 1080), "1920x1080 accepted");
    CHECK(ok("1600x900", 1600, 900), "1600x900 accepted");
    CHECK(ok("1280x720", 1280, 720), "1280x720 accepted");
    const char *no[] = { "1024x768", "1920x1081", "1920x108", "1920x10800", "1920x1080 ", " 1920x1080", "1920x1080x", "+1920x1080", "0x0", "1920X1080", "1920*1080", "1920", "", "1280x721", "2560x1440" };
    for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++) CHECK(bad(no[i]), "refused \"%s\", outputs untouched", no[i]);
    CHECK(hv_display_mode_parse(NULL, NULL, NULL) == 0, "NULL refused");
    CHECK(hv_display_mode_parse("1280x720", NULL, NULL) == 1, "NULL outputs allowed for a valid mode");
    printf("%s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
    return fails ? 1 : 0;
}
