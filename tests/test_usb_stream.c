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
#ifdef REFTEST_LIB
/* iPad / library build: no main; the output is captured into a buffer the caller reads, and a failed harness ends the scenario instead of the process. */
#include <stdarg.h>
static char *g_out; static size_t g_out_cap, g_out_len;
static int reftest_printf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = 0;
    if (g_out && g_out_len + 1 < g_out_cap) { n = vsnprintf(g_out + g_out_len, g_out_cap - g_out_len, fmt, ap); if (n > 0) g_out_len += (size_t)n < g_out_cap - g_out_len ? (size_t)n : g_out_cap - g_out_len - 1; }
    va_end(ap);
    return n;
}
#define printf reftest_printf
#define fflush(x) ((void)0)
#endif
static int bad;
#define EXPECT(cond, ...) do { int ok_ = !!(cond); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); fflush(stdout); if (!ok_) bad++; } while (0)

#ifndef VIRTQ
int hv_virtq_pop(HvVirtio *v, int q, HvVirtqElem *e) { (void)v, (void)q, (void)e; return 0; }
int hv_virtq_push(HvVirtio *v, int q, const HvVirtqElem *e, uint32_t w) { (void)v, (void)q, (void)e, (void)w; return 0; }
void hv_virtio_interrupt(HvVirtio *v) { (void)v; }
void hv_virtio_init(HvVirtio *v, HvMachine *m, int id, uint32_t cc, int nq, uint64_t f) { (void)v, (void)m, (void)id, (void)cc, (void)nq, (void)f; }
uint32_t hv_virtq_read(HvVirtio *v, const HvVirtqElem *e, uint32_t o, void *b, uint32_t l) { (void)v, (void)e, (void)o, (void)b, (void)l; return 0; }
uint32_t hv_virtq_write(HvVirtio *v, const HvVirtqElem *e, uint32_t o, const void *b, uint32_t l) { (void)v, (void)e, (void)o, (void)b, (void)l; return 0; }
uint32_t hv_virtq_peek_written(HvVirtio *v, const HvVirtqElem *e, uint32_t o, void *b, uint32_t l) { (void)v, (void)e, (void)o, (void)b, (void)l; return 0; }
uint32_t hv_virtq_writable(const HvVirtqElem *e) { (void)e; return 0; }
void hv_machine_wake(HvMachine *m) { (void)m; }
#else
/* VIRTQ build: the real devices/virtio.c ring code runs against a flat fake guest memory; this file plays the guest DRIVER (posts buffers, reads the used ring, answers). */
#include "../devices/virtio.h"
#define GM_SIZE (24u << 20)
static uint8_t GM[GM_SIZE];
void *hv_phys_ptr(HvMachine *m, uint64_t a, uint64_t n) { (void)m; return a + n <= GM_SIZE ? GM + a : NULL; }
void hv_pci_init(HvPciDev *d, uint16_t v, uint16_t dev, uint32_t cls, uint16_t sv, uint16_t sd) { (void)d, (void)v, (void)dev, (void)cls, (void)sv, (void)sd; }
void hv_pci_add_bar(HvPciDev *d, int bar, uint64_t size, int mmio) { (void)d, (void)bar, (void)size, (void)mmio; }
void hv_pci_set_intx(HvPciDev *d, int level) { (void)d, (void)level; }
void hv_machine_wake(HvMachine *m) { (void)m; }
#endif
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
#ifdef VIRTQ
static int g_bufsz = 16390 + 16;   /* the size of each guest request buffer (HV_VQ_BUF overrides); the device needs 6 + payload */
static uint64_t g_truncated_seen;  /* requests the DRIVER found shorter than their header said */
#endif

/* how the guest answers: straight into the response ring (fake guest), or into a posted response buffer of the real queue (VIRTQ driver) */
static void (*g_reply)(uint8_t type, uint8_t ep, const void *data, uint32_t len);
static void reply_ring(uint8_t type, uint8_t ep, const void *data, uint32_t len) { hv_vusb_put_response(g_u, type, ep, data, len); }

/* one request as the guest sees it. `have` = payload bytes that actually reached the guest (less than m->len when the buffer cut it). */
static void guest_msg(const HvVusbMsg *m, uint32_t have, uint64_t *r) {
    if (m->type == HV_VUSB_REQ_RESET) { g_reply(HV_VUSB_RSP_RESET, 0, NULL, 0); return; }
    if (m->ep == 0) {   /* enumeration: the device and configuration descriptors, as the faults harness answers them */
        if (m->data && have >= 8) {
            const uint8_t *q = m->data; uint16_t val = (uint16_t)(q[2] | q[3] << 8);
            if (q[1] == 6 && val == 0x0100) { uint8_t d[18] = {18, 1, 0x00, 0x02, 0, 0, 0, 64, 0x6b, 0x10, 0x01, 0x12, 0, 1, 0, 0, 0, 1}; g_reply(HV_VUSB_RSP_DATA, 0, d, 18); }
            else if (q[1] == 6 && (val >> 8) == 2) { uint8_t c[9] = {9, 2, 9, 0, 0, 1, 0, 0x80, 50}; g_reply(HV_VUSB_RSP_DATA, 0, c, 9); }
        }
        return;
    }
    if (m->ep & 0x80) {   /* IN: answer with a random part of the request, from the IN stream */
        uint32_t n = 1 + rnd(r) % (m->len ? m->len : 1);
        uint8_t *p = malloc(n);
        for (uint32_t i = 0; i < n; i++) p[i] = pat(2, g_in_sent + i);
        g_in_sent += n;
        g_reply(HV_VUSB_RSP_DATA, m->ep, p, n);
        free(p);
    } else {
        int s = m->ep == 0x02 ? 0 : 1;
        for (uint32_t i = 0; i < m->len && !g_guest_err; i++)
            if (i >= have || ((const uint8_t *)m->data)[i] != pat(s, g_got[s] + i)) { g_err_pos = g_got[s] + i; g_err_ep = m->ep; ST(g_guest_err, 1); }
        g_got[s] += m->len;
        __atomic_add_fetch(&g_pieces, 1, __ATOMIC_SEQ_CST);
        __atomic_add_fetch(&g_acks, 1, __ATOMIC_SEQ_CST);
        g_reply(HV_VUSB_RSP_DATA, m->ep, NULL, 0);   /* the empty "done" of one piece */
    }
}

