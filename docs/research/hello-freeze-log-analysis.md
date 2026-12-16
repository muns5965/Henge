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

## Reading (bounded)

1. After about 60-70 s the guest stops submitting GPU work. It is not blocked inside the host GPU path: nothing is pending, no timeout, no fault, no unanswered command, every command was answered with an interrupt, rings are empty. The idle host state is consistent with the guest simply having nothing to submit.
2. The guest is not halted: it keeps running and taking timer-like wake-ups. So "the Hello animation is frozen" means the guest stopped asking for new frames, not that the VM is dead.
3. What the guest is waiting for is NOT determined by these logs. Open candidates (none proven): (a) a display/vsync/swap-completion event that is never delivered while the VBL experiment is OFF (db_nonzero=0, sig_total=0 are consistent with this but equally with "the guest never asked"); the earlier VBL ON run was worse for an unknown reason, and injection/forcing stays withheld; (b) a guest-side wait on something unrelated to graphics (a service, network, disk, input); (c) a GPU result the guest read back and found wrong (e.g. the intermediate surface content) so the animation state machine does not advance. The log offers no way to tell these apart.
4. The `g7-lat` input latency numbers (39-112 ms, publish interval 100 ms) must NOT be read as "the guest responds to input": the metric is the time to the next published picture file, and the host publishes ~10 pictures/s from an unchanged swap, so the values are bounded by the publish interval. Input responsiveness of the guest is not shown by them.
5. GPU doorbell bursts at ~90, 110, 200 and 380 s show the guest still occasionally submitting; they were not matched to input times in this analysis (input timestamps are not in the files read).

## What would separate the candidates (not done)

- Guest-side evidence of the wait: a guest kernel/WindowServer trace is not available; the minimum is a log line for the last guest command types/tags before the stop and for display-related MMIO register reads/writes in the last seconds before 60 s (db reads keep happening up to the stop, which suggests the guest polls the display doorbell register per frame).
- A capture of the display doorbell register values the guest sees during the last frames (read-only observation; no injection).
- Comparison with the VBL ON run on the same metrics (doorbell/drain timeline, op_swap, db_bit) to see where it differs (that run's logs are not in this workspace).
- Whether the last swapped surface content is what the guest expects (the intermediate texture, green L).
