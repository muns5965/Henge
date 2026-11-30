# S8 / Y700 GPU compatibility (task #21) - identity table and first diverging stage

Host-only analysis of EXISTING uploaded logs. No VM boot was repeated, no device test was run, nothing from the logs was executed (`python3 -I`, stdlib only, every export ZIP unzipped into its own fresh `mktemp -d`).
Data: `docs/research/gpu-identity-table.tsv` (one row per run, 35 runs). Reproduce:

```
python3 -I tools/gpu-census.py --out-tsv RUNS.tsv --out-uber UBER.tsv --summary-md S.md /mnt/user-data/uploads EXTRACTED_ZIPS_DIR
python3 -I tools/gpu-identity-table.py --census-tsv RUNS.tsv --out-tsv gpu-identity-table.tsv /mnt/user-data/uploads EXTRACTED_ZIPS_DIR
```

The outcome columns (`class`, `run_verdict`, `exec_completion_pct`, `ux_class`) are copied from `tools/gpu-census.py` / `tools/gpu_exec_verdict.py` output; the identity tool does not classify anything.
Input inventory: 38 `g7_cboot_*` / 38 `g7_lagfx_*` files (35 distinct runs after de-duplication; the two runs `1795877570837` and `1795880632464` never reached Vulkan, no lagfx log), 10 `g7_export_*.zip` with `export-info.txt`, 3 `g7_aircap_*.zip` (same logs, no model line), 4 `g7_run_*` restore logs (no GPU lines).

## 1. Who is who: identity table (summary; full table in the TSV)

| group (Vulkan name / device id / driver) | runs | `export-info.txt` device line |
|---|---|---|
| `Adreno (TM) 730`, `0x7030001`, Qualcomm stock, Vulkan 1.1.128, driver build 0c393b63cf (05/02/25) | 11 (`1795833543939`, `...844695556`, `...846826338`, `...851359450`, `...853130054`, `...861388558`, `...861789541`, `...868938237`, `...869652877`, `...873014673`, `...874047208`) | none |
| `Turnip Adreno (TM) 730`, `0x7030001`, Turnip Mesa 26.0.0 (git-c10cba7efa), Vulkan 1.4.335 | 3 (`1795878563933`, `...881659671`, `...927374589`) | none |
| `Turnip Adreno (TM) 725`, `0x7030002`, Turnip Mesa 26.0.0, Vulkan 1.4.335 | 1 (`1795951220809`) | none |
| `Turnip Adreno (TM) 725`, `0x7030002`, Turnip Mesa 27.0.0-devel (git-674c54fd70, a8xx build), Vulkan 1.4.368 | 2 (`1795950205359` GPU exec OFF, `1795950764794`) | none |
| `Adreno (TM) 840`, `0x44050a31`, Qualcomm stock, Vulkan 1.4.295 | 6 (`1795845677474`, `...932205301`, `...955018766`, `...955737564`, `...969796135`, `1796011443753`) | 4 of 6 (`SM-S948N`) |
| `Adreno (TM) 840`, `0x44050a31`, Turnip Mesa 27.0.0-devel (a8xx build), Vulkan 1.4.368 | 10 | 6 of 10 (`SM-S948N`) |
| no GPU identity (start failed before Vulkan) | 2 (`1795877570837`, `1795880632464`) | none |

**What the logs record about the physical tablet.** The only place a model is ever written is the `device=` line of `export-info.txt`. All 10 exports say `device=samsung SM-S948N, SDK 37` (a Galaxy S26 Ultra class phone), and every one of those 10 runs is an Adreno 840 run. The runs with a device line are exactly: `1795925723032`, `1795954472564`, `1795955018766`, `1795955737564`, `1795959628507`, `1795969353071`, `1795969796135`, `1795970112183`, `1795975331620`, `1796011443753`.

**The other 25 runs have no device line** (cboot / lagfx logs contain no `Build.MODEL`, `SM-` or `Lenovo` string; the `g7_run_*` logs have none either): `1795833543939 1795844695556 1795845677474 1795846826338 1795851359450 1795853130054 1795861388558 1795861789541 1795868938237 1795869652877 1795873014673 1795874047208 1795877570837 1795878563933 1795880632464 1795881659671 1795916675996 1795920852207 1795922704504 1795925082947 1795927374589 1795932205301 1795950205359 1795950764794 1795951220809`.

