/* A libusb-1.0 stand-in whose only device is the virtual Mac's USB port.

   The restore tools (libirecovery, usbmuxd, idevicerestore through them) are
   ordinary libusb programs; linked against this file instead of libusb they
   drive the guest exactly as they would drive a Mac on a cable, which is what
   Virtualization.framework does with its virtual USB device. On iOS there is
   no USB host at all, so this is also the only way they can run there.

   One device, present while the guest is on the bus. Each connection (the
   ROM's DFU mode, iBoot's recovery mode, the restore OS) is a new device with
   a new address, as on a real bus. Transfers run on one worker thread per
   endpoint (so each endpoint's data stays in order); completions are handed
   to callbacks from libusb_handle_events*, which a pipe in the poll set
   wakes. Hotplug callbacks report arrival and departure. */

#include <errno.h>
#include <fcntl.h>
#include <libusb-1.0/libusb.h>
#include <poll.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "usb_host.h"

static HvVirtioUsb *g_usb;
static int g_log;

void hv_libusb_shim_attach(HvVirtioUsb *d) {
    g_usb = d;
    g_log = getenv("HV_LIBUSB_LOG") != NULL;
}

/* ---- the device ---- */

struct libusb_device {
    int refs;
    uint32_t session;           /* the connection it stands for */
    uint8_t address;
    struct libusb_device_descriptor desc;
    uint8_t *configs[8];        /* raw configuration descriptors */
    uint16_t config_len[8];
    int gone;
};

struct libusb_device_handle {
    struct libusb_device *dev;
    int config;
};

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static struct libusb_device *g_dev; /* the current connection's device, or NULL */
static uint8_t g_next_address = 1;
static int64_t shim_mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static uint8_t g_outstanding[32];   /* IN requests the guest still holds, per endpoint index */
static uint32_t g_epoch;            /* bumps whenever g_outstanding / g_left / g_ack_debt are reset (a connection ended); guarded by g_mu */
/* OUT answers still to come, per endpoint index: pieces of an OUT transfer that ended early (timeout, cancel, a piece the full ring refused, a stall, a lost answer) were
   queued, so the guest will answer them. The link has no transfer id, so those answers cannot be told from the next transfer's by looking at them: the next OUT transfer on the
   endpoint first takes them (settle_debt) and only then sends its own data. If they do not come the endpoint stays unusable until the connection ends: the transfer fails with an
   error -- fail-stop, never "completed" on a stranger's answer. Guarded by g_mu. */
static uint32_t g_ack_debt[32];
static uint8_t *g_left[32];         /* the unread rest of the last IN response, per endpoint index */
static uint32_t g_left_off[32], g_left_len[32];

static int ep_index(uint8_t ep) { return (ep & 0x0f) | (ep & 0x80 ? 16 : 0); }

static void dev_unref(struct libusb_device *d) {
    if (!d) return;
    pthread_mutex_lock(&g_mu);
    int last = --d->refs == 0;
    pthread_mutex_unlock(&g_mu);
    if (!last) return;
    for (int i = 0; i < 8; i++) free(d->configs[i]);
    free(d);
}

/* Read the descriptors of a fresh connection. */
static struct libusb_device *enumerate(uint32_t session) {
    if (hv_usb_reset(g_usb, 2000) != 0) return NULL;
    struct libusb_device *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->refs = 1;
    d->session = session;
    if (hv_usb_control(g_usb, 0x80, 6, 0x100, 0, &d->desc, 18, 2000) != 18) goto fail;
    for (int i = 0; i < d->desc.bNumConfigurations && i < 8; i++) {
        uint8_t head[9];
        if (hv_usb_control(g_usb, 0x80, 6, (uint16_t)(0x200 | i), 0, head, 9, 2000) < 4) goto fail;
        uint16_t total = (uint16_t)(head[2] | head[3] << 8);
        d->configs[i] = malloc(total);
        if (!d->configs[i] || hv_usb_control(g_usb, 0x80, 6, (uint16_t)(0x200 | i), 0, d->configs[i], total, 2000) != total)
            goto fail;
        d->config_len[i] = total;
    }
    d->address = g_next_address++;
    if (g_next_address > 127) g_next_address = 1;
    if (g_log)
        fprintf(stderr, "libusb shim: device %04x:%04x arrived (address %u, %u configurations)\n", d->desc.idVendor,
                d->desc.idProduct, d->address, d->desc.bNumConfigurations);
    return d;
fail:
    if (g_log) fprintf(stderr, "libusb shim: enumeration failed\n");
    dev_unref(d);
    return NULL;
}

typedef struct Hotplug {
    int handle, events;
    libusb_hotplug_callback_fn cb;
    void *user;
    struct Hotplug *next;
} Hotplug;
static Hotplug *g_hotplug;
static int g_hotplug_next = 1;
static pthread_mutex_t g_cb_mu = PTHREAD_MUTEX_INITIALIZER; /* callbacks run one at a time */

static void fire(struct libusb_device *d, int event) {
    Hotplug *list[16];
    int n = 0;
    pthread_mutex_lock(&g_mu);
    for (Hotplug *h = g_hotplug; h && n < 16; h = h->next)
        if (h->events & event) list[n++] = h;
    pthread_mutex_unlock(&g_mu);
    for (int i = 0; i < n; i++) list[i]->cb(NULL, d, (libusb_hotplug_event)event, list[i]->user);
}

/* Bring g_dev up to date with the guest: called from the device list and the
   event loop. */
static void refresh(void) {
    if (!g_usb) return;
    uint32_t session;
    int on = hv_vusb_online(g_usb, &session);
    pthread_mutex_lock(&g_mu);
    struct libusb_device *old = g_dev;
    int stale = old && (!on || old->session != session);
    if (stale) {
        old->gone = 1;
        g_dev = NULL;
        memset(g_outstanding, 0, sizeof g_outstanding);
        memset(g_ack_debt, 0, sizeof g_ack_debt);
        g_epoch++;
        for (int i = 0; i < 32; i++) free(g_left[i]), g_left[i] = NULL, g_left_len[i] = g_left_off[i] = 0;
    }
    int want = on && !g_dev;
    pthread_mutex_unlock(&g_mu);
    if (stale) {
        if (g_log) fprintf(stderr, "libusb shim: device left\n");
        fire(old, LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT);
        dev_unref(old);
    }
    if (!want) return;
    static pthread_mutex_t enum_mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&enum_mu);
    struct libusb_device *d = NULL;
    pthread_mutex_lock(&g_mu);
    int still = !g_dev;
    pthread_mutex_unlock(&g_mu);
    if (still) d = enumerate(session);
    if (d) {
        pthread_mutex_lock(&g_mu);
        g_dev = d;
        pthread_mutex_unlock(&g_mu);
        fire(d, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED);
    }
    pthread_mutex_unlock(&enum_mu);
}

/* ---- transfers ---- */

/* OWNERSHIP. A submitted transfer holds one reference on its device (x->dev), taken in libusb_submit_transfer and given back in complete(), BEFORE the completion is reported
   (the callback, or the wake of a synchronous caller, may free the transfer, so nothing of the Xfer is read after that point; `inflight` is cleared first so the callback may
   resubmit). The worker therefore never reads the transfer's dev_handle after submission: a handle closed while the transfer is queued or running does not matter to it.
   What this does NOT cover: submitting on a handle that another thread is closing at that moment (the caller must not), and the caller's own buffer, which stays the caller's. */
