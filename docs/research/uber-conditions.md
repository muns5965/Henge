# Uber pair (VfxXgh / A2Xghfc): where the first Uber exec stalls - conditions from the existing logs

Read-only analysis of the 34-run log set already on file (no device test, no VM boot, nothing executed). Tooling: `tools/gpu-census.py`
(new `ux_*` columns, `--out-timeline`, summary table S5), host test `tools/gpu-census-test.sh`. Per-run data: `docs/research/gpu-census-uber-timeline.tsv`
(one row per run whose Uber pair was built, 14 rows; the same columns are also in `gpu-census-runs.tsv`).
Reproduce: `python3 -I tools/gpu-census.py --out-tsv R.tsv --out-timeline T.tsv --summary-md S.md <log dir> [<extracted zip dir>]`.
Line numbers are lines of the lagfx log without the upload prefix (`g7_lagfx_<cboot id + 1>.txt`; for 1795950764794 and 1795951220809 the lagfx id equals the cboot id).

Scope: the goal is the **common failure condition and the point where the pipeline stalls**, not a success condition. There is **no run with a verified correct Uber render** (0 of 14).

## 0. Corrections to earlier statements

* `clone-004` (1795954472564) is not a clean run. Its Uber exec fence was never signalled (ledger 145). This analysis adds a number to that: the hang was detected about 0.1 s before the host stopped the VM (section 3).
* "The 21 s after the first Uber draw" in ledger 145 / `gpu-census.md` is mostly the 20.1 s pipeline build plus the 2.0 s bounded wait of the same exec, not 21 s of observation after the hang. The observation after the hang is about 0.1 s.
* The wording "Uber exec fence unsigned (hang) -> DEVICE_LOST after" is only half of the picture. The logs show two shapes (section 2): in 6 of the 9 `clone-003` TU27/A840 runs DEVICE_LOST is returned **inside the same 2 s bounded wait** of the Uber exec (`exec_end` 2003-2011 ms, no `exec not finished` line), in the other 3 the wait expired and DEVICE_LOST was found only at a **later submit** (<= 0.3 s, <= 10.8 s, 2.2-13.5 s after the wait expired).
* "No run is known to have completed an Uber draw" needs one refinement: in two Turnip a7xx runs (A730 TU26 `1795881659671`, A725 TU27 `1795950764794`) the **first** Uber draw (target 242x8, fmt 44) is in an exec whose fence **was** signalled (`exec_end` 145 ms / 133 ms). Output correctness was not checked (no readback, `swaps gpu=0`), so this is "fence signalled", not "correct render". In both runs a **later** Uber draw on a larger target stalled (details in 2.3).

## 1. Classes used (six, as requested by the reviewer)

| class | meaning (log evidence) | runs |
|---|---|---|
| DELAYED_OK | the exec with the Uber draw completed inside its bounded wait (`phase=exec_end ms` < 1500) although the pipeline build stalled the engine for 17-54 s; output not verified | first exec of 1795881659671, 1795950764794 (2) |
| UNCONFIRMED_AT_END | the fence was not signalled inside the bounded wait (`g7-gpu-pending: exec not finished`, `vk wait: timeout`) and no DEVICE_LOST / hard timeout was logged before the run ended | 1795927374589, 1795954472564 (clone-004), 1795881659671 (later exec) (3) |
| HARD_TIMEOUT | `cq: GPU FAULT (hard timeout)` without DEVICE_LOST | 1795951220809 (1) |
| DEVICE_LOST | `VK_ERROR_DEVICE_LOST seen` after the Uber build | 10: the 9 TU27/A840 runs of clone-003 and 1795950764794 (A725 TU27) |
| OUTPUT_ERROR | fence signalled but image wrong | 0 determinable: no readback exists for any run whose Uber exec completed |
| OK | fence signalled, output verified | 0 |

The run class is the end state of the Uber pair for the run; the "first-exec class" column below is the outcome of the exec that carried the first Uber draw (they differ in 2 runs).
Classification is by `ux_class` / `ux_first_exec_class` in the TSV. An UNCONFIRMED_AT_END run is **not** claimed to be a future DEVICE_LOST (no such inference is made).