#ifndef VIRTQ
static void *guest(void *arg) {
    (void)arg;
    g_reply = reply_ring;
    uint64_t r = 12345;
    while (!RD(g_stop)) {
        if (g_stall_pct && rnd(&r) % 100 < (uint32_t)g_stall_pct) { usleep(200 + rnd(&r) % 3000); continue; }   /* the guest's buffers are not posted for a moment */
        HvVusbMsg m;
        if (!hv_vusb_take_request(g_u, &m)) { usleep(100); continue; }
        guest_msg(&m, m.len, &r);
        free(m.data);
    }
    return NULL;
}
#else
/* ---- the guest driver on the real rings ---- */
#define QSZ 256
#define NREQ 64          /* request buffers kept posted */
#define NRSP 64          /* response slots */
#define RSPSLOT 20000
typedef struct { uint64_t desc, avail, used, buf; uint16_t avail_idx, last_used; } GQ;
static GQ gq[2];
static void gq_setup(int qi, uint64_t base, uint64_t buf) {
    gq[qi] = (GQ){.desc = base, .avail = base + 0x1000, .used = base + 0x2000, .buf = buf};
    HvVirtq *q = &g_u->vio.q[qi];
    q->size = QSZ; q->enabled = 1; q->desc = gq[qi].desc; q->avail = gq[qi].avail; q->used = gq[qi].used; q->last_avail = 0;
}
static void gq_post(int qi, uint16_t id, uint64_t addr, uint32_t len, int device_writes) {
    GQ *g = &gq[qi];
    uint8_t *d = GM + g->desc + 16u * id;
    uint16_t flags = device_writes ? 2 : 0, next = 0;
    memcpy(d, &addr, 8); memcpy(d + 8, &len, 4); memcpy(d + 12, &flags, 2); memcpy(d + 14, &next, 2);
    uint8_t *av = GM + g->avail;
    memcpy(av + 4 + 2u * (g->avail_idx % QSZ), &id, 2);
    g->avail_idx++;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n((uint16_t *)(av + 2), g->avail_idx, __ATOMIC_RELEASE);
}
static int gq_next_used(int qi, uint16_t *id, uint32_t *len) {
    GQ *g = &gq[qi];
    uint16_t idx = __atomic_load_n((uint16_t *)(GM + g->used + 2), __ATOMIC_ACQUIRE);
    if (idx == g->last_used) return 0;
    uint8_t *u = GM + g->used + 4 + 8u * (g->last_used % QSZ);
    uint32_t i32; memcpy(&i32, u, 4); memcpy(len, u + 4, 4); *id = (uint16_t)i32;
    g->last_used++;
    return 1;
}
static uint8_t g_rsp_free[NRSP];
static void reply_virtq(uint8_t type, uint8_t ep, const void *data, uint32_t len) {
    for (;;) {   /* a response slot comes back through the used ring of queue 1 once the device has taken it */
        uint16_t id; uint32_t l;
        while (gq_next_used(1, &id, &l)) g_rsp_free[id] = 1;
        for (int i = 0; i < NRSP; i++) if (g_rsp_free[i]) {
            g_rsp_free[i] = 0;
            uint8_t *p = GM + gq[1].buf + (uint64_t)i * RSPSLOT;
            p[0] = type; p[1] = ep; if (len) memcpy(p + 2, data, len);
            gq_post(1, (uint16_t)i, gq[1].buf + (uint64_t)i * RSPSLOT, 2 + len, 0);
            return;
        }
        if (RD(g_stop)) return;
        usleep(50);
    }
}
static void *poller(void *arg) { (void)arg; while (!RD(g_stop)) { hv_virtio_usb_poll(g_u); usleep(30); } return NULL; }
static void *guest(void *arg) {
    (void)arg;
    g_reply = reply_virtq;
    uint64_t r = 12345;
    g_u->vio.status = 4;   /* DRIVER_OK: the device now sees the guest on the bus */
    gq_setup(0, 0x100000, 0x200000);
    gq_setup(1, 0x180000, 0x200000 + (uint64_t)NREQ * (uint64_t)g_bufsz + 4096);
    for (int i = 0; i < NRSP; i++) g_rsp_free[i] = 1;
    for (int i = 0; i < NREQ; i++) gq_post(0, (uint16_t)i, gq[0].buf + (uint64_t)i * (uint64_t)g_bufsz, (uint32_t)g_bufsz, 1);
    pthread_t pt; pthread_create(&pt, NULL, poller, NULL);
    uint8_t *tmp = malloc(70000);
    while (!RD(g_stop)) {
        if (g_stall_pct && rnd(&r) % 100 < (uint32_t)g_stall_pct) { usleep(200 + rnd(&r) % 3000); continue; }   /* the driver does not look at its queue for a moment: buffers stay with the device or unposted */
        uint16_t id; uint32_t written;
        if (!gq_next_used(0, &id, &written)) { usleep(50); continue; }
        if (written == 0) { gq_post(0, id, gq[0].buf + (uint64_t)id * (uint64_t)g_bufsz, (uint32_t)g_bufsz, 1); continue; }   /* the device refused to deliver into this buffer: nothing arrived, nothing to read */
        uint8_t *b = GM + gq[0].buf + (uint64_t)id * (uint64_t)g_bufsz;
        uint32_t len; memcpy(&len, b, 4);
        HvVusbMsg m = {.type = b[5], .ep = b[4], .len = len, .data = NULL};
        uint32_t have = written >= 6 ? written - 6 : 0;
        if (m.ep & 0x80) have = len;   /* an IN request carries no payload */
        else if (have < len) __atomic_add_fetch(&g_truncated_seen, 1, __ATOMIC_SEQ_CST);
        if (!(m.ep & 0x80) && len) { memcpy(tmp, b + 6, have < len ? have : len); m.data = tmp; }
        guest_msg(&m, have, &r);
        gq_post(0, id, gq[0].buf + (uint64_t)id * (uint64_t)g_bufsz, (uint32_t)g_bufsz, 1);   /* the buffer goes back to the device */
    }
    free(tmp);
    pthread_join(pt, NULL);
    return NULL;
}
#endif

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
    if (t->status != LIBUSB_TRANSFER_COMPLETED) { st->bad_status++; st->queued = st->target; }   /* an error ends that stream: nothing more is sent on it */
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

