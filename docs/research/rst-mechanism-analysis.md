# TCP RST flood on the Y700 Recovery install: mechanism analysis (2026-12-13)

Question: by what mechanism can ~165k RST frames in each direction, over 17 connections, arise during the Recovery install? Scope: existing sources, the real log of the 2026-12-13 02:41:44 run, and a host reproduction. No product code was changed, nothing is blocked, limited or forced. A cause is NOT claimed (section 9).

Labels: **[source-says file:line]**, **[run-log file:line]** (the run's own files), **[host-reproduced]** (tests/test_slirp_rst_loop.c, tools/slirp-net-test.sh), **[unproven]**.

Inputs and limits
- Run: build henge bef1a208 / lagfx dbe3525 (not the latest APK). Files read: `g7_cboot_1797097304876.txt`, `g7_perf_1797097304876/g7_perf.csv` (10 s windows), `g7_lagfx_...txt` (not needed).
- libslirp source: the pinned v4.9.1 could not be fetched (gitlab, GitHub and Debian hosts refused the agent proxy). The code below is **libslirp 4.7.0** (Ubuntu `libslirp_4.7.0.orig.tar.bz2`, same version as the host tests link against). That 4.9.1 behaves identically is **[unproven]**; the 4.9.1 `tcp_input.c` should be read once in CI (`dropwithreset`, section 2).
- Original Henge: `host/net_slirp.c` is available as a scratch copy (`/tmp/up-a3-net_slirp.c`, taken by an earlier study); `devices/virtio_net.c` / `devices/virtio.c` of the original could NOT be fetched (fetch service rate-limited). Section 6 therefore compares only net_slirp.c.
- The guest (macOS Recovery TCP stack) was not read. Statements about what the guest does are inferences from counters.

## 1. What the real counters say [run-log]

Periodic `g7-net-status` lines (cboot) and per-10 s perf rows (`net_tx_frames_d`, `net_rx_frames_d`, bytes):

| t (s) | cboot line | tcp_syn/synack | tls_ch/sh | dns_q/ok | tcp_rst (rx) | rst_tx | rx_nobuf | rst_conns |
|---|---|---|---|---|---|---|---|---|
| 89.7 | 2519 | 10/10 | 8/8 | 19/10 | 0 | **7** | 0 | 0 |
| 118.8 | 3493 | 14/13 | 10/10 | 19/10 | **29,192** (all RST+ACK) | 29,200 | 0 | 1 |
| 149.1 | 4211 | 29/27 | 19/19 | 31/16 | 29,192 | 29,205 | 12 | 1 |
| 179.2 | 4551 | 31/29 | 21/21 | 33/17 | 34,923 | 34,937 | 27 | 2 |
| 209.4 / 239.5 | 4931 / 5626 | 31/29 | 21/21 | 33/17 | 41,077 / 41,077 | 41,092 | 42 | 5 |
| 269.6 | 5969 | 36/34 | 27/26 | 37/19 | 62,340 | 62,357 | 63 | 7 |
| 299.8 | 6309 | 44/42 | 35/34 | 39/20 | 159,782 | 159,806 | 63 | 14 |
| 411.3 | 6933 | 48/46 | 39/37 | 46/24 | 165,074 (RST+ACK 165,068) | 165,096 | 63 | 17 |

Perf rows (frames per 10 s window ending at t; tx = guest to host, rx = host to guest):
- 110-120 s: tx 29,225 frames / 1,587,769 B (54.3 B each = a bare 54-byte TCP RST), rx 29,231 / 1,768,125 B (60.5 B each = a 60-byte padded RST|ACK). Window 100-110 s: 0 frames. So burst 1 is entirely RST traffic, begins after 110 s, and its ~29.2k frames fit in at most 10 s (at least 2.9k/s each way).
- 150-160 s: 5,876 / 6,237. 190-200 s: 6,371 / 7,051. 260-270 s: 24,147. 270-280 s: 45,208 (4.5k/s). 280-290 s: 42,584. 290-300 s: 7,486. 300-310 s: 0. 310-320 s: 5,314. Everything else < 300 frames per window; 420-520 s: 0.
- Display frames published stay at 100 per 10 s in every window including the 45k/10 s ones (perf column `frames_published_d`): the display kept updating during the bursts.

Derived [run-log, arithmetic on the lines above]:
1. Bursts, not a trickle: each burst belongs to one connection (rst_conns 0 to 1 while +29,192; later +5,731, +6,151, +15,120, +25,956, +23,934, +19,626 ...). Burst sizes differ (2 to 29,192), so the end is not a fixed count.
2. `rst_tx` follows `rst_rx` within 8 to 24 at every sample: the guest sent about one RST per RST it received (rx 165,074 / tx 165,096).
3. The RST kind: rx is RST+ACK in 165,068 of 165,074 (6 pure RST). By section 2 slirp answers a segment WITHOUT the ACK flag with RST|ACK and a segment WITH ACK with a pure RST; hence the guest frames that drew the 165,068 RST|ACK carried no ACK flag, i.e. they were bare RSTs (matches 54 bytes per tx frame).
4. The first 7 guest RSTs (by 89.7 s) drew NO RST (rx 0): they hit connections slirp still had (silently closed, section 3). `rst_tx - rst_rx` is 8, 13, 14, 15, 17, 24, 22 at the samples: guest RSTs that were not answered (live socket), plus one chain start per tuple.
5. `rx_nobuf` grew only between ~120 s and ~270 s (0 to 63) and stayed 63 through the 97k-frame burst of 270-300 s; `rx_qdrop`, `tx_qdrop`, `rx_dev_drop` stay 0 throughout. The guest was posting receive buffers and slirp frames were reaching it while the largest burst ran. `rx_nobuf` counts poll observations, not lost frames (frames stay queued: `host/net_slirp.c:293`).
6. Timing against the stalls: first stall begins at 60.7 s, before any RST (tcp_rst 0 until at least 89.7 s, rst_tx 7). Second stall begins at 416.2 s [cboot 6931], about 95 s after the last burst (310-320 s) with network traffic near zero (410-420 s: 0 frames). Input context at that line [cboot 6939-6940]: key_events=60, tablet events=209; the last key-event change was at about 118 s and the last tablet-event change at about 239 s [cboot 3499, 5633], none after. So at the 416 s stall begin neither an RST burst nor an input event was in progress. [run-log; no RST/input link to the 416 s stall is visible, and none is claimed]
7. The bursts follow new connections: SYN count rises in each burst window (10 to 14 around burst 1; 36 to 44 around the 270-300 s burst; 44 to 48 later), and ServerHello (`tls_sh`) counts rise with them; the 17 RST tuples are 17 of 48 SYNs.

## 2. What libslirp emits toward the guest [source-says, 4.7.0 src/]

`src/tcp_input.c`:
- :391-421 `so == NULL` (no socket for the 4-tuple): anything other than a pure SYN goes to `dropwithreset` (:416 and :421; :461 `tp == NULL`).
- **:1364-1374 `dropwithreset` has no "segment is itself an RST" test.** If the segment has ACK: `tcp_respond(... seq=ti_ack, TH_RST)` (pure RST). Else: `tcp_respond(... ack=ti_seq+len, seq=0, TH_RST|TH_ACK)`. There is no rate limit. (BSD's `if (tiflags & TH_RST) goto drop` is absent.)
- Other `dropwithreset` users: LISTEN with ACK (:606), SYN_SENT bad ACK (:729), `cont_conn` after SS_NOFDREF (:766), data after the host side closed (:868-871: `SS_NOFDREF && t_state > CLOSE_WAIT && ti_len`), SYN inside the window (:943-945: `tcp_drop` then reset), SYN_RECEIVED bad ACK (:966, SYN_RECEIVED ACK check at :963-966). After the first such reset the socket is closed, so every later segment is the `so == NULL` case.
- :647-653 connect refused by the host (ECONNREFUSED): `tcp_respond(..., TH_RST|TH_ACK)`. Other connect errors (also EPERM) send ICMP unreachable and no RST (:654-690).
- RST from the guest on an existing socket (:921-935): socket closed, **no reply**; an RST outside the window goes to `dropafterack`, which drops RSTs without a reply (:1352-1358). An RST in LISTEN/SYN_SENT (:603, :768) is dropped.
`src/socket.c:180-243` `soread`: host socket error (ECONNRESET/ECONNREFUSED/EPIPE/ENOTCONN/ECONNABORTED) calls `tcp_drop`; `src/tcp_subr.c` `tcp_drop` sets state CLOSED and `tcp_output` emits one RST|ACK (`tcp_outflags[CLOSED]`), then `tcp_close`.
`src/socket.c:949-1011` with `disable_host_loopback` (our Android build): a guest connection to the host address fails with EPERM, which `tcp_input.c:654-690` answers with ICMP unreachable.

[host-reproduced, S0/Sx] (libslirp 4.7.0, tuple with no socket): guest RST draws exactly one RST|ACK (seq 0, ack = guest seq); guest RST|ACK draws one pure RST (seq = guest ack); guest ACK, data+ACK and FIN|ACK each draw one pure RST; guest FIN draws RST|ACK; an RST on an existing connection closes it and is not answered; a duplicated RST frame costs exactly one extra slirp RST; 20 SYNs to 10.0.2.2 with the loopback block give 0 RST and 20 ICMP.

## 3. Loop or flood? What each side would be reacting to

Observed pairing: ~1 slirp RST|ACK per guest bare RST (section 1, items 2-3).

- **Slirp half [source-says, host-reproduced S0/S1].** Slirp answers every guest RST on a socketless tuple with an RST|ACK, one for one, never ending the exchange itself. Reaction input = the guest's RST. This half alone explains why rx RST|ACK count ~ tx RST count and why rx is RST|ACK, not pure RST.
- **Guest half [unproven].** Something on the guest must keep emitting bare RSTs on the same tuple at 3-4.5k/s. Two shapes fit the counters, and the counters cannot tell them apart:
  - (L) loop: the guest answers each RST|ACK with a bare RST (a stack that treats an RST|ACK like any ACK-bearing segment without a "never answer an RST" rule). Host-reproduced only as a SCRIPTED policy (S1): with that policy the exchange runs indefinitely and 1:1 (3 tuples, 3,000 rounds: 9,003 guest RST, 9,000 slirp RST|ACK, tx-rx = 3 = one chain start per tuple, no pure slirp RST), with a guest that never answers an RST it stops after 1 per tuple. That a real guest has the first behaviour is NOT shown. The observed tx-rx gap of 22 against 17 tuples is consistent with one chain start per tuple, but equally with other readings.
  - (F) guest-driven flood: the guest emits RSTs on its own (a retry or abort loop at socket level) and slirp merely mirrors each. Slirp's response then adds nothing but the reflection.
- **What a burst needs to end [unproven].** In a pure two-party exchange the frames are identical every round (the host test's frames do not change), so nothing inside slirp or our queues ends it. Ending requires a change on the guest side (socket state or timer, a new connection on the tuple) or a lost frame. Lost-frame paths seen at our boundary were all zero or absent: `rx_qdrop`, `tx_qdrop`, `rx_dev_drop` 0; no virtio ring anomaly lines in the cboot log. The exact end condition is not known.
- **Not the cause of the 165k [host-reproduced + run-log].**
  - A guest sending data/ACK on a connection slirp already closed (host peer reset or close, S-a1/a2/a3, S-c1): one **pure** RST per segment, never RST|ACK. The run's rx is 99.996 % RST|ACK, so this is not the dominant source. (The existing comment on `tcp_rst_ack` in `host/net_status.h` says an unknown/closed connection is reset with RST|ACK; that holds only for segments without ACK. Not changed.)
  - Peer reset while slirp's frames never reach the guest, with a retransmitting guest (S-b2): one pure RST per guest retransmission; TCP retransmission backoff bounds this to tens per connection, not 10^4.
  - Loss toward the guest with the connection alive (S-b1/b3): no RST at all; slirp retransmits its own lost data.
  - Frames fed twice (S-d): duplicated SYN while connecting, duplicate SYN on an established connection, duplicated data: no RST; duplicated RST: one extra RST. A doubled frame cannot sustain a flood.
  - Host peer resets (`tcp_drop`): exactly one RST|ACK per connection; 17 connections cannot give 165k.
  - Local-loopback block (`disable_host_loopback`): ICMP, not RST; none of the 17 tuples is the gateway address.
  - Rx starvation (`rx_nobuf`): stayed 63 during the largest burst; frames are kept, not dropped.
- **Counter classification [source-says host/net_status.h:100-117].** rx (dir 1): any TCP frame with the RST bit and without SYN|ACK both set is `tcp_rst`; `tcp_rst_ack` is the subset with ACK; per-frame, so retransmitted or repeated RSTs count each time. tx (dir 0): any RST (bare or RST|ACK) is `rst_tx`; it does not separate the two, so `rst_tx` cannot say whether the guest RSTs carried ACK (the argument in section 1 item 3 is inferred from slirp's answers). Both are taken before queueing (`host/net_slirp.c:124-126` and `transmit()` :277), so dropped frames would still be counted; `rst_conns/rst_top` track only the rx side tuples, so the tx tuples are not recorded.

## 4. Ours versus original: how frames are fed and delivered

- `host/net_slirp.c`, diff against the original copy [source-says]: same queue size 512, same silent drop when the guest-bound queue is full (`send_packet`, now counted `rx_qdrop`), same thread/pipe feeding, same `hv_net_poll` stop-when-no-buffer (frame stays queued; now counted `rx_nobuf`). Differences: counters (`hv_net_status_frame` calls at :125, :262, :277), `net_detached` gating, the `cfg.disable_host_loopback = true` block under `HV_NET_NO_FWD` (:335), attach failure reporting, bytes counters. None changes what is sent to or received from libslirp on the hot path. The counting code only reads the frame.
- virtio-net TX/RX [source-says devices/virtio_net.c]: header 12 bytes, features only MAC|STATUS (no checksum offload, no GSO), frames always full with real checksums (S0 checks the slirp RST checksums). TX: every popped element is read and passed to `transmit()` once (`virtio_net.c:15-25`). RX: `hv_virtio_net_receive` returns 0 (frame stays queued, `rx_nobuf`) when no buffer is posted; a too-small buffer drops the frame but reports success (`rx_dev_drop`); neither path produced anything in the run (`rx_dev_drop` 0). The virtio ring core (`devices/virtio.c:189-230`) repeats a head only after a 1 s time test and skips real repeats with a log line; no such line appears in the run's logs.
- Original `devices/virtio_net.c` and `devices/virtio.c`: not obtained [unproven whether they differ]. A frame dropped without our counters seeing it (RX copy into an unreachable guest buffer, a failed `hv_virtq_push` whose result `notify()` ignores) is possible in principle and not excluded by the counters.
- Can a lost RST/ACK/data frame make slirp answer a retransmission with RST|ACK? [host-reproduced S-b] Only if slirp no longer has the socket, and then the answer to a guest segment that carries ACK is a pure RST, one per retransmission.

## 5. Host reproduction summary (tests/test_slirp_rst_loop.c, libslirp 4.7.0, Linux, loopback only)

| Scenario | Result |
|---|---|
| S0 primitives | listed in section 2; the pairing rules above hold |
| S1 scripted guest answers RST|ACK with a bare RST, 3 tuples, 3,000 rounds | sustained: 9,003 guest RST, 9,000 slirp RST|ACK, per tuple 3,000; stops only because the script stops |
| S1 scripted guest never answers an RST | 3 slirp RST in total (1 per tuple) |
| (a) host peer RST / graceful close, guest keeps sending 300 / 100 data segments | 1 RST|ACK at the reset; then 300 / 100 pure RST (1 per segment) |
| (b) every frame toward guest dropped, guest retransmits 6x | 0 RST; slirp's own retransmission of lost data produced extra frames, 0 RST |
| (b) peer reset while frames are dropped, guest retransmits 8x | 1 RST|ACK at the reset (never seen by the guest) + 8 pure RST |
| (c) 50 repeated FIN|ACK after an orderly close | 50 pure RST, 0 RST|ACK |
| (d) SYN twice / duplicate SYN on established / data twice / RST twice | 0 / 0 / 0 RST; +1 RST for the repeated RST |
| loopback block | 0 RST, 20 ICMP for 20 SYN |

Result: no scenario in which the guest only retries, loses frames or repeats frames gives a sustained RST|ACK flow. The only sustained flow reproduced is the scripted guest that answers an RST|ACK with a bare RST (S1), where libslirp's missing RST-to-RST guard makes the exchange endless. This does NOT show that the real guest does that. 22 s total test time; pass=23 fail=0 for this file, the whole `tools/slirp-net-test.sh` passes.

## 6. Defect in our code?

None reproduced; no product change. The equivalent code path in the original net_slirp.c is the same for everything that reaches or leaves libslirp (section 4). The reproduced mechanism (libslirp answering an RST with an RST|ACK) is libslirp's own behaviour in the version read, present in the original too. Whether 4.9.1 is the same, and what the guest does with the RST|ACK, are the open points.

## 7. What one device run with the CURRENT counters can still decide, without new diagnostics

The periodic `g7-net-status` lines (every ~30 s) and the perf csv (10 s) already separate: (i) whether `rx_nobuf`/`rx_qdrop`/`rx_dev_drop` move together with a burst (this run: no, nobuf flat at 63 during the biggest burst); (ii) how bursts distribute over connections (`rst_conns`, `rst_top`, `rst_untracked`: here 17 tuples, none untracked); (iii) whether rx RST|ACK equals tx RST within a few (here yes: 165,074 / 165,096). They cannot decide: loop (L) versus guest-driven flood (F), who sends the first RST of a burst, what ends a burst, tx flags, or the 4.9.1 behaviour. A second run adds only a repeat of the same numbers. The distinguishing evidence needs frame-level data (order and flags of the first frames of one burst), which the current build does not keep; that would be new diagnostics and is not proposed here.

## 8. Notes on the existing docs (not edited)

`docs/research/android-network-vs-upstream.md` row 12 says a guest connection to 10.0.2.2 under the loopback block is refused with RST; the 4.7.0 source and the host test (Sx) give ICMP unreachable, no RST. `docs/audit/NET_RST_REVIEW.md` hypothesis 1 ("guest keeps sending to a dead connection, each segment answered RST|ACK") does not fit the observed 99.996 % RST|ACK; such segments draw pure RSTs.

## 9. Not claimed

- That a loop (L) exists, or that the guest answers an RST|ACK with an RST; nor that it does not.
- The guest component that sends the RSTs; the reason a burst ends; the reason the first RST of a burst is sent.
- That libslirp 4.9.1 lacks the RST guard; that the original Henge virtio-net files equal ours.
- Any link between the RST bursts and either screen stall (the 60.7 s stall precedes all RST; the 416.2 s stall follows the last burst by about 95 s with no network traffic).
- That the RSTs are harmless or harmful to the install result.

## 10. v4.9.1 confirmation and the patch (follow-up)

- [ci-verified, Henge run 49013586997, workflow slirp-host-test-491.yml, same tarball URL as `tools/android-slirp-deps-build.sh`] libslirp v4.9.1 `src/tcp_input.c` line 1378 `dropwithreset:` has no `if (tiflags & TH_RST) goto drop;`: it answers an ACK-bearing segment with a pure RST and any other segment with RST|ACK. The text is identical to the 4.7.0 function read in section 2. The existing host tests against v4.9.1 passed in that run (slirp-net-test pass=29 fail=0 skipped=3; rst loop test pass=23).
- Patch (only this): `tools/patches/libslirp-4.9.1-no-reset-for-reset.patch` adds, right after the `dropwithreset:` label, `if (tiflags & TH_RST) goto drop;`. A segment that itself has RST is dropped and no reset is generated (RFC 9293 reset generation: an incoming RST is discarded in CLOSED). Unchanged: an RST on a live connection still closes it silently (that path never reached `dropwithreset`); resets for non-RST segments (pure RST for ACK-bearing, RST|ACK for others) stay; host-side errors (`tcp_drop`) stay; no rate limit, no blanket blocking. `goto drop` frees the mbuf, which is right because the original path hands it to `tcp_respond`.
- `tools/android-slirp-deps-build.sh` applies it after extracting the tarball (tarball SHA256 pin unchanged), without fuzz, fails the build if it does not apply, prints the patched line and checks a marker.
- [host-reproduced, libslirp 4.7.0 only; 4.9.1 could not be fetched in the sandbox] The patch applies with offset and zero fuzz to the 4.7.0 function (identical text). `SLIRP_PATCHED=1 tools/slirp-net-test.sh` against the patched 4.7.0 build: pass (rst loop 22 checks): guest RST and RST|ACK on a closed tuple get no reply, ACK/data/FIN|ACK still get a pure RST, FIN gets RST|ACK, an RST on a live connection closes it unanswered, a duplicated RST costs nothing, the scripted guest that answers RST|ACK with RST sends 1 RST per tuple and slirp gives 0 responses (the exchange stops in the first round); the existing baseline and attach tests pass unchanged; the mutation (patched expectations against the stock library) fails with 5 failing checks. Unpatched mode against stock 4.7.0 keeps its old expectations (pass=23). The 4.9.1 runs in both modes are left to the CI job added to slirp-host-test-491.yml.
- [unproven] What the guest does. The 99.996 % RST|ACK share shows only that the input segments had no ACK flag, not that the guest sent bare RSTs by design. The patch removes the slirp half of a possible RST exchange; it is NOT claimed to fix the install stall, the "installation info loading" screen or the consent screen, and if the guest emits RSTs by itself it only stops slirp from mirroring them.
