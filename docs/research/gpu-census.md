# GPU success-rate census (staged) - from existing device logs

Read-only analysis of logs already collected on the device. No device test was run, nothing from the
logs was executed. Parser: `tools/gpu-census.py` (stdlib only, run with `python3 -I`). Per-run data:
`docs/research/gpu-census-runs.tsv` (one row per cboot run, ~150 columns); Uber events:
`docs/research/gpu-census-uber-events.tsv`. This file does NOT touch the ledger / master list / official
census (`census.md`).

Reproduce: `python3 -I tools/gpu-census.py --out-tsv gpu-census-runs.tsv --out-uber gpu-census-uber-events.tsv --summary-md S.md <dir-with-logs> [<dir-with-extracted-zips>]`

## 0. Inputs and what was counted

| input | count | use |
|---|---|---|
| `g7_lagfx_<ms>.txt` (library log) uploaded | 37 files = 32 distinct names | name duplicates (same file uploaded/exported twice) collapsed; 3 names exist in two sizes (`1795861789542`, `1795869652878`, `1795874047209` for lagfx; `1795861789541`, `1795869652877` for cboot) - the larger copy is used |
| `g7_cboot_<ms>.txt` (VM log) uploaded | 37 files = 34 distinct names | one run = one cboot log; lagfx id = cboot id + 1 (paired through the `g7-lagfx-log:` line) |
| 9 `g7_export_*.zip` + 3 `g7_aircap_*.zip` | 12 zips | contain the same logs (already counted) + `export-info.txt` (device model, commit, options) + SPIR-V / pso / lib bundles. Bundles were NOT parsed (binary; not needed for the census) |
| `g7_run_*.txt` | 4 | restore / IPSW runner logs, no GPU lines -> not part of the census |
| `*-attachment.txt` (224) / images | - | prompt texts and screenshots, not logs; ignored |

Result: **34 runs**. 30 have GPU execution ON and a lagfx log; 2 have GPU execution OFF (`1795833543939`, `1795950205359`);
2 never started the VM (`1795877570837`: `libadrenotools.so` not found, exit 1; `1795880632464`: `TURNIP PROBE FAILED (-2)`, exit 3) and have no lagfx log.
All GPU runs are `time-limit` host stops after 180 s (two older runs 900 s, one 300 s), so "no fault" means "no fault in <= 180 s of guest time".

Identification in the logs:
* device / driver: `g7-vkdev: id ...` (driverName, driverVersion, driverInfo); `vk_driver=` in `g7-run-config`.
  Only 9 runs have `export-info.txt` with the host model (`samsung SM-S948N`, all Adreno 840). The Adreno 730 / 725 runs have no host-model line in any log (the name `Turnip Adreno (TM) 725` with device id 0x07030002 is what the driver reports; which physical device that is cannot be derived).
* config: `g7-gpu-options` in cboot (`pipe_async`, `spv_ssa`, `raster_order`, `compute`, `jit_mb`, build shas), raster-order effective from `g7-gpu-feat: raster_order_enabled` in lagfx. Options that a build does not know are `absent` (n/a), not OFF.
* "Uber pair" = AIR `VfxXgh` / `A2Xghfc` (AIR hashes `b3ff20dfe0a6ec31` / `a08c83bfa8c53891`). The SPIR-V changed with the lagfx version: newest vs `832025a0a2babf46` + fs `42efc320b0621ead` (255588 B), previous fs `09fbb7b8bbff30db` (255412 B), older `22942f5e92793dde` + `880f6031205e078a` (354024 B), SSA experiment `f42e91c7`/`323253b0` (272100 B), `704550c5`/`378cd59c` (512968 B). A pipeline event is attributed to the Uber pair if any of: vs hash 832025a0, AIR hash prefix, fs SPIR-V >= 200000 B, or the last two AIR names read before the event are VfxXgh/A2Xghfc. Older lagfx without `g7-pipe-slow-vk` lines: a successful Uber build is INFERRED from a `g7-gpu-slow: phase=pipe_build` >= 1 s whose preceding AIR pair is the Uber pair (flagged "inferred": runs `1795881659671`, `1795916675996`).

Stage definitions used for the classification column (`class`):
* `XLATE_REFUSED`: AIR->SPIR-V translation refused (`not translated (status -4, Int64 narrowing refusal)`), pipeline never created.
* `PIPE_REJECT`: pre-build reject (`shader needs device capabilities ... pipeline not built` or `framebuffer-fetch pipeline not built (no_local_read)`).
* `PIPE_FAIL`: `vkCreateGraphicsPipelines` returned an error for the Uber pair.
* `FINAL_FAIL`: the Uber pipeline was built (VkResult 0) and afterwards DEVICE_LOST / `exec FAILED` / fence wait failed / `cq: GPU FAULT (hard timeout)` appeared at a later log line.
* `UNCONFIRMED:uber_built_fence_unfinished_at_end`: the Uber pipeline was built and the exec that uses it logged `g7-gpu-pending: exec not finished after the bounded wait (fence NOT signalled)`, and the run ended with no DEVICE_LOST / hard-timeout line. Completion UNCONFIRMED: not a success, and not proven a permanent hang or device loss (ledger 145/146). A later DEVICE_LOST / hard-timeout line makes the run FINAL_FAIL; a later completion record would make it a delayed success (no such run exists).
* `UBER_OK_NO_FAULT`: Uber built, no fault line and no unfinished-fence line until the end of the log.
* `UBER_NOT_REACHED`: no Uber event of any kind in the log.

