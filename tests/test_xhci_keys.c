/* Keyboard report path of devices/xhci.c (hv_xhci_key / hv_xhci_key_linux) without a VM: the report sequence for key down/up,
   modifiers, rollover, queue-full coalescing and the Linux->HID table. Guest consumption is NOT tested here (needs a guest). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../devices/xhci.c"

void hv_pci_init(HvPciDev *d, uint16_t v, uint16_t dv, uint32_t c, uint16_t sv, uint16_t si) { (void)d; (void)v; (void)dv; (void)c; (void)sv; (void)si; }
void hv_pci_add_bar(HvPciDev *d, int b, uint64_t s, int i) { (void)d; (void)b; (void)s; (void)i; }
int hv_pcie_attach(HvPcie *p, HvPciDev *d) { (void)p; (void)d; return 0; }
void hv_pci_set_intx(HvPciDev *d, int l) { (void)d; (void)l; }
/* flat 1 MiB of "guest RAM" so the delivery path (transfer ring -> buffer -> event ring) really runs */
static uint8_t gmem[1 << 20];
void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t len) { (void)m; return pa + len <= sizeof gmem ? gmem + pa : NULL; }
int hv_phys_read(HvMachine *m, uint64_t pa, void *b, unsigned l) { (void)m; if (pa + l > sizeof gmem) return -1; memcpy(b, gmem + pa, l); return 0; }
int hv_phys_write(HvMachine *m, uint64_t pa, const void *b, unsigned l) { (void)m; if (pa + l > sizeof gmem) return -1; memcpy(gmem + pa, b, l); return 0; }
static int wakes;
void hv_machine_wake(HvMachine *m) { (void)m; wakes++; }

static int bad;
#define EXPECT(c, ...) do { int ok_ = !!(c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)

static HvXhci *mk(void) { HvXhci *x = calloc(1, sizeof *x); pthread_mutex_init(&x->mu, NULL); x->m = NULL; hv_xhci_configure(x, 0, 0); return x; }
static const uint8_t *rep(HvXhci *x, unsigned i) { return x->reports[(x->rhead + i) % HV_XHCI_REPORTS]; }
static unsigned pend(HvXhci *x) { return x->rtail - x->rhead; }

/* A device as the guest leaves it after enumeration: slot 1 = keyboard, endpoint IN running, ring at 0x2000, event ring (16 entries) at 0x4000. */
#define RING 0x2000u
#define EVR 0x4000u
#define BUFS 0x8000u
static HvXhci *mk_ready(void) {
    HvXhci *x = mk(); memset(gmem, 0, sizeof gmem);
    x->dev[0].slot = 1; x->dev[0].ep_running[KBD_DCI_IN] = 1; x->dev[0].ep[KBD_DCI_IN].dequeue = RING; x->dev[0].ep[KBD_DCI_IN].ccs = 1;
    x->intr[0].erstsz = 1; x->intr[0].erstba = 0x3000; x->intr[0].seg_base = EVR; x->intr[0].seg_size = 16; x->intr[0].pcs = 1;
    uint64_t ent[2] = {EVR, 16}; memcpy(gmem + 0x3000, ent, 16);
    return x;
}
/* the guest driver posts n Normal TRBs (8-byte buffers at BUFS + 16*i) starting at ring index `from`, cycle bit 1, IOC */
static void post(unsigned from, unsigned n) {
    for (unsigned i = from; i < from + n; i++) { uint32_t t[4] = {BUFS + 16 * i, 0, 8, (uint32_t)TRB_NORMAL << 10 | 1u | 1u << 5}; memcpy(gmem + RING + 16 * i, t, 16); }
}
static uint32_t ev_w(unsigned i, int w) { uint32_t v; memcpy(&v, gmem + EVR + 16 * i + 4 * w, 4); return v; }


/* ===================== guest-side driver model: enumeration through the real register/command/transfer paths ===================== */
#define G_DCBAA 0x10000u
#define G_CMD 0x11000u
#define G_EVR 0x12000u
#define G_ERST 0x13000u
#define G_INPUT 0x14000u
#define G_OUT(slot) (0x15000u + 0x1000u * (slot))     /* output device contexts */
#define G_EP0(slot) (0x20000u + 0x1000u * (slot))     /* control ring of the device in `slot` */
#define G_INR(slot) (0x28000u + 0x1000u * (slot))     /* interrupt IN ring */
#define G_BUF 0x40000u
#define G_EVN 128
static unsigned g_cmd_i, g_ev_i, g_ep0_i[3], g_in_i[3], g_buf_next;
static uint32_t g_ev_cycle;
static void g_w32(uint64_t pa, uint32_t v) { memcpy(gmem + pa, &v, 4); }
static void g_trb(uint64_t pa, uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3) { uint32_t t[4] = {d0, d1, d2, d3}; memcpy(gmem + pa, t, 16); }
/* a driver that has reset the controller and started it: DCBAA, command ring, one event ring of G_EVN entries */
static HvXhci *g_start(int force_intr0, int tablet) {
    HvXhci *x = calloc(1, sizeof *x); pthread_mutex_init(&x->mu, NULL); x->pci.opaque = x; memset(gmem, 0, sizeof gmem);
    g_cmd_i = g_ev_i = g_buf_next = 0; g_ev_cycle = 1; memset(g_ep0_i, 0, sizeof g_ep0_i); memset(g_in_i, 0, sizeof g_in_i);
    hv_xhci_configure(x, force_intr0, tablet);
    uint64_t ent[2] = {G_EVR, G_EVN}; memcpy(gmem + G_ERST, ent, 16);
    bar_write(&x->pci, 0, OP + 0x30, G_DCBAA, 8);
    bar_write(&x->pci, 0, OP + 0x18, (uint64_t)G_CMD | 1, 8);
    bar_write(&x->pci, 0, RT + 0x20 + 0x08, 1, 4);
    bar_write(&x->pci, 0, RT + 0x20 + 0x10, G_ERST, 4);
    bar_write(&x->pci, 0, RT + 0x20 + 0x14, 0, 4);
    bar_write(&x->pci, 0, RT + 0x20 + 0x18, G_EVR, 4);
    bar_write(&x->pci, 0, OP + 0, 5, 4);   /* run + INTE: the port status change events appear now */
    return x;
}
/* next event on ring 0 that is not a port status change; returns its 4 words */
static int g_next_event(uint32_t w[4]) {
    for (;;) {
        memcpy(w, gmem + G_EVR + 16 * (g_ev_i % G_EVN), 16);
        if ((w[3] & 1) != g_ev_cycle) return 0;
        g_ev_i++; if (g_ev_i % G_EVN == 0) g_ev_cycle ^= 1;
        if (((w[3] >> 10) & 0x3f) != TRB_PORT_STATUS) return 1;
    }
}
/* one command; returns the completion code and (via *slot) the slot id */
static int g_cmd(HvXhci *x, uint32_t type, uint32_t slot_in, uint64_t ptr, uint32_t extra, int *slot) {
    g_trb(G_CMD + 16 * g_cmd_i++, (uint32_t)ptr, (uint32_t)(ptr >> 32), 0, type << 10 | slot_in << 24 | extra | 1);
    bar_write(&x->pci, 0, DB, 0, 4);
    uint32_t w[4];
    if (!g_next_event(w) || ((w[3] >> 10) & 0x3f) != TRB_CMD_COMPLETION) return -1;
    if (slot) *slot = (int)(w[3] >> 24);
    return (int)(w[2] >> 24);
}
/* Enable Slot + Address Device on root port `port`; the slot's control ring starts empty at G_EP0(slot). Returns the slot or a negative code. */
static int g_enumerate(HvXhci *x, int port) {
    int slot = 0, cc = g_cmd(x, TRB_ENABLE_SLOT, 0, 0, 0, &slot);
    if (cc != CC_SUCCESS) return -cc - 100;
    uint64_t out = G_OUT(slot); memcpy(gmem + G_DCBAA + 8 * slot, &out, 8);
    memset(gmem + G_INPUT, 0, 0x400);
    g_w32(G_INPUT + 4, 3);                           /* add slot + ep0 */
    g_w32(G_INPUT + 32 + 4, (uint32_t)port << 16);   /* slot context: root hub port */
    uint64_t deq = (uint64_t)G_EP0(slot) | 1; memcpy(gmem + G_INPUT + 64 + 8, &deq, 8);
    cc = g_cmd(x, TRB_ADDRESS_DEVICE, (uint32_t)slot, G_INPUT, 0, NULL);
    return cc == CC_SUCCESS ? slot : -cc;
}
/* a control transfer on the device in `slot`: Setup (immediate data), Data IN (if wlen), Status. Returns the number of bytes the device wrote (or -1 if the endpoint stalled: a STALL completion). */
static int g_control(HvXhci *x, int slot, uint8_t type, uint8_t req, uint16_t value, uint16_t index, uint16_t wlen, uint8_t *out) {
    uint64_t base = G_EP0(slot) + 16ull * g_ep0_i[slot];
    uint64_t buf = G_BUF + 0x400ull * (g_buf_next++ % 64);
    uint8_t su[8] = {type, req, (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)index, (uint8_t)(index >> 8), (uint8_t)wlen, (uint8_t)(wlen >> 8)};
    uint32_t s0, s1; memcpy(&s0, su, 4); memcpy(&s1, su + 4, 4);
    memset(gmem + buf, 0xee, 0x400);
    g_trb(base, s0, s1, 8, (uint32_t)TRB_SETUP << 10 | 1u << 6 | 1u);
    unsigned n = 1;
    int in = (type & 0x80) != 0;
    uint64_t data_trb = base + 16 * n;
    if (wlen) g_trb(base + 16 * n++, (uint32_t)buf, 0, wlen, (uint32_t)TRB_DATA << 10 | (in ? 1u << 16 : 0) | 1u << 2 | 1u);   /* ISP: a short answer completes with a residual */
    g_trb(base + 16 * n++, 0, 0, 0, (uint32_t)TRB_STATUS << 10 | 1u << 5 | (wlen && in ? 0 : 1u << 16) | 1u);
    g_ep0_i[slot] += n;
    bar_write(&x->pci, 0, DB + 4 * slot, 1, 4);
    uint32_t w[4]; int stalled = 0, got = in ? wlen : 0;
    while (g_next_event(w)) if (((w[3] >> 10) & 0x3f) == TRB_TRANSFER_EVENT) {
        if ((w[2] >> 24) == CC_STALL) stalled = 1;
        if ((w[2] >> 24) == CC_SHORT_PACKET && w[0] == (uint32_t)data_trb) got = wlen - (int)(w[2] & 0xffffff);
    }
    if (stalled) {   /* what a driver does: Reset Endpoint, then Set TR Dequeue past the failed transfer */
        g_cmd(x, TRB_RESET_EP, (uint32_t)slot, 0, 1u << 16, NULL);
        uint64_t nd = (G_EP0(slot) + 16ull * g_ep0_i[slot]) | 1;
        g_cmd(x, TRB_SET_TR_DEQUEUE, (uint32_t)slot, nd, 1u << 16, NULL);
        return -1;
    }
    if (out) memcpy(out, gmem + buf, (size_t)got);
    return got;
}
/* the exact bytes the device wrote: compare against the descriptor, byte for byte (0xee fill = untouched) */
static int g_ctl_bytes(HvXhci *x, int slot, uint8_t type, uint8_t req, uint16_t value, uint16_t index, uint16_t wlen, const uint8_t *want, int want_len) {
    uint64_t buf_next = G_BUF + 0x400ull * (g_buf_next % 64);
    int r = g_control(x, slot, type, req, value, index, wlen, NULL);
    return r == want_len && memcmp(gmem + buf_next, want, (size_t)want_len) == 0;
}
/* Configure Endpoint: add EP1 IN (DCI 3) with its transfer ring at G_INR(slot); then Set Configuration through ep0 */
static int g_configure(HvXhci *x, int slot) {
    memset(gmem + G_INPUT, 0, 0x400);
    g_w32(G_INPUT + 4, 1u | 1u << 3);
    uint64_t deq = (uint64_t)G_INR(slot) | 1; memcpy(gmem + G_INPUT + 32 * 4 + 8, &deq, 8);
    int cc = g_cmd(x, TRB_CONFIGURE_EP, (uint32_t)slot, G_INPUT, 0, NULL);
    if (cc != CC_SUCCESS) return cc;
    return g_control(x, slot, 0x00, 9, 1, 0, 0, NULL) == 0 ? CC_SUCCESS : -1;
}
/* the driver posts one 8-byte buffer on the IN ring and rings its doorbell; returns the buffer's guest address */
static uint64_t g_post_in(HvXhci *x, int slot, int ring_bell) {
    uint64_t buf = G_BUF + 0x10000ull + 16ull * (g_buf_next++ % 4096);
    memset(gmem + buf, 0xee, 8);
    g_trb(G_INR(slot) + 16ull * g_in_i[slot]++, (uint32_t)buf, 0, 8, (uint32_t)TRB_NORMAL << 10 | 1u << 5 | 1u);
    if (ring_bell) bar_write(&x->pci, 0, DB + 4 * slot, 3, 4);
    return buf;
}