typedef struct Xfer {
    struct libusb_transfer *t;
    int cancel;
    int inflight;                  /* one unfinished submission at most (atomic) */
    struct libusb_device *dev;     /* the reference this submission holds */
    int64_t t_submit;              /* CLOCK_MONOTONIC ms at submit: the transfer's time limit counts from here, also while it waits behind another one on its endpoint */
    struct Xfer *next;
} Xfer;
static int g_xdev_acq, g_xdev_rel;   /* device references taken / given back by transfers (atomic), for the tests' balance check */
int hv_libusb_xfer_dev_refs(int *acquired, int *released) {
    *acquired = __atomic_load_n(&g_xdev_acq, __ATOMIC_ACQUIRE);
    *released = __atomic_load_n(&g_xdev_rel, __ATOMIC_ACQUIRE);
    return *acquired - *released;
}

typedef struct Worker {
    pthread_t th;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    Xfer *head, *tail;
    int ep;
    int started;                   /* the thread exists: written once in workers_init, before any submit can pass the pthread_once */
} Worker;
static Worker g_workers[32];
static pthread_once_t g_workers_once = PTHREAD_ONCE_INIT;

static pthread_mutex_t g_done_mu = PTHREAD_MUTEX_INITIALIZER;
static Xfer *g_done_head, *g_done_tail;
static int g_pipe[2] = {-1, -1};

static Xfer *g_active[32]; /* the transfer each worker is running, for cancel */

static void sync_cb(struct libusb_transfer *t);

static int g_data_xfers_ok, g_data_xfers_bad; /* non-control transfers completed, by outcome (atomic) */
static uint64_t g_data_bytes_ok; /* actual_length summed over every OK completion (atomic) */

/* Every bad (non-LIBUSB_TRANSFER_COMPLETED) non-control completion, recorded the same way the control-request ring above is: a small ring plus a
   never-evicted per-status histogram. Diagnostic only -- recording a completion here never changes its outcome, retries it, or touches the virtual USB
   device; it is written after the real outcome (st, actual) is already decided below. */
static HvDataBadRecord g_data_bad_log[HV_DATA_BAD_LOG_MAX];
static unsigned g_data_bad_n;           /* total recorded; entry k lives in slot k % HV_DATA_BAD_LOG_MAX */
static unsigned g_data_bad_hist[8];     /* indexed by libusb_transfer_status (0-6 per libusb.h; 7 catches anything else); never evicted */
static pthread_mutex_t g_data_bad_mu = PTHREAD_MUTEX_INITIALIZER;

int hv_libusb_data_bad_count(void) {
    pthread_mutex_lock(&g_data_bad_mu);
    int n = (int)g_data_bad_n;
    pthread_mutex_unlock(&g_data_bad_mu);
    return n;
}
unsigned hv_libusb_data_bad_hist(int status) {
    pthread_mutex_lock(&g_data_bad_mu);
    unsigned v = g_data_bad_hist[status >= 0 && status < 7 ? (unsigned)status : 7];
    pthread_mutex_unlock(&g_data_bad_mu);
    return v;
}
int hv_libusb_data_bad_get(int k, HvDataBadRecord *out) {
    int ok = 0;
    pthread_mutex_lock(&g_data_bad_mu);
    if (k >= 0 && (unsigned)k < g_data_bad_n && g_data_bad_n - (unsigned)k <= HV_DATA_BAD_LOG_MAX) *out = g_data_bad_log[k % HV_DATA_BAD_LOG_MAX], ok = 1;
    pthread_mutex_unlock(&g_data_bad_mu);
    return ok;
}

static void complete(Xfer *x, enum libusb_transfer_status st, int actual) {
    struct libusb_transfer *t = x->t;
    struct libusb_device *dv = x->dev;
    if (t->type != LIBUSB_TRANSFER_TYPE_CONTROL) {
        if (st == LIBUSB_TRANSFER_COMPLETED) {
            __atomic_add_fetch(&g_data_xfers_ok, 1, __ATOMIC_ACQ_REL);
            __atomic_add_fetch(&g_data_bytes_ok, (uint64_t)(actual > 0 ? actual : 0), __ATOMIC_ACQ_REL);
        } else {
            __atomic_add_fetch(&g_data_xfers_bad, 1, __ATOMIC_ACQ_REL);
            pthread_mutex_lock(&g_data_bad_mu);
            unsigned k = g_data_bad_n++;
            HvDataBadRecord *r = &g_data_bad_log[k % HV_DATA_BAD_LOG_MAX];
            r->seq = (int)k; r->ep = t->endpoint; r->type = (uint8_t)t->type; r->status = (uint8_t)st;
            r->requested = t->length; r->actual = actual;
            g_data_bad_hist[(unsigned)st < 7 ? (unsigned)st : 7]++;
            pthread_mutex_unlock(&g_data_bad_mu);
        }
    }
    x->dev = NULL;
    t->status = st;
    t->actual_length = actual;
    if (dv) {
        __atomic_add_fetch(&g_xdev_rel, 1, __ATOMIC_ACQ_REL);
        dev_unref(dv);   /* may free the device: nothing below reads it */
    }
    /* Synchronous calls may come from inside a callback (usbmuxd sets the
       configuration from one), so they must not wait for the event loop. */
    if (t->callback == sync_cb) {
        __atomic_store_n(&x->inflight, 0, __ATOMIC_RELEASE);
        sync_cb(t);   /* the caller may free the transfer from here on */
        return;
    }
    pthread_mutex_lock(&g_done_mu);
    x->next = NULL;
    if (g_done_tail) g_done_tail->next = x;
    else g_done_head = x;
    g_done_tail = x;
    pthread_mutex_unlock(&g_done_mu);
    char c = 1;
    (void)!write(g_pipe[1], &c, 1);
}

/* A transfer ends with an error, not an endless wait, when a request cannot be queued. HV_VUSB_E_FULL means the guest has not taken its buffers yet (the device is still
   there): wait for room, in short steps, until the transfer's own deadline; a cancel ends the wait. Nothing is queued by a failed try, so trying again repeats no data. */
/* The longest a request waits for room in the guest's request ring when the transfer has no time limit of its own (usbmuxd passes 0), and the longest a new OUT transfer waits for
   the answers an earlier, ended one left behind. Before this, a full ring failed at once with NO_DEVICE. Test hook below. */
/* D18 (platform-compat audit): the shim's STRICT QUEUE mode. Default OFF = origin/main behaviour (macOS / iOS restore stack, Linux): a request that cannot be queued ends the transfer at once with
   NO_DEVICE, an OUT transfer that ended early leaves no ack debt (the next transfer does not wait for the answers), and a response the virtio-usb layer reports as dropped is not looked for.
   ON (hv_libusb_set_strict_queue(1), called by the Android G7 restore runner, host/g7_runner_real.c): wait up to g_queue_wait_ms for room in the guest's ring, settle the ack debt before the
   next OUT, and end a transfer whose answer was dropped with ERROR. What stays unconditional (shared defect fixes: use-after-free of the device on handle close, double submission, stale state
   of a finished connection reaching the next one, deadlines counted in real time, a worker that did not start): they only differ from origin/main in situations that were broken there. */