## 2. Per-run timeline: first Uber draw -> submit -> bounded fence wait -> stall -> fault

Times are lagfx uptime in seconds (the `+Nms` clock of `diag cmd`, `g7-gap`, `g7-gpu: t=+Ns`), not VM wall time. "exec arrival" is the command-arrival time of the stalled exec taken from the `g7-gap` line that
starts at it (prev command op 0x43, `next - prev == gap_ms`); `L` = the run's last command (g7-gap-final), `~` = only an anchor below the build line (lower bound). "hang at" = arrival + build_ms + the bounded wait
(`exec_end ms` when >= 1.5 s, otherwise an assumed 2000 ms, marked `*`; every stalled exec in the logs shows `exec_end` 2000-2022 ms, the limit of `lagfx_vk_wait_bounded`). Where the stall belongs to a **later** exec than the first one, only an anchor bracket is given.

### 2.1 What was drawn, with which attachments

| run (cboot id) | GPU / driver | clone | lagfx | async | build s | first Uber draw (pass.draw, pso, rt0, fmt) | stalled Uber draw | `g7-gpu-pending` listing of the stalled exec | n_bind / color_slots | earlier draws in that exec | Uber draws of lower pass before it |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1795881659671 | TU26.0.0/A730 | c001 | 0ab5cd30f | - | 34.2 | pass5.d2 pso27 242x8 fmt44 | later exec, Uber draw not identified (no pending listing in this log) | none in this log | ? / ? | 1 (draw idx) | - |
| 1795916675996 | TU27.0.0/A840 | c003 | 0ab5cd30f | - | 26.0 | pass12.d1 pso39 1920x1080 fmt97 | pass12.d1 pso39 1920x1080 fmt97 (assumed = first draw, no pending listing) | none in this log | ? / ? | 0 (draw idx) | none |
| 1795920852207 | TU27.0.0/A840 | c003 | 46d357591 | - | 36.5 | pass4.d2 pso40 960x24 fmt44 | pass4.d2 pso40 960x24 fmt44 (assumed = first draw, no pending listing) | none in this log | 32 / 2 | 1 (draw idx) | none |
| 1795922704504 | TU27.0.0/A840 | c003 | 46d357591 | - | 28.6 | pass12.d1 pso30 1920x1080 fmt44 | pass12.d1 pso30 1920x1080 fmt44 (assumed = first draw, no pending listing) | none in this log | 32 / 2 | 0 (draw idx) | none |
| 1795925082947 | TU27.0.0/A840 | c003 | fc3f99dc5 | - | 17.5 | pass11.d2 pso30 1920x1080 fmt44 | pass11.d2 pso30 1920x1080 fmt44 | L19956 failed: draws=2 fetch=1 target=1920x1080 pipes=12;30F | 32 / 2 | 1 | none |
| 1795925723032 | TU27.0.0/A840 | c003 | fc3f99dc5 | - | 36.4 | pass12.d1 pso39 1920x1080 fmt97 | pass12.d1 pso39 1920x1080 fmt97 | L19340 failed: draws=3 fetch=2 target=1920x1080 pipes=39F;36 | 32 / 2 | 0 | none |
| 1795927374589 | TU26.0.0/A730 | c001 | fc3f99dc5 | - | 34.4 | pass16.d2 pso70 1920x1080 fmt97 | pass16.d2 pso70 1920x1080 fmt97 | L38988 unfinished: draws=2 fetch=1 target=1920x1080 pipes=74;70F | 32 / 2 | 1 | none |
| 1795950764794 | TU27.0.0/A725 | c001 | a8ff89a20 | - | 25.0 | pass5.d2 pso27 242x8 fmt44 | pass10.d1 pso27 1920x48 fmt44 | L24024 unfinished: draws=1 fetch=1 target=1920x48 pipes=27F | 32 / 2 | 0 | 242x8/fmt44@pass5 |
| 1795951220809 | TU26.0.0/A725 | c001 | a8ff89a20 | - | 31.8 | pass12.d1 pso51 1920x48 fmt44 | pass12.d1 pso51 1920x48 fmt44 | L24901 unfinished: draws=1 fetch=1 target=1920x48 pipes=51F | 32 / 2 | 0 | none |
| 1795954472564 | TU27.0.0/A840 | c004 | 75ff8feee | - | 20.1 | pass4255.d2 pso86 1920x1080 fmt97 | pass4255.d2 pso86 1920x1080 fmt97 | L210157 unfinished: draws=2 fetch=1 target=1920x1080 pipes=14;86F | 32 / 2 | 1 | none |
| 1795959628507 | TU27.0.0/A840 | c003 | 75ff8feee | - | 22.2 | pass4.d2 pso40 960x24 fmt44 | pass4.d2 pso40 960x24 fmt44 | L21462 unfinished: draws=3 fetch=2 target=960x24 pipes=45;40F | 32 / 2 | 1 | none |
| 1795969353071 | TU27.0.0/A840 | c003 | bea9e5ca5 | - | 36.2 | pass3.d2 pso37 960x24 fmt44 | pass3.d2 pso37 960x24 fmt44 | L20622 unfinished: draws=3 fetch=2 target=960x24 pipes=42;37F | 32 / 2 | 1 | none |
| 1795970112183 | TU27.0.0/A840 | c003 | bea9e5ca5 | ON | 53.9 | pass9.d2 pso40 960x24 fmt44 | pass9.d2 pso40 960x24 fmt44 | L383285 failed: draws=3 fetch=2 target=960x24 pipes=45;40F | 32 / 2 | 1 | none |
| 1795975331620 | TU27.0.0/A840 | c003 | d80332738 | ON | 38.4 | pass6.d1 pso28 1920x1080 fmt97 | pass6.d1 pso28 1920x1080 fmt97 | L501674 failed: draws=1 fetch=1 target=1920x1080 pipes=28F | 32 / 2 | 0 | none |

