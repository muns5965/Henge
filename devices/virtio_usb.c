#include "virtio_usb.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#define REQQ 0
#define RSPQ 1

static void msg_free(HvVusbMsg *m) {
    free(m->data);
    m->data = NULL;
}

static void drop_all_locked(HvVirtioUsb *d) {
    while (d->out_head != d->out_tail) msg_free(&d->out[d->out_head++ % HV_VUSB_RING]);
    while (d->in_head != d->in_tail) msg_free(&d->in[d->in_head++ % HV_VUSB_RING]);
    d->lost_eps = 0;   /* whatever was lost belonged to the connection that is now gone */
    d->seq_last = -1;  /* a new connection's first packet is a setup packet */
}

static uint32_t ep_bit(uint8_t ep) { return 1u << ((ep & 0x0f) | (ep & 0x80 ? 16 : 0)); }

static void put_msg_s(HvVirtioUsb *d, HvVusbMsg *m, int bound, uint32_t session);
static void put_msg(HvVirtioUsb *d, HvVusbMsg *m) { put_msg_s(d, m, 0, 0); }
/* bound: the message belongs to connection `session`; it is registered only while that is still the current one (checked under the same lock), else dropped. */
static void put_msg_s(HvVirtioUsb *d, HvVusbMsg *m, int bound, uint32_t session) {
    if (d->log) fprintf(stderr, "virtio-usb: response type %u ep %#x len %u\n", m->type, m->ep, m->len);
    pthread_mutex_lock(&d->mu);
    if (bound && d->session != session) { pthread_mutex_unlock(&d->mu); msg_free(m); d->stale_dropped++; return; }   /* from a connection that has ended */
    uint32_t lost_n = 0;
    if (d->in_tail - d->in_head < HV_VUSB_RING) d->in[d->in_tail++ % HV_VUSB_RING] = *m;
    else {   /* the host is not taking responses: this one cannot be kept. Record it, so the transfer waiting for it can end with an error instead of waiting for ever */
        d->lost_eps |= ep_bit(m->ep);
        lost_n = ++d->in_lost;
        msg_free(m);
    }
    pthread_cond_broadcast(&d->cv);
    pthread_mutex_unlock(&d->mu);
    if (lost_n != 0 && (lost_n == 1 || lost_n % 1024 == 0)) fprintf(stderr, "virtio-usb: response ring full, a response was dropped (%u so far)\n", lost_n);
}

int hv_vusb_take_lost(HvVirtioUsb *d, uint8_t ep) {
    pthread_mutex_lock(&d->mu);
    int r = (d->lost_eps & ep_bit(ep)) != 0;
    d->lost_eps &= ~ep_bit(ep);
    pthread_mutex_unlock(&d->mu);
    return r;
}

uint32_t hv_vusb_lost_total(HvVirtioUsb *d) {
    pthread_mutex_lock(&d->mu);
    uint32_t n = d->in_lost;
    pthread_mutex_unlock(&d->mu);
    return n;
}

uint32_t hv_vusb_truncated_total(HvVirtioUsb *d) {
    pthread_mutex_lock(&d->mu);
    uint32_t n = d->out_truncated;
    pthread_mutex_unlock(&d->mu);
    return n;
}

/* A response that belongs to connection `session`: registered only while that is still the current one. */
void hv_vusb_put_response_session(HvVirtioUsb *d, uint8_t type, uint8_t ep, const void *data, uint32_t len, uint32_t session) {
    HvVusbMsg m = {.type = type, .ep = ep, .len = len};
    if (len) {
        m.data = malloc(len);
        if (!m.data) return;
        memcpy(m.data, data, len);
    }
    put_msg_s(d, &m, 1, session);
}

void hv_vusb_put_response(HvVirtioUsb *d, uint8_t type, uint8_t ep, const void *data, uint32_t len) {
    HvVusbMsg m = {.type = type, .ep = ep, .len = len};
    if (len) {
        m.data = malloc(len);
        if (!m.data) return;
        memcpy(m.data, data, len);
    }
    put_msg(d, &m);
}