static int g_strict_queue;
void hv_libusb_set_strict_queue(int on) { __atomic_store_n(&g_strict_queue, on != 0, __ATOMIC_RELEASE); }
int hv_libusb_strict_queue(void) { return __atomic_load_n(&g_strict_queue, __ATOMIC_ACQUIRE); }
static int g_queue_wait_ms = 60000;
void hv_libusb_set_queue_wait_ms(int ms) { g_queue_wait_ms = ms > 0 ? ms : 60000; }
#define SHIM_QUEUE_WAIT_MS g_queue_wait_ms
static int send_when_room(Xfer *x, int64_t end, uint8_t type, uint8_t ep, const void *data, uint32_t len) {
    if (!hv_libusb_strict_queue()) return hv_vusb_send_bound(g_usb, type, ep, data, len, x->dev->session);   /* origin/main: one try, a failure ends the transfer */
    for (;;) {
        int r = hv_vusb_send_bound(g_usb, type, ep, data, len, x->dev->session);   /* only into the connection this transfer was submitted on */
        if (r != HV_VUSB_E_FULL) return r;
        if (__atomic_load_n(&x->cancel, __ATOMIC_ACQUIRE)) return -100;
        if (shim_mono_ms() >= end) return HV_VUSB_E_FULL;
        usleep(2000);
    }
}
static enum libusb_transfer_status send_failure_status(int r) {
    if (!hv_libusb_strict_queue()) return LIBUSB_TRANSFER_NO_DEVICE;   /* origin/main: every failed send was reported as the device being gone */
    return r == -100 ? LIBUSB_TRANSFER_CANCELLED : r == HV_VUSB_E_OFFLINE ? LIBUSB_TRANSFER_NO_DEVICE : LIBUSB_TRANSFER_ERROR;
}

static uint32_t epoch_now(void) {
    pthread_mutex_lock(&g_mu);
    uint32_t e = g_epoch;
    pthread_mutex_unlock(&g_mu);
    return e;
}
/* `n` answers of an OUT transfer that is ending now are still to come (see g_ack_debt). Not if the connection ended meanwhile: the reset already forgot them. */
static void debt_add(int ix, uint32_t epoch, int n) {
    if (n <= 0 || !hv_libusb_strict_queue()) return;
    pthread_mutex_lock(&g_mu);
    if (epoch == g_epoch) g_ack_debt[ix] += (uint32_t)n;
    pthread_mutex_unlock(&g_mu);
}
/* Before an OUT transfer sends anything: take the answers an earlier transfer left. 0: none left; else the status to end the transfer with. */
static int settle_debt(Xfer *x, int ix, uint8_t ep, int64_t end, uint32_t epoch) {
    if (!hv_libusb_strict_queue()) return 0;
    for (;;) {
        pthread_mutex_lock(&g_mu);
        uint32_t left = epoch == g_epoch ? g_ack_debt[ix] : 0;
        pthread_mutex_unlock(&g_mu);
        if (!left) return 0;
        HvVusbMsg m;
        int r = hv_vusb_recv_ex(g_usb, ep, 0, &m, 100, x->dev->session, NULL);
        if (r < 0) return LIBUSB_TRANSFER_NO_DEVICE;
        if (r > 0) {
            free(m.data);
            pthread_mutex_lock(&g_mu);
            if (epoch == g_epoch && g_ack_debt[ix]) g_ack_debt[ix]--;
            pthread_mutex_unlock(&g_mu);
            continue;
        }
        if (__atomic_load_n(&x->cancel, __ATOMIC_ACQUIRE)) return LIBUSB_TRANSFER_CANCELLED;
        if (shim_mono_ms() >= end || hv_vusb_take_lost(g_usb, ep)) return LIBUSB_TRANSFER_ERROR;   /* the endpoint stays unusable until the connection ends */
    }
}

