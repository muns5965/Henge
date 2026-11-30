#include "virtio_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EVENTQ 0
#define STATUSQ 1

/* Config space (virtio 1.x, 5.8.4): the driver writes select and subsel,
   then reads size and up to 128 bytes of data from offset 8. */
#define CFG_ID_NAME 0x01
#define CFG_ID_SERIAL 0x02
#define CFG_ID_DEVIDS 0x03
#define CFG_PROP_BITS 0x10
#define CFG_EV_BITS 0x11
#define CFG_ABS_INFO 0x12

static void set_bit(uint8_t *bits, unsigned n) {
    bits[n / 8] |= (uint8_t)(1u << (n % 8));
}

/* Answer a query: fill size and data for the current select/subsel. */
static void answer(HvVirtioInput *d) {
    uint8_t *c = d->vio.config;
    uint8_t select = c[0], subsel = c[1];
    uint8_t *data = c + 8;
    memset(c + 2, 0, 6 + 128);
    uint32_t size = 0;
    int kbd = d->kind == HV_VINPUT_KEYBOARD;
    switch (select) {
    case CFG_ID_NAME: {
        const char *name = kbd ? "HengeVM Keyboard" : "HengeVM Mouse";
        size = (uint32_t)strlen(name);
        memcpy(data, name, size);
        break;
    }
    case CFG_ID_SERIAL:
        data[0] = '0';
        size = 1;
        break;
    case CFG_ID_DEVIDS: { /* bustype BUS_VIRTUAL, vendor, product, version */
        /* AppleVirtIOInputKeyboard always says vendor Apple (0x5ac) and takes the
           product from here; HV_KBD_PRODUCT tries others (experiment). */
        uint16_t prod = (uint16_t)(kbd ? (getenv("HV_KBD_PRODUCT") ? atoi(getenv("HV_KBD_PRODUCT")) : 1) : 2);
        uint16_t ids[4] = {0x06, 0x0627, prod, 1};
        memcpy(data, ids, sizeof ids);
        size = sizeof ids;
        break;
    }
    case CFG_PROP_BITS:
        if (!kbd) {
            data[0] = 1; /* INPUT_PROP_POINTER */
            size = 1;
        }
        break;
    case CFG_EV_BITS:
        if (kbd && subsel == HV_EV_KEY) {
            for (unsigned k = 1; k < 0x100; k++) set_bit(data, k); /* every key, no buttons */
            size = 0x100 / 8;
        } else if (!kbd && subsel == HV_EV_KEY) {
            set_bit(data, HV_BTN_LEFT);
            set_bit(data, HV_BTN_RIGHT);
            set_bit(data, HV_BTN_MIDDLE);
            size = HV_BTN_MIDDLE / 8 + 1;
        } else if (!kbd && subsel == HV_EV_REL) {
            set_bit(data, HV_REL_X);
            set_bit(data, HV_REL_Y);
            set_bit(data, HV_REL_HWHEEL);
            set_bit(data, HV_REL_WHEEL);
            size = 2;
        }
        break;
    default:
        break;
    }
    c[2] = (uint8_t)size;
    if (getenv("HV_INPUT_LOG")) /* debugging: what the guest driver asks */
        fprintf(stderr, "virtio-input %s: select %#x subsel %u -> size %u\n", kbd ? "keyboard" : "mouse", select, subsel, size);
}

static void config_write(HvVirtio *v, uint32_t off, uint64_t val, unsigned size) {
    HvVirtioInput *d = v->dev;
    for (unsigned i = 0; i < size && off + i < 2; i++) v->config[off + i] = (uint8_t)(val >> (8 * i));
    d->config_queries++;
    {   /* what is being asked (counts only): the select, and the pair when this write set the subsel too */
        uint8_t sel = v->config[0], sub = v->config[1];
        int sets_sub = off >= 1 || size >= 2;
        if (sel < 32) __atomic_or_fetch(&d->select_seen, 1u << sel, __ATOMIC_RELAXED);
        if (sets_sub && sub < 32) {
            if (sel == CFG_EV_BITS) __atomic_or_fetch(&d->ev_subsel_seen, 1u << sub, __ATOMIC_RELAXED);
            else if (sel == CFG_ABS_INFO) __atomic_or_fetch(&d->abs_info_seen, 1u << sub, __ATOMIC_RELAXED);
        }
    }
    answer(d);
}

/* The status queue carries LED changes: hand the buffers straight back. */
static void notify(HvVirtio *v, int q) {
    if (getenv("HV_INPUT_LOG")) fprintf(stderr, "virtio-input %s: notify queue %d\n", ((HvVirtioInput *)v->dev)->kind == HV_VINPUT_KEYBOARD ? "keyboard" : "mouse", q);
    if (q != STATUSQ) return; /* new event buffers: delivered at the next poll */
    static HvVirtqElem e;
    int any = 0;
    while (hv_virtq_pop(v, q, &e) > 0) {
        hv_virtq_push(v, q, &e, 0);
        ((HvVirtioInput *)v->dev)->status_buf_returned++;
        any = 1;
    }
    if (any) hv_virtio_interrupt(v);
}