static int g_single;       /* only OUT 0x02 runs: one stream of HV_STREAM_MB (the Cryptex case: one long transfer in one direction) */
static int g_expect_cut;   /* the guest buffer is deliberately too small: the cut must be counted by the device and seen by the driver, and the integrity checks are not applied */
static void run_body(const char *name, int stall_pct) {
    uint64_t mb = getenv("HV_STREAM_MB") ? strtoull(getenv("HV_STREAM_MB"), NULL, 10) : 256;
    g_stall_pct = stall_pct;
#ifdef VIRTQ
    if (getenv("HV_VQ_BUF")) g_bufsz = atoi(getenv("HV_VQ_BUF"));
    g_u = hv_virtio_usb_create(NULL, NULL);
    if (!g_u) { printf("FAIL harness (create)\n"); bad++; return; }
    g_u->vio.q[0].enabled = g_u->vio.q[1].enabled = 1;
#else
    g_u = calloc(1, sizeof *g_u);
    pthread_mutex_init(&g_u->mu, NULL);
    hv_vusb_cv_init(g_u);
    hv_vusb_set_online(g_u, 1);
#endif
    pthread_create(&g_th, NULL, guest, NULL);
#ifdef VIRTQ
    for (int i = 0; i < 400 && !hv_vusb_online(g_u, NULL); i++) usleep(5000);   /* the poller sees DRIVER_OK and brings the port online */
#endif
    hv_libusb_shim_attach(g_u);
    libusb_device **l = NULL;
    if (libusb_get_device_list(NULL, &l) < 1 || libusb_open(l[0], &g_h) != 0) { printf("FAIL harness\n"); bad++; return; }
    uint8_t eps[3] = {0x02, 0x04, 0x81};
    for (int k = 0; k < 3; k++) {
        Stream *st = &g_s[k];
        memset(st, 0, sizeof *st);
        st->s = k; st->ep = eps[k]; st->target = (g_single && k > 0) ? 0 : mb << 20; st->rs = 777 + (uint64_t)k;
        for (int i = 0; i < WIN; i++) { st->slot[i].t = libusb_alloc_transfer(0); st->slot[i].buf = malloc(65536); }
    }
    for (int k = 0; k < 2; k++) for (int i = 0; i < WIN; i++) submit_out(&g_s[k], &g_s[k].slot[i]);
    if (!g_single) { Slot *sl = &g_s[2].slot[0]; sl->busy = 1; libusb_fill_bulk_transfer(sl->t, g_h, 0x81, sl->buf, 16384, in_cb, sl, 0); libusb_submit_transfer(sl->t); }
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
    for (int k = 0; k < 2 && !g_expect_cut; k++) {
        EXPECT(g_s[k].done == g_s[k].target && g_got[k] == g_s[k].target, "%s: OUT 0x%02x delivered %llu of %llu bytes, guest saw %llu", name, g_s[k].ep, (unsigned long long)g_s[k].done, (unsigned long long)g_s[k].target, (unsigned long long)g_got[k]);
        EXPECT(g_s[k].bad_status == 0 && g_s[k].short_xfer == 0, "%s: OUT 0x%02x every transfer completed in full (bad %d, short %d)", name, g_s[k].ep, g_s[k].bad_status, g_s[k].short_xfer);
    }
    if (g_expect_cut) {
        /* The buffer is deliberately too small for a full piece. Passing here means: the device REFUSED the request (counted), the host's transfer ended with an ERROR (not COMPLETED), and the
           guest was never handed a damaged message. It does NOT mean the data arrived: the stream stops at the refusal. */
#ifdef VIRTQ
        EXPECT(hv_vusb_truncated_total(g_u) > 0, "%s: EXPECTED REFUSAL: the device refused %u request(s) that did not fit the guest buffer, none cut", name, hv_vusb_truncated_total(g_u));
        EXPECT(g_s[0].bad_status + g_s[1].bad_status > 0, "%s: EXPECTED REFUSAL: the host's transfer ended with an error (OUT 0x02: %d, OUT 0x04: %d), never COMPLETED for data that was not delivered", name, g_s[0].bad_status, g_s[1].bad_status);
        EXPECT(RD(g_truncated_seen) == 0, "%s: the guest driver never saw a damaged (short) message (%llu)", name, (unsigned long long)RD(g_truncated_seen));
        EXPECT(g_s[0].done < g_s[0].target || g_s[1].done < g_s[1].target, "%s: the stream did NOT complete (done %llu / %llu MiB): this scenario is not a data-transfer success", name, (unsigned long long)(g_s[0].done >> 20), (unsigned long long)(g_s[0].target >> 20));
#endif
        return;
    }
    EXPECT(!g_guest_err, "%s: the guest saw every OUT byte in order, unchanged (first wrong byte: ep 0x%02x position %llu)", name, g_err_ep, (unsigned long long)g_err_pos);
    EXPECT(g_s[2].done >= g_s[2].target && !g_in_err && g_s[2].bad_status == 0, "%s: IN stream %llu bytes in order (bad status %d, first wrong position %llu)", name, (unsigned long long)g_in_got, g_in_bad, (unsigned long long)g_in_err_pos);
#ifdef VIRTQ
    EXPECT(hv_vusb_truncated_total(g_u) == 0 && RD(g_truncated_seen) == 0, "%s: no request was cut by a too-small guest buffer (device counted %u, driver saw %llu short; buffer %d bytes)", name, hv_vusb_truncated_total(g_u), (unsigned long long)RD(g_truncated_seen), g_bufsz);
#endif
    EXPECT(hv_vusb_lost_total(g_u) == 0, "%s: no response was dropped by a full ring (%u)", name, hv_vusb_lost_total(g_u));
}

