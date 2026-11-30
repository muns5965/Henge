#ifndef HENGEVM_VIRTIO_INPUT_H
#define HENGEVM_VIRTIO_INPUT_H

#include <pthread.h>
#include <stddef.h>

#include "virtio.h"

/* virtio-input (device type 18), Linux input event codes, as macOS's
   AppleVirtIOInput drivers expect: it calls a device with relative X/Y a
   mouse, one with absolute X/Y a trackpad, and one with keys but no left
   button a keyboard. Events come from the host UI on any thread
   (hv_virtio_input_send) and reach the guest from the CPU thread
   (hv_virtio_input_poll, from the board's tick). */
enum { HV_VINPUT_KEYBOARD, HV_VINPUT_MOUSE };

#define HV_EV_SYN 0
#define HV_EV_KEY 1
#define HV_EV_REL 2
#define HV_REL_X 0
#define HV_REL_Y 1
#define HV_REL_HWHEEL 6
#define HV_REL_WHEEL 8
#define HV_BTN_LEFT 0x110
#define HV_BTN_RIGHT 0x111
#define HV_BTN_MIDDLE 0x112

#define HV_VINPUT_RING 4096
/* Largest summed REL_X / REL_Y delta (per axis) that coalescing may build; beyond it two motion groups stay separate. */
#define HV_VINPUT_COALESCE_MAX 200

typedef struct { uint16_t type, code; int32_t value; } HvVinputEvent;

typedef struct HvVirtioInput {
    HvVirtio vio;
    int kind;
    pthread_mutex_t mu;
    struct { uint16_t type, code; uint32_t value; } ring[HV_VINPUT_RING];
    uint32_t head, tail; /* under mu */
    uint64_t delivered, dropped, short_writes;
    /* Guest-side consumption evidence (counts only). event_buf_empty = times the guest had no event buffer posted when we had an event;
       delivered_at_first_empty = events delivered up to that point = the buffers the guest had initially posted. Every delivery BEYOND that
       needs a buffer the guest re-posted after it read our used-ring entry, so recycled = delivered - delivered_at_first_empty > 0 means the guest's
       virtio-input driver consumed events (kernel driver level; says nothing about WindowServer/HID acting on them). config_queries = guest reads of the device config. */
    uint64_t event_buf_empty, delivered_at_first_empty, config_queries, status_buf_returned;
    int first_empty_seen;
    /* What the guest driver asked about the device (observability only; answers are unchanged). Bit n of select_seen = a select value n was written;
       ev_subsel_seen bit t = EV_BITS asked for event type t (1 KEY, 2 REL, 3 ABS); abs_info_seen bit c = ABS_INFO asked for axis c; both only on a write that
       carries subsel (a select-only write may still hold the previous subsel). */
    uint32_t select_seen, ev_subsel_seen, abs_info_seen;
    /* Backlog handling, default OFF (hv_virtio_input_set_coalesce): while the guest has not taken the events, two consecutive pure-motion groups
       (REL_X/REL_Y + SYN) are merged into one with the summed deltas, and a full ring drops its oldest whole motion group instead of the oldest
       single event (which could be a SYN or a button/key edge). Off = the original behaviour, event for event. */
    int coalesce;
    uint64_t coalesced_groups, dropped_motion_groups;
} HvVirtioInput;

HvVirtioInput *hv_virtio_input_create(HvMachine *m, HvPcie *bus, int kind);
/* Any thread: queue one event (send HV_EV_SYN, 0, 0 after each group). */
void hv_virtio_input_send(HvVirtioInput *d, uint16_t type, uint16_t code, int32_t value);
/* Any thread: queue events as ONE atomic group (no other thread's events can land between them). Put the closing HV_EV_SYN last. */
void hv_virtio_input_send_group(HvVirtioInput *d, const HvVinputEvent *ev, unsigned n);
/* Default OFF. On: merge undelivered motion groups and drop whole motion groups on overflow (see HvVirtioInput.coalesce). Any thread. */
void hv_virtio_input_set_coalesce(HvVirtioInput *d, int on);
/* CPU thread: hand queued events to the guest's buffers. */
void hv_virtio_input_poll(HvVirtioInput *d);
/* Events delivered beyond the guest's initially posted buffers = buffers the guest driver re-posted after consuming (0 if never ran out). */
uint64_t hv_virtio_input_recycled(const HvVirtioInput *d);

/* Any thread: one log line (no newline): DRIVER_OK, queues enabled, and which config queries the guest made (see HvVirtioInput.select_seen). Never says an application used the device. */
size_t hv_virtio_input_status(const HvVirtioInput *d, char *buf, size_t n);

#endif
