#ifndef HENGEVM_XHCI_H
#define HENGEVM_XHCI_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "pcie.h"

/* An xHCI USB host controller (xHCI 1.0, one interrupter, 32-byte contexts,
   INTx) with a USB HID boot keyboard on port 1: what Virtualization.framework
   gives a macOS guest as its "Virtual USB Keyboard", and so the keyboard path
   macOS takes. Key changes come from the host UI on any thread
   (hv_xhci_key); the CPU thread delivers them (hv_xhci_poll). */
struct HvXhci;
#define HV_XHCI_SLOTS 8
#define HV_XHCI_PORTS 2   /* register space for two root ports; port 1 = keyboard, port 2 = USB tablet. Only the ports a controller was configured for (HvXhci.nports: 1, or 2 with the tablet) are reported to the guest. */
#define HV_XHCI_INTRS 4
/* Controller options. They are PROCESS-WIDE DEFAULTS that hv_xhci_create copies into the new controller, so every VM run (every create) starts from the defaults the runner set
   for it and all counters start at 0; nothing mutable is shared between two controllers. Default OFF for both (the Apple platforms never call these).
   - force_intr0: QEMU vmapple's "conditional-intr-mapping" in pin (INTx) mode: every event goes to interrupter 0, whatever interrupter the TRB names and whether or not the guest set that ring up
     (hw/usb/hcd-xhci.c xhci_event(): `if (numintrs == 1 || (intr_mapping_supported && !intr_mapping_supported(xhci))) v = 0;`, with intr_mapping_supported = msix_enabled || msi_enabled). This
     controller has only the INTx pin and no MSI, so "pin mode" is always the case here and ON is exactly QEMU's behaviour. MaxIntrs stays advertised as 4 (QEMU vmapple keeps advertising its 16).
   - tablet: a second root port with a USB HID tablet (absolute pointer, QEMU usb-tablet shape). Must be decided before the guest first reads the controller (HCSPARAMS1 MaxPorts). */
void hv_xhci_set_force_intr0(int on);
void hv_xhci_set_tablet(int on);
/* Per-controller override of the same options (tests; effective only before the guest has started the controller). */
void hv_xhci_configure(struct HvXhci *x, int force_intr0, int tablet);
/* Read this controller's own counters (no globals). */
void hv_xhci_intr_stats(const struct HvXhci *x, uint64_t *remapped, uint64_t *dropped);
#define HV_XHCI_EPS 32 /* device context index 1..31 */
#define HV_XHCI_REPORTS 256

typedef struct HvXhciRing {
    uint64_t dequeue; /* guest PA of the next TRB */
    int ccs;          /* consumer cycle state */
} HvXhciRing;

/* What the guest asked of one device on endpoint 0 (observability only; counts, answers unchanged). */
typedef struct HvXhciCtl {
    uint64_t total, get_dev_desc, get_cfg_desc, get_str_desc, get_report_desc, set_config, set_idle, set_protocol, set_report, get_report, other, stalled;
    uint32_t desc_types_seen; /* bit t = GET_DESCRIPTOR of type t was asked (1 dev, 2 cfg, 3 str, 6 dev-qualifier; types >= 32 such as HID 0x22 are counted only in get_report_desc) */
} HvXhciCtl;

enum { HV_XHCI_DEV_KEYBOARD = 0, HV_XHCI_DEV_TABLET = 1 };

/* One USB device behind a root port (dev[0] = keyboard on port 1, dev[1] = tablet on port 2). */
typedef struct HvXhciDev {
    int kind;              /* HV_XHCI_DEV_* */
    int slot;              /* slot the device was addressed in, or 0 */
    HvXhciRing ep[HV_XHCI_EPS];
    int ep_running[HV_XHCI_EPS];
    int configured;
    int protocol;          /* HID protocol the guest selected with SET_PROTOCOL (0 boot, 1 report); only the tablet reports it back, the keyboard answers 1 as before */
    int idle;              /* SET_IDLE duration (tablet only, stored and returned by GET_IDLE) */
    HvXhciCtl ctl;
} HvXhciDev;

