#ifndef HENGEVM_NET_SLIRP_H
#define HENGEVM_NET_SLIRP_H

#include "machine.h"
#include "virtio_net.h"
#include "net_status.h"
#include <stddef.h>

/* Before hv_net_attach: the Unix socket behind the guest's 10.0.2.4:80 (share.c). */
void hv_net_set_share_socket(const char *path);
/* User-mode NAT for the guest's virtio-net (see net_slirp.c). Returns 0 on success. */
int hv_net_attach(HvMachine *m, HvVirtioNet *n);
/* VM stop, after the CPU threads are joined: end the network thread and free libslirp. 0 ok / nothing attached, -1 the thread did not end (nothing freed). Safe to call twice. */
int hv_net_detach(void);
/* CPU thread, from the board's tick: hand frames for the guest to the device. */
void hv_net_poll(void);

extern uint64_t hv_net_tx_frames, hv_net_rx_frames;
extern uint64_t hv_net_tx_bytes, hv_net_rx_bytes;   /* see net_slirp.c */
/* Honest guest-network status (host/net_status.h): OFF / REQUESTED / ATTACH_OK / ATTACH_FAILED(reason) plus the DHCP/DNS/TCP/TLS stages the host saw. vm.c sets OFF/REQUESTED (and FAILED when the board has no
   device); hv_net_attach sets ATTACH_OK or ATTACH_FAILED. Works in every build (stubs_portable.c keeps its own copy). hv_net_status_line() writes "g7-net-status: ..." (no newline). */
void hv_net_status_set(int state, const char *reason);
int hv_net_state(void);
int hv_net_status_line_get(char *buf, size_t cap);
/* 1 when the guest network is attached (the counters are live), 0 in a build without it. */
int hv_net_counters_live(void);

#endif
