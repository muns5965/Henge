# Device test procedure (DRAFT, not run): the 30 s / 95 s gaps and progress after Language

Status: a plan only. Nothing here has been run, and no result is assumed. The point of the runs is to see which of several readings the log supports; each reading below is a question, not a finding.

Open items it serves: BOOT-001 (guest command gaps after the task 2 redefinition), INPUT-001 (when the guest applies the pointer), BOOT-002 (does the guest advance past Language when it gets input).

## 0. Fixed conditions for every run
- One build (the APK that contains the INSTR-001 / INSTR-002 diagnostics), same phone, same clone state restored the same way, same RAM / CPU / JIT settings, GPU diagnostic captures OFF (they change timing), network setting recorded in the notes and kept the same in all runs.
- Diagnostics default ON; do not change `G7_DIAG_*` between runs. The first `g7-diag-knobs:` line of each log proves what was on.
- Run length: 400 s each (enough to cover the first gap, the second gap and 200 s+ on the Language screen); stop with the normal quit so the final lines are written.
- Write down for every input: the wall clock time you pressed, and the screen state you saw. The log's `INJECT` lines carry `t_ms` and `mono_ms`; use them, not your stopwatch, for the analysis. If an input is sent from the app's own screen (not `inject`), the log still shows it as an `INJECT:` line.
- Do not touch the screen outside the listed inputs. Do not wait for results before the run ends.
- Keep the raw log, `g7_perf.csv`, the saved frames. Name each run `A1..E1` in the notes.

## 1. The runs (timing corrected after review a8d2a7d6)

Reference timeline of the only S26 run so far (20261217-025725-013, VM elapsed time, not app time): first PVG frame swap ~29.9 s, task 2 REDEFINE 58.457 s, first command gap ends ~88.6 s, Language window seen ~190 s. A click "45-55 s after the first PVG frame" would land at ~75-85 s, i.e. INSIDE the first gap, so the first draft was wrong. Rules that replace it:
- Click as soon as the screen state wanted is VISIBLE (Hello with the button, or Language), within 3-5 s (Hello) or 5-10 s (Language). Read the state from the screen, not from a stopwatch.
- After the click observe at least 60-120 s.
- Afterwards compare the logged click time (`INJECT` `mono_ms`) with the REDEFINE time and the gap boundaries (`g7-gap*`, converted per `instr001-time-axes.md`). A click that falls after the REDEFINE belongs to "click in the gap", not to the normal-part test; say so in the notes instead of repeating the run with other timing.
- Keep app elapsed time and VM elapsed time apart in the notes; the logs give both (`t_ms` runner, `mono_ms`).

| Run | Input | Purpose |
|---|---|---|
| A: Hello, normal part | One click on "Get Started" (about guest 960,980 in 1920x1080; use the position the app maps to it) 3-5 s after the Hello screen with the button is visible (expected before the REDEFINE, ~30-58 s VM time on the earlier run). Then no more input. | Does input in the normal part change when the gap starts, how long it lasts, or what follows? |
| B: Language screen, prompt | Click one language 5-10 s after the Language screen is visible, then "Continue/Next" (or what the screen offers) 5 s later. Then nothing; observe at least 120 s. | Does the guest advance past Language when it gets input promptly? |
| C: keyboard | Same timing as B, with the `enter` key once (key name `enter`), 10 s later `tab` then `enter`, instead of clicks. Observe at least 120 s. | Is the keyboard path accepted when the pointer path is not? |
| D: control | No input at all for the whole run. | The baseline for the gap lengths and for the counters. |
| E: long wait (separate control, run only after A-D) | No input until Language has been displayed for 200 s or more, then the clicks of B. Run length extended accordingly (about 600 s). | Does the same input behave differently after a long wait? Kept apart so it does not eat the observation time of B. |

If the screen does not reach Language within the run length in a run, say so in the notes and do not repeat the run with different timing in the same session (extra runs go on a separate list). Run length for A-D: 400 s (Language ~190 s on the earlier run + 10 s + 120 s observation fits); E: 600 s.

## 2. What to read in each log (and what each reading would mean only if it is seen)

All times converted to `mono_ms` with the anchors in `instr001-time-axes.md` before comparing two lines.