Notes: "assumed" = older lagfx without `g7-gpu-pending` lines: the stalled draw is assumed to be the first Uber draw (the DEVICE_LOST follows the build within one exec: `exec_end` 2003-2011 ms). The pipeline is always the framebuffer-fetch variant
(`framebuffer_fetch=1 n_bind=32 color_slots=2` where logged; the fetch pipeline has 2 colour slots = the 2 input attachments). `async` rows: the Uber build runs off-thread, so the arrival time is a lower bound.

### 2.2 How the stall ended and what had happened by then

| run | exec arrival (lagfx s) | hang at (lagfx s) | how the stall ended | hang->lost s | at the stall: draws / execs / passes / swaps(gpu/total) | run end s | obs. after hang s | first-exec class | run class |
|---|---|---|---|---|---|---|---|---|---|
| 1795881659671 | 49.1 | 83.7..86.4(bracket) | no fault line until run end | - | 12 / 6 / 5 / 0/0 | 177.9 | 94.2 | DELAYED_OK | UNCONFIRMED_AT_END |
| 1795916675996 | 16.8 | 44.8 | DEVICE_LOST later_submit (t 55.7..55.7) | 10.8..10.8 | 23 / 12 / 12 / 2/2 | 178.7 | - | DEVICE_LOST | DEVICE_LOST |
| 1795920852207 | 20.3 | - | DEVICE_LOST same_exec_wait (t 58.8) | 0 (inside the same bounded wait) | 10 / 4 / 4 / 2/2 | 178.4 | - | DEVICE_LOST | DEVICE_LOST |
| 1795922704504 | 15.9 | - | DEVICE_LOST same_exec_wait (t 46.5) | 0 (inside the same bounded wait) | 26 / 12 / 12 / 3/3 | - | - | DEVICE_LOST | DEVICE_LOST |
| 1795925082947 | 18.1~ | - | DEVICE_LOST same_exec_wait (t 18.1..37.0) | 0 (inside the same bounded wait) | 20 / 12 / 11 / 3/3 | 298.8 | - | DEVICE_LOST | DEVICE_LOST |
| 1795925723032 | 14.5 | - | DEVICE_LOST same_exec_wait (t 53.0) | 0 (inside the same bounded wait) | 23 / 12 / 12 / 2/2 | 179.1 | - | DEVICE_LOST | DEVICE_LOST |
| 1795927374589 | 85.6 | 121.9 | no fault line until run end | - | 30 / 120 / 16 / 2/2 | 177.7 | 55.7 | UNCONFIRMED_AT_END | UNCONFIRMED_AT_END |
| 1795950764794 | 30.0 | 55.3..57.8(bracket) | DEVICE_LOST later_submit (t 57.8..57.8) | 0.0..2.5 | 12 / 6 / 5 / 0/0 | 178.9 | - | DELAYED_OK | DEVICE_LOST |
| 1795951220809 | 28.3 | 62.1 | cq hard timeout (no DEVICE_LOST) | - | 25 / 13 / 12 / 0/0 | 178.8 | 116.7 | HARD_TIMEOUT | HARD_TIMEOUT |
| 1795954472564 | 158.2L | 180.3L* | no fault line until run end | - | 4271 / 6476 / 4255 / 2119/2119 | 180.4 | 0.1 | UNCONFIRMED_AT_END | UNCONFIRMED_AT_END |
| 1795959628507 | 14.5 | 38.7 | DEVICE_LOST later_submit (t 39.0..39.0) | 0.3..0.3 | 10 / 4 / 4 / 2/2 | 179.0 | - | DEVICE_LOST | DEVICE_LOST |
| 1795969353071 | 16.8 | 55.0 | DEVICE_LOST later_submit (t 68.5..68.5) | 13.5..13.5 | 9 / 3 / 3 / 2/2 | 178.8 | - | DEVICE_LOST | DEVICE_LOST |
| 1795970112183 | 81.0~ | - | DEVICE_LOST same_exec_wait (t 85.9..87.9) | 0 (inside the same bounded wait) | 18 / 62 / 57 / 4/6 | 178.6 | - | DEVICE_LOST | DEVICE_LOST |
| 1795975331620 | 50.0~ | - | DEVICE_LOST same_exec_wait (t 53.0..55.0) | 0 (inside the same bounded wait) | 20 / 63 / 61 / 1/6 | 179.1 | - | DEVICE_LOST | DEVICE_LOST |

