/* usbmuxd's send path on its own: device.c send_packet() -> usb.c usb_send_ex() -> libusb submit -> tx_callback, with a MOCK libusb whose submit can be made to fail on demand and whose transfers the test
   completes by hand with any status. It pins down what the restore depends on and what no other test reaches:
     - a packet that was NOT handed to the USB layer takes no sequence number (no hole the device would report as "detected duplicate packet") and its buffer is freed exactly once
     - a packet that WAS queued takes its number even if the trailing zero-length packet then fails, and its buffer is then owned by the transfer (freed once, by the completion callback)
     - the zero-length packet's own buffer is not leaked when its submit fails
     - every non-COMPLETED completion marks the device dead and frees the buffer once; COMPLETED does not
     - setup packets reset the counters; a protocol-1 device has no sequence numbers; an oversize packet is refused before anything is submitted
   Build and run under ASan+LSan (leaks and double frees are failures). Exit 0 only when every check passes. */
#define _GNU_SOURCE 1
#include <libusb.h>
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

struct usb_device; struct mux_device;
struct usb_device *hv_t_mkusb(int mps); int hv_t_alive(struct usb_device *); int hv_t_pending(struct usb_device *); void hv_t_freeusb(struct usb_device *);
struct mux_device *hv_t_mkdev(struct usb_device *, int); int hv_t_send(struct mux_device *, int, void *, const void *, int);
uint16_t hv_t_txseq(struct mux_device *); uint16_t hv_t_rxseq(struct mux_device *); void hv_t_settx(struct mux_device *, uint16_t);
unsigned hv_t_wire_txseq(const void *); unsigned hv_t_wire_total(const void *);

static int bad;
#define EXPECT(c, ...) do { int ok_ = !!(c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)

/* ---- mock libusb ---- */
static int g_script[8], g_nscript, g_si;   /* results the next submits return (0 = accept); past the end: accept */
static struct libusb_transfer *g_x[32]; static int g_nx;   /* accepted, not yet completed */
static int g_rec, g_nwire; static unsigned g_wire[200000];
static int g_allocs, g_frees, g_submits, g_sync;   /* g_sync: a submit completes inside the call (the completion frees the buffer before send_packet returns) */
struct libusb_transfer *libusb_alloc_transfer(int n) { (void)n; __atomic_fetch_add(&g_allocs, 1, __ATOMIC_RELAXED); return calloc(1, sizeof(struct libusb_transfer)); }
void libusb_free_transfer(struct libusb_transfer *t) { __atomic_fetch_add(&g_frees, 1, __ATOMIC_RELAXED); free(t); }
int libusb_submit_transfer(struct libusb_transfer *t) {
    if (g_rec) { int k = __atomic_fetch_add(&g_nwire, 1, __ATOMIC_RELAXED); if (k < 200000) g_wire[k] = hv_t_wire_txseq(t->buffer); t->status = LIBUSB_TRANSFER_COMPLETED; t->actual_length = t->length; t->callback(t); return 0; }
    g_submits++;
    int r = g_si < g_nscript ? g_script[g_si++] : 0;
    if (r == 0 && g_sync) { t->status = LIBUSB_TRANSFER_COMPLETED; t->actual_length = t->length; t->callback(t); return 0; }
    if (r == 0) g_x[g_nx++] = t;
    return r;
}
const char *libusb_error_name(int e) { (void)e; return "mock error"; }
/* complete the i-th accepted transfer with `status` (the library frees it and its buffer through tx_callback) */
static void complete(int i, enum libusb_transfer_status st) {
    struct libusb_transfer *t = g_x[i];
    t->status = st; t->actual_length = st == LIBUSB_TRANSFER_COMPLETED ? t->length : 0;
    for (int k = i; k + 1 < g_nx; k++) g_x[k] = g_x[k + 1];
    g_nx--;
    t->callback(t);
}
static void script(int n, ...) { g_nscript = n; g_si = 0; __builtin_va_list ap; __builtin_va_start(ap, n); for (int i = 0; i < n; i++) g_script[i] = __builtin_va_arg(ap, int); __builtin_va_end(ap); }
static void reset_counts(void) { g_nscript = g_si = g_nx = 0; g_allocs = g_frees = g_submits = 0; }

/* a version-2 (16-byte header) packet with n payload bytes; hdrlen for MUX_PROTO_VERSION is 12, setup has none, so use setup (proto 2) for the exact sizes and version (proto 0) elsewhere */
#define PROTO_VERSION 0
#define PROTO_SETUP 2
#define PROTO_TCP 6