* All 14 Adreno 730-class runs (chip id `0x7030001`) and all 3 "Adreno 725" runs (chip id `0x7030002`, printed by Turnip as `Turnip Adreno (TM) 725`) are in that set. **The attribution of chip `0x7030001` to a Galaxy Tab S8 and of `0x7030002` to a Legion Y700 is NOT recorded in any log.** "S8-class 730" in the census / ledger is a label for the chip id, not a recorded fact; so is "Y700 = 0x7030002". This document does not guess a model.
* The only prompts-side hints (user text in `*-attachment.txt`, not a log) say that earlier Y700 tests existed; none of them says which run id was on which tablet.
* Mesa labels `0x07030002` "Adreno730v3 or Adreno725v1" (see `docs/g7-adreno7xx-compat.md` in lagfx, section 0). There is **no stock-driver log for `0x7030002`** (all three 725 runs use Turnip), so the Qualcomm driver's own marketing name for that chip has never been logged.
* The Adreno 840 runs without a device line (`1795845677474`, `1795916675996`, `1795920852207`, `1795922704504`, `1795925082947`, `1795932205301`) have the same chip id as the recorded `SM-S948N` runs; that makes the S26 class likely but it is still not a record.

Feature / extension presence (columns in the TSV; `supported/enabled`):

| | dynamicRendering | dynamicRenderingLocalRead | rasterOrderColorAttachmentAccess | subgroup size (min..max) | shaderInt64 | shaderInt16 | shaderInt8 | shaderFloat16 | device extensions |
|---|---|---|---|---|---|---|---|---|---|
| 730 stock (1.1.128) | 0/0 | 0/0 | 0/0 | 64 (min 64 .. max 128; 64..64 in 3 runs) | 0/0 | enabled via caps list (supported bit not in the feat line) | 0/1 on the oldest builds, 1/1 later | 0/1 on the oldest builds, 1/1 later | 90 |
| 730 Turnip 26 (1.4.335) | 1/1 | 1/1 (1/0 in lagfx `86c41fe52`) | 1/1 | 128 (64..128) | 1/1 | caps list | 1/1 | 1/1 | 144 |
| 725 Turnip 26 (1.4.335) | 1/1 | 1/1 | 1/1 | 128 (32 or 64 .. 128) | 1/1 | caps list | 1/1 | 1/1 | 143 |
| 725 Turnip 27 a8xx (1.4.368) | 1/1 | 1/1 | 1/1 | 128 (32 or 64 .. 128) | 1/1 | caps list | 1/1 | 1/1 | 172 |
| 840 stock (1.4.295) | 1/1 | 1/1 | 1/1 | 64 (64..64) | 1/1 | caps list | 1/1 | 1/1 | 186 |
| 840 Turnip 27 a8xx (1.4.368) | 1/1 | 1/1 | 1/1 (1/0 in the `compute=OFF raster=0` run `1795975331620`) | 64 (32 .. 64) | 1/1 | caps list | 1/1 | 1/1 | 188 |

* Only difference in the full extension lists of Turnip 26 on `0x7030001` vs `0x7030002`: `VK_KHR_swapchain_mutable_format` exists on the 730 id (144) and not on the 725 id (143). Everything else is identical, including driver version and conformance. So at the Vulkan level the two ids are the same A7xx family; an extension-list diff is the only discriminator seen.
* Qualcomm's stock driver on `0x7030001` offers no dynamicRendering, no local read, no raster-order access and no shaderInt64 (lagfx needs `LAGFX_VK_LEGACY_RENDERPASS_GPU=1` and uses the Int64 narrowing); on Turnip the same chip id has all of them.
* `shaderFloat16 supported=0 enabled=1` and `shaderInt8 supported=0 enabled=1` appear in the oldest 730 logs: the support bit comes from a different struct than the enable bit (older lagfx builds); not a chip difference.

## 2. First stage where A730-class differs (same driver)