int hv_vusb_take_request(HvVirtioUsb *d, HvVusbMsg *m) {
    pthread_mutex_lock(&d->mu);
    int got = d->out_head != d->out_tail;
    if (got) {
        *m = d->out[d->out_head++ % HV_VUSB_RING];
        if (d->log) fprintf(stderr, "virtio-usb: request type %u ep %#x len %u\n", m->type, m->ep, m->len);
    }
    pthread_mutex_unlock(&d->mu);
    return got;
}

void hv_vusb_set_online(HvVirtioUsb *d, int on) {
    pthread_mutex_lock(&d->mu);
    if (on || d->online) d->session++; /* coming on again is a new connection too */
    d->online = on;
    drop_all_locked(d);
    pthread_cond_broadcast(&d->cv);
    pthread_mutex_unlock(&d->mu);
    if (d->log) fprintf(stderr, "virtio-usb: guest %s the bus\n", on ? "went on" : "went off");
}

/* Responses: copy each out of the guest's buffer and give the buffer back. */
static void drain_responses(HvVirtioUsb *d) {
    HvVirtio *v = &d->vio;
    static HvVirtqElem e;
    int any = 0;
    pthread_mutex_lock(&d->mu); uint32_t sess = d->session; pthread_mutex_unlock(&d->mu);   /* the connection these responses were posted in */
    pthread_mutex_lock(&d->rsp_mu);   /* the notify (vCPU thread) and the poll tick may both be here: the ring pops and the shared element must not interleave */
    while (hv_virtq_pop(v, RSPQ, &e) > 0) {
        uint32_t total = 0;
        for (int s = 0; s < e.nseg; s++)
            if (!e.seg[s].write) total += e.seg[s].len;
        uint8_t hdr[2] = {0, 0};
        if (total >= 2) hv_virtq_read(v, &e, 0, hdr, 2);
        HvVusbMsg m = {.type = hdr[0], .ep = hdr[1], .len = total >= 2 ? total - 2 : 0};
        if (m.len) {
            m.data = malloc(m.len);
            if (m.data) hv_virtq_read(v, &e, 2, m.data, m.len);
            else m.len = 0;
        }
        put_msg_s(d, &m, 1, sess);   /* the guest did send this message: it is delivered to the host even if giving the buffer back fails below */
        if (hv_virtq_push(v, RSPQ, &e, 0) != 0 && (++d->rsp_pushfail == 1 || d->rsp_pushfail % 1024 == 0))
            fprintf(stderr, "virtio-usb: a response buffer could not be given back to the guest (%u so far); the message itself was delivered\n", d->rsp_pushfail);
        any = 1;
    }
    pthread_mutex_unlock(&d->rsp_mu);
    if (any) hv_virtio_interrupt(v);
}

/* What is written to the guest is checked for the usbmuxd packet sequence: a mux v2 packet starts with protocol, length, magic 0xfeedface and a 16-bit tx_seq (all big endian), and every
   packet must carry the previous one's number + 1 (a setup packet, protocol 2, restarts it at 0). The guest's restore side logs "detected duplicate packet. Expected N received M" when
   that is broken; this tells whether the host side ALREADY wrote a repeated or skipped number into the guest's buffer (then the fault is in the host: usbmuxd, the shim or this ring)
   or wrote a clean sequence (then a packet was repeated or lost on the way through the guest). Only the first anomalies are printed; nothing is changed. Called with d->mu held. */
