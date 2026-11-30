<!-- generated: GPU_EXEC_VERDICT_PY=<tools/gpu_exec_verdict.py> python3 -I tools/gpu-census.py --staged-md THIS /mnt/user-data/uploads ; 34 runs; core-20 linkage in ST0 -->

### ST0. core-20 linkage (stage -> core item numbers)

| stage | core items (section C) |
|---|---|
| Build | 1 UberShader, 9 other shader translation |
| Draw | 1 UberShader, 3 framebuffer fetch, 6 texture/sampler |
| Submit | 16 lock/fence/writeback, 19 stability |
| Fence | 16 lock/fence/writeback, 19 stability |
| Output signal | 13 PVG black screen, 18 display/4K |
| Correct output | 13 PVG black screen (needs device screenshot / reference compare) |

Correct output is not derivable from the logs (no reference image, nonblack != correct): always unmeasured. Output signal uses the g7-gpu-image nonblack readback only; runs without a readback line are counted as unmeasured, not as failures.

### ST1. overall (GPU-exec ON runs with a Vulkan device line)

| group | ON runs | Build (Uber vkCreate OK) | Draw (>=1 ok draw) | Submit (no submit_failed) | Fence (no unsignalled/lost/timeout) | Output signal (nonblack>=1%) | Correct output |
|---|---|---|---|---|---|---|---|
| ALL GPU-ON runs | 30 | 14/30 (47%) | 29/30 (97%) | 20/30 (67%) | 17/30 (57%) | 15/22 (68%) [unmeasured 8] | unmeasured |

### ST2. Uber pair funnel (only runs where Uber vkCreate succeeded)

| runs Uber built | no fence/lost fault | 'Uber exec fence unsigned' (exec not finished) | of those: unsigned BEFORE first DEVICE_LOST (or no DEVICE_LOST) | DEVICE_LOST seen |
|---|---|---|---|---|
| 14 | 1 | 6 | 6 | 10 |

### ST3. per driver build / GPU

| group | ON runs | Build (Uber vkCreate OK) | Draw (>=1 ok draw) | Submit (no submit_failed) | Fence (no unsignalled/lost/timeout) | Output signal (nonblack>=1%) | Correct output |
|---|---|---|---|---|---|---|---|
| Qualcomm stock / Adreno (TM) 730 / 0x80267062 | 10 | 0/10 (0%) | 9/10 (90%) | 10/10 (100%) | 10/10 (100%) | 3/6 (50%) [unmeasured 4] | unmeasured |
| Qualcomm stock / Adreno (TM) 840 / 0x8034a013 | 5 | 0/5 (0%) | 5/5 (100%) | 5/5 (100%) | 5/5 (100%) | 3/4 (75%) [unmeasured 1] | unmeasured |
| Turnip Mesa 26.0.0 / Adreno (TM) 725 / 0x6800000 | 1 | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | 0/1 (0%) | unmeasured | unmeasured |
| Turnip Mesa 26.0.0 / Adreno (TM) 730 / 0x6800000 | 3 | 2/3 (67%) | 3/3 (100%) | 3/3 (100%) | 2/3 (67%) | 0/2 (0%) [unmeasured 1] | unmeasured |
| Turnip Mesa 27.0.0 / Adreno (TM) 725 / 0x6863063 | 1 | 1/1 (100%) | 1/1 (100%) | 0/1 (0%) | 0/1 (0%) | unmeasured | unmeasured |
| Turnip Mesa 27.0.0 / Adreno (TM) 840 / 0x6863063 | 10 | 10/10 (100%) | 10/10 (100%) | 1/10 (10%) | 0/10 (0%) | 9/10 (90%) | unmeasured |

### ST4. per lagfx sha and driver family (older -> newer; previous-APK comparison)