/* the state one scenario leaves behind is cleared before the next, so scenarios can follow each other in one process (the iPad app runs them from a menu; iOS has no fork) */
static void reset_state(void) {
    ST(g_stop, 0); g_got[0] = g_got[1] = 0; g_in_sent = 0; g_guest_err = 0; g_err_pos = 0; g_err_ep = 0; g_pieces = g_acks = 0;
    g_in_got = 0; g_in_err = 0; g_in_err_pos = 0; g_in_bad = 0; g_single = 0; g_expect_cut = 0; g_reply = NULL;
#ifdef VIRTQ
    g_truncated_seen = 0; g_bufsz = 16390 + 16; memset(gq, 0, sizeof gq); memset(GM, 0, GM_SIZE);
#endif
    memset(g_s, 0, sizeof g_s);
    g_h = NULL;
}
#ifdef VIRTQ
/* More refusals in ONE delivery pass than a 16-entry list holds, with the 17th and later refusals on endpoints not seen before: 20 requests on OUT 1 first, then one each on OUT 2..15.
   Every endpoint must get its ABORT (before the fix only the first 16 refusals were remembered, so OUT 2..15 ended in silence). An IN request carries no payload, so it fits even
   an 8-byte buffer and is NOT refused. Device level, no shim. */
static void many_refused(void) {
    g_bufsz = 8;
    g_u = hv_virtio_usb_create(NULL, NULL);
    if (!g_u) { printf("FAIL harness (create)\n"); bad++; return; }
    g_u->vio.q[0].enabled = g_u->vio.q[1].enabled = 1;
    g_u->vio.status = 4;
    gq_setup(0, 0x100000, 0x200000);
    gq_setup(1, 0x180000, 0x300000);
    for (int i = 0; i < 40; i++) gq_post(0, (uint16_t)i, gq[0].buf + (uint64_t)i * 64, 8, 1);
    hv_virtio_usb_poll(g_u);
    for (int i = 0; i < 400 && !hv_vusb_online(g_u, NULL); i++) { hv_virtio_usb_poll(g_u); usleep(2000); }
    EXPECT(hv_vusb_online(g_u, NULL), "many_refused: the port is online");
    uint8_t payload[100]; memset(payload, 0x5a, sizeof payload);
    int sent = 0;
    for (int i = 0; i < 20; i++) sent += hv_vusb_send(g_u, HV_VUSB_REQ_DATA, 1, payload, sizeof payload) >= 0;
    for (int e = 2; e <= 15; e++) sent += hv_vusb_send(g_u, HV_VUSB_REQ_DATA, (uint8_t)e, payload, sizeof payload) >= 0;
    for (int i = 0; i < 200; i++) hv_virtio_usb_poll(g_u);
    int aborted = 0;
    for (int e = 1; e <= 15; e++) {
        HvVusbMsg m = {0};
        if (hv_vusb_recv(g_u, (uint8_t)e, &m, 500) == 1 && m.type == HV_VUSB_RSP_ABORT) aborted++;
        free(m.data);
    }
    EXPECT(sent == 34 && hv_vusb_truncated_total(g_u) == 34, "many_refused: %d requests queued, device refused %u of them, none cut", sent, hv_vusb_truncated_total(g_u));
    EXPECT(aborted == 15, "many_refused: each of the 15 endpoints got its ABORT, also those first refused after the 16th refusal (%d did)", aborted);
    hv_vusb_set_online(g_u, 0);
}
#endif
#ifdef VIRTQ
/* A guest buffer whose second part is not mapped: header written, payload not. The request must NOT complete as good (ABORT for the endpoint, buffer back empty), and a connection
   change must keep a transfer of the old connection out of the new one (send_bound / recv_ex by session). Device level. */