static void check_seq(HvVirtioUsb *d, const HvVusbMsg *m, uint32_t payload) {
    if (payload < 16 || !m->data || (m->ep & 0x80)) return;
    const uint8_t *p = m->data;
    uint32_t magic = (uint32_t)p[8] << 24 | (uint32_t)p[9] << 16 | (uint32_t)p[10] << 8 | p[11];
    if (magic != 0xfeedface) return;
    uint32_t proto = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    uint16_t seq = (uint16_t)(p[12] << 8 | p[13]);
    if (proto == 2) d->seq_last = -1;   /* setup: the sender restarts at 0 */
    else if (d->seq_last >= 0 && seq != (uint16_t)(d->seq_last + 1)) {
        if (++d->seq_anom <= 8)
            fprintf(stderr, "virtio-usb: SEQUENCE written to the guest broke: after %u came %u (len %u, ep %#x); the 8 before: %u %u %u %u %u %u %u %u (anomaly %u)\n", (unsigned)d->seq_last, seq, m->len, m->ep,
                    d->seq_hist[(d->seq_hist_n - 8) & 7], d->seq_hist[(d->seq_hist_n - 7) & 7], d->seq_hist[(d->seq_hist_n - 6) & 7], d->seq_hist[(d->seq_hist_n - 5) & 7],
                    d->seq_hist[(d->seq_hist_n - 4) & 7], d->seq_hist[(d->seq_hist_n - 3) & 7], d->seq_hist[(d->seq_hist_n - 2) & 7], d->seq_hist[(d->seq_hist_n - 1) & 7], d->seq_anom);
    }
    d->seq_last = seq;
    d->seq_hist[d->seq_hist_n++ & 7] = seq;
}

static void deliver_requests(HvVirtioUsb *d) {
    HvVirtio *v = &d->vio;
    static HvVirtqElem e;
    int any = 0;
    uint32_t refused = 0;   /* one bit per endpoint (ep_bit): any number of refusals in one pass, one ABORT per endpoint */
    pthread_mutex_lock(&d->mu);
    uint32_t sess = d->session;   /* refusals below answer requests of THIS connection */
    while (d->out_head != d->out_tail) {
        HvVusbMsg *m = &d->out[d->out_head % HV_VUSB_RING];
        int r = hv_virtq_pop(v, REQQ, &e);
        if (r <= 0) break;
        uint32_t room = hv_virtq_writable(&e), payload = m->data ? m->len : 0;
        if (room < 6 + payload) {
            /* The guest sized this buffer too small for the request. Cutting it would hand the guest a damaged message while the host sees a finished transfer, so the data is NOT
               written: the buffer goes back to the guest empty (written = 0), the request is dropped, and the host's transfer is answered with an ABORT for that endpoint, so it
               ends with an error instead of COMPLETED. The link has no way to split one request over several guest buffers (the header carries the whole length), so a refusal is
               the only honest answer. */
            if (++d->out_truncated == 1 || d->out_truncated % 1024 == 0)
                fprintf(stderr, "virtio-usb: request ep %#x len %u does not fit a %u-byte guest buffer: refused, not delivered (%u so far)\n", m->ep, m->len, room, d->out_truncated);
            refused |= ep_bit(m->ep);
            if (hv_virtq_push(v, REQQ, &e, 0) != 0) d->out_pushfail++;
            msg_free(m);
            d->out_head++;
            any = 1;
            continue;
        }
        uint8_t hdr[6];
        memcpy(hdr, &m->len, 4);
        hdr[4] = m->ep;
        hdr[5] = m->type;
        uint32_t n = hv_virtq_write(v, &e, 0, hdr, 6);
        if (payload) n += hv_virtq_write(v, &e, 6, m->data, payload);
        int bad = 0;
        if (n != 6 + payload) { bad = 1; if (++d->out_short == 1 || d->out_short % 1024 == 0) fprintf(stderr, "virtio-usb: SHORT WRITE to the guest: ep %#x len %u wrote %u of %u bytes: refused, not delivered (%u so far)\n", m->ep, m->len, n, 6 + payload, d->out_short); }
        else if (d->verify) {   /* test mode: what the guest will read must be what was sent */
            uint8_t back[6]; int same = hv_virtq_peek_written(v, &e, 0, back, 6) == 6 && memcmp(back, hdr, 6) == 0;
            for (uint32_t o = 0; same && o < payload; ) {
                uint8_t chunk[4096]; uint32_t k = payload - o < sizeof chunk ? payload - o : (uint32_t)sizeof chunk;
                same = hv_virtq_peek_written(v, &e, 6 + o, chunk, k) == k && memcmp(chunk, (const uint8_t *)m->data + o, k) == 0;
                o += k;
            }
            if (!same) { bad = 1; if (++d->out_mismatch == 1 || d->out_mismatch % 1024 == 0) fprintf(stderr, "virtio-usb: GUEST MEMORY MISMATCH: ep %#x len %u read back different from what was written (%u so far)\n", m->ep, m->len, d->out_mismatch); }
        }
        if (bad) {   /* an incomplete or wrong buffer must not become a completed transfer: the guest gets it back empty, the host's transfer ends with ABORT */
            refused |= ep_bit(m->ep);
            if (hv_virtq_push(v, REQQ, &e, 0) != 0) d->out_pushfail++;
            msg_free(m);
            d->out_head++;
            any = 1;
            continue;
        }
        if (d->log) fprintf(stderr, "virtio-usb: request type %u ep %#x len %u\n", m->type, m->ep, m->len);
        check_seq(d, m, payload);
        if (hv_virtq_push(v, REQQ, &e, n) != 0) {   /* the guest never saw this request: the host's transfer must not complete as good */
            if (++d->out_pushfail == 1 || d->out_pushfail % 1024 == 0) fprintf(stderr, "virtio-usb: completion of a request (ep %#x len %u) could not be delivered to the guest: ABORT (%u so far)\n", m->ep, m->len, d->out_pushfail);
            refused |= ep_bit(m->ep); any = 1;
        }
        msg_free(m);
        d->out_head++;
        any = 1;
    }
    pthread_mutex_unlock(&d->mu);
    for (int b = 0; b < 32; b++) {   /* outside the lock: put_msg takes it */
        if (!(refused & (1u << b))) continue;
        HvVusbMsg a = {.type = HV_VUSB_RSP_ABORT, .ep = (uint8_t)((b & 0x0f) | (b >= 16 ? 0x80 : 0)), .len = 0, .data = NULL};
        put_msg_s(d, &a, 1, sess);   /* only into the connection whose request was refused */
    }
    if (any) hv_virtio_interrupt(v);
}

