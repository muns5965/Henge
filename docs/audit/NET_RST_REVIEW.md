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
`rst_rx= rst_rx_ack= rst_tx= rx_qdrop= tx_qdrop= rst_top=ip:rport/gport*count,...` (see "Follow-up" below for the corrected meaning of `rst_top`).
Remote IPs appear in the line (they already appear in HV_NET_LOG output); share logs knowing that.

## Next device run must show
- the final `g7-net-status` line (and one around the late stall, ~420 s) so rst_top, rx_qdrop and rst_tx can be compared at both times;
- whether rst_top entries are few (dead connections) or the table fills with one growing count.
Not logged yet: device-side `rx_dropped` and per-connection RST timing; add only if rx_qdrop and rst_top do not settle it.

## Follow-up: what `rst_top` is, and the new counters
The first version of `rst_top` recorded the **first 4 distinct connections seen** (first seen, NOT top by count). If a mass of RSTs went to later connections, the line could not say so.
Now (bounded, atomics, no lock): the table tracks the **first 64** distinct connections that got an RST; the line prints
- `rst_conns=N` distinct connections tracked (`64+` = the table is full);
- `rst_untracked=N` RST frames of connections beyond the table (`rst_rx` = tracked sum + `rst_untracked`);
- `rst_top=` the 4 tracked connections with the **most** RST frames (ties in first-seen order). It is "top among the first 64 seen", not among all connections;
- `rx_dev_drop=N` the virtio-net device's own `rx_dropped` (frame larger than the posted guest receive buffer; the frame is dropped but still counted as delivered in `rx_frames`), sampled in `hv_net_poll`;
- `rx_nobuf=N` poll rounds that found a queued frame but no receive buffer posted by the guest (the frame stays queued; many of these = guest RX starved, and the 512-slot queue then fills -> `rx_qdrop`).
These are counters only. They do not change behaviour and are not a fix.

## Why ~134k RST frames can happen (source reading; 03:07 run numbers UNVERIFIED, raw log not read by this agent)
Device lock facts, from source: `hv_net_poll` runs inside `tick_locked` (devices/vmapple.c) on CPU 0, i.e. under the device lock; guest virtio-net queue notifies (TX) are MMIO writes taken under the same device lock (`hv_dev_lock_cls` in core/machine.c). The GPU doorbell work also runs under that lock. So while a GPU doorbell/write-back holds it (reported 602 s total, max 278 ms, vCPU waits 400 s, virtio 114 s), RX delivery stops and TX notifies wait; delivery resumes only in later ticks, and only if the guest has posted receive buffers.

Hypotheses, most to least consistent with "134k RST frames, 43 SYN, frame counters frozen from ~812 s while the CPU runs":
1. A dead (closed/unknown to libslirp) connection that the guest keeps sending to; every segment is answered with RST|ACK (assumed libslirp behaviour). Few connections, huge counts. Proof: `rst_conns` small, `rst_top` leader count ~ `rst_rx`, `rst_untracked`=0, `rst_rx_ack` close to `rst_rx`.
2. The guest's TCP retransmits after frames were lost on the host side (queue full `rx_qdrop`, or too-small buffer `rx_dev_drop`) or after long lock stalls, then libslirp resets what it already closed. Proof: `rx_qdrop`/`rx_dev_drop`/`rx_nobuf` growing before the RST burst.
3. Guest RX starvation: the guest stops posting receive buffers (stalled driver or the frozen state after ~812 s). Then `hv_virtio_net_receive` returns 0 forever, `to_guest` fills, frames freeze. That matches "frame counters stop at ~812 s" and is not a cause of the RSTs themselves. Proof: `rx_nobuf` rising while `rx_frames` is flat.
4. Host socket errors/timeouts (Wi-Fi roam, sleeping network): a burst of resets for many connections. Proof: `rst_conns` large and `rst_untracked` > 0; unlikely with only 43 SYN.
5. A libslirp defect: not supported by anything here; not claimed.
Frozen frame counters after ~812 s (CPU still executing, guest black) point at the guest not servicing the NIC, not at a host network stall; the counters above separate that from queue starvation.

## Next run must log
The final `g7-net-status` line plus one near the first display stall (~50 s) and one before the second (~800 s): `rst_conns`, `rst_untracked`, `rst_top` leader count vs `rst_rx`, `rx_qdrop`, `rx_dev_drop`, `rx_nobuf`, `rst_tx`.

## Reproduction and source reading (libslirp 4.9.1, the pinned version)

Source read: tcp_input.c `dropwithreset`, tcp_subr.c `tcp_respond`/`tcp_drop`, socket.c `soread`. Every RST toward the guest comes from one of:
- a segment for a connection that has no socket (`so == NULL`, not a pure SYN) - one RST **per segment**, no rate limit;
- a segment on a socket in LISTEN with ACK set, a SYN inside an established window, data after the host side closed (`SS_NOFDREF`), a bad ACK in SYN_RECEIVED - one RST each, and the socket is then closed (so later segments fall into the first case);
- a host-side socket error (ECONNRESET/ECONNREFUSED/EPIPE/ENOTCONN) in `soread` -> `tcp_drop` -> one RST, socket closed.
Nothing in slirp limits the repeats: a guest that keeps sending on a vanished connection draws one RST per segment.

`tests/test_slirp_rst.c` (run by `tools/slirp-net-test.sh`, host libslirp 4.7.0; the code paths above are the same in 4.9.1) shows it: a host peer resets an established connection (1 RST toward the guest), then the guest sends 500 segments -> 500 RSTs (1:1), and the same when every frame toward the guest is dropped (the guest never sees any RST). The RST has valid IP/TCP checksums. So a mass of RSTs needs a guest that keeps sending thousands of segments to connections slirp has already closed; it does not need any slirp malfunction.

What this does NOT show: why the guest kept sending (it never received/accepted the RST, or the sender is not a normal TCP). Not reproduced and no defect found in our code: `hv_net_poll`/`hv_virtio_net_receive` keep a frame queued until an RX buffer is posted; the only silent loss paths are the 512-frame guest-bound queue being full (`rx_qdrop`) and a too-small posted buffer (`rx_dev_drop`). Both counters exist and need a device run to read. The raw 134,477-RST run was not available to this review.
