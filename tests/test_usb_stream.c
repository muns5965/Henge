/* Bulk streaming through the virtual USB data path (devices/virtio_usb.c request/response rings + host/libusb_shim.c) against a FAKE guest thread, with no restore and no device.
   It exists so that a lost / duplicated / reordered / truncated piece is found in seconds on any Linux host instead of after a 40-minute restore.
   Streams (all checked byte for byte against a position-keyed pattern, so loss, duplication, reordering and truncation each show up at the first wrong byte):
     OUT 0x02 and OUT 0x04   several transfers in flight each (sizes 1..65536, including exact multiples of the 16 KiB piece), 16-bit packet counter across > 65536 packets
     IN  0x81                host reads while both OUT streams run; the guest answers with random partial lengths
   The guest stalls at random (its buffers are "not posted"), so the request ring fills and the shim has to wait for room. The test ends when every stream reached its byte target.
   HV_STREAM_MB (default 256) is the target PER STREAM; 6144 reproduces a Cryptex-sized transfer. argv[1]: scenario (stream | stall_heavy). Exit 0 only when all checks pass. */
#define _GNU_SOURCE 1
#include <libusb-1.0/libusb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../host/usb_host.h"

#define RD(x) __atomic_load_n(&(x), __ATOMIC_SEQ_CST)
#define ST(x, v) __atomic_store_n(&(x), (v), __ATOMIC_SEQ_CST)
static int bad;
#define EXPECT(cond, ...) do { int ok_ = !!(cond); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); fflush(stdout); if (!ok_) bad++; } while (0)

int hv_virtq_pop(HvVirtio *v, int q, HvVirtqElem *e) { (void)v, (void)q, (void)e; return 0; }
void hv_virtq_push(HvVirtio *v, int q, const HvVirtqElem *e, uint32_t w) { (void)v, (void)q, (void)e, (void)w; }
void hv_virtio_interrupt(HvVirtio *v) { (void)v; }
void hv_virtio_init(HvVirtio *v, HvMachine *m, int id, uint32_t cc, int nq, uint64_t f) { (void)v, (void)m, (void)id, (void)cc, (void)nq, (void)f; }
uint32_t hv_virtq_read(HvVirtio *v, const HvVirtqElem *e, uint32_t o, void *b, uint32_t l) { (void)v, (void)e, (void)o, (void)b, (void)l; return 0; }
uint32_t hv_virtq_write(HvVirtio *v, const HvVirtqElem *e, uint32_t o, const void *b, uint32_t l) { (void)v, (void)e, (void)o, (void)b, (void)l; return 0; }
uint32_t hv_virtq_writable(const HvVirtqElem *e) { (void)e; return 0; }
void hv_machine_wake(HvMachine *m) { (void)m; }
int hv_pcie_attach(HvPcie *b, HvPciDev *p) { (void)b, (void)p; return 0; }

/* the byte at stream position p of stream s */
static inline uint8_t pat(int s, uint64_t p) { uint64_t x = (p + 1) * 0x9E3779B97F4A7C15ull + (uint64_t)s * 0xD1B54A32D192ED03ull; x ^= x >> 29; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 32; return (uint8_t)x; }
static uint32_t rnd(uint64_t *st) { *st = *st * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(*st >> 33); }

static HvVirtioUsb *g_u;
static int g_stop, g_stall_pct = 3;
static uint64_t g_got[2];       /* bytes the guest got on OUT 0x02 / 0x04 */
static uint64_t g_in_sent;      /* bytes the guest returned on IN 0x81 */
static int g_guest_err;         /* first mismatch seen by the guest (0 none) */
static uint64_t g_err_pos; static int g_err_ep;
static uint64_t g_pieces, g_acks;
static pthread_t g_th;