### 2.1 Gap boundaries
- Library lines `g7-gap: n=.. gap_ms=..`, `g7-gap-swap`, `g7-gap-final` give the gap start and end in the library's `+Nms`. Convert with `g7-clock-anchor`. The anchor is an assumption (see the time-axes document); also compare with `FRAME-STAMP` / `SCREEN-HISTORY` `t_ms` changes, which are in the runner's own clock.
- Record: gap start, gap end, length, previous / next op, number of gaps; and the same for run D.

### 2.2 What the vCPUs were doing during a gap: `g7-wfi`, `g7-pc-hist`, `g7-vtime`, `g7-diag-top`
- `g7-wfi` (per vCPU, per 10 s window): `in`/`out`, `timeout` vs `woken`, `no_timer`, `masked`, `until_ms min/max/last`, `cntv_left_ms`, `cntp_left_ms`, `sleep_ms`.
  - If `until_ms` stays large (more than the 10 ms cap of one WFI) for the whole gap, the guest has a timer armed for that far ahead. If `no_timer` is high, no timer was armed at those entries. If `timeout` is high and `woken` ~ 0, nothing woke the vCPU but the engine's own 10 ms cap. If `until_ms` is small and repeatedly negative, an armed timer is already due. These are the four things this line can tell apart; none is expected in advance.
  - Compare the window containing the gap with the same time window of run D and with the windows before and after.
- `g7-pc-hist`: which 16 MiB address buckets (EL1/EL0) the vCPUs were sampled in, and the `wfi/` entries (where they went to sleep). A vCPU that is sampled only at one wfi bucket during the gap vs. one that is sampled elsewhere distinguishes "asleep" from "running somewhere". Sample counts are per dispatch, not per second (see header note).
- `g7-vtime`: `ratio` over the gap windows. Reading: 1.000000 means guest virtual time advanced with host time; anything else means the counter or CNTVOFF moved differently from the host clock.
- `g7-diag-top` (`|| vcpu=` section lists every `hv-vcpu*` thread): `blkio_ms` of the vCPU threads in the gap windows. `n/a(delayacct=0)` or `n/a(delayacct=?,zero)` means the wait cannot be read on this kernel; do not read it as "no wait". Also `ut_ms`/`st_ms` (CPU of the vCPU thread) and `maj` (major faults) in the same windows.
- `g7-mem`, `g7-mem-1s`, `g7-diag` (swap in/out, PSI, `pgmajfault`) for the same windows: whether the process was paging while the gap lasted.
- Existing: `wd` / `wd-cpu` (which wait a vCPU is in, `age_ms`), `g7-lock`, `gfx-ch` (ring pointers): whether the host side is blocked.

