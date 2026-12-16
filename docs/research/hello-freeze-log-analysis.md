# Hello freeze: what the S26 run 20261216-165306-273 logs show (host side), 2026-12-16

Source: g7_cboot / g7_lagfx logs and g7_perf.csv of the run (APK ba64cd51 / lagfx 91e22aa, clone-005, 541 RAW, VBL OFF, uptime 591 s, stopped by the user). Everything below is read from those files; nothing was re-run. No fix is proposed or applied here.

## Facts

| What | Value | Where |
|---|---|---|
| GPU activity over time | gpu doorbell calls per 10 s: ~43 (10 s), 105 (20 s), 5,091 (30 s), 4,022 (40 s), 6,493 (50 s), 5,544 (60 s), then 0 from 70 s; later bursts of only 33 (90 s), 35 (110 s), 20 (200 s), 8 (380 s) | g7_perf.csv `lk_gpu_doorbell_n_d` |
| GPU drain / fence wait | drains 1,260-1,900 per 10 s in 30-60 s, 0 from 70 s; fence wait 2.3 s per 10 s in 30-50 s, 0 after 70 s | `gpu_drain_n_d`, `gpu_fence_wait_ns_d` |
| Display swaps | op_swap 326 at the last checkpoint before ~60 s, 328 afterwards and unchanged to the end; display_submits=330 | `g7-gpu-display`, `g7-gpu` |
| Guest CPU after the stop | still running: vCPU blocks 10-100k per 10 s from 100 s on, WFI wake-ups 5,000-25,000 per 10 s (timer-like idle loop) | `vcpu_blocks_dispatched_d`, `vcpu_wfi_count_d` |
| Host GPU side at the end | all four channels rp == wp, pending=0; pipe_inflight=0, res_pending=0, cq_pending=0, submit_pending=0, submit_failed=0, cq_hard_timeouts=0, vk_wait_timeouts=0, gpu_faulted=0; irq_raised=6,289 = compute_commands 6,281 + root_commands 8 (every command got an interrupt) | `g7-ring-state final`, `g7-gpu-run`, `g7-gpu-sync`, `g7-gpu` |
| Last GPU command | last_command_age_ms=218,873 at t=591 s, i.e. about t=372 s (consistent with the small burst near 380 s) | `g7-gpu` |
| Published frames | host re-publishes ~10 frames/s from the SAME swap after the stop (frames_from_pvg_surface 100 per 10 s, new swaps only 140 in total) | `frames_published_d`, display-policy final line |
| Display doorbell | db_reads 5,012 at 326 swaps, 5,027 at the end; db_nonzero=0, db_bit0..3=0, sig_total=0 (VBL experiment OFF: no display events were ever delivered to the guest in this run) | `g7-gpu-display` |
| Input | tablet events delivered 17 (xhci-tablet), keyboard key_events 0; virtio mouse delivered 0 | final input lines |

## Reading (bounded; corrected after review)

1. From about 60-70 s the GPU work submitted by the guest drops sharply (it does not stop completely: see the time table below). vCPU execution and interrupt handling continue, but the GPU work needed to update the screen has all but stopped. Whether this is a normal idle state inside the guest or a specific wait/deadlock is NOT established. (An earlier wording "returned to a normal idle state" was too strong and is withdrawn: vCPU activity and WFI wake-ups also occur with a stuck system service, a stuck WindowServer or Setup Assistant process, a display-event wait, a GPU-completion wait, a timer-only loop, or an input wait.)
2. Host side: no pending commands, no timeout or fault, empty rings at the end. This makes a stuck HOST Vulkan queue unlikely; it does not show that the guest consumed every completion.
3. The IRQ count (irq_raised 6,289 = commands 6,281 + root 8) supports only the first steps of the completion chain (host processed the command, an interrupt was raised). The later steps are NOT shown by any counter read: guest received the interrupt, guest read the completion status, the waiting task resumed. A guest still waiting for a particular completion condition remains possible.
4. `g7-lat` input latency (39-112 ms, publish interval 100 ms) does not show guest responsiveness (see above).
5. GPU doorbell bursts after 70 s were not matched to input times (input timestamps are not in the files read).

### Time table of the last activity (10 s granularity, cumulative counters of the `g7-gpu` lines; the four "last" events are different things)

| Event | Counter | Last change seen at |
|---|---|---|
| root commands | 8 | constant from the first sample |
| compute commands | 6,256 at 60 s, 6,264 at 90 s, 6,274 at 110 s, 6,279 at 200 s, 6,281 at 380 s | trickle of 25 commands between 60 s and ~380 s |
| render execs (exec43_45) | 1,671 at 60 s, 1,674 at 90 s, 1,677 at 110 s | last at <=110 s |
| display submits | 326 at 60 s, 328 at 90 s, 330 at 110 s | last at <=110 s |
| display swap (op_swap) | 326 -> 328 | last at <=90 s (from the display-policy / gpu-display lines; exact time not logged) |
| last GPU command of any kind | last_command_age_ms=218,873 at t=591 s | ~372 s (consistent with the 380 s sample) |
| last guest frame that changed the picture | not logged | the host republished the same swap afterwards |

So 25 compute commands, 3 render execs and 4 display submits occurred AFTER 60 s: the guest did not stop completely. What they were (command kinds) and whether user input preceded them is not in the files read; this is the first thing the observation log below must record.