typedef struct HvXhci {
    HvPciDev pci;
    HvMachine *m;
    /* operational */
    uint32_t usbcmd, usbsts, dnctrl, config;
    uint64_t dcbaap;
    HvXhciRing cmd;
    int cmd_running;
    int nports;            /* root ports the guest sees: 1 (keyboard) or 2 (keyboard + tablet) */
    int force_intr0;       /* see hv_xhci_set_force_intr0; copied from the process default at create, per controller */
    uint64_t intr_remapped, intr_dropped;   /* events moved to interrupter 0 by force_intr0 / events for an interrupter the guest never set up (dropped) */
    uint32_t portsc[HV_XHCI_PORTS];
    /* interrupters and their event rings (macOS's driver wants at least three) */
    struct HvXhciIntr {
        uint32_t iman, imod, erstsz;
        uint64_t erstba, erdp;
        uint64_t seg_base;  /* current event ring segment */
        uint32_t seg_size, seg_index, index;
        int pcs;
    } intr[HV_XHCI_INTRS];
    /* device slots: the keyboard and, when enabled, the tablet */
    int slot_used[HV_XHCI_SLOTS + 1];
    HvXhciDev dev[HV_XHCI_PORTS];
    HvXhciDev scratch;     /* commands naming a slot no device was addressed in land here (a guest bug), never on a real device */
    /* keyboard reports waiting for an IN transfer (8 bytes each) */
    pthread_mutex_t mu;
    uint8_t reports[HV_XHCI_REPORTS][8];
    uint32_t rhead, rtail;
    uint8_t state[8];      /* modifiers, reserved, six keys: the current report */
    uint64_t delivered;
    uint64_t coalesced;   /* queue full: reports dropped because they equalled their neighbour (no transition lost) */
    uint64_t kbd_refused; /* queue full of key transitions: new report refused (x->state keeps it; the next report carries it) */
    uint8_t kdel[8];      /* last delivered keyboard report (predecessor of the queue head) */
    /* KEYBOARD STATE MODEL (step 1). Three states of the same 8-byte report: DESIRED = x->state (what the host UI / injector asked for, always the newest request), QUEUED = the newest report in the queue
       (or kdel when the queue is empty), DELIVERED = kdel (copied into a guest buffer, transfer event posted). A refused report leaves DESIRED != QUEUED and sets kbd_resync_pending; when delivery makes room,
       ONE resync report carrying DESIRED is queued (kbd_resync_sent). That restores the PRESSED/RELEASED state (a refused UP no longer leaves a key down); it does NOT replay each refused individual
       keystroke or click (a refused DOWN+UP pair that cancelled out is simply never seen by the guest). */
    int kbd_resync_pending;
    uint64_t kbd_resync_sent;
    /* per-report sequence (step 4): every report put in the queue gets the next number (kseq_q, 1-based, rseq[] parallel to reports[]); kseq_d = number of the newest report DELIVERED (all older ones are delivered or
       were dropped as duplicates, the order is kept). Read both with __atomic loads from any thread (hv_xhci_key_seq_*). Unlike guest_consumed these name ONE report. */
    uint64_t kseq_q, kseq_d, rseq[HV_XHCI_REPORTS], kbd_cancelled;
    uint64_t reset_gen;        /* controller reset GENERATION: +1 (atomic, release) at the end of every reset() (HCRST, hv_xhci_configure); never cleared. Read with hv_xhci_reset_gen */
    /* guest-consumption evidence (research: input path); all counters only grow, read them with __atomic loads from any thread */
    uint64_t key_events;       /* hv_xhci_key calls that changed or re-sent state (usage != 0): what the host UI / injector asked for */
    uint64_t reports_queued;   /* reports put in the queue (key_events - coalesced) */
    uint64_t in_doorbells;     /* guest rang the keyboard interrupt-IN endpoint doorbell: its driver has an IN transfer posted */
    uint64_t starved_polls;    /* run_ep_in calls that ended with reports still waiting because the guest had no TRB posted (the "guest never posts buffers" signature) */
    uint64_t kbd_events;       /* transfer events written for the IN endpoint (one per delivered report) */
    uint64_t erdp_writes;      /* guest writes to an event-ring dequeue pointer (low half): its xHCI driver processed events */
    uint64_t erdp_at_first_kbd;/* erdp_writes at the moment of the first keyboard transfer event; guest_consumed = erdp_writes > this, once kbd_events > 0 */
    /* The USB tablet (only when nports == 2): 6-byte reports [buttons, X lo, X hi, Y lo, Y hi, wheel], X and Y 0..0x7fff absolute, wheel signed relative (QEMU usb-tablet). */
    uint8_t treports[HV_XHCI_REPORTS][8];
    uint32_t thead, ttail;
    uint8_t tdel_btn;      /* buttons of the last delivered tablet report (predecessor of the queue head) */
    uint16_t tdel_x, tdel_y;   /* position of the last delivered tablet report. TABLET STATE MODEL: DESIRED = tbuttons + tx,ty, QUEUED = newest queued report (or the delivered one), DELIVERED = tdel_*; see the keyboard note above: ONE resync report (tab_resync_sent) restores buttons + position (and any carried wheel), it does not replay refused clicks. */
    int tab_resync_pending;
    int twheel_carry;      /* wheel notches of a REFUSED report, not lost: they ride on the next report (resync or normal), at most 127 per report */
    uint64_t tab_resync_sent, tab_wheel_clamped;   /* tab_wheel_clamped: notches cut off by the +-127 limit of ONE hv_xhci_tablet_wheel call (documented clamp, counted) */
    uint64_t tab_refused;  /* queue full of button transitions: new report refused and counted */
    uint8_t tbuttons;      /* bit0 left, bit1 right, bit2 middle */
    uint16_t tx, ty;       /* current absolute position, 0..0x7fff */
    uint64_t tab_events, tab_reports_queued, tab_coalesced, tab_delivered, tab_in_doorbells, tab_starved_polls, tab_xfer_events, tab_erdp_at_first;
} HvXhci;

