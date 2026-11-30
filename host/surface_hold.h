#ifndef HENGEVM_SURFACE_HOLD_H
#define HENGEVM_SURFACE_HOLD_H
/* Hold the last non-black PVG surface.
   Why (logs of runs 1795959628507 / 1795969353071 / 1795970112184, exported PNGs): the Apple boot logo exists ONLY in the guest's PVG surface (the boot_args framebuffer holds just
   a 468x12 progress bar). After the GPU stops drawing (Uber exec hang, DEVICE_LOST) the guest keeps swapping to surfaces nothing ever drew into; their guest pages are zero, the surface
   reads all black, and hv_vm_boot_display() fell back to the bar-only boot framebuffer: the logo disappeared. With hold ON the last non-black surface stays on screen instead.
   Not a claim about the guest: a guest that really blanks its screen is shown as the old picture while hold is ON. Default OFF (hv_vm_set_hold_last_surface). Pure and testable here. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *px; size_t cap; uint32_t w, h; int valid; unsigned long held_frames, stored; } HvSurfaceHold;

/* A non-black surface was read: remember it (realloc'ed to fit). 0 ok, -1 out of memory (the old copy is kept). */
static inline int hv_surface_hold_store(HvSurfaceHold *s, const uint8_t *bgra, uint32_t w, uint32_t h) {
    size_t n = (size_t)w * h * 4u;
    if (!bgra || !w || !h) return -1;
    if (n > s->cap) { uint8_t *nb = (uint8_t *)realloc(s->px, n); if (!nb) return -1; s->px = nb; s->cap = n; }
    memcpy(s->px, bgra, n); s->w = w; s->h = h; s->valid = 1; s->stored++;
    return 0;
}
/* The surface is black now: the held picture, or NULL if none. */
static inline const uint8_t *hv_surface_hold_get(HvSurfaceHold *s, uint32_t *w, uint32_t *h) {
    if (!s->valid) return NULL;
    *w = s->w; *h = s->h; s->held_frames++;
    return s->px;
}
static inline void hv_surface_hold_free(HvSurfaceHold *s) { free(s->px); memset(s, 0, sizeof *s); }
#endif