## VBL OFF vs VBL ON on the same APK (runs found in the uploaded logs)

Both runs: Henge ba64cd51, lagfx 91e22aa, clone-005, 541 RAW, gpu_exec ON; the other options were not diffed line by line (only the VBL line differs in the parts compared).

| | VBL OFF: 20261216-165306-273 | VBL ON: 20261216-170930-696 |
|---|---|---|
| display events | OFF, no ticks | ON, 60 Hz ticks (36,000 sent, all bit3; bit0 0), enable word 0 -> 0xc at +51.9 ms |
| commands in the first 10 s | root 8, compute 4, irq 12 | root 8, compute 4, irq 12 (identical) |
| guest MMIO reads in the first 10 s | 19 | 1,193 (about 2 per tick) |
| compute commands at 20 / 30 / 60 s | 88 / 1,756 / 6,256 | 6 / 6 / 9 |
| total at the end | compute 6,281, render execs 1,677, swaps 328 | compute 10, render 0, swaps 0, display submits 2, unknown_commands=1 at the very end |
| +1014 (cause) reads | 5,020 in 115 s, all 0 | 6,552 in 115 s, nonzero 6,542 (one per tick) |
| +1018 reads nonzero | 4,658 | 10 |
| after the guest's +102c read | page+0x100 still set 4,194 (nothing ever set it: ticks 0) | page+0x100 still set 6,523 of 6,542, cleared only 19 times |
| guest_cause_reads | - | 0 (the counter reports 0 while the diag shows +1014 reads: different counters, not reconciled) |
| picture | Hello reached (reviewer) | rendering never started (reviewer) |

Reading: the divergence starts inside the first seconds: the two runs are identical up to 4 compute commands, then with VBL ON the guest handles one display interrupt per tick and its GPU command stream stalls at 9-10 commands, whereas OFF continues to ~6,280. That VBL ON is worse is established for these two runs only; why is not (the ISR path after the +102c acknowledge leaves page+0x100 set in 99.7% of ticks, which may or may not be the guest's expectation; not established). Nothing here supports forcing bit 2 or changing bit-3 semantics.

## Language-reaching runs (searched in the uploaded logs)

The only cboot log in the uploads that matches a ledger note of the Language window appearing is 20261212-090856-294 (Henge 78683540 / lagfx 6742522; ledger: Language window top-left at ~45 s, centre at ~47 s per a user photo; log: 127 s, 32 swaps, 613 compute commands). Option differences to the Hello-freeze run: rgb541 OFF vs RAW, draw_diag OFF vs ON, render_replay OFF vs ON, pipeline_matrix absent vs ON, air_capture ON vs absent, and a different Henge/lagfx build. Other long runs (024144-876: 7,394 swaps in 590 s; 024528-602: 1,966 swaps) and 232711-557 ("hello complete at swap 485", ledger 516, planner-analysed) are also in the uploads/ledger but were not compared in this pass. A like-for-like first-divergence analysis between a Language-reaching run and the Hello-freeze run is therefore still OPEN: the two differ in too many options and builds to attribute a cause (RAW 541 is the largest GPU-path difference).

## What would separate the candidates (not done)

- Guest-side evidence of the wait: a guest kernel/WindowServer trace is not available; the minimum is a log line for the last guest command types/tags before the stop and for display-related MMIO register reads/writes in the last seconds before 60 s (db reads keep happening up to the stop, which suggests the guest polls the display doorbell register per frame).
- A capture of the display doorbell register values the guest sees during the last frames (read-only observation; no injection).
- Comparison with the VBL ON run on the same metrics (doorbell/drain timeline, op_swap, db_bit) to see where it differs (that run's logs are not in this workspace).
- Whether the last swapped surface content is what the guest expects (the intermediate texture, green L).

## Observation log design (proposal; nothing implemented, no APK)

Principles (from review): record from the existing MMIO/command handling paths only; no extra register reads (an added read can change guest state); keep only the most recent window (ring buffer, e.g. last 60 s or last N events) plus a small always-on summary, to avoid the performance cost of a full trace; one shared monotonic time base (ms since VM start).

| Stream | Fields |
|---|---|
| GPU command | time, channel, sequence, command kind/tag, size |
| GPU completion | time, channel, sequence/fence value, status written, irq raised yes/no |
| Display | swap request (time, surface), cause-register state when written/read by the existing path, enable-word writes, tick sent, +102c acknowledges |
| Interrupt | pend, guest IAR/EOIR (GIC counters already exist), source line |
| Input | event delivered to the guest buffer (time, kind), guest consumption (xhci transfer-event / ERDP write as already counted) |
| vCPU | WFI enter/leave counts per second, exception/IRQ type counters per second |
| Screen | frame number, whether pixels changed vs previous published frame |
| Marker | every state change of the "last event" table above (last swap / compute / render / management command / doorbell), so the freeze point is read from the log directly |

Open design questions: where the guest-side "wait" can be observed without guest software (probably only as "doorbell/ring activity stopped at T, last command kind K, last interrupt delivered at T'"); how much of the existing g7-ring-state / vbl-diag already covers the display and completion rows (several columns above already exist as counters and only need timestamps).
