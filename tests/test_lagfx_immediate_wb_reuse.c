/* ARM64 mapped display surfaces, LAGFX_ARM64_MAPPED_WRITEBACK=1 (IMMEDIATE: a rendered display surface is written to the guest after EVERY exec that lists it with flag 2).
 * Question: does the host write into guest pages the guest has freed and reused (a canary stands in for a freed libmalloc chunk header) when the guest has / has not told
 * the host?  Harness: arm64-mapped-unit.c (fake guest RAM, fake mapper table, lavapipe).  The fake guest RAM is flat memory; the shell write_memory is the harness's `wr`
 * (the Henge shell's cb_write_memory has no ownership check either: devices/pvg_lagfx.c cb_write_memory is a bounds-checked memcpy).
 *
 * Every case prints one line  RESULT <case>: <DEMONSTRATED|REFUTED|INFO> ...  and the process fails only if the OBSERVED behaviour differs from the stated expectation, so
 * a change of product behaviour (a new ownership check) turns a DEMONSTRATED line into a failure here, on purpose.
 * SPDX-License-Identifier: MIT */
#define main mapped_unit_main
#include "arm64-mapped-unit.c"
#undef main

static int g_fail;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, m); g_fail++; } } while (0)
#define SURF_PAGES 4u
#define CANARY_BYTE(i) ((uint8_t)(0xc0u ^ ((i) * 37u)))   /* a fake free-list header pattern: position dependent, never equal to the 0xab sentinel, never a pixel value of the test */
static const double green[4] = { 0, 1, 0, 1 }, blue[4] = { 0, 0, 1, 1 };

static lagfx_protocol_t *start(void) {
    setenv("LAGFX_ARM64_EXEC", "1", 1);
    setenv("LAGFX_ARM64_MAPPED_WRITEBACK", "1", 1);   /* IMMEDIATE, as in the failing runs */
    lagfx_protocol_t *p = mk();
    def_task(p, 1);
    build_objects(); surf_lists();
    lagfx_a64_exec_set_pipeline_resolver(p, resolver, NULL);
    return p;
}
static void stop(lagfx_protocol_t *p) {
    lagfx_arm64_cq_shutdown(p, 0);
    lagfx_a64_exec_free(p);
    free(p);
    unsetenv("LAGFX_ARM64_MAPPED_WRITEBACK");
    g_remap_list = 0;
}
/* The guest frees the IOSurface and its allocator hands the pages to a heap: every byte of the 4 surface pages gets the canary. Descriptor and page list are NOT touched
 * (nothing in the protocol makes the guest clear them; whether the real guest does is unverified). */
static uint8_t g_canary[SURF_PAGES << 14];
static void guest_reuses_pages(uint32_t pfn0) {
    for (uint32_t i = 0; i < sizeof g_canary; i++) g_canary[i] = CANARY_BYTE(i);
    memcpy(g_mem + ((uint64_t)pfn0 << 14), g_canary, sizeof g_canary);
}
static bool canary_intact(uint32_t pfn0) { return memcmp(g_mem + ((uint64_t)pfn0 << 14), g_canary, sizeof g_canary) == 0; }
static uint64_t canary_diff_bytes(uint32_t pfn0) { uint64_t n = 0; const uint8_t *g = g_mem + ((uint64_t)pfn0 << 14); for (uint32_t i = 0; i < sizeof g_canary; i++) n += g[i] != g_canary[i]; return n; }
/* one exec that lists `ref` with flag 2 (GPU may write it); draw: clear to `c` (load 2) or Load (1, nothing is drawn: the GPU changes no pixel) */
static void exec2(lagfx_protocol_t *p, uint32_t stamp, uint32_t ref, bool clear, const double c[4]) {
    const uint32_t res[1][2] = { { ref, 2 } };
    run_exec(p, stamp, ref, clear ? 2 : 1, c, false, res, 1, true);
}
static void guest_activity_elsewhere(lagfx_protocol_t *p, uint32_t stamp) {   /* an exec on the OTHER surface, display commands, the idle present, a poll */
    exec2(p, stamp, REF_MB, true, blue);
    lagfx_a64_res_display_swap(p);
    lagfx_a64_res_present_idle(p);
    if (lagfx_a64_res_is_pending(p)) lagfx_a64_res_poll(p, 50);
}