/* Run one transfer synchronously, in slices so a cancel is noticed. */
static void run(Xfer *x) {
    struct libusb_transfer *t = x->t;
    struct libusb_device *d = x->dev;   /* the submission's own reference, not the handle */
    int slice = 200, limit = t->timeout ? (int)t->timeout : 0;
    int64_t end = x->t_submit + (limit ? limit : SHIM_QUEUE_WAIT_MS);   /* CLOCK_MONOTONIC: counting slices would under-count whenever the thread is late to wake */
    if (d->gone) {
        complete(x, LIBUSB_TRANSFER_NO_DEVICE, 0);
        return;
    }
    if (t->type == LIBUSB_TRANSFER_TYPE_CONTROL) {
        struct libusb_control_setup *s = (struct libusb_control_setup *)t->buffer;
        int r = hv_usb_control_c(g_usb, s->bmRequestType, s->bRequest, libusb_le16_to_cpu(s->wValue),
                                 libusb_le16_to_cpu(s->wIndex), t->buffer + 8, libusb_le16_to_cpu(s->wLength),
                                 limit ? limit : 60000, (volatile int *)&x->cancel);   /* the cancel flag is honoured in strict mode only */
        if (r < 0 && g_log)
            fprintf(stderr, "libusb shim: control request failed below libusb: hv_usb_control returned %d (%s) -> reported as %s\n", r,
                    r == HV_USB_ESTALL ? "the device answered STALL" : r == HV_USB_ETIMEOUT ? "no answer in time" : r == HV_USB_EGONE ? "the guest left the bus" : "an abort/reset/other answer",
                    r == HV_USB_ESTALL ? "STALL" : r == HV_USB_ETIMEOUT ? "TIMED_OUT" : "NO_DEVICE");
        if (r >= 0) complete(x, LIBUSB_TRANSFER_COMPLETED, r); /* data bytes, not counting the setup */
        else complete(x, r == HV_USB_ESTALL ? LIBUSB_TRANSFER_STALL : r == HV_USB_ETIMEOUT ? LIBUSB_TRANSFER_TIMED_OUT
                         : r == HV_USB_ECANCELLED ? LIBUSB_TRANSFER_CANCELLED
                         : (r == HV_USB_EUNCERTAIN || r == HV_USB_EBUSY || r == HV_USB_EIO) ? LIBUSB_TRANSFER_ERROR : LIBUSB_TRANSFER_NO_DEVICE, 0);
        return;
    }
    uint8_t ep = t->endpoint;
    int in = (ep & 0x80) != 0, ix = ep_index(ep);
    int acks = 1; /* responses that end this transfer */
    uint32_t epoch;   /* the connection generation this transfer belongs to, taken together with the check that its device IS the current one (a reset between the two would pair an old device with a new epoch) */
    { pthread_mutex_lock(&g_mu); int cur = d == g_dev && !d->gone; epoch = g_epoch; pthread_mutex_unlock(&g_mu); if (!cur) { complete(x, LIBUSB_TRANSFER_NO_DEVICE, 0); return; } }
    if (!in) {
        /* On a real bus the data goes in packets and fills the device's
           posted reads one after another; here each request is one read,
           which must fit the guest's buffer (16 KB, usbmux's receive size; a
           bigger one panics the guest's driver). So send it in pieces. */
        static int chunk;
        if (!chunk) {
            const char *env = getenv("HV_USB_OUT_CHUNK");
            chunk = env ? atoi(env) : 16384;
            /* [2026-11-21, reviewed defect fix, approved] atoi() on a non-numeric, zero, negative or
               out-of-range string previously flowed straight into the chunking loop below and into
               hv_vusb_send()'s uint32_t len parameter unchecked -- a non-positive chunk would not advance
               `off` (or would underflow the uint32_t cast), stalling or corrupting the transfer. Only the
               default's positivity was ever relied on, never enforced for the override. */
            if (chunk <= 0) {
                if (env) fprintf(stderr, "libusb shim: HV_USB_OUT_CHUNK=%s is not a positive integer, using the default 16384\n", env);
                chunk = 16384;
            }
        }
        acks = 0;
        int dr = settle_debt(x, ix, ep, end, epoch);
        if (dr) { complete(x, (enum libusb_transfer_status)dr, 0); return; }
        if (t->length == 0) { /* a zero-length packet: this link delimits transfers itself */
            complete(x, LIBUSB_TRANSFER_COMPLETED, 0);
            return;
        }
        static int window = -1;   /* HV_USB_OUT_WINDOW=N (N >= 1): at most N pieces of one OUT transfer unanswered at a time; unset/0 = unlimited (the default) */
        if (window < 0) { const char *w = getenv("HV_USB_OUT_WINDOW"); window = w ? atoi(w) : 0; if (window < 0) window = 0; if (window) fprintf(stderr, "libusb shim: OUT window %d (comparison mode)\n", window); }
        for (int off = 0; off < t->length || (off == 0 && t->length == 0); off += chunk) {
            int n = t->length - off < chunk ? t->length - off : chunk;
            while (window > 0 && acks >= window) {   /* take one answer before the next piece goes out (same endings and debts as the answer loop below) */
                HvVusbMsg wm;
                int wr = hv_vusb_recv_ex(g_usb, ep, 0, &wm, slice, d->session, NULL);
                if (wr < 0) { complete(x, LIBUSB_TRANSFER_NO_DEVICE, 0); return; }
                if (wr > 0) {
                    int good = wm.type == HV_VUSB_RSP_DATA; int stall = wm.type == HV_VUSB_RSP_STALL; free(wm.data);
                    if (!good) { debt_add(ix, epoch, acks - 1); complete(x, stall ? LIBUSB_TRANSFER_STALL : LIBUSB_TRANSFER_ERROR, 0); return; }
                    acks--;
                    if (__atomic_load_n(&x->cancel, __ATOMIC_ACQUIRE)) { debt_add(ix, epoch, acks); complete(x, LIBUSB_TRANSFER_CANCELLED, 0); return; }
                    if (limit && shim_mono_ms() >= end) { debt_add(ix, epoch, acks); complete(x, LIBUSB_TRANSFER_TIMED_OUT, 0); return; }
                    continue;
                }
                if (hv_libusb_strict_queue() && hv_vusb_take_lost(g_usb, ep)) { debt_add(ix, epoch, acks); complete(x, LIBUSB_TRANSFER_ERROR, 0); return; }
                if (__atomic_load_n(&x->cancel, __ATOMIC_ACQUIRE)) { debt_add(ix, epoch, acks); complete(x, LIBUSB_TRANSFER_CANCELLED, 0); return; }
                if (limit && shim_mono_ms() >= end) { debt_add(ix, epoch, acks); complete(x, LIBUSB_TRANSFER_TIMED_OUT, 0); return; }
            }
            int sr = send_when_room(x, end, HV_VUSB_REQ_DATA, ep, t->buffer + off, (uint32_t)n);
            if (sr != 0) {   /* a piece that was queued before stays queued: its answer is not taken back, and is owed to the endpoint */
                debt_add(ix, epoch, acks);
                complete(x, send_failure_status(sr), 0);
                return;
            }
            acks++;
            if (t->length == 0) break;
        }
    } else {
        /* The rest of a device write bigger than the last read: on a bus the
           host reads it in the next transfers, so serve it first. */
        pthread_mutex_lock(&g_mu);
        if (epoch != g_epoch) { pthread_mutex_unlock(&g_mu); complete(x, LIBUSB_TRANSFER_NO_DEVICE, 0); return; }   /* the connection ended: this transfer must not read or change the next one's state */
        if (g_left_len[ix]) {
            int n = (int)g_left_len[ix] < t->length ? (int)g_left_len[ix] : t->length;
            memcpy(t->buffer, g_left[ix] + g_left_off[ix], (size_t)n);
            g_left_off[ix] += (uint32_t)n, g_left_len[ix] -= (uint32_t)n;
            if (!g_left_len[ix]) free(g_left[ix]), g_left[ix] = NULL, g_left_off[ix] = 0;
            pthread_mutex_unlock(&g_mu);
            complete(x, LIBUSB_TRANSFER_COMPLETED, n);
            return;
        }
        int have = g_outstanding[ix] > 0;
        uint32_t ep_epoch = epoch;   /* equal to g_epoch here: checked above under the same lock */
        if (!have) g_outstanding[ix]++;
        pthread_mutex_unlock(&g_mu);
        /* A request a cancelled transfer left with the guest is still good:
           its answer is the next data in the stream, so wait for that. */
        if (!have) {
            int sr = send_when_room(x, end, HV_VUSB_REQ_DATA, ep, NULL, (uint32_t)t->length);
            if (sr != 0) {
                /* Nothing reached the guest: the count taken above must not stay, or the next transfer would believe a request is out and wait for an answer that never comes.
                   Not if the connection ended meanwhile (the reset already cleared it, and the count may now belong to the next connection). */
                pthread_mutex_lock(&g_mu);
                if (ep_epoch == g_epoch && g_outstanding[ix]) g_outstanding[ix]--;
                pthread_mutex_unlock(&g_mu);
                complete(x, send_failure_status(sr), 0);
                return;
            }
        }
    }
    for (;;) {
        HvVusbMsg m;
        int r = hv_vusb_recv_ex(g_usb, ep, 0, &m, slice, d->session, NULL);
        if (r < 0) {
            complete(x, LIBUSB_TRANSFER_NO_DEVICE, 0);
            return;
        }
        if (r > 0) {
            if (in) {
                pthread_mutex_lock(&g_mu);
                if (epoch == g_epoch && g_outstanding[ix]) g_outstanding[ix]--;   /* only this connection's count */
                pthread_mutex_unlock(&g_mu);
            }
            int n = 0;
            enum libusb_transfer_status st = LIBUSB_TRANSFER_COMPLETED;
            if (m.type == HV_VUSB_RSP_DATA) {
                n = in ? ((int)m.len < t->length ? (int)m.len : t->length) : t->length;
                if (in && n) memcpy(t->buffer, m.data, (size_t)n);
                if (in && (int)m.len > t->length) { /* keep the rest for the next reads */
                    pthread_mutex_lock(&g_mu);
                    if (epoch == g_epoch) {   /* the rest belongs to this connection; after a reset it is dropped (m.data is freed below), never handed to the next one */
                        free(g_left[ix]);
                        g_left[ix] = m.data, m.data = NULL;
                        g_left_off[ix] = (uint32_t)n, g_left_len[ix] = m.len - (uint32_t)n;
                    }
                    pthread_mutex_unlock(&g_mu);
                }
            } else if (m.type == HV_VUSB_RSP_STALL) {
                st = LIBUSB_TRANSFER_STALL;
            } else {
                st = LIBUSB_TRANSFER_ERROR;
            }
            free(m.data);
            if (st == LIBUSB_TRANSFER_COMPLETED && --acks > 0) {   /* more pieces to be taken: a cancel and the deadline are looked at between pieces too */
                if (__atomic_load_n(&x->cancel, __ATOMIC_ACQUIRE)) { if (!in) debt_add(ix, epoch, acks); complete(x, LIBUSB_TRANSFER_CANCELLED, 0); return; }
                if (limit && shim_mono_ms() >= end) { if (!in) debt_add(ix, epoch, acks); complete(x, LIBUSB_TRANSFER_TIMED_OUT, 0); return; }
                continue;
            }
            if (!in && st != LIBUSB_TRANSFER_COMPLETED) debt_add(ix, epoch, acks - 1);   /* this answer ended the transfer; the pieces after it still answer later */
            complete(x, st, n);
            return;
        }
        if (hv_libusb_strict_queue() && hv_vusb_take_lost(g_usb, ep)) {   /* the answer this transfer waits for was dropped (response ring full): it will never come */
            if (in) {
                pthread_mutex_lock(&g_mu);
                if (epoch == g_epoch) g_outstanding[ix] = 0;   /* the guest's request is spent: the next transfer asks again (this connection's count only) */
                pthread_mutex_unlock(&g_mu);
            }
            if (!in) debt_add(ix, epoch, acks);
            complete(x, LIBUSB_TRANSFER_ERROR, 0);
            return;
        }
        if (__atomic_load_n(&x->cancel, __ATOMIC_ACQUIRE)) {
            if (!in) debt_add(ix, epoch, acks);
            complete(x, LIBUSB_TRANSFER_CANCELLED, 0);
            return;
        }
        if (limit && shim_mono_ms() >= end) {
            if (!in) debt_add(ix, epoch, acks);
            complete(x, LIBUSB_TRANSFER_TIMED_OUT, 0);
            return;
        }
    }
}