/* a tiny HID report-descriptor walker: total input bits (main item 0x81 with the current report size and count), and the logical max of the last 16-bit field */
static int hid_input_bits(const uint8_t *d, int n, int *x_max) {
    int size = 0, count = 0, bits = 0, lmax = 0;
    for (int i = 0; i < n;) {
        uint8_t b = d[i]; int sz = b & 3; if (sz == 3) sz = 4; int tag = b & 0xfc;
        int v = 0; for (int k = 0; k < sz; k++) v |= d[i + 1 + k] << (8 * k);
        if (tag == 0x74) size = v; else if (tag == 0x94) count = v; else if (tag == 0x24 || tag == 0x25) lmax = v;
        else if (tag == 0x80 && !(v & 1)) { bits += size * count; if (size == 16 && x_max) *x_max = lmax; }
        else if (tag == 0x80) bits += 0;   /* constant padding counted below */
        if (tag == 0x80 && (v & 1)) bits += size * count;
        i += 1 + sz;
    }
    return bits;
}

static void tablet_tests(void) {
    /* ---- descriptors ---- */
    { int xmax = 0;
      EXPECT(sizeof tab_report_desc == 74, "tablet report descriptor is 74 bytes (QEMU usb-tablet's HID descriptor wDescriptorLength)");
      EXPECT(hid_input_bits(tab_report_desc, sizeof tab_report_desc, &xmax) == 8 * TAB_REPORT_LEN && xmax == 0x7fff, "report descriptor: 5 buttons + 3 padding + X 16 + Y 16 + wheel 8 = 48 input bits = 6 bytes, X/Y logical max 0x7fff");
      EXPECT(tab_report_desc[0] == 0x05 && tab_report_desc[1] == 0x01 && tab_report_desc[2] == 0x09 && tab_report_desc[3] == 0x02 && tab_report_desc[sizeof tab_report_desc - 1] == 0xc0 && tab_report_desc[sizeof tab_report_desc - 2] == 0xc0,
             "report descriptor opens with Generic Desktop / Mouse (Application collection) and closes both collections");
      EXPECT(tab_config_desc[2] == sizeof tab_config_desc && tab_config_desc[9 + 5] == 3 && tab_config_desc[9 + 6] == 0 && tab_config_desc[9 + 7] == 0, "config: total 34 bytes, interface class HID, subclass 0 (no boot interface), protocol 0");
      EXPECT(tab_config_desc[18 + 6] == 0x22 && tab_config_desc[18 + 7] == sizeof tab_report_desc && tab_config_desc[18 + 8] == 0 && tab_config_desc[29] == 0x81 && tab_config_desc[30] == 3 && tab_config_desc[31] == 8, "HID descriptor names a 74-byte report descriptor; EP1 IN, interrupt, 8-byte packets");
      EXPECT(tab_device_desc[8] == 0x27 && tab_device_desc[9] == 0x06 && tab_device_desc[10] == 1 && tab_device_desc[11] == 0, "device descriptor: vendor 0x0627, product 0x0001 (QEMU usb-tablet)"); }
    /* ---- default controller: one port, the tablet does not exist ---- */
    { HvXhci *x = g_start(0, 0);
      uint32_t hcs1 = (uint32_t)bar_read(&x->pci, 0, 4, 4), hcs2 = 0; (void)hcs2;
      EXPECT((hcs1 >> 24) == 1 && (hcs1 & 0xff) == HV_XHCI_SLOTS && ((hcs1 >> 8) & 0x7ff) == HV_XHCI_INTRS, "default (tablet OFF): MaxPorts = 1, MaxSlots/MaxIntrs unchanged");
      EXPECT(bar_read(&x->pci, 0, PORTREGS, 4) != 0 && bar_read(&x->pci, 0, PORTREGS + 16, 4) == 0 && bar_read(&x->pci, 0, XECP + 8, 4) == (1u | 1u << 8), "default: PORTSC1 present, PORTSC2 reads 0, Supported Protocol capability says 1 port");
      int s1 = g_enumerate(x, 1);
      EXPECT(s1 == 1, "default: the keyboard enumerates in slot 1 on port 1");
      int cc2 = 0; { int sl = 0; int c = g_cmd(x, TRB_ENABLE_SLOT, 0, 0, 0, &sl); if (c == CC_SUCCESS) { uint64_t out = G_OUT(sl); memcpy(gmem + G_DCBAA + 8 * sl, &out, 8); memset(gmem + G_INPUT, 0, 0x400); g_w32(G_INPUT + 4, 3); g_w32(G_INPUT + 32 + 4, 2u << 16); cc2 = g_cmd(x, TRB_ADDRESS_DEVICE, (uint32_t)sl, G_INPUT, 0, NULL); } }
      EXPECT(cc2 == CC_TRB_ERROR, "default: Address Device for root port 2 fails (TRB error): there is no second device");
      hv_xhci_tablet_abs(x, 100, 100); hv_xhci_tablet_button(x, 0, 1); hv_xhci_tablet_wheel(x, 1); hv_xhci_tablet_move_rel(x, 5, 5, 1920, 1080);
      char st[600]; size_t w = hv_xhci_tablet_status(x, st, sizeof st);
      EXPECT(!hv_xhci_tablet_ready(x) && !hv_xhci_tablet_ready(NULL), "no tablet: never ready");
    EXPECT(!hv_xhci_tablet_present(x) && x->ttail == 0 && x->tab_events == 0 && w == 0 && st[0] == 0, "default: tablet calls are no-ops, nothing queued, no tablet status line");
      free(x); }
    /* ---- tablet ON: two ports, two slots, each device answers with its own descriptors ---- */
    HvXhci *x = g_start(0, 1);
    { uint32_t hcs1 = (uint32_t)bar_read(&x->pci, 0, 4, 4);
      EXPECT((hcs1 >> 24) == 2 && bar_read(&x->pci, 0, PORTREGS + 16, 4) != 0 && bar_read(&x->pci, 0, PORTREGS + 32, 4) == 0 && bar_read(&x->pci, 0, XECP + 8, 4) == (1u | 2u << 8),
             "tablet ON: MaxPorts = 2, PORTSC1 and PORTSC2 present, PORTSC3 reads 0, Supported Protocol capability says 2 ports"); }
    EXPECT(hv_xhci_tablet_present(x) && !hv_xhci_tablet_ready(x), "tablet present but the guest has not enumerated it: not ready (the relative mouse keeps working)");
    int s1 = g_enumerate(x, 1), s2 = g_enumerate(x, 2);
    EXPECT(s1 == 1 && s2 == 2 && x->dev[0].slot == 1 && x->dev[1].slot == 2 && x->dev[1].ep[1].dequeue == G_EP0(2), "tablet ON: keyboard in slot 1 (port 1), tablet in slot 2 (port 2), separate control rings");
    EXPECT(g_ctl_bytes(x, 1, 0x80, 6, 1 << 8, 0, 18, device_desc, 18) && g_ctl_bytes(x, 2, 0x80, 6, 1 << 8, 0, 18, tab_device_desc, 18), "GET_DESCRIPTOR(device): slot 1 returns the keyboard's, slot 2 the tablet's descriptor");
    EXPECT(g_ctl_bytes(x, 2, 0x80, 6, 2 << 8, 0, 255, tab_config_desc, 34) && g_ctl_bytes(x, 2, 0x81, 6, 0x22 << 8, 0, 255, tab_report_desc, sizeof tab_report_desc) && g_ctl_bytes(x, 2, 0x81, 6, 0x21 << 8, 0, 255, tab_config_desc + 18, 9),
           "tablet: configuration descriptor, HID report descriptor (74 bytes) and HID descriptor read back byte-exact over endpoint 0");
    { uint8_t s[40]; int n = 0;
      static const char *want = "QEMU USB Tablet"; uint8_t exp[64]; exp[0] = (uint8_t)(2 + 2 * strlen(want)); exp[1] = 3; for (size_t i = 0; i < strlen(want); i++) exp[2 + 2 * i] = (uint8_t)want[i], exp[3 + 2 * i] = 0;
      n = g_ctl_bytes(x, 2, 0x80, 6, 3 << 8 | 2, 0x0409, 255, exp, exp[0]);
      (void)s; EXPECT(n, "tablet: product string 'QEMU USB Tablet'"); }
    EXPECT(g_configure(x, 1) == CC_SUCCESS && g_configure(x, 2) == CC_SUCCESS && x->dev[0].configured == 1 && x->dev[1].configured == 1 && x->dev[0].ep_running[KBD_DCI_IN] && x->dev[1].ep_running[TAB_DCI_IN],
           "both devices: Configure Endpoint + SET_CONFIGURATION(1); each has its own interrupt IN endpoint running");
    EXPECT(hv_xhci_tablet_ready(x), "tablet addressed and configured by the guest: ready");
    { int run = x->dev[1].ep_running[TAB_DCI_IN]; x->dev[1].ep_running[TAB_DCI_IN] = 0; EXPECT(!hv_xhci_tablet_ready(x), "configured but the IN endpoint is not running: not ready"); x->dev[1].ep_running[TAB_DCI_IN] = run; EXPECT(hv_xhci_tablet_ready(x), "IN endpoint running again: ready"); }
    /* HID class requests */
    { EXPECT(g_control(x, 2, 0x21, 11, 0, 0, 0, NULL) == 0 && x->dev[1].protocol == 0, "tablet: SET_PROTOCOL(boot=0) accepted and remembered");
      uint8_t o[4] = {0}; int n = g_control(x, 2, 0xa1, 3, 0, 0, 1, o); EXPECT(n == 1 && o[0] == 0, "tablet: GET_PROTOCOL answers 0 (boot) after SET_PROTOCOL(0)");
      g_control(x, 2, 0x21, 11, 1, 0, 0, NULL); n = g_control(x, 2, 0xa1, 3, 0, 0, 1, o); EXPECT(n == 1 && o[0] == 1, "tablet: SET_PROTOCOL(report=1) -> GET_PROTOCOL answers 1");
      g_control(x, 2, 0x21, 10, 0x7d00, 0, 0, NULL); n = g_control(x, 2, 0xa1, 2, 0, 0, 1, o); EXPECT(n == 1 && o[0] == 0x7d && x->dev[1].ctl.set_idle == 1, "tablet: SET_IDLE(duration 0x7d) remembered, GET_IDLE returns it");
      n = g_control(x, 1, 0xa1, 3, 0, 0, 1, o); EXPECT(n == 1 && o[0] == 1, "keyboard: GET_PROTOCOL still answers 1 (unchanged behaviour)");
      EXPECT(g_control(x, 2, 0x80, 6, 6 << 8, 0, 10, NULL) == -1 && x->dev[1].ctl.stalled == 1 && x->dev[0].ctl.stalled == 0, "tablet: a device-qualifier request is stalled (full speed only), counted on the tablet only; the endpoint recovers (Reset Endpoint + Set TR Dequeue)");
      EXPECT(g_control(x, 2, 0x80, 6, 1 << 8, 0, 18, NULL) == 18, "tablet: endpoint 0 works again after the stall");
      EXPECT(x->dev[1].ctl.get_dev_desc >= 2 && x->dev[1].ctl.get_report_desc == 1 && x->dev[1].ctl.set_config == 1 && x->dev[1].ctl.set_protocol == 2 && x->dev[1].ctl.total == x->dev[1].ctl.get_dev_desc + x->dev[1].ctl.get_cfg_desc + x->dev[1].ctl.get_str_desc + x->dev[1].ctl.get_report_desc + x->dev[1].ctl.set_config + x->dev[1].ctl.set_idle + x->dev[1].ctl.set_protocol + x->dev[1].ctl.set_report + x->dev[1].ctl.get_report + x->dev[1].ctl.other,
             "tablet ep0 counters are its own and add up to the number of requests"); }
    /* ---- reports ---- */
    EXPECT(hv_xhci_tablet_pending(x) == 0 && hv_xhci_tablet_pending(NULL) == 0, "tablet pending: 0 before any report");
    hv_xhci_tablet_abs(x, 0x4000, 0x2000);
    EXPECT(hv_xhci_tablet_pending(x) == 1, "tablet pending: 1 after a position report is queued, until the guest has a buffer");
    { uint64_t b0 = g_post_in(x, 2, 0);
      hv_xhci_poll(x);
      EXPECT(hv_xhci_tablet_pending(x) == 0, "tablet pending: 0 once the report was copied into the guest's buffer and the event posted");
      EXPECT(x->tab_delivered == 1 && gmem[b0] == 0 && gmem[b0 + 1] == 0x00 && gmem[b0 + 2] == 0x40 && gmem[b0 + 3] == 0x00 && gmem[b0 + 4] == 0x20 && gmem[b0 + 5] == 0 && gmem[b0 + 6] == 0xee,
             "absolute move to (0x4000, 0x2000): 6-byte report [buttons 0, X lo 00, X hi 40, Y lo 00, Y hi 20, wheel 0], 7th byte untouched");
      uint32_t ev[4]; int ok = 0; while (g_next_event(ev)) if (((ev[3] >> 10) & 0x3f) == TRB_TRANSFER_EVENT && ((ev[3] >> 16) & 0x1f) == TAB_DCI_IN && (ev[3] >> 24) == 2 && (ev[2] >> 24) == CC_SHORT_PACKET) ok++;
      EXPECT(ok == 1, "the transfer event names slot 2, endpoint IN, completion code short packet (6 of 8 bytes)");
      EXPECT(x->dev[0].ep[KBD_DCI_IN].dequeue == G_INR(1) && x->delivered == 0, "the keyboard's ring and counters were not touched by the tablet report"); }
    { hv_xhci_tablet_abs(x, -5, 99999);
      uint64_t b = g_post_in(x, 2, 1);
      EXPECT(gmem[b + 1] == 0 && gmem[b + 2] == 0 && gmem[b + 3] == 0xff && gmem[b + 4] == 0x7f, "out-of-range positions are clamped to X=0, Y=0x7fff (doorbell path delivers too)");
      hv_xhci_tablet_button(x, 0, 1); hv_xhci_tablet_button(x, 1, 1); hv_xhci_tablet_button(x, 2, 1); hv_xhci_tablet_button(x, 1, 0); hv_xhci_tablet_button(x, 0, 0); hv_xhci_tablet_button(x, 2, 0); hv_xhci_tablet_button(x, 3, 1);
      uint64_t bb[6]; for (int i = 0; i < 6; i++) bb[i] = g_post_in(x, 2, 0);
      hv_xhci_poll(x);
      static const uint8_t want_btn[6] = {1, 3, 7, 5, 4, 0};
      int okb = 1; for (int i = 0; i < 6; i++) okb &= gmem[bb[i]] == want_btn[i] && gmem[bb[i] + 3] == 0xff && gmem[bb[i] + 4] == 0x7f;
      EXPECT(okb && x->tab_delivered == 8, "buttons: left=1, +right=3, +middle=7, right up=5, left up=4, middle up=0, in order; position repeated in every report; button 3 ignored"); }
    { hv_xhci_tablet_wheel(x, 3); hv_xhci_tablet_wheel(x, -2); hv_xhci_tablet_wheel(x, 500); hv_xhci_tablet_wheel(x, 0);
      uint64_t bb[3]; for (int i = 0; i < 3; i++) bb[i] = g_post_in(x, 2, 0);
      hv_xhci_poll(x);
      EXPECT(gmem[bb[0] + 5] == 3 && gmem[bb[1] + 5] == 0xfe && gmem[bb[2] + 5] == 127, "wheel: +3, -2 (0xfe), +500 clamped to +127; zero produces no report");
      hv_xhci_tablet_abs(x, 1, 1); bb[0] = g_post_in(x, 2, 0); hv_xhci_poll(x);
      EXPECT(gmem[bb[0] + 5] == 0, "the wheel is a per-report delta: the next report carries 0"); }
    /* relative feed (what the touch closed loop sends): pixels of a 1920x1080 display -> 0..0x7fff */
    { hv_xhci_tablet_abs(x, 0, 0);
      hv_xhci_tablet_move_rel(x, 959, 539, 1920, 1080);   /* about the centre */
      uint16_t cx = x->tx, cy = x->ty;
      EXPECT(cx == (959 * 32767 + 959) / 1919 && cy == (539 * 32767 + 539) / 1079 && cx > 16300 && cx < 16500 && cy > 16300 && cy < 16500, "move_rel 959,539 px on 1920x1080 from the corner lands at about the centre (%u,%u)", cx, cy);
      hv_xhci_tablet_move_rel(x, -100000, 100000, 1920, 1080);
      EXPECT(x->tx == 0 && x->ty == 0x7fff, "move_rel clamps at the display edges");
      hv_xhci_tablet_abs(x, 0, 0); hv_xhci_tablet_move_rel(x, 1919, 1079, 1920, 1080);
      EXPECT(x->tx == 0x7fff && x->ty == 0x7fff, "the last pixel (1919,1079) is exactly 0x7fff,0x7fff");
      hv_xhci_tablet_move_rel(x, -1919, -1079, 1920, 1080);
      EXPECT(x->tx == 0 && x->ty == 0, "and back to exactly 0,0 (symmetric rounding)");
      uint16_t px = x->tx; hv_xhci_tablet_move_rel(x, 1, 0, 1920, 1080); hv_xhci_tablet_move_rel(x, 0, 0, 1, 1);
      EXPECT(x->tx == px + 17 && x->ty == 0, "one pixel is 17 units of 0x7fff on a 1920 px wide display; a degenerate display size is ignored");
      /* drain what was queued so far so the queue assertions below start clean */
      for (int i = 0; i < 40 && x->thead != x->ttail; i++) { g_post_in(x, 2, 0); hv_xhci_poll(x); } }
    /* starvation, then coalescing of a full queue keeps the final state */
    { uint64_t d0 = x->tab_delivered;
      for (unsigned i = 0; i < HV_XHCI_REPORTS + 10; i++) { hv_xhci_tablet_abs(x, 100 + (int)i, 200); if (i % 100 == 0) hv_xhci_tablet_wheel(x, 1); }
      hv_xhci_poll(x);
      EXPECT(x->tab_delivered == d0 && x->tab_starved_polls >= 1 && x->ttail - x->thead == HV_XHCI_REPORTS && x->tab_coalesced > 0, "no buffers posted: nothing delivered, a starved poll is counted, the queue is capped at %d with the overflow coalesced", HV_XHCI_REPORTS);
      const uint8_t *last = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS];
      EXPECT(last[1] == (uint8_t)(100 + HV_XHCI_REPORTS + 9) && last[2] == (uint8_t)((100 + HV_XHCI_REPORTS + 9) >> 8), "the newest report holds the FINAL position (no stale end state)");
      int wsum = 0; for (unsigned i = x->thead; i != x->ttail; i++) wsum += (int8_t)x->treports[i % HV_XHCI_REPORTS][5];
      EXPECT(wsum == 3, "wheel deltas queued before and during coalescing add up (3 notches in total, none lost)");
      for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) g_post_in(x, 2, 0);
      hv_xhci_poll(x);
      EXPECT(x->thead == x->ttail && x->tab_delivered == d0 + HV_XHCI_REPORTS, "after the guest posts enough buffers the whole backlog drains"); }
    /* full tablet queue (guest not reading). Before the fix move+down+up collapsed into ONE report (the click vanished). Now: moves merge/drop, button transitions and their order survive. */
    { EXPECT(x->tbuttons == 0 && x->tdel_btn == 0 && hv_xhci_tablet_pending(x) == 0, "precondition: empty queue, no button held");
      for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) hv_xhci_tablet_abs(x, 1000 + (int)i, 500);
      uint64_t c0 = x->tab_coalesced; hv_xhci_tablet_abs(x, 2000, 700); hv_xhci_tablet_button(x, 0, 1); hv_xhci_tablet_button(x, 0, 0);
      unsigned n = HV_XHCI_REPORTS;
      const uint8_t *e2 = x->treports[(x->ttail - 3) % HV_XHCI_REPORTS], *e1 = x->treports[(x->ttail - 2) % HV_XHCI_REPORTS], *e0 = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS];
      EXPECT(hv_xhci_tablet_pending(x) == n && x->tab_refused == 0 && x->tab_coalesced == c0 + 3 && x->tbuttons == 0, "full queue: move merged into the newest move, then 2 oldest moves dropped; nothing refused (coalesced +3)");
      EXPECT(e2[0] == 0 && e2[1] == (2000 & 0xff) && e2[2] == (2000 >> 8) && e1[0] == 1 && e1[1] == (2000 & 0xff) && e1[2] == (2000 >> 8) && e0[0] == 0 && e0[1] == (2000 & 0xff) && e0[2] == (2000 >> 8),
             "the last three reports are: move to 2000 (btn 0), DOWN at 2000, UP at 2000 - the click survives in order");
      EXPECT(x->treports[x->thead % HV_XHCI_REPORTS][1] == (uint8_t)((1000 + 2) & 0xff) && x->treports[x->thead % HV_XHCI_REPORTS][2] == (uint8_t)((1000 + 2) >> 8), "the two OLDEST moves (1000, 1001) were the ones dropped");
      for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) g_post_in(x, 2, 0);
      hv_xhci_poll(x); EXPECT(hv_xhci_tablet_pending(x) == 0 && x->tdel_btn == 0, "backlog drained"); }
    /* drag with a full queue: DOWN, 255 moves, extra moves, UP: button state and position order preserved */
    { hv_xhci_tablet_button(x, 0, 1);
      for (unsigned i = 0; i < HV_XHCI_REPORTS - 1; i++) hv_xhci_tablet_abs(x, 3000 + (int)i, 900);
      uint64_t c0 = x->tab_coalesced; hv_xhci_tablet_abs(x, 4000, 950); hv_xhci_tablet_abs(x, 4100, 960);
      EXPECT(hv_xhci_tablet_pending(x) == HV_XHCI_REPORTS && x->tab_coalesced == c0 + 2 && x->tab_refused == 0 && (x->treports[x->thead % HV_XHCI_REPORTS][0] & 1) && x->treports[(x->ttail - 1) % HV_XHCI_REPORTS][1] == (4100 & 0xff),
             "drag, queue full: the DOWN stays at the head; extra moves merge into the newest drag move (newest position kept)");
      hv_xhci_tablet_button(x, 0, 0);
      const uint8_t *up = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS], *dn = x->treports[x->thead % HV_XHCI_REPORTS];
      int ok = 1; for (unsigned i = x->thead + 1; i != x->ttail - 1; i++) if (x->treports[i % HV_XHCI_REPORTS][0] != 1) ok = 0;
      EXPECT(hv_xhci_tablet_pending(x) == HV_XHCI_REPORTS && dn[0] == 1 && up[0] == 0 && up[1] == (4100 & 0xff) && ok && x->tab_refused == 0, "drag, queue full: UP appended after the final drag position (oldest drag move dropped), head is still the DOWN, everything between is button-down moves");
      for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) g_post_in(x, 2, 0);
      hv_xhci_poll(x); EXPECT(hv_xhci_tablet_pending(x) == 0, "backlog drained"); }
    /* a queue of pure button transitions cannot make room: the new report is refused and counted, never merged */
    { for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) hv_xhci_tablet_button(x, 0, (int)(i & 1) ^ 1);   /* down,up,... ends with up */
      uint8_t before[8]; memcpy(before, x->treports[(x->ttail - 1) % HV_XHCI_REPORTS], 8);
      hv_xhci_tablet_abs(x, 5000, 5);   /* newest is an UP transition: cannot be overwritten */
      hv_xhci_tablet_button(x, 0, 1);
      char st[2048]; hv_xhci_tablet_status(x, st, sizeof st);
      EXPECT(x->tab_refused == 2 && hv_xhci_tablet_pending(x) == HV_XHCI_REPORTS && !memcmp(before, x->treports[(x->ttail - 1) % HV_XHCI_REPORTS], 8) && strstr(st, " refused=2 ") && x->tbuttons == 1,
             "all-transition queue: move and DOWN refused (tab_refused 2, shown as refused=2 in the tablet status line), queued reports untouched, state tracks the latest request");
      for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) g_post_in(x, 2, 0);
      hv_xhci_poll(x);
      { const uint8_t *rs = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS];
        EXPECT(hv_xhci_tablet_pending(x) == 1 && x->tab_resync_sent == 1 && rs[0] == 1 && (rs[1] | rs[2] << 8) == 5000 && rs[5] == 0 && !x->tab_resync_pending,
               "step 1: after the 256 queued reports drained, ONE resync report (left DOWN at 5000,5, wheel 0) carries the refused desired state; the 2 refused calls are not replayed individually"); }
      g_post_in(x, 2, 0); hv_xhci_poll(x); EXPECT(hv_xhci_tablet_pending(x) == 0, "backlog drained");
      hv_xhci_tablet_button(x, 0, 0);
      for (unsigned i = 0, pn = hv_xhci_tablet_pending(x); i < pn; i++) g_post_in(x, 2, 0);
      hv_xhci_poll(x); }
    /* the pure scale function behind hv_vm_mouse_abs: round to nearest, corners exact, never out of range */
    { EXPECT(hv_xhci_tablet_scale(0, 1920) == 0 && hv_xhci_tablet_scale(1919, 1920) == 0x7fff && hv_xhci_tablet_scale(960, 1920) == 16392 && hv_xhci_tablet_scale(1, 1920) == 17 && hv_xhci_tablet_scale(2, 1920) == 34,
             "hv_xhci_tablet_scale: corners 0 and 0x7fff, centre 16392, 1 px = 17 units (rounded 17.07)");
      int ok = 1; for (int sz = 2; sz <= 4096; sz++) { int prev = -1; for (int p = 0; p < sz; p++) { int v = hv_xhci_tablet_scale(p, sz); if (v < 0 || v > 0x7fff || v < prev) ok = 0; prev = v; } if (hv_xhci_tablet_scale(0, sz) != 0 || hv_xhci_tablet_scale(sz - 1, sz) != 0x7fff) ok = 0; }
      EXPECT(ok, "every size 2..4096: 0 -> 0, last -> 0x7fff, monotonic, always within 0..0x7fff"); }
    /* a doorbell for the keyboard slot never serves the tablet queue and vice versa */
    { hv_xhci_tablet_abs(x, 7, 7); hv_xhci_key_linux(x, 28, 1);
      uint64_t kb = g_post_in(x, 1, 1);
      EXPECT(x->delivered >= 1 && gmem[kb + 2] == 0x28 && x->thead != x->ttail, "keyboard doorbell delivers the key report and leaves the tablet report queued");
      uint64_t tb = g_post_in(x, 2, 1);
      EXPECT(x->thead == x->ttail && gmem[tb + 1] == 7 && gmem[tb + 3] == 7, "tablet doorbell then delivers the tablet report");
      hv_xhci_key_linux(x, 28, 0); hv_xhci_poll(x); }
    free(x);
    /* ---- the picker sequence: Tab, arrows, Return on the keyboard, then a tablet click (move, left down, left up) ---- */
    x = g_start(0, 1);
    { int a = g_enumerate(x, 1), b = g_enumerate(x, 2); g_configure(x, a); g_configure(x, b);
      static const struct { uint16_t code; uint8_t usage; const char *n; } nav[] = {{15, 0x2b, "Tab"}, {106, 0x4f, "Right"}, {105, 0x50, "Left"}, {108, 0x51, "Down"}, {103, 0x52, "Up"}, {28, 0x28, "Return"}};
      unsigned N = sizeof nav / sizeof *nav; uint64_t kb[16];
      for (unsigned i = 0; i < N; i++) { hv_xhci_key_linux(x, nav[i].code, 1); hv_xhci_key_linux(x, nav[i].code, 0); }
      for (unsigned i = 0; i < 2 * N; i++) kb[i] = g_post_in(x, a, 0);
      /* the tablet click: move to the 'Macintosh HD' icon at (0.25, 0.5) of the screen, press, release */
      hv_xhci_tablet_abs(x, 0x2000, 0x4000); hv_xhci_tablet_button(x, 0, 1); hv_xhci_tablet_button(x, 0, 0);
      uint64_t tb[3]; for (int i = 0; i < 3; i++) tb[i] = g_post_in(x, b, 0);
      hv_xhci_poll(x);
      int ok = x->delivered == 2 * N;
      for (unsigned i = 0; i < N && ok; i++) ok = gmem[kb[2 * i]] == 0 && gmem[kb[2 * i] + 2] == nav[i].usage && gmem[kb[2 * i + 1] + 2] == 0;
      EXPECT(ok, "Tab/Right/Left/Down/Up/Return: %u keyboard reports through slot 1, each down carries its usage, each up is empty", 2 * N);
      EXPECT(x->tab_delivered == 3 && gmem[tb[0]] == 0 && gmem[tb[0] + 2] == 0x20 && gmem[tb[0] + 4] == 0x40 && gmem[tb[1]] == 1 && gmem[tb[1] + 2] == 0x20 && gmem[tb[1] + 4] == 0x40 && gmem[tb[2]] == 0 && gmem[tb[2] + 2] == 0x20,
             "tablet click: report 1 = move to (0x2000,0x4000) no button, report 2 = left DOWN at the same place, report 3 = left UP; through slot 2");
      char st[1024]; hv_xhci_tablet_status(x, st, sizeof st);
      EXPECT(strstr(st, "xhci-tablet: configured=1 slot=2 ep_in_running=1") && strstr(st, "delivered=3 pending=0") && strstr(st, "guest_consumed=no ") && strstr(st, "pos=8192,16384 buttons=0"), "tablet status line: %.140s...", st);
      bar_write(&x->pci, 0, RT + 0x20 + 0x18, G_EVR + 16 * 40, 4);
      hv_xhci_tablet_status(x, st, sizeof st);
      EXPECT(strstr(st, "guest_consumed=yes"), "after the guest's ERDP write past the tablet events the line says guest_consumed=yes (event read; not proof of a moved pointer)");
      char kst[1500]; hv_xhci_input_status(x, kst, sizeof kst);
      EXPECT(strstr(kst, "delivered=12") && strstr(kst, "kbd_slot=1"), "keyboard status line unchanged in shape and independent of the tablet"); }
    free(x);
}

