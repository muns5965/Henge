#ifndef HENGEVM_DISPLAY_SELECT_H
#define HENGEVM_DISPLAY_SELECT_H
/* The picture hv_vm_boot_display() hands out once the PVG surface has been read (or not): host/display_policy.h decides, this applies it to real buffers
   (black test, scan-out filter exactly once, hold store / get, boot framebuffer callback). Split out of host/vm.c so the whole selection, pixels included, is testable without a machine. */
#include <stddef.h>
#include <stdint.h>
#include "display_policy.h"
#include "surface_hold.h"
#include "scanout_hook.h"
typedef enum { HV_DS_NONE = 0, HV_DS_BOOT, HV_DS_PVG, HV_DS_PVG_BLACK, HV_DS_HELD, HV_DS_KEEP } HvDsKind;
typedef struct { const uint8_t *px; uint32_t w, h, stride; HvDsKind kind; int changed; } HvDsPic;
typedef struct {
    HvDisplayPolicy *pol; HvSurfaceHold *hold; int hold_on, gpu_lost;
    int surf_ok; uint8_t *surf; uint32_t sw, sh; unsigned long long gen, now_ms, epoch;   /* surf: BGRA, 8-byte aligned (malloc), tight rows; untouched unless shown non-black with a filter */
    HvScanoutFilter filter;
    int (*boot)(void *ctx, HvDsPic *out); void *ctx;   /* fills px/w/h/stride, 0 = a boot framebuffer exists */
} HvDsIn;
static inline int hv_ds_all_black(const uint8_t *px, uint32_t w, uint32_t h) {
    const uint64_t *q = (const uint64_t *)(const void *)px;
    size_t n = (size_t)w * h / 2;
    for (size_t i = 0; i < n; i++) if (q[i] & 0x00ffffff00ffffffull) return 0;
    if (((size_t)w * h) & 1) { uint32_t last = ((const uint32_t *)(const void *)px)[(size_t)w * h - 1]; if (last & 0x00ffffffu) return 0; }
    return 1;
}
/* 0 = *out is a picture to show; -1 = nothing new to show (out->kind HV_DS_KEEP: keep the screen as it is; HV_DS_NONE: there is no picture at all). */
static inline int hv_display_select(const HvDsIn *in, HvDsPic *out) {
    int black = in->surf_ok ? hv_ds_all_black(in->surf, in->sw, in->sh) : 0;
    HvDpIn di = { .surf_ok = in->surf_ok, .surf_black = black, .hold_on = in->hold_on, .hold_have = in->hold ? in->hold->valid : 0, .gpu_lost = in->gpu_lost, .gen = in->gen, .now_ms = in->now_ms, .epoch = in->epoch };
    HvDpShow show = hv_dp_decide(in->pol, &di, &out->changed);
    out->px = NULL; out->w = out->h = out->stride = 0; out->kind = HV_DS_NONE;
    if (show == HV_DP_SHOW_PVG) {
        if (!black) {
            if (in->filter) (void)hv_scanout_apply(in->filter, in->surf, in->sw, in->sh, in->sw * 4);   /* the black test ran on the raw picture; the held copy is stored already filtered: filtered exactly once */
            if (in->hold_on && in->hold) (void)hv_surface_hold_store(in->hold, in->surf, in->sw, in->sh);
        }
        out->px = in->surf; out->w = in->sw; out->h = in->sh; out->stride = in->sw * 4; out->kind = black ? HV_DS_PVG_BLACK : HV_DS_PVG;
        return 0;
    }
    if (show == HV_DP_SHOW_HELD) {
        uint32_t hw, hh; const uint8_t *hp = hv_surface_hold_get(in->hold, &hw, &hh);
        if (hp) { out->px = hp; out->w = hw; out->h = hh; out->stride = hw * 4; out->kind = HV_DS_HELD; return 0; }
    }
    if (show == HV_DP_SHOW_KEEP) { out->kind = HV_DS_KEEP; return -1; }
    if (in->boot && in->boot(in->ctx, out) == 0) { out->kind = HV_DS_BOOT; return 0; }
    if (in->surf_ok) { out->px = in->surf; out->w = in->sw; out->h = in->sh; out->stride = in->sw * 4; out->kind = HV_DS_PVG_BLACK; return 0; }   /* no boot framebuffer: the black surface is the only picture */
    return -1;
}
#endif
