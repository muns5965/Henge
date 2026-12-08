#include "xhci.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "machine.h"

/* Register layout in BAR 0. */
#define CAPLENGTH 0x40
#define OP 0x40          /* operational registers */
#define PORTREGS 0x440   /* OP + 0x400 */
#define RT 0x1000        /* runtime registers */
#define DB 0x2000        /* doorbells */
#define XECP 0x800       /* extended capabilities */
#define BAR_SIZE 0x4000

/* TRB types. */
enum {
    TRB_NORMAL = 1, TRB_SETUP = 2, TRB_DATA = 3, TRB_STATUS = 4, TRB_LINK = 6, TRB_EVENT_DATA = 7, TRB_NOOP = 8,
    TRB_ENABLE_SLOT = 9, TRB_DISABLE_SLOT = 10, TRB_ADDRESS_DEVICE = 11, TRB_CONFIGURE_EP = 12, TRB_EVALUATE_CTX = 13,
    TRB_RESET_EP = 14, TRB_STOP_EP = 15, TRB_SET_TR_DEQUEUE = 16, TRB_RESET_DEVICE = 17, TRB_NOOP_CMD = 23,
    TRB_TRANSFER_EVENT = 32, TRB_CMD_COMPLETION = 33, TRB_PORT_STATUS = 34,
};
/* Completion codes. */
enum { CC_SUCCESS = 1, CC_TRB_ERROR = 5, CC_STALL = 6, CC_SLOTS_FULL = 9, CC_SLOT_NOT_ENABLED = 11, CC_SHORT_PACKET = 13, CC_CONTEXT_STATE = 19 };

/* PORTSC bits. */
#define PORT_CCS (1u << 0)
#define PORT_PED (1u << 1)
#define PORT_PR (1u << 4)
#define PORT_PLS_SHIFT 5
#define PORT_PP (1u << 9)
#define PORT_SPEED_SHIFT 10
#define PORT_LWS (1u << 16)
#define PORT_CSC (1u << 17)
#define PORT_PEC (1u << 18)
#define PORT_WRC (1u << 19)
#define PORT_OCC (1u << 20)
#define PORT_PRC (1u << 21)
#define PORT_PLC (1u << 22)
#define PORT_CEC (1u << 23)
#define PORT_CHANGES (PORT_CSC | PORT_PEC | PORT_WRC | PORT_OCC | PORT_PRC | PORT_PLC | PORT_CEC)
#define SPEED_FULL 1

#define KBD_DCI_IN 3 /* endpoint 1 IN */
#define TAB_DCI_IN 3 /* the tablet's endpoint 1 IN */

/* ---- the keyboard's descriptors (USB HID 1.11 boot keyboard) ---- */

static const uint8_t report_desc[] = {
    0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75, 0x01,
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x01, 0x95, 0x06,
    0x75, 0x08, 0x15, 0x00, 0x26, 0xff, 0x00, 0x05, 0x07, 0x19, 0x00, 0x29, 0xff, 0x81, 0x00, 0xc0,
};

static const uint8_t device_desc[18] = {
    18, 1, 0x00, 0x02, 0, 0, 0, 64, /* USB 2.0, class per interface, EP0 64 bytes */
    0xac, 0x05, 0x20, 0x02,         /* vendor Apple, product 0x0220 (an ANSI keyboard): macOS knows its layout, no Keyboard Setup Assistant */
    0x00, 0x01, 1, 2, 3, 1,         /* bcdDevice 1.00, strings 1-3, one configuration */
};

static const uint8_t config_desc[34] = {
    9, 2, 34, 0, 1, 1, 0, 0xa0, 50,           /* one interface, remote wakeup, 100 mA */
    9, 4, 0, 0, 1, 3, 1, 1, 0,                /* interface 0: HID, boot, keyboard */
    9, 0x21, 0x11, 0x01, 0, 1, 0x22, sizeof report_desc, 0, /* HID 1.11, one report descriptor */
    7, 5, 0x81, 3, 8, 0, 10,                  /* EP1 IN, interrupt, 8 bytes, every 10 ms */
};

static const char *const strings[] = {NULL, "HengeVM", "HengeVM USB Keyboard", "1"};

/* ---- the tablet's descriptors: QEMU usb-tablet (hw/usb/dev-hid.c qemu_tablet_hid_report_descriptor, desc_tablet): 5 buttons, X and Y absolute 0..0x7fff (16 bit), wheel relative (8 bit signed).
   Interface class HID, subclass 0 (NOT a boot device), protocol 0; the report is 6 bytes: [buttons, X lo, X hi, Y lo, Y hi, wheel]. ---- */

static const uint8_t tab_report_desc[] = {
    0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x09, 0x01, 0xa1, 0x00,                         /* Generic Desktop, Mouse, Application, Pointer, Physical */
    0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95, 0x05, 0x75, 0x01, 0x81, 0x02, /* 5 buttons */
    0x95, 0x01, 0x75, 0x03, 0x81, 0x01,                                                 /* 3 bits padding */
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xff, 0x7f, 0x35, 0x00, 0x46, 0xff, 0x7f, 0x75, 0x10, 0x95, 0x02, 0x81, 0x02, /* X, Y: 0..0x7fff, 16 bit, absolute */
    0x05, 0x01, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x35, 0x00, 0x45, 0x00, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06, /* wheel: -127..127, relative */
    0xc0, 0xc0,
};
#define TAB_REPORT_LEN 6

static const uint8_t tab_device_desc[18] = {
    18, 1, 0x00, 0x02, 0, 0, 0, 64,  /* USB 2.0, class per interface, EP0 64 bytes (the keyboard's values, which macOS enumerated before) */
    0x27, 0x06, 0x01, 0x00,          /* vendor 0x0627, product 0x0001: what QEMU's usb-tablet reports */
    0x00, 0x00, 1, 2, 3, 1,          /* bcdDevice 0, strings 1-3, one configuration */
};

static const uint8_t tab_config_desc[34] = {
    9, 2, 34, 0, 1, 1, 0, 0xa0, 50,           /* one interface, remote wakeup, 100 mA */
    9, 4, 0, 0, 1, 3, 0, 0, 0,                /* interface 0: HID, no boot subclass, protocol 0 */
    9, 0x21, 0x01, 0x00, 0, 1, 0x22, sizeof tab_report_desc, 0, /* HID 1.00 (as QEMU), one report descriptor */
    7, 5, 0x81, 3, 8, 0, 10,                  /* EP1 IN, interrupt, 8 bytes, every 10 ms */
};

static const char *const tab_strings[] = {NULL, "QEMU", "QEMU USB Tablet", "28754"};

typedef struct HvXhciProfile {
    const uint8_t *device, *config, *report;
    int device_len, config_len, report_len;
    const char *const *strings;
    int nstrings;
} HvXhciProfile;

static const HvXhciProfile profiles[2] = {
    {device_desc, config_desc, report_desc, sizeof device_desc, sizeof config_desc, sizeof report_desc, strings, sizeof strings / sizeof strings[0]},
    {tab_device_desc, tab_config_desc, tab_report_desc, sizeof tab_device_desc, sizeof tab_config_desc, sizeof tab_report_desc, tab_strings, sizeof tab_strings / sizeof tab_strings[0]},
};

static int xlog(void) {
    static int on = -1;
    if (on < 0) on = getenv("HV_XHCI_LOG") != NULL;
    return on;
}

/* ---- guest memory ---- */

static void rd(HvXhci *x, uint64_t pa, void *buf, unsigned len) {
    if (hv_phys_read(x->m, pa, buf, len) != 0) memset(buf, 0, len);
}

static void wr(HvXhci *x, uint64_t pa, const void *buf, unsigned len) {
    hv_phys_write(x->m, pa, buf, len);
}

static uint32_t rd32(HvXhci *x, uint64_t pa) {
    uint32_t v;
    rd(x, pa, &v, 4);
    return v;
}

/* ---- interrupts and the event ring ---- */

static void update_irq(HvXhci *x) {
    int level = 0;
    for (int i = 0; i < HV_XHCI_INTRS; i++) level |= (x->intr[i].iman & 1) && (x->intr[i].iman & 2); /* IP, IE */
    hv_pci_set_intx(&x->pci, level && (x->usbcmd & 4)); /* INTE */
}

static void load_segment(HvXhci *x, struct HvXhciIntr *it) {
    uint64_t entry[2];
    rd(x, it->erstba + 16ull * it->seg_index, entry, 16);
    it->seg_base = entry[0] & ~0x3full;
    it->seg_size = (uint32_t)entry[1] & 0xffff;
    it->index = 0;
}

/* QEMU vmapple's "conditional-intr-mapping" (compat prop for TYPE_XHCI_PCI): the macOS xHCI driver targets event rings 1 and 2 even though this
   controller only has the one INTx pin, so QEMU forces EVERY event onto interrupter 0 while MSI/MSI-X is not active (hw/usb/hcd-xhci.c xhci_event(): v = 0, also when the guest
   did set ring 1/2 up; here there is never MSI, so that is always). force_intr0 = QEMU's behaviour exactly. Default OFF = the behaviour so far (the TRB's interrupter target is honoured; an
   event for a ring the guest has not set up is dropped). Whether this changes anything on this guest is UNVERIFIED; counted in intr_remapped / intr_dropped (per controller) so a log
   shows which case happens. The options below are process-wide DEFAULTS copied into each controller at create (a new VM run starts from them and from zeroed counters). */