static void *guest(void *arg) {
    (void)arg;
    uint64_t r = 12345;
    while (!RD(g_stop)) {
        if (g_stall_pct && rnd(&r) % 100 < (uint32_t)g_stall_pct) { usleep(200 + rnd(&r) % 3000); continue; }   /* the guest's buffers are not posted for a moment */
        HvVusbMsg m;
        if (!hv_vusb_take_request(g_u, &m)) { usleep(100); continue; }
        if (m.type == HV_VUSB_REQ_RESET) { hv_vusb_put_response(g_u, HV_VUSB_RSP_RESET, 0, NULL, 0); free(m.data); continue; }
        if (m.ep == 0) {   /* enumeration: the device and configuration descriptors, as the faults harness answers them */
            if (m.data && m.len >= 8) {
                const uint8_t *q = m.data; uint16_t val = (uint16_t)(q[2] | q[3] << 8);
                if (q[1] == 6 && val == 0x0100) { uint8_t d[18] = {18, 1, 0x00, 0x02, 0, 0, 0, 64, 0x6b, 0x10, 0x01, 0x12, 0, 1, 0, 0, 0, 1}; hv_vusb_put_response(g_u, HV_VUSB_RSP_DATA, 0, d, 18); }
                else if (q[1] == 6 && (val >> 8) == 2) { uint8_t c[9] = {9, 2, 9, 0, 0, 1, 0, 0x80, 50}; hv_vusb_put_response(g_u, HV_VUSB_RSP_DATA, 0, c, 9); }
            }
            free(m.data); continue;
        }
        if (m.ep & 0x80) {   /* IN: answer with a random part of the request, from the IN stream */
            uint32_t n = 1 + rnd(&r) % (m.len ? m.len : 1);
            uint8_t *p = malloc(n);
            for (uint32_t i = 0; i < n; i++) p[i] = pat(2, g_in_sent + i);
            g_in_sent += n;
            hv_vusb_put_response(g_u, HV_VUSB_RSP_DATA, m.ep, p, n);
            free(p);
        } else {
            int s = m.ep == 0x02 ? 0 : 1;
            for (uint32_t i = 0; i < m.len && !g_guest_err; i++)
                if (((uint8_t *)m.data)[i] != pat(s, g_got[s] + i)) { g_err_pos = g_got[s] + i; g_err_ep = m.ep; ST(g_guest_err, 1); }
            g_got[s] += m.len;
            __atomic_add_fetch(&g_pieces, 1, __ATOMIC_SEQ_CST);
            __atomic_add_fetch(&g_acks, 1, __ATOMIC_SEQ_CST);
            hv_vusb_put_response(g_u, HV_VUSB_RSP_DATA, m.ep, NULL, 0);   /* the empty "done" of one piece */
        }
        free(m.data);
    }
    return NULL;
}

#define WIN 4
typedef struct { struct libusb_transfer *t; uint8_t *buf; int busy; } Slot;
typedef struct { int s; uint8_t ep; uint64_t target, queued, done; uint64_t rs; Slot slot[WIN]; int bad_status, short_xfer; unsigned packets; } Stream;
static libusb_device_handle *g_h;
static Stream g_s[3];

static void out_cb(struct libusb_transfer *t);
static void submit_out(Stream *st, Slot *sl) {
    if (st->queued >= st->target) { sl->busy = 0; return; }
    static const int edge[] = {1, 2, 511, 512, 16383, 16384, 16385, 32768, 49152, 65535, 65536};
    uint32_t pick = rnd(&st->rs);
    int len = pick % 3 == 0 ? edge[pick / 3 % (sizeof edge / sizeof *edge)] : 1 + (int)(pick % 65536);
    if ((uint64_t)len > st->target - st->queued) len = (int)(st->target - st->queued);
    for (int i = 0; i < len; i++) sl->buf[i] = pat(st->s, st->queued + (uint64_t)i);
    st->queued += (uint64_t)len; st->packets++;
    libusb_fill_bulk_transfer(sl->t, g_h, st->ep, sl->buf, len, out_cb, sl, 0);
    sl->busy = 1;
    if (libusb_submit_transfer(sl->t) != 0) { st->bad_status++; sl->busy = 0; }
}
static void out_cb(struct libusb_transfer *t) {
    Slot *sl = t->user_data; Stream *st = NULL;
    for (int k = 0; k < 2; k++) if (&g_s[k].slot[0] <= sl && sl < &g_s[k].slot[WIN]) st = &g_s[k];
    if (t->status != LIBUSB_TRANSFER_COMPLETED) st->bad_status++;
    else if (t->actual_length != t->length) st->short_xfer++;
    st->done += (uint64_t)t->length;
    submit_out(st, sl);
}
static uint64_t g_in_got; static int g_in_err; static uint64_t g_in_err_pos; static int g_in_bad;
static void in_cb(struct libusb_transfer *t) {
    Slot *sl = t->user_data; Stream *st = &g_s[2];
    if (t->status != LIBUSB_TRANSFER_COMPLETED) { st->bad_status++; g_in_bad = t->status; }
    else {
        for (int i = 0; i < t->actual_length && !g_in_err; i++) if (sl->buf[i] != pat(2, g_in_got + (uint64_t)i)) { g_in_err = 1; g_in_err_pos = g_in_got + (uint64_t)i; }
        g_in_got += (uint64_t)t->actual_length; st->done += (uint64_t)t->actual_length;
    }
    if (st->done < st->target && !st->bad_status) { libusb_fill_bulk_transfer(t, g_h, 0x81, sl->buf, 16384, in_cb, sl, 0); libusb_submit_transfer(t); }
    else sl->busy = 0;
}