/* The driver side of a virtqueue against the device from several host threads at once: the poll tick, a vCPU-style queue notify, and a sender, with a driver thread (this one) posting buffers
   with release stores and reading used entries after an acquire load. 150000 requests through a 256-entry ring wrap the 16-bit indexes twice. Every request must arrive exactly once, in
   order, with its own bytes; nothing may be refused, cut or skipped. This is the host side of the ordering guarantees (data, used index, completion); it says nothing about guest JIT code. */
static void *ro_poll(void *a) { (void)a; while (!RD(g_stop)) { hv_virtio_usb_poll(g_u); usleep(20); } return NULL; }
static void *ro_notify(void *a) { (void)a; while (!RD(g_stop)) { g_u->vio.notify(&g_u->vio, 0); usleep(3); } return NULL; }
static uint64_t RO_N = 150000u;   /* HV_RO_N overrides (millions for a long soak) */
static void *ro_send(void *a) {
    (void)a;
    for (uint64_t s = 0; s < RO_N && !RD(g_stop); ) {
        int r = hv_vusb_send(g_u, HV_VUSB_REQ_DATA, 2, &s, 8);
        if (r == 0) s++; else usleep(20);
    }
    return NULL;
}
static void ring_order(void) {
    if (getenv("HV_RO_N")) RO_N = strtoull(getenv("HV_RO_N"), NULL, 10);
    g_u = hv_virtio_usb_create(NULL, NULL);
    if (!g_u) { printf("FAIL harness (create)\n"); bad++; return; }
    g_u->vio.q[0].enabled = g_u->vio.q[1].enabled = 1;
    g_u->vio.status = 4;
    gq_setup(0, 0x100000, 0x200000);
    gq_setup(1, 0x180000, 0x300000);
    enum { NB = 64, BSZ = 64 };
    for (int i = 0; i < NB; i++) gq_post(0, (uint16_t)i, gq[0].buf + (uint64_t)i * BSZ, BSZ, 1);
    for (int i = 0; i < 400 && !hv_vusb_online(g_u, NULL); i++) { hv_virtio_usb_poll(g_u); usleep(1000); }
    pthread_t a, b, c; pthread_create(&a, NULL, ro_poll, NULL); pthread_create(&b, NULL, ro_notify, NULL); pthread_create(&c, NULL, ro_send, NULL);
    uint64_t expect = 0, wrong = 0, badlen = 0; int64_t t0 = (int64_t)time(NULL);
    while (expect < RO_N && (int64_t)time(NULL) - t0 < (int64_t)(100 + RO_N / 20000)) {
        uint16_t id; uint32_t written;
        if (!gq_next_used(0, &id, &written)) { usleep(5); continue; }
        uint8_t *p = GM + gq[0].buf + (uint64_t)id * BSZ;
        uint32_t len; memcpy(&len, p, 4); uint64_t seq; memcpy(&seq, p + 6, 8);
        if (written != 14 || len != 8 || p[4] != 2) badlen++;
        if (seq != expect) { if (wrong++ < 3) printf("note: ring_order: expected %llu got %llu\n", (unsigned long long)expect, (unsigned long long)seq); expect = seq; }
        expect++;
        gq_post(0, id, gq[0].buf + (uint64_t)id * BSZ, BSZ, 1);
    }
    ST(g_stop, 1); pthread_join(c, NULL); pthread_join(b, NULL); pthread_join(a, NULL);
    EXPECT(expect == RO_N && wrong == 0 && badlen == 0, "ring_order: %llu requests, each once, in order, with its own bytes (out of order %llu, wrong length/endpoint %llu)", (unsigned long long)expect, (unsigned long long)wrong, (unsigned long long)badlen);
    EXPECT(g_u->vio.q[0].dup_skipped == 0 && g_u->out_short == 0 && g_u->out_pushfail == 0 && hv_vusb_truncated_total(g_u) == 0, "ring_order: nothing skipped, cut, refused or lost (dup %u short %u pushfail %u cut %u)", g_u->vio.q[0].dup_skipped, g_u->out_short, g_u->out_pushfail, hv_vusb_truncated_total(g_u));
    hv_vusb_set_online(g_u, 0);
}
/* The same traffic while the connection is reset again and again (guest goes off and on the bus: the session changes, queued requests are dropped). Requests may be dropped, but none may arrive twice
   or out of order, no request of an ended connection may be delivered after a newer one, and nothing may crash or leak (ASan/TSan builds). */
static volatile int g_ro_sender_done;
static void *rr_reset(void *a) { (void)a; while (!RD(g_ro_sender_done)) { hv_vusb_set_online(g_u, 0); usleep(300); hv_vusb_set_online(g_u, 1); usleep(1500); } return NULL; }
static void *rr_send(void *a) {
    (void)a;
    uint64_t s = 0;
    while (s < RO_N) {
        uint32_t sess = 0;
        if (!hv_vusb_online(g_u, &sess)) { usleep(100); continue; }
        int r = hv_vusb_send_bound(g_u, HV_VUSB_REQ_DATA, 2, &s, 8, sess);
        if (r == 0) s++; else if (r == HV_VUSB_E_OFFLINE) usleep(50); else usleep(20);
    }
    ST(g_ro_sender_done, 1);
    return NULL;
}
/* The driver writing the queue's configuration registers (the same values again) through the device's MMIO entry while the device processes the queue from other threads: without the queue lock
   this is a data race on the queue state (TSan reports it) and a 64-bit address written in two halves can be read torn. Not a full virtio reset (the harness driver keeps its ring indexes). */