/* ===================== state recovery / reset / wheel / sequence tests (steps 1-4) ===================== */
#define KR 0x20000u   /* keyboard IN ring (room for 1024 TRBs) */
#define TR 0x30000u   /* tablet IN ring */
static HvXhci *mk_dual(void) {
    HvXhci *x = calloc(1, sizeof *x); pthread_mutex_init(&x->mu, NULL); x->pci.opaque = x; memset(gmem, 0, sizeof gmem);
    hv_xhci_configure(x, 0, 1);
    x->dev[0].slot = 1; x->dev[0].ep_running[KBD_DCI_IN] = 1; x->dev[0].ep[KBD_DCI_IN].dequeue = KR; x->dev[0].ep[KBD_DCI_IN].ccs = 1; x->dev[0].configured = 1;
    x->dev[1].slot = 2; x->dev[1].ep_running[TAB_DCI_IN] = 1; x->dev[1].ep[TAB_DCI_IN].dequeue = TR; x->dev[1].ep[TAB_DCI_IN].ccs = 1; x->dev[1].configured = 1;
    x->intr[0].erstsz = 1; x->intr[0].erstba = 0x3000; x->intr[0].seg_base = EVR; x->intr[0].seg_size = 16; x->intr[0].pcs = 1;
    uint64_t ent[2] = {EVR, 16}; memcpy(gmem + 0x3000, ent, 16);
    return x;
}
/* the guest posts TRBs [from, from+n) on a ring at `ring`, buffers at `bufs` + 16*i */
static void post_at(uint64_t ring, uint64_t bufs, unsigned from, unsigned n) {
    for (unsigned i = from; i < from + n; i++) { uint32_t t[4] = {(uint32_t)(bufs + 16 * i), 0, 8, (uint32_t)TRB_NORMAL << 10 | 1u | 1u << 5}; memcpy(gmem + ring + 16 * i, t, 16); }
}
#define KB 0x60000u
#define TB 0x70000u
static const uint8_t *kbuf(unsigned i) { return gmem + KB + 16 * i; }
static const uint8_t *tbuf(unsigned i) { return gmem + TB + 16 * i; }