Stage order used: device init / features -> shader translation -> pipeline build (`vkCreateGraphicsPipelines`) -> draw -> submit -> fence -> output. Counters come from the census columns of the same TSV generation (`gpu-census-runs.tsv` rules). **Caveat:** the runs were made with 15 different lagfx builds; only pairs with the same lagfx build are a clean comparison. Every conclusion below states its build.

### 2a. System (Qualcomm stock) driver: A730 vs A840

Same Henge `55ab9defc` and lagfx `f44933243`, same options (GPU exec ON, raster off, jit 256), 180 s host stop: `1795844695556` (730) vs `1795845677474` (840).

| stage | counter / line | A730 (`1795844695556`) | A840 (`1795845677474`) |
|---|---|---|---|
| device init | `g7-vkdev: feat` dynamicRendering / local read / raster order / shaderInt64 | 0/0, 0/0, 0/0, 0/0 | 1/1 each |
| device init | init result | succeeded (GPU work was executed, so the legacy render-pass path was in use) | succeeded |
| **pipeline build (FIRST DIFFERENCE)** | `arm64 pipeline N: shader needs device capabilities that are not enabled (mask 0x1); pipeline not built, its draws are skipped` (mask bit 0 = `LAGFX_VK_CAP_INT64`) | 17 lines (`prebuild_reject_caps=17`), `g7-gpu-pipe: resolved=0 ... built=0`, `resolve_failed=19` | 0 lines, `built=35`, `build_failed=2` |
| draw | `g7-draw-summary` draws ok / seen | 0 / 2076 (`no_pipeline=2076`) | 523 / 547 (`no_pipeline=24`) |
| submit | submits / submit_failed | 3175 / 0 | 143 / 0 |
| fence | `cq` hard timeouts, DEVICE_LOST, `exec not finished` | 0, 0, 0 | 0, 0, 0 |
| output | swaps gpu / total | 1002 / 1002 | 39 / 39 |

Later 730 stock builds (lagfx `2e8050791` onward, Int64 narrowing) get past the cap gate; the Uber pair then differs at **shader translation** instead: `air2spv: module not translated: 64-bit data (i64 constant beyond 32 bits (0x807bff0000080092)) cannot be narrowed to 32 bits on a device without shaderInt64` and `'A2Xghfc' ... not translated (status -4, Int64 narrowing refusal ...)` in 5 of the 730 stock runs (`1795853130054`, `...861789541`, `...868938237`, `...869652877`, `...873014673`; census class `XLATE_REFUSED`, `uber_translate_refused` 1-2, `translate_refused_total` 2-4). On 840 stock the translation succeeds (`translate_refused_total=0`).
One 730 run (`1795874047208`, lagfx `a8cce1445`) translates the Uber pair (fs 512968 B, hash 378cd59c...) and reaches `vkCreateGraphicsPipelines failed (-13)` for it (`uber_fail_events=2`, `fail_vkresults=-13`) - the **same result as every 840 stock run** (`FAIL -13` x2/x4 in `1795845677474`, `...932205301`, `...955018766`, `...955737564`, `...969796135`, `1796011443753`). Once the shader is translated, the stock-driver failure is identical on both chips; no counter separates them after that stage. Draw/submit/fence/output: no DEVICE_LOST, no hard timeout, 100 % exec completion on every stock run of both chips.

**Result (system driver):** A730 diverges at the pre-build capability gate / translation stage, caused by missing `shaderInt64` (and, upstream of that, the Vulkan 1.1.128 driver). It is a feature difference of the Qualcomm 730 driver, not a stage difference after pipeline creation.

### 2b. Turnip 26.0.0 (A6/A7 build): A730 (`0x7030001`) vs "A725" (`0x7030002`)