## 1. Main table - every run

(pipes built/failed = last `g7-gpu-pipe:` line, cumulative counters; draws ok/seen = last `g7-draw-summary`; swaps = `g7-pvg-ops swaps=N(.. gpu=M)` and `written_back` from `g7-gpu-display`; nonblack = max over `g7-gpu-image` readbacks, `-` = no readback line in that log. Run id = cboot id; library log = same id + 1. `QC` = Qualcomm stock driver, `TU26/TU27` = Turnip Mesa 26.0.0 / 27.0.0-devel (a8xx build `libvulkan_freedreno_a8`), `A840/A730/A725` = Adreno.)

| run(cboot id) | GPU / driver | lagfx | config | pipes built/failed (last g7-gpu-pipe) | Uber pair | draws ok/seen | submit_failed | swaps gpu/total (written_back) | first DEVICE_LOST / fault line | nonblack% max (gpu_image) | class |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1795833543939 | QC/A730 | e3ae1509e | execOFF async=n/a ssa=n/a raster=0 jit128 c001 | - | - | / | - | - | - | - | N/A:gpu_exec_OFF |
| 1795844695556 | QC/A730 | f44933243 | execON async=n/a ssa=n/a raster=0 jit256 c001 | 0/0 | prebuild-reject x2 | 0/2076 | 0 | 1002/1002 (1002) | - | - | PIPE_REJECT:uber_not_built(prebuild) |
| 1795845677474 | QC/A840 | f44933243 | execON async=n/a ssa=n/a raster=1 jit256 c003 | 35/2 | FAIL -13 x2 | 523/547 | 0 | 39/39 (39) | - | - | PIPE_FAIL:uber_build_failed |
| 1795846826338 | QC/A730 | 4a772f65d | execON async=n/a ssa=n/a raster=0 jit256 c001 | 3/0 | - | 2758/3507 | 0 | 1752/1752 (1752) | - | - | UBER_NOT_REACHED |
| 1795851359450 | QC/A730 | 14e621e43 | execON async=n/a ssa=n/a raster=0 jit256 c001 | 3/0 | - | 3716/3716 | 0 | 1857/1857 (1857) | - | - | UBER_NOT_REACHED |
| 1795853130054 | QC/A730 | 2e8050791 | execON async=n/a ssa=n/a raster=0 jit256 c001 | 11/2 | xlate-refused x1 | 2076/2086 | 0 | 1029/1029 (1029) | - | - | XLATE_REFUSED:uber_not_translated(no shaderInt64) |
| 1795861388558 | QC/A730 | a9c31949e | execON async=n/a ssa=n/a raster=0 jit256 c001 | 3/0 | - | 229/229 | 0 | 114/114 (114) | - | 0.06 | UBER_NOT_REACHED |
| 1795861789541 | QC/A730 | a9c31949e | execON async=n/a ssa=n/a raster=0 jit256 c001 | 37/12 | xlate-refused x2 | 3821/14347 | 0 | 757/757 (757) | - | 99.88 | XLATE_REFUSED:uber_not_translated(no shaderInt64) |
| 1795868938237 | QC/A730 | 9ab409d5a | execON async=n/a ssa=n/a raster=0 jit256 c001 | 38/13 | xlate-refused x2 | 847/1941 | 0 | 175/175 (175) | - | 0.08 | XLATE_REFUSED:uber_not_translated(no shaderInt64) |
| 1795869652877 | QC/A730 | 31ccea24e | execON async=n/a ssa=n/a raster=0 jit256 c001 | 38/12 | xlate-refused x2 | 535/2106 | 0 | 54/54 (54) | - | 99.96 | XLATE_REFUSED:uber_not_translated(no shaderInt64) |
| 1795873014673 | QC/A730 | 31ccea24e | execON async=n/a ssa=n/a raster=0 jit256 c001 | 39/13 | xlate-refused x2 | 3252/13720 | 0 | 443/443 (443) | - | 99.99 | XLATE_REFUSED:uber_not_translated(no shaderInt64) |
| 1795874047208 | QC/A730 | a8cce1445 | execON async=n/a ssa=n/a raster=0 jit256 c001 | 39/17 | FAIL -13 x2 | 1116/3017 | 0 | 223/223 (223) | - | 0.08 | PIPE_FAIL:uber_build_failed |
| 1795877570837 | - | 86c41fe52 | execON async=n/a ssa=n/a raster=? jit256 c001 | - | - | / | - | - | - | - | N/A:runner_start_failed(exit 1) |
| 1795878563933 | TU26.0.0/A730 | 86c41fe52 | execON async=n/a ssa=n/a raster=1 jit256 c001 | 36/4 | prebuild-reject x1 | 5506/8229 | 0 | 1784/1784 (1784) | - | 0.06 | PIPE_REJECT:uber_not_built(prebuild) |
| 1795880632464 | - | 0ab5cd30f | execON async=n/a ssa=n/a raster=? jit256 c003 | - | - | / | - | - | - | - | N/A:runner_start_failed(exit 3) |
| 1795881659671 | TU26.0.0/A730 | 0ab5cd30f | execON async=n/a ssa=n/a raster=1 jit256 c001 | 11/0 | OK 34217ms (inferred) | 21/21 | 0 | 0/2 (0) | - | - | UBER_OK_NO_FAULT |
| 1795916675996 | TU27.0.0/A840 | 0ab5cd30f | execON async=n/a ssa=n/a raster=1 jit256 c003 | 6/0 | OK 26026ms (inferred) | 23/185 | 39 | 3/6 (2) | 20563 | 100.00 | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795920852207 | TU27.0.0/A840 | 46d357591 | execON async=n/a ssa=n/a raster=1 jit256 c003 | 12/0 | OK 36479ms | 17/573 | 301 | 8/103 (2) | 21444 | 1.14 | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795922704504 | TU27.0.0/A840 | 46d357591 | execON async=n/a ssa=n/a raster=1 jit256 c003 | 11/0 | OK 28615ms | 33/803 | 333 | 10/119 (3) | 20288 | 1.14 | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795925082947 | TU27.0.0/A840 | fc3f99dc5 | execON async=n/a ssa=OFF raster=1 jit256 c003 | 14/0 | OK 17514ms | 26/674 | 78 | 8/33 (3) | 19952 | 99.99 | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795925723032 | TU27.0.0/A840 | fc3f99dc5 | execON async=n/a ssa=ON(3) raster=1 jit256 c003 | 10/0 | OK 36430ms | 24/591 | 264 | 5/75 (2) | 19336 | 100.00 | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795927374589 | TU26.0.0/A730 | fc3f99dc5 | execON async=n/a ssa=OFF raster=1 jit256 c001 | 16/0 | OK 34359ms | 30/30 | 0 | 3/3 (2) | - | 0.01 | UBER_OK_NO_FAULT |
| 1795932205301 | QC/A840 | fc3f99dc5 | execON async=n/a ssa=OFF raster=1 jit256 c003 | 30/2 | FAIL -13 x2 | 506/531 | 0 | 43/43 (43) | - | 100.00 | PIPE_FAIL:uber_build_failed |
| 1795950205359 | TU27.0.0/A725 | a8ff89a20 | execOFF async=n/a ssa=OFF raster=1 jit256 c001 | - | - | / | - | 0/3964 (0) | - | - | N/A:gpu_exec_OFF |
| 1795950764794 | TU27.0.0/A725 | a8ff89a20 | execON async=n/a ssa=OFF raster=1 jit256 c001 | 12/0 | OK 24993ms | 21/24805 | 11290 | 0/2048 (0) | 24043 | - | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795951220809 | TU26.0.0/A725 | a8ff89a20 | execON async=n/a ssa=OFF raster=1 jit256 c001 | 13/0 | OK 31759ms | 25/25 | 0 | 0/2333 (0) | 266130 | - | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795954472564 | TU27.0.0/A840 | 75ff8feee | execON async=n/a ssa=OFF raster=1 jit256 c004 | 17/0 | OK 20121ms | 4271/4271 | 0 | 2119/2119 (2119) | - | 0.06 | UBER_OK_NO_FAULT |
| 1795955018766 | QC/A840 | 75ff8feee | execON async=n/a ssa=OFF raster=1 jit256 c004 | 48/6 | FAIL -13 x4 | 2722/4834 | 0 | 447/447 (447) | - | 0.06 | PIPE_FAIL:uber_build_failed |
| 1795955737564 | QC/A840 | 75ff8feee | execON async=n/a ssa=OFF raster=1 jit256 c003 | 34/2 | FAIL -13 x2 | 659/688 | 0 | 63/63 (63) | - | 100.00 | PIPE_FAIL:uber_build_failed |
| 1795959628507 | TU27.0.0/A840 | 75ff8feee | execON async=n/a ssa=OFF raster=1 jit256 c003 | 12/0 | OK 22216ms | 15/414 | 103 | 6/44 (2) | 21517 | 1.14 | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795969353071 | TU27.0.0/A840 | bea9e5ca5 | execON async=OFF ssa=OFF raster=1 jit256 c003 | 10/0 | OK 36212ms | 11/500 | 165 | 4/44 (3) | 41055 | 1.14 | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795969796135 | QC/A840 | bea9e5ca5 | execON async=ON ssa=OFF raster=1 jit256 c003 | 44/3 | FAIL -13 x2 | 769/899 | 0 | 69/69 (69) | - | 100.00 | PIPE_FAIL:uber_build_failed |
| 1795970112183 | TU27.0.0/A840 | bea9e5ca5 | execON async=ON ssa=OFF raster=1 jit256 c003 | 24/0 | OK 53932ms | 46/402 | 95 | 9/17 (4) | 383278 | 1.14 | FINAL_FAIL:uber_built_then_gpu_fault |
| 1795975331620 | TU27.0.0/A840 | d80332738 | execON async=ON ssa=OFF raster=0 compute=OFF jit256 c003 | 16/0 | OK 38409ms | 20/227 | 56 | 1/6 (1) | 501669 | 1.14 | FINAL_FAIL:uber_built_then_gpu_fault |