int main(void) {
    g_mem = calloc(1, MEM_SIZE);
    setenv("LAGFX_PRESENT_IDLE", "0", 1);
    g_dev = make_device();
    assert(g_dev);
    if (!g_dev->vk || !g_dev->vk->initialized) { puts("SKIP: no Vulkan device"); lagfx_device_free(g_dev); free(g_mem); return 77; }
    const uint64_t full = (uint64_t)SW * SH * 4u;

    /* ---- C1: immediate mode writes the WHOLE visible surface after every flag-2 exec, whether or not the GPU changed a pixel ---- */
    {
        lagfx_protocol_t *p = start();
        surf_fill(SENT);
        memset(g_mem + ((uint64_t)(PFN_SURF0 + 2) << 14), 0x5a, 2u << 14);   /* pages 2, 3 lie beyond first + row * height: outside the surface */
        exec2(p, 1, REF_M1, true, green);
        CHECK(*surf_px(32, 40) == GREEN && *surf_px(0, 0) == GREEN && *surf_px(63, 79) == GREEN, "exec 1 (clear) landed in the guest pages with no flag 4 / no display command");
        CHECK(CNT(p).mapped_written_back == 1, "one write-back after exec 1");
        CHECK(CNT(p).mapped_bytes_down == full, "bytes written = w*h*4 exactly (row padding not counted)");
        CHECK(surf_px(0, 0)[SW] == 0xababababu, "row padding after the visible width is untouched");
        CHECK(g_mem[((uint64_t)(PFN_SURF0 + 2) << 14)] == 0x5a && g_mem[((uint64_t)(PFN_SURF0 + 3) << 14) + 0x3fff] == 0x5a, "pages past the surface's last row are untouched");
        const uint64_t b0 = CNT(p).mapped_bytes_down;
        *surf_px(10, 10) = 0x11223344u;   /* the guest CPU writes one pixel; it does NOT send flag 0x01 */
        exec2(p, 2, REF_M1, false, green);   /* flag 2, Load pass, no draw: the GPU changed nothing */
        CHECK(CNT(p).mapped_bytes_down - b0 == full, "an exec that changed no pixel still rewrote the whole surface");
        CHECK(*surf_px(10, 10) == GREEN, "guest CPU pixel written without flag 1 was overwritten by the older GPU image");
        printf("RESULT C1: DEMONSTRATED whole-surface rewrite per flag-2 exec (%llu bytes for a no-draw exec; bytes_down per exec = w*h*4), guest CPU pixel without flag 1 clobbered; REFUTED writes past the visible width / past the last surface row\n", (unsigned long long)full);
        stop(p);
    }

    /* ---- C2: guest freed + reused the pages, did NOT send any release, descriptor / page list unchanged ---- */
    {
        lagfx_protocol_t *p = start();
        surf_fill(SENT);
        exec2(p, 1, REF_M1, true, green);
        CHECK(*surf_px(32, 40) == GREEN, "setup: first frame written");
        guest_reuses_pages(PFN_SURF0);
        const uint64_t rm0 = CNT(p).mapped_remapped, wb0 = CNT(p).mapped_written_back;
        guest_activity_elsewhere(p, 2);
        guest_activity_elsewhere(p, 3);
        CHECK(canary_intact(PFN_SURF0), "work on another surface, display swaps, idle present: the reused pages are not touched");
        CHECK(CNT(p).mapped_written_back >= wb0 + 2, "the other surface was written back (immediate mode active)");
        printf("RESULT C2a: REFUTED blind writes to reused pages by unrelated execs / display swaps / idle present (only a surface an exec lists with flag 2 is written)\n");
        exec2(p, 4, REF_M1, true, blue);   /* the guest (or a stale resource list) still names the object */
        const uint64_t d = canary_diff_bytes(PFN_SURF0);
        CHECK(CNT(p).mapped_remapped == rm0, "identity check passed (descriptor + page list unchanged: the host cannot see that the pages were freed)");
        CHECK(d > 0, "an exec that still lists the surface overwrites the reused pages");
        printf("RESULT C2b: DEMONSTRATED host overwrote %llu canary bytes of reused pages when an exec still listed the object: no ownership / generation check between cb_write_memory and the guest allocator; the only guards are descriptor+page-list identity (unchanged here) and the guest sending the release first\n", (unsigned long long)d);
        stop(p);
    }

    /* ---- C3: the guest sends the release (0x25 -> lagfx_a64_res_forget) BEFORE it reuses the pages ---- */
    {
        lagfx_protocol_t *p = start();
        surf_fill(SENT);
        exec2(p, 1, REF_M1, true, green);
        lagfx_a64_res_forget(p, 1, REF_M1); lagfx_a64_res_test_flush(p);
        CHECK(lagfx_a64_res_display_note(p, MAP_OK) == 0, "no surface registry entry after the last object was released");
        guest_reuses_pages(PFN_SURF0);
        guest_activity_elsewhere(p, 2);
        guest_activity_elsewhere(p, 3);
        CHECK(canary_intact(PFN_SURF0), "after the release: no write reaches the reused pages");
        printf("RESULT C3a: REFUTED host writes after a proper 0x25 release (no registry entry, nothing owed)\n");
        /* the guest object-table entry is still readable (this harness does not clear it): an exec naming the released ref re-creates the object from the table entry */
        exec2(p, 4, REF_M1, true, blue);
        const uint64_t d = canary_diff_bytes(PFN_SURF0);
        printf("RESULT C3b: INFO exec naming a released ref whose guest object-table entry still reads: re-created=%d, canary bytes overwritten=%llu (release is not a tombstone; it relies on the guest not naming the ref / clearing the entry)\n",
               lagfx_a64_res_lookup(p, 1, REF_M1) != NULL, (unsigned long long)d);
        stop(p);
    }

    /* ---- C4: the guest re-points the mapper slot at ANOTHER page list (a genuine re-map) and the old pages are reused ---- */
    {
        lagfx_protocol_t *p = start();
        surf_fill(SENT);
        exec2(p, 1, REF_M1, true, green);
        guest_reuses_pages(PFN_SURF0);
        for (uint32_t i = 0; i < SURF_PAGES; i++) ((uint32_t *)(g_mem + ((uint64_t)PFN_LISTB << 14)))[i] = ((PFN_SURFB + i) << 2) | 1u;
        g_remap_list = (uint64_t)PFN_LISTB << 14;   /* the descriptor now names surface B's pages for mapping MAP_OK */
        memset(g_mem + ((uint64_t)PFN_SURFB << 14), 0x77, 2u << 14);
        const uint64_t rm0 = CNT(p).mapped_remapped;
        exec2(p, 2, REF_M1, true, blue);
        CHECK(CNT(p).mapped_remapped == rm0 + 1, "re-map noticed at the finish");
        CHECK(canary_intact(PFN_SURF0), "old (reused) pages: not written after the re-map");
        CHECK(g_mem[((uint64_t)PFN_SURFB << 14) + SFIRST] == 0x77, "new pages: first sighting is dropped, not written");
        printf("RESULT C4: REFUTED write to the OLD pages after a descriptor / page-list change (identity check at ms_finish_down: mapped_remapped +1, write dropped); first sighting of the new pages is dropped too\n");
        stop(p);
    }

    CHECK(lagfx_vk_validation_msg_count == 0, "no validation-layer messages");
    if (g_dev->vk->device != VK_NULL_HANDLE) {
        if (g_vs) vkDestroyShaderModule(g_dev->vk->device, g_vs, NULL);
        if (g_fs) vkDestroyShaderModule(g_dev->vk->device, g_fs, NULL);
    }
    lagfx_device_free(g_dev);
    free(g_mem);
    puts(g_fail ? "FAILED" : "ALL PASS");
    return g_fail != 0;
}
