/* The guest's network: user-mode NAT through libslirp (as QEMU's -netdev user),
   so it needs no root and no entitlement. 10.0.2.0/24: the host is 10.0.2.2,
   DNS 10.0.2.3, the guest gets 10.0.2.15 by DHCP. DNS over UDP is answered through the
   host's own resolver (dns_proxy.c), not libslirp's choice of name server.

   libslirp is not thread-safe, so it lives on one thread with its sockets and
   timers. Frames the guest sends are queued to it (and the thread woken through
   a pipe); frames for the guest are queued the other way and handed to the
   virtio-net device on the CPU thread (hv_net_poll), which may only take them
   when the guest has posted receive buffers. */
#include "net_slirp.h"
#include "dns_proxy.h"
#include "share.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <libslirp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <stdatomic.h>

#define QUEUE 512
#define MAX_FRAME 65550
#define MAX_TIMERS 64
#define MAX_POLL 1024

typedef struct Frame {
    uint32_t len;
    uint8_t *data;
} Frame;

typedef struct Queue {
    Frame f[QUEUE];
    uint32_t head, tail;
    pthread_mutex_t mu;
} Queue;

typedef struct Timer {
    int used;
    SlirpTimerId id;
    void *cb_opaque;
    int64_t expire_ms; /* -1: not armed */
} Timer;

static Slirp *slirp;
static HvVirtioNet *net;
static HvMachine *machine;
static Queue to_guest, to_host;
static int wake_pipe[2];
static Timer timers[MAX_TIMERS];
static struct pollfd pfds[MAX_POLL];
static int npfd;
static pthread_t net_tid;
static _Atomic int net_stop, net_ended, net_detached, net_thread_live;   /* hv_net_detach: ask the thread to end / it has ended / the backend is retired */
uint64_t hv_net_tx_frames, hv_net_rx_frames;
/* g7 perf (host/g7_perf.h): bytes at the same boundary the frame counters are taken at. tx = what the guest's virtio-net handed to the host (Ethernet frame bytes as given to transmit(), without the
   12-byte virtio-net header; frames the DNS proxy answers or that did not fit the queue are counted too: they crossed the boundary), rx = what was actually delivered into the guest's receive buffers
   (hv_virtio_net_receive returned success). Relaxed atomic adds (the frame counters are bumped the same way), read by the perf sampler. */
uint64_t hv_net_tx_bytes, hv_net_rx_bytes;
/* 1 once hv_net_attach() has succeeded: the counters above are then live (the non-network build links stubs_portable.c, where this is always 0). */
int hv_net_counters_live(void) { return __atomic_load_n(&net, __ATOMIC_RELAXED) != NULL; }

static HvNetStatus g_status = {.share_route = -1};   /* host/net_status.h */
void hv_net_status_set(int state, const char *reason) { hv_net_status_store(&g_status, state, reason); }
int hv_net_state(void) { return __atomic_load_n(&g_status.state, __ATOMIC_ACQUIRE); }
int hv_net_status_line_get(char *buf, size_t cap) { return hv_net_status_line(&g_status, buf, cap); }

static char share_socket[256];

void hv_net_set_share_socket(const char *path) {
    snprintf(share_socket, sizeof share_socket, "%s", path ? path : "");
}

static int push(Queue *q, const uint8_t *data, uint32_t len) {
    pthread_mutex_lock(&q->mu);
    int ok = q->tail - q->head < QUEUE;
    if (ok) {
        Frame *f = &q->f[q->tail % QUEUE];
        f->data = malloc(len);
        memcpy(f->data, data, len);
        f->len = len;
        q->tail++;
    }
    pthread_mutex_unlock(&q->mu);
    return ok;
}