## 2. Stage results per driver build and per condition

### 2.1 (a) ALL pipelines

Counters: `g7-gpu-pipe: built= build_failed=` (last line of each run, cumulative). Attempts = built + build_failed (derived; the counters are the only attempt count in the logs, they count rebuilds of the same shader pair in every run separately, so they are not "distinct pipelines").

| driver build / GPU | GPU-ON runs | built | build_failed | success rate (derived) | VkResult of failures | failing pairs |
|---|---|---|---|---|---|---|
| QC / A840 (0x8034a013) | 5 | 191 | 15 | 92.7% | all `VK_ERROR_UNKNOWN (-13)` | Uber pair in all 5 runs (12 logged failure events, 3 different SPIR-V variants); one non-Uber pair `ffc34082`/`7bf22ed2` once (1795969796135:84559) |
| QC / A730 (0x80267062) | 10 | 211 | 69 | 75.4% | all -13 | 6 distinct non-Uber pairs (all vs `ade84f52...`, fs 2-6 KB), each failing in 2-6 runs (e.g. 1795861789542:19650-19651, :53452-53453); Uber pair never reaches `vkCreate` except once (512968 B variant, 1795874047209:31594) |
| TU27 / A840 (0x6863063) | 10 | 132 | 0 | 100% | none | - |
| TU27 / A725 | 1 | 12 | 0 | 100% | none | - |
| TU26 / A730 (0x6800000) | 3 | 63 | 4 | 94.0% | no VkResult line (cause not logged, only 1 `framebuffer-fetch pipeline not built (no_local_read)` line is attributable) | not attributable |
| TU26 / A725 | 1 | 13 | 0 | 100% | none | - |

