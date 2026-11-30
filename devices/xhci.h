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
#define HV_XHCI_SLOTS 8
#define HV_XHCI_PORTS 1
#define HV_XHCI_INTRS 4
void hv_xhci_set_force_intr0(int on);   /* QEMU vmapple conditional-intr-mapping equivalent; default OFF, process-wide */
void hv_xhci_intr_stats(uint64_t *remapped, uint64_t *dropped);
#define HV_XHCI_EPS 32 /* device context index 1..31 */
#define HV_XHCI_REPORTS 256

typedef struct HvXhciRing {
    uint64_t dequeue; /* guest PA of the next TRB */
    int ccs;          /* consumer cycle state */
} HvXhciRing;

typedef struct HvXhci {
    HvPciDev pci;
    HvMachine *m;
    /* operational */
    uint32_t usbcmd, usbsts, dnctrl, config;
    uint64_t dcbaap;
    HvXhciRing cmd;
    int cmd_running;
    uint32_t portsc[HV_XHCI_PORTS];
    /* interrupters and their event rings (macOS's driver wants at least three) */
    struct HvXhciIntr {
        uint32_t iman, imod, erstsz;
        uint64_t erstba, erdp;
        uint64_t seg_base;  /* current event ring segment */
        uint32_t seg_size, seg_index, index;
        int pcs;
    } intr[HV_XHCI_INTRS];
    /* device slots: only the keyboard ever gets one */
    int slot_used[HV_XHCI_SLOTS + 1];
    int kbd_slot;          /* slot the keyboard was addressed in, or 0 */
    HvXhciRing ep[HV_XHCI_EPS];
    int ep_running[HV_XHCI_EPS];
    int configured;
    /* keyboard reports waiting for an IN transfer (8 bytes each) */
    pthread_mutex_t mu;
    uint8_t reports[HV_XHCI_REPORTS][8];
    uint32_t rhead, rtail;
    uint8_t state[8];      /* modifiers, reserved, six keys: the current report */
    uint64_t delivered;
    uint64_t coalesced;   /* reports that did not fit the full queue and were folded into the newest queued one (the final key state is never dropped) */
    /* guest-consumption evidence (research: input path); all counters only grow, read them with __atomic loads from any thread */
    uint64_t key_events;       /* hv_xhci_key calls that changed or re-sent state (usage != 0): what the host UI / injector asked for */
    uint64_t reports_queued;   /* reports put in the queue (key_events - coalesced) */
    uint64_t in_doorbells;     /* guest rang the keyboard interrupt-IN endpoint doorbell: its driver has an IN transfer posted */
    uint64_t starved_polls;    /* run_ep_in calls that ended with reports still waiting because the guest had no TRB posted (the "guest never posts buffers" signature) */
    uint64_t kbd_events;       /* transfer events written for the IN endpoint (one per delivered report) */
    uint64_t erdp_writes;      /* guest writes to an event-ring dequeue pointer (low half): its xHCI driver processed events */
    uint64_t erdp_at_first_kbd;/* erdp_writes at the moment of the first keyboard transfer event; guest_consumed = erdp_writes > this, once kbd_events > 0 */
    /* What the guest's USB stack asked of the device on endpoint 0 (observability only; counts, answers unchanged). */
    uint64_t ctl_total, ctl_get_dev_desc, ctl_get_cfg_desc, ctl_get_str_desc, ctl_get_report_desc, ctl_set_config, ctl_set_idle, ctl_set_protocol, ctl_set_report, ctl_get_report, ctl_other, ctl_stalled;
    uint32_t ctl_desc_types_seen; /* bit t = GET_DESCRIPTOR of type t was asked (1 dev, 2 cfg, 3 str, 6 dev-qualifier; types >= 32 such as HID 0x22 are counted only in ctl_get_report_desc) */
} HvXhci;

HvXhci *hv_xhci_create(HvMachine *m, HvPcie *bus);
/* Any thread: a key went down or up (HID usage page 7 usage, e.g. 4 = A; 0xe0-0xe7 are modifiers). */
void hv_xhci_key(HvXhci *x, uint8_t usage, int down);
/* The same, by Linux input key code (what the host UI produces). */
void hv_xhci_key_linux(HvXhci *x, uint16_t code, int down);
/* CPU thread: hand waiting reports to the guest. */
void hv_xhci_poll(HvXhci *x);
/* Any thread: one log line (no newline) with the keyboard path counters and the verdict of what they prove:
   "guest_consumed=yes" means the guest's xHCI driver advanced an event-ring dequeue pointer AFTER the first keyboard report completion (it read the completion event);
   "no" with delivered>0 means the report is in a guest buffer but no later event-ring read was seen yet; "no_buffer" means nothing was delivered. It never says an application acted on a key. */
size_t hv_xhci_input_status(const HvXhci *x, char *buf, size_t n);

#endif
