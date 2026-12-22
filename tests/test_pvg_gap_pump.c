/* GAP-4 (docs/research/backend-lifecycle-correspondence.md; docs/research/gap-regression-tests.md): the Henge frame pump after a mapper unmap.
 * pvg_lite.c reads the guest pages of the surface named by the last swap (p->last_mapping) through the LIVE mapper descriptor on every frame.  On the lagfx path the
 * original's be->unmap (dropping surfaces[id]) does not exist; do_mapper does not touch last_mapping.  Question: after the guest unmaps (ring op 2) and reuses the pages,
 * does the pump still READ them?  (A read hazard: nothing is written to the guest here.)  Driven with tests/test_pvg.c conventions (flat RAM, no Metal = p->metal NULL as on lagfx).
 *   U1  mapped + swapped surface is read correctly (control)
 *   U2  mapper op 2 for that id, the guest reuses the pages (canary), descriptor + page list left as they were: does the next frame show the canary?  (DEMONSTRATED if yes)
 *   U3  the guest also clears the descriptor's present bit (table entry): is the read refused?  (PASS if the frame is discarded)
 * Exit 0 when the observed behaviour equals the one recorded here; GAP_STRICT=1 makes a demonstrated gap exit 1.
 * SPDX-License-Identifier: MIT */
#define PVG_TEST_NO_MAIN 1
#include "test_pvg.c"

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    ram = aligned_alloc(0x4000, RSZ);
    if (!ram) return 2;
    alarm(60);
    const int strict = getenv("GAP_STRICT") && getenv("GAP_STRICT")[0] == '1';
    int gap = 0;
    hv_pvg_lite_set_mode(800, 600);
    dev_new(1);
    chan_setup(4, 1);
    uint32_t dpn = alloc_page();
    uint32_t a1[2] = {0, dpn};
    chan_cmd(4, 1, 41, a1, 8); ring_bell(4);
    uint32_t tabp = alloc_page(), descp = alloc_page(), listp = alloc_page(), datap = alloc_page(), ringp = alloc_page();
    ((uint32_t *)pgp(tabp))[0] = (uint32_t)((((uint64_t)descp << 14) >> 12) | 1);
    ios_w(ios_o, 0x1010, (uint64_t)tabp << 14, 8);
    ((uint32_t *)pgp(listp))[0] = (datap << 2) | 1;
    uint8_t *desc = pgp(descp) + 0x400 * 3;
    uint32_t swap[10] = {0, 0, 3, 0x5, 0, 0, 0, 0, 3, 0xabcd};
    chan_cmd(4, 8, 43, swap, 40); ring_bell(4);
    /* 8 x 4 BGRA ('ARGB' fourcc as the other tests use: 0x42475241), row 64 bytes */
    for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) { uint8_t *q = pgp(datap) + y * 64 + x * 4; q[0] = 0x10; q[1] = 0x20; q[2] = 0x30; q[3] = 0xff; }
    put_desc(desc, listp, 0x42475241u, 64 * 4, 8, 4, 64, 0);
    uint32_t w = 0, h = 0; size_t need = 0;
    memset(g_out, 0x77, sizeof g_out);
    int rc = hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need);
    EXPECT(rc == 0 && w == 8 && h == 4 && g_out[0] == 0x10 && g_out[1] == 0x20 && g_out[2] == 0x30, "U1: the swapped surface is read (rc %d %ux%u)", rc, w, h);

    /* the guest unmaps mapping 3 (ring op 2) and its allocator reuses the pages */
    uint32_t *e = (uint32_t *)pgp(ringp);
    e[0] = 2; e[1] = 3;
    ios_w(ios_o, 0x1000, (uint64_t)ringp << 14, 8); ios_w(ios_o, 0x1008, 16, 8);
    ios_w(ios_o, 0x1018, 1, 8);
    EXPECT(ios_r(ios_o, 0x1020, 8) == 1, "U2: the mapper consumed the op 2 entry (completed index %llu)", (unsigned long long)ios_r(ios_o, 0x1020, 8));
    EXPECT(nun == 0, "U2: no Metal backend on this path (p->metal NULL, as on lagfx): nothing consumed the unmap (backend unmap calls %d)", nun);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 8; x++) { uint8_t *q = pgp(datap) + y * 64 + x * 4; q[0] = 0xc1; q[1] = 0xc2; q[2] = 0xc3; q[3] = 0xc4; }   /* canary: a freed chunk now holding someone else's data */
    memset(g_out, 0x77, sizeof g_out);
    rc = hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need);
    const int read_after_unmap = rc == 0 && g_out[0] == 0xc1 && g_out[1] == 0xc2;
    printf("RESULT U2 live_pump_after_unmap: %s: after mapper op 2 + page reuse (descriptor unchanged) the pump %s the reused pages (rc %d, first pixel %02x %02x %02x)\n",
           read_after_unmap ? "DEMONSTRATED GAP (read hazard, GAP-4)" : "PASS", read_after_unmap ? "STILL READS" : "does not read", rc, g_out[0], g_out[1], g_out[2]);
    gap += read_after_unmap;

    /* the guest also clears the present bit of the descriptor table entry */
    ((uint32_t *)pgp(tabp))[0] = 0;
    memset(g_out, 0x77, sizeof g_out);
    rc = hv_pvg_lite_live_surface_bgra(dev, g_out, sizeof g_out, &w, &h, &need);
    EXPECT(rc == -1 && g_out[0] == 0x77, "U3: descriptor table entry cleared: the frame is discarded and the buffer untouched (rc %d)", rc);
    printf("RESULT U3: PASS: with the table entry's present bit cleared the pump reads nothing\n");
    printf("%s test_pvg_gap_pump (gaps demonstrated %d)\n", bad ? "FAIL" : "PASS", gap);
    return bad ? 1 : (strict && gap) ? 1 : 0;
}