HvXhci *hv_xhci_create(HvMachine *m, HvPcie *bus);
/* Any thread: a key went down or up (HID usage page 7 usage, e.g. 4 = A; 0xe0-0xe7 are modifiers). Returns the sequence number of the queued report that carries this state (see kseq_q), or 0 when
   nothing carries it yet (ignored / refused: the state is kept and one resync report follows when the queue has room). Callers that ignore the value are unchanged. */
uint64_t hv_xhci_key(HvXhci *x, uint8_t usage, int down);
/* Any thread: newest report number queued / newest report number delivered to the guest (copied into a buffer, event posted). delivered >= n means report n reached the guest (or was a dropped duplicate). */
uint64_t hv_xhci_key_seq_queued(const HvXhci *x);
uint64_t hv_xhci_key_seq_delivered(const HvXhci *x);
/* Any thread: the controller reset generation (starts at the number of resets so far; +1 per reset, AFTER the key/button state was cleared, so a reader that sees a new value sees the cleared state). A holder of host-side key/button state (the input injector) polls it and forgets what a reset discarded. */
uint64_t hv_xhci_reset_gen(const HvXhci *x);
/* Any thread (recovery / abort): the host-side keyboard goes to "nothing pressed": desired state cleared, UNDELIVERED reports dropped (the guest never sees them), and one all-zero report queued if the guest's last delivered state had keys down. Counted in kbd_cancelled. */
void hv_xhci_key_release_all(HvXhci *x);
/* The same, by Linux input key code (what the host UI produces). */
void hv_xhci_key_linux(HvXhci *x, uint16_t code, int down);
/* CPU thread: hand waiting reports to the guest. */
void hv_xhci_poll(HvXhci *x);
/* Tablet (no-ops unless the controller was configured with the tablet). Any thread. Positions are 0..HV_XHCI_TABLET_MAX. */
#define HV_XHCI_TABLET_MAX 0x7fff
/* Pixel p of a display `size` pixels wide (p clamped to 0..size-1) -> tablet units 0..HV_XHCI_TABLET_MAX, ROUNDED to nearest (half up): 0 -> 0 and size-1 -> 0x7fff exactly, never out of range. The guest decodes pixel = v*(size-1)/0x7fff;
   rounding halves the worst-case error of the old truncation (see tests/test_input_inject.c). size < 2 -> 0. Pure: no VM needed. */
static inline int hv_xhci_tablet_scale(int p, int size) {
    if (size < 2) return 0;
    long long span = size - 1; if (p < 0) p = 0; else if (p > size - 1) p = size - 1;
    return (int)(((long long)p * HV_XHCI_TABLET_MAX + span / 2) / span);
}
#define HV_XHCI_TAB_LEFT 1
#define HV_XHCI_TAB_RIGHT 2
#define HV_XHCI_TAB_MIDDLE 4
int hv_xhci_tablet_present(const HvXhci *x);
/* 1 when the tablet exists AND the guest has addressed and configured it AND started its interrupt IN endpoint (it can really receive reports). A present tablet the guest never enumerated is not "ready": the caller keeps using the relative mouse. */
int hv_xhci_tablet_ready(const HvXhci *x);
/* Tablet reports still queued on the host (not yet copied into a guest buffer); 0 = every report so far was handed to the guest (transfer event posted). Any thread. */
unsigned hv_xhci_tablet_pending(const HvXhci *x);
void hv_xhci_tablet_abs(HvXhci *x, int ax, int ay);                    /* move to an absolute position, clamped to 0..0x7fff */
void hv_xhci_tablet_move_rel(HvXhci *x, int dx, int dy, int dw, int dh);   /* move by dx,dy PIXELS of a dw x dh display from the current position (what the touch closed loop sends; see host/touch_input.h) */
void hv_xhci_tablet_button(HvXhci *x, int button, int down);           /* button: 0 left, 1 right, 2 middle (the hv_vm_mouse_button numbering) */
void hv_xhci_tablet_wheel(HvXhci *x, int dz);                          /* wheel notches, positive = away from the user (Linux REL_WHEEL), clamped to +-127 per report */
/* Any thread: one log line for the tablet ("xhci-tablet: ..."), or an empty string when there is none. */
size_t hv_xhci_tablet_status(const HvXhci *x, char *buf, size_t n);

/* Any thread: one log line (no newline) with the keyboard path counters and the verdict of what they prove:
   "guest_consumed=yes" means the guest's xHCI driver advanced an event-ring dequeue pointer AFTER the first keyboard report completion (it read the completion event);
   "no" with delivered>0 means the report is in a guest buffer but no later event-ring read was seen yet; "no_buffer" means nothing was delivered. It never says an application acted on a key. */
size_t hv_xhci_input_status(const HvXhci *x, char *buf, size_t n);

#endif
