# Guest gap analysis, run 20261213-095021-273

Scope: read-only analysis of the raw run files (cboot, lagfx, run zip, export zip) plus the
02:41 comparison cboot. No product change, no new log switch. Labels: [log-shows],
[source-says], [host-reproduced], [unproven].

Time bases differ between log families (stats block end, lock/jit/wd rows at 10 s, vbl-diag
5 s, FRAME-STAMP ~1 s, lagfx +ms). Line order in the cboot file is bursty. Alignment between
families is good to about +-2 s. True per-second guest data does not exist in this log; the
table below is the finest resolution the existing counters give.

## 1. What the guest and host did, 60-120 s

Gap per lagfx: `g7-gap n=1 gap_ms=30277`, last channel-2 op 0x44 at +72272 ms, next channel-1
op 0x43 at +102549 ms. [log-shows]

| window (s) | vCPU0/1 cpu_ms per 10 s | irq/s | TLB flush/s | WFI/s (idle) | CNTVCT reads/s | ctx switches/s | disk req / read / write / fsync | tick lock | gpu doorbell | frame hash |
|---|---|---|---|---|---|---|---|---|---|---|
| 50-60 | 9580/9930 | 1448 | 2252 | 0 | 74k | 2229 | 1104 / 1752 / 376 / 0 | +20k | +7250 | changing |
| 60-70 | 6900/8720 | ~1500 | ~2400 | 0 | ~80k | ~2400 | 1967 / 2587 / 1226 / 2 | +23k | +5745 | changing until 72.3 |
| 70-80 | 7160/7910 | 1621 | 2689 | 0 | 87k | 2659 | 10984 / 12285 / 2430 / 11 | +58k | +983 | frozen from 73.3 |
| 80-90 | 9520/9890 | 4471 | 6751 | 159 (8%) | 180k | 6730 | 2530 / 3329 / 132 / 0 | +59k | 0 | frozen |
| 90-100 | 9330/9430 | ~5100 | ~8600 | 0 | ~230k | ~8600 | 1579 / 2180 / 572 / 0 | +74k | 0 | frozen |
| 100-110 | 9740/9880 | 5769 | 10535 | 0 | 267k | 10531 | 600 / 921 / 270 / 0 | +63k | +33 | frozen to 103.4, new hash 104.4 |
| 110-120 | 9740/9990 | 5301 | 9839 | 0 | 251k | 9832 | 1720 / 1883 / 881 / 0 | n/a | +38 | new hash 116.5 |

Notes on the table: rows are the 10 s watchdog/lock windows; irq/TLB/WFI/CNTVCT/ctx values come
from the stats blocks ending nearest the window (59, 73, 85, 101, 112 s) and the 90-100 row is
interpolated between neighbours (marked with ~). All [log-shows].

Other series:
- vbl-diag gic SPI 49 pend_calls stays at 4189 from ~72 s to ~110 s (GPU interrupt silent). [log-shows]
- FRAME-STAMP seq keeps advancing ~10/s throughout, hash frozen 73.3 s to 103.4 s. The host
  publisher was alive; the picture was frozen because no GPU commands were submitted. [log-shows]
- JIT full flush 6 falls in the 70-80 s window (gap start) and flush 7 in 100-110 s (gap end).
  Stop-the-world maxima are below 1 ms. Exact times are not resolvable. [log-shows]
- gpu doorbell lock hold maximum 167.7 ms was first seen in 50-60 s, before the gap. [log-shows]
- Network (g7-net-status, approximate t): 83-90 s dns 21/12, syn/synack 16/17, rst rx 1 / tx 4;
  104-110 s dns 29/16, syn 29/29, rst rx 2 / tx 18; 116-120 s dns 36/19, syn 45/45, rst tx 33.
  Between ~88 and ~104 s: +13 SYN, +9 ClientHello, +8 DNS. rx_qdrop 0. [log-shows]

Answer to item 1: the guest was executing, not halted and not starved. Both vCPU threads used
69-99% of a core in every window (lowest 6900/8720 ms at 60-70 s, which includes the heavy
disk onset), WFI was 0 from about 24 s to about 190 s, and interrupt, TLB-flush and
context-switch rates rose 2-4x from the gap onset. CNTVCT read rate tracks context-switch and
TLB-flush rate (roughly 25-70 reads per switch), which reads as scheduler/timebase activity and
not as a delay loop. [log-shows] Kernel PC samples sit in one kernel text region on both vCPUs
from ~85 s on, but the same region is also sampled at 30-60 s and after the gap; no symbols, so
its function is unknown. [unproven]

## 2. What ended the gap at +102549 ms

No single host event is identifiable. [log-shows] Checked and found unchanged around 102.5 s:
vCPU use (97-99%), irq/TLB/ctx-switch rates (no regime change; the high-rate regime continues
to ~190 s), disk (no burst; 600 reads in the 100-110 window, the quietest window of the run),
GPU interrupt (silent until after). Input: the seven DOWN events (cboot lines 2431-2511) fall
around 95-100 s by vbl-diag anchors, before the gap end; mouse move and click (lines 2801 and
2823) are around 114 s, after it. INJECT lines carry no timestamps, so these anchors are +-3 s.
A network burst (+13 SYN, +9 ClientHello) lies somewhere inside 88-104 s, and JIT flush 7 is in
100-110 s; neither can be placed against 102.5 s. Candidates for the end: a guest-side
timeout or completion (see 3), the input burst, or the network burst. Which one is [unproven].
Existing data cannot separate them because INJECT, g7-net-status and JIT flush carry no
millisecond stamps (see section 6).