### 2.3 Evidence lines

| run | build (slow-vk / inferred) | first Uber draw line | stalled-exec pending line | wait timeout line | DEVICE_LOST / hard line |
|---|---|---|---|---|---|
| 1795881659671 | :18896 (inferred(gpu-slow)) | :18957 | - | :23284 | - |
| 1795916675996 | :19266 (inferred(gpu-slow)) | :19323 | - | :19295 | :20563 |
| 1795920852207 | :21425 (slow-vk) | :21467 | - | - | :21444 |
| 1795922704504 | :20252 (slow-vk) | :20321 | - | - | :20288 |
| 1795925082947 | :19943 (slow-vk) | :19988 | :19956 | - | :19952 |
| 1795925723032 | :19305 (slow-vk) | :19370 | :19340 | - | :19336 |
| 1795927374589 | :38980 (slow-vk) | :39019 | :38988 | :38986 | - |
| 1795950764794 | :18920 (slow-vk) | :19680 | :24024 | :24021 | :24043 |
| 1795951220809 | :24885 (slow-vk) | :24934 | :24901 | :24898 | :266130 |
| 1795954472564 | :210146 (slow-vk) | :210200 | :210157 | :210154 | - |
| 1795959628507 | :21436 (slow-vk) | :21491 | :21462 | :21458 | :21517 |
| 1795969353071 | :20596 (slow-vk) | :20650 | :20622 | :20618 | :41055 |
| 1795970112183 | :383203 (slow-vk) | :404925 | :383285 | - | :383278 |
| 1795975331620 | :501617 (slow-vk) | :534973 | :501674 | - | :501669 |