static void *rr_cfg(void *a) {
    (void)a;
    while (!RD(g_ro_sender_done)) {
        HvPciDev *p = &g_u->vio.pci;
        p->bar_write(p, 4, 0x16, 0, 2);                                        /* queue_select = 0 */
        p->bar_write(p, 4, 0x20, gq[0].desc & 0xffffffffu, 4);  p->bar_write(p, 4, 0x24, gq[0].desc >> 32, 4);
        p->bar_write(p, 4, 0x28, gq[0].avail & 0xffffffffu, 4); p->bar_write(p, 4, 0x2c, gq[0].avail >> 32, 4);
        p->bar_write(p, 4, 0x30, gq[0].used & 0xffffffffu, 4);  p->bar_write(p, 4, 0x34, gq[0].used >> 32, 4);
        usleep(200);
    }
    return NULL;
}
static void ring_reset(void) {
    if (getenv("HV_RO_N")) RO_N = strtoull(getenv("HV_RO_N"), NULL, 10); else RO_N = 40000;
    g_u = hv_virtio_usb_create(NULL, NULL);
    if (!g_u) { printf("FAIL harness (create)\n"); bad++; return; }
    g_u->vio.q[0].enabled = g_u->vio.q[1].enabled = 1;
    g_u->vio.status = 4;
    gq_setup(0, 0x100000, 0x200000);
    gq_setup(1, 0x180000, 0x300000);
    enum { NB = 64, BSZ = 64 };
    for (int i = 0; i < NB; i++) gq_post(0, (uint16_t)i, gq[0].buf + (uint64_t)i * BSZ, BSZ, 1);
    for (int i = 0; i < 400 && !hv_vusb_online(g_u, NULL); i++) { hv_virtio_usb_poll(g_u); usleep(1000); }
    pthread_t a, b, c, r, f; pthread_create(&a, NULL, ro_poll, NULL); pthread_create(&b, NULL, ro_notify, NULL); pthread_create(&c, NULL, rr_send, NULL); pthread_create(&r, NULL, rr_reset, NULL); pthread_create(&f, NULL, rr_cfg, NULL);
    int64_t last = -1; uint64_t got = 0, dup = 0, back = 0; int64_t t0 = (int64_t)time(NULL), idle = 0;
    while ((int64_t)time(NULL) - t0 < (int64_t)(60 + RO_N / 5000)) {
        uint16_t id; uint32_t written;
        if (!gq_next_used(0, &id, &written)) { if (RD(g_ro_sender_done) && ++idle > 20000) break; usleep(5); continue; }
        idle = 0;
        uint8_t *p = GM + gq[0].buf + (uint64_t)id * BSZ;
        if (written == 14) { uint64_t seq; memcpy(&seq, p + 6, 8); if ((int64_t)seq == last) dup++; else if ((int64_t)seq < last) back++; last = (int64_t)seq; got++; }
        gq_post(0, id, gq[0].buf + (uint64_t)id * BSZ, BSZ, 1);
    }
    ST(g_ro_sender_done, 1); ST(g_stop, 1);
    pthread_join(c, NULL); pthread_join(r, NULL); pthread_join(f, NULL); pthread_join(b, NULL); pthread_join(a, NULL);
    EXPECT(got > 0 && dup == 0 && back == 0, "ring_reset: %llu requests delivered across many connection resets, none twice (%llu), none out of order (%llu)", (unsigned long long)got, (unsigned long long)dup, (unsigned long long)back);
    EXPECT(g_u->out_short == 0 && g_u->vio.q[0].dup_skipped == 0, "ring_reset: no short write and no repeated head (short %u dup %u); responses/ABORTs of ended connections dropped: %u", g_u->out_short, g_u->vio.q[0].dup_skipped, g_u->stale_dropped);
    hv_vusb_set_online(g_u, 0);
}
static void dup_head(void) {
    g_u = hv_virtio_usb_create(NULL, NULL);
    if (!g_u) { printf("FAIL harness (create)\n"); bad++; return; }
    HvVirtio *v = &g_u->vio; v->q[0].enabled = v->q[1].enabled = 1; v->status = 4;
    gq_setup(0, 0x100000, 0x200000);
    HvVirtqElem e;
    gq_post(0, 3, 0x200000, 64, 1);           /* an entry naming head 3 ... */
    v->q[0].out[3] = 1;                       /* ... which is still outstanding */
    int taken = 0; for (int i = 0; i < 200; i++) { taken += hv_virtq_pop(v, 0, &e); usleep(1000); }   /* ~0.2 s: well inside HV_VIRTQ_DUP_MS */
    EXPECT(taken == 0 && v->q[0].last_avail == 0, "dup_head: an entry naming an outstanding head is not handed out again and stays in place for later (taken %d, last_avail %u)", taken, v->q[0].last_avail);
    v->q[0].out[3] = 0;                       /* the first request completed meanwhile: it was a slot seen too early */
    EXPECT(hv_virtq_pop(v, 0, &e) == 1 && e.head == 3 && v->q[0].last_avail == 1 && v->q[0].dup_skipped == 0, "dup_head: once the head is free the same entry is taken normally, nothing skipped");
    v->q[0].out[3] = 0;
    gq_post(0, 5, 0x200100, 64, 1); v->q[0].out[5] = 1;
    int r = 0; r += hv_virtq_pop(v, 0, &e); usleep((HV_VIRTQ_DUP_MS + 100) * 1000); r += hv_virtq_pop(v, 0, &e);
    EXPECT(r == 0 && v->q[0].dup_skipped == 1 && v->q[0].last_avail == 2 && v->q[0].out[5] == 1, "dup_head: a repeat that does not go away is skipped once it has stayed %d ms, counted, and the first request keeps its head (skipped %u)", HV_VIRTQ_DUP_MS, v->q[0].dup_skipped);
    hv_vusb_set_online(g_u, 0);
}
static void short_and_session(void) {
    g_u = hv_virtio_usb_create(NULL, NULL);
    if (!g_u) { printf("FAIL harness (create)\n"); bad++; return; }
    g_u->vio.q[0].enabled = g_u->vio.q[1].enabled = 1;
    g_u->vio.status = 4;
    gq_setup(0, 0x100000, 0x200000);
    gq_setup(1, 0x180000, 0x300000);
    gq_post(0, 0, (uint64_t)GM_SIZE - 8, 16, 1);   /* 16 bytes, only the first 8 are inside guest memory */
    for (int i = 0; i < 400 && !hv_vusb_online(g_u, NULL); i++) { hv_virtio_usb_poll(g_u); usleep(2000); }
    uint32_t s1 = 0; hv_vusb_online(g_u, &s1);
    uint8_t pl[10]; memset(pl, 0x33, sizeof pl);
    EXPECT(hv_vusb_send_bound(g_u, HV_VUSB_REQ_DATA, 1, pl, sizeof pl, s1) == 0, "short_write: a request for the current connection is queued");
    for (int i = 0; i < 50; i++) hv_virtio_usb_poll(g_u);
    HvVusbMsg m = {0}; int got = hv_vusb_recv_ex(g_u, 1, 0, &m, 500, s1, NULL); free(m.data);
    EXPECT(g_u->out_short == 1 && got == 1 && m.type == HV_VUSB_RSP_ABORT, "short_write: the write that did not fit into guest memory was refused and answered with ABORT (short %u, got %d, type %d)", g_u->out_short, got, m.type);
    hv_vusb_set_online(g_u, 0);
    for (int i = 0; i < 100 && !hv_vusb_online(g_u, NULL); i++) { hv_vusb_set_online(g_u, 1); }
    uint32_t s2 = 0; hv_vusb_online(g_u, &s2);
    EXPECT(s2 != s1, "session_bind: a new connection has another session (%u -> %u)", s1, s2);
    EXPECT(hv_vusb_send_bound(g_u, HV_VUSB_REQ_DATA, 1, pl, sizeof pl, s1) == HV_VUSB_E_OFFLINE, "session_bind: a piece of the OLD connection is refused, nothing enters the new stream");
    hv_vusb_put_response(g_u, HV_VUSB_RSP_DATA, 1, "x", 1);
    HvVusbMsg n2 = {0};
    EXPECT(hv_vusb_recv_ex(g_u, 1, 0, &n2, 50, s1, NULL) == -1, "session_bind: a transfer of the old connection does not take the new connection's answer");
    EXPECT(hv_vusb_recv_ex(g_u, 1, 0, &n2, 50, s2, NULL) == 1, "session_bind: the new connection's own transfer gets it"); free(n2.data);
    uint32_t before = g_u->stale_dropped;
    hv_vusb_put_response_session(g_u, HV_VUSB_RSP_ABORT, 1, NULL, 0, s1);   /* an ABORT / response made for the connection that has ended */
    EXPECT(g_u->stale_dropped == before + 1 && hv_vusb_recv_ex(g_u, 1, 0, &n2, 50, s2, NULL) == 0, "session_bind: an ABORT made for the old connection is not registered in the new one (dropped %u)", g_u->stale_dropped);
    hv_vusb_set_online(g_u, 0);
}
/* The sequence check on what is written to the guest: mux v2 packets numbered 5,6,7,7,9 (a repeat and a hole) must count two anomalies; 0,1,2 after a setup packet none. Device level. */
static void mux_pkt(uint8_t *b, uint32_t proto, uint16_t seq) {
    memset(b, 0, 40);
    b[0] = (uint8_t)(proto >> 24); b[1] = (uint8_t)(proto >> 16); b[2] = (uint8_t)(proto >> 8); b[3] = (uint8_t)proto;
    b[7] = 40; b[8] = 0xfe; b[9] = 0xed; b[10] = 0xfa; b[11] = 0xce; b[12] = (uint8_t)(seq >> 8); b[13] = (uint8_t)seq;
}
static void seq_check(void) {
    g_u = hv_virtio_usb_create(NULL, NULL);
    if (!g_u) { printf("FAIL harness (create)\n"); bad++; return; }
    g_u->vio.q[0].enabled = g_u->vio.q[1].enabled = 1;
    g_u->vio.status = 4;
    gq_setup(0, 0x100000, 0x200000);
    gq_setup(1, 0x180000, 0x300000);
    for (int i = 0; i < 40; i++) gq_post(0, (uint16_t)i, gq[0].buf + (uint64_t)i * 256, 256, 1);
    for (int i = 0; i < 400 && !hv_vusb_online(g_u, NULL); i++) { hv_virtio_usb_poll(g_u); usleep(2000); }
    uint8_t b[40];
    uint16_t seqs[] = {5, 6, 7, 7, 9};
    for (int i = 0; i < 5; i++) { mux_pkt(b, 6, seqs[i]); hv_vusb_send(g_u, HV_VUSB_REQ_DATA, 4, b, 40); }
    for (int i = 0; i < 50; i++) hv_virtio_usb_poll(g_u);
    EXPECT(g_u->seq_anom == 2, "seq_check: 5,6,7,7,9 -> the repeat and the hole are counted (%u anomalies)", g_u->seq_anom);
    uint32_t before = g_u->seq_anom;
    mux_pkt(b, 2, 0); hv_vusb_send(g_u, HV_VUSB_REQ_DATA, 4, b, 40);
    for (int s = 1; s <= 2; s++) { mux_pkt(b, 6, (uint16_t)s); hv_vusb_send(g_u, HV_VUSB_REQ_DATA, 4, b, 40); }
    for (int i = 0; i < 50; i++) hv_virtio_usb_poll(g_u);
    EXPECT(g_u->seq_anom == before, "seq_check: a setup packet restarts the numbering, 0,1,2 are clean (%u anomalies)", g_u->seq_anom);
    hv_vusb_set_online(g_u, 0);
}
#endif
static void scenario(const char *sc);
static void run(const char *name, int stall_pct) {
    run_body(name, stall_pct);
    if (g_h) {   /* give back what the scenario opened; the device object of the fake guest is left (small) because the shim keeps its pointer until the next attach */
        for (int k = 0; k < 3; k++) for (int i = 0; i < WIN; i++) { if (g_s[k].slot[i].t) libusb_free_transfer(g_s[k].slot[i].t); free(g_s[k].slot[i].buf); g_s[k].slot[i].t = NULL; g_s[k].slot[i].buf = NULL; }
        libusb_close(g_h); g_h = NULL;
    }
    /* end this scenario's connection so the shim forgets its per-endpoint state (answers still owed, requests it believes outstanding) before the next scenario */
    if (g_u) { hv_vusb_set_online(g_u, 0); libusb_device **l = NULL; ssize_t n = libusb_get_device_list(NULL, &l); if (n >= 0 && l) libusb_free_device_list(l, 1); }
}