static void notify(HvVirtio *v, int q) {
    HvVirtioUsb *d = v->dev;
    if (d->single) return;   /* HV_VUSB_SINGLE=1: the poll tick (one thread) owns both queues; a notify only means 'work is there' and the next tick finds it */
    if (q == RSPQ) drain_responses(d);
    else if (q == REQQ) deliver_requests(d);
}

static void track_status(HvVirtioUsb *d) {
    int on = (d->vio.status & 4) != 0;
    if (on == d->pci_on) return;
    d->pci_on = on;
    /* The kernel's driver has the port now: the boot ROM's last posted
       buffer is memory the kernel owns, so nothing may go there again. */
    if (on) d->rom_on = 0;
    hv_vusb_set_online(d, on);
}

void hv_virtio_usb_poll(HvVirtioUsb *d) {
    if (!d) return;
    track_status(d);
    if (!d->pci_on) return;
    if (d->vio.q[RSPQ].enabled) drain_responses(d);
    if (d->vio.q[REQQ].enabled) deliver_requests(d);
}

HvVirtioUsb *hv_virtio_usb_create(HvMachine *m, HvPcie *bus) {
    HvVirtioUsb *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    /* virtio device type 0 is unused by the spec; Apple's transport matches
       on the PCI ID alone. Class: serial bus, USB device (0x0c03fe). */
    hv_virtio_init(&d->vio, m, 0, 0x0c03fe, 2, 0);
    d->vio.pci.config[0] = 0x6b, d->vio.pci.config[1] = 0x10;  /* vendor Apple */
    d->vio.pci.config[2] = 0x01, d->vio.pci.config[3] = 0x1a;  /* device 0x1a01 */
    d->vio.pci.config[0x2c] = 0x6b, d->vio.pci.config[0x2d] = 0x10;
    d->vio.pci.config[0x2e] = 0x01, d->vio.pci.config[0x2f] = 0x1a;
    d->vio.dev = d;
    d->vio.notify = notify;
    d->log = getenv("HV_VUSB_LOG") != NULL;
    d->single = getenv("HV_VUSB_SINGLE") != NULL && atoi(getenv("HV_VUSB_SINGLE")) > 0;
    d->verify = getenv("HV_VUSB_VERIFY") != NULL && atoi(getenv("HV_VUSB_VERIFY")) > 0;
    if (d->single || d->verify) fprintf(stderr, "virtio-usb: comparison mode: single=%d verify=%d\n", d->single, d->verify);
    pthread_mutex_init(&d->mu, NULL);
    pthread_mutex_init(&d->rsp_mu, NULL);
    d->seq_last = -1;
    hv_vusb_cv_init(d);
    int slot = hv_pcie_attach(bus, &d->vio.pci);
    if (slot < 0) {
        free(d);
        return NULL;
    }
    if (d->log) fprintf(stderr, "virtio-usb: PCI slot %d\n", slot);
    return d;
}