Notes: the number of `lagfx_pipeline_build ... failed (-13)` lines is lower than the `build_failed` counter in several QC runs (e.g. 1795861789542: 8 lines vs counter 12; 1795955018767: 4 lines vs 6) because `pipeline-build-fail: result=` is logged only for distinct failures (`distinct_failures=N`). The remaining failures cannot be attributed to a shader pair from the logs.
VkResult seen anywhere: only -13 for creation failures; `-4` only as `vk wait`/`vkQueueSubmit` result after DEVICE_LOST.

Compile time, ALL successfully built pipelines (`g7-pipe-built build_ms`, from lagfx `a8ff89a2` on; older logs only have the `g7-gpu-hold` window sums, shown as `mean` only in the TSV column `compile_*`; median is impossible there):

| driver build / GPU | non-Uber build_ms (pooled) | runs |
|---|---|---|
| QC / A840 | n=126, mean 9.6, median 6.0, max 70 ms | 3 |
| TU27 / A840 | n=74, mean 17.6, median 2.5, max 1012 ms | 5 |
| TU27 / A725 | n=11, mean 2.7, median 3, max 7 ms | 1 |
| TU26 / A725 | n=12, mean 2.3, median 2, max 8 ms | 1 |

Ordinary pipelines compile in single-digit milliseconds on both drivers; the compile time is dominated by the Uber pair (section 2.2).

### 2.2 (b) The problem Uber pair (VfxXgh / A2Xghfc)

| driver build / GPU | runs | Uber stopped before vkCreate | vkCreate FAIL | vkCreate OK | OK then GPU fault | OK, no fault (<=180 s) | compile time of OK builds |
|---|---|---|---|---|---|---|---|
| QC / A840 | 5 | 0 | **5 (100%)**, 12 events, -13 | 0 | - | - | failure returns after 20-331 ms (only logged when >= 20 ms; `g7-gpu-slow phase=pipe_fail`) |
| QC / A730 | 10 | 9 (5 translate refused `Int64`, 1 caps-mask reject, 3 never reached) | 1 (512 KB variant) | 0 | - | - | - |
| TU27 / A840 | 10 | 0 | 0 | **10 (100%)** | **10 (100%)**: 9 DEVICE_LOST + 1 completion unconfirmed (clone-004: fence unsignalled when the run ended; no DEVICE_LOST line); correct execution proven: 0 | 0 | n=10: mean 31.6 s, median 32.4 s, min 17.5 s, max 53.9 s |
| TU27 / A725 | 1 | 0 | 0 | 1 | 1 (DEVICE_LOST) | 0 | 25.0 s |
| TU26 / A725 | 1 | 0 | 0 | 1 | 1 (fence unfinished at :24901, then `cq: GPU FAULT (hard timeout)` at :266130; no DEVICE_LOST line) | 0 | 31.8 s |
| TU26 / A730 | 3 | 1 (no_local_read reject) | 0 | 2 (1 confirmed by `g7-pipe-slow-vk`, 1 INFERRED) | 1 (1795927374589: completion unconfirmed, no DEVICE_LOST line) | 1 (1795881659671, only 21 draws) | 34.2 s (inferred), 34.4 s |

