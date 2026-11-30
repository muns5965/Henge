#ifndef HENGEVM_FRAME_AUTO_H
#define HENGEVM_FRAME_AUTO_H
/* D45 (platform-compat audit): continuous presentation of the picture to the Android app. Until now the full-resolution picture file (host/g7_frame_file.h) was written ONLY when the app
   sent a "frame" line (a button, or the optional 2-5 s auto-refresh checkbox), so a guest that drew a new frame stayed invisible until somebody asked. With --frame-file-auto-ms N the runner
   itself publishes the newest picture of the shared file every N ms, but only when its CONTENT changed since the last published one (the frame pump fills the shared file ten times a second
   even for an unchanged screen, so the sequence number says nothing; a hash of the pixels does). Pure policy + hash, no I/O, no clock of its own (the caller passes milliseconds), so a host
   test drives it. Default OFF (N = 0); only the Android clone runner parses the option, and only G7CloneBoot passes it. */
#include <stddef.h>
#include <stdint.h>

#define HV_FRAME_AUTO_MIN_MS 250u
#define HV_FRAME_AUTO_MAX_MS 60000u
/* a changed picture is published at the next due time; an UNCHANGED one is re-published after this long anyway, so a reader that started late (a new app launch) and a lost answer never wait for ever */
#define HV_FRAME_AUTO_KEEPALIVE_MS 10000u

typedef struct {
    uint32_t interval_ms;            /* 0 = off */
    int have;                        /* a picture has been published */
    uint64_t last_hash, last_ms;     /* of the last published picture */
    uint64_t next_ms;                /* the next time a look is due */
    uint32_t last_w, last_h;
    uint64_t checks, published, same, keepalive;   /* counters (log only) */
} HvFrameAuto;

/* 0 on success (ms is 0 = off, or in [MIN, MAX]); -1 for anything else (the caller refuses to start rather than guess). */
static inline int hv_frame_auto_init(HvFrameAuto *a, long ms) {
    for (size_t i = 0; i < sizeof *a; i++) ((uint8_t *)a)[i] = 0;
    if (ms == 0) return 0;
    if (ms < (long)HV_FRAME_AUTO_MIN_MS || ms > (long)HV_FRAME_AUTO_MAX_MS) return -1;
    a->interval_ms = (uint32_t)ms;
    return 0;
}

/* FNV-1a over the whole tightly packed BGRA picture, one 64-bit word at a time (plus the size, so a resize with equal bytes is still a change). Reads only; n bytes at px (n % 8 == 0 not required). */
static inline uint64_t hv_frame_hash(const uint8_t *px, uint32_t w, uint32_t h) {
    uint64_t x = 1469598103934665603ull ^ ((uint64_t)w << 32 | h);
    size_t n = (size_t)w * h * 4u, i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t v; __builtin_memcpy(&v, px + i, 8); x = (x ^ v) * 1099511628211ull; }
    for (; i < n; i++) x = (x ^ px[i]) * 1099511628211ull;
    return x;
}

/* Is it time to look at the picture at all (cheap: no pixels touched)? The first look is due at once. */
static inline int hv_frame_auto_due(const HvFrameAuto *a, uint64_t now_ms) {
    if (!a->interval_ms) return 0;
    if (!a->checks) return 1;
    return now_ms < a->next_ms - a->interval_ms ? 1 : now_ms >= a->next_ms;   /* a clock that went backwards by a whole interval: look now */
}

/* The picture is in hand: publish it? 1 = yes (the caller writes the file and then calls hv_frame_auto_published), 0 = no (same as the one on disk and not yet time for a keep-alive). */
static inline int hv_frame_auto_decide(HvFrameAuto *a, uint64_t now_ms, uint64_t hash, uint32_t w, uint32_t h) {
    a->checks++;
    a->next_ms = now_ms + a->interval_ms;
    if (!a->have || hash != a->last_hash || w != a->last_w || h != a->last_h) return 1;
    if (now_ms >= a->last_ms && now_ms - a->last_ms >= HV_FRAME_AUTO_KEEPALIVE_MS) { a->keepalive++; return 1; }
    a->same++;
    return 0;
}
static inline void hv_frame_auto_published(HvFrameAuto *a, uint64_t now_ms, uint64_t hash, uint32_t w, uint32_t h) {
    a->have = 1; a->last_hash = hash; a->last_ms = now_ms; a->last_w = w; a->last_h = h; a->published++;
}
/* The look found no picture to hand over (none yet, lock busy, read failed): the next look is one interval away, not every loop pass. */
static inline void hv_frame_auto_looked(HvFrameAuto *a, uint64_t now_ms) { a->checks++; a->next_ms = now_ms + a->interval_ms; }

#endif