int hv_vusb_online(HvVirtioUsb *d, uint32_t *session) {
    pthread_mutex_lock(&d->mu);
    int on = d->online;
    if (session) *session = d->session;
    pthread_mutex_unlock(&d->mu);
    return on;
}

int hv_vusb_send(HvVirtioUsb *d, uint8_t type, uint8_t ep, const void *data, uint32_t len) {
    return hv_vusb_send_session(d, type, ep, data, len, NULL);
}

int hv_vusb_send_session(HvVirtioUsb *d, uint8_t type, uint8_t ep, const void *data, uint32_t len, uint32_t *session) {
    HvVusbMsg m = {.type = type, .ep = ep, .len = len};
    if (len) {
        m.data = malloc(len);
        if (!m.data) return HV_VUSB_E_NOMEM;
        if (data) memcpy(m.data, data, len);
        else memset(m.data, 0, len);
    }
    pthread_mutex_lock(&d->mu);
    int err = !d->online ? HV_VUSB_E_OFFLINE : d->out_tail - d->out_head >= HV_VUSB_RING ? HV_VUSB_E_FULL : 0;
    if (!err) d->out[d->out_tail++ % HV_VUSB_RING] = m;
    if (!err && session) *session = d->session;
    pthread_mutex_unlock(&d->mu);
    if (err) {
        free(m.data);
        return err;
    }
    hv_machine_wake(d->vio.m);
    return 0;
}

/* A request that belongs to one connection: queued only while that session is the current one, under the same lock that checks it, so a transfer that began before a reset can never put
   a piece into the new connection's stream. data == NULL with type DATA is an IN request (no payload on the wire); otherwise `len` bytes of `data` go out. */
int hv_vusb_send_bound(HvVirtioUsb *d, uint8_t type, uint8_t ep, const void *data, uint32_t len, uint32_t session) {
    HvVusbMsg m = {.type = type, .ep = ep, .len = len};
    if (data && len) {
        m.data = malloc(len);
        if (!m.data) return HV_VUSB_E_NOMEM;
        memcpy(m.data, data, len);
    }
    pthread_mutex_lock(&d->mu);
    int err = !d->online || d->session != session ? HV_VUSB_E_OFFLINE : d->out_tail - d->out_head >= HV_VUSB_RING ? HV_VUSB_E_FULL : 0;
    if (!err) d->out[d->out_tail++ % HV_VUSB_RING] = m;
    pthread_mutex_unlock(&d->mu);
    if (err) { free(m.data); return err; }
    hv_machine_wake(d->vio.m);
    return 0;
}

int hv_vusb_send_in(HvVirtioUsb *d, uint8_t ep, uint32_t len) {
    HvVusbMsg m = {.type = HV_VUSB_REQ_DATA, .ep = ep, .len = len};
    pthread_mutex_lock(&d->mu);
    int err = !d->online ? HV_VUSB_E_OFFLINE : d->out_tail - d->out_head >= HV_VUSB_RING ? HV_VUSB_E_FULL : 0;
    if (!err) d->out[d->out_tail++ % HV_VUSB_RING] = m;
    pthread_mutex_unlock(&d->mu);
    if (!err) hv_machine_wake(d->vio.m);
    return err;
}

