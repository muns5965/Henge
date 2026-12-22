#ifndef HENGEVM_PVG_LAGFX_H
#define HENGEVM_PVG_LAGFX_H

#include <stddef.h>
#include <stdint.h>

#include "gicv3.h"
#include "hv_wbguard.h"
#include "pvg_lagfx_perf.h"

/* S7 of docs/gpu-research/implementation-plan.md, first part: the glue between Henge's machine (guest memory, interrupt) and
   libapplegfx-vulkan's device (lagfx_device_t). libapplegfx-vulkan reads the same register layout as devices/pvg_lite.c (primary ring
   doorbell +0x1008, status +0x1018, channel doorbell +0x1020, +0x122c), so it takes over the whole "gfx" MMIO window rather than being a
   HvPvgBackend behind pvg_lite's own command decoder.

   NOT built into anything yet: no Makefile, CMake file or workflow lists devices/pvg_lagfx.c, and pvg_lite.c does not call it. It is
   compiled only with -DHV_WITH_LAGFX and the library's headers on the include path (see docs/gpu-research/s7-integration-design.md). */
typedef struct HvPvgLagfx HvPvgLagfx;

/* NULL if the library refuses (no Vulkan, no device, out of memory); *why then holds a short text (static storage, may be NULL). */
HvPvgLagfx *hv_pvg_lagfx_create(HvMachine *m, HvGic *gic, int gfx_irq, const char **why);
void hv_pvg_lagfx_destroy(HvPvgLagfx *g);
/* The gfx window (offset from its base). Same shape as the handlers in pvg_lite.c. */
uint64_t hv_pvg_lagfx_read(HvPvgLagfx *g, uint64_t off);
void hv_pvg_lagfx_signal_display(HvPvgLagfx *g, uint32_t bits);   /* display cause bits of MMIO +0x1014 (the library owns that window) */
void hv_pvg_lagfx_write(HvPvgLagfx *g, uint64_t off, uint64_t value);
/* Root ring pointers as the library holds them. Diagnostics only: reads nothing from the guest and runs no ring. */
void hv_pvg_lagfx_poll(HvPvgLagfx *g);
void hv_pvg_lagfx_root_ptrs(HvPvgLagfx *g, uint32_t *wp, uint32_t *rp);
/* Where the library's Display ops (1/2/8) go: raw command words and byte length, 4-byte aligned. Set once, before the guest runs. */
void hv_pvg_lagfx_set_surface_hook(HvPvgLagfx *g, const uint8_t *(*hook)(void *opaque, uint32_t mapping), void *opaque);
void hv_pvg_lagfx_set_display_hook(HvPvgLagfx *g, void (*hook)(void *opaque, const uint32_t *cmd, uint32_t len), void *opaque);

/* The library's own lock (lagfx_mu) and the narrowing hooks, see the "Lock order" comment in pvg_lagfx.c. hv_pvg_lagfx_poll takes lagfx_mu with TRYLOCK only (never waits; an owed poll is
   paid by the next lock holder or the next tick). set_wbguard: the frame pump's snapshot guard (core/hv_wbguard.h), written by the write_memory callback. set_lost_hook: called once,
   from the first tick after the GPU is latched lost. lockstat: one "g7-lagfx-mu:" line (returns its length). destroy waits (bounded) for threads inside, then frees the device. */
void hv_pvg_lagfx_set_wbguard(HvPvgLagfx *g, HvWbGuard *wbg);
void hv_pvg_lagfx_set_lost_hook(HvPvgLagfx *g, void (*hook)(void *opaque), void *opaque);
int hv_pvg_lagfx_lost_seen(HvPvgLagfx *g);
size_t hv_pvg_lagfx_lockstat(HvPvgLagfx *g, char *out, size_t cap);
/* The library's performance snapshot (lagfx_device_perf_snapshot) in Henge types. NO lock (not lagfx_mu, not dev_mu): the library reads relaxed counters, so this returns at once even while a drain waits for a fence.
   Returns 0 live, 1 the reading captured by hv_pvg_lagfx_destroy just before the device was freed, -1 nothing (older library without the symbol, no device, NULL). *out is untouched on -1. */
int hv_pvg_lagfx_perf(HvPvgLagfx *g, HvPvgLagfxPerf *out);
/* The write-back audit summary (one JSON object) into buf: bytes written (without the NUL), 0 when unavailable (older library, no ARM64 protocol, cap too small). After the device is destroyed: the summary captured at teardown. Lock-free. */
size_t hv_pvg_lagfx_wb_audit_json(HvPvgLagfx *g, char *buf, size_t cap);
/* Mapper ring events (pvg_lite.c do_mapper). hv_pvg_lagfx_mapper_wanted: bit 0 = the write-shadow ledger is on (LAGFX_ARM64_WRITE_SHADOW=1), bit 1 = op 2 is forwarded to the library
   (LAGFX_ARM64_MAPPED_RELEASE=1); both default off = 0, and pvg_lite.c then reads nothing. hv_pvg_lagfx_mapper_event: op 1 (map) / op 2 (unmap) of mapping `id`; list_gpa / alloc / first_offset: the descriptor
   slot as it reads now (list_gpa 0: not readable). wshadow_print: new ledger lines to stdout (the runner's log), `final` at the end; nothing with the ledger off. */
uint32_t hv_pvg_lagfx_mapper_wanted(HvPvgLagfx *g);
void hv_pvg_lagfx_mapper_event(HvPvgLagfx *g, int op, uint32_t id, uint64_t list_gpa, uint64_t alloc, uint32_t first_offset);
void hv_pvg_lagfx_wshadow_print(HvPvgLagfx *g, int final);

#endif