Key log evidence (library-log line numbers, file names without the upload prefix):
* QC / A840 fails fast with -13 for the exact SPIR-V pair 832025a0/42efc320: `g7_lagfx_1795969796135.txt:20093` (`vkCreateGraphicsPipelines failed (-13)`), `:20166` (result, `module=accepted`, `color_format=97`), `:40341-40342` (second event, `color_format=44`). Same -13 with the 255412 B variant (`g7_lagfx_1795955018767.txt:63728, 80292, 155916, 184659`; `phase=pipe_fail ms=274.8` at `:63842`) and with the 354024 B variant (`g7_lagfx_1795845677474.txt:21394`, `g7_lagfx_1795932205302.txt:27810`). So the stock failure does not depend on the SPIR-V variant produced by the translator.
* TU27 / A840 builds the pair but the GPU then dies: `g7_lagfx_1795970112184.txt:383203` (`vkCreateGraphicsPipelines alone took 53932 ms (VkResult 0)`, hash 832025a0/42efc320), `:383259` (`g7-pipe-built pipe_ref=40 ... build_ms=53938 async=1`), `:383278` `VK_ERROR_DEVICE_LOST seen`, `:383279` `vk wait: VkResult -4`, `:383280` `fence wait failed`, `:383285` `g7-gpu-pending: exec FAILED`. Same pattern in `g7_lagfx_1795975331621.txt:501617` (38409 ms) -> `:501669` DEVICE_LOST; `g7_lagfx_1795959628507.txt:21436` (22216 ms) -> `:21517`; `g7_lagfx_1795969353072.txt:20596` (36212 ms) -> `:41055`.
* The Uber pipe_ref (framebuffer_fetch=1, n_bind=32) is the fetch pipeline listed in the first pending exec after the build in 7 of 7 runs with a `g7-pipe-built` line (e.g. 1795959628507: built `pipe_ref=40` at :21441, pending `seq=1 pipe_ref=40 framebuffer_fetch=1` at :21464, DEVICE_LOST :21517). That is circumstantial: the pending listing appears to be printed when the long build stalls the engine (INFER), and the one OK run has the same listing (`1795954472565:210159`) without a fault (below).
* CORRECTED (ledger 145): the TU27 / A840 run that logged no DEVICE_LOST is `g7_lagfx_1795954472565.txt` (clone-004): `:210146` build 20121 ms (VkResult 0), `:210150` built `pipe_ref=86`, `:210200` first and only Uber draw (`pso=86`, `pass=4255` = the last pass, `first=136885ms`), `:210155-210157` `exec not finished after the bounded wait (fence NOT signalled ...) draws=2 fetch_draws=1 last_pipe_ref=86 target=1920x1080`, final `cq_pending=1 vk_wait_timeouts=1 held_exec_mask=0x2 last_cmd_age_ms=22237`. The 4271 draws / 2119 swaps counted before it are the guest's other work; the Uber draw itself never completed. The run was stopped at 181 s, about 21 s after the hang began, In the other nine runs the unsignalled fence is followed by DEVICE_LOST (e.g. 1795959628507: :21460 then :21517; 1795969353071: :20620 then :41055, a much longer gap); an outcome for this run after 21 s is not known. Its first Uber draw also came very late (+137 s vs +23-56 s), because this guest was slower to reach that draw.
* TU26 / A725 (`g7_lagfx_1795951220809.txt:24885`, 31759 ms): no DEVICE_LOST, but `:266130` `cq: GPU FAULT (hard timeout)`; 2333 swaps, 0 `written_back`, 0 gpu-resolved (`g7-pvg-ops`).
* QC / A730 never reaches `vkCreate` for the Uber pair on the old lagfx: `g7_lagfx_1795861789542.txt:18862` / `:50792` (`'A2Xghfc' ... not translated (status -4, Int64 narrowing refusal ...)`; the A730 stock driver has no shaderInt64), `g7_lagfx_1795844695556.txt:20591` (`pipeline 40: shader needs device capabilities ... (mask 0x1)` right after the VfxXgh/A2Xghfc read).

### 2.3 Downstream (after pipelines) - per driver

| driver build / GPU | GPU runs with a fault | DEVICE_LOST | other fault | submit failures (`submit_failed`, post-fault) | fence timeouts (`vk_wait_timeouts` slow-not-failed / `vk_wait_failed`) | frames |
|---|---|---|---|---|---|---|
| QC / A840 | 0 / 5 | 0 | 0 | 0 | 0 / 0 | all swaps GPU-resolved and written back (39-447 swaps/run; 69 in the newest run); draws of the Uber pair are skipped (`no_pipeline`) |
| QC / A730 | 0 / 10 | 0 | 0 | 0 | 0 / 0 | 54-1857 swaps/run, all GPU-resolved and written back; many `no_pipeline` draw skips (up to 10508) in the runs where Uber/other pipelines fail |
| TU27 / A840 | 9 / 10 | 9 | 0 | 39-333 per run (`vkQueueSubmit failed (-4)`, `device lost, submit refused`; 1 run 11290 on A725) | 0-2 slow waits (not failed); `vk wait: VkResult -4` in 6 of the 9 DEVICE_LOST runs | after the fault the guest keeps issuing swaps but few are GPU-resolved (e.g. 9/17, 1/6) and `written_back` stays 1-4 |
| TU27 / A725 | 1 / 1 | 1 | 0 | 11290 | 1 slow wait | 2048 swaps, 0 GPU-resolved, 0 written_back |
| TU26 / A725 | 1 / 1 | 0 | 1 `cq hard timeout` (:266130) | 0 | 1 slow wait | 2333 swaps, 0 GPU-resolved |
| TU26 / A730 | 0 / 3 | 0 | 0 | 0 | 1 slow wait each | 2 of the 3 runs (the Uber-OK ones) have only 2-3 swaps and 21-30 draws (they end early in guest progress); the third (pre-build reject) has 1784 swaps |