static char g_big9[16384];
/* the Y700 case: one thread sends 16259-byte data packets (16 mux + 20 tcp + 16223 payload), the others 36-byte ACKs (headers only) */
static void *sender9(void *p) { static int who; int me = __atomic_fetch_add(&who, 1, __ATOMIC_RELAXED); char hdr[64] = {0}; for (int i = 0; i < 10000; i++) { if (me == 0) hv_t_send((struct mux_device *)p, PROTO_TCP, hdr, g_big9, 16223); else hv_t_send((struct mux_device *)p, PROTO_TCP, hdr, NULL, 0); } return NULL; }

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    char hdr[64] = {0}; static char data[20000];
    /* ---- 1. not queued: no sequence number used, buffer freed once ---- */
    { reset_counts(); struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 2); hv_t_settx(d, 7);
      script(1, -1);
      int r = hv_t_send(d, PROTO_SETUP, hdr, "x", 1);
      EXPECT(r < 0, "1 submit refused: send_packet returns an error (%d)", r);
      EXPECT(hv_t_txseq(d) == 0, "1 a setup packet that never left leaves tx_seq at the reset value 0, not 8 (%u)", hv_t_txseq(d));
      hv_t_settx(d, 7); script(1, -1);
      r = hv_t_send(d, PROTO_TCP, hdr, "x", 1);
      EXPECT(r < 0 && hv_t_txseq(d) == 7, "1 a packet that was not queued does not take sequence number 7 (tx_seq stays %u)", hv_t_txseq(d));
      EXPECT(g_submits == 2 && g_nx == 0 && g_allocs == g_frees, "1 nothing pending, transfer freed (allocs %d frees %d)", g_allocs, g_frees);
      EXPECT(hv_t_alive(u), "1 a refused submit does not by itself kill the device object");
      hv_t_freeusb(u); free(d); }
    /* ---- 2. queued, no ZLP: the number is taken, the buffer belongs to the transfer ---- */
    { reset_counts(); struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 2); hv_t_settx(d, 5);
      int r = hv_t_send(d, PROTO_TCP, hdr, "abc", 3);
      EXPECT(r > 0 && g_nx == 1 && hv_t_txseq(d) == 6, "2 queued: returns the length (%d), tx_seq 5 -> %u, one transfer pending", r, hv_t_txseq(d));
      EXPECT(hv_t_wire_txseq(g_x[0]->buffer) == 5 && hv_t_wire_total(g_x[0]->buffer) == (unsigned)r, "2 the packet on the wire carries sequence 5 and length %d", r);
      complete(0, LIBUSB_TRANSFER_COMPLETED);
      EXPECT(hv_t_alive(u) && hv_t_pending(u) == 0 && g_allocs == g_frees, "2 COMPLETED: device alive, nothing pending, buffer and transfer freed (allocs %d frees %d)", g_allocs, g_frees);
      hv_t_freeusb(u); free(d); }
    /* ---- 3. every non-COMPLETED status marks the device dead and frees once ---- */
    { enum libusb_transfer_status st[] = {LIBUSB_TRANSFER_ERROR, LIBUSB_TRANSFER_TIMED_OUT, LIBUSB_TRANSFER_CANCELLED, LIBUSB_TRANSFER_STALL, LIBUSB_TRANSFER_NO_DEVICE, LIBUSB_TRANSFER_OVERFLOW};
      const char *nm[] = {"ERROR", "TIMED_OUT", "CANCELLED", "STALL", "NO_DEVICE", "OVERFLOW"};
      for (int k = 0; k < 6; k++) { reset_counts(); struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 2);
        hv_t_send(d, PROTO_TCP, hdr, "abc", 3); complete(0, st[k]);
        EXPECT(!hv_t_alive(u) && hv_t_pending(u) == 0 && g_allocs == g_frees, "3 %s: device marked dead, nothing pending, freed once", nm[k]);
        hv_t_freeusb(u); free(d); } }
    /* ---- 4. a ZLP is needed (total a multiple of wMaxPacketSize): both submits, both complete ---- */
    { reset_counts(); struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 2);
      int hdrbytes = 16 + 20;   /* tcp-protocol packet: 16-byte mux header + 20-byte tcp header */
      int n = 512 - hdrbytes;
      int r = hv_t_send(d, PROTO_TCP, hdr, data, n);
      EXPECT(r == 512 && g_nx == 2 && hv_t_txseq(d) == 1, "4 a %d-byte packet is a multiple of 512: data + zero-length packet pending (%d), tx_seq 1 (%u)", r, g_nx, hv_t_txseq(d));
      EXPECT(g_x[1]->length == 0, "4 the second transfer is the zero-length packet");
      complete(0, LIBUSB_TRANSFER_COMPLETED); complete(0, LIBUSB_TRANSFER_COMPLETED);
      EXPECT(hv_t_alive(u) && hv_t_pending(u) == 0 && g_allocs == g_frees, "4 both complete: nothing pending, both buffers and transfers freed (allocs %d frees %d)", g_allocs, g_frees);
      hv_t_freeusb(u); free(d); }
    /* ---- 5. the ZLP submit fails after the data was queued ---- */
    { reset_counts(); struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 2); hv_t_settx(d, 9);
      script(2, 0, -1);
      int r = hv_t_send(d, PROTO_TCP, hdr, data, 512 - 36);
      EXPECT(r < 0, "5 ZLP refused: send_packet reports an error (%d)", r);
      EXPECT(hv_t_txseq(d) == 10, "5 the data packet WAS queued, so its number 9 is used (tx_seq 9 -> %u)", hv_t_txseq(d));
      EXPECT(g_nx == 1 && hv_t_pending(u) == 1, "5 exactly the data transfer is pending (%d)", g_nx);
      complete(0, LIBUSB_TRANSFER_COMPLETED);   /* ASan: a double free of the data buffer (caller + callback) would abort here */
      EXPECT(hv_t_pending(u) == 0 && g_allocs == g_frees, "5 completing it frees its buffer once; the ZLP's own buffer is not leaked (allocs %d frees %d)", g_allocs, g_frees);
      hv_t_freeusb(u); free(d); }
    /* ---- 6. consecutive packets: no hole after a refused one ---- */
    { reset_counts(); struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 2);
      hv_t_send(d, PROTO_SETUP, hdr, "s", 1);   /* resets to 0, takes 0 -> tx_seq 1 */
      script(1, -1); int r2 = hv_t_send(d, PROTO_TCP, hdr, "b", 1); (void)r2;   /* refused */
      int r3 = hv_t_send(d, PROTO_TCP, hdr, "c", 1);
      EXPECT(g_nx == 2 && r3 > 0, "6 two packets pending (the refused one is not among them)");
      EXPECT(hv_t_wire_txseq(g_x[0]->buffer) == 0 && hv_t_wire_txseq(g_x[1]->buffer) == 1, "6 the wire sequence is 0, 1 with no gap (%u, %u)", hv_t_wire_txseq(g_x[0]->buffer), hv_t_wire_txseq(g_x[1]->buffer));
      EXPECT(hv_t_rxseq(d) == 0xFFFF, "6 a setup packet sets rx_seq to 0xFFFF (%#x)", hv_t_rxseq(d));
      complete(0, LIBUSB_TRANSFER_COMPLETED); complete(0, LIBUSB_TRANSFER_COMPLETED);
      hv_t_freeusb(u); free(d); }
    /* ---- 7. protocol 1: no sequence numbers; an oversize packet is refused before submit ---- */
    { reset_counts(); struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 1); hv_t_settx(d, 3);
      int r = hv_t_send(d, PROTO_TCP, hdr, "abc", 3);
      EXPECT(r > 0 && hv_t_txseq(d) == 3, "7 a version-1 device keeps tx_seq untouched (%u)", hv_t_txseq(d));
      complete(0, LIBUSB_TRANSFER_COMPLETED);
      reset_counts(); hv_t_settx(d, 3);
      r = hv_t_send(d, PROTO_TCP, hdr, data, 20000);
      EXPECT(r < 0 && g_submits == 0 && g_allocs == 0 && hv_t_txseq(d) == 3, "7 a packet over the 16384-byte MTU is refused before anything is submitted (r %d, submits %d)", r, g_submits);
      hv_t_freeusb(u); free(d); }
    /* ---- 8. the completion runs inside the submit (buffer freed before send_packet returns): nothing may touch the buffer afterwards (ASan: use-after-free) ---- */
    { reset_counts(); g_sync = 1; struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 2); hv_t_settx(d, 7);
      int r = hv_t_send(d, PROTO_SETUP, hdr, "abc", 3);
      EXPECT(r > 0 && g_allocs == g_frees && g_nx == 0, "8 immediate completion: send ok, every buffer and transfer freed (allocs %d frees %d)", g_allocs, g_frees);
      g_sync = 0; hv_t_freeusb(u); free(d); }
    /* ---- 9. two threads send at once (client data and the USB-side ACKs both call send_packet): every packet must leave with its own number, 0..N-1 each exactly once ---- */
    { reset_counts(); g_rec = 1; g_nwire = 0; struct usb_device *u = hv_t_mkusb(512); struct mux_device *d = hv_t_mkdev(u, 2); hv_t_settx(d, 60000);   /* start near the 16-bit end: the run wraps */
      pthread_t th[4]; for (int i = 0; i < 4; i++) pthread_create(&th[i], NULL, sender9, d);
      for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
      int n = g_nwire, dup = 0, miss = 0; static unsigned char seen[200000];
      for (int i = 0; i < n && i < 200000; i++) { unsigned k = (g_wire[i] - 60000u) & 0xffff; if (k >= 200000 || seen[k]++) dup++; }
      for (int i = 0; i < n; i++) if (!seen[i]) miss++;
      EXPECT(n == 4 * 10000 && dup == 0 && miss == 0 && hv_t_txseq(d) == (uint16_t)(60000 + n), "9 four concurrent senders: %d packets, %d duplicate numbers, %d holes, next number %u", n, dup, miss, hv_t_txseq(d));
      g_rec = 0; hv_t_freeusb(u); free(d); }
    printf(bad ? "FAILED %d\n" : "ALL PASSED\n", bad);
    return bad != 0;
}