### 2.3 Input and the guest's pointer: INJECT / INPUT-POS / `cursor-fb change`
- For every input: the `INJECT:` / `INPUT-POS` lines' `mono_ms` (sent), the `hengevm: pvg-lite: cursor-fb change` lines' `mono_ms` (when the guest's feedback word changed), the `after_ms` of `INPUT-POS`, and the mouse/keyboard `delivered` / `recycled` counters in the same lines.
- Per input record: sent -> first feedback change (ms or none within 5 s), and which `why=` (first, resume, visibility, jump, periodic) the line has. `resume` marks a change after at least 1 s without one.
- Compare input times with gap boundaries from 2.1 (inside the gap / outside / within 0.5 s of its start or end), for A, B and C, and the same time-of-run in D (no input).

### 2.4 Progress after Language (B, C)
- `FRAME-STAMP` / `SCREEN-HISTORY` hash changes after the inputs, new swaps (`g7-pvg-swap`, `g7-gpu-display` swap counters), `g7-gap` events after the inputs, the saved frames. Record the first frame that differs after each input and the time from the input.
- Also record whether any `g7-wfi` window after the inputs differs from the windows before them (`woken` count, `until_ms`).

## 3. Comparison table to fill (one row per run and per gap)

| Run | Gap n | Start (mono_ms) | End | Length | Input inside? (list) | `g7-wfi`: timeout / woken / no_timer / until_ms range in the gap windows | `g7-vtime` ratio | vCPU `blkio_ms` | First feedback change after each input (ms) | Frame change after each input (ms) |
|---|---|---|---|---|---|---|---|---|---|---|

Conclusions are written only from filled cells; cells that cannot be read (no line, `n/a`, `none`) stay marked as unreadable, not as zero.

## 4. What this procedure cannot tell
- Whether the guest's own software is waiting for a service: the lines show timers, wake reasons, addresses and counters, not guest-internal state.
- Exact offsets between the library clock and the runner clock (anchor is a source-reading assumption).
- Anything about a different phone, kernel (delay accounting), or RAM setting.
- Overhead on the device of the diagnostics (host numbers only: see `tests/bench_idlediag.c`).

## 5. Language window (800x600) and input mapping: static analysis and what to read next time

Scope: static reading of the S26 run 20261217-025725-013 material (`/tmp/r3`: cboot log, lagfx log, `run-20261217-025725-013/index.txt`, ledger entries 591-593) and of the sources. Nothing here was run on a device by this analysis. No correction, forcing, resolution change or HiDPI change is proposed; this section only says what to read.

### 5.1 Why 800x600: evidence (confirmed = written in a log line of that run; estimated = reading of it)

Confirmed in the run material:
- The host announced one mode only: `g7-display-mode: event=announce ... advertised=1920x1080 physical_mm=400x225 mode_count=1 hz=60` (cboot line 172). Every later `swap_mapping_change` line says `advertised=1920x1080`. The host never offered 800x600 or 960x540.
- In the capture index the render passes of the Language stage are of two kinds. Passes 149, 153, 157 have `w=800 h=600`; their attachments are `w=800 h=600`; the draw coordinate lines say `guest_vp_set=1 guest_vp=0,0,800,600 guest_sc_set=1 guest_sc=0,0,800,600` and the scissors inside them are 20,509,760,71 / 20,231,249,278 / 516,231,264,278 / 20,20,760,211 (all inside 800x600). `guest_vp_set=1` / `guest_sc_set=1` mean the viewport and scissor were set by the guest's own commands in that pass, not derived by the host. Passes 150-152 and 154-156 are `w=1920 h=1080` with `guest_vp=0,0,1920,1080`.
- Passes 154-156 (1920x1080) carry in their texture list `w=846 h=646` (ref 107, tight) and `w=800 h=600` (ref 96): an 800x600 content surface and an 846x646 surface (800x600 plus 23 pixels each side) are inputs of the full-screen passes.
- The valid area in the saved last frame is (0,0)-(800,600) of a 1920x1080 frame (ledger 591); the last PNG is identical to swap 157.
- Earlier stages in the same run also show 960x540 passes (75, 77, 79, 92, 94, 96) and 1224x804, 2184x1344, 242x137 passes: the guest draws surfaces of many sizes into a 1920x1080 screen target.

Reading (estimated, not proven by these lines): the 800x600 (and 846x646) surfaces are guest-chosen window-sized render targets, composited by the guest into the 1920x1080 screen target. The host-observed lines contain no scale factor, no crop and no resize of the PVG surface. What is NOT in the run: the vertex buffer / quad of the composite draw in passes 154-156 (no capture of it was taken), so the window's position on the 1920x1080 screen (origin at 0,0 as the valid-area measurement suggests, or elsewhere) and any scale between the 800x600 texture and its screen quad are not read from a log line. DISP-001 stays open for exactly that reason; capture preset 3 over swaps 154-157 is the next evidence.
Not decided by this run: why the guest chose a window of this size (guest software decision, not visible in host lines).

### 5.2 Input path and the numbers that were seen (confirmed from source and log)

Path: `inject click X Y` -> `host/input_inject.c` (absolute job, `report_pos`) -> `hv_vm_mouse_abs(x, y, dw, dh)` in `host/vm.c` -> `hv_xhci_tablet_scale(p, size)` -> USB tablet report with X and Y absolute in 0..0x7fff (QEMU usb-tablet descriptor in `devices/xhci.c`). `dw,dh` is the app picture (`display 1920 1080` was sent at the start of the run); the guest space in the INPUT-POS line comes from `hv_vm_pointer_space` = the mode the guest was told (1920x1080). Tablet units = round(p * 32767 / (size - 1)).
- Click 4 `961,959` -> units 16409,29123 (exactly what `xhci-tablet: pos=16409,29123` shows, cboot line 4710).
- Click 5 `1796,709` -> units 30667,21531 (the `xhci-tablet pos=` of the later BLACKWATCH line 5802 is the same, i.e. no later position report was sent).
- The unit value does not depend on the guest's screen size: the host only knows the 0..0x7fff range. The pixel the guest turns it into is the guest's own mapping.
- Where the guest feedback word (+0xe00) tracked, it matched the 1920x1080 target one to one: `move_done` for 1141,663 / 1489,398 / 1412,417 / 1796,709 all show `error=0,0` (these are before the Language stage). So at that stage the guest's tablet-to-pointer mapping was 0..0x7fff over 1920x1080, with +0xe00 in the same pixel space (estimate for the reason: the equality of target and feedback; the guest's own conversion is not logged).
- Clicks 1-3 (973,987 / 960,964 / 962,961) were sent while the feedback word was frozen at 1451,520 (error 478,-467 etc.); click 4 with `guest_pointer=4,4 error=-957,-955`. The log therefore shows feedback state, not whether the guest accepted the click.

