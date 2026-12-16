# Hello freeze and the black screen after it: S26 run 20261216-165306-273 (rewritten 2026-12-17)

Replaces the 2026-12-16 version (ledger 587/588), whose counters and time axis were wrong (see "Corrections"). Sources, all read directly: g7_cboot / g7_lagfx logs, g7_perf.csv, the saved PNGs and index.txt of the run (APK ba64cd51 / lagfx 91e22aa, clone-005, 541 RAW, gpu_exec ON, VBL experiment OFF, display events OFF), `devices/pvg_lite.c`. Labels: [log] read in a log, [png] measured on a saved PNG, [src] read in source, [open] not established. Nothing here changes product behaviour.

## 0. Two time axes (do not mix)

VM time = ms since VM start (lagfx `+ms`, cboot `t=+Ns`). PVG time = ms since the first PVG frame (PNG names `p...`, `t30s`, `t60s`). Offset in this run: VM = PVG + 26.63 s (`chg_05`: v87215 / p60586). The PNG `t60s` is PVG 60 s = VM ~86.6 s, NOT VM 60 s.

## 1. Counters that must not be confused (final values, [log])

| Counter | Meaning | Value |
|---|---|---|
| gpu_drain / cq_ok | commands drained / completed on the compute path | 6,281 |
| render execs (`g7-gpu-run` execs/submits) | render submissions | 1,677 |
| compute dispatches (VTMTS kernels) | dispatched kernel launches | 204 (constant; checkpoints 4/89/131/182/204 all before 60 s... see ledger 580-583) |
| op_swap | guest swap requests (op 8) | 328 |
| handed_to_shell | frames handed to the shell (swaps + 2) | 330 |

Cumulative values by 10 s bucket ([log], `g7-gpu`, `g7-gpu-run`, `g7-gpu-display`): at 60 s cq_ok 6,256 / execs 1,671 / op_swap 324 / handed 326; at 90 s 6,264 / 1,674 / 326 / 328; at 110 s 6,274 / 1,677 / 328 / 330; final 6,281 / 1,677 / 328 / 330. After 60 s: +25 cq_ok drain units (NOT compute dispatches), +6 render execs (1,677-1,671), +4 swaps (324 -> 328). Compute dispatches did not increase.

## 2. Timeline in VM time

