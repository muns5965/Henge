/* KNOWN-GAP (docs/research/gap-regression-tests.md, X2c lagfx_0x25_forgets_render_objects, compute kernel cache): after 0x25 {task, ref} of a compute pipeline ref, is the cached compute
 * kernel (lagfx_a64_cmp, keyed per task / ref) dropped, so the next dispatch re-resolves?  Harness and fixture as tests/arm64-drop-operand-compute-unit.c (real VTMTS compute kernel,
 * lavapipe).  Control: a 0x20 drop-task DOES drop the kernel cache.  Exit 0 when the observed behaviour equals the recorded one; GAP_STRICT=1 exits 1 while the gap exists.
 * SPDX-License-Identifier: MIT */
#undef NDEBUG
#define E2E_NO_MAIN 1
#include "arm64-compute-vtmts-541-e2e-unit.c"
#include "protocol/drop_task_operand.h"
#ifdef LAGFX_HAVE_VULKAN
static unsigned g_calls;
static bool counting_resolver(void *ctx, lagfx_protocol_t *p, const lagfx_task_entry_t *task, uint32_t ref, lagfx_a64_cmp_kernel_t *out) {
    (void)ctx; g_calls++; return lagfx_a64_cmp_resolve_default(NULL, p, task, ref, out);
}
static int g_fail;
#define ASSERT(c, ...) do { if (!(c)) { g_fail++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    g_mem = calloc(1, MEM_SIZE); g_422f_alloc_x2 = 1;
    setenv("LAGFX_ARM64_EXEC", "1", 1); setenv("LAGFX_ARM64_COMPUTE", "1", 1); setenv("LAGFX_ARM64_COMPUTE_TEX", "1", 1); setenv("LAGFX_ARM64_MAPPED_WRITEBACK", "1", 1);
    setenv("LAGFX_422F_RGB541", "raw", 1);
    const int strict = getenv("GAP_STRICT") && getenv("GAP_STRICT")[0] == '1';
    g_dev = make_device();
    if (!g_dev || !g_dev->vk || !g_dev->vk->initialized) { puts("SKIP: no Vulkan device"); return 77; }
    if (!g_dev->vk->have_storage_img_write) { puts("SKIP: device lacks unformatted storage image writes"); return 77; }
    size_t ln = 0; uint8_t *lib = slurp("real_vtmts_compute_s23.metallib", &ln);
    if (!lib) { puts("SKIP: fixture missing"); return 77; }
    const uint32_t task = 2;
    g_surf[0] = (surf_t){ MAP_DST1, 64, 16, 320, 40, 60, 61, 1, 0 }; g_surf[1] = (surf_t){ MAP_SRC541, 16, 16, 16, 0, 62, 63, 1, 0x34323266u };
    lagfx_protocol_t *p = mk(LAGFX_PROTO_ARM64_VMAPPLE); def_task(p, task);
    put_function(REF_FN, 0x300, VPN_LIB, lib, ln); put_tile_pipeline(REF_PIPE, 0x400, REF_FN);
    put_mapped(REF_SRC, 0x000, MAP_SRC541, 541, 1, 16, 16); put_mapped(REF_DSTV, 0x100, MAP_DST1, 123, 2, 16, 16);
    put_buffer_object(REF_B0, 0x200, 512, VPN_B0); put_buffer_object(REF_B1, 0x210, 64, VPN_B1); put_buffer_object(REF_B2, 0x220, 16, VPN_B2); put_buffer_object(REF_B3, 0x230, 128, VPN_B3);
    { uint8_t so[36] = {0}; w32(so, 3); w32(so + 4, 36); w32(so + 8, REF_SAMP); w32(so + 12, 0x84000000u | 1u | 1u << 2); wf(so + 20, 0.0f); wf(so + 24, 3.4028234e38f); va_write(VA_PAY + 0x500, so, sizeof so); entry(REF_SAMP, LAGFX_A64_OBJ_SERIALIZED, sizeof so, VA_PAY + 0x500); }
    { uint8_t b0[512] = {0}, b1[64] = {0}; w32(b0 + 0, 16); w32(b0 + 4, 16); wf(b0 + 32 + 0, 1.0f / 16.0f); wf(b0 + 32 + 12, 1.0f / 16.0f); wf(b0 + 32 + 16, 0.5f / 16.0f); wf(b0 + 32 + 20, 0.5f / 16.0f); wf(b1 + 24, g_ext_x1); wf(b1 + 28, g_ext_y1);
      va_write((uint64_t)VPN_B0 << 14, b0, sizeof b0); va_write((uint64_t)VPN_B1 << 14, b1, sizeof b1); }
    fill_422f(76, 85, 255); dst_init(&g_surf[0]);
    lagfx_a64_exec_set_compute_resolver(p, counting_resolver, NULL);
    stage_exec(p, REF_SRC, REF_DSTV, task);
    lagfx_a64_task_census_t c0, c1;
    ASSERT(lagfx_a64_exec_task_census(p, task, &c0) && c0.compute == 1 && g_calls == 1, "set-up: one cached compute kernel (compute %u, resolves %u)", c0.compute, g_calls);
    const uint32_t w[2] = { task, REF_PIPE };
    submit(p, 0x25, 0, w, 2);   /* 0x25 {task, ref}: release the compute pipeline ref */
    lagfx_a64_exec_cmp_test(p, UINT32_MAX, NULL, NULL, true);
    ASSERT(lagfx_a64_exec_task_census(p, task, &c1), "census");
    const bool kept = c1.compute == c0.compute;
    const unsigned calls0 = g_calls;
    stage_exec(p, REF_SRC, REF_DSTV, task);
    const bool reused = g_calls == calls0;
    printf("RESULT X2c lagfx_0x25_forgets_render_objects (compute kernel cache): %s: after 0x25{task,REF_PIPE} the cached kernel is %s (compute %u -> %u); the next dispatch %s (resolver calls %u -> %u)\n",
           kept && reused ? "DEMONSTRATED GAP" : "PASS", kept ? "STILL CACHED" : "dropped", c0.compute, c1.compute, reused ? "reused it, no re-resolve" : "re-resolved", calls0, g_calls);
    /* control: 0x20 drop-task (operand 4 = task 2 by default) does drop it */
    const uint32_t operand = 4;
    submit(p, 0x20, 0, &operand, 1);
    lagfx_a64_task_census_t c2;
    ASSERT(lagfx_a64_exec_task_census(p, task, &c2) && c2.compute == 0, "control: 0x20 drop-task drops the kernel (compute %u)", c2.compute);
    pfree(p);
    if (g_fail) { printf("FAILED: %d\n", g_fail); return 1; }
    printf("DONE test_lagfx_gap_known_compute: gaps demonstrated %d\n", kept && reused);
    return (strict && kept && reused) ? 1 : 0;
}
#else
int main(void) { puts("SKIP: built without Vulkan"); return 77; }
#endif