static int g_default_force_intr0, g_default_tablet;
void hv_xhci_set_force_intr0(int on) { g_default_force_intr0 = on != 0; }
void hv_xhci_set_tablet(int on) { g_default_tablet = on != 0; }
void hv_xhci_intr_stats(const HvXhci *x, uint64_t *remapped, uint64_t *dropped) {
    *remapped = __atomic_load_n(&x->intr_remapped, __ATOMIC_RELAXED); *dropped = __atomic_load_n(&x->intr_dropped, __ATOMIC_RELAXED);
}

static void event_to(HvXhci *x, int target, uint64_t param, uint32_t status, uint32_t control) {
    if (x->force_intr0 && target != 0) { target = 0; __atomic_add_fetch(&x->intr_remapped, 1, __ATOMIC_RELAXED); }
    else if (target != 0 && target < HV_XHCI_INTRS && (!x->intr[target].erstsz || !x->intr[target].seg_size)) __atomic_add_fetch(&x->intr_dropped, 1, __ATOMIC_RELAXED);
    struct HvXhciIntr *it = &x->intr[target < HV_XHCI_INTRS ? target : 0];
    if (!it->erstsz || !it->seg_size) return;
    uint32_t trb[4] = {(uint32_t)param, (uint32_t)(param >> 32), status, (control & ~1u) | (uint32_t)it->pcs};
    wr(x, it->seg_base + 16ull * it->index, trb, 16);
    if (++it->index == it->seg_size) { /* next segment, or wrap and flip the cycle */
        if (++it->seg_index >= it->erstsz) {
            it->seg_index = 0;
            it->pcs ^= 1;
        }
        load_segment(x, it);
    }
    it->iman |= 1;        /* IP */
    x->usbsts |= 1u << 3; /* EINT */
    update_irq(x);
}

static void event(HvXhci *x, uint64_t param, uint32_t status, uint32_t control) {
    event_to(x, 0, param, status, control);
}

static void port_event(HvXhci *x, int port) {
    event(x, (uint64_t)(port + 1) << 24, (uint32_t)CC_SUCCESS << 24, TRB_PORT_STATUS << 10);
}

static void cmd_completion(HvXhci *x, uint64_t trb_pa, int cc, int slot) {
    event(x, trb_pa, (uint32_t)cc << 24, TRB_CMD_COMPLETION << 10 | (uint32_t)slot << 24);
}

static void transfer_event(HvXhci *x, uint64_t trb_pa, int cc, uint32_t residual, int slot, int dci) {
    uint32_t dw2 = rd32(x, trb_pa + 8); /* each transfer TRB names its interrupter (bits 31:22) */
    event_to(x, (int)(dw2 >> 22), trb_pa, (uint32_t)cc << 24 | (residual & 0xffffff), TRB_TRANSFER_EVENT << 10 | (uint32_t)dci << 16 | (uint32_t)slot << 24);
}

/* ---- rings ---- */

/* Next TRB the guest owns on a ring, following links; 0 if the ring is empty. */
static int ring_peek(HvXhci *x, HvXhciRing *r, uint32_t trb[4], uint64_t *at) {
    for (int guard = 0; guard < 64; guard++) {
        /* The guest writes the TRB, then its cycle bit, from another core:
           read the control word first (acquire), then the rest. */
        uint32_t *ctl = hv_phys_ptr(x->m, r->dequeue + 12, 4);
        uint32_t c = ctl ? __atomic_load_n(ctl, __ATOMIC_ACQUIRE) : 0;
        if ((c & 1) != (uint32_t)r->ccs) return 0;
        rd(x, r->dequeue, trb, 12);
        trb[3] = c;
        if (((trb[3] >> 10) & 0x3f) == TRB_LINK) {
            if (trb[3] & 2) r->ccs ^= 1; /* toggle cycle */
            r->dequeue = ((uint64_t)trb[1] << 32 | trb[0]) & ~0xfull;
            continue;
        }
        *at = r->dequeue;
        return 1;
    }
    return 0;
}

static void ring_advance(HvXhciRing *r) {
    r->dequeue += 16;
}

/* ---- device contexts (32 bytes each; the output context is at DCBAA[slot]) ---- */

static uint64_t out_ctx(HvXhci *x, int slot) {
    uint64_t p;
    rd(x, x->dcbaap + 8ull * slot, &p, 8);
    return p & ~0x3full;
}

static void set_ep_state(HvXhci *x, int slot, int dci, uint32_t state) {
    uint64_t ctx = out_ctx(x, slot) + 32ull * dci;
    uint32_t dw0 = rd32(x, ctx);
    dw0 = (dw0 & ~7u) | state;
    wr(x, ctx, &dw0, 4);
}

/* ---- the keyboard's control requests ---- */

/* Answer a SETUP on endpoint 0. Returns the reply length (data to send for IN
   requests), or -1 to stall. */
static int control(HvXhci *x, HvXhciDev *dv, const uint8_t setup[8], uint8_t *out, int max) {
    const HvXhciProfile *pf = &profiles[dv->kind];
    HvXhciCtl *cc = &dv->ctl;
    uint8_t type = setup[0], req = setup[1];
    uint16_t value = (uint16_t)(setup[2] | setup[3] << 8);
    if (xlog()) fprintf(stderr, "xhci: request %02x %02x value %04x len %u\n", type, req, value, setup[6] | setup[7] << 8);
    const uint8_t *src = NULL;
    int len = 0;
    uint8_t tmp[64];
    {   /* counts of what the guest asks (observability) */
#define BUMP(f) __atomic_add_fetch(&cc->f, 1, __ATOMIC_RELAXED)
        BUMP(total);
        uint8_t dt0 = (uint8_t)(value >> 8);
        if ((type == 0x80 || type == 0x81) && req == 6) {
            if (dt0 < 32) __atomic_or_fetch(&cc->desc_types_seen, 1u << dt0, __ATOMIC_RELAXED);
            if (type == 0x80 && dt0 == 1) BUMP(get_dev_desc);
            else if (type == 0x80 && dt0 == 2) BUMP(get_cfg_desc);
            else if (type == 0x80 && dt0 == 3) BUMP(get_str_desc);
            else if (type == 0x81 && dt0 == 0x22) BUMP(get_report_desc);
            else BUMP(other);
        } else if (type == 0x00 && req == 9) BUMP(set_config);
        else if (type == 0x21 && req == 10) BUMP(set_idle);
        else if (type == 0x21 && req == 11) BUMP(set_protocol);
        else if (type == 0x21 && req == 9) BUMP(set_report);
        else if (type == 0xa1 && req == 1) BUMP(get_report);
        else BUMP(other);
    }
    if (type == 0x80 && req == 6) { /* GET_DESCRIPTOR (device) */
        uint8_t dt = value >> 8, idx = value & 0xff;
        if (dt == 1) src = pf->device, len = pf->device_len;
        else if (dt == 2) src = pf->config, len = pf->config_len;
        else if (dt == 3) {
            if (idx == 0) {
                tmp[0] = 4, tmp[1] = 3, tmp[2] = 0x09, tmp[3] = 0x04; /* English (US) */
                src = tmp, len = 4;
            } else if (idx < pf->nstrings) {
                const char *s = pf->strings[idx];
                int n = (int)strlen(s);
                tmp[0] = (uint8_t)(2 + 2 * n), tmp[1] = 3;
                for (int i = 0; i < n; i++) tmp[2 + 2 * i] = (uint8_t)s[i], tmp[3 + 2 * i] = 0;
                src = tmp, len = 2 + 2 * n;
            } else
                return -1;
        } else
            return -1; /* no device qualifier: full speed only */
    } else if (type == 0x81 && req == 6) { /* GET_DESCRIPTOR (interface): HID, report */
        if ((value >> 8) == 0x22) src = pf->report, len = pf->report_len;
        else if ((value >> 8) == 0x21) src = pf->config + 18, len = 9;
        else return -1;
    } else if (type == 0x80 && req == 0) { /* GET_STATUS */
        tmp[0] = 0, tmp[1] = 0;
        src = tmp, len = 2;
    } else if ((type == 0x81 || type == 0x82) && req == 0) {
        tmp[0] = 0, tmp[1] = 0;
        src = tmp, len = 2;
    } else if (type == 0x80 && req == 8) { /* GET_CONFIGURATION */
        tmp[0] = (uint8_t)dv->configured;
        src = tmp, len = 1;
    } else if (type == 0x00 && req == 9) { /* SET_CONFIGURATION */
        dv->configured = value & 0xff;
        return 0;
    } else if (type == 0x81 && req == 10) { /* GET_INTERFACE */
        tmp[0] = 0;
        src = tmp, len = 1;
    } else if (type == 0xa1 && req == 1) { /* GET_REPORT */
        if (dv->kind == HV_XHCI_DEV_TABLET) {   /* the current pointer state, wheel 0 */
            pthread_mutex_lock(&x->mu);
            tmp[0] = x->tbuttons, tmp[1] = (uint8_t)x->tx, tmp[2] = (uint8_t)(x->tx >> 8), tmp[3] = (uint8_t)x->ty, tmp[4] = (uint8_t)(x->ty >> 8), tmp[5] = 0;
            pthread_mutex_unlock(&x->mu);
            src = tmp, len = TAB_REPORT_LEN;
        } else src = x->state, len = 8;
    } else if (type == 0xa1 && (req == 2 || req == 3)) { /* GET_IDLE, GET_PROTOCOL */
        if (dv->kind == HV_XHCI_DEV_TABLET) tmp[0] = (uint8_t)(req == 3 ? dv->protocol : dv->idle);   /* the tablet remembers what SET_IDLE / SET_PROTOCOL said */
        else tmp[0] = req == 3 ? 1 : 0;
        src = tmp, len = 1;
    } else if (dv->kind == HV_XHCI_DEV_TABLET && type == 0x21 && (req == 10 || req == 11)) { /* SET_IDLE (wValue high byte = duration), SET_PROTOCOL (wValue 0 boot, 1 report) */
        if (req == 10) dv->idle = value >> 8; else dv->protocol = value & 1;
        return 0;
    } else if ((type & 0x60) == 0x20 || (type == 0x00 && (req == 1 || req == 3)) || (type == 0x01 && req == 11) ||
               (type == 0x02 && (req == 1 || req == 3))) {
        return 0; /* SET_IDLE, SET_PROTOCOL, SET_REPORT (LEDs), features, SET_INTERFACE: accepted */
    } else {
        if (x->m->log) fprintf(stderr, "hengevm: xhci: unhandled request %02x %02x value %04x\n", type, req, value);
        return -1;
    }
    if (len > max) len = max;
    memcpy(out, src, (size_t)len);
    return len;
}