static void *worker_main(void *arg) {
    Worker *w = arg;
    for (;;) {
        pthread_mutex_lock(&w->mu);
        while (!w->head) pthread_cond_wait(&w->cv, &w->mu);
        Xfer *x = w->head;
        w->head = x->next;
        if (!w->head) w->tail = NULL;
        g_active[w->ep] = x;
        pthread_mutex_unlock(&w->mu);
        if (__atomic_load_n(&x->cancel, __ATOMIC_ACQUIRE)) complete(x, LIBUSB_TRANSFER_CANCELLED, 0);
        else run(x);
        pthread_mutex_lock(&w->mu);
        g_active[w->ep] = NULL;
        pthread_mutex_unlock(&w->mu);
    }
    return NULL;
}

static void workers_init(void) {
    int pipe_ok = pipe(g_pipe) == 0;
    if (pipe_ok) {
        fcntl(g_pipe[0], F_SETFL, O_NONBLOCK);
        fcntl(g_pipe[1], F_SETFL, O_NONBLOCK);
    } else {
        g_pipe[0] = g_pipe[1] = -1;
        fprintf(stderr, "libusb shim: pipe() failed (errno %d): no transfer can be reported, so none is accepted\n", errno);
    }
    for (int i = 0; i < 32; i++) {
        Worker *w = &g_workers[i];
        w->ep = i;
        pthread_mutex_init(&w->mu, NULL);
        pthread_cond_init(&w->cv, NULL);
        /* A worker that did not start must not be handed transfers: they would sit in its queue for ever. libusb_submit_transfer refuses them instead. */
        int rc = pipe_ok ? pthread_create(&w->th, NULL, worker_main, w) : -1;
        w->started = rc == 0;
        if (rc > 0) fprintf(stderr, "libusb shim: worker thread %d did not start (error %d)\n", i, rc);
    }
}

/* The private part of a transfer: libusb_alloc_transfer puts it in front. */
typedef struct {
    Xfer x;
    struct libusb_transfer t;
} XferBox;

struct libusb_transfer *libusb_alloc_transfer(int iso_packets) {
    (void)iso_packets;
    XferBox *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    b->x.t = &b->t;
    return &b->t;
}

static Xfer *xfer_of(struct libusb_transfer *t) {
    return &((XferBox *)((char *)t - offsetof(XferBox, t)))->x;
}

void libusb_free_transfer(struct libusb_transfer *t) {
    if (!t) return;
    if ((t->flags & LIBUSB_TRANSFER_FREE_BUFFER) && t->buffer) free(t->buffer);
    free((char *)t - offsetof(XferBox, t));
}

static int g_data_xfers; /* non-control transfers submitted (atomic): lets a probe say that no data was sent */
int hv_libusb_data_transfer_count(void) { return __atomic_load_n(&g_data_xfers, __ATOMIC_ACQUIRE); }
int hv_libusb_data_transfer_ok_count(void) { return __atomic_load_n(&g_data_xfers_ok, __ATOMIC_ACQUIRE); }
int hv_libusb_data_transfer_bad_count(void) { return __atomic_load_n(&g_data_xfers_bad, __ATOMIC_ACQUIRE); }
uint64_t hv_libusb_data_transfer_bytes(void) { return __atomic_load_n(&g_data_bytes_ok, __ATOMIC_ACQUIRE); }

int libusb_submit_transfer(struct libusb_transfer *t) {
    if (t->type != LIBUSB_TRANSFER_TYPE_CONTROL) __atomic_add_fetch(&g_data_xfers, 1, __ATOMIC_ACQ_REL);
    pthread_once(&g_workers_once, workers_init);
    if (!t->dev_handle) return LIBUSB_ERROR_NO_DEVICE;
    if (!g_workers[t->type == LIBUSB_TRANSFER_TYPE_CONTROL ? 0 : ep_index(t->endpoint)].started) return LIBUSB_ERROR_OTHER;   /* nothing would ever run it */
    Xfer *x = xfer_of(t);
    int zero = 0;
    if (!__atomic_compare_exchange_n(&x->inflight, &zero, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return LIBUSB_ERROR_BUSY;   /* the same transfer, still unfinished */
    struct libusb_device *dv = libusb_ref_device(t->dev_handle->dev);
    __atomic_add_fetch(&g_xdev_acq, 1, __ATOMIC_ACQ_REL);
    if (dv->gone) {   /* nothing was queued: give back what was taken */
        __atomic_add_fetch(&g_xdev_rel, 1, __ATOMIC_ACQ_REL);
        dev_unref(dv);
        __atomic_store_n(&x->inflight, 0, __ATOMIC_RELEASE);
        return LIBUSB_ERROR_NO_DEVICE;
    }
    x->dev = dv;
    x->t_submit = shim_mono_ms();
    x->cancel = 0;
    x->next = NULL;
    int ix = t->type == LIBUSB_TRANSFER_TYPE_CONTROL ? 0 : ep_index(t->endpoint);
    Worker *w = &g_workers[ix];
    pthread_mutex_lock(&w->mu);
    if (w->tail) w->tail->next = x;
    else w->head = x;
    w->tail = x;
    pthread_cond_signal(&w->cv);
    pthread_mutex_unlock(&w->mu);
    return 0;
}

int libusb_cancel_transfer(struct libusb_transfer *t) {
    __atomic_store_n(&xfer_of(t)->cancel, 1, __ATOMIC_RELEASE);
    return 0;
}

static void drain_completions(void) {
    char buf[64];
    while (read(g_pipe[0], buf, sizeof buf) > 0) {
    }
    for (;;) {
        pthread_mutex_lock(&g_done_mu);
        Xfer *x = g_done_head;
        if (x) {
            g_done_head = x->next;
            if (!g_done_head) g_done_tail = NULL;
        }
        pthread_mutex_unlock(&g_done_mu);
        if (!x) break;
        struct libusb_transfer *t = x->t;
        int free_it = (t->flags & LIBUSB_TRANSFER_FREE_TRANSFER) != 0;
        __atomic_store_n(&x->inflight, 0, __ATOMIC_RELEASE);   /* before the callback, which may resubmit or free */
        if (t->callback) t->callback(t);
        if (free_it) libusb_free_transfer(t);
    }
}

int libusb_handle_events_timeout_completed(libusb_context *ctx, struct timeval *tv, int *completed) {
    (void)ctx;
    pthread_once(&g_workers_once, workers_init);
    pthread_mutex_lock(&g_cb_mu);
    refresh();
    drain_completions();
    pthread_mutex_unlock(&g_cb_mu);
    if (completed && *completed) return 0;
    long us = tv ? tv->tv_sec * 1000000L + tv->tv_usec : 100000;
    if (us > 0) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(g_pipe[0], &fds);
        struct timeval w = {us / 1000000, (int)(us % 1000000)};
        select(g_pipe[0] + 1, &fds, NULL, NULL, &w);
        pthread_mutex_lock(&g_cb_mu);
        drain_completions();
        pthread_mutex_unlock(&g_cb_mu);
    }
    return 0;
}

int libusb_handle_events_timeout(libusb_context *ctx, struct timeval *tv) {
    return libusb_handle_events_timeout_completed(ctx, tv, NULL);
}

int libusb_handle_events_completed(libusb_context *ctx, int *completed) {
    struct timeval tv = {0, 100000};
    return libusb_handle_events_timeout_completed(ctx, &tv, completed);
}

int libusb_handle_events(libusb_context *ctx) { return libusb_handle_events_completed(ctx, NULL); }

const struct libusb_pollfd **libusb_get_pollfds(libusb_context *ctx) {
    (void)ctx;
    pthread_once(&g_workers_once, workers_init);
    struct {
        const struct libusb_pollfd *list[2];
        struct libusb_pollfd fd;
    } *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->fd.fd = g_pipe[0];
    p->fd.events = POLLIN;
    p->list[0] = &p->fd;
    return (const struct libusb_pollfd **)p;
}

void libusb_free_pollfds(const struct libusb_pollfd **fds) { free((void *)fds); }

/* Arrivals are found by polling the guest, so the event loop must come back
   now and then even with nothing in flight. */
int libusb_get_next_timeout(libusb_context *ctx, struct timeval *tv) {
    (void)ctx;
    tv->tv_sec = 0;
    tv->tv_usec = 100000;
    return 1;
}

/* ---- synchronous API ---- */

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int done;
} SyncWait;