size_t hv_virtio_input_status(const HvVirtioInput *d, char *buf, size_t n) {
    if (!d || !buf || !n) return 0;
#define A(f) ((unsigned)__atomic_load_n((const uint32_t *)&d->f, __ATOMIC_RELAXED))
    int w = snprintf(buf, n, "virtio-input-%s: driver_ok=%d eventq_enabled=%d statusq_enabled=%d config_writes=%llu select_seen=0x%x (bit n = select n: 1 name, 2 serial, 3 devids, 0x10 prop, 0x11 ev_bits, 0x12 abs_info) "
                     "ev_bits_types_asked=0x%x (bit 1 KEY, 2 REL, 3 ABS) abs_info_axes_asked=0x%x status_buf_returned=%llu (asked only; never proves an application used the device)",
                     d->kind == HV_VINPUT_KEYBOARD ? "keyboard" : "mouse", (d->vio.status & 4) ? 1 : 0, d->vio.q[EVENTQ].enabled ? 1 : 0, d->vio.q[STATUSQ].enabled ? 1 : 0,
                     (unsigned long long)__atomic_load_n(&d->config_queries, __ATOMIC_RELAXED), A(select_seen), A(ev_subsel_seen), A(abs_info_seen),
                     (unsigned long long)__atomic_load_n(&d->status_buf_returned, __ATOMIC_RELAXED));
#undef A
    return w < 0 ? 0 : (size_t)w < n ? (size_t)w : n - 1;
}

void hv_virtio_input_send(HvVirtioInput *d, uint16_t type, uint16_t code, int32_t value) {
    if (!d) return;
    pthread_mutex_lock(&d->mu);
    if (d->tail - d->head == HV_VINPUT_RING) {
        d->head++; /* full: lose the oldest */
        d->dropped++;
    }
    uint32_t i = d->tail++ % HV_VINPUT_RING;
    d->ring[i].type = type;
    d->ring[i].code = code;
    d->ring[i].value = (uint32_t)value;
    pthread_mutex_unlock(&d->mu);
    hv_machine_wake(d->vio.m);
}

uint64_t hv_virtio_input_recycled(const HvVirtioInput *d) {
    if (!d) return 0;
    uint64_t dl = __atomic_load_n(&d->delivered, __ATOMIC_RELAXED), f = __atomic_load_n(&d->delivered_at_first_empty, __ATOMIC_RELAXED);
    return (__atomic_load_n(&d->first_empty_seen, __ATOMIC_RELAXED) && dl > f) ? dl - f : 0;
}

void hv_virtio_input_poll(HvVirtioInput *d) {
    if (!d) return;
    HvVirtio *v = &d->vio;
    if (!(v->status & 4) || !v->q[EVENTQ].enabled) return; /* DRIVER_OK */
    static HvVirtqElem e;
    int any = 0;
    pthread_mutex_lock(&d->mu);
    while (d->head != d->tail) {
        if (hv_virtq_pop(v, EVENTQ, &e) <= 0) {   /* no buffer posted: keep it for later */
            d->event_buf_empty++;
            if (!d->first_empty_seen && d->delivered > 0) { d->first_empty_seen = 1; d->delivered_at_first_empty = d->delivered; }
            break;
        }
        uint32_t i = d->head++ % HV_VINPUT_RING;
        uint8_t ev[8];
        memcpy(ev, &d->ring[i].type, 2);
        memcpy(ev + 2, &d->ring[i].code, 2);
        memcpy(ev + 4, &d->ring[i].value, 4);
        uint32_t wn = hv_virtq_write(v, &e, 0, ev, 8);
        hv_virtq_push(v, EVENTQ, &e, wn == 8 ? 8 : wn);
        if (wn == 8) d->delivered++; else d->short_writes++;   /* a buffer smaller than one event is not a delivery */
        any = 1;
    }
    pthread_mutex_unlock(&d->mu);
    if (any) hv_virtio_interrupt(v);
}

HvVirtioInput *hv_virtio_input_create(HvMachine *m, HvPcie *bus, int kind) {
    HvVirtioInput *d = calloc(1, sizeof *d);
    HvVirtio *v = &d->vio;
    hv_virtio_init(v, m, 18, 0x098000, 2, 0); /* input device, "other" subclass */
    v->dev = d;
    v->notify = notify;
    v->config_write = config_write;
    v->config_len = 8 + 128;
    d->kind = kind;
    pthread_mutex_init(&d->mu, NULL);
    answer(d);
    hv_pcie_attach(bus, &v->pci);
    return d;
}
