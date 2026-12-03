#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../host/g7_lat.h"
static int fails;
#define CHECK(n, c) do { int ok_ = (c); printf("%s %s\n", ok_ ? "PASS" : "FAIL", n); if (!ok_) fails++; } while (0)
int main(void) {
    HvLat l; char b[400]; hv_lat_init(&l);
    CHECK("no probe pending: a picture produces no line", hv_lat_frame(&l, 1.0, 100, b, sizeof b) == 0);
    CHECK("no inputs: no summary", hv_lat_summary(&l, b, sizeof b) == 0);
    hv_lat_input(&l, 10.0);
    CHECK("a picture 250 ms later gives one line with 250", hv_lat_frame(&l, 10.25, 100, b, sizeof b) == 1 && strstr(b, "input_accepted_to_new_picture_ms=250") && strstr(b, "publish_interval_ms=100"));
    CHECK("the probe is finished: the next picture gives nothing", hv_lat_frame(&l, 10.3, 100, b, sizeof b) == 0);
    hv_lat_input(&l, 20.0); hv_lat_input(&l, 20.1); hv_lat_input(&l, 20.2);
    CHECK("two inputs before a picture are coalesced and the first start stays", l.coalesced == 2 && hv_lat_frame(&l, 20.5, 33, b, sizeof b) == 1 && strstr(b, "ms=500"));
    hv_lat_input(&l, 30.0); hv_lat_frame(&l, 31.5, 100, b, sizeof b);
    CHECK("over_1s counts a 1500 ms sample", l.over_1s == 1);
    hv_lat_summary(&l, b, sizeof b);
    CHECK("summary: 5 inputs... measured 3, min 250, max 1500, median 500", l.inputs == 5 && strstr(b, "measured=3") && strstr(b, "min_ms=250") && strstr(b, "max_ms=1500") && strstr(b, "=500 "));
    hv_lat_input(&l, 40.0);
    hv_lat_summary(&l, b, sizeof b);
    CHECK("an input still waiting at the end is said so", strstr(b, "last_input_still_waiting=1") != NULL);
    HvLat z; hv_lat_init(&z); hv_lat_input(&z, 1.0); hv_lat_summary(&z, b, sizeof b);
    CHECK("inputs but no picture at all: measured=0 with the reason", strstr(b, "measured=0") && strstr(b, "did not change the screen"));
    HvLat m; hv_lat_init(&m); for (int i = 0; i < 100; i++) { hv_lat_input(&m, i); hv_lat_frame(&m, i + 0.1, 100, b, sizeof b); }
    CHECK("kept samples are bounded", m.nkeep == HV_LAT_KEEP && m.samples == 100);
    CHECK("a negative interval is clamped to 0", (hv_lat_input(&m, 500.0), hv_lat_frame(&m, 499.0, 100, b, sizeof b) == 1 && strstr(b, "ms=0 ")));
    printf(fails ? "G7LAT FAILED %d\n" : "G7LAT OK (0 failed)\n", fails);
    return fails != 0;
}