"fence timeouts": the logs distinguish `vk wait: timeout (slow, not failed)` (9 lines in 8 runs, all benign) from `vk wait: VkResult -4 (device lost?)` (6 lines, every one after a DEVICE_LOST) and `cq: GPU FAULT (hard timeout)` (1 line, 1795951220809:266130).

Nonblack readbacks (`g7-gpu-image`) in the final-fail Turnip runs are the same image: 23673-23680 nonblack px (1.14%), bbox (726,448)-(1193,953), identical hash `14244aecb5b02f7a` in 1795920852208 / 1795959628507 / 1795970112184 - this is the content before the fault; no run shows more than that on Turnip. The OK Turnip run 1795954472564 shows a 0.064% corner glyph (bbox (0,0)-(40,40), changing hash) through swap 2048. The QC / A840 async run 1795969796135 reaches 27.2% (swap 32) and 37.8% (swap 64, `g7-frame class=many-colors-content nonblack_pct=37 colors=23` in cboot), i.e. the most visible content of all runs - with the Uber pair skipped. 100% values in several QC runs are uniform dark fills (`brightest=0.1177`, not content).

## 3. Conditions (one-off vs repeated)

Turnip a8xx (Mesa 27.0.0-devel) on A840, Uber pair, same device:

| condition | runs (cboot id) | Uber built | result |
|---|---|---|---|
| default (sync build, raster-order on, SSA off, clone-003) | 1795920852207, 1795922704504, 1795925082947, 1795959628507 | 4/4 | DEVICE_LOST 4/4 (:21444, :20288, :19952, :21517) |
| `LAGFX_SPV_SSA=3` (fs 272100 B) | 1795925723032 | 1/1 | DEVICE_LOST (:19336) - one run only |
| `pipe_async=OFF` explicit | 1795969353071 | 1/1 | DEVICE_LOST (:41055) - one run only |
| `pipe_async=ON` | 1795970112183, 1795975331620 | 2/2 | DEVICE_LOST 2/2 (:383278, :501669); async did not avoid the stall (build_ms 53.9 s / 38.4 s) nor the fault |
| `pipe_async=ON` + raster-order OFF (`LAGFX_VK_NO_RASTER_ORDER=1`, `raster_order_enabled=0`) + compute OFF | 1795975331620 | 1/1 | DEVICE_LOST - one run, three changes at once, so no single-factor conclusion |
| clone-004 (sync) | 1795954472564 | 1/1 | **completion unconfirmed** (`g7-gpu-pending: exec not finished after the bounded wait`, :210157, `pipe_ref=86 fetch_draws=1 target=1920x1080`; `cq_pending=1 vk_wait_timeouts=1`). The earlier "no fault" reading was wrong: the Uber draw was the last pass of the run and the run was stopped about 21 s later with the fence still unsignalled. It starts like the DEVICE_LOST runs (unsignalled fence first), but whether it would have ended in DEVICE_LOST, a hard timeout or a late completion is NOT known. |
| `libvulkan_freedreno` a7xx Mesa 26.0.0 on A730 (`vk_driver=turnip`, clone-001) | 1795881659671, 1795927374589 | 2/2 (inferred / `g7-pipe-slow-vk`) | no fault 2/2, but only 21-30 draws and 2-3 swaps happened (they end before the guest does much) |
| Mesa 26.0.0 on A725 / Mesa 27 on A725 | 1795951220809 / 1795950764794 | 1/1 each | hard timeout / DEVICE_LOST - one run each |

Repeated: QC / A840 -13 (5/5 runs), QC / A730 `Int64` translate refusal (5/5 old runs that read the pair), TU27 / A840: Uber built 10/10, DEVICE_LOST 9/10, completion unconfirmed 1/10, correct execution proven 0/10. No run is known to have completed an Uber draw. One-off: the A725 results; every SSA / async-off / raster-off + compute-off result.

## 4. Older vs newer lagfx / APK

Henge/lagfx builds are in the TSV (`henge_sha`, `lagfx_sha`, `lagfx_build_time`). Per lagfx build (`S4` below) and for TU27 / A840 Uber OK builds:

| lagfx (fs SPIR-V) | Uber compile ms (TU27 / A840) | n | mean |
|---|---|---|---|
| 0ab5cd30 (inferred, SPIR-V variant not logged) / 46d35759 / fc3f99dc (354024 B) | 26026 (inferred), 36479, 28615, 17514 | 4 | 27.2 s |
| fc3f99dc `SSA=3` (272100 B) | 36430 | 1 | 36.4 s |
| 75ff8fee (255412 B) | 20121, 22216 | 2 | 21.2 s |
| bea9e5ca / d8033273 (255588 B, async option) | 36212, 53932, 38409 | 3 | 42.9 s |

