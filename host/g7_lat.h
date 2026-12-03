/* G7 input-to-picture latency, measured inside the runner (header only, no I/O). One probe at a time: when an "inject" command is accepted the clock starts; the first NEW picture the
   runner publishes after that stops it. What this number IS: the time from "the runner accepted the input" to "the next picture the guest changed was copied to the shared file". It includes
   the wait for the next publish tick (up to the publish interval), the guest's own reaction, and the PVG surface path. What it is NOT: the time from the finger (the app's touch handling and
   the pipe to the runner are before the start), the time the app needs to show the file (after the stop), and the picture may have changed for an unrelated reason (a clock, an animation),
   which makes the sample too SHORT, never too long. A second input before a picture arrives restarts nothing: it is counted as "coalesced" and the first start stays. */
#ifndef HV_G7_LAT_H
#define HV_G7_LAT_H
#include <stdio.h>

#define HV_LAT_KEEP 24   /* samples kept for the percentile line (the first ones; a long run is bounded) */

typedef struct {
    int pending; double t0;
    unsigned inputs, coalesced, samples;
    double sum, max, min, keep[HV_LAT_KEEP]; unsigned nkeep;
    unsigned over_1s;   /* samples slower than one second */
} HvLat;

static inline void hv_lat_init(HvLat *l) { *l = (HvLat){0}; }
static inline void hv_lat_input(HvLat *l, double t) { l->inputs++; if (l->pending) { l->coalesced++; return; } l->pending = 1; l->t0 = t; }
/* Call when a NEW picture was published at time t. Returns 1 and writes one "g7-lat:" line when a probe was pending. */
static inline int hv_lat_frame(HvLat *l, double t, unsigned publish_ms, char *line, size_t cap) {
    if (!l->pending) return 0;
    double ms = (t - l->t0) * 1000.0; if (ms < 0) ms = 0;
    l->pending = 0; l->samples++; l->sum += ms; if (l->samples == 1 || ms > l->max) l->max = ms; if (l->samples == 1 || ms < l->min) l->min = ms;
    if (ms > 1000.0) l->over_1s++;
    if (l->nkeep < HV_LAT_KEEP) l->keep[l->nkeep++] = ms;
    if (line && cap) snprintf(line, cap, "g7-lat: input_accepted_to_new_picture_ms=%.0f publish_interval_ms=%u sample=%u (accepted-by-runner to first new picture in the shared file; not finger-to-eye)\n", ms, publish_ms, l->samples);
    return 1;
}
/* One summary line; returns the length (0 when nothing was measured). Median and max over the kept samples. */
static inline int hv_lat_summary(const HvLat *l, char *line, size_t cap) {
    if (!l->inputs) return 0;
    if (!l->samples) return snprintf(line, cap, "g7-lat-summary: inputs=%u measured=0 (no new picture followed any input within the run: the guest did not change the screen, or the picture path stalled)%s\n", l->inputs, l->pending ? " last_input_still_waiting=1" : "");
    double k[HV_LAT_KEEP]; unsigned n = l->nkeep; for (unsigned i = 0; i < n; i++) k[i] = l->keep[i];
    for (unsigned i = 1; i < n; i++) { double v = k[i]; unsigned j = i; while (j && k[j - 1] > v) { k[j] = k[j - 1]; j--; } k[j] = v; }
    double med = n % 2 ? k[n / 2] : (k[n / 2 - 1] + k[n / 2]) / 2;
    return snprintf(line, cap, "g7-lat-summary: inputs=%u measured=%u coalesced=%u min_ms=%.0f median_ms(first %u)=%.0f mean_ms=%.0f max_ms=%.0f over_1s=%u%s\n", l->inputs, l->samples, l->coalesced, l->min, n, med, l->sum / l->samples, l->max, l->over_1s, l->pending ? " last_input_still_waiting=1" : "");
}
#endif
