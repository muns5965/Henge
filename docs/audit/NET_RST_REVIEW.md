# TCP RST counter review (source only)

Scope: source reading of `host/net_status.h`, `host/net_slirp.c`, `devices/virtio_net.c`. No device data was available; the Y700 run numbers
(tcp_syn 62, tcp_synack 60, tls_ch 49, tls_sh 48, tcp_rst 2552, dns_q 52 / dns_ok 27) are as reported by an outside analysis and unverified here.
libslirp's own source is not in this tree; statements about its behaviour are from its design and marked "assumed".

## What `tcp_rst` counted (before this change)
- Only frames FOR the guest (direction 1), taken in `send_packet` (libslirp output) before the queue push. Per FRAME, not per connection.
- Any TCP frame with the RST bit: RST and RST|ACK both. A SYN-ACK is tested first and is not counted.
- RSTs the guest SENT were not counted anywhere. Dropped frames (queue full) were counted, since counting precedes the push.
- The stage word `tcp=refused` is derived from "RST seen and no SYN-ACK"; it is a label, not proof of a refused connection.
- Only Ethernet+IPv4 is classified. IPv6 is not enabled in the libslirp config (no in6), so nothing is lost there.

## What 2552 can and cannot mean
- Can mean: libslirp reset connections it no longer has (host socket error/close/timeout, or its own drop) and kept answering the guest's later segments with RST|ACK. One dead connection the guest keeps talking to yields many RSTs, so 2552 frames against 62 SYNs does not imply 2552 connections (ratio ~41 frames per SYN).
- Cannot mean: 2552 refused connections, an Internet-side attack, or a libslirp bug. Per-connection and direction data did not exist.
- Not explained by counters: whether the guest ignored the first RST (e.g. sequence check) and retried.

## Plausible sources, ranked (assumed from libslirp design; none confirmed)
1. Segments for a connection libslirp already closed (host socket reset/timeout or teardown): each later guest segment is answered with RST(|ACK). Matches "many frames, few connections". Check with rst_top.
2. Host socket errors during transfer (connection reset by peer, timeout while the host/Wi-Fi pauses): libslirp drops the connection and sends RST to the guest.
3. Connect failures (refused/unreachable): a handful, not thousands, unless the guest retries quickly.
4. Backpressure: `to_guest` holds 512 frames; `send_packet` drops silently when full (guest RX buffers not posted, vCPU stalled). Dropped data frames make the guest retransmit and can end in slirp-side drop/reset. Previously invisible; now `rx_qdrop`. `hv_virtio_net_receive` also drops a frame that does not fit the posted buffer (`rx_dropped` in the device, not printed).
5. NAT limits: not reachable at these numbers (poll slots 1024, 62 SYNs).

## Change (product commit)
Always-on, bounded, atomics only, no new switches. The existing `g7-net-status` line gains
`rst_rx= rst_rx_ack= rst_tx= rx_qdrop= tx_qdrop= rst_top=ip:rport/gport*count,...` (first 4 distinct connections; "none" if no RST).
Remote IPs appear in the line (they already appear in HV_NET_LOG output); share logs knowing that.

## Next device run must show
- the final `g7-net-status` line (and one around the late stall, ~420 s) so rst_top, rx_qdrop and rst_tx can be compared at both times;
- whether rst_top entries are few (dead connections) or the table fills with one growing count.
Not logged yet: device-side `rx_dropped` and per-connection RST timing; add only if rx_qdrop and rst_top do not settle it.
