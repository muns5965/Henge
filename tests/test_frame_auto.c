/* D45 host test: the continuous-presentation policy (host/frame_auto.h) and its place in the chain  guest pixels -> frame pump (display_buf + shared file) -> auto publisher -> g7_frame.bin.
   A FAKE guest drives it: a function that "swaps" (changes the picture) at chosen times, and a fake consumer that reads g7_frame.bin the way the app does (header + trailer sequence check).
   Proves: unchanged picture is not re-published before the keep-alive; a changed one is published at the next due time and not before; a 1-pixel change anywhere (first and last pixel, a
   padded-stride source) changes the hash; a resize with equal bytes is a change; off (0) never publishes; bad intervals are refused; the file the consumer reads is the newest picture, whole.
   Does NOT prove anything about the phone, the real runner loop timing, or the lagfx write-back. Usage: test_frame_auto <private dir> */
#define _GNU_SOURCE
#include "../host/display_buf.h"
#include "../host/frame_auto.h"
#include "../host/frame_shm.h"
#include "../host/g7_frame_file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

#define W 320u
#define H 200u
#define STRIDE (W * 4u + 64u)   /* the guest surface's row is wider than the picture */
static uint8_t g_guest[STRIDE * H];
static const uint8_t *g_src_override; static uint32_t g_fw = W, g_fh = H;
static int fetch(void *ctx, const uint8_t **px, uint32_t *w, uint32_t *h, uint32_t *stride) { (void)ctx; *px = g_guest; *w = g_fw; *h = g_fh; *stride = STRIDE; (void)g_src_override; return 0; }
static void guest_paint(uint8_t tag) {
    for (uint32_t y = 0; y < H; y++) { uint8_t *r = g_guest + (size_t)y * STRIDE; for (uint32_t x = 0; x < W; x++) { r[x * 4] = (uint8_t)(x + tag); r[x * 4 + 1] = (uint8_t)y; r[x * 4 + 2] = tag; r[x * 4 + 3] = 255; } memset(r + W * 4, 0xEE, STRIDE - W * 4); }
}