/* Run the control transfers queued on the keyboard's endpoint 0. */
static void run_ep0(HvXhci *x, HvXhciDev *dv) {
    int slot = dv->slot;
    HvXhciRing *r = &dv->ep[1];
    uint32_t trb[4];
    uint64_t at;
    uint8_t setup[8], reply[256];
    int reply_len = 0, stalled = 0;
    while (ring_peek(x, r, trb, &at)) {
        int type = (trb[3] >> 10) & 0x3f;
        int ioc = (trb[3] >> 5) & 1;
        if (type == TRB_SETUP) {
            memcpy(setup, trb, 8);
            uint16_t wlen = (uint16_t)(setup[6] | setup[7] << 8);
            reply_len = control(x, dv, setup, reply, wlen < sizeof reply ? wlen : (int)sizeof reply);
            stalled = reply_len < 0;
            ring_advance(r);
            if (stalled) {
                __atomic_add_fetch(&dv->ctl.stalled, 1, __ATOMIC_RELAXED);
                transfer_event(x, at, CC_STALL, 0, slot, 1);
                set_ep_state(x, slot, 1, 2); /* halted */
                dv->ep_running[1] = 0;
                return;
            }
            if (ioc) transfer_event(x, at, CC_SUCCESS, 0, slot, 1);
        } else if (type == TRB_DATA) {
            uint64_t buf = (uint64_t)trb[1] << 32 | trb[0];
            uint32_t want = trb[2] & 0x1ffff;
            int in = (trb[3] >> 16) & 1;
            uint32_t n = 0;
            if (in) {
                n = reply_len < 0 ? 0 : (uint32_t)reply_len < want ? (uint32_t)reply_len : want;
                if (n) wr(x, buf, reply, n);
            } else {
                n = want; /* SET_REPORT and friends: take the data and ignore it */
            }
            ring_advance(r);
            int isp = (trb[3] >> 2) & 1;
            if (ioc || (isp && n < want)) transfer_event(x, at, n < want ? CC_SHORT_PACKET : CC_SUCCESS, want - n, slot, 1);
        } else if (type == TRB_STATUS) {
            ring_advance(r);
            if (ioc) transfer_event(x, at, CC_SUCCESS, 0, slot, 1);
        } else {
            ring_advance(r);
            if (ioc) transfer_event(x, at, CC_SUCCESS, 0, slot, 1);
        }
    }
}

static void kbd_resync(HvXhci *x);
static void tab_resync(HvXhci *x);

/* Give waiting key reports to the interrupt IN endpoint's posted transfers. */
static void run_ep_in(HvXhci *x) {
    HvXhciDev *dv = &x->dev[HV_XHCI_DEV_KEYBOARD];
    int slot = dv->slot;
    if (!slot || !dv->ep_running[KBD_DCI_IN]) return;
    HvXhciRing *r = &dv->ep[KBD_DCI_IN];
    uint32_t trb[4];
    uint64_t at;
    pthread_mutex_lock(&x->mu);
    while (x->rhead != x->rtail && ring_peek(x, r, trb, &at)) {
        int type = (trb[3] >> 10) & 0x3f;
        ring_advance(r);
        if (type != TRB_NORMAL) continue;
        uint64_t buf = (uint64_t)trb[1] << 32 | trb[0];
        uint32_t want = trb[2] & 0x1ffff;
        uint32_t n = want < 8 ? want : 8;
        wr(x, buf, x->reports[x->rhead % HV_XHCI_REPORTS], n);
        memcpy(x->kdel, x->reports[x->rhead % HV_XHCI_REPORTS], 8);
        __atomic_store_n(&x->kseq_d, x->rseq[x->rhead % HV_XHCI_REPORTS], __ATOMIC_RELEASE);
        x->rhead++;
        x->delivered++;
        if (__atomic_add_fetch(&x->kbd_events, 1, __ATOMIC_RELAXED) == 1) x->erdp_at_first_kbd = __atomic_load_n(&x->erdp_writes, __ATOMIC_RELAXED);
        transfer_event(x, at, n < want ? CC_SHORT_PACKET : CC_SUCCESS, want - n, slot, KBD_DCI_IN);
        kbd_resync(x);   /* a slot is free now: a refused state goes out as ONE report (see kbd_resync) */
    }
    if (x->rhead != x->rtail) __atomic_add_fetch(&x->starved_polls, 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&x->mu);
}

/* The same for the tablet: waiting pointer reports (6 bytes) go into the buffers the guest posted on its interrupt IN endpoint. */
static void run_tab_in(HvXhci *x) {
    HvXhciDev *dv = &x->dev[HV_XHCI_DEV_TABLET];
    int slot = dv->slot;
    if (x->nports < 2 || !slot || !dv->ep_running[TAB_DCI_IN]) return;
    HvXhciRing *r = &dv->ep[TAB_DCI_IN];
    uint32_t trb[4];
    uint64_t at;
    pthread_mutex_lock(&x->mu);
    while (x->thead != x->ttail && ring_peek(x, r, trb, &at)) {
        int type = (trb[3] >> 10) & 0x3f;
        ring_advance(r);
        if (type != TRB_NORMAL) continue;
        uint64_t buf = (uint64_t)trb[1] << 32 | trb[0];
        uint32_t want = trb[2] & 0x1ffff;
        uint32_t n = want < TAB_REPORT_LEN ? want : TAB_REPORT_LEN;
        wr(x, buf, x->treports[x->thead % HV_XHCI_REPORTS], n);
        { const uint8_t *dr = x->treports[x->thead % HV_XHCI_REPORTS]; x->tdel_btn = dr[0]; x->tdel_x = (uint16_t)(dr[1] | dr[2] << 8); x->tdel_y = (uint16_t)(dr[3] | dr[4] << 8); }
        x->thead++;
        x->tab_delivered++;
        if (__atomic_add_fetch(&x->tab_xfer_events, 1, __ATOMIC_RELAXED) == 1) x->tab_erdp_at_first = __atomic_load_n(&x->erdp_writes, __ATOMIC_RELAXED);
        transfer_event(x, at, n < want ? CC_SHORT_PACKET : CC_SUCCESS, want - n, slot, TAB_DCI_IN);
        tab_resync(x);
    }
    if (x->thead != x->ttail) __atomic_add_fetch(&x->tab_starved_polls, 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&x->mu);
}

/* ---- commands ---- */

/* The device a slot was addressed for; a slot nobody addressed (a guest bug) gets the scratch device so it can never disturb a real one. */
static HvXhciDev *dev_of_slot(HvXhci *x, int slot) {
    for (int i = 0; i < x->nports; i++) if (slot >= 1 && x->dev[i].slot == slot) return &x->dev[i];
    return &x->scratch;
}

static void init_ring_from_ctx(HvXhci *x, HvXhciDev *dv, int slot, int dci) {
    uint64_t ctx = out_ctx(x, slot) + 32ull * dci;
    uint64_t deq;
    rd(x, ctx + 8, &deq, 8);
    dv->ep[dci].dequeue = deq & ~0xfull;
    dv->ep[dci].ccs = (int)(deq & 1);
    dv->ep_running[dci] = 1;
}