void hv_vusb_cv_init(HvVirtioUsb *d) {
#if !defined(__APPLE__)
    pthread_condattr_t a;
    if (pthread_condattr_init(&a) == 0) {
        if (pthread_condattr_setclock(&a, CLOCK_MONOTONIC) == 0 && pthread_cond_init(&d->cv, &a) == 0) {
            d->cmono = 1;
            pthread_condattr_destroy(&a);
            return;
        }
        pthread_condattr_destroy(&a);
    }
#endif
    pthread_cond_init(&d->cv, NULL);
    d->cmono = 0;
}

/* An absolute time `ms` from now on the clock d->cv waits on. */
static struct timespec cv_until(const HvVirtioUsb *d, int ms) {
    struct timespec t;
    if (d->cmono) {
        clock_gettime(CLOCK_MONOTONIC, &t);
    } else {
        struct timeval now;
        gettimeofday(&now, NULL);
        t.tv_sec = now.tv_sec, t.tv_nsec = now.tv_usec * 1000;
    }
    t.tv_sec += ms / 1000;
    t.tv_nsec += (long)(ms % 1000) * 1000000;
    while (t.tv_nsec >= 1000000000) t.tv_sec++, t.tv_nsec -= 1000000000;
    return t;
}

int hv_vusb_recv(HvVirtioUsb *d, uint8_t ep, HvVusbMsg *out, int timeout_ms) {
    struct timespec until = cv_until(d, timeout_ms);
    pthread_mutex_lock(&d->mu);
    uint32_t session = d->session;
    for (;;) {
        if (!d->online || d->session != session) {
            pthread_mutex_unlock(&d->mu);
            return -1;
        }
        /* Take the first matching response, keeping the order of the rest. */
        for (uint32_t i = d->in_head; i != d->in_tail; i++) {
            HvVusbMsg *m = &d->in[i % HV_VUSB_RING];
            if (ep == 0xff || m->ep == ep || m->type == HV_VUSB_RSP_RESET) {
                *out = *m;
                for (uint32_t j = i; j != d->in_head; j--) d->in[j % HV_VUSB_RING] = d->in[(j - 1) % HV_VUSB_RING];
                d->in_head++;
                pthread_mutex_unlock(&d->mu);
                return 1;
            }
        }
        if (pthread_cond_timedwait(&d->cv, &d->mu, &until) == ETIMEDOUT) {
            pthread_mutex_unlock(&d->mu);
            return 0;
        }
    }
}

static int64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int hv_vusb_recv_ex(HvVirtioUsb *d, uint8_t ep, int reset_only, HvVusbMsg *out, int timeout_ms, uint32_t session, volatile int *cancel) {
    int64_t end = mono_ms() + (timeout_ms > 0 ? timeout_ms : 0);
    pthread_mutex_lock(&d->mu);
    for (;;) {
        if (!d->online || d->session != session) {
            pthread_mutex_unlock(&d->mu);
            return -1;
        }
        for (uint32_t i = d->in_head; i != d->in_tail; i++) {
            HvVusbMsg *m = &d->in[i % HV_VUSB_RING];
            if (reset_only ? m->type == HV_VUSB_RSP_RESET : (m->ep == ep && m->type != HV_VUSB_RSP_RESET)) {
                *out = *m;
                for (uint32_t j = i; j != d->in_head; j--) d->in[j % HV_VUSB_RING] = d->in[(j - 1) % HV_VUSB_RING];
                d->in_head++;
                pthread_mutex_unlock(&d->mu);
                return 1;
            }
        }
        if (cancel && __atomic_load_n(cancel, __ATOMIC_ACQUIRE)) {
            pthread_mutex_unlock(&d->mu);
            return -2;
        }
        int64_t left = end - mono_ms();
        if (left <= 0) {
            pthread_mutex_unlock(&d->mu);
            return 0;
        }
        int slice = left < 50 ? (int)left : 50;
        struct timespec until = cv_until(d, slice);
        pthread_cond_timedwait(&d->cv, &d->mu, &until);   /* a slice: whatever ended it, the loop looks again */
    }
}

void hv_vusb_flush(HvVirtioUsb *d) {
    pthread_mutex_lock(&d->mu);
    drop_all_locked(d);
    pthread_mutex_unlock(&d->mu);
}