static void run(const char *name, int stall_pct) {
    uint64_t mb = getenv("HV_STREAM_MB") ? strtoull(getenv("HV_STREAM_MB"), NULL, 10) : 256;
    g_stall_pct = stall_pct;
    g_u = calloc(1, sizeof *g_u);
    pthread_mutex_init(&g_u->mu, NULL);
    hv_vusb_cv_init(g_u);
    hv_vusb_set_online(g_u, 1);
    pthread_create(&g_th, NULL, guest, NULL);
    hv_libusb_shim_attach(g_u);
    libusb_device **l = NULL;
    if (libusb_get_device_list(NULL, &l) < 1 || libusb_open(l[0], &g_h) != 0) { printf("FAIL harness\n"); exit(2); }
    uint8_t eps[3] = {0x02, 0x04, 0x81};
    for (int k = 0; k < 3; k++) {
        Stream *st = &g_s[k];
        memset(st, 0, sizeof *st);
        st->s = k; st->ep = eps[k]; st->target = mb << 20; st->rs = 777 + (uint64_t)k;
        for (int i = 0; i < WIN; i++) { st->slot[i].t = libusb_alloc_transfer(0); st->slot[i].buf = malloc(65536); }
    }
    for (int k = 0; k < 2; k++) for (int i = 0; i < WIN; i++) submit_out(&g_s[k], &g_s[k].slot[i]);
    { Slot *sl = &g_s[2].slot[0]; sl->busy = 1; libusb_fill_bulk_transfer(sl->t, g_h, 0x81, sl->buf, 16384, in_cb, sl, 0); libusb_submit_transfer(sl->t); }
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    uint64_t last = 0; int idle_s = 0;
    for (;;) {
        struct timeval tv = {0, 50000};
        libusb_handle_events_timeout(NULL, &tv);
        int busy = 0; for (int k = 0; k < 3; k++) for (int i = 0; i < WIN; i++) busy |= g_s[k].slot[i].busy;
        if (!busy) break;
        struct timespec n; clock_gettime(CLOCK_MONOTONIC, &n);
        int el = (int)(n.tv_sec - t0.tv_sec);
        uint64_t prog = g_s[0].done + g_s[1].done + g_s[2].done;
        if (prog != last) { last = prog; idle_s = el; }
        if (el - idle_s > 60) { printf("FAIL %s: no progress for 60 s (done %llu/%llu/%llu MiB)\n", name, (unsigned long long)(g_s[0].done >> 20), (unsigned long long)(g_s[1].done >> 20), (unsigned long long)(g_s[2].done >> 20)); bad++; break; }
        if (el > 1800) { printf("FAIL %s: time limit\n", name); bad++; break; }
    }
    ST(g_stop, 1); pthread_join(g_th, NULL);
    struct timespec n; clock_gettime(CLOCK_MONOTONIC, &n);
    printf("note: %s: %llu MiB per stream, OUT0 %u packets, OUT1 %u packets, %.1f s\n", name, (unsigned long long)mb, g_s[0].packets, g_s[1].packets, (double)(n.tv_sec - t0.tv_sec) + (double)(n.tv_nsec - t0.tv_nsec) / 1e9);
    for (int k = 0; k < 2; k++) {
        EXPECT(g_s[k].done == g_s[k].target && g_got[k] == g_s[k].target, "%s: OUT 0x%02x delivered %llu of %llu bytes, guest saw %llu", name, g_s[k].ep, (unsigned long long)g_s[k].done, (unsigned long long)g_s[k].target, (unsigned long long)g_got[k]);
        EXPECT(g_s[k].bad_status == 0 && g_s[k].short_xfer == 0, "%s: OUT 0x%02x every transfer completed in full (bad %d, short %d)", name, g_s[k].ep, g_s[k].bad_status, g_s[k].short_xfer);
    }
    EXPECT(!g_guest_err, "%s: the guest saw every OUT byte in order, unchanged (first wrong byte: ep 0x%02x position %llu)", name, g_err_ep, (unsigned long long)g_err_pos);
    EXPECT(g_s[2].done >= g_s[2].target && !g_in_err && g_s[2].bad_status == 0, "%s: IN stream %llu bytes in order (bad status %d, first wrong position %llu)", name, (unsigned long long)g_in_got, g_in_bad, (unsigned long long)g_in_err_pos);
    EXPECT(hv_vusb_lost_total(g_u) == 0, "%s: no response was dropped by a full ring (%u)", name, hv_vusb_lost_total(g_u));
}

int main(int argc, char **argv) {
    const char *sc = argc > 1 ? argv[1] : "stream";
    if (!strcmp(sc, "stream")) run("stream", 3);
    else if (!strcmp(sc, "stall_heavy")) run("stall_heavy", 40);
    else { printf("unknown scenario\n"); return 64; }
    printf(bad ? "FAILED %d\n" : "ALL PASSED\n", bad);
    return bad ? 1 : 0;
}