static int address_device(HvXhci *x, int slot, uint64_t input, int bsr) {
    uint64_t out = out_ctx(x, slot);
    uint8_t slot_ctx[32], ep0[32];
    rd(x, input + 32, slot_ctx, 32);
    rd(x, input + 64, ep0, 32);
    int port = slot_ctx[6]; /* root hub port number, dword 1 bits 23:16 */
    if (port < 1 || port > x->nports) return CC_TRB_ERROR;   /* port 1 = keyboard; port 2 = tablet when it exists */
    HvXhciDev *dv = &x->dev[port - 1];
    uint32_t dw3 = (uint32_t)(bsr ? 1 : 2) << 27 | (uint32_t)(bsr ? 0 : slot); /* default or addressed; address = slot */
    memcpy(slot_ctx + 12, &dw3, 4);
    uint32_t e0 = 0;
    memcpy(&e0, ep0, 4);
    e0 = (e0 & ~7u) | 1; /* running */
    memcpy(ep0, &e0, 4);
    wr(x, out, slot_ctx, 32);
    wr(x, out + 32, ep0, 32);
    dv->slot = slot;
    init_ring_from_ctx(x, dv, slot, 1);
    return CC_SUCCESS;
}

static int configure_endpoints(HvXhci *x, int slot, uint64_t input, int deconfigure) {
    uint64_t out = out_ctx(x, slot);
    HvXhciDev *dv = dev_of_slot(x, slot);
    if (deconfigure) {
        for (int dci = 2; dci < HV_XHCI_EPS; dci++) dv->ep_running[dci] = 0;
        return CC_SUCCESS;
    }
    uint32_t drop = rd32(x, input), add = rd32(x, input + 4);
    for (int dci = 2; dci < HV_XHCI_EPS; dci++) {
        if (drop & (1u << dci)) {
            dv->ep_running[dci] = 0;
            uint8_t zero[32] = {0};
            wr(x, out + 32ull * dci, zero, 32);
        }
        if (add & (1u << dci)) {
            uint8_t ep[32];
            rd(x, input + 32ull * (dci + 1), ep, 32);
            uint32_t e0;
            memcpy(&e0, ep, 4);
            e0 = (e0 & ~7u) | 1;
            memcpy(ep, &e0, 4);
            wr(x, out + 32ull * dci, ep, 32);
            init_ring_from_ctx(x, dv, slot, dci);
        }
    }
    if (add & 1) { /* slot context: context entries and friends */
        uint8_t slot_ctx[32];
        rd(x, input + 32, slot_ctx, 32);
        uint32_t dw3 = (uint32_t)3 << 27 | (uint32_t)slot; /* configured */
        memcpy(slot_ctx + 12, &dw3, 4);
        wr(x, out, slot_ctx, 32);
    } else {
        uint32_t dw3 = (uint32_t)3 << 27 | (uint32_t)slot;
        wr(x, out + 12, &dw3, 4);
    }
    return CC_SUCCESS;
}

static void run_commands(HvXhci *x) {
    uint32_t trb[4];
    uint64_t at;
    while (ring_peek(x, &x->cmd, trb, &at)) {
        ring_advance(&x->cmd);
        int type = (trb[3] >> 10) & 0x3f;
        int slot = (int)(trb[3] >> 24);
        uint64_t ptr = ((uint64_t)trb[1] << 32 | trb[0]) & ~0xfull;
        int cc = CC_SUCCESS;
        if (xlog()) fprintf(stderr, "xhci: command %d slot %d ptr %llx dw3 %08x\n", type, slot, (unsigned long long)ptr, trb[3]);
        /* The slot ID is the guest's to write (8 bits): every command but these two indexes x->slots with it. */
        if (type != TRB_ENABLE_SLOT && type != TRB_NOOP_CMD && (slot < 1 || slot > HV_XHCI_SLOTS)) {
            cmd_completion(x, at, CC_SLOT_NOT_ENABLED, slot);
            continue;
        }
        switch (type) {
        case TRB_ENABLE_SLOT: {
            int s = 1;
            while (s <= HV_XHCI_SLOTS && x->slot_used[s]) s++;
            if (s > HV_XHCI_SLOTS) {
                cmd_completion(x, at, CC_SLOTS_FULL, 0);
                continue;
            }
            x->slot_used[s] = 1;
            cmd_completion(x, at, CC_SUCCESS, s);
            continue;
        }
        case TRB_DISABLE_SLOT:
            if (slot >= 1 && slot <= HV_XHCI_SLOTS) x->slot_used[slot] = 0;
            for (int i = 0; i < x->nports; i++) if (slot == x->dev[i].slot) {
                x->dev[i].slot = 0;
                memset(x->dev[i].ep_running, 0, sizeof x->dev[i].ep_running);
            }
            break;
        case TRB_ADDRESS_DEVICE:
            cc = address_device(x, slot, ptr, (trb[3] >> 9) & 1);
            break;
        case TRB_CONFIGURE_EP:
            cc = configure_endpoints(x, slot, ptr, (trb[3] >> 9) & 1);
            break;
        case TRB_EVALUATE_CTX: { /* EP0 max packet size, slot fields: copy what was added */
            uint32_t add = rd32(x, ptr + 4);
            uint64_t out = out_ctx(x, slot);
            if (add & 2) {
                uint32_t dw1 = rd32(x, ptr + 64 + 4);
                wr(x, out + 32 + 4, &dw1, 4);
            }
            break;
        }
        case TRB_RESET_EP: {
            int dci = (trb[3] >> 16) & 0x1f;
            set_ep_state(x, slot, dci, 3); /* stopped */
            break;
        }
        case TRB_STOP_EP: {
            int dci = (trb[3] >> 16) & 0x1f;
            HvXhciDev *dv = dev_of_slot(x, slot);
            dv->ep_running[dci] = 0;
            set_ep_state(x, slot, dci, 3);
            /* The dequeue pointer goes back into the context for the driver to read. */
            uint64_t deq = dv->ep[dci].dequeue | (uint64_t)dv->ep[dci].ccs;
            wr(x, out_ctx(x, slot) + 32ull * dci + 8, &deq, 8);
            break;
        }
        case TRB_SET_TR_DEQUEUE: {
            int dci = (trb[3] >> 16) & 0x1f;
            uint64_t p = (uint64_t)trb[1] << 32 | trb[0];
            HvXhciDev *dv = dev_of_slot(x, slot);
            dv->ep[dci].dequeue = p & ~0xfull;
            dv->ep[dci].ccs = (int)(p & 1);
            wr(x, out_ctx(x, slot) + 32ull * dci + 8, &p, 8);
            break;
        }
        case TRB_RESET_DEVICE: {
            HvXhciDev *dv = dev_of_slot(x, slot);
            for (int dci = 2; dci < HV_XHCI_EPS; dci++) dv->ep_running[dci] = 0;
            uint32_t dw3 = (uint32_t)1 << 27; /* default state, address 0 */
            wr(x, out_ctx(x, slot) + 12, &dw3, 4);
            dv->configured = 0;
            break;
        }
        case TRB_NOOP_CMD:
            break;
        default:
            if (x->m->log) fprintf(stderr, "hengevm: xhci: unhandled command TRB type %d\n", type);
            cc = CC_TRB_ERROR;
            break;
        }
        cmd_completion(x, at, cc, slot);
    }
}

/* ---- ports ---- */

static void port_connect(HvXhci *x) {
    for (int p = 0; p < x->nports; p++) {
        x->portsc[p] = PORT_PP | PORT_CCS | PORT_CSC | (uint32_t)SPEED_FULL << PORT_SPEED_SHIFT | 7u << PORT_PLS_SHIFT;
        port_event(x, p);
    }
}

static void port_write(HvXhci *x, int p, uint32_t v) {
    if (xlog()) fprintf(stderr, "xhci: portsc write %08x (was %08x)\n", v, x->portsc[p]);
    uint32_t s = x->portsc[p];
    s &= ~(v & PORT_CHANGES); /* write 1 to clear */
    if (v & PORT_PED) s &= ~PORT_PED;
    if (v & PORT_PR) { /* reset: enabled, in U0 */
        s = (s & ~(0xfu << PORT_PLS_SHIFT)) | PORT_PED | PORT_PRC;
        x->portsc[p] = s;
        port_event(x, p);
        return;
    }
    if ((v & PORT_LWS) && (s & PORT_CCS)) {
        uint32_t pls = (v >> PORT_PLS_SHIFT) & 0xf;
        s = (s & ~(0xfu << PORT_PLS_SHIFT)) | pls << PORT_PLS_SHIFT;
        if (pls == 0 || pls == 15) { /* U0 or resume: report the link change */
            s = (s & ~(0xfu << PORT_PLS_SHIFT)) | PORT_PLC;
            x->portsc[p] = s;
            port_event(x, p);
            return;
        }
    }
    s = (s & ~PORT_PP) | (v & PORT_PP);
    x->portsc[p] = s;
}

/* ---- registers ---- */