| run | lagfx | Uber pipe | first Uber exec | end state |
|---|---|---|---|---|
| `1795878563933` (730) | `86c41fe52` | not built: `prebuild_reject_fbfetch=1` (`framebuffer-fetch pipeline not built (no_local_read)`; `g7-vkdev: feat` local read supported 1 / enabled 0 in this build) | - | no fault, output 0.06 % nonblack |
| `1795881659671` (730) | `0ab5cd30f` | built, `vkCreateGraphicsPipelines` 34217 ms (VkResult 0) | 1st Uber exec completed (DELAYED_OK) | later fence unsigned to the end of the log: `UNCONFIRMED_AT_END`, hang est. 83.7-86.4 s, observed 94.2 s afterwards, no fault line |
| `1795927374589` (730) | `fc3f99dc5` | built, 34359 ms | first Uber draw pass16.d2 pso70 1920x1080 fmt97 | `exec not finished` (fence NOT signalled), `UNCONFIRMED_AT_END`, hang est. 121.9 s, observed 55.7 s afterwards, no fault line |
| `1795951220809` (725) | `a8ff89a20` | built, 31759 ms | first Uber draw pass12.d1 pso51 1920x48 fmt44 | `exec not finished` (fence NOT signalled) then `cq: GPU FAULT (hard timeout)` (`sync_cq_hard_timeouts=1`, run verdict HARD_TIMEOUT), hang est. 62.1 s, observed 116.7 s afterwards |

Pipeline build, translation, first draws and the unsignalled Uber fence are the same on both chip ids (build 31.8 s vs 34.2-34.4 s; `framebuffer_fetch=1`, `n_bind=32`, `color_slots=2` on the stalling pipe where logged). The only visible difference is that the 725 run ends with `GPU FAULT (hard timeout)` and the two 730 runs do not. **That is a lagfx-version artefact, not chip behaviour:** in lagfx `fc3f99dc5` and `0ab5cd30f` `arm64_completion.c` defaults the hard completion limit to 0 (off) (`cq->hard_ns = t ? strtoull(...) : 0`), in `a8ff89a20` it defaults to 30000 ms (`LAGFX_A64CQ_DEFAULT_HARD_MS`, commit `ba87bbf`). The two 730 runs therefore could not have printed that line. The 725 run's own counters after the fault (`pvg_swaps_gpu=0` of 2333 swaps, `run_execs=28853` vs `run_submits=13`) come from the fault path of the newer build.
**Result (Turnip 26):** no difference between `0x7030001` and `0x7030002` at the pipeline build, draw or submit stage; first (apparent) divergence is at the fence/after-hang stage and is explained by the lagfx build, so it is unproven as a hardware difference. No same-lagfx pair exists.

### 2c. Turnip 27 a8xx build: 725 vs 840 (no 730 run exists)

No A730-class run used `libvulkan_freedreno_a8.so`. For the 725-class id (`1795950764794`, lagfx `a8ff89a20`) vs the A840 runs: Uber pair built in 25.0 s (840: 17.5-36.5 s, one 53.9 s), first Uber draw `pass5.d2 pso27 242x8 fmt44` exec completes in 133 ms (DELAYED_OK; 840: same class in `1795916675996`/`1795920852207` runs), later a larger-target Uber draw (`1920x48`) stalls, `exec not finished`, hang -> DEVICE_LOST in 0.0-2.5 s (840: 0.0-10.8 s), `submit_failed` 11290 (840: 39-333), no pixel read. **Same stage, same class (DEVICE_LOST) on 725-class and 840.** Note that the a8xx build is not meant for 7xx (`docs/g7-adreno7xx-compat.md`); on `0x7030002` it nevertheless loaded and behaved like on the 840.

### 2d. Summary of "first differing stage"

| driver | pair | first differing stage | concrete counters / lines | confidence |
|---|---|---|---|---|
| system | 730 vs 840 | pipeline build gate / shader translation | `prebuild_reject_caps` 17 vs 0, `built` 0 vs 35 (same lagfx `f44933243`); later builds: `translate_refused_total` > 0 vs 0 ("Int64 narrowing refusal") | high (same build for the first pair; cause = `shaderInt64` 0 vs 1) |
| system | 730 vs 840, after translation | none (both `vkCreateGraphicsPipelines failed (-13)` for the Uber fs) | `uber_fail_events`, `fail_vkresults=-13` | medium (different lagfx builds) |
| Turnip 26 | 730 vs 725 | none up to the fence; after-hang `GPU FAULT (hard timeout)` only on 725 | `sync_cq_hard_timeouts` 0 vs 1 | explained by lagfx default hard limit 0 vs 30000 ms; hardware difference NOT shown |
| Turnip 27 a8xx | 725 vs 840 | none | `ux_class` DEVICE_LOST both | medium (several lagfx builds) |
| Turnip 27 a8xx | 730 | no data | - | - |