| VM time | Event | Source |
|---|---|---|
| 26.6 s | first PVG frame | [png] names |
| 33.0 s | swap 3, mapping 11: full-size colour frame | [png] chg_00 |
| 33.7 s | swap 4, mapping 12: picture only in the top-left 960x540 quarter (490,016 non-black px, bbox (0,0)-(959,539)) | [png] chg_01 |
| 45.6 s | swap 99, mapping 11: still the top-left quarter (497,472 px) | [png] chg_02 |
| 55.1 s | swap 307, mapping 11: full 1920x1080 (1,821,004 px) | [png] chg_03 |
| 56.1 s | saved PNG at swap 323 (mapping 11): Hello screen, cursive "h", green right/bottom edge, "Get Started" button bottom centre (about (960,980)). The last swap before the gap is #324 (mapping 12): the PVG 30 s and 60 s PNGs are identical to each other (0 differing pixels) and differ from the swap-323 PNG in 2,159 pixels, all inside (692,450)-(915,630), the cursive "h" (animation frame). So the held picture is the state after swap 324, not swap 323 | [png] pixel diff |
| 55.073 s | op 0x20 drop-task-cache (task 1) | [log] |
| 55.687 s | op 0x38 CmdDefineHostTask task 2 REDEFINED: root_pfn 0x2e5cb -> 0x22504 (kept lists, active_objects=0), then 5x op 0x44 | [log] |
| 55.687 s -> 85.885 s | GUEST SILENCE: no command for 30,197 ms (prev ch2 op 0x44 n=5, next ch1 op 0x43 n=1672); swaps so far 324, last mapping 12; capture armed but 0 passes taken | [log] `g7-gap` |
| ~70-80 s bucket | 6 absolute pointer moves toward (1649,992) ... (1555,1029); feedback "confirmed" but guest_pointer=10,10 in every line; the last move is logged `move_done_MISMATCH` (target 1555,1029, guest pointer 10,10) | [log] cboot INJECT lines; times are 10 s buckets only |
| 85.885 s | guest resumes: ch1 op 0x43, first render pass (translate_render_begin atts=2): `g7-gap-pass` k=1 is its attachment slot 0 (ref 9, CLEAR (0,0,0,0), store), k=2 its slot 1 (ref 10, dont-care); k=3/4 are slots 0/1 (LOAD / dont-care) of the second pass. k is a per-attachment record, not a pass count: two render execs (#1672, #1673). Draws: pipe 14 (SimpleColorFragment, 6 vertices, viewport/scissor never set = full target, blend off), then pipe 21 (UberCompositeFragment, 6 vertices, blend ON) after a BLITOP 17x23 CopyFromBufferToTexture | [log] `g7-gap-pass/draw` |
| 85.954 / 85.960 s | swap #325 and #326, mapping 1, 1920x1080 RGBA16Float, "first for this (mapping,size,format)"; the display was at mapping 12 before | [log] `g7-gap-swap`, `g7-pvg-swap` |
| 87.215 s | frame of swap 326, mapping 1: 2,073,524 of 2,073,600 px black, 76 non-black px in the box (1554,1027)-(1564,1043), 17 colours (cursor-sized, at the last move target (1555,1029)) | [png] chg_05 |
| ~100-110 s bucket | click at (1559,571): guest_pointer 1559,571, error 0,0, feedback confirmed (button down and after up) | [log] cboot |
| 104.250 / 104.301 s | swap #327 mapping 2 (first use), swap #328 mapping 1 | [log] |
| 591.6 s (PVG 565) | last PNG: entirely black (1 colour) | [png] `last_t565s` |
| final | xhci-tablet events=17 delivered=17 pending=0 xfer_events=17 guest_consumed=yes | [log] |

Findings:
1. The 30.2 s guest silence (55.7 -> 85.9 s) is the "Hello freeze". The Hello screen (swap 323) was static during it. After it the guest's FIRST frames (swaps 325/326) are a CLEAR to (0,0,0,0) plus a full-target draw plus a cursor-sized image = a black frame with a cursor, on a mapping (1) that had not been displayed before. [log]+[png]
2. The guest did not "keep showing Hello": the display changed to black at swap 326 (85.96 s) and was black from then on (swap 328 at 104.3 s, last PNG black).
3. The earlier statement "the guest stops submitting from ~60 s" was a mis-reading of VM/PVG time and of counters; the silence starts at 55.7 s and ends at 85.9 s; after the gap the guest renders again (6 render execs, 4 swaps) but only black frames are evidenced.
4. The gap ends AFTER the pointer moves (70-80 s bucket) and the next swaps (#327/#328 at 104.25 s) fall in the same 10 s bucket as the click. Order against input is only bucket-accurate (cboot lines carry no ms); causality [open]. The pointer moves did show up as a cursor at (1555,1029) in the frame at 87.2 s, so the guest processed pointer input by then [png]. The "guest_pointer=10,10" in the move lines is the feedback at send time.
5. The click was at (1559,571) (right-middle). The "Get Started" button is bottom centre. This run never clicked it; whether Hello would proceed on a click on the button is [open]. The click also came after the screen had gone black.
6. The same pattern exists in other runs: ~30 s guest silence followed by a clear + full-target black quad + 17x23 pointer image. Y700 run 20261213-095021-273 (lagfx docs/black-frame-after-gap-2026-12.md: swaps #31/#32, 76 non-black px, language list state); run 20261213-232711-557 has `g7-gap n=1 gap_ms=30245` (prev op 0x44 n=5, next op 0x43) and then 517 swaps / "hello complete at swap 485" per ledger 516, plus a second gap of 96.9 s; run 20261212-090856-294 has a 60.3 s gap (language window earlier). Gaps of 30.2 s / 30.2 s / ~30 s in three runs suggest a fixed guest-side timeout, but its meaning (idle dim/sleep, screen lock, animation timer, display wait) is [open]. Candidate causes to keep open: guest idle/screen dim or sleep (the black quad + cursor is what a fade-to-black or wake would draw), a display-surface switch (new mapping 1), a composition problem. None is decided.

## 3. Display-event (VBL) findings, corrected

- `guest_cause_reads=0` vs `reads[1014]=6,552` ([src]): `c_isr_reads` is incremented only in the built-in GPU read path (`pvg_lite.c` ~1752). With lagfx the read goes through `hv_pvg_lagfx_read` and is recorded only by `vbl_diag_read` (~1819-1820). The two counters count different paths; `guest_cause_reads=0` does NOT show that the guest did not read the cause register.
- `reads[1014]=6,552` is the diagnostic summary at +115,445 ms (ticks 6,542), not a whole-run total. The final lagfx display line of the VBL ON run has db_reads=36,055, db_nonzero=36,044, db_bit0=36,044, sig_total=36,047 (different counter, different path, whole run).
- `page100_still_set_at_102c=6,523` (state when the guest reads +102c) and `ticks_event_bit_still_set=0` (state at the next tick) both hold: the bit is still set at the acknowledge read and cleared before the next tick. My earlier reading "bit3 stays set / is not released" is withdrawn. Which code clears it between the +102c read and the next tick is [open].
- VBL OFF (165306-273) vs ON (170930-696), same APK; g7-gpu-options / g7-engine-diag compared: Henge ba64cd51, lagfx 91e22aa, gpu_exec ON, JIT 256, draw_diag ON, 541 RAW, pipeline_matrix ON identical; display_events OFF vs ON (reviewer's comparison; I had compared only the VBL line). cq_ok: 4 vs 4 at 10 s, 88 vs 6 at 20 s, so the first divergence is in 10-20 s (my earlier "identical first 10 s" is true for cq_ok but the guest MMIO read rate already differed: 19 vs 1,193). ON ends with cq_ok 9, no render execs, 0 swaps. The VBL ON stall (10-20 s) and the Hello-time silence (55.7 s) are different phenomena; no common cause is established.
- No bit forcing, no default change.

## 4. Corrections to the earlier version of this document

| Earlier statement | Correct |
|---|---|
| "6,281 compute commands" | cq_ok/gpu_drain 6,281; compute dispatches 204 |
| display submits 326/328/330 | those are handed_to_shell; op_swap 324/326/328 |
| 3 render execs after 60 s | 6 |
| last swap at <=90 s | #327/#328 at 104.25/104.30 s |
| "GPU submission drops from 60-70 s", "guest returned to idle" | 30.2 s silence 55.7-85.9 s, then black frames; "idle" was not shown |
| t60s = VM 60 s | PVG 60 s = VM ~86.6 s |
| input not in logs | present: moves, click (above) |
| guest_cause_reads=0 unexplained | counts a different path |
| "bit3 not released" | cleared between +102c read and next tick |
| VBL runs "identical first 10 s" | cq_ok identical at 10 s; MMIO reads already 19 vs 1,193; divergence 10-20 s |

## 5. Still open

mapping 12 -> 1 at swaps 325/326: is mapping 1's content the guest's own black frame (clear + full-target quad + cursor, as in the Y700 black-frame analysis) or a surface Henge presents wrongly? In this run the capture window took 0 passes (dropped_no_dependency=754), so the pixels of those passes are not in the logs; the PNG shows only the result. Next evidence that exists: lagfx `g7-gpu-image` readback lines for the swaps (if the swap-range capture selector fix is in this APK) and a capture of swaps 324-328 (docs/black-frame-after-gap-2026-12.md section 10: `LAGFX_ARM64_DUMP_DATA=1 LAGFX_ARM64_DUMP_DATA_SWAPS=...`). Whether the guest screen was blank on purpose, whether a click on Get Started would proceed, and why the 30.2 s silence occurs are [open]. Spin-offs: the quarter-size picture at swaps 4-99 (mapping 12/11, 960x540) before the full-size frame at swap 307 is the known top-left symptom; this run shows it lasts at least until 45.6 s.

## 6. Observation log (design only; unchanged principles)

Only from existing paths (no extra MMIO reads), ring buffer, one time base (VM ms), mark every change of "last swap / render / compute / management command / doorbell / input / interrupt". Existing instrumentation already gives the gap boundaries (`g7-gap`), the swap mappings (`g7-pvg-swap`), the gap-window passes (`g7-gap-pass/draw`) and the display doorbell counters; missing: ms timestamps on the cboot input lines, completion consumption by the guest, and the content of the post-gap passes.

## 7. Added 2026-12-17 (reviewer text 66a5429b)

**Click order [log].** cboot 2075-2104: click queued; guest pointer feedback was 4,4 (not at target) and the position report was sent; swaps #327 (+104,250 ms) and #328 (+104,301 ms) are logged between that position report and the button DOWN (the second report is logged as "position report sent again (#1)"); button DOWN, UP follow. No swap is logged after button DOWN. Order inside a multi-threaded log, no common ms stamp: the last two swaps belong to the pointer move, not to a screen reaction to the click. Earlier moves were at VM 76-80 s (cboot `g7-jit`/`g7-gpu` t=80 s marker follows them), i.e. 6-10 s BEFORE the gap ended; the first cursor frames appeared at 85.9 s, so the guest's cursor redraw lags input by seconds here and by about 1 s at 104 s.

**Shaders of the two post-gap draws [AIR to SPIR-V read].** SimpleColorFragment (b32c82ce75a7dca3): output = input location 0 (interpolated vertex colour, vertex attribute fmt 29 @16 of a stride-32 buffer), nothing else. UberCompositeFragment (a2cf8265420e7293): samples one 2D texture at (x,y) of the input and clamps alpha to [0,1]. So the function names say nothing about the colour: whether the first draw is intentionally black depends on vertex-buffer content, which no log contains (capture took 0 passes). Alternative still open: the vertex colours are zero because vertex data was read wrongly after the address-space change (see 8).

**What the 30 s gap follows [log].** The op 0x38 before the gap is a REDEFINE of task 2, the long-lived main graphics task (all 6,000+ commands, mapping 11/12 swaps), with a new root page table; objects of the old space are dropped (ref 16 = 64x64 RGBA16F render target last used at 39.4 s is "rebuilt" once, a consequence of the root change, not an independent fault; which draw used it is not in the log). The same sequence is in run 232711-557 (task 2 REDEFINED at +123,983 ms, then gap 30,245 ms, then op 0x43 and 2 more swaps). In the run with 7,394 swaps (024144-876) tasks 4 and 7 are REDEFINED at +87,291 / +125,804 ms and the guest issues op 0x44, then ops 0x08/0x43 within 2-5 s: no gap. The Language run 090856-294 has no REDEFINE at all. Reading that fits the facts and is NOT proven: a process owning task 2 (the GPU client that drew Hello) is replaced; the replacement needs ~30 s before it draws (a respawn/start-up wait on the guest side), and its first frame is an empty screen with a cursor. Which guest process and why it was replaced (crash, deliberate exec, setup step), whether Henge/lagfx influenced it, and where the 30 s comes from are [open]. No host fault, timeout or failed command precedes it (cq_failed 0, timeouts 0, fault 0; cboot 54-58 s has no error/abort lines).

**Gap capture [src].** `lagfx_gap_capture_take_pass()` is called only in `wanted_focus_impl` under `on_gap_mode()` = `LAGFX_ARM64_DUMP_DATA_ON_GAP=1` (G7CloneBoot capture preset 3, already in APK ba64cd51 and the pinned workflow). The run used the ordinary capture window (scope per_blob_skip, its own exec_cap at exec 116/489), so the gap budget (8 passes / 3 swaps) was armed and expired unused: 0 passes is the expected outcome of the preset, not a defect of the gap capture. The ordinary window's exec_cap does not block preset 3 (separate named-pass budget). No code change is needed; the next device run must select preset 3.

**Next cheap evidence without a new APK:** a device run with capture preset 3 (named-pass budget) captures the passes after the gap including vertex data; plus an early click on Get Started (item 7 of the reviewer text).