static void reset(HvXhci *x) {
    x->usbcmd = 0;
    x->usbsts = 1; /* halted */
    x->dnctrl = x->config = 0;
    x->dcbaap = 0;
    memset(&x->cmd, 0, sizeof x->cmd);
    memset(x->intr, 0, sizeof x->intr);
    for (int i = 0; i < HV_XHCI_INTRS; i++) x->intr[i].pcs = 1;
    memset(x->slot_used, 0, sizeof x->slot_used);
    for (int i = 0; i < HV_XHCI_PORTS; i++) {
        memset(x->dev[i].ep_running, 0, sizeof x->dev[i].ep_running);
        x->dev[i].slot = 0;
        x->dev[i].configured = 0;
        x->dev[i].protocol = 1;   /* report protocol is the HID default */
        x->dev[i].idle = 0;
    }
    for (int p = 0; p < x->nports; p++) x->portsc[p] = PORT_PP | PORT_CCS | PORT_CSC | (uint32_t)SPEED_FULL << PORT_SPEED_SHIFT | 7u << PORT_PLS_SHIFT;
    /* The devices are re-enumerated: the guest starts with NO device state. Reports queued for the old endpoints are dropped, the delivered state (kdel, tdel_*) is "nothing pressed", the desired state is
       released too (a key still held on the host would otherwise come back as a ghost press through the resync after the guest's next enumeration; the host's own later UP is then a harmless no-op), and
       the refused / resync-pending flags and the carried wheel go with them. The tablet POSITION (tx, ty) is kept: it is where the pointer is, not a pressed state, and the delivered position follows it.
       Counters and the sequence numbers only ever grow (a waiter on a pre-reset report sees it never delivered); they are NOT cleared. */
    pthread_mutex_lock(&x->mu);
    memset(x->state, 0, sizeof x->state); memset(x->kdel, 0, sizeof x->kdel);
    x->rhead = x->rtail = 0; x->kbd_resync_pending = 0;
    x->tbuttons = 0; x->tdel_btn = 0; x->tdel_x = x->tx; x->tdel_y = x->ty;
    x->thead = x->ttail = 0; x->tab_resync_pending = 0; x->twheel_carry = 0;
    pthread_mutex_unlock(&x->mu);
    __atomic_add_fetch(&x->reset_gen, 1, __ATOMIC_RELEASE);   /* after the state is cleared: a poller that sees the new generation sees the cleared state */
    update_irq(x);
}

static uint64_t bar_read(HvPciDev *d, int bar, uint64_t off, unsigned size) {
    HvXhci *x = d->opaque;
    if (bar != 0) return 0;
    uint64_t v = 0;
    if (xlog()) {
        static int n;
        if (n++ < 60) fprintf(stderr, "xhci: read +%llx (%u)\n", (unsigned long long)off, size);
    }
    if (off < CAPLENGTH) {
        const uint32_t cap[8] = {
            CAPLENGTH | 0x0100u << 16,                           /* CAPLENGTH, HCIVERSION 1.0 */
            HV_XHCI_SLOTS | (uint32_t)HV_XHCI_INTRS << 8 | (uint32_t)x->nports << 24, /* slots, interrupters, ports */
            1u << 4,                                             /* ERST max 2 segments */
            0,
            1u | (uint32_t)(XECP / 4) << 16,                     /* 64-bit addressing, extended caps */
            DB,
            RT,
            0,
        };
        uint32_t i = (uint32_t)off / 4;
        v = cap[i];
        if (size == 8 && i + 1 < 8) v |= (uint64_t)cap[i + 1] << 32;
        v >>= 8 * (off & 3);
    } else if (off >= XECP && off < XECP + 16) { /* Supported Protocol: USB 2.0 on port 1 */
        const uint32_t ext[4] = {2u | 0x0200u << 16, 0x20425355, 1u | (uint32_t)x->nports << 8, 0};
        uint32_t i = (uint32_t)(off - XECP) / 4;
        v = ext[i];
        if (size == 8 && i + 1 < 4) v |= (uint64_t)ext[i + 1] << 32;
    } else if (off >= OP && off < PORTREGS) {
        switch (off - OP) {
        case 0x00: v = x->usbcmd; break;
        case 0x04: v = x->usbsts; break;
        case 0x08: v = 1; break; /* 4 KB pages */
        case 0x14: v = x->dnctrl; break;
        case 0x18: v = x->cmd_running ? 8 : 0; break; /* CRCR reads CRR only */
        case 0x1c: v = 0; break;
        case 0x30: v = size == 8 ? x->dcbaap : (uint32_t)x->dcbaap; break;
        case 0x34: v = x->dcbaap >> 32; break;
        case 0x38: v = x->config; break;
        }
    } else if (off >= PORTREGS && off < PORTREGS + 16u * (unsigned)x->nports) {
        int p = (int)(off - PORTREGS) / 16;
        v = (off - PORTREGS) % 16 == 0 ? x->portsc[p] : 0;
    } else if (off >= RT && off < RT + 0x20 + 32u * HV_XHCI_INTRS) {
        if (off - RT < 0x20) return 0; /* MFINDEX */
        struct HvXhciIntr *it = &x->intr[(off - RT - 0x20) / 32];
        switch ((off - RT - 0x20) % 32) {
        case 0x00: v = it->iman; break;
        case 0x04: v = it->imod; break;
        case 0x08: v = it->erstsz; break;
        case 0x10: v = size == 8 ? it->erstba : (uint32_t)it->erstba; break;
        case 0x14: v = it->erstba >> 32; break;
        case 0x18: v = size == 8 ? it->erdp : (uint32_t)it->erdp; break;
        case 0x1c: v = it->erdp >> 32; break;
        }
    }
    return v;
}

static void set64(uint64_t *f, uint64_t off_in_reg, uint64_t v, unsigned size) {
    if (size == 8) *f = v;
    else if (off_in_reg) *f = (*f & 0xffffffffull) | v << 32;
    else *f = (*f & ~0xffffffffull) | (uint32_t)v;
}

static void bar_write(HvPciDev *d, int bar, uint64_t off, uint64_t v, unsigned size) {
    HvXhci *x = d->opaque;
    if (bar != 0) return;
    if (xlog() && off < DB) fprintf(stderr, "xhci: write +%llx = %llx (%u)\n", (unsigned long long)off, (unsigned long long)v, size);
    if (off >= OP && off < PORTREGS) {
        uint64_t r = off - OP;
        switch (r) {
        case 0x00:
            if (v & 2) { /* HCRST */
                reset(x);
                port_connect(x);
                x->usbsts |= 1;
                return;
            }
            if ((v & 1) && !(x->usbcmd & 1)) { /* run */
                x->usbcmd = (uint32_t)v;
                x->usbsts &= ~1u;
                for (int p = 0; p < x->nports; p++) if (x->portsc[p] & PORT_CSC) port_event(x, p);
            } else if (!(v & 1)) {
                x->usbcmd = (uint32_t)v;
                x->usbsts |= 1;
            } else
                x->usbcmd = (uint32_t)v;
            update_irq(x);
            break;
        case 0x04:
            x->usbsts &= ~((uint32_t)v & (1u << 2 | 1u << 3 | 1u << 4 | 1u << 10)); /* HSE, EINT, PCD, SRE: write 1 to clear */
            break;
        case 0x14: x->dnctrl = (uint32_t)v; break;
        case 0x18:
        case 0x1c: {
            uint64_t crcr = 0;
            set64(&crcr, r - 0x18, v, size);
            if (r == 0x18 && size == 4) { /* low half: pointer low bits and RCS */
                x->cmd.dequeue = (x->cmd.dequeue & ~0xffffffffull) | ((uint32_t)v & ~0x3fu);
                x->cmd.ccs = (int)(v & 1);
            } else if (r == 0x1c) {
                x->cmd.dequeue = (x->cmd.dequeue & 0xffffffffull) | v << 32;
            } else {
                x->cmd.dequeue = v & ~0x3full;
                x->cmd.ccs = (int)(v & 1);
            }
            break;
        }
        case 0x30:
        case 0x34: set64(&x->dcbaap, r - 0x30, v, size); x->dcbaap &= ~0x3full; break;
        case 0x38: x->config = (uint32_t)v; break;
        }
    } else if (off >= PORTREGS && off < PORTREGS + 16u * (unsigned)x->nports) {
        if ((off - PORTREGS) % 16 == 0) port_write(x, (int)(off - PORTREGS) / 16, (uint32_t)v);
    } else if (off >= RT + 0x20 && off < RT + 0x20 + 32u * HV_XHCI_INTRS) {
        struct HvXhciIntr *it = &x->intr[(off - RT - 0x20) / 32];
        uint64_t r = (off - RT - 0x20) % 32;
        switch (r) {
        case 0x00:
            if (v & 1) it->iman &= ~1u; /* IP: write 1 to clear */
            it->iman = (it->iman & 1) | ((uint32_t)v & 2);
            update_irq(x);
            break;
        case 0x04: it->imod = (uint32_t)v; break;
        case 0x08: it->erstsz = (uint32_t)v & 0xffff; break;
        case 0x10:
        case 0x14:
            set64(&it->erstba, r - 0x10, v, size);
            if (r == 0x14 || size == 8) { /* the high half (or all of it) is written last */
                it->erstba &= ~0x3full;
                it->seg_index = 0;
                it->pcs = 1;
                load_segment(x, it);
            }
            break;
        case 0x18:
        case 0x1c:
            set64(&it->erdp, r - 0x18, v, size);
            if (r == 0x18) __atomic_add_fetch(&x->erdp_writes, 1, __ATOMIC_RELAXED);
            if (r == 0x18 && (v & 8)) it->erdp &= ~8ull; /* EHB: write 1 to clear */
            break;
        }
    } else if (off >= DB && off < DB + 4u * (HV_XHCI_SLOTS + 1)) {
        int slot = (int)(off - DB) / 4;
        if (slot == 0) {
            x->cmd_running = 1;
            run_commands(x);
        } else if (slot == x->dev[HV_XHCI_DEV_KEYBOARD].slot || (x->nports > 1 && slot == x->dev[HV_XHCI_DEV_TABLET].slot)) {
            HvXhciDev *dv = dev_of_slot(x, slot);
            int dci = (int)(v & 0xff);
            if (dci < 1 || dci >= HV_XHCI_EPS) return;
            /* A doorbell starts a stopped endpoint again (a halted one waits for Reset Endpoint). */
            uint32_t state = rd32(x, out_ctx(x, slot) + 32ull * dci) & 7;
            if (state == 2) return;
            if (state != 1) set_ep_state(x, slot, dci, 1);
            dv->ep_running[dci] = 1;
            if (dci == 1) run_ep0(x, dv);
            else if (dci == KBD_DCI_IN && dv->kind == HV_XHCI_DEV_TABLET) { __atomic_add_fetch(&x->tab_in_doorbells, 1, __ATOMIC_RELAXED); run_tab_in(x); }
            else if (dci == KBD_DCI_IN) { __atomic_add_fetch(&x->in_doorbells, 1, __ATOMIC_RELAXED); run_ep_in(x); }
        }
    }
}