static unsigned rnd_next(uint32_t *r) { *r = *r * 1103515245u + 12345u; return (*r >> 8) & 0xffffff; }
static void recovery_tests(void) {
    static const uint8_t zero8[8];
    /* ---- step 1, keyboard: a refused UP no longer leaves the key pressed in the guest ---- */
    { HvXhci *x = mk_dual();
      for (unsigned i = 0; i < HV_XHCI_REPORTS - 1; i++) hv_xhci_key(x, 4, (int)(i & 1) ^ 1);   /* 255 transitions, the last one is a DOWN of key 4 */
      hv_xhci_key(x, 9, 1);                                                                       /* 256: {4,9} */
      uint64_t refused_seq = hv_xhci_key(x, 9, 0);                                                /* UP of 9: queue all transitions -> refused */
      uint64_t refused_seq2 = hv_xhci_key(x, 4, 0);                                               /* UP of 4: refused */
      uint64_t ke = x->key_events;
      EXPECT(x->kbd_refused == 2 && refused_seq == 0 && refused_seq2 == 0 && x->kbd_resync_pending && x->state[2] == 0 && x->state[3] == 0 && x->rtail - x->rhead == HV_XHCI_REPORTS,
             "step1 kbd: 2 UPs refused (return seq 0), desired state = nothing pressed, resync pending, queue untouched");
      EXPECT(!memcmp(kbd_queued_state(x), (uint8_t[8]){0, 0, 4, 9, 0, 0, 0, 0}, 8), "queued state still {4,9} while desired is {}: DESIRED != QUEUED");
      post_at(KR, KB, 0, 1); hv_xhci_poll(x);
      EXPECT(x->delivered == 1 && x->kbd_resync_sent == 1 && !x->kbd_resync_pending && x->rtail - x->rhead == HV_XHCI_REPORTS && !memcmp(x->reports[(x->rtail - 1) % HV_XHCI_REPORTS], zero8, 8),
             "step1 kbd: the first delivery frees a slot and ONE resync report with the desired (empty) state is queued at the tail, exactly once");
      post_at(KR, KB, 1, HV_XHCI_REPORTS); hv_xhci_poll(x);
      EXPECT(x->delivered == HV_XHCI_REPORTS + 1 && x->rtail == x->rhead && !memcmp(kbuf(HV_XHCI_REPORTS), zero8, 8) && !memcmp(x->kdel, zero8, 8) && x->kbd_resync_sent == 1 && x->key_events == ke,
             "step1 kbd: guest drains everything -> its LAST report is all-zero (key released) with no new key event from the host; resync_sent stays 1");
      { char st[2048]; hv_xhci_input_status(x, st, sizeof st); EXPECT(strstr(st, " refused=2 resync=1 "), "step1 kbd: status line shows refused=2 resync=1"); }
      free(x); }
    /* nothing owed when desired == queued: refused down + later up that cancel out -> no resync (documented: individual keystrokes are not replayed) */
    { HvXhci *x = mk_dual();
      for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) hv_xhci_key(x, 4, (int)(i & 1) ^ 1);   /* ends with an UP: queued state {} */
      hv_xhci_key(x, 6, 1); hv_xhci_key(x, 6, 0);   /* refused DOWN, then the UP equals the newest queued report: dropped as duplicate */
      EXPECT(x->kbd_refused == 1 && !x->kbd_resync_pending, "step1 kbd: a refused tap whose UP restores the queued state leaves nothing pending");
      post_at(KR, KB, 0, 2); hv_xhci_poll(x);
      EXPECT(x->kbd_resync_sent == 0 && x->delivered == 2, "step1 kbd: no resync report is sent when desired == queued (the refused 6-tap is NOT replayed)");
      free(x); }
    /* the refused state is replaced by a later event instead of being sent twice */
    { HvXhci *x = mk_dual();
      for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) hv_xhci_key(x, 4, (int)(i & 1) ^ 1);
      hv_xhci_key(x, 6, 1);   /* refused, pending */
      post_at(KR, KB, 0, 1); hv_xhci_poll(x);   /* resync with {6} queued */
      EXPECT(x->kbd_resync_sent == 1 && x->reports[(x->rtail - 1) % HV_XHCI_REPORTS][2] == 6, "step1 kbd: a refused DOWN is restored as one report carrying the pressed key");
      hv_xhci_key(x, 6, 0);   /* queue full again: all transitions -> refused, pending again */
      post_at(KR, KB, 1, 3); hv_xhci_poll(x);
      EXPECT(x->kbd_resync_sent == 2 && !memcmp(kbd_queued_state(x), zero8, 8), "step1 kbd: refused again later -> a second, separate resync (counter 2)");
      free(x); }
    /* ---- step 1, tablet ---- */
    { HvXhci *x = mk_dual();
      for (unsigned i = 0; i < HV_XHCI_REPORTS - 1; i++) hv_xhci_tablet_button(x, 0, (int)(i & 1) ^ 1);   /* 255 transitions ending with left DOWN */
      hv_xhci_tablet_button(x, 2, 1);          /* 256th: left+middle */
      hv_xhci_tablet_button(x, 2, 0);          /* refused */
      hv_xhci_tablet_abs(x, 7000, 9);          /* refused (state moves with it) */
      hv_xhci_tablet_button(x, 0, 0);          /* refused: UP */
      EXPECT(x->tab_refused == 3 && x->tab_resync_pending && x->tbuttons == 0 && x->tx == 7000, "step1 tab: UP of middle, a move and UP of left refused; desired = no buttons at 7000,9");
      post_at(TR, TB, 0, 1); hv_xhci_poll(x);
      { const uint8_t *rs = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS];
        EXPECT(x->tab_resync_sent == 1 && !x->tab_resync_pending && rs[0] == 0 && (rs[1] | rs[2] << 8) == 7000 && (rs[3] | rs[4] << 8) == 9 && rs[5] == 0, "step1 tab: ONE resync report (buttons 0, position 7000,9, wheel 0) queued after the first delivery"); }
      post_at(TR, TB, 1, HV_XHCI_REPORTS); hv_xhci_poll(x);
      EXPECT(x->tab_delivered == HV_XHCI_REPORTS + 1 && x->thead == x->ttail && tbuf(HV_XHCI_REPORTS)[0] == 0 && x->tdel_btn == 0 && x->tdel_x == 7000 && x->tdel_y == 9 && x->tab_events == HV_XHCI_REPORTS + 3,
             "step1 tab: guest drains -> last report has no button pressed, delivered position 7000,9, no new host event");
      { char st[2048]; hv_xhci_tablet_status(x, st, sizeof st); EXPECT(strstr(st, " refused=3 resync=1 "), "step1 tab: status line shows refused=3 resync=1"); }
      free(x); }
    /* ---- step 2: controller reset (HCRST write) clears delivered state, pending flags, queues and desired state; counters stay ---- */
    { HvXhci *x = mk_dual();
      for (unsigned i = 0; i < HV_XHCI_REPORTS - 1; i++) { hv_xhci_key(x, 4, (int)(i & 1) ^ 1); hv_xhci_tablet_button(x, 0, (int)(i & 1) ^ 1); }
      hv_xhci_key(x, 9, 1); hv_xhci_tablet_button(x, 2, 1);
      hv_xhci_key(x, 9, 0); hv_xhci_tablet_button(x, 2, 0);   /* both refused: pending flags set */
      hv_xhci_tablet_abs(x, 1234, 55);
      post_at(KR, KB, 0, 1); post_at(TR, TB, 0, 1); hv_xhci_poll(x);   /* deliver 1 each (key 4 DOWN, left DOWN): kdel / tdel_btn are now non-zero, a resync was queued */
      x->twheel_carry = 5;
      hv_xhci_key(x, 5, 1); hv_xhci_tablet_button(x, 1, 1);   /* held right now: desired non-zero */
      uint64_t refused_k = x->kbd_refused, refused_t = x->tab_refused, sent_k = x->kbd_resync_sent, sent_t = x->tab_resync_sent, seq_q = x->kseq_q, seq_d = x->kseq_d, ev = x->key_events;
      EXPECT(sent_k == 1 && sent_t == 1 && x->kdel[2] == 4 && x->tdel_btn == 1 && x->state[2] != 0 && x->tbuttons != 0, "step2 setup: delivered state non-zero (key 4 / left), resync counted, desired state non-zero");
      x->kbd_resync_pending = 1; x->tab_resync_pending = 1;
      bar_write(&x->pci, 0, OP + 0, 2, 4);   /* HCRST */
      static const uint8_t zero8[8];
      EXPECT(x->rhead == x->rtail && x->thead == x->ttail && !memcmp(x->kdel, zero8, 8) && x->tdel_btn == 0 && !memcmp(x->state, zero8, 8) && x->tbuttons == 0,
             "step2: reset empties both queues, zeroes delivered (kdel, tdel_btn) and desired (state, tbuttons) state");
      EXPECT(!x->kbd_resync_pending && !x->tab_resync_pending && x->twheel_carry == 0, "step2: refused-pending flags and the carried wheel are cleared");
      EXPECT(x->tx == 1234 && x->ty == 55 && x->tdel_x == 1234 && x->tdel_y == 55, "step2: the pointer position is kept and the delivered position follows it");
      EXPECT(x->kbd_refused == refused_k && x->tab_refused == refused_t && x->kbd_resync_sent == sent_k && x->tab_resync_sent == sent_t && x->kseq_q == seq_q && x->kseq_d == seq_d && x->key_events == ev,
             "step2: counters and sequence numbers are not rewound by a reset");
      EXPECT(x->dev[0].slot == 0 && x->dev[1].slot == 0, "step2: device slots are gone (guest must re-enumerate), as before");
      /* reset generation (USB reset linkage with the input injector): +1 per reset, after the state was cleared, never rewound, accessor is NULL-safe */
      { uint64_t g1 = hv_xhci_reset_gen(x);
        EXPECT(hv_xhci_reset_gen(NULL) == 0 && g1 >= 1 && g1 == x->reset_gen, "reset gen: the HCRST above bumped it (gen=%llu), the accessor reads the field, NULL gives 0", (unsigned long long)g1);
        hv_xhci_key(x, 5, 1); hv_xhci_poll(x);
        bar_write(&x->pci, 0, OP + 0, 2, 4);   /* second HCRST */
        EXPECT(hv_xhci_reset_gen(x) == g1 + 1 && !memcmp(x->state, zero8, 8), "reset gen: every HCRST adds exactly 1 and the key state it guards is already clear when the new value is visible");
        hv_xhci_key(x, 5, 1); hv_xhci_key(x, 5, 0);
        EXPECT(hv_xhci_reset_gen(x) == g1 + 1, "reset gen: key traffic, delivery and counters do not change it");
        hv_xhci_configure(x, 0, 1);
        EXPECT(hv_xhci_reset_gen(x) == g1 + 2, "reset gen: hv_xhci_configure (a reset of ports and device state) counts as one");
        hv_xhci_key(x, 5, 1); hv_xhci_key(x, 5, 0);
        x->dev[0].slot = 1; x->dev[0].ep_running[KBD_DCI_IN] = 1; x->dev[0].ep[KBD_DCI_IN].dequeue = KR; x->dev[0].ep[KBD_DCI_IN].ccs = 1; x->dev[0].configured = 1;   /* reconnect: the guest configures again */
        uint64_t d1 = x->delivered; post_at(KR, KB, 0, 3); hv_xhci_poll(x);
        EXPECT(hv_xhci_reset_gen(x) == g1 + 2 && x->delivered == d1 + 2, "reset gen: reconnect after the reset (configured again) delivers new reports and leaves the generation alone"); }
      /* after the reset no ghost press comes back: re-ready the endpoints, one key, one delivery */
      x->dev[0].slot = 1; x->dev[0].ep_running[KBD_DCI_IN] = 1; x->dev[0].ep[KBD_DCI_IN].dequeue = KR + 16 * 1; x->dev[0].ep[KBD_DCI_IN].ccs = 1;
      uint64_t d0 = x->delivered;
      hv_xhci_key(x, 7, 1); hv_xhci_key(x, 7, 0); post_at(KR, KB, 1, 3); hv_xhci_poll(x);
      EXPECT(x->rtail == x->rhead && x->delivered == d0 + 2 && kbuf(1)[2] == 7 && kbuf(1)[3] == 0 && !memcmp(kbuf(2), zero8, 8), "step2: after reset the first reports are exactly the new key down and up (no ghost of the earlier held keys 5 / 9)");
      free(x); }
    /* ---- step 4 (xhci side): per-report sequence numbers and release_all ---- */
    { HvXhci *x = mk_dual();
      uint64_t s1 = hv_xhci_key(x, 4, 1), s2 = hv_xhci_key(x, 4, 0), s3 = hv_xhci_key(x, 5, 1);
      EXPECT(s1 == 1 && s2 == 2 && s3 == 3 && hv_xhci_key_seq_queued(x) == 3 && hv_xhci_key_seq_delivered(x) == 0, "step4: reports get consecutive numbers 1,2,3; nothing delivered yet (delivered seq 0)");
      post_at(KR, KB, 0, 1); hv_xhci_poll(x);
      EXPECT(hv_xhci_key_seq_delivered(x) == 1 && hv_xhci_key_seq_delivered(x) < s2, "step4: one buffer -> delivered seq 1 only: a waiter for report #2 is NOT released by report #1 (per-report, not cumulative)");
      post_at(KR, KB, 1, 2); hv_xhci_poll(x);
      EXPECT(hv_xhci_key_seq_delivered(x) == 3, "step4: delivered seq follows the reports in order (3)");
      EXPECT(hv_xhci_key(NULL, 4, 1) == 0 && hv_xhci_key_seq_queued(NULL) == 0 && hv_xhci_key(x, 0, 1) == 0, "step4: NULL controller / usage 0 return 0");
      free(x); }
    { HvXhci *x = mk_dual();
      hv_xhci_key(x, 4, 1); post_at(KR, KB, 0, 1); hv_xhci_poll(x);   /* key 4 DOWN delivered: the guest has it pressed */
      uint64_t sq = hv_xhci_key(x, 5, 1);                              /* 5 DOWN queued, undelivered */
      hv_xhci_key_release_all(x);
      EXPECT(x->kbd_cancelled == 1 && x->rtail - x->rhead == 1 && !memcmp(x->reports[x->rhead % HV_XHCI_REPORTS], (uint8_t[8]){0}, 8) && x->state[2] == 0 && sq == 2 && hv_xhci_key_seq_queued(x) == 3,
             "step4: release_all drops the undelivered 5-DOWN report and queues ONE all-zero report because the guest holds key 4 (cancelled=1)");
      post_at(KR, KB, 1, 2); hv_xhci_poll(x);
      EXPECT(x->delivered == 2 && !memcmp(x->kdel, (uint8_t[8]){0}, 8) && hv_xhci_key_seq_delivered(x) == 3, "step4: the guest ends with nothing pressed and never saw key 5");
      hv_xhci_key_release_all(x);
      EXPECT(x->rtail == x->rhead && x->kbd_cancelled == 2, "step4: release_all with nothing delivered-pressed queues nothing");
      free(x); }
    /* ---- step 3: wheel merge never loses or duplicates a notch, never merges across a button-state difference ---- */
    { HvXhci *x = mk_dual();
      for (unsigned i = 0; i < HV_XHCI_REPORTS - 1; i++) hv_xhci_tablet_abs(x, 100 + (int)i, 50);
      hv_xhci_tablet_wheel(x, 100);   /* 256th report: move-only with wheel 100 */
      uint64_t c0 = x->tab_coalesced;
      hv_xhci_tablet_wheel(x, 100);   /* 100 + 100 > 127: must NOT merge (would lose 73) */
      const uint8_t *l1 = x->treports[(x->ttail - 2) % HV_XHCI_REPORTS], *l0 = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS];
      EXPECT((int8_t)l1[5] == 100 && (int8_t)l0[5] == 100 && x->tab_coalesced == c0 + 1 && x->tab_refused == 0 && hv_xhci_tablet_pending(x) == HV_XHCI_REPORTS,
             "step3: wheel 100 + 100 does not merge (sum would clamp, 73 lost): the older wheel report stays 100, an oldest wheel-free move was dropped, the new report carries 100");
      hv_xhci_tablet_wheel(x, 27);    /* 100 + 27 = 127 fits: merges into the newest */
      l0 = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS];
      EXPECT((int8_t)l0[5] == 127 && x->tab_refused == 0, "step3: 100 + 27 = 127 fits and is merged into the newest wheel report (127 exactly)");
      { int tot0 = 0; for (uint32_t i = x->thead; i != x->ttail; i++) tot0 += (int8_t)x->treports[i % HV_XHCI_REPORTS][5];
        hv_xhci_tablet_wheel(x, -127); hv_xhci_tablet_wheel(x, -1); hv_xhci_tablet_wheel(x, -127);   /* 127-127=0 merges; 0-1=-1 merges; -1-127=-128 does NOT merge (int8 range) */
        int tot1 = 0; for (uint32_t i = x->thead; i != x->ttail; i++) tot1 += (int8_t)x->treports[i % HV_XHCI_REPORTS][5];
        EXPECT(tot1 - tot0 == -255 && x->tab_refused == 0 && (int8_t)x->treports[(x->ttail - 1) % HV_XHCI_REPORTS][5] == -127, "step3: negative side: -127, -1, -127 add exactly -255 to the queue total; -1 + -127 (= -128) is not merged"); }
      free(x); }
    { HvXhci *x = mk_dual();   /* never merge a move across a button-state difference */
      for (unsigned i = 0; i < HV_XHCI_REPORTS - 2; i++) hv_xhci_tablet_abs(x, 100 + (int)i, 50);
      hv_xhci_tablet_button(x, 0, 1);       /* 255th: DOWN transition */
      hv_xhci_tablet_abs(x, 3000, 60);      /* 256th: move with the button held (move-only) */
      uint8_t snap[8]; memcpy(snap, x->treports[(x->ttail - 1) % HV_XHCI_REPORTS], 8);
      uint64_t c0 = x->tab_coalesced;
      hv_xhci_tablet_button(x, 0, 0);       /* UP: buttons differ from the newest move-only report: no merge, oldest wheel-free move dropped */
      const uint8_t *l1 = x->treports[(x->ttail - 2) % HV_XHCI_REPORTS], *l0 = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS];
      EXPECT(!memcmp(l1, snap, 8) && l1[0] == 1 && l0[0] == 0 && (l0[1] | l0[2] << 8) == 3000 && x->tab_coalesced == c0 + 1 && x->tab_refused == 0,
             "step3: UP is not merged into the move that was made with the button held: that report keeps buttons=1, the UP follows as its own report");
      free(x); }
    /* randomised invariant check over a long run with a starving and a draining guest: every accepted wheel notch arrives exactly once, and the final delivered state equals the desired state */
    { HvXhci *x = mk_dual();
      uint32_t r = 12345; int64_t fed = 0; unsigned kpost = 0, tpost = 0; unsigned guard = 0;
#define RND() rnd_next(&r)
      for (unsigned it = 0; it < 6000; it++) {
          unsigned op = RND() % 100;
          if (op < 25) hv_xhci_tablet_abs(x, (int)(RND() % 0x8000), (int)(RND() % 0x8000));
          else if (op < 40) hv_xhci_tablet_button(x, (int)(RND() % 3), (int)(RND() & 1));
          else if (op < 62) { int dz = (int)(RND() % 401) - 200; if (dz) { int c = dz > 127 ? 127 : dz < -127 ? -127 : dz; fed += c; } hv_xhci_tablet_wheel(x, dz); }
          else if (op < 75) hv_xhci_key(x, (uint8_t)(4 + RND() % 6), (int)(RND() & 1));
          else if (kpost < 3500 && tpost < 3500) { unsigned n = RND() % 24, m = RND() % 24; post_at(KR, KB, kpost, n); kpost += n; post_at(TR, TB, tpost, m); tpost += m; hv_xhci_poll(x); }
      }
      while ((x->rhead != x->rtail || x->thead != x->ttail || x->twheel_carry) && guard++ < 1000 && kpost < 4000 && tpost < 4000) { post_at(KR, KB, kpost, 8); kpost += 8; post_at(TR, TB, tpost, 8); tpost += 8; hv_xhci_poll(x); }
      int64_t got = 0; for (unsigned i = 0; i < x->tab_delivered; i++) got += (int8_t)tbuf(i)[5];
      EXPECT(x->thead == x->ttail && x->rhead == x->rtail && x->twheel_carry == 0, "step3 random: everything drained (queues empty, no wheel carried)");
      EXPECT(got == fed, "step3 random: sum of delivered wheel notches (%lld) == sum of accepted notches (%lld): none lost, none duplicated (refused=%llu coalesced=%llu resync=%llu)", (long long)got, (long long)fed, (unsigned long long)x->tab_refused, (unsigned long long)x->tab_coalesced, (unsigned long long)x->tab_resync_sent);
      EXPECT(x->tdel_btn == x->tbuttons && x->tdel_x == x->tx && x->tdel_y == x->ty, "step3 random: the guest's last tablet report equals the desired buttons and position (no stuck button, no stale position)");
      EXPECT(!memcmp(x->kdel, x->state, 8), "step3 random: the guest's last keyboard report equals the desired key state (no stuck key); refused=%llu resync=%llu", (unsigned long long)x->kbd_refused, (unsigned long long)x->kbd_resync_sent);
      EXPECT(x->tab_refused > 0 && x->tab_resync_sent > 0, "step3 random: the run really exercised refusal and resync on the tablet (refused>0, resync>0)");
#undef RND
      free(x); }
}

