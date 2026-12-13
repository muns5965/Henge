# A2Xghfc on Adreno 730: minimal-repro design (design only, no APK, no code)

Status: design from existing material. Nothing here was run on a device. Pinned for device verification: Henge 6bc439d6, lagfx 17b8a0d.

## Facts (from uploaded run logs and the host triage, lagfx agent report 2026-12-13)
- Failure: vkCreateGraphicsPipelines returns VK_ERROR_UNKNOWN (-13), no driver message. Seen only on Adreno 730 (Y700; driver 2150002784, API 1.1.128, build 700cfb7ebe/EV031.36.08.30). Adreno 840: 0 failures observed in the uploaded logs (one run).
- Failing pipelines, run 20261213-024144-876: pipe 38 (fmt 97/97, bundle pipefail_8bafea5ec4c88ee0) and pipe 40 (fmt 44/97, bundle pipefail_6deb9e61891ae14f); FS A2Xghfc 286,428 B (hash 9db3095d2225882b), VS VfxXgh 7,996 B; 32 bindings, blend off, no vertex inputs, fs_out=0x3, legacy render pass, spec_constants 0.
- Fallback chain on device: original fails -> SSA-promoted variant (278,124 B) fails -> pre-built specialised module builds when the config matches; 31 draws lost where no specialised config matches (cfg_no_exact_match=31).
- Run 20261213-095021-273: runtime-specialised modules of 10,556 B build, a 48,484 B one fails (-13); that module is in no bundle.
- Small FS (1272 B / 1524 B) -13s are recovered by the unread-Location-input fallback.
- Host: FS and VS pass spirv-val; lavapipe rebuild x3 does not reproduce; the lagfx translation of A2Xghfc is byte-identical before and after the three translator fixes (so those fixes are not the cause).

## What is NOT known
Whether the cause is the module's size, a construct (loops/dispatch in apply_color_opcode_noinline: 87 blocks, 7 self loops, 66 SCCs), resource count (32 bindings, input attachments 41/42), or the state combination. The translator as a whole and the pipeline state are not excluded.

## Design (ordered, each step uses only existing captured material)
1. Reproduce the original failure in isolation: replay bundle pipefail_6deb9e61891ae14f / _8bafea5ec4c88ee0 with the existing no-VM pipeline-repro tool (examples/pipeline-repro.c, already linked into the Henge APK as the pipeline repro tool; CI built only, never run) on the Y700 system driver. Record VkResult, device/driver, enabled features and extensions. No new APK is built for this; running it uses the tool already shipped in the APK being device-tested.
2. Only if step 1 reproduces -13: same bundle on (a) Adreno 840 system driver, (b) Turnip through libadrenotools (tool already built: libg7pipelinerepro_tu.so), (c) lavapipe (done, OK). Compare VkResult and enabled feature lists on the same state.
3. Only after step 1 reproduces: variant bisect with the existing matrix mode (pipeline-repro --matrix / a2x-variant-compile): state variants first (render pass, attachments, bindings), then module reductions (drop apply_color_opcode_noinline loops, size bisect). Never skip draws or substitute another shader as a fix.
4. Capture the 48,484 B failing runtime-specialised module of run 095021-273 (pipe 69); no bundle holds it today.
5. Record feature/extension support vs enablement for the failing device (geometryShader for PrimitiveId is separate and not the cause here).

## Not in scope
No fix, no workaround, no new diagnostic APK, no change to the integrated APK. Results of the device comparison of the integrated APK (black L corner etc.) come first.

## Run procedure with the shipped APK (verified in source by Agent 5, 2026-12-13; nothing run)
The integrated APK (Henge 6bc439d6, package dev.muns.hengeprobe) already has a main-screen button "Pipeline repro (VM 없이)" that runs the packaged pipeline-repro program (and its Turnip variant) on a pipefail_* bundle. No intent/adb route exists.
1. Y700, app NOT uninstalled and data not cleared (bundles live under Android/data/dev.muns.hengeprobe/files/g7_aircapture/run-20261213-024144-876/pipefail_6deb9e61891ae14f and pipefail_8bafea5ec4c88ee0; whether they still exist is not checked).
2. No VM boot running. Tap "Pipeline repro (VM 없이)", pick the bundle, leave Matrix/Reduce/Draw/Raster-order/Render Replay unticked, driver "Qualcomm 기본 드라이버", start. Default run = as-is rebuild x3, expected on reproduction: `AS-IS REBUILD x3: -13 x3 -> consistent`, exit 0 "재현됨".
3. Copy the result dialog text ("복사") and send it; "실행 자료 내보내기" afterwards also exports the copy written next to the bundle. The internal g7_pipelinerepro_<ms>.txt has no share button.
4. Only if it reproduces: same bundle with the Turnip driver entries, then Matrix. Do not tick Reduce/Draw yet.
Limits: the app cannot pass --expect or --save-image (a verdict file or a share button would be a product/APK change, NOT approved). Adreno 840 data in the uploads is Turnip on a Samsung (no stock-driver 840 comparison exists); its only bundle (pipefail_fc502e24a70a98d9) is a 5.4 s slow build with result 0, not a -13.