/* Put the report `s` (the DESIRED state) at the tail with the next sequence number. Caller holds x->mu and has checked there is room. Returns the sequence number. */
static uint64_t kbd_append(HvXhci *x, const uint8_t *s) {
    uint64_t q = x->kseq_q + 1;
    x->rseq[x->rtail % HV_XHCI_REPORTS] = q;
    memcpy(x->reports[x->rtail++ % HV_XHCI_REPORTS], s, 8);
    __atomic_add_fetch(&x->reports_queued, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&x->kseq_q, q, __ATOMIC_RELEASE);
    return q;
}

/* The newest QUEUED state: the tail of the queue, or the delivered state when nothing waits. Caller holds x->mu. */
static const uint8_t *kbd_queued_state(const HvXhci *x) { return x->rtail != x->rhead ? x->reports[(x->rtail - 1) % HV_XHCI_REPORTS] : x->kdel; }

/* Called (x->mu held) after a delivery freed a slot: when an earlier report was refused (kbd_resync_pending) and DESIRED (x->state) differs from the newest QUEUED state, queue ONE report carrying
   DESIRED. This restores pressed/released state; it deliberately does not replay refused individual keystrokes. */
static void kbd_resync(HvXhci *x) {
    if (!x->kbd_resync_pending) return;
    if (!memcmp(kbd_queued_state(x), x->state, 8)) { x->kbd_resync_pending = 0; return; }
    if (x->rtail - x->rhead >= HV_XHCI_REPORTS) return;
    kbd_append(x, x->state);
    x->kbd_resync_pending = 0; x->kbd_resync_sent++;
}

/* Queue full (the guest has not posted buffers). Every report is a whole key STATE and each state that differs from its predecessor is a key down/up transition that must reach the guest in order, so
   a differing report is never overwritten or merged. Allowed: a report equal to the newest queued one is dropped (nothing lost); else the OLDEST queued report equal to its predecessor (a pure duplicate;
   the predecessor of the head is the last delivered state) is removed to make room. If the queue is all transitions the new report is refused and counted (kbd_refused); x->state (DESIRED) already holds
   it and kbd_resync_pending is set: the first delivery that frees a slot queues one resync report with the then-desired state (kbd_resync). Returns the sequence number carrying `s`, 0 = refused.
   Caller holds x->mu. */
static uint64_t kbd_queue_full(HvXhci *x, const uint8_t *s) {
    if (!memcmp(x->reports[(x->rtail - 1) % HV_XHCI_REPORTS], s, 8)) { x->coalesced++; x->kbd_resync_pending = 0; return x->rseq[(x->rtail - 1) % HV_XHCI_REPORTS]; }
    for (uint32_t i = x->rhead; i != x->rtail; i++) {
        const uint8_t *pred = i == x->rhead ? x->kdel : x->reports[(i - 1) % HV_XHCI_REPORTS];
        if (memcmp(x->reports[i % HV_XHCI_REPORTS], pred, 8)) continue;
        for (uint32_t j = i; j + 1 != x->rtail; j++) { memcpy(x->reports[j % HV_XHCI_REPORTS], x->reports[(j + 1) % HV_XHCI_REPORTS], 8); x->rseq[j % HV_XHCI_REPORTS] = x->rseq[(j + 1) % HV_XHCI_REPORTS]; }
        x->rtail--; x->coalesced++;
        x->kbd_resync_pending = 0;
        return kbd_append(x, s);
    }
    x->kbd_refused++; x->kbd_resync_pending = 1;
    return 0;
}

uint64_t hv_xhci_key_seq_queued(const HvXhci *x) { return x ? __atomic_load_n(&x->kseq_q, __ATOMIC_ACQUIRE) : 0; }
uint64_t hv_xhci_reset_gen(const HvXhci *x) { return x ? __atomic_load_n(&x->reset_gen, __ATOMIC_ACQUIRE) : 0; }
uint64_t hv_xhci_key_seq_delivered(const HvXhci *x) { return x ? __atomic_load_n(&x->kseq_d, __ATOMIC_ACQUIRE) : 0; }

uint64_t hv_xhci_key(HvXhci *x, uint8_t usage, int down) {
    if (!x || !usage) return 0;
    pthread_mutex_lock(&x->mu);
    uint8_t *s = x->state;
    if (usage >= 0xe0 && usage <= 0xe7) { /* modifiers live in byte 0 */
        uint8_t bit = (uint8_t)(1u << (usage - 0xe0));
        s[0] = down ? s[0] | bit : s[0] & ~bit;
    } else {
        int i;
        for (i = 2; i < 8 && s[i] != usage; i++) {}
        if (down && i == 8) { /* not held yet: take a free place */
            for (i = 2; i < 8 && s[i]; i++) {}
            if (i < 8) s[i] = usage;
        } else if (!down && i < 8) { /* let go: close the gap */
            memmove(s + i, s + i + 1, (size_t)(7 - i));
            s[7] = 0;
        }
    }
    __atomic_add_fetch(&x->key_events, 1, __ATOMIC_RELAXED);
    uint64_t seq;
    if (x->rtail - x->rhead < HV_XHCI_REPORTS) { seq = kbd_append(x, s); x->kbd_resync_pending = 0; }   /* this report carries DESIRED: nothing is owed */
    else seq = kbd_queue_full(x, s);
    pthread_mutex_unlock(&x->mu);
    hv_machine_wake(x->m);
    return seq;
}

/* Recovery / abort: nothing pressed any more. The undelivered reports are dropped (the guest never sees a half-finished press); if the guest's last delivered state has keys down one all-zero report releases them. */
void hv_xhci_key_release_all(HvXhci *x) {
    if (!x) return;
    static const uint8_t zero[8];
    pthread_mutex_lock(&x->mu);
    memset(x->state, 0, 8);
    x->rhead = x->rtail;
    x->kbd_resync_pending = 0; x->kbd_cancelled++;
    if (memcmp(x->kdel, zero, 8)) kbd_append(x, zero);
    pthread_mutex_unlock(&x->mu);
    hv_machine_wake(x->m);
}

/* Linux input key codes to HID keyboard usages (the same table macOS's virtio
   keyboard driver uses), modifiers included. */