int main(void) {
    HvXhci *x = mk_ready();
    hv_xhci_key_linux(x, 28, 1); hv_xhci_key_linux(x, 28, 0);
    hv_xhci_poll(x);
    EXPECT(x->delivered == 0 && pend(x) == 2 && ev_w(0, 3) == 0, "no transfer buffer posted: nothing delivered, both reports stay pending, no event (the 'guest never posts buffers' signature)");
    post(0, 3); hv_xhci_poll(x);
    EXPECT(x->delivered == 2 && pend(x) == 0 && x->dev[0].ep[KBD_DCI_IN].dequeue == RING + 32, "guest posts 3 buffers: 2 reports delivered, ring dequeue advanced 2, third buffer left for the next key");
    EXPECT(gmem[BUFS + 2] == 0x28 && gmem[BUFS + 16 + 2] == 0 && gmem[BUFS + 16] == 0, "buffer 0 holds the Enter-down report (usage 0x28), buffer 1 the all-zero key-up report");
    EXPECT((ev_w(0, 3) >> 10 & 0x3f) == TRB_TRANSFER_EVENT && (ev_w(0, 3) & 1) == 1 && (ev_w(0, 2) >> 24) == CC_SUCCESS && (ev_w(0, 3) >> 24) == 1 && (ev_w(0, 3) >> 16 & 0x1f) == KBD_DCI_IN && ev_w(0, 0) == RING, "completion event 0: transfer event, success, slot 1, endpoint IN, points at TRB 0, producer cycle 1");
    EXPECT(ev_w(1, 0) == RING + 16 && (ev_w(2, 3) & 1) == 0, "event 1 points at TRB 1; no third event");
    EXPECT((x->intr[0].iman & 1) && (x->usbsts & 8), "interrupt pending (IP) and EINT set after the events");
    hv_xhci_key_linux(x, 57, 1); hv_xhci_poll(x);
    EXPECT(x->delivered == 3 && gmem[BUFS + 32 + 2] == 0x2c && ev_w(2, 0) == RING + 32, "a later key (Space) is delivered into the third buffer once it exists");
    free(x);
    /* event ring wrap flips the producer cycle bit */
    x = mk_ready(); post(0, 20);
    for (int i = 0; i < 17; i++) hv_xhci_key(x, 4, (i & 1) ^ 1);
    hv_xhci_poll(x);
    EXPECT(x->delivered == 17 && x->intr[0].pcs == 0 && (ev_w(0, 3) & 1) == 0 && (ev_w(1, 3) & 1) == 1 && (ev_w(15, 3) & 1) == 1, "17 events into a 16-entry ring: entries 1..15 keep cycle 1, the 17th overwrote entry 0 with cycle 0, producer cycle is now 0");
    free(x);
    /* queue full while the guest posts nothing, then buffers arrive: backlog drains, the last delivered report is the FINAL key state */
    x = mk_ready();
    for (unsigned i = 0; i < HV_XHCI_REPORTS + 6; i++) hv_xhci_key(x, 5, (int)(i & 1) ^ 1);   /* 262 changes, the last (i=261) is a key-up */
    post(0, 8); hv_xhci_poll(x);
    EXPECT(x->kbd_refused == 3 && x->coalesced == 3 && pend(x) == HV_XHCI_REPORTS - 8 && x->delivered == 8, "256 queued (all key transitions); of 6 more, the 3 downs are REFUSED (never merged), the 3 ups equal the newest (key already up) and are dropped; 8 buffers drain 8 reports");
    for (unsigned i = 8; i < HV_XHCI_REPORTS; i += 8) { post(i, 8); hv_xhci_poll(x); if (i + 8 >= 256) break; }
    EXPECT(x->delivered == 256 && !pend(x) && gmem[BUFS + 16 * 255 + 2] == 0, "after the guest posts enough buffers all 256 reports arrive and the last one is the key-up (no stuck key)");
    free(x);
    x = mk();

    hv_xhci_key_linux(x, 28, 1); hv_xhci_key_linux(x, 28, 0);
    EXPECT(pend(x) == 2 && rep(x, 0)[2] == 0x28 && !rep(x, 1)[2] && !rep(x, 1)[0], "Enter: down report carries usage 0x28, up report is all zero");
    free(x); x = mk();
    hv_xhci_key_linux(x, 42, 1); hv_xhci_key_linux(x, 15, 1); hv_xhci_key_linux(x, 15, 0); hv_xhci_key_linux(x, 42, 0);
    EXPECT(pend(x) == 4 && rep(x, 0)[0] == 0x02 && rep(x, 1)[0] == 0x02 && rep(x, 1)[2] == 0x2b && rep(x, 2)[0] == 0x02 && !rep(x, 2)[2] && !rep(x, 3)[0], "Shift+Tab: modifier bit 0x02 held across the Tab report, released last");
    free(x); x = mk();
    hv_xhci_key(x, 4, 1); hv_xhci_key(x, 5, 1); hv_xhci_key(x, 4, 0);
    EXPECT(rep(x, 1)[2] == 4 && rep(x, 1)[3] == 5 && rep(x, 2)[2] == 5 && !rep(x, 2)[3], "rollover: releasing the first of two keys closes the gap");
    hv_xhci_key(x, 5, 1);
    EXPECT(pend(x) == 4 && rep(x, 3)[2] == 5 && !rep(x, 3)[3], "repeated down of a held key does not duplicate it");
    free(x); x = mk();
    for (int i = 0; i < 7; i++) hv_xhci_key(x, (uint8_t)(4 + i), 1);
    EXPECT(rep(x, 6)[7] == 9 && rep(x, 6)[2] == 4, "seventh simultaneous key is ignored, the six held keys stay");
    free(x); x = mk();
    for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) hv_xhci_key(x, 4, (int)(i & 1) ^ 1);   /* fills the queue, ends with an up */
    EXPECT(pend(x) == HV_XHCI_REPORTS && x->coalesced == 0, "queue filled exactly, nothing coalesced");
    hv_xhci_key(x, 4, 1); hv_xhci_key(x, 4, 0);
    EXPECT(pend(x) == HV_XHCI_REPORTS && x->coalesced == 1 && x->kbd_refused == 1 && !rep(x, HV_XHCI_REPORTS - 1)[2] && rep(x, HV_XHCI_REPORTS - 2)[2] == 4 && x->state[2] == 0,
           "full queue of pure transitions: new down refused and counted (kbd_refused 1; before the fix it overwrote the newest up), the following up equals the newest report and is dropped (coalesced 1), no queued report overwritten, key state released");
    { char st[2048]; hv_xhci_input_status(x, st, sizeof st); EXPECT(strstr(st, " refused=1 "), "refused counter shown in the xhci-input status line"); }
    /* the state of a refused report is not lost: once a slot frees, the next report carries it */
    hv_xhci_key(x, 6, 1);   /* refused too (state {6}) */
    memcpy(x->kdel, x->reports[x->rhead % HV_XHCI_REPORTS], 8); x->rhead++;   /* one report drains (what run_ep_in does for a posted buffer) */
    hv_xhci_key(x, 7, 1);
    EXPECT(pend(x) == HV_XHCI_REPORTS && rep(x, HV_XHCI_REPORTS - 1)[2] == 6 && rep(x, HV_XHCI_REPORTS - 1)[3] == 7, "after a slot frees, the next report carries the state of the earlier refused one (6 and 7 held)");
    free(x); x = mk();
    /* 255 identical 'key 4 held' reports + Enter-like key 5 down + key 5 up. Before the fix the up replaced the 5-down report: the press vanished. Now the OLDEST duplicate is dropped instead. */
    for (unsigned i = 0; i < HV_XHCI_REPORTS - 1; i++) hv_xhci_key(x, 4, 1);
    hv_xhci_key(x, 5, 1);
    EXPECT(pend(x) == HV_XHCI_REPORTS && x->coalesced == 0, "255 duplicates + key 5 down fill the queue");
    hv_xhci_key(x, 5, 0);
    EXPECT(pend(x) == HV_XHCI_REPORTS && x->coalesced == 1 && x->kbd_refused == 0 && rep(x, HV_XHCI_REPORTS - 2)[2] == 4 && rep(x, HV_XHCI_REPORTS - 2)[3] == 5 && rep(x, HV_XHCI_REPORTS - 1)[2] == 4 && !rep(x, HV_XHCI_REPORTS - 1)[3] && rep(x, 0)[2] == 4,
           "full queue: key 5 DOWN report survives, followed by its UP report (the oldest duplicate was dropped to make room); order kept");
    hv_xhci_key(x, 4, 0);   /* the up of key 4 is a transition: dropping one more duplicate makes room */
    EXPECT(pend(x) == HV_XHCI_REPORTS && x->coalesced == 2 && !rep(x, HV_XHCI_REPORTS - 1)[2] && rep(x, HV_XHCI_REPORTS - 2)[2] == 4, "key 4 up appended after a second duplicate was dropped");
    free(x); x = mk();
    for (unsigned i = 0; i < HV_XHCI_REPORTS; i++) hv_xhci_key(x, 4, (int)(i & 1) ^ 1);
    hv_xhci_key(x, 0xe0, 0);   /* a no-change event (modifier not held): the state equals the newest queued report */
    EXPECT(pend(x) == HV_XHCI_REPORTS && x->coalesced == 1 && x->kbd_refused == 0, "full queue: a report equal to the newest one is dropped as a duplicate, nothing lost");
    free(x); x = mk();
    hv_xhci_key_linux(x, 111, 1);
    EXPECT(rep(x, 0)[2] == 0x4c, "KEY_DELETE (111) -> 0x4c (was unmapped)");
    hv_xhci_key_linux(x, 86, 1); hv_xhci_key_linux(x, 99, 1);
    EXPECT(rep(x, 2)[2] == 0x4c && rep(x, 2)[3] == 0x64 && rep(x, 2)[4] == 0x46, "KEY_102ND (86) -> 0x64, KEY_SYSRQ (99) -> 0x46");
    free(x); x = mk();
    unsigned bad_map = 0; const struct { unsigned c, h; } t[] = {{1,0x29},{14,0x2a},{15,0x2b},{28,0x28},{57,0x2c},{103,0x52},{108,0x51},{105,0x50},{106,0x4f},{29,0xe0},{42,0xe1},{56,0xe2},{125,0xe3},{97,0xe4},{54,0xe5},{100,0xe6},{126,0xe7},{110,0x49},{102,0x4a},{107,0x4d},{104,0x4b},{109,0x4e}};
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) if (linux_to_hid[t[i].c] != t[i].h) { printf("  map %u -> %02x want %02x\n", t[i].c, linux_to_hid[t[i].c], t[i].h); bad_map++; }
    EXPECT(!bad_map, "Linux->HID table: %zu common keys (Esc, Backspace, Tab, Enter, Space, arrows, modifiers, Home/End/PgUp/PgDn/Insert) correct", sizeof t / sizeof *t);
    hv_xhci_key_linux(x, 0, 1); hv_xhci_key_linux(x, 255, 1); hv_xhci_key_linux(x, 300, 1);
    EXPECT(pend(x) == 0, "unmapped / out-of-range codes produce no report");
    free(x);
    /* guest-consumption evidence counters and the status line (hv_xhci_input_status) */
    x = mk_ready(); x->pci.opaque = x; x->dcbaap = 0x5000; x->dev[0].configured = 1;
    { char st[1024]; hv_xhci_input_status(x, st, sizeof st);
      EXPECT(strstr(st, "guest_consumed=no_buffer") && strstr(st, "delivered=0") && strstr(st, "key_events=0"), "fresh: no_buffer, nothing delivered"); }
    bar_write(&x->pci, 0, RT + 0x20 + 0x18, 0x4000, 4);   /* an ERDP write BEFORE any keyboard event (e.g. command / port events) */
    hv_xhci_key_linux(x, 28, 1); hv_xhci_key_linux(x, 28, 0); hv_xhci_poll(x);
    EXPECT(x->starved_polls >= 1 && x->kbd_events == 0 && x->key_events == 2 && x->reports_queued == 2, "keys without a posted buffer: starved poll counted, 2 key events queued, no keyboard event");
    post(0, 3);
    bar_write(&x->pci, 0, DB + 4 * 1, KBD_DCI_IN, 4);   /* the guest rings the IN endpoint doorbell after posting */
    { char st[1024]; hv_xhci_input_status(x, st, sizeof st);
      EXPECT(x->in_doorbells == 1 && x->delivered == 2 && x->kbd_events == 2 && strstr(st, "in_doorbells=1") && strstr(st, "delivered=2") && strstr(st, "guest_consumed=no "),
             "doorbell counted, 2 reports delivered, but no ERDP write since the first keyboard event: guest_consumed=no (buffer filled, completion not yet read)"); }
    bar_write(&x->pci, 0, RT + 0x20 + 0x18, 0x4000 + 32, 4);   /* the guest's xHCI driver finished processing: ERDP moves past the two events */
    { char st[1024]; hv_xhci_input_status(x, st, sizeof st);
      EXPECT(x->erdp_writes == 2 && strstr(st, "erdp_writes_after_first_kbd_event=1") && strstr(st, "guest_consumed=yes"), "ERDP write after the keyboard events: guest_consumed=yes (event read); the pre-key ERDP write did not count"); }
    { char st[40]; size_t w = hv_xhci_input_status(x, st, sizeof st);
      EXPECT(w == sizeof st - 1 && st[w] == 0, "status line truncates safely into a small buffer"); }
    free(x);
    /* Keyboard-only navigation of a picker screen such as 'Choose Startup Disk': Tab, arrows, Space, Return, Esc must each give a key-down report with the
       right HID usage and a key-up (all-zero) report, in order, through the posted transfer buffers. Whether that screen reacts is NOT tested (needs a guest). */
    x = mk_ready();
    { static const struct { uint16_t code; uint8_t usage; const char *n; } nav[] = {{15, 0x2b, "Tab"}, {106, 0x4f, "Right"}, {108, 0x51, "Down"}, {103, 0x52, "Up"}, {105, 0x50, "Left"}, {57, 0x2c, "Space"}, {28, 0x28, "Return"}, {1, 0x29, "Esc"}};
      unsigned N = (unsigned)(sizeof nav / sizeof *nav);
      for (unsigned i = 0; i < N; i++) { hv_xhci_key_linux(x, nav[i].code, 1); hv_xhci_key_linux(x, nav[i].code, 0); }
      post(0, 2 * N); hv_xhci_poll(x);
      int okseq = x->delivered == 2 * N;
      for (unsigned i = 0; i < N && okseq; i++) {
          const uint8_t *dn = gmem + BUFS + 16 * (2 * i), *up = gmem + BUFS + 16 * (2 * i + 1);
          static const uint8_t zero[8];
          if (dn[0] != 0 || dn[2] != nav[i].usage || memcmp(up, zero, 8) != 0) { okseq = 0; printf("  sequence step %u (%s): down usage %#x expected %#x\n", i, nav[i].n, dn[2], nav[i].usage); }
      }
      EXPECT(okseq, "picker navigation sequence Tab/Right/Down/Up/Left/Space/Return/Esc: %u reports delivered in order, each key-down carries its HID usage, each key-up is empty", 2 * N); }
    free(x);
    /* endpoint-0 request counters (what the guest's USB stack asked for) */
    x = mk_ready();
    { uint8_t out[256]; uint8_t s1[8] = {0x80, 6, 0, 1, 0, 0, 18, 0}, s2[8] = {0x80, 6, 0, 2, 0, 0, 34, 0}, s3[8] = {0x80, 6, 2, 3, 9, 4, 255, 0}, s4[8] = {0x81, 6, 0, 0x22, 0, 0, 255, 0},
              s5[8] = {0x00, 9, 1, 0, 0, 0, 0, 0}, s6[8] = {0x21, 10, 0, 0, 0, 0, 0, 0}, s7[8] = {0x21, 11, 0, 0, 0, 0, 0, 0}, s8[8] = {0x21, 9, 0, 2, 0, 0, 1, 0}, s9[8] = {0x80, 6, 0, 6, 0, 0, 10, 0};
      control(x, &x->dev[0], s1, out, 256); control(x, &x->dev[0], s2, out, 256); control(x, &x->dev[0], s3, out, 256); control(x, &x->dev[0], s4, out, 256); control(x, &x->dev[0], s5, out, 256);
      control(x, &x->dev[0], s6, out, 256); control(x, &x->dev[0], s7, out, 256); control(x, &x->dev[0], s8, out, 256); int r9 = control(x, &x->dev[0], s9, out, 256);
      char st[1024]; hv_xhci_input_status(x, st, sizeof st);
      EXPECT(x->dev[0].ctl.total == 9 && x->dev[0].ctl.get_dev_desc == 1 && x->dev[0].ctl.other == 1 && x->dev[0].ctl.get_cfg_desc == 1 && x->dev[0].ctl.get_str_desc == 1 && x->dev[0].ctl.get_report_desc == 1 && x->dev[0].ctl.set_config == 1 && x->dev[0].ctl.set_idle == 1 && x->dev[0].ctl.set_protocol == 1 && x->dev[0].ctl.set_report == 1 && r9 == -1,
             "ep0 request counters: 9 requests classified (the device-qualifier probe is counted as other and answered with a stall)");
      EXPECT(strstr(st, "get_report_desc=1") && strstr(st, "set_idle=1") && strstr(st, "set_protocol=1") && (x->dev[0].ctl.desc_types_seen & (1u << 6)), "status line shows the HID report descriptor read, SET_IDLE/SET_PROTOCOL, and that a device-qualifier (type 6) was asked"); }
    /* interrupter target: the guest's Normal TRB names interrupter 1 (dw2 bits 31:22) but only ring 0 is set up (the macOS quirk QEMU vmapple works around) */
    for (int force = 0; force <= 1; force++) {
        HvXhci *y = mk_ready(); hv_xhci_configure(y, force, 0);   /* configure resets the controller state: set the rings up again */
        y->intr[0].erstsz = 1; y->intr[0].erstba = 0x3000; y->intr[0].seg_base = EVR; y->intr[0].seg_size = 16; y->intr[0].pcs = 1;
        y->dev[0].slot = 1; y->dev[0].ep_running[KBD_DCI_IN] = 1; y->dev[0].ep[KBD_DCI_IN].dequeue = RING; y->dev[0].ep[KBD_DCI_IN].ccs = 1;
        { uint32_t t[4] = {BUFS, 0, 8u | 1u << 22, (uint32_t)TRB_NORMAL << 10 | 1u | 1u << 5}; memcpy(gmem + RING, t, 16); }
        uint64_t r0, d0; hv_xhci_intr_stats(y, &r0, &d0);
        EXPECT(r0 == 0 && d0 == 0, "force=%d: a new controller's interrupter counters start at 0 (no state carried over from an earlier run)", force);
        hv_xhci_key_linux(y, 28, 1); hv_xhci_poll(y);
        uint64_t r1, d1; hv_xhci_intr_stats(y, &r1, &d1);
        if (!force) EXPECT(ev_w(0, 3) == 0 && d1 == 1 && r1 == 0, "knob OFF (default): an event for the not-set-up interrupter 1 is dropped and counted (as before)");
        else EXPECT((ev_w(0, 3) & 1) && r1 == 1 && d1 == 0, "knob ON: the same event lands on interrupter 0 and is counted as remapped");
        free(y);
    }
    /* QEMU semantics: in pin mode EVERY event goes to interrupter 0, also when the guest DID set ring 1 up (hcd-xhci.c xhci_event(): v = 0 unconditionally while MSI is off) */
    { HvXhci *y = mk_ready(); hv_xhci_configure(y, 1, 0);
      y->intr[0].erstsz = 1; y->intr[0].erstba = 0x3000; y->intr[0].seg_base = EVR; y->intr[0].seg_size = 16; y->intr[0].pcs = 1;
      uint64_t e1[2] = {0x6000, 16}; memcpy(gmem + 0x3100, e1, 16);
      y->intr[1].erstsz = 1; y->intr[1].erstba = 0x3100; y->intr[1].seg_base = 0x6000; y->intr[1].seg_size = 16; y->intr[1].pcs = 1;
      y->dev[0].slot = 1; y->dev[0].ep_running[KBD_DCI_IN] = 1; y->dev[0].ep[KBD_DCI_IN].dequeue = RING; y->dev[0].ep[KBD_DCI_IN].ccs = 1;
      { uint32_t t[4] = {BUFS, 0, 8u | 1u << 22, (uint32_t)TRB_NORMAL << 10 | 1u | 1u << 5}; memcpy(gmem + RING, t, 16); }
      hv_xhci_key_linux(y, 28, 1); hv_xhci_poll(y);
      uint32_t w3; memcpy(&w3, gmem + 0x6000 + 12, 4);
      EXPECT((ev_w(0, 3) & 1) && w3 == 0, "knob ON, ring 1 properly set up: the event still goes to interrupter 0 and ring 1 stays empty (QEMU pin-mode semantics)");
      free(y);
      y = mk_ready(); hv_xhci_configure(y, 0, 0);
      y->intr[0].erstsz = 1; y->intr[0].erstba = 0x3000; y->intr[0].seg_base = EVR; y->intr[0].seg_size = 16; y->intr[0].pcs = 1;
      y->intr[1].erstsz = 1; y->intr[1].erstba = 0x3100; y->intr[1].seg_base = 0x6000; y->intr[1].seg_size = 16; y->intr[1].pcs = 1;
      y->dev[0].slot = 1; y->dev[0].ep_running[KBD_DCI_IN] = 1; y->dev[0].ep[KBD_DCI_IN].dequeue = RING; y->dev[0].ep[KBD_DCI_IN].ccs = 1;
      { uint32_t t[4] = {BUFS, 0, 8u | 1u << 22, (uint32_t)TRB_NORMAL << 10 | 1u | 1u << 5}; memcpy(gmem + RING, t, 16); }
      memset(gmem + 0x6000, 0, 64);
      hv_xhci_key_linux(y, 28, 1); hv_xhci_poll(y);
      memcpy(&w3, gmem + 0x6000 + 12, 4);
      EXPECT(ev_w(0, 3) == 0 && (w3 & 1), "knob OFF, ring 1 set up: the event is honoured on ring 1 (unchanged default)");
      free(y); }
    { /* two controllers, two different option sets: nothing is shared */
      HvXhci *a = mk(), *b = mk(); hv_xhci_configure(a, 1, 1);
      EXPECT(a->force_intr0 == 1 && b->force_intr0 == 0 && a->nports == 2 && b->nports == 1, "options are per controller (a: intr0+tablet, b: defaults)");
      hv_xhci_set_force_intr0(1); hv_xhci_set_tablet(1);
      HvXhci *c = calloc(1, sizeof *c); pthread_mutex_init(&c->mu, NULL); hv_xhci_configure(c, g_default_force_intr0, g_default_tablet);
      EXPECT(c->force_intr0 == 1 && c->nports == 2, "the process defaults (runner flags) are copied into each new controller");
      hv_xhci_set_force_intr0(0); hv_xhci_set_tablet(0);
      HvXhci *d = calloc(1, sizeof *d); pthread_mutex_init(&d->mu, NULL); hv_xhci_configure(d, g_default_force_intr0, g_default_tablet);
      EXPECT(d->force_intr0 == 0 && d->nports == 1 && c->force_intr0 == 1, "resetting the defaults affects only controllers created afterwards");
      free(a); free(b); free(c); free(d); }
    free(x);
    tablet_tests();
    recovery_tests();
    printf(bad ? "FAIL: %d\n" : "ALL PASS\n", bad);
    return bad != 0;
}