/* the runner's pump + publisher, in the same order as ui_runner_vm_clone.c: pump (always), then the auto look */
static HvDispBuf *g_db; static HvShm *g_shm; static char g_dir[600]; static HvFrameAuto g_auto;
static uint8_t *g_buf; static size_t g_cap;
static int pump_and_look(uint64_t now_ms) {
    if (hv_dispbuf_pull(g_db, fetch, NULL) == HV_DISP_NEW) { uint32_t w, h; hv_dispbuf_size(g_db, &w, &h); }
    /* the pump copies the packed picture into the shared file */
    {   static uint8_t packed[W * H * 4]; for (uint32_t y = 0; y < g_fh; y++) memcpy(packed + (size_t)y * g_fw * 4, g_guest + (size_t)y * STRIDE, (size_t)g_fw * 4); hv_shm_publish(g_shm, packed, g_fw, g_fh, g_fw * 4); }
    if (!hv_frame_auto_due(&g_auto, now_ms)) return 0;
    uint64_t seen = 0; uint32_t w = 0, h = 0;
    int r = hv_shm_read_frame_grow(g_shm, &seen, &g_buf, &g_cap, &w, &h);
    if (r != 1) { hv_frame_auto_looked(&g_auto, now_ms); return 0; }
    uint64_t hash = hv_frame_hash(g_buf, w, h);
    if (!hv_frame_auto_decide(&g_auto, now_ms, hash, w, h)) return 0;
    if (g7ff_publish(g_dir, g_buf, w, h, seen) != 0) return 0;
    hv_frame_auto_published(&g_auto, now_ms, hash, w, h);
    return 1;
}
/* the fake consumer: reads the file like G7FrameFile.Reader (magic, sizes, trailer sequence) and returns the pixel at (x, y) as 0xAARRGGBB-ish BGRA word, or -1 */
static int64_t consume(uint32_t x, uint32_t y, uint32_t *w, uint32_t *h, uint64_t *seq) {
    char path[700]; snprintf(path, sizeof path, "%s/%s", g_dir, G7FF_NAME);
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    uint8_t hd[G7FF_HDR]; if (fread(hd, 1, sizeof hd, f) != sizeof hd || memcmp(hd, "G7FRAME1", 8)) { fclose(f); return -1; }
    uint32_t fw = hd[8] | hd[9] << 8 | hd[10] << 16 | (uint32_t)hd[11] << 24, fh = hd[12] | hd[13] << 8 | hd[14] << 16 | (uint32_t)hd[15] << 24;
    uint64_t s0 = 0; for (int i = 7; i >= 0; i--) s0 = s0 << 8 | hd[24 + i];
    uint8_t *px = malloc((size_t)fw * fh * 4); uint8_t tr[G7FF_TRL];
    int ok = px && fread(px, 1, (size_t)fw * fh * 4, f) == (size_t)fw * fh * 4 && fread(tr, 1, sizeof tr, f) == sizeof tr && !memcmp(tr, "G7FREND1", 8);
    uint64_t s1 = 0; if (ok) for (int i = 7; i >= 0; i--) s1 = s1 << 8 | tr[8 + i];
    int64_t v = -1; if (ok && s0 == s1 && x < fw && y < fh) { uint32_t t; memcpy(&t, px + ((size_t)y * fw + x) * 4, 4); v = t; *w = fw; *h = fh; *seq = s0; }
    free(px); fclose(f); return v;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <private dir>\n", argv[0]); return 2; }
    snprintf(g_dir, sizeof g_dir, "%s", argv[1]);
    char shmp[700]; snprintf(shmp, sizeof shmp, "%s/shm.bin", g_dir);
    g_db = hv_dispbuf_create(); CHECK(g_db != NULL, "display buffer created");
    CHECK(hv_shm_create(shmp, &g_shm) == 0, "shared file created");

    /* interval validation */
    HvFrameAuto t;
    CHECK(hv_frame_auto_init(&t, 0) == 0 && t.interval_ms == 0, "0 = off");
    CHECK(hv_frame_auto_init(&t, 1000) == 0 && t.interval_ms == 1000, "1000 ms accepted");
    CHECK(hv_frame_auto_init(&t, 100) == -1 && hv_frame_auto_init(&t, -5) == -1 && hv_frame_auto_init(&t, 70000) == -1, "below the minimum, negative and above the maximum are refused");
    HvFrameAuto off; hv_frame_auto_init(&off, 0);
    CHECK(!hv_frame_auto_due(&off, 123456), "off is never due");

    /* hash sensitivity */
    uint8_t *a = calloc(1, (size_t)W * H * 4), *b = calloc(1, (size_t)W * H * 4);
    uint64_t h0 = hv_frame_hash(a, W, H);
    memcpy(b, a, (size_t)W * H * 4); b[0] ^= 1; CHECK(hv_frame_hash(b, W, H) != h0, "first byte changes the hash");
    memcpy(b, a, (size_t)W * H * 4); b[(size_t)W * H * 4 - 1] ^= 1; CHECK(hv_frame_hash(b, W, H) != h0, "last byte changes the hash");
    CHECK(hv_frame_hash(a, W / 2, H * 2) != h0, "same bytes, another size = another hash");
    free(a); free(b);

    /* the fake guest + pump + publisher, 1 look per 250 ms of fake time, interval 1000 ms */
    CHECK(hv_frame_auto_init(&g_auto, 1000) == 0, "auto at 1000 ms");
    uint64_t now = 5000; guest_paint(1);
    int pub = pump_and_look(now);
    uint32_t cw = 0, ch = 0; uint64_t cs = 0; int64_t px = consume(10, 20, &cw, &ch, &cs);
    CHECK(pub == 1 && px == (int64_t)(uint32_t)((uint8_t)(10 + 1) | 20u << 8 | 1u << 16 | 255u << 24) && cw == W && ch == H, "first picture published at once, consumer reads it whole (%ux%u, padded source stride unpacked)", cw, ch);
    uint64_t seq1 = cs;
    int extra = 0; for (int i = 0; i < 4; i++) { now += 250; extra += pump_and_look(now); }   /* 250..1000: due only at 1000, unchanged */
    CHECK(extra == 0 && g_auto.published == 1 && g_auto.same >= 1, "unchanged picture is not re-published (published=%llu same=%llu)", (unsigned long long)g_auto.published, (unsigned long long)g_auto.same);
    guest_paint(7);   /* the guest "swaps": new content */
    now += 250; pub = pump_and_look(now);
    CHECK(pub == 0, "a change before the next due time waits (not due yet)");
    now += 750; pub = pump_and_look(now);
    px = consume(10, 20, &cw, &ch, &cs);
    CHECK(pub == 1 && px == (int64_t)(uint32_t)((uint8_t)(10 + 7) | 20u << 8 | 7u << 16 | 255u << 24) && cs > seq1, "changed picture published at the due time; the consumer sees the NEW picture (seq %llu > %llu)", (unsigned long long)cs, (unsigned long long)seq1);
    /* a one-pixel change in the LAST pixel of the last row (the bottom-right corner), source rows are padded */
    now += 1000; pub = pump_and_look(now);
    CHECK(pub == 0, "unchanged again: skipped");
    g_guest[(size_t)(H - 1) * STRIDE + (W - 1) * 4 + 1] ^= 0x10;
    now += 1000; pub = pump_and_look(now);
    px = consume(W - 1, H - 1, &cw, &ch, &cs);
    CHECK(pub == 1 && (((uint32_t)px >> 8) & 0xff) == (uint32_t)(((H - 1) & 0xff) ^ 0x10), "a change in the bottom-right pixel alone is published and read back exactly");
    /* the padding bytes of the source row are not part of the picture: changing them is NOT a change */
    g_guest[(size_t)5 * STRIDE + W * 4 + 3] ^= 0xff;
    now += 1000; pub = pump_and_look(now);
    CHECK(pub == 0, "a change only in the row padding is not a picture change");
    /* keep-alive */
    uint64_t kp = g_auto.keepalive; int got = 0;
    for (int i = 0; i < 12 && !got; i++) { now += 1000; got = pump_and_look(now); }
    CHECK(got == 1 && g_auto.keepalive == kp + 1, "an unchanged picture is re-published after the keep-alive (%u ms)", HV_FRAME_AUTO_KEEPALIVE_MS);
    /* resize */
    g_fw = W / 2; g_fh = H / 2; now += 1000; pub = pump_and_look(now); px = consume(0, 0, &cw, &ch, &cs);
    CHECK(pub == 1 && cw == W / 2 && ch == H / 2, "a resize is a change and the consumer reads the new size");
    /* off */
    HvFrameAuto saved = g_auto; hv_frame_auto_init(&g_auto, 0); guest_paint(99); g_fw = W; g_fh = H; now += 5000; pub = pump_and_look(now);
    CHECK(pub == 0, "off: nothing is published even for a new picture"); g_auto = saved;
    hv_shm_close(g_shm); hv_dispbuf_destroy(g_db);
    printf(fails ? "test_frame_auto: %d FAILED\n" : "PASS test_frame_auto: all checks\n", fails);
    return fails != 0;
}
