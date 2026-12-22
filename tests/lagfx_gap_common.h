/* Shared helpers of the lagfx gap regression tests (docs/research/gap-regression-tests.md): the library's own harness tests/arm64-mapped-unit.c (fake guest RAM, fake
 * mapper table, lavapipe, ARM64 protocol mode, the real command dispatcher) plus small drivers.  Include from ONE test file (the harness defines statics and main).
 * SPDX-License-Identifier: MIT */
#ifndef LAGFX_GAP_COMMON_H
#define LAGFX_GAP_COMMON_H
#include "protocol/resource_registry.h"
#include "protocol/state_ids.h"
#define main mapped_unit_main
#include "arm64-mapped-unit.c"
#undef main
extern int lagfx_a64_test_hook;

static int g_fail, g_gaps;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, m); g_fail++; } } while (0)
#define SURF_PAGES 4u
#define CANARY_BYTE(i) ((uint8_t)(0xc0u ^ ((i) * 37u)))
static const double green[4] = { 0, 1, 0, 1 }, blue[4] = { 0, 0, 1, 1 };

static unsigned g_resolver_calls;
static bool counting_resolver(void *c, lagfx_protocol_t *p, const lagfx_task_entry_t *t, uint32_t ref, const uint32_t e[3], lagfx_a64_pipeline_src_t *out) {
    g_resolver_calls++;
    return resolver(c, p, t, ref, e, out);
}
/* wb: "1" immediate, "swap" deferred to the display command; release_on: LAGFX_ARM64_MAPPED_RELEASE=1 */
static lagfx_protocol_t *start(const char *wb, bool release_on) {
    setenv("LAGFX_ARM64_EXEC", "1", 1);
    setenv("LAGFX_ARM64_MAPPED_WRITEBACK", wb, 1);
    if (release_on) setenv("LAGFX_ARM64_MAPPED_RELEASE", "1", 1); else unsetenv("LAGFX_ARM64_MAPPED_RELEASE");
    lagfx_protocol_t *p = mk();
    def_task(p, 1);
    build_objects(); surf_lists();
    g_resolver_calls = 0;
    lagfx_a64_exec_set_pipeline_resolver(p, counting_resolver, NULL);
    return p;
}
static void stop(lagfx_protocol_t *p) {
    lagfx_a64_test_hook = 0;
    lagfx_arm64_cq_shutdown(p, 0); lagfx_a64_exec_free(p); free(p);
    unsetenv("LAGFX_ARM64_MAPPED_WRITEBACK"); unsetenv("LAGFX_ARM64_MAPPED_RELEASE");
    g_remap_list = 0;
}
static uint8_t g_canary[SURF_PAGES << 14];
static void guest_reuses_pages(uint32_t pfn0) {   /* the guest freed the IOSurface; its allocator now keeps someone else's data in the pages (descriptor and page list untouched) */
    for (uint32_t i = 0; i < sizeof g_canary; i++) g_canary[i] = CANARY_BYTE(i);
    memcpy(g_mem + ((uint64_t)pfn0 << 14), g_canary, sizeof g_canary);
}
static uint64_t canary_diff_bytes(uint32_t pfn0) { uint64_t n = 0; const uint8_t *g = g_mem + ((uint64_t)pfn0 << 14); for (uint32_t i = 0; i < sizeof g_canary; i++) n += g[i] != g_canary[i]; return n; }
static void exec2(lagfx_protocol_t *p, uint32_t stamp, uint32_t ref, bool clear, const double c[4]) {
    const uint32_t res[1][2] = { { ref, 2 } };
    run_exec(p, stamp, ref, clear ? 2 : 1, c, false, res, 1, true);
}
static void op25(lagfx_protocol_t *p, uint32_t stamp, uint32_t task, uint32_t ref) { const uint32_t w[2] = { task, ref }; submit(p, 0x25, stamp, w, 2); lagfx_a64_res_test_flush(p); }
static void op28(lagfx_protocol_t *p, uint32_t stamp, uint32_t task, uint32_t tag, uint32_t size, uint32_t ref) { const uint32_t w[4] = { task, tag, size, ref }; submit(p, 0x28, stamp, w, 4); lagfx_a64_res_test_flush(p); }
/* like run_exec (render pass on `target`, resources REF_VB / REF_PIPE / res) but REF_VB carries `vb_flags` (the harness's run_exec fixes it to 1): 4 = write the buffer back to the task's VA */
static void run_exec_vb(lagfx_protocol_t *p, uint32_t stamp, uint32_t target, uint32_t vb_flags, const double clear[4]) {
    cb_reset(0); cb_pass(target, 1, clear); cb_render_common();
    const uint32_t len = cb_finish(0);
    uint32_t w[16], n = 0;
    w[n++] = 1; w[n++] = 2; w[n++] = 1;
    w[n++] = REF_VB; w[n++] = vb_flags; w[n++] = REF_PIPE; w[n++] = 0;
    uint64_t off = (uint64_t)VPN_CMD << 14, l = len; memcpy(w + n, &off, 8); n += 2; memcpy(w + n, &l, 8); n += 2;
    submit(p, 0x43, stamp, w, n);
}
static void display_and_idle(lagfx_protocol_t *p) {
    lagfx_a64_res_display_swap(p); lagfx_a64_res_present_idle(p);
    if (lagfx_a64_res_is_pending(p)) lagfx_a64_res_poll(p, 50);
}
static void verdict(const char *name, bool gap, const char *detail) {
    if (gap) g_gaps++;
    printf("RESULT %s: %s: %s\n", name, gap ? "DEMONSTRATED GAP" : "PASS", detail);
}
static void gap_teardown(void) {
    CHECK(lagfx_vk_validation_msg_count == 0, "no validation-layer messages");
    if (g_dev->vk->device != VK_NULL_HANDLE) {
        if (g_vs) vkDestroyShaderModule(g_dev->vk->device, g_vs, NULL);
        if (g_fs) vkDestroyShaderModule(g_dev->vk->device, g_fs, NULL);
    }
    lagfx_device_free(g_dev);
    free(g_mem);
}
static int gap_setup(void) {
    g_mem = calloc(1, MEM_SIZE);
    setenv("LAGFX_PRESENT_IDLE", "0", 1);
    g_dev = make_device();
    assert(g_dev);
    if (!g_dev->vk || !g_dev->vk->initialized) { puts("SKIP: no Vulkan device"); lagfx_device_free(g_dev); free(g_mem); return 77; }
    return 0;
}
#endif