/* 0 = ran, -1 = unknown scenario. "all" runs every scenario of this build one after the other in this process. */
static int scenario_one(const char *sc) {
    reset_state();
    unsetenv("HV_VQ_BUF");
    if (!strcmp(sc, "stream")) run("stream", 3);
    else if (!strcmp(sc, "single")) { g_single = 1; run("single", 3); }
    else if (!strcmp(sc, "stall_heavy")) run("stall_heavy", 40);
#ifdef VIRTQ
    else if (!strcmp(sc, "exact_buf")) { setenv("HV_VQ_BUF", "16390", 1); run("exact_buf", 3); }   /* the smallest buffer that holds a 16 KiB piece and its 6-byte header */
    else if (!strcmp(sc, "small_buf")) { setenv("HV_VQ_BUF", "16384", 1); g_expect_cut = 1; run("small_buf", 3); }
    else if (!strcmp(sc, "many_refused")) many_refused();
#ifdef VIRTQ
    else if (!strcmp(sc, "seq_check")) seq_check();
    else if (!strcmp(sc, "short_session")) short_and_session();
    else if (!strcmp(sc, "dup_head")) dup_head();
    else if (!strcmp(sc, "ring_order")) ring_order();
    else if (!strcmp(sc, "ring_reset")) ring_reset();
#endif
    else if (!strcmp(sc, "big_buf")) { setenv("HV_VQ_BUF", "70000", 1); run("big_buf", 3); }
#endif
    else return -1;
    return 0;
}
static const char *const ALL[] = {"stream", "single", "stall_heavy",
#ifdef VIRTQ
    "exact_buf", "small_buf", "big_buf", "many_refused", "seq_check", "short_session", "dup_head", "ring_order", "ring_reset",
#endif
    NULL};
