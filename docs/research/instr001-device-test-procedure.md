# Device test procedure (DRAFT, not run): the 30 s / 95 s gaps and progress after Language

Status: a plan only. Nothing here has been run, and no result is assumed. The point of the runs is to see which of several readings the log supports; each reading below is a question, not a finding.

Open items it serves: BOOT-001 (guest command gaps after the task 2 redefinition), INPUT-001 (when the guest applies the pointer), BOOT-002 (does the guest advance past Language when it gets input).

## 0. Fixed conditions for every run
- One build (the APK that contains the INSTR-001 / INSTR-002 diagnostics), same phone, same clone state restored the same way, same RAM / CPU / JIT settings, GPU diagnostic captures OFF (they change timing), network setting recorded in the notes and kept the same in all four runs.
- Diagnostics default ON; do not change `G7_DIAG_*` between runs. The first `g7-diag-knobs:` line of each log proves what was on.
- Run length: 400 s each (enough to cover the first gap, the second gap and 200 s+ on the Language screen); stop with the normal quit so the final lines are written.
- Write down for every input: the wall clock time you pressed, and the screen state you saw. The log's `INJECT` lines carry `t_ms` and `mono_ms`; use them, not your stopwatch, for the analysis. If an input is sent from the app's own screen (not `inject`), the log still shows it as an `INJECT:` line.
- Do not touch the screen outside the listed inputs. Do not wait for results before the run ends.
- Keep the raw log, `g7_perf.csv`, the saved frames. Name each run `A1..D1` in the notes.

## 1. The four runs

| Run | Input | Purpose |
|---|---|---|
| A: Hello, normal part | One click on "Get Started" (about guest 960,980 in 1920x1080; use the position the app maps to it) once the Hello screen is visible, in the window about 45-55 s after the first PVG frame, i.e. before the first command gap starts. Then no more input. | Does input in the normal part change when the gap starts, how long it lasts, or what follows? |
| B: Language screen | No input until the Language screen has been displayed for 200 s or more. Then: click one language, then click "Continue/Next" (or whatever the screen offers), 5 s apart. Then nothing. | Does the guest advance past Language when it gets input after a long wait? |
| C: keyboard | Same as B for the wait; then the `enter` key once (key name `enter`), 10 s later `tab` then `enter`. | Is the keyboard path accepted when the pointer path is not? |
| D: control | No input at all for the whole run. | The baseline for the gap lengths and for the counters. |

If the screen does not reach Language within 400 s in a run, say so in the notes and do not repeat the run with different timing in the same session (extra runs go on a separate list).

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