The translator change 354 KB -> 255 KB SPIR-V did not change the outcome (DEVICE_LOST in every run except clone-004) and compile times are inside the run-to-run spread (17-54 s); the newest variant is slower in all 3 runs, but n is 2-3 and device load / thermal state are not logged, so no trend is claimed. The QC / A840 failure is identical across all four SPIR-V variants. The non-Uber pipeline failure rate on QC / A730 (75%) is an old-lagfx artefact (6 small pairs failing -13), not present on QC / A840 newer builds (92.7% of counter attempts, the failures being the Uber pair). nonblack: no improvement from older to newer on Turnip (1.14% before the fault in 46d35759, 75ff8fee, bea9e5ca, d8033273 alike).

### S1. per driver build (GPU-exec ON runs with a lagfx log)

| driver build / GPU / driverVersion | runs | all-pipe built | all-pipe build_failed | Uber: not reached (translate refused / pre-build reject / no event) | Uber vkCreate OK | Uber vkCreate FAIL | Uber OK -> GPU fault (FINAL FAIL) | Uber OK, no fault to log end |
|---|---|---|---|---|---|---|---|---|
| Qualcomm stock / Adreno (TM) 730 / 0x80267062 | 10 | 211 | 69 | 9 (6 + 3) | 0 | 1 | 0 | 0 |
| Qualcomm stock / Adreno (TM) 840 / 0x8034a013 | 5 | 191 | 15 | 0 (0 + 0) | 0 | 5 | 0 | 0 |
| Turnip Mesa 26.0.0 / Adreno (TM) 725 / 0x6800000 | 1 | 13 | 0 | 0 (0 + 0) | 1 | 0 | 1 | 0 |
| Turnip Mesa 26.0.0 / Adreno (TM) 730 / 0x6800000 | 3 | 63 | 4 | 1 (1 + 0) | 2 | 0 | 0 | 2 |
| Turnip Mesa 27.0.0 / Adreno (TM) 725 / 0x6863063 | 1 | 12 | 0 | 0 (0 + 0) | 1 | 0 | 1 | 0 |
| Turnip Mesa 27.0.0 / Adreno (TM) 840 / 0x6863063 | 10 | 132 | 0 | 0 (0 + 0) | 10 | 0 | 9 | 1 |

### S2. Uber pair compile time (ms) of successful vkCreateGraphicsPipelines, per driver build

| driver build / GPU | Uber OK build times (ms) |
|---|---|
| Turnip Mesa 26.0.0 / Adreno (TM) 725 / 0x6800000 | n=1 mean 31759 / med 31759 / max 31759 ; values [31759] |
| Turnip Mesa 26.0.0 / Adreno (TM) 730 / 0x6800000 | n=2 mean 34288 / med 34288 / max 34359 ; values [34217, 34359] |
| Turnip Mesa 27.0.0 / Adreno (TM) 725 / 0x6863063 | n=1 mean 24993 / med 24993 / max 24993 ; values [24993] |
| Turnip Mesa 27.0.0 / Adreno (TM) 840 / 0x6863063 | n=10 mean 31595 / med 32414 / max 53932 ; values [17514, 20121, 22216, 26026, 28615, 36212, 36430, 36479, 38409, 53932] |

### S3. non-Uber pipelines, successful build time (ms) per driver build (pooled from g7-pipe-built lines; runs on older lagfx without that line are excluded)

| driver build / GPU | pooled non-Uber build_ms | runs contributing |
|---|---|---|
| Qualcomm stock / Adreno (TM) 840 / 0x8034a013 | n=126 mean 9.6 / med 6.0 / max 70.0 | 3 |
| Turnip Mesa 26.0.0 / Adreno (TM) 725 / 0x6800000 | n=12 mean 2.3 / med 2.0 / max 8.0 | 1 |
| Turnip Mesa 27.0.0 / Adreno (TM) 725 / 0x6863063 | n=11 mean 2.7 / med 3.0 / max 7.0 | 1 |
| Turnip Mesa 27.0.0 / Adreno (TM) 840 / 0x6863063 | n=74 mean 17.6 / med 2.5 / max 1012 | 5 |

### S4. per lagfx build (older -> newer)