## 3. What was implemented (host-tested; not device-tested)

Goal: make the S8-vs-Y700 attribution recorded in future logs, in ONE line, including in a raw `g7_cboot_*.txt` upload (25 of 35 runs lack it because only raw logs, not exports, were uploaded).

* Henge `G7CloneBoot` / `G7GpuIdentity` and the g7exec activity: the VM log's `g7-run-config:` line now ends with `; device=<manufacturer> <model>, SDK n, device d, hardware h, soc <SoC manufacturer> <SoC model>` (value built from `android.os.Build` by the Activity, scrubbed of `;` `,` newline; unset in host tests -> no option, unchanged format). `G7GpuIdentity.lines(...)` (export-info) gains `gpu_identity=android="..." soc="..." vk_name="..." vendor=.. device_id=.. chip="..." api=.. driver="..." attribution=RECORDED|RECORDED_BY_EXPORTER_ONLY|NOT_RECORDED`; the VM log's own device wins over the exporting phone's.
* lagfx `tools/caps-verdict.py`: `--identity` prints the same one-line `g7-identity:` record from a lagfx log (+ `--cboot` device= and/or `--export-info` device=, export-info wins), the normal report and `--json` carry it, chip ids are labelled (`0x7030001` FD730, `0x7030002` FD725 with the Mesa "730v3 or 725v1" caveat, `0x44050a31` 840), and the four profiles under `tools/caps-profiles/` now say `attribution: NOT_RECORDED` explicitly (their `s8-*` file names are a convention, not a record) and carry vendor id / driver info.
* Tests: `tools/g7-gpu-identity-test.sh` (17 cases, 9 new), `tools/g7-exec-launcher-test.sh` (G7CloneBootTest asserts the device= option), lagfx `tools/caps-verdict-test.sh` (13 cases, 5 new). Not run on a phone: the `android.os.Build` call in the g7exec activity onCreate is only compile-checked by CI.
* New tool `tools/gpu-identity-table.py` (this table).

## 4. Open questions only a device can answer

1. **Which tablet is `0x7030002`?** One `export-info.txt` (new build) of any run on the Y700 settles it through `device=` (model, SoC) and `gpu_identity=...`; in the VM log the same data is `g7-run-config: ...; device=...`. The same file from the S8 settles `0x7030001`. Until then "S8 = 730 / Y700 = 725" is an assumption.
2. **What does Qualcomm's stock driver print for `0x7030002`?** A stock-driver (`vk_driver=system`) run on the Y700: `gpu_name=` (Adreno 725 or 730?), `gpu_vulkan_api` (1.1.128 like the S8, or newer), `gpu_driver_info` (build date), `gpu_lagfx_hard_requirement_dynamicRendering`, `gpu_extensions_*`. No such run exists; the stock Y700 behaviour (Int64 / dynamicRendering / -13 on the Uber pair) is entirely unknown.
3. **Does `0x7030001` (S8) behave like `0x7030002` on Turnip 26 over the same lagfx build?** Needs two runs with a current lagfx (hard limit 30 s on) on both tablets with `vk_driver=turnip`; compare `sync_cq_hard_timeouts`, `ux_class`, the stalling pass/target, and whether the extension count differs (144 vs 143, `VK_KHR_swapchain_mutable_format`).
4. **A730 on Turnip 27 a8xx** (never run): would show whether the DEVICE_LOST after the first Uber exec is a property of the a8xx build (840 + 725 both show it) or of the 8xx chip.
5. Whether the 730 stock `-13` on the Uber fs (`1795874047208`) is the same driver bug as on the 840 stock `-13`: needs a `pipefail_*` bundle replay on a device (bundles of the 730 run were not uploaded).
6. Two exact export-info lines needed: `device=` (with the new SoC / hardware fields) and `gpu_identity=`; plus, for the Y700 stock run, `gpu_name=` and `gpu_driver_info=`.