static void sync_cb(struct libusb_transfer *t) {
    SyncWait *s = t->user_data;
    pthread_mutex_lock(&s->mu);
    s->done = 1;
    pthread_cond_signal(&s->cv);
    pthread_mutex_unlock(&s->mu);
}

/* Callers of the sync API may not run an event loop (or may be inside one):
   the worker completes these directly. */
static int sync_xfer(struct libusb_transfer *t) {
    SyncWait s = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0};
    t->callback = sync_cb;
    t->user_data = &s;
    int r = libusb_submit_transfer(t);
    if (r) return r;
    pthread_mutex_lock(&s.mu);
    while (!s.done) pthread_cond_wait(&s.cv, &s.mu);
    pthread_mutex_unlock(&s.mu);
    switch (t->status) {
    case LIBUSB_TRANSFER_COMPLETED: return 0;
    case LIBUSB_TRANSFER_TIMED_OUT: return LIBUSB_ERROR_TIMEOUT;
    case LIBUSB_TRANSFER_STALL: return LIBUSB_ERROR_PIPE;
    case LIBUSB_TRANSFER_NO_DEVICE: return LIBUSB_ERROR_NO_DEVICE;
    case LIBUSB_TRANSFER_CANCELLED: return LIBUSB_ERROR_INTERRUPTED;
    default: return LIBUSB_ERROR_IO;
    }
}

/* Every control request that goes through this API is recorded (a small ring), so a caller can say afterwards which requests a library such as
   libirecovery made, in which order, and what each returned. The numbers also appear in the HV_LIBUSB_LOG lines, next to the virtio-usb lines. */
static HvCtrlRecord g_ctrl[HV_CTRL_LOG_MAX];
static unsigned g_ctrl_n; /* total recorded; entry k lives in slot k % HV_CTRL_LOG_MAX */
static unsigned g_ctrl_hist[4][8]; /* [type bits 0-3][bRequest 0-6, or 7 for "7 or more"]: never evicted, unlike the ring above */
static pthread_mutex_t g_ctrl_mu = PTHREAD_MUTEX_INITIALIZER;

int hv_libusb_ctrl_count(void) {
    pthread_mutex_lock(&g_ctrl_mu);
    int n = (int)g_ctrl_n;
    pthread_mutex_unlock(&g_ctrl_mu);
    return n;
}

unsigned hv_libusb_ctrl_hist(int type, int breq) {
    pthread_mutex_lock(&g_ctrl_mu);
    unsigned v = g_ctrl_hist[type & 3][breq < 0 ? 0 : breq < 7 ? breq : 7];
    pthread_mutex_unlock(&g_ctrl_mu);
    return v;
}

int hv_libusb_ctrl_get(int k, HvCtrlRecord *out) {
    int ok = 0;
    pthread_mutex_lock(&g_ctrl_mu);
    if (k >= 0 && (unsigned)k < g_ctrl_n && g_ctrl_n - (unsigned)k <= HV_CTRL_LOG_MAX) *out = g_ctrl[k % HV_CTRL_LOG_MAX], ok = 1;
    pthread_mutex_unlock(&g_ctrl_mu);
    return ok;
}

static int ctrl_transfer(libusb_device_handle *h, uint8_t rt, uint8_t req, uint16_t val, uint16_t idx, unsigned char *data, uint16_t len, unsigned int timeout);

int libusb_control_transfer(libusb_device_handle *h, uint8_t rt, uint8_t req, uint16_t val, uint16_t idx,
                            unsigned char *data, uint16_t len, unsigned int timeout) {
    pthread_mutex_lock(&g_ctrl_mu);
    unsigned k = g_ctrl_n++;
    HvCtrlRecord *r = &g_ctrl[k % HV_CTRL_LOG_MAX];
    r->seq = (int)k, r->bmRequestType = rt, r->bRequest = req, r->wValue = val, r->wIndex = idx, r->wLength = len, r->result = 0, r->done = 0;
    g_ctrl_hist[(rt >> 5) & 3][req < 7 ? req : 7]++;
    pthread_mutex_unlock(&g_ctrl_mu);
    if (g_log) fprintf(stderr, "libusb shim: ctrl#%u begin rt=%02x req=%02x value=%04x index=%04x length=%u\n", k, rt, req, val, idx, len);
    int res = ctrl_transfer(h, rt, req, val, idx, data, len, timeout);
    pthread_mutex_lock(&g_ctrl_mu);
    r = &g_ctrl[k % HV_CTRL_LOG_MAX];
    if (r->seq == (int)k) r->result = res, r->done = 1;
    pthread_mutex_unlock(&g_ctrl_mu);
    if (g_log) fprintf(stderr, "libusb shim: ctrl#%u end -> %d (%s)\n", k, res, res < 0 ? libusb_error_name(res) : "bytes");
    return res;
}

static int ctrl_transfer(libusb_device_handle *h, uint8_t rt, uint8_t req, uint16_t val, uint16_t idx,
                         unsigned char *data, uint16_t len, unsigned int timeout) {
    uint8_t *buf = malloc(8u + len);
    if (!buf) return LIBUSB_ERROR_NO_MEM;
    libusb_fill_control_setup(buf, rt, req, val, idx, len);
    if (!(rt & 0x80) && len) memcpy(buf + 8, data, len);
    struct libusb_transfer *t = libusb_alloc_transfer(0);
    libusb_fill_control_transfer(t, h, buf, NULL, NULL, timeout);
    int r = sync_xfer(t);
    int n = t->actual_length;
    if (!r && (rt & 0x80) && n) memcpy(data, buf + 8, (size_t)n);
    libusb_free_transfer(t);
    free(buf);
    return r ? r : n;
}