## 3. Is clone-004 "observation too short"?

Facts (all from the logs of `1795954472564`):
* First Uber draw is pass **4255** (`g7-draw: new ... pass=4255 draw=2 pso=86 ... rt0=1920x1080 fmt=97`, :210200) - the 003 runs reach their first Uber draw at pass 3-16. Before it the run executed 6476 execs / 4271 draws / 2119 swaps without any fault (all GPU-resolved, `written_back` 2119).
* The Uber exec arrived at lagfx uptime **158.2 s** (g7-gap-final `last_cmd_at=+158184ms`); the build took 20.121 s (:210146), the bounded wait expired at about **180.3 s** (158.184 + 20.121 + 2.0); `g7-gap-final now=+180421ms`, cboot `VERDICT stop_kind=time-limit uptime_s=181`.
* Therefore the observation window **after the hang is about 0.1 s** (not 21 s). The 21 s are build + wait of the same exec.

Comparison with the three `clone-003` runs where the 2 s wait expired without -4 and DEVICE_LOST appeared later: **<= 0.3 s** (1795959628507: hang ~38.7 s, DEVICE_LOST at the very next exec submit, +39.0 s, :21517), **<= 10.8 s** (1795916675996: hang ~44.8 s, no exec in between, DEVICE_LOST at the next exec submit +55.7 s, :20563), **2.2 .. 13.5 s** (1795969353071: hang ~55.0 s; two further execs were submitted: #4 at +56.2 s (a non-Uber draw on the same 960x24 target, no timeout logged, :26306) and #5 at +57.2 s (a second Uber fetch pipeline, pipe_ref 35, 1920x1080 fmt 97, `exec not finished` :40752); DEVICE_LOST at the third submit #6, +68.5 s, :41055). These are the times at which a submit was *refused*; the driver-side time of the fault is only bracketed.

Verdict: **observation time insufficient is the most consistent reading, not proven.** 004 sits in the same state as the other three runs 0.1 s after the wait expired (fence unsignalled, no DEVICE_LOST yet); the shortest delay at which another run showed DEVICE_LOST is 0.3 s, longer than 004's window. No log shows what would have happened if 004 had run longer, and nothing here says it "would have" ended in DEVICE_LOST. Observed delays are <= 0.3 s, <= 10.8 s and 2.2-13.5 s, so even a window of a few seconds would not have been enough to tell; the verdict stays an inference.
What does distinguish 004 is the guest path: the Uber pipeline appears after ~4250 passes (158 s) instead of within the first 3-16 passes (14-20 s) - the guest was in a different state when it reached the Uber draw (whether that matters is not shown).

## 4. Common conditions that the logs support (observations, not causes)

O1. **Every Uber pipeline build succeeds (14/14 on Turnip, 10/10 on A840 TU27) and the exec that carries the first Uber draw is where it ends**: 12 of 14 first Uber execs did not complete cleanly (9 DEVICE_LOST, 1 hard timeout, 2 unconfirmed); the 2 that completed (242x8 target) were followed by a stall at the next larger Uber draw (O3). Run classes: 10 DEVICE_LOST, 1 HARD_TIMEOUT, 3 UNCONFIRMED_AT_END.
O2. **The stalled exec always contains the framebuffer-fetch Uber pipeline** (`fetch_draws>=1`, `pipe_ref` = the pipe from `g7-pipe-built`, `n_bind=32`, `color_slots=2`) in the 10 runs that have a pending listing (4 older runs have none). 7 of the 10 stalled execs also contain another, non-fetch pipeline; 3 contain only the fetch pipeline (`1795950764794`, `1795951220809`, `1795975331620`), so the non-fetch draws are not the common factor.
O3. **Target size / format**: the stalled target is 960x24 fmt 44 (4 runs, 1 assumed), 1920x1080 fmt 44 (2, 1 assumed), 1920x1080 fmt 97 (5, 1 assumed), 1920x48 fmt 44 (2); 1 run (1795881659671) has no identified stalled draw. **The only fence-signalled Uber draws are on 242x8 fmt 44** (first Uber draw of 1795881659671 and 1795950764794); the same pipeline object (`pso=27`) then stalled on 1920x48 fmt 44 in the A725 run (pending listing `27F`, :24024). All other Uber draws (>= 960x24) stalled. Fmt 44 and fmt 97 both stall, 960x24 and 1920x1080 both stall.
O4. **No dependence on lagfx options**: the stall appears with SPIR-V variants 354 KB / 272 KB / 255 KB, SSA on/off, async on/off, raster-order off + compute off, so these are not the common factor (the single-run results remain single runs).
O5. **No dependence on the number of earlier draws in the exec or on swaps**: stalls happen with 0 or 1 earlier draw in the exec, after 0-6 swaps (all runs but 004) and after 2119 swaps (004).
O6. **How a fault is surfaced depends on the driver build**, not on the Uber pipe: TU27 (A840, A725): DEVICE_LOST (same wait or next submit; 10/10 where observed long enough); TU26 A725: hard timeout 20 s after the hang although 132 later execs were submitted without -4 (`1795951220809`, hang ~62 s -> `:266130` after the `t=+82s` stat); TU26 A730: no further exec was submitted for 55.7 s (`exec_received` stays 120) and nothing was logged (`1795927374589`).

## 5. Reproducible hypotheses (not facts)

H1 (size dependence). The stall depends on the render target / render area size of the fetch-Uber draw (completes at 242x8, stalls from 960x24 up). Evidence: O3, two runs on a7xx-class GPUs only (A730, A725). Counter-evidence: none in the logs, but only 2 completed cases, both on a7xx, none on A840. Reproduce: `pipeline-repro --draw` of the captured Uber pair with render area / attachment size swept over 242x8, 960x24, 1920x48, 1920x1080 (needs the device; not done, no device claim made here).
H2 (DEVICE_LOST is only surfaced by a later queue operation). The stall first shows as an unsignalled fence; the lost state is then reported by a vkQueueSubmit / fence wait, so the measured "hang -> DEVICE_LOST" values (0 inside the wait, <= 0.3, <= 10.8, 2.2-13.5 s) are partly when lagfx next touched the queue. Evidence: 1795927374589 (A730 TU26) submitted nothing for 55.7 s after its hang and logged no loss; in 1795969353071 two submits after the hang were accepted (#4, a non-Uber exec, completed; #5, a second Uber draw, stayed unsignalled), the third was refused, so the fault marking is not simultaneous with the wait expiry either, and the queue was not dead for non-Uber work right after the first stall (one run, one exec). Not settled: whether the marking time is a driver timer. Falsifiable by a TU27 log with a long quiet period after a hang followed by one submit.
H3 (004 is the same failure, cut short). 004 is the same state as the delayed-discovery runs 0.1 s after the wait expired (section 3). Falsifiable only by a longer run with the same guest path; not claimed.
H4 (guest path, not GPU load). The first Uber draw happens at a different guest pass / time (pass 4255 at 158 s in 004, passes 3-16 at 14-20 s in 003), without any change in outcome class, so the time of the first Uber draw is not a success factor (observation, n=1 for the late case).

## 6. What could not be derived

* Output correctness of the two completed first Uber execs (no readback), hence OUTPUT_ERROR vs OK is undetermined for them.
* The stalled exec of 1795881659671 (`vk wait: timeout` :23284, `exec not finished` older format, exec #11): no pending listing in that lagfx; the Uber draw of pass 10 (pso 27, 1920x48 fmt 44, :128028) fits (exec #6 <-> pass 5, so exec #11 <-> pass 10) but is not proven.
* Times of the driver's own fault detection; the time the guest would have sent the next exec after a hang (004).
* Attribution of the 3 "assumed" runs (older lagfx) to a specific draw; async runs' exec arrival.
* Anything about A840 with an Uber draw on a 242x8 target (no such draw exists in the logs).