| lagfx sha / family | ON runs | Build | Draw | Submit | Fence | Output signal | Correct output | change vs previous sha of the same family (Build / Fence, percentage points) |
|---|---|---|---|---|---|---|---|---|
| f44933243 / QC | 2 | 0/2 (0%) | 1/2 (50%) | 2/2 (100%) | 2/2 (100%) | unmeasured | unmeasured | (first) |
| 4a772f65d / QC | 1 | 0/1 (0%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | unmeasured | unmeasured | Build +0 / Fence +0 |
| 14e621e43 / QC | 1 | 0/1 (0%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | unmeasured | unmeasured | Build +0 / Fence +0 |
| 2e8050791 / QC | 1 | 0/1 (0%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | unmeasured | unmeasured | Build +0 / Fence +0 |
| a9c31949e / QC | 2 | 0/2 (0%) | 2/2 (100%) | 2/2 (100%) | 2/2 (100%) | 1/2 (50%) | unmeasured | Build +0 / Fence +0 |
| 9ab409d5a / QC | 1 | 0/1 (0%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | 0/1 (0%) | unmeasured | Build +0 / Fence +0 |
| 31ccea24e / QC | 2 | 0/2 (0%) | 2/2 (100%) | 2/2 (100%) | 2/2 (100%) | 2/2 (100%) | unmeasured | Build +0 / Fence +0 |
| a8cce1445 / QC | 1 | 0/1 (0%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | 0/1 (0%) | unmeasured | Build +0 / Fence +0 |
| 86c41fe52 / TU | 1 | 0/1 (0%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | 0/1 (0%) | unmeasured | (first) |
| 0ab5cd30f / TU | 2 | 2/2 (100%) | 2/2 (100%) | 1/2 (50%) | 1/2 (50%) | 1/1 (100%) [unmeasured 1] | unmeasured | Build +100 / Fence -50 |
| 46d357591 / TU | 2 | 2/2 (100%) | 2/2 (100%) | 0/2 (0%) | 0/2 (0%) | 2/2 (100%) | unmeasured | Build +0 / Fence -50 |
| fc3f99dc5 / QC | 1 | 0/1 (0%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | unmeasured | Build +0 / Fence +0 |
| fc3f99dc5 / TU | 3 | 3/3 (100%) | 3/3 (100%) | 1/3 (33%) | 0/3 (0%) | 2/3 (67%) | unmeasured | Build +0 / Fence +0 |
| a8ff89a20 / TU | 2 | 2/2 (100%) | 2/2 (100%) | 1/2 (50%) | 0/2 (0%) | unmeasured | unmeasured | Build +0 / Fence +0 |
| 75ff8feee / QC | 2 | 0/2 (0%) | 2/2 (100%) | 2/2 (100%) | 2/2 (100%) | 1/2 (50%) | unmeasured | Build +0 / Fence +0 |
| 75ff8feee / TU | 2 | 2/2 (100%) | 2/2 (100%) | 1/2 (50%) | 0/2 (0%) | 1/2 (50%) | unmeasured | Build +0 / Fence +0 |
| bea9e5ca5 / QC | 1 | 0/1 (0%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | 1/1 (100%) | unmeasured | Build +0 / Fence +0 |
| bea9e5ca5 / TU | 2 | 2/2 (100%) | 2/2 (100%) | 0/2 (0%) | 0/2 (0%) | 2/2 (100%) | unmeasured | Build +0 / Fence +0 |
| d80332738 / TU | 1 | 1/1 (100%) | 1/1 (100%) | 0/1 (0%) | 0/1 (0%) | 1/1 (100%) | unmeasured | Build +0 / Fence +0 |

### ST5. execution verdicts (rules: tools/gpu_exec_verdict.py; 'exec not finished' alone is not a final failure) per driver build and per lagfx sha/family

| group | runs | NORMAL_OK | DELAYED_OK | UNCONFIRMED | FAILED_OTHER | HARD_TIMEOUT | DEVICE_LOST | OUTPUT_ERROR | NO_GPU_EXEC | mean exec_completion_pct (runs with a g7-gpu-run line) |
|---|---|---|---|---|---|---|---|---|---|---|
| ALL GPU-ON runs | 30 | 10 | 0 | 3 | 0 | 1 | 10 | 6 | 0 | 67.9 |
| Qualcomm stock / Adreno (TM) 730 / 0x80267062 | 10 | 6 | 0 | 0 | 0 | 0 | 0 | 4 | 0 | 100.0 |
| Qualcomm stock / Adreno (TM) 840 / 0x8034a013 | 5 | 4 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 100.0 |
| Turnip Mesa 26.0.0 / Adreno (TM) 725 / 0x6800000 | 1 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 0 | 92.3 |
| Turnip Mesa 26.0.0 / Adreno (TM) 730 / 0x6800000 | 3 | 0 | 0 | 2 | 0 | 0 | 0 | 1 | 0 | 96.7 |
| Turnip Mesa 27.0.0 / Adreno (TM) 725 / 0x6863063 | 1 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 0.1 |
| Turnip Mesa 27.0.0 / Adreno (TM) 840 / 0x6863063 | 10 | 0 | 0 | 1 | 0 | 0 | 9 | 0 | 0 | 15.4 |
| f44933243 / QC | 2 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 100.0 |
| 4a772f65d / QC | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 100.0 |
| 14e621e43 / QC | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 100.0 |
| 2e8050791 / QC | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 100.0 |
| a9c31949e / QC | 2 | 1 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 100.0 |
| 9ab409d5a / QC | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 100.0 |
| 31ccea24e / QC | 2 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 100.0 |
| a8cce1445 / QC | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 100.0 |
| 86c41fe52 / TU | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 100.0 |
| 0ab5cd30f / TU | 2 | 0 | 0 | 1 | 0 | 0 | 1 | 0 | 0 | 56.2 |
| 46d357591 / TU | 2 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | 2.1 |
| fc3f99dc5 / QC | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 100.0 |
| fc3f99dc5 / TU | 3 | 0 | 0 | 1 | 0 | 0 | 2 | 0 | 0 | 38.5 |
| a8ff89a20 / TU | 2 | 0 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | 46.2 |
| 75ff8feee / QC | 2 | 1 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 100.0 |
| 75ff8feee / TU | 2 | 0 | 0 | 1 | 0 | 0 | 1 | 0 | 0 | 51.4 |
| bea9e5ca5 / QC | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 100.0 |
| bea9e5ca5 / TU | 2 | 0 | 0 | 0 | 0 | 0 | 2 | 0 | 0 | 2.9 |
| d80332738 / TU | 1 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 3.5 |

Correct output stays unmeasured: OUTPUT_ERROR only means 'execs completed but every read-back < 1 % non-black'; NORMAL_OK is NOT a correct image.

Stage rates are per run (one cboot run = one sample), not per draw/pipeline; success means 'no failure line in <= the run length' (mostly a 180 s host stop). A small sha group (n=1..3) is an anecdote, not a rate.