/* HV_NET_LOG: one line per frame (ethertype, IP protocol, ports). */
static void log_frame(const char *dir, const uint8_t *p, uint32_t len) {
    static int on = -1;
    if (on < 0) on = getenv("HV_NET_LOG") != NULL;
    if (!on || len < 14) return;
    unsigned et = p[12] << 8 | p[13];
    if (et == 0x0800 && len >= 34) {
        unsigned ihl = (p[14] & 15) * 4, proto = p[23];
        unsigned sp = 0, dp = 0;
        if ((proto == 6 || proto == 17) && len >= 14 + ihl + 4) {
            sp = p[14 + ihl] << 8 | p[15 + ihl];
            dp = p[16 + ihl] << 8 | p[17 + ihl];
        }
        fprintf(stderr, "net %s ipv4 %u.%u.%u.%u:%u -> %u.%u.%u.%u:%u proto %u len %u\n", dir, p[26], p[27], p[28],
                p[29], sp, p[30], p[31], p[32], p[33], dp, proto, len);
    } else {
        fprintf(stderr, "net %s ethertype %#06x len %u\n", dir, et, len);
    }
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- slirp callbacks (all on the network thread) ---- */

static slirp_ssize_t send_packet(const void *buf, size_t len, void *opaque) {
    (void)opaque;
    if (len > MAX_FRAME) return (slirp_ssize_t)len;
    log_frame("rx", buf, (uint32_t)len);
    hv_net_status_frame(&g_status, 1, buf, (uint32_t)len);
    if (!push(&to_guest, buf, (uint32_t)len)) HVNS_ADD(g_status.rx_qdrop); else hv_machine_wake(machine);
    return (slirp_ssize_t)len;
}

static void guest_error(const char *msg, void *opaque) {
    (void)opaque;
    fprintf(stderr, "hengevm: net: %s\n", msg);
}

static int64_t clock_get_ns(void *opaque) {
    (void)opaque;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static void *timer_new_opaque(SlirpTimerId id, void *cb_opaque, void *opaque) {
    (void)opaque;
    for (int i = 0; i < MAX_TIMERS; i++)
        if (!timers[i].used) {
            timers[i] = (Timer){1, id, cb_opaque, -1};
            return &timers[i];
        }
    return NULL;
}

static void timer_free(void *timer, void *opaque) {
    (void)opaque;
    if (timer) ((Timer *)timer)->used = 0;
}

static void timer_mod(void *timer, int64_t expire_ms, void *opaque) {
    (void)opaque;
    if (timer) ((Timer *)timer)->expire_ms = expire_ms;
}

static void register_poll_socket(slirp_os_socket fd, void *opaque) {
    (void)fd, (void)opaque;
}

static void unregister_poll_socket(slirp_os_socket fd, void *opaque) {
    (void)fd, (void)opaque;
}

static void notify(void *opaque) {
    (void)opaque;
    char c = 0;
    (void)!write(wake_pipe[1], &c, 1);
}

static int add_poll(slirp_os_socket fd, int events, void *opaque) {
    (void)opaque;
    if (npfd == MAX_POLL) return -1;
    short ev = 0;
    if (events & SLIRP_POLL_IN) ev |= POLLIN;
    if (events & SLIRP_POLL_OUT) ev |= POLLOUT;
    if (events & SLIRP_POLL_PRI) ev |= POLLPRI;
    pfds[npfd] = (struct pollfd){fd, ev, 0};
    return npfd++;
}

static int get_revents(int idx, void *opaque) {
    (void)opaque;
    short r = pfds[idx].revents;
    int ev = 0;
    if (r & POLLIN) ev |= SLIRP_POLL_IN;
    if (r & POLLOUT) ev |= SLIRP_POLL_OUT;
    if (r & POLLPRI) ev |= SLIRP_POLL_PRI;
    if (r & POLLERR) ev |= SLIRP_POLL_ERR;
    if (r & POLLHUP) ev |= SLIRP_POLL_HUP;
    return ev;
}

static const SlirpCb callbacks = {
    .send_packet = send_packet,
    .guest_error = guest_error,
    .clock_get_ns = clock_get_ns,
    .timer_free = timer_free,
    .timer_mod = timer_mod,
    .notify = notify,
    .timer_new_opaque = timer_new_opaque,
    .register_poll_socket = register_poll_socket,
    .unregister_poll_socket = unregister_poll_socket,
};

/* ---- the network thread ---- */

static void *net_thread(void *unused) {
    (void)unused;
    for (;;) {
        if (atomic_load(&net_stop)) break;
        uint32_t timeout = 1000;
        int64_t now = now_ms();
        for (int i = 0; i < MAX_TIMERS; i++)
            if (timers[i].used && timers[i].expire_ms >= 0) {
                int64_t left = timers[i].expire_ms - now;
                if (left < 0) left = 0;
                if ((uint64_t)left < timeout) timeout = (uint32_t)left;
            }
        npfd = 0;
        pfds[npfd++] = (struct pollfd){wake_pipe[0], POLLIN, 0};
        slirp_pollfds_fill_socket(slirp, &timeout, add_poll, NULL);
        int r = poll(pfds, (nfds_t)npfd, (int)timeout);
        if (atomic_load(&net_stop)) break;
        if (pfds[0].revents & POLLIN) {
            char buf[64];
            while (read(wake_pipe[0], buf, sizeof buf) > 0) {}
        }
        slirp_pollfds_poll(slirp, r < 0, get_revents, NULL);
        now = now_ms();
        for (int i = 0; i < MAX_TIMERS; i++)
            if (timers[i].used && timers[i].expire_ms >= 0 && timers[i].expire_ms <= now) {
                timers[i].expire_ms = -1;
                slirp_handle_timer(slirp, timers[i].id, timers[i].cb_opaque);
            }
        /* What the guest sent since. */
        for (;;) {
            pthread_mutex_lock(&to_host.mu);
            Frame f = {0, NULL};
            if (to_host.head != to_host.tail) f = to_host.f[to_host.head++ % QUEUE];
            pthread_mutex_unlock(&to_host.mu);
            if (!f.data) break;
            slirp_input(slirp, f.data, (int)f.len);
            free(f.data);
        }
    }
    atomic_store(&net_ended, 1);
    return NULL;
}

/* A DNS lookup's thread (dns_proxy.c): its answer for the guest, or the query back for libslirp. */
static void dns_send(const uint8_t *frame, uint32_t len, int guest) {
    if (atomic_load(&net_detached)) return;   /* a lookup that ends after the stop: nothing is queued and the (kept-open) wake pipe is not written */
    if (guest) {
        log_frame("rx dns", frame, len);
        hv_net_status_frame(&g_status, 1, frame, len);
        if (push(&to_guest, frame, len)) hv_machine_wake(machine);
        else HVNS_ADD(g_status.rx_qdrop);
    } else if (push(&to_host, frame, len)) {
        char c = 0;
        (void)!write(wake_pipe[1], &c, 1);
    } else HVNS_ADD(g_status.tx_qdrop);
}

/* CPU thread: the guest sent a frame. */
static void transmit(void *opaque, const uint8_t *frame, uint32_t len) {
    (void)opaque;
    if (atomic_load(&net_detached)) return;
    __atomic_fetch_add(&hv_net_tx_frames, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&hv_net_tx_bytes, len, __ATOMIC_RELAXED);
    log_frame("tx", frame, len);
    hv_net_status_frame(&g_status, 0, frame, len);
    if (hv_dns_proxy_take(frame, len, dns_send)) return;
    if (push(&to_host, frame, len)) {
        char c = 0;
        (void)!write(wake_pipe[1], &c, 1);
    } else HVNS_ADD(g_status.tx_qdrop);
}

void hv_net_poll(void) {
    if (!net || atomic_load(&net_detached)) return;
    for (;;) {
        pthread_mutex_lock(&to_guest.mu);
        Frame f = {0, NULL};
        if (to_guest.head != to_guest.tail) f = to_guest.f[to_guest.head % QUEUE];
        pthread_mutex_unlock(&to_guest.mu);
        if (!f.data) return;
        if (!hv_virtio_net_receive(net, f.data, f.len)) { HVNS_ADD(g_status.rx_nobuf); return; } /* no buffer posted yet: try again later (counted: a long run = guest RX starved) */
        __atomic_store_n(&g_status.rx_dev_drop, net->rx_dropped, __ATOMIC_RELAXED);   /* too-small-buffer drops: a plain read of the device's own counter */
        __atomic_fetch_add(&hv_net_rx_frames, 1, __ATOMIC_RELAXED);
        __atomic_fetch_add(&hv_net_rx_bytes, f.len, __ATOMIC_RELAXED);
        pthread_mutex_lock(&to_guest.mu);
        to_guest.head++;
        pthread_mutex_unlock(&to_guest.mu);
        free(f.data);
    }
}

/* A failed attach is recorded with its reason and leaves nothing behind: no half-installed transmit hook, no open pipe, `net` still NULL (hv_net_counters_live() stays 0). */
static int attach_fail(const char *reason) {
    fprintf(stderr, "hengevm: net: attach failed: %s\n", reason);
    hv_net_status_set(HV_NET_ATTACH_FAILED, reason);
    return -1;
}

int hv_net_attach(HvMachine *m, HvVirtioNet *n) {
    if (hv_net_state() == HV_NET_ATTACH_OK) return 0;   /* already attached: one libslirp per process */
    if (!n) return attach_fail("no_virtio_net_device");
    machine = m;
    pthread_mutex_init(&to_guest.mu, NULL);
    pthread_mutex_init(&to_host.mu, NULL);
    if (pipe(wake_pipe) != 0) return attach_fail("wake_pipe_failed");
    fcntl(wake_pipe[0], F_SETFL, O_NONBLOCK);
    fcntl(wake_pipe[1], F_SETFL, O_NONBLOCK);
    SlirpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.version = 6; /* below 6 it calls the old register_poll_fd, which we leave unset */
    cfg.in_enabled = true;
    inet_pton(AF_INET, "10.0.2.0", &cfg.vnetwork);
    inet_pton(AF_INET, "255.255.255.0", &cfg.vnetmask);
    inet_pton(AF_INET, "10.0.2.2", &cfg.vhost);
    inet_pton(AF_INET, "10.0.2.15", &cfg.vdhcp_start);
    inet_pton(AF_INET, "10.0.2.3", &cfg.vnameserver);
    cfg.vhostname = "hengevm";
    cfg.if_mtu = 1500;
    cfg.if_mru = 1500;
#ifdef HV_NET_NO_FWD
    /* The guest-network runner (Android): 10.0.2.2 must NOT reach the phone's own loopback (127.0.0.0/8: other apps' local servers, adbd, debug ports). The shared-folder route below is a
       unix socket at 10.0.2.4 and is not affected. Every other build keeps libslirp's default (10.0.2.2 = the host's loopback, which the Mac/iOS debugging forward relies on). */
    cfg.disable_host_loopback = true;
#endif
    slirp = slirp_new(&cfg, &callbacks, NULL);
    if (!slirp) { close(wake_pipe[0]); close(wake_pipe[1]); return attach_fail("slirp_new_returned_null"); }
#ifndef HV_NET_NO_FWD   /* the clone runner is built with this: no host port forward and no shared-folder route can exist in it */
    if (getenv("HV_NET_FWD")) { /* debugging: "hostport:guestport", from this Mac's loopback into the guest */
        int hp, gp;
        struct in_addr h, g;
        if (sscanf(getenv("HV_NET_FWD"), "%d:%d", &hp, &gp) == 2) {
            inet_pton(AF_INET, "127.0.0.1", &h);
            inet_pton(AF_INET, "10.0.2.15", &g);
            if (slirp_add_hostfwd(slirp, 0, h, hp, g, gp) != 0) fprintf(stderr, "hengevm: no forward for port %d\n", hp);
        }
    }
    if (share_socket[0]) { /* 10.0.2.4:80 is the shared folder and clipboard: see share.c */
        struct in_addr addr;
        inet_pton(AF_INET, HV_SHARE_ADDR, &addr);
        if (slirp_add_unix(slirp, share_socket, &addr, 80) != 0) { fprintf(stderr, "hengevm: net: no route to the shared folder\n"); g_status.share_route = 0; }
        else g_status.share_route = 1;
    }
#endif
    atomic_store(&net_stop, 0); atomic_store(&net_ended, 0); atomic_store(&net_detached, 0);
    int perr = pthread_create(&net_tid, NULL, net_thread, NULL);
    if (perr != 0) {   /* was ignored: a machine without its network thread was reported as attached */
        slirp_cleanup(slirp); slirp = NULL;
        close(wake_pipe[0]); close(wake_pipe[1]);
        return attach_fail("net_thread_create_failed");
    }
    atomic_store(&net_thread_live, 1);
    hv_dns_proxy_start();
    net = n;
    n->transmit = transmit;
    hv_net_status_set(HV_NET_ATTACH_OK, "");
    return 0;
}

/* VM stop (hv_vm_quiesce, after every CPU thread has been joined): end the network thread and release libslirp, so no host socket is serviced and no thread runs into process exit.
   The thread is joined with a bound (5 s); one that did not end is left alone and libslirp is NOT freed under it (returns -1). The wake pipe stays open on purpose: a DNS lookup thread
   (detached, bounded by its own timeout) may still call dns_send, which is gated by net_detached and never writes. Frames still queued are dropped. 0 when nothing was attached or all is released. */
int hv_net_detach(void) {
    if (!atomic_load(&net_thread_live)) return 0;
    atomic_store(&net_detached, 1);
    if (hv_dns_proxy_stop(1500) != 0) fprintf(stderr, "hengevm: dns: a lookup was still running after 1500 ms; it sends nothing and ends by itself\n");
    atomic_store(&net_stop, 1);
    { char c = 0; (void)!write(wake_pipe[1], &c, 1); }
    for (int waited = 0; !atomic_load(&net_ended); waited++) {
        if (waited >= 5000) { fprintf(stderr, "hengevm: net: the network thread did not end within 5000 ms; libslirp left as it is\n"); pthread_detach(net_tid); atomic_store(&net_thread_live, 0); return -1; }
        usleep(1000);
    }
    pthread_join(net_tid, NULL);
    atomic_store(&net_thread_live, 0);
    slirp_cleanup(slirp); slirp = NULL;
    for (int i = 0; i < MAX_TIMERS; i++) timers[i].used = 0;
    Queue *qs[2] = {&to_guest, &to_host};
    for (int k = 0; k < 2; k++) {
        pthread_mutex_lock(&qs[k]->mu);
        while (qs[k]->head != qs[k]->tail) free(qs[k]->f[qs[k]->head++ % QUEUE].data);
        pthread_mutex_unlock(&qs[k]->mu);
    }
    if (net) net->transmit = NULL;
    return 0;
}