static int scenario_run(const char *sc) {
    if (strcmp(sc, "all")) return scenario_one(sc);
    for (int i = 0; ALL[i]; i++) { printf("note: scenario %s\n", ALL[i]); scenario_one(ALL[i]); }
    return 0;
}

#ifdef REFTEST_LIB
/* Entry for the iPad reference app. Runs one scenario (or "all"), `mb` MiB per stream, output text into out. Returns 0 when every check passed, 1 when one failed, 64 for an unknown scenario. */
int hv_reftest_usb(const char *sc, unsigned long mb, char *out, size_t cap) {
    char v[32]; snprintf(v, sizeof v, "%lu", mb ? mb : 64); setenv("HV_STREAM_MB", v, 1);
    g_out = out; g_out_cap = cap; g_out_len = 0; if (cap) out[0] = 0;
    bad = 0;
    if (scenario_run(sc) != 0) { printf("unknown scenario\n"); return 64; }
    printf(bad ? "FAILED %d\n" : "ALL PASSED\n", bad);
    return bad ? 1 : 0;
}
#else
void hv_libusb_set_strict_queue(int on);
int main(int argc, char **argv) {
    const char *sc = argc > 1 ? argv[1] : "stream";
    hv_libusb_set_strict_queue(1);   /* D18: the stalls here fill the ring on purpose; waiting for room is the Android restore runner's (strict) mode, the origin/main default fails such a transfer at once */
    if (scenario_run(sc) != 0) { printf("unknown scenario\n"); return 64; }
    printf(bad ? "FAILED %d\n" : "ALL PASSED\n", bad);
    return bad ? 1 : 0;
}
#endif