static const uint8_t linux_to_hid[256] = {
    0x00, 0x29, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2d, 0x2e, 0x2a, 0x2b,
    0x14, 0x1a, 0x08, 0x15, 0x17, 0x1c, 0x18, 0x0c, 0x12, 0x13, 0x2f, 0x30, 0x28, 0xe0, 0x04, 0x16,
    0x07, 0x09, 0x0a, 0x0b, 0x0d, 0x0e, 0x0f, 0x33, 0x34, 0x35, 0xe1, 0x31, 0x1d, 0x1b, 0x06, 0x19,
    0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0xe5, 0x55, 0xe2, 0x2c, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e,
    0x3f, 0x40, 0x41, 0x42, 0x43, 0x53, 0x47, 0x5f, 0x60, 0x61, 0x56, 0x5c, 0x5d, 0x5e, 0x57, 0x59,
    0x5a, 0x5b, 0x62, 0x63, 0x00, 0x00, 0x64, 0x44, 0x45, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x58, 0xe4, 0x54, 0x46, 0xe6, 0x00, 0x4a, 0x52, 0x4b, 0x50, 0x4f, 0x4d, 0x51, 0x4e, 0x49, 0x4c,
    0x00, 0x7f, 0x81, 0x80, 0x66, 0x67, 0x00, 0x48, 0x00, 0x85, 0x00, 0x00, 0x00, 0xe3, 0xe7, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f, 0x70,
    0x71, 0x72, 0x73, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

void hv_xhci_key_linux(HvXhci *x, uint16_t code, int down) {
    if (code < 256) hv_xhci_key(x, linux_to_hid[code], down);
}

size_t hv_xhci_input_status(const HvXhci *x, char *buf, size_t n) {
    if (!x || !buf || !n) return 0;
#define L(f) ((unsigned long long)__atomic_load_n((const uint64_t *)&x->f, __ATOMIC_RELAXED))
    unsigned long long kev = L(kbd_events), ew = L(erdp_writes), e0 = L(erdp_at_first_kbd), dl = L(delivered);
    unsigned pending = (unsigned)(__atomic_load_n(&x->rtail, __ATOMIC_RELAXED) - __atomic_load_n(&x->rhead, __ATOMIC_RELAXED));
    const char *v = kev == 0 ? "no_buffer" : ew > e0 ? "yes" : "no";
    int w = snprintf(buf, n, "xhci-input: configured=%d kbd_slot=%d ep_in_running=%d key_events=%llu reports_queued=%llu coalesced=%llu refused=%llu resync=%llu delivered=%llu pending=%u in_doorbells=%llu "
                     "starved_polls=%llu kbd_events=%llu erdp_writes=%llu erdp_writes_after_first_kbd_event=%llu guest_consumed=%s (yes = the guest xHCI driver read the completion event; never proves an application acted) "
                     "ep0: requests=%llu get_dev_desc=%llu get_cfg_desc=%llu get_str_desc=%llu get_report_desc=%llu set_config=%llu set_idle=%llu set_protocol=%llu set_report=%llu get_report=%llu other=%llu stalled=%llu desc_types_asked=0x%x (HID descriptors are read only if get_report_desc>0) intr: force_intr0=%d remapped=%llu dropped_unset_ring=%llu",
                     x->dev[0].configured, x->dev[0].slot, x->dev[0].slot ? x->dev[0].ep_running[KBD_DCI_IN] : 0, L(key_events), L(reports_queued), L(coalesced), L(kbd_refused), L(kbd_resync_sent), dl, pending, L(in_doorbells),
                     L(starved_polls), kev, ew, kev ? (ew > e0 ? ew - e0 : 0ull) : 0ull, v,
                     L(dev[0].ctl.total), L(dev[0].ctl.get_dev_desc), L(dev[0].ctl.get_cfg_desc), L(dev[0].ctl.get_str_desc), L(dev[0].ctl.get_report_desc), L(dev[0].ctl.set_config), L(dev[0].ctl.set_idle), L(dev[0].ctl.set_protocol), L(dev[0].ctl.set_report), L(dev[0].ctl.get_report), L(dev[0].ctl.other), L(dev[0].ctl.stalled),
                     (unsigned)__atomic_load_n(&x->dev[0].ctl.desc_types_seen, __ATOMIC_RELAXED),
                     x->force_intr0, L(intr_remapped), L(intr_dropped));
#undef L
    return w < 0 ? 0 : (size_t)w < n ? (size_t)w : n - 1;
}

void hv_xhci_poll(HvXhci *x) {
    if (!x) return;
    if (x->rhead != x->rtail) run_ep_in(x);
    if (x->nports > 1 && x->thead != x->ttail) run_tab_in(x);
}

/* ---- the tablet's host side ---- */

int hv_xhci_tablet_present(const HvXhci *x) { return x && x->nports > 1; }
int hv_xhci_tablet_ready(const HvXhci *x) { return x && x->nports > 1 && x->dev[1].slot != 0 && x->dev[1].configured != 0 && x->dev[1].ep_running[TAB_DCI_IN] != 0; }   /* addressed, configured AND its interrupt IN endpoint is running: reports can really be taken */

/* Queue one report from the current state; `dz` is the wheel delta of THIS report only. Caller holds x->mu. WHEEL RULES (step 3): one call's delta is clamped to +-127 (documented API limit; the cut-off part
   is counted in tab_wheel_clamped); notches carried from a refused report (twheel_carry) ride on this report as far as +-127 allows and the rest stays carried; a merge into a queued report happens only when
   the SUM fits in +-127 (otherwise nothing is merged and the new report is appended / replaces an older move), so no delta is lost or counted twice. Normal path: append. When the queue is full (the guest
   consumes nothing) a report whose buttons differ from its predecessor is a button DOWN/UP transition and is never overwritten or merged (the position it carries and the order are kept). Allowed: (1) the
   new report has the same buttons as the newest queued report and that one is itself move-only (same buttons as its predecessor, so a merge never crosses a button-state difference): replace it with the
   new one, wheel deltas add up (only if the sum fits); (2) otherwise drop the OLDEST queued move-only report without wheel (predecessor of the head = buttons of the last delivered report) and append; (3) the
   queue is all transitions: refuse the new report and count it (tab_refused); its wheel delta goes to twheel_carry and tab_resync_pending is set (see tab_resync). */
static void tab_queue(HvXhci *x, int dz) {
    uint8_t rp[8] = {x->tbuttons, (uint8_t)x->tx, (uint8_t)(x->tx >> 8), (uint8_t)x->ty, (uint8_t)(x->ty >> 8), 0, 0, 0};
    if (dz > 127) { x->tab_wheel_clamped += (uint64_t)(dz - 127); dz = 127; } else if (dz < -127) { x->tab_wheel_clamped += (uint64_t)(-127 - dz); dz = -127; }
    if (x->twheel_carry) {   /* earlier refused notches ride along, the part that does not fit stays carried */
        int tot = dz + x->twheel_carry; dz = tot > 127 ? 127 : tot < -127 ? -127 : tot; x->twheel_carry = tot - dz;
    }
    rp[5] = (uint8_t)(int8_t)dz;
    if (x->ttail - x->thead < HV_XHCI_REPORTS) { memcpy(x->treports[x->ttail++ % HV_XHCI_REPORTS], rp, 8); __atomic_add_fetch(&x->tab_reports_queued, 1, __ATOMIC_RELAXED); x->tab_resync_pending = 0; return; }
    uint32_t L = x->ttail - 1;
    uint8_t *last = x->treports[L % HV_XHCI_REPORTS];
    uint8_t lpred = L == x->thead ? x->tdel_btn : x->treports[(L - 1) % HV_XHCI_REPORTS][0];
    int sum = (int8_t)last[5] + dz;
    if (last[0] == lpred && rp[0] == last[0] && sum >= -127 && sum <= 127) {
        memcpy(last, rp, 8); last[5] = (uint8_t)(int8_t)sum;
        x->tab_coalesced++; x->tab_resync_pending = 0;
        return;
    }
    for (uint32_t i = x->thead; i != x->ttail; i++) {
        const uint8_t *e = x->treports[i % HV_XHCI_REPORTS];
        uint8_t pb = i == x->thead ? x->tdel_btn : x->treports[(i - 1) % HV_XHCI_REPORTS][0];
        if (e[0] != pb || e[5]) continue;
        for (uint32_t j = i; j + 1 != x->ttail; j++) memcpy(x->treports[j % HV_XHCI_REPORTS], x->treports[(j + 1) % HV_XHCI_REPORTS], 8);
        x->ttail--; x->tab_coalesced++;
        memcpy(x->treports[x->ttail++ % HV_XHCI_REPORTS], rp, 8); __atomic_add_fetch(&x->tab_reports_queued, 1, __ATOMIC_RELAXED);
        x->tab_resync_pending = 0;
        return;
    }
    x->tab_refused++; x->tab_resync_pending = 1;   /* DESIRED (tbuttons, tx, ty) already holds the request; tab_resync sends it once a delivery frees a slot */
    x->twheel_carry += dz;                         /* the wheel notches of the refused report are kept, not dropped */
}

/* The newest QUEUED tablet state (buttons, x, y): the tail of the queue, or the delivered state when nothing waits. Caller holds x->mu. */
static void tab_queued_state(const HvXhci *x, uint8_t *btn, uint16_t *px, uint16_t *py) {
    if (x->ttail != x->thead) { const uint8_t *t = x->treports[(x->ttail - 1) % HV_XHCI_REPORTS]; *btn = t[0]; *px = (uint16_t)(t[1] | t[2] << 8); *py = (uint16_t)(t[3] | t[4] << 8); }
    else { *btn = x->tdel_btn; *px = x->tdel_x; *py = x->tdel_y; }
}

/* Called (x->mu held) after a tablet delivery freed a slot. When a report was refused (tab_resync_pending) and DESIRED differs from the newest QUEUED state, or refused wheel notches are carried, queue ONE
   report carrying DESIRED (buttons + position) and up to +-127 carried notches. Restores pressed/released buttons, the pointer position and the wheel; refused individual clicks are not replayed. */
static void tab_resync(HvXhci *x) {
    if (!x->tab_resync_pending && !x->twheel_carry) return;
    uint8_t qb; uint16_t qx, qy; tab_queued_state(x, &qb, &qx, &qy);
    if (!x->twheel_carry && qb == x->tbuttons && qx == x->tx && qy == x->ty) { x->tab_resync_pending = 0; return; }
    if (x->ttail - x->thead >= HV_XHCI_REPORTS) return;
    int dz = x->twheel_carry > 127 ? 127 : x->twheel_carry < -127 ? -127 : x->twheel_carry; x->twheel_carry -= dz;
    uint8_t rp[8] = {x->tbuttons, (uint8_t)x->tx, (uint8_t)(x->tx >> 8), (uint8_t)x->ty, (uint8_t)(x->ty >> 8), (uint8_t)(int8_t)dz, 0, 0};
    memcpy(x->treports[x->ttail++ % HV_XHCI_REPORTS], rp, 8); __atomic_add_fetch(&x->tab_reports_queued, 1, __ATOMIC_RELAXED);
    x->tab_resync_pending = 0; x->tab_resync_sent++;
}

unsigned hv_xhci_tablet_pending(const HvXhci *x) { return x ? (unsigned)(__atomic_load_n(&x->ttail, __ATOMIC_ACQUIRE) - __atomic_load_n(&x->thead, __ATOMIC_ACQUIRE)) : 0; }

static void tab_flush(HvXhci *x) { hv_machine_wake(x->m); }

void hv_xhci_tablet_abs(HvXhci *x, int ax, int ay) {
    if (!hv_xhci_tablet_present(x)) return;
    pthread_mutex_lock(&x->mu);
    x->tx = (uint16_t)(ax < 0 ? 0 : ax > HV_XHCI_TABLET_MAX ? HV_XHCI_TABLET_MAX : ax);
    x->ty = (uint16_t)(ay < 0 ? 0 : ay > HV_XHCI_TABLET_MAX ? HV_XHCI_TABLET_MAX : ay);
    __atomic_add_fetch(&x->tab_events, 1, __ATOMIC_RELAXED);
    tab_queue(x, 0);
    pthread_mutex_unlock(&x->mu);
    tab_flush(x);
}

/* d pixels of a display `span` pixels wide (span = size - 1) in tablet units, rounded half away from zero (so +n and -n are symmetric) */
static long scale_round(long d, long span) {
    long n = d * HV_XHCI_TABLET_MAX;
    return (n >= 0 ? n + span / 2 : n - span / 2) / span;
}

void hv_xhci_tablet_move_rel(HvXhci *x, int dx, int dy, int dw, int dh) {
    if (!hv_xhci_tablet_present(x) || dw < 2 || dh < 2) return;
    pthread_mutex_lock(&x->mu);
    /* one pixel = 0x7fff / (size - 1) units, so pixel 0 is 0 and the last pixel is 0x7fff; the position is rounded, never accumulated as pixels (a size change keeps the fraction) */
    long nx = (long)x->tx + scale_round(dx, dw - 1), ny = (long)x->ty + scale_round(dy, dh - 1);
    x->tx = (uint16_t)(nx < 0 ? 0 : nx > HV_XHCI_TABLET_MAX ? HV_XHCI_TABLET_MAX : nx);
    x->ty = (uint16_t)(ny < 0 ? 0 : ny > HV_XHCI_TABLET_MAX ? HV_XHCI_TABLET_MAX : ny);
    __atomic_add_fetch(&x->tab_events, 1, __ATOMIC_RELAXED);
    tab_queue(x, 0);
    pthread_mutex_unlock(&x->mu);
    tab_flush(x);
}

void hv_xhci_tablet_button(HvXhci *x, int button, int down) {
    if (!hv_xhci_tablet_present(x) || button < 0 || button > 2) return;
    uint8_t bit = (uint8_t)(1u << button);
    pthread_mutex_lock(&x->mu);
    x->tbuttons = down ? (uint8_t)(x->tbuttons | bit) : (uint8_t)(x->tbuttons & ~bit);
    __atomic_add_fetch(&x->tab_events, 1, __ATOMIC_RELAXED);
    tab_queue(x, 0);
    pthread_mutex_unlock(&x->mu);
    tab_flush(x);
}

void hv_xhci_tablet_wheel(HvXhci *x, int dz) {
    if (!hv_xhci_tablet_present(x) || !dz) return;
    pthread_mutex_lock(&x->mu);
    __atomic_add_fetch(&x->tab_events, 1, __ATOMIC_RELAXED);
    /* HID Wheel: positive = away from the user, the same sign as Linux REL_WHEEL / hv_vm_mouse_wheel (QEMU's usb-tablet flips its own internal sign before it writes the report; the report itself is not flipped here) */
    tab_queue(x, dz);
    pthread_mutex_unlock(&x->mu);
    tab_flush(x);
}

size_t hv_xhci_tablet_status(const HvXhci *x, char *buf, size_t n) {
    if (!buf || !n) return 0;
    buf[0] = 0;
    if (!hv_xhci_tablet_present(x)) return 0;
#define L(f) ((unsigned long long)__atomic_load_n((const uint64_t *)&x->f, __ATOMIC_RELAXED))
    unsigned long long kev = L(tab_xfer_events), ew = L(erdp_writes), e0 = L(tab_erdp_at_first);
    unsigned pending = (unsigned)(__atomic_load_n(&x->ttail, __ATOMIC_RELAXED) - __atomic_load_n(&x->thead, __ATOMIC_RELAXED));
    const char *v = kev == 0 ? "no_buffer" : ew > e0 ? "yes" : "no";
    const HvXhciDev *d = &x->dev[HV_XHCI_DEV_TABLET];
    int w = snprintf(buf, n, "xhci-tablet: configured=%d slot=%d ep_in_running=%d protocol=%d idle=%d pos=%u,%u buttons=%u events=%llu reports_queued=%llu coalesced=%llu refused=%llu resync=%llu delivered=%llu pending=%u in_doorbells=%llu "
                     "starved_polls=%llu xfer_events=%llu erdp_writes_after_first_tablet_event=%llu guest_consumed=%s (yes = the guest xHCI driver read the completion event; never proves a pointer moved on screen) "
                     "ep0: requests=%llu get_dev_desc=%llu get_cfg_desc=%llu get_str_desc=%llu get_report_desc=%llu set_config=%llu set_idle=%llu set_protocol=%llu get_report=%llu other=%llu stalled=%llu",
                     d->configured, d->slot, d->slot ? d->ep_running[TAB_DCI_IN] : 0, d->protocol, d->idle, (unsigned)x->tx, (unsigned)x->ty, (unsigned)x->tbuttons, L(tab_events), L(tab_reports_queued), L(tab_coalesced), L(tab_refused), L(tab_resync_sent), L(tab_delivered), pending, L(tab_in_doorbells),
                     L(tab_starved_polls), kev, kev ? (ew > e0 ? ew - e0 : 0ull) : 0ull, v,
                     (unsigned long long)d->ctl.total, (unsigned long long)d->ctl.get_dev_desc, (unsigned long long)d->ctl.get_cfg_desc, (unsigned long long)d->ctl.get_str_desc, (unsigned long long)d->ctl.get_report_desc,
                     (unsigned long long)d->ctl.set_config, (unsigned long long)d->ctl.set_idle, (unsigned long long)d->ctl.set_protocol, (unsigned long long)d->ctl.get_report, (unsigned long long)d->ctl.other, (unsigned long long)d->ctl.stalled);
#undef L
    return w < 0 ? 0 : (size_t)w < n ? (size_t)w : n - 1;
}

void hv_xhci_configure(HvXhci *x, int force_intr0, int tablet) {
    x->force_intr0 = force_intr0 != 0;
    x->nports = tablet ? 2 : 1;
    x->dev[HV_XHCI_DEV_KEYBOARD].kind = HV_XHCI_DEV_KEYBOARD;
    x->dev[HV_XHCI_DEV_TABLET].kind = HV_XHCI_DEV_TABLET;
    reset(x);   /* ports and device state follow the new port count */
}

HvXhci *hv_xhci_create(HvMachine *m, HvPcie *bus) {
    HvXhci *x = calloc(1, sizeof *x);
    x->m = m;
    x->nports = 1;
    x->dev[HV_XHCI_DEV_KEYBOARD].kind = HV_XHCI_DEV_KEYBOARD;
    x->dev[HV_XHCI_DEV_TABLET].kind = HV_XHCI_DEV_TABLET;
    pthread_mutex_init(&x->mu, NULL);
    /* QEMU's xHCI IDs. Class 0x0c0330 with revision 0: macOS's IOPCIClassMatch compares all 32 bits. */
    hv_pci_init(&x->pci, 0x1b36, 0x000d, 0x0c033000, 0x1af4, 0x1100);
    x->pci.opaque = x;
    x->pci.bar_read = bar_read;
    x->pci.bar_write = bar_write;
    hv_pci_add_bar(&x->pci, 0, BAR_SIZE, 1);
    x->pci.config[0x60] = 0x30; /* SBRN: USB 3.0 controller */
    x->pci.config[0x61] = 0x20; /* FLADJ default */
    if (hv_pcie_attach(bus, &x->pci) < 0) {
        free(x);
        return NULL;
    }
    hv_xhci_configure(x, g_default_force_intr0, g_default_tablet);   /* this VM run's options; counters start at 0 (calloc) */
    return x;
}