### 5.3 No input at the Language window in this run (confirmed)
Every `INJECT` line with a position or a button in the run is before line 4923 (loop time about 90-93 s by the nearest `g7-mem t=` line). After that only `up` commands with `up: no button was held` (lines 4926-4929 and 5375-5382, about 140 s). The Language swaps 155 and 157 (ledger 591, PVG time 189.95 s and 193.30 s; the PVG axis and the loop axis differ, see `instr001-time-axes.md`) are after the last position/button input. So this run contains no click on the Language screen, and nothing in it can say whether a click on that screen would arrive. This is a statement about what the run contains, not a result about the mapping on that screen.

### 5.4 Calculation table: what must be assumed for a click on the Language screen to arrive (corrected)
One target for every row: the guest pixel (400,545), a point of the 800x600 window placed at the screen origin (0,0) (inside the lower bar scissor 20,509,760,71 seen in 5.1). The window position is itself unconfirmed (5.1); the table only fixes the target so rows can be compared. Tablet units = round(p * 32767 / (span - 1)) over the assumed mapping space; "guest reads" = round(units * (span - 1) / 32767).

| Assumed guest mapping space | What the app must send (app picture 1920x1080) for the guest to read (400,545) | Tablet units for (400,545) | Result for click 4 (units 16409,29123): guest reads | Inside the 800x600 window at (0,0)? |
|---|---|---|---|---|
| 1920x1080 (what the earlier desktop stage showed) | 400,545 | 6830,16551 | 961,959 | no (x 961 >= 800, y 959 >= 600) |
| 960x540 | y=545 is outside this space (max 539): (400,545) cannot be read there; x alone would be 400 -> unit 13667 | x 13667; y not representable for 545 | 480,479 | yes (0<=480<800, 0<=479<600) |
| 800x600 (units span the window) | the units must be 16404,29813, which the host sends only if it treats the screen as 800x600 (it does not: app picture 1920x1080) | 16404,29813 | 400,532 | yes |

Reading the table (arithmetic is confirmed; which row is true is NOT known): click 4 aimed at the stage before, so inside or outside the window is only a property of the assumed mapping: outside for 1920x1080, inside for 960x540 (480,479) and inside for 800x600 (400,532). For a click aimed at (400,545) the units are 6830,16551 if the mapping is 1920x1080; if the guest used another space the same units are read differently (960x540: 200,272; 800x600: 167,303). The earlier error=0,0 lines favour the 1920x1080 row for the desktop stage (estimate, not shown for the Language screen).

Two Language clicks give two different coordinate pieces of evidence: the language selection click (a list row) and the Next/Continue click (the lower bar). Their feedback x,y (cursor-fb change), `error` and tablet units can be solved for the mapping separately in x and y; one point cannot separate the rows (see the decision rule in 5.5).

Pointer arrival is not click success. Five stages, each read from its own line; a later stage is only valid if the earlier ones are present:

| Stage | Question | Where to read it | Passes when |
|---|---|---|---|
| 1 Request | was the input accepted and sent | `INJECT-CMD ... queued` and `INJECT: INPUT-POS move_sent` / `at_button_down` | line present with the requested coordinates |
| 2 Guest receipt | did the guest xHCI driver take the report | `xhci-tablet: ... delivered= pending=0 guest_consumed=yes` | `delivered` rises, `pending` back to 0 (does not show a pointer move) |
| 3 Position | did the pointer reach the target | `INPUT-POS at_button_down` `error=` and `feedback=confirmed` without `FROZEN`; `cursor-fb change` x,y | error within 1.5 px, confirmed |
| 4 Button effect | did the click act | `after_button_up`, then a selection or screen change (new swap, `FRAME-STAMP` change, selected row visible in the saved frame) | visible change tied to the click time |
| 5 Progress | did the setup proceed | next stage frame after Language selection plus Next (new window, swap counters) | the screen after Next differs from the Language window |

A failure is attributed to the first stage that fails; stage 3 passing with stage 4 failing means the pointer arrived but the click had no effect (or the target was not an active control), which is not a mapping error.

### 5.5 What to read in this APK's device-test log to tell whether input was right at the Language screen
Send the planned Language inputs only after the Language window is visible (a swap after the last one of the stage shows it: `g7-pvg-swap` / `g7-gpu-display` counters, `FRAME-STAMP` change), and log the target the click is aimed at in window-local and screen terms in the test notes (no estimate by the reader).
1. `ui_runner_vm_clone INJECT: INPUT-POS at_button_down` and `after_button_up` for each click: `requested_in_app_picture`, `app_picture=1920x1080`, `guest_space=1920x1080`, `target_in_guest_space` (equal to requested if the two spaces match), `guest_pointer` and `error`, `feedback=confirmed` or `not-confirmed`, and `,FROZEN` / `,open-loop` suffixes. Arrival is read as `error` within 1.5 px and `confirmed` without `FROZEN`. `guest_pointer=4,4` (reset value) or a value equal to an old one means no usable feedback at that time, not a miss.
2. `hengevm: pvg-lite: cursor-fb change #n ... word= x= y= flag= ... mono_ms=`: x,y of the first change after the send, compared with the `target_in_guest_space` of the same input; `flag` is the visibility byte. Equal x,y = the guest applied the position in that space. A constant x,y after the send = the guest did not apply it (frozen), with the time of the last change.
3. `xhci-tablet: ... pos=U,V ... events= delivered= pending= guest_consumed=`: U,V must equal round(x*32767/1919), round(y*32767/1079) of the input; `pending=0` and rising `delivered` = the reports left the host queue; `guest_consumed=yes` is not a proof of a pointer move (its own text says so).
4. The surface that the guest draws: `cap_pass ... w= h=` and `cap_draw_coord ... guest_vp= guest_sc=` of the passes at the Language swaps (library capture lines, as in 5.1), and the mode lines `g7-display-mode: event=announce ... advertised=` / `guest_ack`. Needed together with item 1 to decide which row of 5.4 is true: the guest-read position (item 2) of the same input, divided by the units of item 3.
5. After the click: new swaps or a frame hash change within the following seconds (2.4). If the pointer moved as in 2 but the screen did not change, the click was received at a place with no effect; if neither moved, see 2.
Decision rule: the row of table 5.4 whose "read back" column equals the x,y of item 2 for two or more inputs at different positions is the guest mapping. One position alone cannot separate the rows.

### 5.6 Minimal read-only instrumentation to propose (not implemented; needs separate approval)
- At each `at_button_down`, append to the INPUT-POS line the raw tablet units sent (U,V from `hv_xhci_tablet_scale`) and the id of the newest display swap (`swap_id`) seen by the host at that moment, so the input is tied to the frame that was on screen without matching clock axes. Source: `host/input_inject.c` (units are computable from c->x/c->y/j->dw/j->dh; swap_id from `devices/pvg_lite.c`), no change in behaviour.
- A one-time `g7-display-mode`-style line at each new guest render-target size seen in a swap (host-observed: width, height, swap_id, mono_ms). Log-only, in `devices/pvg_lite.c` where the swap descriptor is read.
- Not proposed: any change of the announced mode, scale, physical size, pointer space or guest-space estimate.

### 5.7 What this section cannot establish
- Which guest-side mapping the Language screen uses (5.4 rows): no input was sent on that screen in the run.
- The window position and scale in the composite (no vertex/quad capture of passes 154-156).
- Why the guest picked an 800x600 window.
- The clock relation between the loop `t=` axis and the PVG axis for this run beyond the source reading in `instr001-time-axes.md`.