| lagfx sha (build time) | Uber fs SPIR-V variant | runs ON | Qualcomm stock: Uber FAIL / runs | Turnip: Uber OK / runs reaching build | Turnip: FINAL FAIL / Uber-OK runs | gpu_image max nonblack % (per run) |
|---|---|---|---|---|---|---|
| f44933243 (Nov 28 2026 05:20:44) | 22942f5e/880f6031/354024B | 2 | 1 / 2 | 0 / 0 | 0 / 0 | -,- |
| 4a772f65d (Nov 28 2026 06:10:52) | - | 1 | 0 / 1 | 0 / 0 | 0 / 0 | - |
| 14e621e43 (Nov 28 2026 07:29:51) | - | 1 | 0 / 1 | 0 / 0 | 0 / 0 | - |
| 2e8050791 (Nov 28 2026 07:49:20) | - | 1 | 0 / 1 | 0 / 0 | 0 / 0 | - |
| a9c31949e (Nov 28 2026 09:43:16) | - | 2 | 0 / 2 | 0 / 0 | 0 / 0 | 0.06,99.88 |
| 9ab409d5a (Nov 28 2026 12:24:25) | - | 1 | 0 / 1 | 0 / 0 | 0 / 0 | 0.08 |
| 31ccea24e (Nov 28 2026 12:32:47) | - | 2 | 0 / 2 | 0 / 0 | 0 / 0 | 99.96,99.99 |
| a8cce1445 (Nov 28 2026 13:38:33) | 704550c5/378cd59c/512968B | 1 | 1 / 1 | 0 / 0 | 0 / 0 | 0.08 |
| 86c41fe52 (Nov 28 2026 14:59:09) | - | 1 | 0 / 0 | 0 / 1 | 0 / 0 | 0.06 |
| 0ab5cd30f (Nov 28 2026 15:31:52) | - | 2 | 0 / 0 | 2 / 2 | 1 / 2 | -,100.00 |
| 46d357591 (Nov 29 2026 02:45:35) | 22942f5e/880f6031/354024B | 2 | 0 / 0 | 2 / 2 | 2 / 2 | 1.14,1.14 |
| fc3f99dc5 (Nov 29 2026 03:55:46) | 22942f5e/880f6031/354024B, f42e91c7/323253b0/272100B | 4 | 1 / 1 | 3 / 3 | 2 / 3 | 99.99,100.00,0.01,100.00 |
| a8ff89a20 (Nov 29 2026 10:37:16) | 832025a0/09fbb7b8/255412B | 2 | 0 / 0 | 2 / 2 | 2 / 2 | -,- |
| 75ff8feee (Nov 29 2026 12:03:56) | 832025a0/09fbb7b8/255412B | 4 | 2 / 2 | 2 / 2 | 1 / 2 | 0.06,0.06,100.00,1.14 |
| bea9e5ca5 (Nov 29 2026 16:13:25) | 832025a0/42efc320/255588B | 3 | 1 / 1 | 2 / 2 | 2 / 2 | 1.14,100.00,1.14 |
| d80332738 (Nov 29 2026 16:59:27) | 832025a0/42efc320/255588B | 1 | 0 / 0 | 1 / 1 | 1 / 1 | 1.14 |


## 5. Not derivable from the logs (stated, not guessed)

* Total number of pipeline creation attempts per shader pair: only the cumulative counters `built` / `build_failed` exist, they have no per-pair breakdown, and `pipeline-build-fail: result=` lines are deduplicated (`distinct_failures`), so Uber failure counts are lower bounds (>=). Runs of lagfx versions before the `g7-gpu-pipe built=` counters (first runs, `1795833543939`) have no attempt data at all.
* Compile-time median / per-pipeline distribution before lagfx `a8ff89a2` (no `g7-pipe-built build_ms` line): only window sums (`g7-gpu-hold pipe_build n / ms / max`), so only mean and max. Failure return time is logged only when >= 20 ms (`g7-gpu-slow phase=pipe_fail`).
* Async builds (`pipe_async=ON`): `g7-gpu-hold pipe_build ms` is 0 because the build is off-thread; use `build_ms` / `vkCreateGraphicsPipelines alone took` instead (as done here).
* Whether a no-fault run would have faulted later than 180 s (host time limit), and whether the Uber pipeline is actually the object that crashes the GPU (the logs show timing/ordering and the failing pending exec, not the faulting draw).
* Host device model for the Adreno 730 / 725 runs and for runs without `export-info.txt`; the driver name for the A725 runs is what the driver reports.
* Nonblack stats exist only where a `g7-gpu-image` readback line was printed (many runs print `readback_unavailable (busy / unsupported)` after the first swaps; some older logs have none). `g7-frame` (cboot) is a 96x64 estimate from pixel statistics, not exact.
* Whether the guest GPU path is "successful" beyond the log: no run in the set shows a login-level UI on the GPU path. The best visible content (37.8% nonblack) comes from the stock driver with the Uber pair skipped.
* Runs 2 and 3 of the same-named log size variants: the larger copy was used; differences between copies were not diffed.

## 7. Update: Uber exec timeline (see `uber-conditions.md`)

`tools/gpu-census.py` now also reports, per run with a built Uber pair (`ux_*` columns, `--out-timeline`, table S5): first Uber draw (pass / pso / rt0 / fmt / log line), the stalled draw found through the `g7-gpu-pending` listing, `n_bind` / `color_slots`, arrival / hang / DEVICE_LOST times (lagfx uptime), hang -> lost interval, draws / execs / swaps at the stall, observation time after the hang, and a six-way class (DELAYED_OK / UNCONFIRMED_AT_END / HARD_TIMEOUT / DEVICE_LOST / OUTPUT_ERROR / OK). Host test: `tools/gpu-census-test.sh`.
Two statements above are refined there: (1) in two a7xx runs (1795881659671 A730 TU26, 1795950764794 A725 TU27) the exec of the first Uber draw (242x8 fmt 44) completed (fence signalled, output not verified) before a later Uber draw stalled; (2) clone-004's observation window after the hang was about 0.1 s (the "21 s" is the 20.1 s build + 2 s wait of the same exec). The 14 Uber-built runs end as: 10 DEVICE_LOST, 1 hard timeout, 3 unconfirmed at run end; 0 verified correct renders.
