#ifndef HENGEVM_SCANOUT_HOOK_H
#define HENGEVM_SCANOUT_HOOK_H
/* Optional in-place filter on the scan-out picture that hv_vm_boot_display() hands to the screen / shared file (F3: the display gamma of libapplegfx-vulkan,
   lagfx_display_gamma_apply_bgra8). NULL by default: nothing changes. Only the lagfx glue (devices/pvg_lagfx.c, HV_WITH_LAGFX builds) sets it, and only when LAGFX_GAMMA_APPLY=1;
   the library's own gate checks the same variable again. The filter takes BGRA 8888 pixels and a pixel count and returns 1 (changed), 0 (nothing to do / identity / off), -1 (error, pixels untouched). */
#include <stddef.h>
#include <stdint.h>

typedef int (*HvScanoutFilter)(uint8_t *bgra, size_t npixels);

/* Applies `fn` to a w x h picture with the given row stride (bytes). One call for a tightly packed picture, one per row otherwise (a padded row's padding is never passed in).
   Returns 1 when any call changed pixels, -1 when any call failed, else 0. fn == NULL: 0 and nothing touched. */
static inline int hv_scanout_apply(HvScanoutFilter fn, uint8_t *px, uint32_t w, uint32_t h, uint32_t stride) {
    if (!fn || !px || !w || !h || stride < (uint64_t)w * 4) return 0;
    if (stride == w * 4u) return fn(px, (size_t)w * h);
    int any = 0, bad = 0;
    for (uint32_t y = 0; y < h; y++) { int r = fn(px + (size_t)y * stride, w); if (r > 0) any = 1; else if (r < 0) bad = 1; }
    return bad ? -1 : any;
}

#endif