## 3. Is 30 s a guest timeout on something that never arrives

The gap length 30.277 s is close to a round 30 s but that alone is only suggestive. [unproven]

| candidate | for | against | status |
|---|---|---|---|
| VBL (display vsync) | The own graphics device reads +0x1014 as 0 and never signals VBL by default; the code comment says the reference treats VBL as pacing window-server frame production [source-says]. Gap = no GPU commands for 30 s. | Display events are OFF in this run (display_events requested=0 applied=0, vbl ticks=0 for the whole run). The guest rendered normally for 0-72 s with the same zero VBL, and the earlier boot of the same run showed GPU work. The guest armed only enable bits 2 and 3 (value 0xc), never bit 0. A missing VBL is therefore not gap-specific. [log-shows] | Cannot explain why 72 s and not earlier. [unproven] |
| Network | dns_q 29 vs ok 16 at 104-110 s: some DNS queries unanswered. A burst of connection activity falls inside 88-104 s. Windowed apps wait on network with ~30 s timeouts commonly. | SYN/SYN-ACK are matched (29/29, 45/45) and TLS hello/server-hello matched (21/21, 36/36); RST flood is gone (rx 2 total). rx_qdrop 0. The guest kept 94-98% busy through the gap, not waiting. [log-shows] | Possible contributor via unanswered DNS; no direct evidence. [unproven] |
| Clock / RTC | CNTVCT reads are 74k-267k per second, so the timebase is read heavily. | Reads scale with context switches, not with a spin. No log line shows time going backwards or stalling; the host side timer is the monotonic counter. WFI timing is not involved (WFI 0). [log-shows] | No evidence for. [unproven] |
| USB (xhci) | Keyboard DOWNs arrive during the gap; xhci lock acquisitions continue (+102 at 80-90, +374 at 90-100). | At the stall, key_events 36 / delivered 36 / pending 0, tablet 90/90: all events delivered. Not-yet-consumed events would show pending>0. | Does not look like a block. [log-shows] |
| Disk | 12285 reads and 11 fsync in the 70-80 window align exactly with the onset (72.3 s). | Disk is quiet again by 100-110 s while the gap still lasted until 102.5 s; wd lines show no long vblk/disk lock holds. | Plausible trigger of a user-space wait; not a proof. [unproven] |

Does the original Henge generate VBL under conditions we do not meet? [source-says]: the
original device model is the same own graphics device (original author commits 292d23db,
43dd42a1, 8872fc84 on 2026-11-04), whose VBL tick is the same default-OFF experiment; on a
host with Apple paravirtualized graphics, the macOS-only device models use the system display
path. I did not find a vsync generator in the own device that runs without the display-events
flag, and the project rule is not to force it, so nothing was enabled. Whether the macOS path
signals VBL is [unproven] from this log.

## 4. Comparison with the 02:41 run

| | 02:41 run, stall 1 (45.5-68.3 s) | this run, gap (72.3-102.5 s) |
|---|---|---|
| duration | ~22.8 s | 30.3 s |
| WFI/s, idle | 305-435/s, 30-64% idle | 0, 0-8% idle |
| ctx switches/s | ~3.1k | 6.7k-10.5k |
| CNTVCT/s | 117-120k | 180k-267k |
| cpu busy | 64-79% | 94-98% |
| preceding | boot-time activity | heavy disk read burst (12k reads, 11 fsyncs) |

The guest patterns are not identical: the earlier stall was a less busy, partly idle guest;
this gap is a saturated, context-switch-heavy guest. [log-shows] The 02:41 second stall (from
401 s) has no sysreg data because the sysreg tables are None for blocks after ~326 s, so it
cannot be compared. The 02:41 run had RST bursts (irq up to 16.8k/s near 271-282 s); this run
has none. So a common mechanism is not supported by the counters available; a common outcome
(no GPU commands for 20-30 s) is. [unproven] as to cause.

## 5. Recorded, not changed

- Event Ring full-check absence in the xHCI transfer-event producer: latent, no evidence in
  this run (no ring-full symptom, tablet and keyboard counters show pending=0). [source-says]
  read in the keyboard audit; [unproven] as a cause of anything here.
- Keyboard report timing of ~40 ms per tap is unverified against the guest's polling. [unproven]
- A vbl-diag effect from enabling display events was not tested; no flag was flipped.

## 6. Can existing data separate the hypotheses

No. The missing piece is a millisecond timestamp on a few low-rate events (INJECT, first
packet after idle, JIT full flush, first GPU doorbell after the gap). If another run is wanted,
one default-OFF compact trace is enough: a line `t_ms event` with the same time base as
lagfx +ms for (a) each INJECT key/pointer event, (b) each JIT full flush, (c) each slirp
new connection and first DNS reply, (d) first GPU doorbell after >5 s silence. Nothing was
implemented.

## 7. Summary

1. The guest was running at ~97% vCPU during the whole gap, WFI 0. [log-shows]
2. Onset coincides with a heavy disk read burst; end coincides with no identifiable host event. [log-shows] / [unproven]
3. VBL, clock and USB are not supported as the missing event; network and disk are possible but unproven.
4. The 02:41 stalls had a different, idler guest profile.
5. No product defect is proven by this data; no code was changed.