static int bulkish(libusb_device_handle *h, unsigned char ep, unsigned char *data, int len, int *done,
                   unsigned int timeout, unsigned char type) {
    struct libusb_transfer *t = libusb_alloc_transfer(0);
    libusb_fill_bulk_transfer(t, h, ep, data, len, NULL, NULL, timeout);
    t->type = type;
    int r = sync_xfer(t);
    if (done) *done = t->actual_length;
    libusb_free_transfer(t);
    return r;
}

int libusb_bulk_transfer(libusb_device_handle *h, unsigned char ep, unsigned char *data, int len, int *done,
                         unsigned int timeout) {
    return bulkish(h, ep, data, len, done, timeout, LIBUSB_TRANSFER_TYPE_BULK);
}

int libusb_interrupt_transfer(libusb_device_handle *h, unsigned char ep, unsigned char *data, int len, int *done,
                              unsigned int timeout) {
    return bulkish(h, ep, data, len, done, timeout, LIBUSB_TRANSFER_TYPE_INTERRUPT);
}

/* ---- context, devices, descriptors ---- */

int libusb_init(libusb_context **ctx) {
    if (ctx) *ctx = (libusb_context *)&g_usb;
    pthread_once(&g_workers_once, workers_init);
    return 0;
}

int libusb_init_context(libusb_context **ctx, const struct libusb_init_option *opts, int n) {
    (void)opts, (void)n;
    return libusb_init(ctx);
}

void libusb_exit(libusb_context *ctx) { (void)ctx; }
void libusb_set_debug(libusb_context *ctx, int level) { (void)ctx, (void)level; }
int libusb_set_option(libusb_context *ctx, enum libusb_option o, ...) {
    (void)ctx, (void)o;
    return 0;
}

int libusb_has_capability(uint32_t cap) { return cap == LIBUSB_CAP_HAS_CAPABILITY || cap == LIBUSB_CAP_HAS_HOTPLUG; }

const struct libusb_version *libusb_get_version(void) {
    static const struct libusb_version v = {1, 0, 27, 0, "", "https://libusb.info (HengeVM stand-in)"};
    return &v;
}

const char *libusb_error_name(int code) {
    switch (code) {
    case 0: return "LIBUSB_SUCCESS";
    case LIBUSB_ERROR_IO: return "LIBUSB_ERROR_IO";
    case LIBUSB_ERROR_INVALID_PARAM: return "LIBUSB_ERROR_INVALID_PARAM";
    case LIBUSB_ERROR_ACCESS: return "LIBUSB_ERROR_ACCESS";
    case LIBUSB_ERROR_NO_DEVICE: return "LIBUSB_ERROR_NO_DEVICE";
    case LIBUSB_ERROR_NOT_FOUND: return "LIBUSB_ERROR_NOT_FOUND";
    case LIBUSB_ERROR_BUSY: return "LIBUSB_ERROR_BUSY";
    case LIBUSB_ERROR_TIMEOUT: return "LIBUSB_ERROR_TIMEOUT";
    case LIBUSB_ERROR_OVERFLOW: return "LIBUSB_ERROR_OVERFLOW";
    case LIBUSB_ERROR_PIPE: return "LIBUSB_ERROR_PIPE";
    case LIBUSB_ERROR_INTERRUPTED: return "LIBUSB_ERROR_INTERRUPTED";
    case LIBUSB_ERROR_NO_MEM: return "LIBUSB_ERROR_NO_MEM";
    case LIBUSB_ERROR_NOT_SUPPORTED: return "LIBUSB_ERROR_NOT_SUPPORTED";
    default: return "LIBUSB_ERROR_OTHER";
    }
}

ssize_t libusb_get_device_list(libusb_context *ctx, libusb_device ***list) {
    (void)ctx;
    refresh();
    libusb_device **l = calloc(2, sizeof *l);
    if (!l) return LIBUSB_ERROR_NO_MEM;
    pthread_mutex_lock(&g_mu);
    ssize_t n = 0;
    if (g_dev) {
        g_dev->refs++;
        l[n++] = g_dev;
    }
    pthread_mutex_unlock(&g_mu);
    *list = l;
    return n;
}

void libusb_free_device_list(libusb_device **list, int unref) {
    if (!list) return;
    if (unref)
        for (libusb_device **p = list; *p; p++) dev_unref(*p);
    free(list);
}

libusb_device *libusb_ref_device(libusb_device *d) {
    pthread_mutex_lock(&g_mu);
    d->refs++;
    pthread_mutex_unlock(&g_mu);
    return d;
}

void libusb_unref_device(libusb_device *d) { dev_unref(d); }

uint8_t libusb_get_bus_number(libusb_device *d) { (void)d; return 1; }
uint8_t libusb_get_device_address(libusb_device *d) { return d->address; }
uint8_t libusb_get_port_number(libusb_device *d) { (void)d; return 1; }
int libusb_get_device_speed(libusb_device *d) { (void)d; return LIBUSB_SPEED_HIGH; }

int libusb_get_device_descriptor(libusb_device *d, struct libusb_device_descriptor *desc) {
    *desc = d->desc;
    return 0;
}

int libusb_get_max_packet_size(libusb_device *d, unsigned char ep) {
    (void)d;
    return ep & 0x7f ? 512 : 64;
}

/* Parse one raw configuration descriptor into libusb's structures. */
static int parse_config(const uint8_t *raw, int len, struct libusb_config_descriptor **out) {
    if (len < 9) return LIBUSB_ERROR_IO;
    struct libusb_config_descriptor *c = calloc(1, sizeof *c);
    if (!c) return LIBUSB_ERROR_NO_MEM;
    c->bLength = raw[0];
    c->bDescriptorType = raw[1];
    c->wTotalLength = (uint16_t)(raw[2] | raw[3] << 8);
    c->bNumInterfaces = raw[4];
    c->bConfigurationValue = raw[5];
    c->iConfiguration = raw[6];
    c->bmAttributes = raw[7];
    c->MaxPower = raw[8];
    struct libusb_interface *ifs = calloc(c->bNumInterfaces ? c->bNumInterfaces : 1, sizeof *ifs);
    c->interface = ifs;
    struct libusb_interface_descriptor *cur = NULL;
    for (int p = raw[0]; p + 2 <= len && raw[p] >= 2; p += raw[p]) {
        const uint8_t *q = raw + p;
        if (q[1] == LIBUSB_DT_INTERFACE && q[0] >= 9) {
            int n = q[2];
            if (n >= c->bNumInterfaces) continue;
            struct libusb_interface *i = &ifs[n];
            struct libusb_interface_descriptor *a = realloc((void *)i->altsetting, (i->num_altsetting + 1) * sizeof *a);
            if (!a) continue;
            i->altsetting = a;
            cur = &a[i->num_altsetting++];
            memset(cur, 0, sizeof *cur);
            cur->bLength = q[0];
            cur->bDescriptorType = q[1];
            cur->bInterfaceNumber = q[2];
            cur->bAlternateSetting = q[3];
            cur->bNumEndpoints = 0;
            cur->bInterfaceClass = q[5];
            cur->bInterfaceSubClass = q[6];
            cur->bInterfaceProtocol = q[7];
            cur->iInterface = q[8];
        } else if (q[1] == LIBUSB_DT_ENDPOINT && q[0] >= 7 && cur) {
            struct libusb_endpoint_descriptor *e = realloc((void *)cur->endpoint, (cur->bNumEndpoints + 1) * sizeof *e);
            if (!e) continue;
            cur->endpoint = e;
            struct libusb_endpoint_descriptor *x = &e[cur->bNumEndpoints++];
            memset(x, 0, sizeof *x);
            x->bLength = q[0];
            x->bDescriptorType = q[1];
            x->bEndpointAddress = q[2];
            x->bmAttributes = q[3];
            x->wMaxPacketSize = (uint16_t)(q[4] | q[5] << 8);
            x->bInterval = q[6];
        }
    }
    *out = c;
    return 0;
}

