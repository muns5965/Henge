#ifndef HENGEVM_DISPLAY_MODE_H
#define HENGEVM_DISPLAY_MODE_H
/* Experimental display-mode choice for the clone runner (--mode WxH), default OFF (no option = the unchanged 1920x1080). Only the three listed 16:9 sizes are accepted; anything else
   (other sizes, trailing text, signs, zero, empty) is refused, so a typo can never put an arbitrary size in front of the guest. Pure, no I/O. The caller applies the result with
   hv_pvg_lite_set_mode() BEFORE the machine exists; this header decides nothing about the guest's own choice of logical resolution (that is not visible to the host). */
#include <stddef.h>
#include <stdint.h>

static const struct { const char *s; uint32_t w, h; } HV_DISPLAY_MODES[3] = { { "1920x1080", 1920u, 1080u }, { "1600x900", 1600u, 900u }, { "1280x720", 1280u, 720u } };

/* 1 and the outputs set when s is exactly one of the listed strings; otherwise 0 and the outputs untouched. */
static inline int hv_display_mode_parse(const char *s, uint32_t *w, uint32_t *h) {
    if (!s) return 0;
    for (size_t i = 0; i < 3; i++) {
        size_t k = 0; while (HV_DISPLAY_MODES[i].s[k] && s[k] == HV_DISPLAY_MODES[i].s[k]) k++;
        if (!HV_DISPLAY_MODES[i].s[k] && !s[k]) { if (w) *w = HV_DISPLAY_MODES[i].w; if (h) *h = HV_DISPLAY_MODES[i].h; return 1; }
    }
    return 0;
}
#endif
