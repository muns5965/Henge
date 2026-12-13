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