int libusb_get_config_descriptor(libusb_device *d, uint8_t index, struct libusb_config_descriptor **c) {
    if (index >= 8 || !d->configs[index]) return LIBUSB_ERROR_NOT_FOUND;
    return parse_config(d->configs[index], d->config_len[index], c);
}

int libusb_get_config_descriptor_by_value(libusb_device *d, uint8_t value, struct libusb_config_descriptor **c) {
    for (int i = 0; i < 8; i++)
        if (d->configs[i] && d->config_len[i] >= 6 && d->configs[i][5] == value)
            return parse_config(d->configs[i], d->config_len[i], c);
    return LIBUSB_ERROR_NOT_FOUND;
}

int libusb_get_active_config_descriptor(libusb_device *d, struct libusb_config_descriptor **c) {
    return libusb_get_config_descriptor(d, 0, c);
}

void libusb_free_config_descriptor(struct libusb_config_descriptor *c) {
    if (!c) return;
    for (int i = 0; i < c->bNumInterfaces; i++) {
        const struct libusb_interface *f = &c->interface[i];
        for (int a = 0; a < f->num_altsetting; a++) free((void *)f->altsetting[a].endpoint);
        free((void *)f->altsetting);
    }
    free((void *)c->interface);
    free(c);
}

static int g_handles_open, g_handles_total, g_hotplug_live;
int hv_libusb_open_handles(void) { return __atomic_load_n(&g_handles_open, __ATOMIC_SEQ_CST); }
int hv_libusb_handles_opened_total(void) { return __atomic_load_n(&g_handles_total, __ATOMIC_SEQ_CST); }
int hv_libusb_hotplug_live(void) { return __atomic_load_n(&g_hotplug_live, __ATOMIC_SEQ_CST); }

int libusb_open(libusb_device *d, libusb_device_handle **h) {
    if (d->gone) return LIBUSB_ERROR_NO_DEVICE;
    libusb_device_handle *x = calloc(1, sizeof *x);
    if (!x) return LIBUSB_ERROR_NO_MEM;
    x->dev = libusb_ref_device(d);
    x->config = d->configs[0] && d->config_len[0] >= 6 ? d->configs[0][5] : 1;
    *h = x;
    __atomic_add_fetch(&g_handles_open, 1, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_handles_total, 1, __ATOMIC_SEQ_CST);
    return 0;
}

void libusb_close(libusb_device_handle *h) {
    if (!h) return;
    __atomic_sub_fetch(&g_handles_open, 1, __ATOMIC_SEQ_CST);
    dev_unref(h->dev);
    free(h);
}

libusb_device *libusb_get_device(libusb_device_handle *h) { return h->dev; }

int libusb_get_configuration(libusb_device_handle *h, int *config) {
    uint8_t v = 0;
    int r = libusb_control_transfer(h, 0x80, LIBUSB_REQUEST_GET_CONFIGURATION, 0, 0, &v, 1, 2000);
    if (r == 1) h->config = v;
    *config = h->config;
    return 0;
}

int libusb_set_configuration(libusb_device_handle *h, int config) {
    int r = libusb_control_transfer(h, 0x00, LIBUSB_REQUEST_SET_CONFIGURATION, (uint16_t)config, 0, NULL, 0, 2000);
    if (r < 0) return r;
    h->config = config;
    return 0;
}

int libusb_claim_interface(libusb_device_handle *h, int i) { (void)h, (void)i; return 0; }
int libusb_release_interface(libusb_device_handle *h, int i) { (void)h, (void)i; return 0; }
int libusb_kernel_driver_active(libusb_device_handle *h, int i) { (void)h, (void)i; return 0; }
int libusb_detach_kernel_driver(libusb_device_handle *h, int i) { (void)h, (void)i; return 0; }

int libusb_set_interface_alt_setting(libusb_device_handle *h, int i, int alt) {
    int r = libusb_control_transfer(h, 0x01, LIBUSB_REQUEST_SET_INTERFACE, (uint16_t)alt, (uint16_t)i, NULL, 0, 2000);
    return r < 0 ? r : 0;
}

int libusb_clear_halt(libusb_device_handle *h, unsigned char ep) {
    int r = libusb_control_transfer(h, 0x02, LIBUSB_REQUEST_CLEAR_FEATURE, 0, ep, NULL, 0, 2000);
    return r < 0 ? r : 0;
}

int libusb_reset_device(libusb_device_handle *h) {
    (void)h;
    return hv_usb_reset(g_usb, 2000) == 0 ? 0 : LIBUSB_ERROR_NOT_FOUND;
}

int libusb_get_string_descriptor_ascii(libusb_device_handle *h, uint8_t idx, unsigned char *data, int length) {
    uint8_t buf[256];
    if (!idx) return LIBUSB_ERROR_INVALID_PARAM;
    int r = libusb_control_transfer(h, 0x80, LIBUSB_REQUEST_GET_DESCRIPTOR, (uint16_t)(LIBUSB_DT_STRING << 8 | idx),
                                    0x409, buf, 255, 2000);
    if (r < 2) return r < 0 ? r : LIBUSB_ERROR_IO;
    int k = 0;
    for (int i = 2; i + 1 < r && k < length - 1; i += 2) data[k++] = buf[i + 1] ? '?' : buf[i];
    data[k] = 0;
    return k;
}

int libusb_hotplug_register_callback(libusb_context *ctx, int events, int flags, int vendor, int product,
                                     int dev_class, libusb_hotplug_callback_fn cb, void *user,
                                     libusb_hotplug_callback_handle *handle) {
    (void)ctx, (void)vendor, (void)product, (void)dev_class;
    Hotplug *h = calloc(1, sizeof *h);
    if (!h) return LIBUSB_ERROR_NO_MEM;
    h->events = events;
    h->cb = cb;
    h->user = user;
    pthread_mutex_lock(&g_mu);
    h->handle = g_hotplug_next++;
    h->next = g_hotplug;
    g_hotplug = h;
    __atomic_add_fetch(&g_hotplug_live, 1, __ATOMIC_SEQ_CST);
    struct libusb_device *now = g_dev;
    if (now) now->refs++;
    pthread_mutex_unlock(&g_mu);
    if (handle) *handle = h->handle;
    if ((flags & LIBUSB_HOTPLUG_ENUMERATE) && now && (events & LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED))
        cb(ctx, now, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED, user);
    if (now) dev_unref(now);
    return 0;
}

void libusb_hotplug_deregister_callback(libusb_context *ctx, libusb_hotplug_callback_handle handle) {
    (void)ctx;
    pthread_mutex_lock(&g_mu);
    for (Hotplug **p = &g_hotplug; *p; p = &(*p)->next)
        if ((*p)->handle == handle) {
            Hotplug *h = *p;
            *p = h->next;
            free(h);
            __atomic_sub_fetch(&g_hotplug_live, 1, __ATOMIC_SEQ_CST);
            break;
        }
    pthread_mutex_unlock(&g_mu);
}
