# Follow-up ledger (후속 개발 장부) - opened 2026-11-27. NOT part of the official census count (census stays 105 rows; P07 is only a proposal).
Status words: OPEN = not started; nothing here is device-verified. Source: oss-macos-gg-qemu.md + code reads at library ece74ae.

| id | item | evidence (code) | next step | priority |
|---|---|---|---|---|
| L1 | MSAA advertised vs implemented: device info advertises MSAASamples=4 (load-bearing - do NOT change without evidence); texture MSAA creation refused (TEXWHY_C_MSAA); host sample count fixed at 1_BIT; pipeline descriptor sample count not decoded (O01) | /tmp/mgq-B.md | (1) decode pipeline/attachment sample count + counter, (2) query per-format Vulkan sample support, (3) implement only if a guest request is observed, (4) re-check the advertisement | after boot-screen result |
| L2 | Render target / blend feature check missing: missing COLOR_ATTACHMENT drops the usage bit silently; `no_target` counter does not say which format/feature; blend feature never queried | /tmp/mgq-A.md | log format + missing feature together (once per format); proposed census row P07 | after boot-screen result |
| L3 | Cubic sampler: constexpr filter value != 0 maps to LINEAR (bicubic=2 included), no counter/log | src/vulkan/sampler_cache.c:55-56 (verified) | shared approximation counter + one log per kind; optional strict mode | later |
| L4 | Constexpr address mode `% 5`: out-of-range values wrap onto a valid mode with unrelated meaning | src/vulkan/sampler_cache.c:54 (verified) | check the public enum range; explicit mapping, unsupported = counted + refused/diagnosed (not wrapped) | later |
| L5 | Completion vs guest write: swap mode may complete a stamp while the surface is still owed; default mode never writes back flag-2 surfaces; immediate-mode write failure is not retried | /tmp/mgq-C.md | analyse g7-pvg-swap together with wbverify (wbverify proves the copy, not that the guest consumed the frame); test accuracy in immediate mode first | with device logs |
| L6 | Long-run test: login-level progress unlikely within 3 min on 2 vCPU/2 GiB own JIT (INFER); allowed when real progress (CPU+disk+guest execution) is shown even if the screen is black, never on high CPU alone; use g7-alive progress=yes / g7-stall as the stop rule | /tmp/mgq-A.md | decide with device logs | later |
| L7 | census text fixes: X06 (constexpr wiring exists), P03 gaps sentence, P01 note, header HEAD | /tmp/mgq-A.md, -B.md | verify by test/table diff, then edit | docs |
| L8 | Licence hygiene: src/protocol/arm64_sampler.h:11 names medfa12/apple-silicon-anyos-project (GPL-side, on our do-not-use list) as the "source of the bit assignments" in an MIT header | /tmp/led-B.md | find out what was actually taken (code vs observed facts); if more than facts, re-derive the sampler bit layout from Apple docs + our own dumps (clean room) and reword the comment | before any release |
| L9 | constexpr sampler decode path: lagfx_sampler_state_from_constexpr (test-only) can combine raw address 7 (->REPEAT) with unnormalized=true (invalid in Vulkan); runtime sampler maps 6/7 to clamp-to-edge uncounted | /tmp/led-B.md | fold into the L4 explicit-mapper design | with L4 |

## Evidence notes 2026-11-27 (dump analysis, no device; spec minima below are from memory, NOT checked against the Vulkan spec)
- L1: sample count is decoded only for texture descriptors (arm64_resources.c:621-684; >1 refused as TEXWHY_C_MSAA). The PSO decoder has no sample-count field; no PSO field was proven to be one (123 unique PSO blobs; attachment tokens carry only index/pixfmt/blend/writeMask). INFER: rasterSampleCount is omitted as a default. All 191 mapped texture descriptors in all dumps have samples=1. Decoding a PSO sample count needs a dump from a guest that requests rasterSampleCount>1. DeviceInfo MSAASamples=4 untouched.
- L2: no COLOR_ATTACHMENT check at render_target.c:147-152, iosurface.c:89-95, pipeline.c:532/559; COLOR_ATTACHMENT_BLEND is never queried (pipeline_build.c:405 enables blend from the PSO; composite.c:118 / pipeline.c:1119 hard-code blendEnable). Already checked: create_image (arm64_resources.c:367-385) incl. depth/stencil and D24S8->D32S8 fallback. Real dumps use only vkfmt 44 (mtl 80, B8G8R8A8_UNORM, x935) and 97 (mtl 115, R16G16B16A16_SFLOAT, x348) as colour attachments; all 1107 cap_pass have depth=0, stencil=0. Both formats are expected to be mandatory colour-attachment+blend formats in the spec (unchecked), so a missing feature there would be a driver bug; a real gap is plausible only for non-mandatory formats, none seen in dumps. => L2 is low priority until a non-mandatory format shows up.

## Decisions 2026-11-27 11:01 (after review)
- Approved: L8 (licence provenance of arm64_sampler.h and neighbouring sampler decode/test code; comment deletion alone is NOT a fix), L4+L9 as ONE sampler-mapping change (explicit mapping, no `% 5`, unnormalized-coordinate address-mode legality, counters/logs, cache key = applied state, production path shares the mapper with the test path), L3 diagnostics only (exact bicubic stays a separate open task). Work branch: library research/g7-sampler (not merged into research/g7-integ2 until reviewed). Current test APK (Henge 9a672fe + library ece74ae) and LAGFX_SHA stay unchanged.
- L2: the reviewer reports that the official Vulkan Formats chapter lists B8G8R8A8_UNORM and R16G16B16A16_SFLOAT as mandatory for COLOR_ATTACHMENT and COLOR_ATTACHMENT_BLEND with optimal tiling (we have not re-read the spec ourselves; the earlier note was from memory). This is not a guarantee for every image-creation combination (usage bits, samples, external memory, extensions). L2 is low priority but NOT excluded as a cause of the Adreno -13. Packed/sRGB formats are not all optional - check each format individually.
- L1: MSAA implementation and any DeviceInfo change stay on hold until a guest request is observed. If one appears, review texture creation, pipeline, render pass, resolve, blit and guest memory layout together.
- Order: L8 -> L4/L9 -> L3 diagnostics -> L7 -> (L5, L6 need device logs) -> L2 -> L1.

## L8 result 2026-11-27 (docs/research/l8-sampler-provenance.md): attribution + protocol-fact agreement; two (c)-lite items (test comments citing the external reference, docs/arm64-opcode-comparison.md sampler paragraph); 3-bit address / 2-bit border widths, "28 of 36 written" extent and flags byte rest only on the external derivation. Only six runtime sampler words are on record; they do not exercise address/border/mip/compare. Open: reword header lines 11-12 (facts + "agrees with"), relabel test constants (synthetic vs captured), rewrite the docs paragraph in our own words, then re-derive min/mag, address/border positions, mip/aniso/compare/lodAverage/flags and written extent from Apple's public enums + new differential captures on a Metal host (clean room). Not before the research/g7-sampler branch is merged (same files). Other files naming the external repo: arm64_depth_stencil.h, arm64_draw_decode.h, arm64_pipeline.h, arm64_resources.c:1004.

## L3/L4/L9 implemented 2026-11-27 (library 20c3624, merged into research/g7-integ2; NOT in the current test APK, LAGFX_SHA still ece74ae)
- Constexpr address `% 5` removed; explicit mapper (exact / approx / unsupported); unsupported address 5..7 -> clamp-to-edge, counted and logged once per distinct word (max 64 words). Behaviour changes: constexpr address 5 (was BORDER) and 7 (was REPEAT) now EDGE; pixel words carrying raw 5/7 become unnormalized+EDGE (the old raw-7 result was REPEAT+unnormalized, illegal in Vulkan = L9). Every value seen in real data (4 captured constexpr words: addr 0/1/2; 24 runtime sampler blobs: 0x84000000/0x84000005/0x04000000/0x04000005) maps to the same VkSamplerCreateInfo state as before (asserted against a verbatim copy of the old mapper, 1800 combinations).
- Production (`_norm`) and test path share the same mapper; unnormalized legality is decided on mapped modes. Cache key was already the post-mapping state; raw 5/6/7 now share one VkSampler with raw 1.
- Diag line: `g7-gpu-cxs: cxs[bicubic_as_linear clamp_zero_as_border addr_unsupported filter_unsupported mip_unsupported compare_ignored unnorm_illegal_addr words_logged] runtime[addr_unknown mip_unknown]`. Counters count state builds, not distinct words.
- L3: diagnostics only. Exact bicubic remains NOT implemented (test T11 pins it). Filter 3 stays LINEAR, mip 3 stays NEAREST, compare still ignored (counted).
- Verified: 131/131 tests (independent re-run). Not verified: any GPU run, whether Apple's compiler emits address 5..7 / filter 3 / mip 3 (none in our dumps), T9 (alpha-less clamp_to_zero, needs a device). Numbering still INFER; L8 comment/test-label rewording still open.

## L8-B/L3 follow-up 2026-11-27 (library 345f14e on research/g7-integ2; not in the test APK, LAGFX_SHA still ece74ae)
- Merged after the conflict check (/tmp/rev-20c3624.md): 20c3624 adds no new external bit-layout fact (uses our INFER numbering + public Metal enum ranges). Done in d34adbf/8519906/345f14e: arm64_sampler.h header rewritten (our six captured words vs INFER, agrees-with Henge pvg_metal.m / Apple enum ranges), test words labelled CAPTURED/SYNTHETIC, docs/arm64-opcode-comparison.md sampler paragraph rewritten from own evidence, T11 = compat-behaviour test with LAGFX_CXS_EXACT_BICUBIC_IMPLEMENTED shared in sampler_cache.h, counters renamed to state-build names (diag line g7-gpu-cxs: cxs_state_builds[...] cxs_testpath_state_builds[...] cxs_log[distinct_words_logged words_log_suppressed] rt_sampler_objs[...]). Suite 131/131 (independent re-run).
- Still open: L8-C remaining external-repo mentions (arm64_depth_stencil.h:15, arm64_draw_decode.h:29, arm64_pipeline.h:45, arm64_resources.c:1004, docs/arm64-opcode-comparison.md:6-7, tests/arm64-depth-stencil-unit.c:1) need the same classification; L8-D (bit layout from controlled Metal captures) and L8-E (release suitability) open.
- Unnormalized usage-side gaps (review section 2): ConstOffset kept by lagfx_spv_explicit_lod0 (spv_reflect.c ~278); 3D view bound with an unnormalized sampler (arm64_resources.c ~1401); false skip when fs_alt is NULL (arm64_exec_run.c ~735); vertex stage / legacy path unchecked; runtime min-kept (INFER) and repeat/mirror->clamp differ from the in-shader-division path. Under data check (/tmp/falseskip.md). Production counters for pixel+repeat/mirror, pixel+mip, min!=mag are TODO. T9 (lavapipe, alpha-less clamp_to_zero; Apple documents (0,0,0,0) with alpha and (0,0,0,1) without) not run.
- Official-source policy (reviewer, 11:14): Apple Metal docs / MSL spec / Feature Set Tables / Paravirtualized Graphics docs and Khronos Vulkan spec/guide/SPIR-V spec are primary evidence; record document, version, section, VUID and check date for each claim; PVG docs describe the host API only, not internal MMIO/opcode/TLV layouts. The reviewer's claim that the Rasterization Order Attachment Access sample is directly related to -13 is an unverified hypothesis (checked against A2Xghfc: /tmp/fbfetch-vs--13.md pending).

## -13 vs framebuffer fetch (2026-11-27; docs/research/fbfetch-vs-minus13.md) and unnormalized usage data (docs/research/unnorm-usage-gaps-data.md)
- VERIFIED in the stored A2Xghfc fs (346,780 B): OpCapability InputAttachment, two SubpassData inputs (binding 40 / 41, InputAttachmentIndex 0 / 1), exactly 2 OpImageRead at function start, 2 Output v4float (Location 0/1). Our pipelines: dynamic rendering, 2 colour formats, colour-blend flag 0x1 (rasterization-order) whenever the PSO has an input-attachment binding; no VkRenderingAttachmentLocationInfo / VkRenderingInputAttachmentIndexInfo in production (defaults = identity); device enables dynamic_rendering, dynamic_rendering_local_read, rasterization_order_attachment_access (features on). Adreno 840, API 1.4.295, driver 0x8034A013.
- INFERRED from counters: in both device runs the failing PSOs equal the fbfetch PSOs (x230109: 2 of 2; x231501: 21 of 21); fully confounded with the single shader. The reviewer's hypothesis (fbfetch-related -13) is NOT ruled out and is now hypothesis 1; it is a correlation, not a proven cause. The "BUILT control" A2Xghfc in red-compare.md is an offline translation WITHOUT fbfetch declarations, not a device build.
- Ranking (details and discriminator tables in the report): 1 fbfetch pipeline declaration rejected by the Adreno compiler/driver; 2 size/complexity limit or compiler crash (346 KB, 1,944 function-local vars, 723 labels, 761 64-bit dynamic indices); 3 VariablePointersStorageBuffer + 70 OpPtrAccessChain; 4 interface linkage (weakened: 4 different VS fail alike); 5 OpUndef incl. 13 cap-bail returns; 6-10 others. Reading R0/R0V: both fail -> fs body or fbfetch state; R0 builds + R0V fails -> linkage; both build -> not reproducible in the harness, look at the app path. IADROP then separates hypothesis 1 from 2-8.
- Khronos sample checklist: every creation-time condition we could check is met (features on, no render pass, identity defaults, indices < colorAttachmentCount, fragment-only inputs). Not checked: the rasterization-order sample page itself (fetch error); Adreno's full extension list; format support for 44/97.
- Unnormalized usage gaps (a)(b)(c): no evidence in the two real runs (903 images all 2D/1 layer/1 mip; every sample ImplicitLod without operands; unnorm_skipped=0). The counter mixes three causes - split it before it is used as evidence. Measured skips come from elsewhere: x231501 254 of 296 are no_pipeline (-13 of A2Xghfc), plus unmirrored textures (33 / 117) and unaligned descriptors (9). Fixes (a) delete the ConstOffset branches (~3 lines), (b) count-only unnorm_3d first, (c) alt_failed flag - all deferred.

## Corrected -13 interpretation rules (reviewer 11:30; accepted) - supersede the shorthand in fbfetch-vs-minus13.md
- Hypotheses: H1 = framebuffer-fetch configuration itself; H2 = shader body complexity / specific instructions; H1xH2 = only the combination of a large body with fbfetch fails. Failing PSO set == fbfetch PSO set is confounded with ONE shader; no hypothesis is proven. The skip counts (254 of 296 no_pipeline) are from library 779802a; later PSO-decoding fixes may have changed them, so they must not be read as the current APK's numbers.
- R0 / R0V (valid only if variants differ only in the intended condition and stay Vulkan-valid; R0's stub VS outputs must satisfy the FS inputs): fail/fail = the original VS is not a necessary condition (interface hypothesis lowered, NOT excluded; the two may fail for different reasons); pass/fail = original VS or VS-FS interaction becomes likely; fail/pass = look at the stub VS limits/construction; pass/pass = not reproduced in this harness.
- IADROP / IFC (IADROP removes the SubpassData variables and reads but KEEPS the rasterization-order flag): pass/fail = input-attachment / pipeline-state relation very likely; pass/pass = interaction of the large body with input attachments; fail/pass = body complexity or specific instruction; fail/fail = several causes or common pipeline state. IADROP failing does NOT exclude H1 (the ROAA flag stays).
- Matrix outcomes (what to build, not just what passes): M5 pass = apply explicit VkRenderingInputAttachmentIndexInfo / VkRenderingAttachmentLocationInfo (smallest change, keeps dynamic rendering); M6 pass = legacy render pass only for fbfetch PSOs; M3/M4 pass = dedicated binding placement for input attachments; M1 (ROAA off) and IADROP are diagnostics only, not acceptable final fixes (no ordering guarantee / reads replaced).
- Counters: `unnorm_lod0` increments when the alt shader path is selected (before the draw runs), so x231501=30 / x230109=32 are path-selection counts; the 18 captured draws are the ones confirmed executed; unnorm_skipped=0 = no skip observed at that branch.
- Official ROAA sample / spec checked by the reviewer: colour-blend flag value 0x00000001 (EXT and ARM identical); no render pass needed when dynamic rendering local read is enabled; sample sets input-attachment indices explicitly at pipeline creation and at draw time while we rely on identity defaults (both allowed by the spec, but the driver may take different internal paths -> M5 stays valuable). No clear creation-condition violation found; not checked by us: the full sample source, Adreno's extension list.
- No work on VK_EXT_shader_tile_image / VK_QCOM_tile_shading backends until the device extension list is logged (research/g7-devinfo in progress) and the existing diagnostics fail to resolve -13.
- APP BEHAVIOUR (verified in G7PipeRepro.java:145): with Reduce ON the Matrix is NOT run ("matrix NOT run in ladder mode"). Run them as two separate no-VM repro runs: (1) Reduce ON, Matrix OFF; (2) Matrix ON, Reduce OFF (max 3 min). The VM boot with "per-draw diag" ON additionally sets LAGFX_PIPELINE_MATRIX=1 inside the VM (runs on pipeline-creation failure only).

## L5 readback audit result 2026-11-27 (docs/research/readback-sync-audit.md; library 345f14e; read-only, nothing run)
- INFERRED spec hole: no barrier makes the image->staging copy visible to the HOST (arm64_resources.c: one global ALL_COMMANDS barrier only, no HOST stage / HOST_READ; fence wait gives ordering, not host visibility per the Vulkan "Fences" section; the guide's CPU read-back example uses dstStage HOST / HOST_READ). Likely latent on real drivers (end-of-command-buffer flush) but not guaranteed. Staging memory is HOST_VISIBLE|HOST_COHERENT only (first match), no invalidate path.
- wbverify compares guest pages with stage_map (what ms_finish_down just wrote) - it can NOT detect stale staging data or layout/format mistakes (same xfer layout on both sides).
- Cases where stale data reaches the guest while wbverify says equal: A missing HOST barrier; B down_pending left true after a failed submit; C host_valid false after failed pull (no copy, no write); D ms_finish_down returns 0 on an unreadable descriptor (frame lost in immediate mode); E swap mode: stamp complete while guest pages still old, and a later flag-1 exec's ms_pull clears `owed` and uploads old guest pixels over the GPU frame; F swap fence timeout: display command forwarded first; H layout/format errors; I DONT_CARE with a partial render area reads back undefined pixels. Immediate mode order (GPU done -> guest pages written -> stamp) is correct.
- Minimal fixes (not applied): (1) HOST barrier after every image->buffer copy; (2) clear down_pending on submit failure and require this exec recorded the copy; (3) wbverify against an independent GPU-side hash; (4) swap mode: do not treat a deferred swap as success / pay owed surfaces before flag-1 pulls; (5) set owed=true when ms_finish_down cannot read the descriptor; (6) prefer HOST_CACHED coherent staging with invalidate fallback. Fixes 1, 2, 5 are being implemented on research/g7-hostbarrier; 3, 4, 6 stay proposals (behaviour changes).

## L5 addendum 2026-11-27 (readback-sync-audit.md "Addendum"; library 345f14e; read-only, [V]=read in code)
- Fence coverage [V]: every submit uses a fresh binary fence (submit_fence, arm64_resources.c:163-174); no reuse, no timeline. Each host read of staging waits on the fence of the submission holding that frame's copy (exec x->fence :1216/:1222; sync_to_guest :1272/:1281; swap :1337/:1341; readback :1498/:1500). Residual: ms_record_down false (host_valid false, :479) -> fence covers no copy (case B). Fence gives no host visibility barrier on any path (missing HOST barrier applies to all).
- Memory types [V]: all staging via make_buf (:129-146) requiring HOST_VISIBLE|HOST_COHERENT; HOST_CACHED-only is never selected; no vkInvalidateMappedMemoryRanges anywhere (consistent). No coherent type -> surface unsupported (:562-564). HOST_CACHED does not imply HOST_COHERENT.
- Layout/loadOp [V]: image GENERAL after target_end, copy in GENERAL, next pass GENERAL->attachment; no UNDEFINED transition after creation, no render pass object. loadOp from guest (CLEAR/LOAD/DONT_CARE, arm64_exec_run.c:831-839), storeOp STORE. Tile suspend/resume restores GENERAL and resumes with LOAD. Only guest CLEAR/DONT_CARE or ms_pull flag-1 upload (:460-474, case E) drops old content.
- Verdicts: GPU completion correct on all read paths; host visibility NOT proven (no HOST_READ barrier; driver-dependent [I]); guest-write correctness only partly verified (wbverify proves write/read agree, not format/stride/guest view); frame identity holds in immediate mode, not guaranteed in swap mode (display_swap pays all owed surfaces from image state at display time, whichever mapping the swap names; not exercised).
- Not checked: runtime/validation layers, thread interleaving of display ops vs exec drain, which memory type a real device returns, guest-side view.

## Library integration 2026-11-27: research/g7-integ2 = 8aa26da (sampler 345f14e + hostbarrier 90f67f3 + devinfo a8c9abc; fast-forward of research/g7-tmpint; 14 files, +966/-26; fresh-build suite 132 ok, 0 fail, 0 skipped listed). Henge LAGFX_SHA stays ece74ae; no new APK.
- Implemented + host-verified (lavapipe only): HOST_READ barrier after image->staging copies in arm64_resources.c; generation-checked pending-copy tracking; clear-on-failure paths (submit fail, sync fail, device-lost via hooks 5-9, timeout keeps pending); g7-wb-sync counters; sync-validation control (deliberate hazard flagged, rest 0 messages); g7-vkdev diagnostic (limits with maxPerStageResources VS 25 / FS 29 vs descriptor count 28/30, MSAA masks, memory types, supported/enabled split from real create-info).
- Fix 5 is NOT recovery: counter always; owed=true only in swap mode; immediate-mode descriptor failure -> frame not recovered (open item).
- NOT verified / not done: Adreno behaviour of everything; Android NDK/Bionic build (only aarch64-linux-gnu syntax check); HOST barriers in render_target.c, display.c, display_blit.c never executed by a test; staging memoryTypeIndex log line never seen printed; real fence timeout/device loss; L8 distribution suitability; test hooks 1-10 are plain globals (no env/protocol path) but not compiled out - follow-up: guard with LAGFX_ENABLE_TEST_HOOKS for release builds; fixes 3, 4, 6 (wbverify independence, swap-mode ordering, HOST_CACHED staging) remain proposals.
- Before next APK: Android ARM64/NDK build, check-g7exec-launcher-source.sh, bump LAGFX_SHA, artifact verification.

## -13 on-device results 2026-11-27 (Adreno 840, bundle pipefail_b7d3e8365670fd6c == 50a6804e... same PSO; current APK ece74ae)
- Reduce ladder run twice, 119 rows, identical row-by-row both times: BUILT 15, FAIL 90, n/a 4, 10 "CRASH" (= not run: the 10 spirv-opt asset files are not shipped; pipeline_reduce.c:699-707 skips without a row line; G7PipeRepro.java:66-67 labels it CRASH; F: result for those 10 UNKNOWN, not a crash).
- Matrix (M0..M10) run once: 17 FAIL, 0 built, M8/M8c/M10 n/a. Variant matrix a..j: d0 (both stubbed) OK, d1 (real VS + stub FS) OK, d2 (stub VS + real FS) FAIL; formats 44/97/37, blend off, no depth/stencil, no ROAA flag, 32-bit indices, undef variants all FAIL. Log line 'matrix: 2 built, 14 failed, 1 not applicable' = old variant matrix a..j incl. controls d0/d1 (pipeline_repro.c:302), NOT the M-matrix; the M-matrix summary is the 'built=0 failed=17 na=2' line (pipeline_matrix.c:448). Relabel is a proposal.
- Reading (INFER unless marked): state/layout/render-pass/flag/format are not the cause (all Matrix rows FAIL, IFC with IA declared + ROAA flag + all capabilities BUILT). Failure follows the original fragment module body.
- CH10 (FAIL) vs CH11 (BUILT): only difference = 5 OpLoad of FS Input variables (Locations 2-6) -> OpCopyObject null [V offline, regenerated rows match device log 103/103]. In CH10 those loads are nearly dead (loc3/loc5 no users, loc6 unused half convert, loc2/loc4 feed one OpSelect each, closure 108 of 3404); only 5 of 473 blocks reachable; nulling makes essentially no new code dead => the earlier 'driver constant-folds' idea is NOT supported. RI8 (inputs nulled, no entry cut, 13,398 inst) FAILs; CUT7..CUT354 (live inputs) FAIL; IFC (3,043 inst, no locals, 1 block) BUILT. 1,944 function-local variables + 473 blocks are common to CH rows. Open: hypotheses A (size/structure AND live varying loads), B (one input x construct), C (other); Tier-1 grid in reduce-ch10-ch11-analysis.md.
- OpImageRead is neither sufficient nor necessary (absent in CH10/CH11; present in RI6 (BUILT, results dead) and CUT7 (FAIL)).
- Not done: new rows need new library rewrites (prune unreachable blocks/unused locals; minimal entry loading inputs) and a new APK. Nothing changed yet.

## F-2 split + idle-gap diagnostics + run-20261127-152759-034 analysis 2026-11-27 (library research/g7-f2-readback 5c6f705, research/g7-gapdiag aff4271; neither merged, neither in the test APK; lavapipe only, Adreno and Android output unverified)
- 독립 readback (F-2, fix 3 of the L5 audit) activation split [V by unit tests, lavapipe]: LAGFX_WB_VERIFY=1 no longer enables it; LAGFX_GPU_READBACK=1 enables it alone; both give the full A/B/C comparison (GPU image vs 기존 staging vs guest memory). New checks: same swap + mapping generation + subresource, layout restored, fence completion, host-read barrier, non-coherent invalidate, row pitch, image lifetime, failure leaves state unchanged. Flag matrix test (neither / WB only / READBACK only / both) asserts no readback GPU work or allocation when READBACK is off. Log line states whether readback sync is enabled; total fence-wait ms counter added. Caveat: the readback sync itself may hide frame-freshness races (it adds a fence wait). Suite 148 ok / 0 fail / 1 skipped.
- Run 20261127-152759-034 (Adreno 840 device, analysis offline, report /tmp/op0009-report.md): 151 swaps in the first 47 s, then no command for ~579 s; ch4 op 0x0009 (payload 1) at 626.2 s, followed by 63 resource hints (0x3e/0x3f, first seen here), 85 unmaps, 109 remove-object, 2 drop-task-cache, op 0x0009 (payload 0) at 632.6 s, CmdDefineHostTask REDEFINED root pfn, ~32 s silence, then 2 execs (SimpleColor fill = opaque black 1920x1080 RGBA16F, verified by hash 6b01942564bcb383 of the 기존 staging/guest memory bytes; UberComposite of a 17x23 texture = cursor) and swaps #152/#153. Final frame = black + 76 cursor pixels. [V from logs/dump]
- Same op 0x0009 appears 601 / 602 / 605 s after the first swap in three runs on two days, independent of content [V]. Ranked [I]: (1) guest-side idle timer / display-GPU context teardown, (2) guest context rebuild with slow window restore, (3) guest waits for a display event the library never raises (weakest; no pending stamp or held channel at any time, VBL ticks 0 for the whole run), (4) library stall (low), (5) host artefact (lowest). Meaning of ch4 op 0x0009 is NOT known [N]. No ACK / VBL injection is proposed - no evidence.
- Missing data (post-gap exec buffers, vertex/mvp/UberParams bytes, load/store actions, viewport, scissor, mid-run PNG) cannot be recovered from this run. Library branch research/g7-gapdiag (default on, logging only, LAGFX_GAPDIAG=0 off, LAGFX_GAPDIAG_GAP_MS default 20000) adds g7-gap / g7-gap-pvg-ops / g7-op09 / g7-gap-swap / g7-gap-pass / g7-gap-draw / g7-gap-final lines + unit test gap-diag-unit; suite 148 ok / 0 fail / 1 skipped (lavapipe host). Still open: Henge-side mid-run PNG on frame change, raw buffer capture for the first execs after a gap, per-command trace + doorbell read log around gaps.
- Before using any of this: both library branches need review/merge into the integration line, an Android NDK build, a new APK and LAGFX_SHA bump; nothing here is Adreno- or Android-output-verified.

## Status 2026-11-27 (coordinator list; split: implemented / build-verified / device-verified. Device-verified = NO unless a device log proves it. Android 출력 is unverified everywhere.)
### 1. integ4 device run run-20261127-152759-034 (Henge 24e4952, library 6ab9c3a; Adreno 840)
- Device-verified [V from logs]: binding fix present; -13 persists on all 17 matrix rows (no pipeline built); RGBA16F wbverify 4/4 pass (swaps 0, 30, 148, 151; this compares guest memory with 기존 staging, not an 독립 readback of the GPU image); Startup Disk screen reached; swaps stop at 151-153 after a ~579 s command silence; final frame black + 76 cursor pixels.
- Black final frame, ranked hypotheses [I] (details and evidence: /tmp/op0009-report.md): (1) guest idle timer / display-GPU context teardown around ch4 op 0x0009 (601-605 s after the first swap in three runs); (2) guest context rebuild (CmdDefineHostTask REDEFINED) with slow window restore; (3) guest waits for a display event never raised (weakest; VBL ticks 0, nothing pending); (4) library stall; (5) host artefact. Op 0x0009 meaning [N]. No ACK/VBL injection proposed.
### 2. integ5 + UI fix APK (frozen comparison baseline)
- Henge 7cbc24b, library 3ca2128, run 45954565563, versionName 0.2+7cbc24b, versionCode 28535898. Build-verified (CI artifact); device test PENDING (device-verified: NO).
### 3. Offline branches (library unless noted; lavapipe/host only, none device-verified)
- g7-audit-fix b55436d..ed75491: S04-S07 and D1 fixed (implemented, host-tested); D2 deferred.
- g7-texview 0a25bfa f88648e 48045e1: mip/layer views, array layer, opt-in LAGFX_CUBIC; unnormalized stage keeps level0/layer0 views (conservative).
- g7-qcom-tile a9e608f dacc194: detection/activation only; native tile path NOT implemented.
- g7-qcom-probe 95c6967: standalone E1-E6 probe; NDK build not done.
- g7-gamma c5a2526: 16 KiB diag reader fix. Older runs: gamma LUT = 3 planes x 257 float32 identity ramp in task 0; sum = wrapping u32 word checksum 0x48400000. Applying gamma NOT implemented. Open: why integ4 task 0 read failed.
- g7-msaa da772ee: implemented, lavapipe-verified; no guest MS capture exists.
- g7-f2-readback d6be7c1 + 5c6f705 (독립 readback, activation split; 148 ok/0 fail/1 skipped); g7-gapdiag aff4271 (idle-gap logging, default on; unit test gap-diag-unit).
- In progress / not integrated: g7-ssa; g7-addrfix (P0: compute op 0x37 and root op 0x20 run the legacy 4 KiB translator with identity-GPA fallback in arm64 mode; not observed in integ4); g7-audit-fix2 (S06 loop discard, S04/S05/S07 follow-ups, validation baseline list, classification of 39 stage-interface mismatches).
### 4. Open list
- -13 root cause; VBL; boot to macOS (AUX/BaseSystem rp0); initial firmware logo; Device Lock / JIT / TLB / swap performance; Gamma owner-task decision and application; MSAA guest capture; Cubic filter value 2 meaning unconfirmed (no captured sampler uses it); ASan SMPN premise; LeakSanitizer not root-caused.

## Status 2026-11-27 (integ7): Henge branch research/g7-integ7-henge. Device-verified = NO for everything below. research/android-port 7cbc24b stays the integ5 baseline (untouched).
### 5. What the integ7 Henge branch contains (merge order: base g7-hjit2, then g7-jit3, g7-hjit3, g7-ledger-1127; then two commits of its own)
- Implemented: g7-hjit2 (JIT size spinner, F1 fb0 sampler, VBL_EXP switches in devices/pvg_lite.c, nvram1 S0 log / S1 pre-seed, jit1-henge counters); g7-jit3 (engine: flush-request causes, duplicate_translation_*, emit_fail_region/deterministic/retry_exhausted, first/retranslation ticks, core/emitfail.h, core/jitstats.h; includes jit2); g7-hjit3 (launcher: exact-stats checkbox passing G7_STATS_EXACT=2048, kill race fix in Run.cancel()); g7-ledger-1127 (this ledger). integ7's own work: the runner's 10 s `g7-jit:` line now also carries `req=`, `req_region/table/emitfail/pend_lookup/pend_publish/other`, `req_stw`, `dup=`, `dup_mb`, `dup_s`, `ef_region/ef_det/ef_exh`, `first_s`, `retrans_s` (old fields and order unchanged; format in docs/g7-analysis-notes.md); one doc sentence reworded so tools/check-no-test-flags.sh passes after the hjit3 merge.
- Build-verified (Linux x86 host, no device): tools/pvg-test.sh 219 checks (plain and ASan/UBSan), tools/jitstats-test.sh (jitstats 100081 checks, emitfail 30), tools/check-jit-drop-sites.sh (includes aarch64-linux-gnu-gcc -fsyntax-only -Wall -Wextra of core/*.c), tools/g7-exec-launcher-test.sh, tools/check-g7exec-launcher-source.sh, tools/check-no-test-flags.sh, tools/g7-nvram-test.sh, tools/g7-fb0-test.sh, tools/g7-fbprobe-test.sh, tools/g7-frames-test.sh; host/ui_runner_vm_clone.c compiled with aarch64-linux-gnu-gcc -fsyntax-only -Wall -Wextra -Werror. NOT built: the Android APK / arm64 runner binary (no Android SDK, no arm64 host here); the library is not touched by this branch.
- Library pin: to be updated after approval. The workflow/submodule pin was not changed on this branch; no CI was triggered; no APK was published.
### 6. Run plans (one change at a time; the ordered checklist with settings and log lines is docs/integ7-henge-runbook.md)
- J0/J1 (JIT size): J0 = JIT 64 MiB (the default), J1 = 256 MiB, same boot, same run time, exact stats OFF. Compare per 10 s window `full=`/`dropped_blocks=`/`req_region=`, `dup_mb`, `ef_*`, `first_s` vs `retrans_s`, `majflt`/`swap`, and the time to the same boot stage. Then (only if J0/J1 say so) J2 = 128, J3 = 512, J4 = the better one with exact ON. Order of levers after that: capacity, then duplicate avoidance if dup is a few percent of the region, then selective eviction (docs/research/jit-reverification.md section 8).
- NVRAM S0/S1: S0 (log only, default ON) rides along with every run; read `g7-nvram:` lines and the summary for whether a "3VVN" store was seen and what the guest wrote. S1 (pre-seed `auto-boot=true`, default OFF) is a separate later run, only if S0 shows a valid store, and only one value (auto-boot) first; `boot-volume` has no default and its format is unknown [N]. It writes into the clone's aux image: use a clone made for that run.
- fb0 (F1): default OFF in the dialog since integ7b (T6); only the dedicated F0 run turns it on. It samples 250 ms for 60 s and writes at most 200 lines / 3 dumps (dumps need the shader/pipeline dump checkbox). Read `nz_first_t=` and the `end` line cost on the phone. A control run with it OFF is needed only if timing differs from older runs.
- VBL_EXP: display-events checkbox ON alone first (V1), then the spinner values `tick_none`, `bit3_once` (both with display events ON), and `swap_no_or2`; one value per run; read `g7-vbl:` init/counters and whether the swaps continue past the ~150 seen in run-20261127-152759-034 and whether the final frame stays black.
### 7. Open items (carried into integ7, unresolved)
- 0x12f copy_texture_to_texture: a sibling bug of the one already fixed is open (not analysed in this branch; the Henge repo has no detail beyond docs/gpu-research/vulkan-backend.md, which lists 0x12f as vkCmdCopyImage).
- Blit ops 0x140/0x141: payload undecoded (0x141 is listed as vkCmdClearColorImage in docs/gpu-research/vulkan-backend.md; the payload layout is not decoded).
- hv_knob_set is not called from the Android runner (only host/main.c's "knob" command reaches it), so no engine knob can be changed at run time from the phone; `req_other` therefore stays 0 unless HV_IC_FLUSH-type paths fire.
- Everything in section 1 (black final frame after ~579 s command silence, -13, VBL) stays as listed there; nothing in integ7 claims to fix it.
### 8. integ7b (branch research/g7-integ7b, from af4dc01; device-verified = NO for everything)
- T1 [I][V host]: whole-VM stop on emit failure (HV_HALT_ENGINE, exit 4, ENGINE_FATAL verdict); explicit lookup outcomes (HV_LK_*); HV_TR_E_GROUP is not a reachable final failure (last attempt is nogroup=1), checked statically. Open compatibility item: MAX_WORDS/relocation overflow needs block splitting later (separate from the dispatcher).
- T2 [I][V]: exact-stats peak budget 100/150/200/0 MiB from the launcher (default 100, exact OFF by default); UI text states the real capacity.
- T3 [I][V JVM]: g7-kill names match actions. T4 [I][V host fault injection]: NVRAM pre-seed backup/restore, fail closed, clone-only.
- T5 [I][V host]: VBL experiment bit3_on_enable (index 4). Semantics: next tick after the enable write, not inside the MMIO write. T6 [I][V]: fb0 default OFF, not remembered, G7_FB0 unset by default; F1 only in the dedicated F0 run.
- T7 [I][V JVM]: no launcher path existed; added two checkboxes LAGFX_GPU_READBACK / LAGFX_WB_VERIFY (default OFF, not remembered, logged). Other library flags: only those already listed in the runbook can be passed; no generic mechanism.
- T9 [I][V host+JVM, Android UI not compiled]: sub-fix of the existing "display output" task. Pre-fix screenshots (96x64 preview) cannot judge Apple-logo quality or text legibility; fb0 dumps and PVG staging dumps remain the evidence. The frame file holds the guest framebuffer size, which may differ from the PVG surface.

## integ7c on-device baseline + input correction 2026-11-27 (APK run 45984975578 = Henge 9c37010 + lib 30ccf5e; USB mode A, JIT 64 MiB, GPU ON, write-back immediate; 900 s; no code change in this entry)
- [V log] Boot reaches the "Choose Startup Disk" window (list shows Macintosh HD, macOS 15.6.1) by ~t=31 s; no GPU command after that (display_submits=151, last_command_age_ms=868067 at the end); both vCPUs idle at the same PC (active=0). Final state is a static window, NOT proof of a black screen (the black last frame in the older export zip belongs to the older build 24e4952/6ab9c3a).
- [V log] boot_args rp0 = .../usr/standalone/firmware/arm64eBaseSystem.dmg. [I] The guest booted the BaseSystem/Recovery-style environment; why (empty boot-volume NVRAM vs other) is open. NVRAM: aux_writes=10 (1 MiB, early), entries set=0, no boot-volume value written in this run.
- [V log] JIT 64 MiB: flushes 13 @10 s, 45 @20 s, 77 @60 s, 95 @890 s; dropped_blocks 21,175,380; emit_fail=0; flush pressure is a boot-phase effect. swap ~1.99 GiB at the end (RSS 505 MiB is not a memory saving). This is the J0 baseline; it ran with write-back verify ACTIVE (see next line).
- [V code+log] "wb_verify=OFF (unset)" (T7 checkbox) and "write-back verify ON" are both printed because the immediate write-back mode (gpuWritebackMode==1) sets LAGFX_WB_VERIFY=1 itself (G7CloneBoot.java); wbverify lines exist in the library log. Label problem only, not an env mismatch.
- [V log] Pipeline: 2 build failures, both VK_ERROR_UNKNOWN(-13), same FS c65cc4d1 (engine-side names vs=b3ff20df fs=a08c83bf, PSO 30 fmt44 / PSO 44 fmt97); draws 824 done, 32 skipped (no_pipeline). Not render-target-format specific. No new reduction since the M0..M9 matrix (all failed; M8/M8c not run).
- [V log] Tile: skip_rt=2, why format_not_rgba16f=2 (first_refused vkformat=44); independent of the subgroup-64 question.
- [V log+code, CORRECTION] Input: 125 INJECT-CMD accepted, 249 kbd reports reached the xHCI buffer, guest consumption unknown, no visible reaction. "usb device port present: 0" is the DFU/probe virtio-usb port (board.vusb, created only for installer/usb_on_normal_boot) and says nothing about HID: the keyboard is the xHCI HID (board.usb) and the mouse is virtio-input, present in every USB mode. The earlier "USB mode A is the cause / try mode C" advice is withdrawn; modes D/E are not needed for input and E changes AUX.
- cd49825 (research/g7-integ7d-input) is a status-report fix (REJECTED when the guest-facing device is absent, g7-input line, "not a delivery claim" wording). It does NOT resolve the input problem; device-unverified.
- Open next (device, current APK): mouse click on Macintosh HD via the preview-tap path (move + DOWN + UP), then Restart...; keyboard separately. Screen-unchanged is not proof of input failure while the -13 pipeline is skipped.
- Export run selection (research/g7-integ7d-input): [V code] the export dialog listed only dump folders (listRuns of g7_gpudump) with the newest preselected, so a run with GPU data dump OFF (no folder) silently exported the previous run's dump, PNGs and logs (run-info.txt/vm_log of the OLD run), while export-info.txt carried the NEW exporter commit. [I] this is the stale zip seen on the device (run 20261127-152759-034 from 24e4952/6ab9c3a). Fix: the current run is the newest g7_cboot_ log; if it has no dump folder, element 0 is a logs-only entry (its own cboot + lagfx logs, first line of export-info.txt and the UI message state "this run has no GPU dump (GPU data dump was OFF); logs only"); an older run is exported only when chosen and its first line says OLDER RUN with run id and date; run options (jit_mb, vbl_exp, display events, usb mode, clone, wb_verify) are parsed from that run's own g7-gpu-options / g7-jit-config / g7-run-config (new log line, text only) header lines, else UNKNOWN. The "wb_verify=OFF (unset)" label now states the effective value from the environment actually built (ON via immediate write-back mode / checkbox). Behaviour unchanged. Tests: G7ExecDumpExportTest and G7CloneBootTest extended (host JVM). Device: NOT verified; APK not built. Follow-up: cboot/lagfx/dump matching is by newest g7_cboot_ + run-info vm_log / time window; a shared run_id across all three is a known follow-up (not done). Clone/usb mode of older logs are read from the runner lines "ui_runner_vm_clone: clone folder ..." / "ui_runner_vm_clone usb mode N"; wb_verify is now logged as requested / effective / reason.

## MSAA framebuffer fetch 2026-11-28 (library research/g7-msaa-tile b27cce8 -> a1026ec -> 4def9c4; merged by fast-forward into research/g7-integration; implemented + host-verified on lavapipe, device-verified = NO)
- [V host] Multisampled fetch = SPIR-V rewrite (spv_msfetch.c): SubpassData images become multisampled, each read takes the invocation's SampleId, SampleRateShading. Reviewer-found heap overflow (3 vs 6 words per read) fixed; ASan reproduced it on b27cce8 and is clean on a1026ec (spv-msfetch-unit: 1/2/16/32/64 reads x 4 shapes, spirv-val, malformed-word sweep). The malformed sweep found a second overflow (counting vs emit predicate), also fixed.
- [V host] Guest test: two draws with per-sample distinct start values match the CPU 4x reference; SampleId forced to 0 (test seam) no longer matches.
- [V host] Device gate: sampleRateShading and Vulkan 1.4 dynamicRenderingLocalReadMultisampledAttachments. lavapipe reports that property 0, so MS fetch is refused there unless LAGFX_VK_FORCE_MS_LOCAL_READ=1 (renders correctly, outside the spec).
- Open (reviewer 08:52): (1) distinguish devices with the Vulkan 1.3 + KHR extension from Vulkan 1.4 devices for the MS local-read decision (today: only 1.4 can say yes; an extension-only device is always refused). (2) Query the property through the real struct (VkPhysicalDeviceVulkan14Properties) once the NDK / header floor allows, instead of the sType 56 + offset read in instance.c. (3) Done in 4def9c4: LAGFX_VK_FORCE_MS_LOCAL_READ counts only for the value 1. (4) Report "all validation messages" and "selected shader messages" separately: case 12 counts only messages naming SPIR-V / SubpassData / Sample etc.; layout, barrier and renderPass messages are not counted there, and the layer-version attribution is not proven (the baseline also emitted such messages). (5) Keep real run logs (ASan, full suite, spirv-val output) as CI / verification artifacts, not only in /tmp.
- Open (earlier): MSAA tile dispatch (tile_ms_refused), needs a guest MS capture (L1). Adreno cost of per-sample shading unmeasured. shader-translate (unit) fails in this container (llc rejects the bitcode), also before this change.
- Library pin for the next APK: 4def9c48d628 (Henge workflow LAGFX_SHA / G7_LAGFX_SHA).

## Completion levels 2026-11-28 (reviewer 09:00 six-level scale; accepted; library research/g7-integration = 528c1c8e1bf9; the reviewer did not read function bodies or run tests, so this table is MY evidence, tagged)
Levels: 1 function implemented, 2 error / exception paths checked, 3 unit / regression tests pass, 4 wired into the real VM execution path, 5 Android APK built AND run on the device, 6 correct behaviour in a real guest. Anything below 6 is a PARTIAL implementation, not done.
- Framebuffer fetch 1x: 1-3 [V host lavapipe]; 4 [V code: prepare_pipeline / bind_descriptors on the exec path]; 5 APK builds (CI link-only), device run NOT done; 6 NO. Whether the -13 pipeline failures are fetch related is OPEN (fbfetch-vs-minus13.md).
- Framebuffer fetch MSAA: 1-3 [V host, ASan + spirv-val + per-sample test]; 4 gated off on lavapipe (advertised property 0) unless forced; 5-6 NO; no guest MS capture exists.
- Gamma LUT apply: 1-3 [V host]; 4 [V code: display_blit.c, opt-in LAGFX_GAMMA_APPLY=1]; 5-6 NO (no non-identity table ever captured).
- Write-back recovery, helper sampler, Tier-1 runner: 1-3 [V host]; 4 partly; 5-6 NO. Blit / fill / copy / mipmap: 1-3 for the ops that exist (blit-mipgen-unit etc.); the angular boot logo has NO established cause, not attributed to blit or mipmap.
- Input (mouse / keyboard): delivery to the xHCI buffer logged (accepted, 249 reports); guest consumption NOT confirmed; 6 NO. ARM64 JIT: runs (flush / dropped_blocks stats in integ7c); equivalence vs a reference and with / without JIT timing NOT measured here.
- Android APK: CI link + package only ("NOT run"); latest-library APK = the run for this pin; device regression NOT done. Next real step is a DEVICE baseline run of this APK (boot, GPU stats line, input), not more library tests.

## APK / library pin correction + Gamma follow-ups 2026-11-28 (reviewer 09:02 / 09:03; accepted)
- Pins (library research/g7-integration vs the Henge workflow pin vs the APK built from it): run 46084951799 = Henge c69edc4, pin 4def9c4 (MSAA fetch fixes, NO gamma). Run 46085602263 = Henge e19d8c4, pin 528c1c8 (+ gamma apply v1). The branch was ahead of the first APK at the time of the reviewer's check; both were true at different times. Next APK = Henge pin 081c6d168 (gamma v2 + launcher options); its run id is added when it finishes.
- Gamma v2 (library 081c6d1): exact identity vs near identity (separate results / counters, neither applied); tables rebuilt only on a new accepted generation; a changed table after acceptance is validated again (replaces the old on a match, DROPS it on failure: nothing applied rather than stale); a zero descriptor never clears the selection; table + state committed under one lock; lagfx_protocol_free resets the selection; stats read atomically; table size checked (count / nwords / bytes). Applied in BOTH scanout writers (display_blit.c and display.c's clear write-back) to a per-present copy, never to the Vulkan image or a reused buffer. UNORM and SRGB bytes get the SAME transform: colour space [N]. Plane order R,G,B [N]. CPU cost not measured (theoretical 55 MP/s at 720p60); no GPU path before a non-identity table exists. Default OFF.
- Launcher: before this entry there was NO Gamma option. Added two checkboxes (default OFF, not remembered): LAGFX_GAMMA_APPLY=1 and LAGFX_VK_FORCE_MS_LOCAL_READ=1, both removed from the inherited env first, both written into the g7-gpu-options note. Android compile = CI only; not run on a device.
- MSAA follow-ups still open: Vulkan 1.3 + KHR extension vs 1.4 decision (today only 1.4 can say yes), query through the real struct instead of sType 56 + offset, report all validation messages and the selected ones separately.
- shader translate (unit) failure, cause found: the container's llc is LLVM 18.1.3 and lists no SPIR-V target ("unable to get target for 'spirv64-unknown-vulkan1.3'"; the bitcode is also rejected as malformed by that older llc). Environmental, not the library; it needs the LLVM with the SPIR-V backend used in CI / production. Evidence: docs/research/evidence/2026-11-28/ (shader-translate-failure.txt, llc-version.txt, full-suite-summary.txt 175 ok / 1 fail / 1 skip, ASan runs of spv-msfetch-unit and arm64-msaa-guest-unit).
- Order from the reviewer kept: (1) device baseline run of the existing APK (needs the phone; not possible from here), (2) gamma / launcher (done above), (3) AIR atomic scope, (4) JIT / RAM measurements. None of these replaces a device check; MSAA tile and gamma stay "not done" until a guest shows them.

## 2026-11-28 (later): APK run for the gamma-v2 pin, AIR Atomic classification

- Android G7 lagfx APK for Henge 4b702e7 (pin 081c6d1): **FAILED** (run 46086340798). Cause: `tools/check-g7exec-launcher-source.sh` still expected the old two-field declaration of the option flags; not a compile error. Fixed in f5ff5bc (rule now covers `gammaApply` / `msLocalReadForce`: default OFF, only "1", inherited values removed). The same CI step's tools were run locally first.
- Android G7 lagfx APK for f5ff5bc (pin 081c6d1): **built successfully** (run 46087153739, manual dispatch because the push path filter did not match). Level: link/compile-integrated APK only; **not device-verified**.
- AIR Atomic classification (library branch `research/g7-air-atomic`, 5f32a1d, not merged into `research/g7-integration`): 198 cells = 6 SUPPORTED_V (seen in real Apple modules), 104 SUPPORTED_N (extrapolated spelling), 88 REFUSED (76 spelling, 6 float, 6 i64_return). Level: host-translated; not device-verified. Per-cell table: `evidence/2026-11-28/air-atomic-matrix.tsv`; summary: library `docs/air-atomic-coverage.md`.
  - Partial: 64-bit ops are accepted for every op and for local memory, wider than MSL (ulong min/max, device memory only); cmpxchg only in one synthetic form.
  - Unimplemented: f32 other than add, `air.atomic.fence`, non-relaxed memory orders, scopes other than 2 (strict).
- Still open: device baseline run of the existing APK (needs the phone), JIT/RAM measurements, MSAA tile, Vulkan 1.3+extension vs 1.4 decision for MS local read.

## 2026-11-28 (review of f5ff5bc / 5f32a1d): Gamma state, atomics merge, JIT/RAM plan, device baseline

- **Device baseline (fixed):** Henge f5ff5bc + library pin 081c6d1 + APK run 46087153739 (henge-g7-lagfx-test-apk). Built; **not device-verified**. Compare every later APK against it (same switches: JIT MiB, GPU, write-back mode, gamma/ms-force OFF). The pin is intentionally NOT moved for the fixes below, so the baseline stays testable; a new pin means a new APK run recorded here.
- **Gamma (library 904eef6, on `research/g7-integration` 67839b7, NOT in the baseline APK):**
  - [V code] `copy` / `planar` scratch of the table build were `static` and used outside the cache lock; the two present paths (display.c, display_blit.c) could race on a cache miss. Now per-call heap buffers; 4-thread test (cache misses forced by changing tables) and ASan pass. Not proven race-free by TSan (not run).
  - GD_MAX_REREADS = 16 is a **diagnostic budget, not a product policy**: after it is spent a changed table is ignored; this is now counted (`reread_capped`, counts only descriptors that differ from the active table) so a long session cannot silently stay on a stale table unseen. Whether to lift it (e.g. rate-based) is open until a real guest shows how often tables change.
  - Unchanged: plane order, UNORM/SRGB treatment and checksum-based selection remain assumptions; default OFF; no non-identity guest table seen => Gamma stays partial.
- **AIR Atomic:** classification branch merged into `research/g7-integration` (full suite 176 ok / 1 fail (shader translate: llc has no SPIR-V target, environmental) / 1 skip (pipefail bundles, needs dir)). That commit changed tests/docs only; the lowering `translate_function.c` is unchanged, so no atomic capability was added. 88 refused cells are not a to-do list; 64-bit superset is NOT established harmless (doc corrected). Three levels kept apart: translated / SPIR-V valid / GPU-executed (only translation is covered by the matrix).
- **JIT/RAM (branch `research/g7-jit-ram` in the library is empty; the JIT and its stats live in the Henge engine, core/jitstats.h):** no optimization made, none claimed. Existing on-device J0 baseline (integ7c, JIT 64 MiB, 900 s): flushes 13@10s / 45@20s / 77@60s / 95@890s, dropped_blocks 21,175,380, emit_fail 0, swap ~1.99 GiB, RSS 505 MiB. Plan, all needing the phone: run J1 (256 MiB) and J0 on the same APK, same boot, same duration, exact stats OFF; record per window flushes, dropped_blocks, req_region, run time to the same guest state (Choose Startup Disk), and **RSS + PSS + swap + MemAvailable together** (RSS alone hides swap). A change counts as an improvement only when swap/total memory and time-to-state both do not get worse; added counters are diagnostics, reported separately.

## 2026-11-28 (review of 67839b7): comparison APK, J2, Gamma wrap-up

- New comparison APK: pin 081c6d1 -> 67839b7 (gamma scratch race fix, reread_capped, atomic matrix test). The baseline APK (f5ff5bc / 081c6d1 / run 46087153739) is preserved by run id; JIT comparisons must use ONE APK and change only the JIT size.
- JIT size comparison set is now J0 64 MiB, J2 128 MiB (added at the reviewer's suggestion; the launcher already offers 128), J1 256 MiB; same APK, 2 vCPU / 2 GiB, GPU ON, gamma and ms-force OFF, 900 s; RSS + PSS + swap + MemAvailable + time to "Choose Startup Disk". 77 of 95 flushes (81%) fall in the first 60 s, so also report per-window flushes. dropped_blocks is a cumulative count, not unique blocks. Needs the phone; no result exists.
- Gamma status: host implementation done, **device verification pending**; no further feature work until a non-identity guest table exists. Follow-ups recorded: (a) two threads building different generations can store the cache out of order (next call compares generation and rebuilds, so a stale entry should not persist; not proven), (b) TSan not run.
- Comparison APK built: Henge (this commit's parent) + pin 67839b7, run 46089125408, success. Compile/link only; **not device-verified**.
- Gamma follow-up (b) done: `gamma-apply-unit` is ThreadSanitizer-clean (library one commit after 67839b7: test-only change, the pinned 67839b7 source is unchanged). Follow-up (a) (cache store order) still unproven.

## 2026-11-28 (review of 08dca5e): APK preservation
- The two APK artifacts (baseline run 46087153739, comparison run 46089125408) have `retention-days: 7` (expire about 2026-12-05) and no checksum was logged. This environment cannot download them (artifact host blocked by the agent proxy), so **no file or sha256 for these two exists here**. Action for the person with the phone / a browser: download both zips from the run pages before they expire and record `sha256sum`.
- Workflow now logs the APK sha256 + Henge / library SHAs in the job summary and keeps artifacts 30 days (next runs only; not retroactive).
- (Corrected below, see 'Signing (CORRECTION ...)': the APKs are signed with one fixed key.)

## 2026-11-28 (review of the Blit direction): classification of the 24 blit ops
- Library `docs/blit-coverage.md`, branch `research/g7-blit-census`, merged into `research/g7-integration` (3978fd6). Full suite 176 ok / 1 fail (shader translate, llc environmental) / 1 skip.
- Executed and CPU-compared on lavapipe (device-verified: none): 300 buf->tex, 301 buf->buf, 302 tex->buf, 303 tex->tex, 306 fill buffer, 319 fill pattern. No-ops by design: hints, sync, fences, invalidate-compressed.
- **Implemented but not wired, blocked on an unknown ARM64 payload:** 307 generate mipmaps (`lagfx_mipgen_record`, 2D only) and 321 fill texture with colour (x86-era lowering). Wiring them needs a real record; guessing the layout would write wrong texels, so not done.
- **No implementation, payload unknown:** 320, 304, 318, 305/312/313.
- Added only diagnostics: per-tag unexecuted/refused counters and the first 4 raw payloads per tag (warn log). It raises no coverage. Next device run: look for `blit tag NNN ... NOT EXECUTED` lines to get the layouts.
- The "sibling bug" of 0x12f listed earlier could not be identified by reading `blit_303` (format/type equality, bounds, overlap and lin pull/push checks are present and tested); it needs a failing capture. Recorded as unreproduced, not fixed.
- Reviewer's 8-step request: item 1 (classify) done; items 2, 5-7 only partially: no defect found without a capture, no new operation implemented, so no APK/20-item update beyond the census. The percentage scores in the review are the reviewer's estimates; coverage here did not change.

## 2026-11-28 (review of 3978fd6): diagnostic APK, sync analysis, signing
- **Diagnostic APK:** Henge 74bc846 + library e3ae150 (blit census + `g7-gpu-blit:` stats line), run 46090157736, built successfully, **not device-verified**. A run (46090074994) for the earlier pin 3978fd6 was cancelled: it lacked the stats line. Three APKs now: baseline f5ff5bc/081c6d1 (46087153739), gamma-fix 67839b7 (46089125408), diagnostic e3ae150 (46090157736). Their sha256: not obtainable from the first two here; the third is in its job summary.
- **Log path (code, not device):** blit per-tag lines are LAGFX_WARN (always emitted) and `g7-gpu-blit:` goes to stderr + the lagfx log (LAGFX_LOG_FILE, set by the launcher, bundled by the dump export as `lagfx_log=`). A unit test captures the diag output; the Android export itself was not exercised.
- **Sync / fence:** 314-317 are NOT classified as hints any more. Ordering is provided by `barrier(cb)` after every executed blit, one command buffer per exec and no overlapping execs (`pending_wait` / `busy_skipped`). Open: managed-resource CPU visibility without write-back flags, and what a skipped exec (busy_skipped) does to a fence value. Details in library `docs/blit-coverage.md`.
- **307 / 321:** table of what exists (lowering) vs what is missing (payload layout, adapter) added to the same doc. 303 sibling bug: still unreproduced; reviewed and untested conditions listed.
- **Signing (CORRECTION of the earlier 'temporary key' warning):** the three APK runs (46087153739, 46089125408, 46090157736) all carry the SAME signer certificate SHA-256 eb9cad5ef0acd5789690b84a31ed8320623a655b9590cda143642901f0141fec, and the job log shows no temporary-key warning, so a fixed key (the project keystore secret) was used. The three APKs should therefore install over one another with app data kept. Not verified on a phone; whether this key equals the one of the already installed app is unknown. The earlier ledger line claiming a temporary key was based on the workflow text, not on the run output.
- Diagnostic APK sha256 (the diagnostic APK file): 6f5cd2843fec641b9889b7d865a94db4e9dabf835aafebe208f34df50aa866d8 (Henge 74bc846, library e3ae150). The other two checksums are still unknown (artifacts not downloadable here).
- Level of all items: host / CI only. Completion percentages unchanged.

## 2026-11-28 (review of 74bc846): diagnostic gaps recorded, focus change
- Known limits of the Blit diagnostics (NOT fixed now; to be folded into the next feature APK, no extra build for them): (a) `g7-gpu-blit:` prints only when something was unexecuted or refused, so a missing line cannot distinguish "no blit at all" / "only supported blits" / "log not exported" - print the totals also when both counts are 0 (final stats); (b) the payload sample is the first 4 records per tag, at most 16 words (64 bytes), and the log prints the body size but no "truncated" flag; (c) the stats line buffer is 640 bytes, so with many different tags the tail can be cut.
- Sync/fence (314-317): order guaranteed by structure; CPU visibility and fence-value semantics when an exec is skipped are open, linked to item 16.
- Test order for the next phone session (reviewer): newest diagnostic APK only, 64 MiB JIT, reach "Choose Startup Disk", try click / Tab / arrows / Space / Enter on Macintosh HD, see whether Restart enables, export logs (input, display, pipeline, blit), then JIT 128 / 256. Blit work is paused until a log shows an unexecuted tag. Next source work: guest consumption of mouse/keyboard, normal boot, NVRAM, JIT/RAM.

## 2026-11-28 입력·NVRAM·JIT·RAM 구조 검토 (소스 읽기 + 호스트 시험; 실기기 미검증)

구분: 이 항목은 진단/기록이 아니라 실제 코드 수정 1건 + 소스 분석 결과다. 20개 추적 항목의 완료 상태는 바뀌지 않는다(최종 완료 0/20).

### 1. 키보드 경로 (devices/xhci.c, 커밋 17408be) — [implemented, host-verified]
- 경로: Android 키 → linux 키코드 → hv_xhci_key_linux → linux_to_hid → hv_xhci_key(상태 8바이트 갱신, 큐에 보고서 1개) → hv_machine_wake → CPU 스레드 hv_xhci_poll → run_ep_in(게스트가 올린 전송 버퍼에 기록, delivered++).
- 확인된 결함 1 (표): linux 111(KEY_DELETE)=0x00 이어서 Delete가 보고서를 만들지 않았다 → 0x4c. 86(KEY_102ND)→0x64, 99(SYSRQ)→0x46 도 같이 채움.
- 확인된 결함 2 (큐): 보고서 큐(256)가 가득 차면 새 보고서를 버렸다. 키 뗌 보고서가 버려지면 게스트에서 키가 눌린 채로 남을 수 있다. 보고서는 키 "상태 전체"이므로 가득 찼을 때는 가장 최근 대기 보고서를 최신 상태로 덮어쓰고 `coalesced` 카운터를 올린다.
- 합성 입력 시험 tests/test_xhci_keys.c (`make test-xhci-keys`, 11건 통과): Enter 누름/뗌 보고서, Shift+Tab 수정키 유지/해제 순서, 롤오버 간격 닫기, 중복 누름, 7번째 동시 키 무시, 큐 가득 참 + 합치기, Delete/102nd/SysRq, 자주 쓰는 22개 키 표 대조, 범위 밖 코드는 보고서 없음.
- 아직 모르는 것 [실기기 필요]: 게스트가 전송 버퍼를 실제로 올리는지(= 보고서가 "소비"되는지). 과거 "249 reports"는 delivered 가 아니라 pending 이었을 수 있다(상태줄 형식이 둘 다 찍음). 큐 용량 256에 가까운 값이면 게스트가 버퍼를 올리지 않았다는 신호다. 다음 로그에서 delivered 와 pending 을 따로 읽는다.
- 미검토(다음): virtio-input 마우스의 이동→버튼 순서와 좌표 변환(host/touch_input.h)은 기존 tests/test_input_inject.c 가 커버하는 범위 밖(게스트 쪽 소비)이 실기기 확인 대상.

### 2. 일반 부팅 / NVRAM — [소스 분석, 미검증]
- NVRAM 장치는 없다. NVRAM 은 보조 저장(aux) 이미지 안에 있고, 게스트의 NVRAM 쓰기 = aux 섹터 쓰기(hv_disk_write) + 동기화 = hv_disk_flush(fsync). 복제본(clone)의 aux 는 쓰기 가능으로 열린다. 저장/불러오기/재부팅 지속은 "aux 파일이 실제로 쓰이고 flush 되는가"로 환원된다. 기존 로그: aux_writes=10, flush 결과는 요약줄에 있음.
- BaseSystem(rp0)으로 부팅하는 이유: 소스에서 확인되는 것은 호스트가 boot-volume 을 만들지 않는다는 점과, 설치 직후 복구 환경의 auto-boot 가 false 일 수 있어 host/usb_host.c 의 autoboot_fix(모드 4: getenv → setenv auto-boot true → getenv → saveenv)가 그것을 고치려고 존재한다는 점이다. 원인 확정은 아님 [I]. 이 수정이 일반 실행에서 켜지는지(usb 모드 ≥ 4)와 saveenv 후 다음 일반 부팅에서 유지되는지는 실기기 로그로만 확인된다.
- 시동 디스크 선택 화면의 설정 저장(boot-volume)은 호스트 구현이 없다(게스트 펌웨어가 aux 에 쓰는 것에 의존). 미구현이라기보다 호스트 책임이 아니다; 쓰기가 aux 에 도달하는지가 확인 대상.

### 3. ARM64 JIT — [소스 분석, 미측정]
- 캐시는 전체 flush 방식이다: 부분 퇴출(LRU 등) 없음. flush 요청 원인은 코드 영역 가득 참 / 블록 표 가득 참 / emit 실패 / 대기 중 발견 / 기타로 분류되어 이미 세어진다(stats.flush_*). 중복 번역은 dup_* 카운터. 따라서 "캐시 크기 실험"(64/128/256 MiB)과 "엔진 개선"은 별개이며, 엔진 변경은 g7-jit 줄의 req_*, dup_mb 수치가 나온 뒤에만 한다. 근거 없는 알고리즘 변경은 하지 않았다.
- 소스에서 보이는 비효율 후보(미측정): flush 시 전체 재번역(first_s/retrans_s로 측정 가능), core/sysreg.c 의 IC(명령 캐시) 무효화는 HV_IC_FLUSH 환경변수가 있을 때만 전체 flush 를 요청한다(기본 꺼짐, 정정: 앞서 TLBI 로 적은 것은 틀림). 나머지 원인별 빈도는 실기기 측정 필요.

### 4. RAM / Swap — [소스 분석]
- 게스트 RAM: memfd MAP_SHARED(실패 시 익명). JIT: memfd 이중 매핑. 풍선(balloon): 장치와 구멍 뚫기(punch hole/madvise)는 구현돼 있으나 `HV_BALLOON` 환경변수가 있을 때만 생성된다(devices/vmapple.c). Android 실행기에서 이 변수를 설정하는 곳은 소스에 없다 → 실제 연결되지 않음(구현 있음 / 안드로이드 미연결). 이를 켜는 것은 기능 변경이므로 측정 없이 하지 않는다.
- GPU 이미지/스테이징/write-back/진단 메모리의 영역별 할당·해제 표는 아직 작성하지 않았다(다음 단계).

## 2026-11-28 검토 반영: 전달·완료 시험, 마우스 큐, aux 영속성 (호스트 시험; 실기기 미검증)
- 249 보고서: 원본 실행 로그는 저장소에 없다(기기 쪽 파일). 코드 사실: 상태줄의 `delivered-to-guest-buffer` 는 "게스트 USB 드라이버가 올린 전송 버퍼에 실제로 기록한 보고서 수", `pending` 은 큐에 남은 수다. 125개 명령 ≈ 키 누름+뗌 약 250 보고서이므로 249 는 delivered 일 수도, 전부 pending(게스트가 버퍼를 안 올림) 일 수도 있어 숫자만으로는 구분되지 않는다. 사용자가 보관한 원본 로그의 "INJECT:" 줄에서 두 필드를 읽어야 한다. 새 APK 로그는 둘을 항상 같이 찍는다.
- tests/test_xhci_keys.c 를 전달·완료 처리까지 확장(모의 게스트 RAM 1 MiB, 전송 링/이벤트 링): 버퍼 없음 → 전달 0·보고서 pending 유지·이벤트 없음; 버퍼 3개 → 2건 전달, 링 dequeue +2, 버퍼 내용(0x28 / 전부 0), 전송 이벤트(성공, 슬롯 1, 엔드포인트 IN, TRB 주소, 생산자 사이클 1), IP·EINT 설정; 이후 키는 세 번째 버퍼로; 이벤트 링 16칸 래핑 시 사이클 반전; 큐 포화 + 합치기 후 256개 모두 도착하고 마지막이 키 뗌. 21건 통과. 참고(미수정): IN 전송은 TRB 의 IOC 비트와 무관하게 항상 이벤트를 만든다(xHCI 규격은 IOC 일 때만); macOS 는 IOC 를 켜서 올리므로 영향 없다고 보지만 확인 안 됨.
- tests/test_virtio_input_events.c (마우스/키보드 virtio-input, 가상 큐 모의): 이동은 REL_X, REL_Y(음수 유지), SYN 순; 버튼은 눌림+SYN, 뗌+SYN 순; 버퍼 없으면 전달 0·이벤트 보존·인터럽트 없음; 8바이트 미만 버퍼는 short_write(전달 아님, 이벤트는 소비됨); 4096 링 포화 시 가장 오래된 것부터 버리고 dropped 로 센다. 8건 통과. 소스에서 보이는 약점(미수정): 포화 시 가장 오래된 SYN/버튼 경계가 버려질 수 있다(게스트가 4096 이벤트 동안 버퍼를 안 올릴 때만).
- tests/test_aux_persist.c (`make test-aux-persist`): 숨김 16 KB 오프셋의 aux 에 64 KiB NVRAM 크기 쓰기 → flush → 닫기 → 다시 열기 → 같은 바이트; 숨김 헤더 불변; 파일 오프셋 = 16384 + 게스트 오프셋; 범위 밖 쓰기 거부·집계; 파일 복사본(복제)이 같은 바이트를 가지며 복제 쓰기가 원본에 영향 없음; 읽기 전용은 쓰기 거부·flush 생략. 9건 통과. 이것은 호스트 파일 계층만 검증한다. 게스트가 시동 디스크 선택을 aux 에 쓰는지는 별개(실기기).
- 가드: tools/check-no-test-flags.sh 가 장부의 문자열(진단 APK 파일명) 때문에 실패하고 있었다 → 장부 표현을 고쳐 통과(OK). 이전 장부 커밋이 만든 회귀였다.
- Balloon: 구현은 있으나 `HV_BALLOON` 이 설정된 때만 생성되고 안드로이드 실행 경로에는 설정이 없다. 기본값은 변경하지 않았다. 효과는 게스트의 balloon 드라이버 지원과 반환 실적을 먼저 확인해야 한다(미확인).
- 새 APK: Henge 935b440, 라이브러리 핀 e3ae150 그대로(Henge 본체 변경만). 수동 실행 46092222288.
- APK 4 (입력 수정 포함): Henge 935b440 / 라이브러리 e3ae150 / 실행 46092222288 / sha256 1a0d56de4a3b8f825d83d4f26c5f9cee07efc4a9f0134f40a04674bc8a5a1303 / 서명 인증서 SHA-256 eb9cad5e…1fec(앞 세 APK와 동일). 빌드·정적 검사만 통과, 기기 미검증. 아티팩트는 30일 보관(약 2026-12-28까지); 앞의 두 APK 보관 기한(약 12-05)이 먼저 지난다.

## 2026-11-28 신규 기기 설치 APK (Galaxy Tab S8 "libipswdl.so가 이 APK에 없습니다")
- 원인 [V 코드/워크플로]: libipswdl.so·libromextract.so·libcurltool.so 는 일반 APK 워크플로(android-apk.yml)만 jniLibs/main 에 넣는다. G7 워크플로(android-g7exec.yml, android-g7lagfx.yml)는 g7exec jniLibs 에 러너·clone-boot·파이프라인 재현·네트워크 시험 프로그램만 넣어서, G7 APK 는 설정 버튼이 부르는 다운로더·ROM 추출기를 갖지 않았다. 기기 호환성 문제가 아니라 패키징 누락. 이미 IPSW·ROM 을 받아 둔 기기에서는 드러나지 않았다.
- 수정 (커밋 c802414): tools/g7-install-libs-build.sh 신규(공유): libromextract.so(필수; build-engine/romextract 복사), libipswdl.so(필수; tools/ipswdl-build.sh 출하 설정, 시험 스위치 없음), libcurltool.so(선택). 두 G7 워크플로에 단계 추가. tools/check-g7exec-apk.sh(exec/start)가 두 파일의 존재, AArch64, 최소 크기, 프로그램 식별 문자열("romextract: cannot read" / "dl: RESULT")을 검사. tools/g7exec-apk-check-test.sh 에 부정 사례 6건 추가(누락 2, x86, 엉뚱한 프로그램, 너무 작음 등), 통과.
- 빌드 확인 [CI]: 실행 46092873941, Henge c802414 / 라이브러리 e3ae150, 단계 로그에 libromextract.so·libipswdl.so 생성(AArch64) 및 APK 검사 통과. sha256 0b6524ebfe9056d7ea04216f449f954c2dee69fad1fcd6406909f9d77c1dcec4, 서명 인증서 eb9cad5e…1fec(동일). 키보드 수정(17408be) 포함. 기기 설치·실행 미검증.
- 아직 확인하지 못한 것: 이 APK 하나로 ROM·IPSW·ECID 준비 → 설치 → 부팅이 끝까지 되는지(실기기). 설정 단계가 쓰는 나머지 네이티브 파일(G0~G6 진단 프로그램 libvmrung*.so, libvmrun*.so, libuirunner*.so, libbmprobe.so)은 진단 버튼용이며 G7 설치 경로에서 쓰지 않으므로 넣지 않았다(필요하면 목록에서 추가). 20번 항목은 검토 의견대로 신규 설치 가능 여부가 실기기로 확인될 때까지 올리지 않는다.
- xHCI 이벤트 링 [V 코드, 미수정]: ERDP 는 저장만 하고(devices/xhci.c 660대) 이벤트 생성 쪽이 읽지 않는다 → 게스트가 아직 읽지 않은 이벤트를 덮어쓸 수 있고 규격의 Event Ring Full 처리도 없다. 앞 시험의 "17번째가 첫 항목을 덮어씀"은 이 구현의 현재 동작을 적은 것이지 올바른 동작이 아니다(내 표현이 부정확했다). 큐 크기를 넘기는 상황이 실제로 생기는지는 미확인; 수정은 ERDP 추적 + 가득 참 처리가 필요해 근거(게스트의 링 크기, 소비 속도) 확보 후 별도 변경으로 한다.
- IOC [규격 대조 미완]: 현재 IN 전송은 항상 이벤트를 만든다. 규격상 이벤트는 IOC, ISP 단축 패킷, 오류 등 여러 조건이 있어 IOC 만 보는 수정은 하지 않는다. macOS 가 IOC 를 항상 켠다는 근거는 없다 → 가정하지 않음.
- 마우스 큐 포화: 위험(잠재). 실제 포화 증거 없음, 입력 오류의 확정 원인으로 분류하지 않는다.

## 2026-11-28 신규 기기 설치 경로 전체 점검 (libvmrun.so 누락)
- 호출 경로 [V 소스]: IPSW 받기(libipswdl, 결과는 앱 files/vm 폴더) → ROM(findLocalRom/ensureRom, libromextract) → ROM 시험·ECID 파일(runVmrun이 먼저 libvmrun 존재를 검사한 뒤 ROM 준비, 설치기 부팅이 vm_ecid.txt 생성) → G7 설치 시작(G7 launcher가 ROM, ECID, files/vm의 IPSW 크기를 검사, G7 러너) → clone 부팅(clone 부팅 러너). c802414는 libvmrun 이 없어 runVmrun 첫 검사에서 중단했다. 앞 수정 때 한 파일씩 추가해서 경로 전체를 보지 못한 것이 원인이다.
- IPSW 보존: G7 launcher가 쓰는 IPSW 위치(privVmDir = files/vm)와 다운로더 출력 위치(ipswDir() = files/vm)가 같고, APK 덮어 설치는 앱 데이터를 지우지 않는다. 앱을 삭제하지 말 것(삭제 시 약 16.8GB IPSW 소실).
- 수정(18d2b4c): libvmrun.so 추가(필수, build-engine/vmrun, AArch64 + "usage: vmrun --rom" 확인), 자바가 이름을 부르는 모든 네이티브 라이브러리를 SHIPPED / OPTIONAL / NOT_SHIPPED 로 분류하는 tools/check-g7-native-manifest.sh 를 두 워크플로에 추가(분류 안 된 새 이름이 생기면 CI 실패, SHIPPED 인데 빌드 단계나 APK 검사가 없어도 실패). APK 검사 시험 3건 추가.
- NOT_SHIPPED(의도적으로 G7 APK에 없음; 해당 버튼은 "이 APK에 없습니다"라고 표시): G0~G6 진단용 vmrung*, vmrunirecv, vmruntss*, vmrunpreflight, restoreselftest, bmprobe, uirunner*, g7probe. 정지 스위치가 들어간 복원 스택이라 G7 APK 정책(검사 스크립트)과 맞지 않거나 진단 전용이다. 신규 설치 경로에는 쓰이지 않는다고 소스에서 확인했으나(위 경로), 기기에서 모든 버튼을 눌러 본 것은 아니다.
- APK 5: 실행 46094635577, Henge 18d2b4c / 라이브러리 e3ae150, sha256 d0bd9b062e7f8b6e645c1724b5556c8ffdefd9ab242378a7432965e94ed7a3aa, 서명 인증서 동일(eb9cad5e…1fec). CI에서 libvmrun/libromextract/libipswdl AArch64 생성과 APK 검사 통과. 기기 미검증.

## IPSW 병렬(Range) 다운로드 — 구현 및 호스트 검증 (기본값은 1 그대로)

- 구현: host/ipsw_dl.c 에 `parallel`(1..16, 도구는 1/2/4/8만) · `chunk_bytes`(기본 32 MiB) 추가. 워커 스레드가 각자 Range(bytes=a-b) 구간을 받아 단일 .part 에 pwrite (조각 파일 없음). 조각 단위 재시도(자기 마지막 바이트부터), 429/5xx/408 또는 0바이트 실패 시 연결 수 1씩 감소(1 미만 안 됨, 같은 실행에서 재증가 없음). ETag 를 모를 때는 1바이트 probe 로 먼저 강한 ETag 확보. 206/Content-Range(요청 끝과 일치)/ETag/If-Range 검사는 단일 경로와 동일.
- 호환: 메타데이터 형식(HENGE-DL 1)과 committed 의미(연속 prefix)는 그대로. 단일 경로 .part ↔ 병렬 경로 .part 상호 재개 테스트 있음. SHA-256 은 코디네이터가 연속 prefix 를 읽어 순서대로 증분 계산(중복 전체 재독 없음).
- 로그: `SPEED bytes/s conns=n allowed=m` (1초마다, 단일 경로 포함), 종료 시 `TIME wall/user/sys(ms) parallel=N` — 1/2/4/8 측정용.
- 검증 수준: 호스트 모의 Range 서버 테스트 107 항목 통과(기존 단일 경로 전부 + 병렬 신규). TLS(mbedtls 심) 다중 스레드는 호스트 http 로만 확인, 실제 Apple CDN/기기 미검증.
- 미결(기기 측정): 1/2/4/8 속도·CPU·발열·저장소 부하 → 측정 전에는 기본값 1 유지. Apple CDN 이 이미 단일 연결로 포화될 수 있음. UI 선택지/총 속도 표시는 아직 앱에 연결 안 함(PROGRESS 형식은 그대로, SPEED 줄은 앱 로그에서 숨김).
- 항목 20 완료율은 변경 없음(기기 확인 전).

## S8(Adreno 730, Vulkan 1.1.128) 초기화 충돌 및 원본 직접 부팅 — 기존 항목(GPU 호환성/Android 실행 안정성) 내 처리

상태: 호스트 검증까지만. 기기(S8) 검증 없음.

- 로그: `vk_init` 장치/큐, `cmd_pool_create` 성공 직후 `FATAL signal 11 fault_addr=0xe8`(exit 139). 정확한 충돌 함수는 호출 스택이 없어 **확정하지 못함**.
- 가설(미확정): 패스스루/커서 파이프라인이 `VkPipelineRenderingCreateInfo` + `renderPass=NULL`(동적 렌더링 전제)로 만들어지는데 S8 드라이버는 동적 렌더링 미지원.
- 조치(lagfx 5bc6083, 4a67260): (1) 동적 렌더링 미지원 시 command pool/파이프라인 생성 전에 `LAGFX_ERR_VULKAN_INIT`으로 깨끗이 거부 → `lagfx_device_new` NULL → Henge 내장 gfx 장치로 폴백. (2) bufferDeviceAddress는 API>=1.2에서만 보고(1.1에서 코어 `vkGetBufferDeviceAddress`는 사용 불가). (3) `g7-stage:` 단계 로그, 런너 `g7-crash:` 보고 추가.
- 미해결: 기존 Render Pass 렌더링 경로(S8 GPU 가속)는 미구현. 로그의 "지원 0/활성화 1" 불일치는 원인 미확정(활성화 값은 probe 결과로 제한되나 1.1 드라이버가 1.2/1.3 구조체를 무시할 수 있음).
- lagfx meson: 176 OK / 1 FAIL(`shader translate (unit)`, 수정 전에도 동일 — 이 환경의 llc가 SPIR-V 타깃을 못 찾음).
- 원본 직접 부팅(`hv_direct_open`/`--direct`/`startDirect`/`validateOriginal`): state=done + ECID 태그 + 단일 링크 일반 파일 + flock(동시 실행 거부) + 별도 사용자 동의. 호스트 C/Java 테스트 통과. 제한: 직접 부팅 후 원본은 변경되므로 "깨끗한 복원 직후 원본"과 구분하는 별도 상태 표시는 아직 없음(미구현); 비정상 종료 후 디스크 무결성 검사 없음.

### S8 후속 검토 반영 (기존 항목 내 세부 작업, 신규 항목 아님)

- 현재 APK의 S8 조치는 **GPU 가속 제외 + 내장 그래픽 폴백**이며 S8 Vulkan 호환 완료가 아님. 크래시 원인(동적 렌더링 미지원)은 가설이고 확정 아님. 완료 기준은 실기기 화면 출력.
- 이번 빌드에 `g7-probe:` 줄 추가: API 버전, Vulkan11/12/13 조회값, KHR 확장(dynamic_rendering/BDA/sync2) 존재를 한 줄로 출력 → "지원 0/활성화 1" 불일치가 조회 구조체 쪽인지 진단 쪽인지 S8 로그로 구분.
- 미구현(순서): (1) 확장 기반 판단(KHR dynamic_rendering/BDA/sync2: 확장+기능+함수 포인터 확인, 호출은 KHR 포인터), (2) 기존 Render Pass 경로(RenderPass/Framebuffer/파이프라인 분기/레이아웃/MSAA/커서/캐시/수명), (3) 원본 직접 부팅의 변경 상태 표시·비정상 종료 후 검사. 직접 부팅은 상태 관리 전까지 복제본 부팅을 우선 사용.
- `shader translate (unit)`은 SPIR-V 타깃 지원 llc 환경에서 재검증 필요(이 환경에서는 수정 전에도 실패).
- S8 로그 재분석: 1.1 장치에서 shaderFloat16/Int8, 8/16비트 저장소, variable pointers를 Vulkan11/12 구조체로 켜면서 대응 KHR 확장(shader_float16_int8, 8bit/16bit_storage, variable_pointers)은 활성화하지 않았음(로그의 enabled_exts 3개뿐) → 유효하지 않은 사용. API<1.2에서만 해당 확장을 활성화하도록 수정(>=1.2 경로 불변). "supported 0"은 확장 미활성 상태에서 진단 쪽 조회가 0을 반환한 것으로 보이나 `g7-probe:` 로그로 확인 필요. 이 로그(빌드 01:45)는 수정 전 APK의 것.

### S8 Vulkan 1.1 호환 — 단계별 계획(기존 GPU 호환성 항목 내 세부 작업) 및 소스 확인

소스 확인(lagfx 5d0bb8f 기준, 호스트 grep): `vkCmdBeginRendering` 직접 호출 15곳/14개 파일(display, draw_record, composite, render_target, render_encoder, arm64_exec_run, compute_inner_ops 등), `vkCmdBeginRenderPass` 0곳, `vkGetBufferDeviceAddress` 1곳(pipeline.c), `vkQueueSubmit2` 0곳. 즉 Render Pass 호환 경로는 신규 구현이며 렌더 시작/종료를 공통 함수로 모으는 작업이 선행. `fbf_split_plan()`(arm64_exec_run.c)은 raster-order 미지원 대응 분할 코드가 이미 있어 재사용 검토 대상이나, 기존 Render Pass에서의 순서 보존은 미검증.
검토 의견 중 수용: 1.1 장치에서 Vulkan11/12/13 통합 구조체 대신 개별 KHR/EXT 기능 구조체로 조회(통합+개별 구조체를 vkCreateDevice 체인에 중복 연결 금지), BDA는 core/KHR 함수 포인터 선택, 렌더 시작/종료 공통화, `have_local_read`를 세분화, 색 초기화는 vkCmdClearColorImage 검토. Turnip/libadrenotools는 별도 연구로 분리(미검증, 본 경로와 혼합하지 않음).
완료 기준(실기기): 1) 지원/활성화 값 일치 + 개별 확장 조회 출력 2) 폴백 없이 pipeline_init 전체 완료 3) Render Pass 경로로 테스트색/삼각형/텍스처/커서 출력 4) 게스트 GPU 명령 실행·write-back 5) Framebuffer Fetch/MSAA 6) S26 Ultra 동적 렌더링 회귀. 호스트 시험 통과나 내장 그래픽 폴백은 완료로 분류하지 않음. 현재 상태: 1단계 일부(KHR 확장 활성화)만 반영, 나머지 미구현.

### S8 Vulkan 1.1 호환 — 구현 진행(호스트/lavapipe 검증만, S8 실기기 미검증)

lagfx c7c2287 기준. 구현됨: (1) <1.2 장치(또는 시험용 `LAGFX_VK_FORCE_LEGACY_FEATURES=1`)에서 통합 Vulkan11/12/13 구조체 대신 개별 구조체(Float16Int8, 8/16bit storage, VariablePointers, BufferDeviceAddress)로 조회·활성화, BDA는 KHR 확장+KHR 함수 포인터(`get_buffer_address`). (2) `render_pass.c/h`: 단일 색상 attachment 렌더 시작/종료 공통 인터페이스(동적 렌더링 / VkRenderPass+Framebuffer 캐시), `LAGFX_VK_FORCE_LEGACY_RENDERPASS=1`로 S26/lavapipe에서 레거시 경로 강제. (3) 전환 완료: render_target 색 초기화, passthrough/cursor/composite 파이프라인, display 초기화·커서 오버레이, composite_over. (4) 시험: vulkan-legacy-feat-unit(강제 레거시 기능 경로가 vkCreateDevice 통과 후 깨끗이 거부, 기본/레거시 파이프라인 생성), vulkan-render(레거시 경로 색 초기화 읽기). 전체 177 통과 / 1 실패(shader translate, 환경).
미전환(동적 렌더링 전용 유지): draw_record, render_encoder, pipeline_build(기존 diag_render_pass 단서 있음), arm64_exec_run(Local Read/Fetch/MSAA). 따라서 `lagfx_vk_init`은 동적 렌더링 없는 장치를 계속 거부(내장 그래픽 폴백) — S8 GPU 가속은 아직 아님. 강제 레거시 시험은 전환된 호출부에만 영향을 줌(미전환 경로는 동적 렌더링이 있는 시험 장치에서만 실행됨).
- lagfx 804fd9e(호스트/lavapipe 검증만): Render Pass/Framebuffer 캐시를 동적 배열로(기본 256/1024, 시험용 `LAGFX_RENDER_CACHE_MAX_RP/_MAX_FB`), 가득 차면 삭제 없이 오류 반환; `render_forget_view`는 vkDeviceWaitIdle 실패 시 Framebuffer를 파괴하지 않고 유지(종료 시 정리). 시험 추가: 캐시 한도 초과 시 안전한 오류, 텍스처 합성(composite_over) 픽셀 결과(동적/레거시 양쪽). 미해결: 제출 전 Command Buffer가 참조하는 Framebuffer의 지연 해제(제출 단위/펜스 기반)와 레이아웃의 "기록 예정/확정" 구분, 커서 오버레이 픽셀 시험, 삼각형 draw 시험, 범용 렌더 구조체(다중 attachment/depth/MSAA/resolve/input), draw_record·pipeline_build·arm64_exec_run 전환, 최초 기능 조회의 버전별 분리.
- lagfx 362e95d(호스트/lavapipe 검증만; 실기기 미검증): (1) `render_forget_view`가 상태(`LAGFX_FORGET_OK/DEFERRED`)를 반환. WaitIdle 실패(DEVICE_LOST 제외)이면 Framebuffer를 유지하고 `render_target_destroy`가 View·Image·Memory를 함께 보류(`lagfx_vk_render_defer_target`)해 종료 시 Framebuffer 다음에 해제; DEVICE_LOST는 유휴로 간주해 정상 해제. (2) 범용 `lagfx_render_desc_t`(최대 color 8 + 선택적 depth/stencil, attachment별 samples/load/store/stencil load·store/clear)와 호환 Render Pass 조회 `lagfx_vk_render_pass_compat`; 단일 color API는 래퍼로 유지. resolve·input attachment는 미구현(samples>1은 받되 resolve 없음). (3) `pipeline_build`에 정식 `render_pass`/`subpass` 필드(진단용 `diag_render_pass` 유지)와 `lagfx_pipeline_render_desc()`(Legacy가 표현 못 하는 모양—UNDEFINED color 슬롯, no_color, dyn_state—은 거부). (4) `draw_record`는 공통 begin/end 사용, 제출 수락 전 실패 시 `rt->layout` 복구. (5) `draw_emit`은 Legacy 백엔드에서 호환 Render Pass로 파이프라인을 만들거나 draw를 건너뜀. (6) 시험 `vulkan-render-desc-unit`: 2 color+depth 한 패스(각 target의 고유 clear 값), 삼각형 픽셀(덮인 픽셀=셰이더 색, 안 덮인 모서리=LOAD 보존; `LAGFX_TEST_CLEAR`로 음성 대조 확인), WaitIdle 실패 주입(보류/DEVICE_LOST), 거부 모양. 동적·Legacy 두 백엔드 모두. 호스트 전체 180개 중 178 OK / 1 FAIL(기존 `shader translate`, llc에 SPIR-V 타깃 없음) / 1 SKIP(환경변수 게이트 `pipefail bundles`). (이전 기록의 '179개'는 SKIP 제외 오기: 앞으로 OK/FAIL/SKIP을 모두 적는다.) 미해결: depth 내용 검증(depth는 부착·clear만 확인), Validation Layer 미사용, `arm64_exec_run`(pipeline_for/prepare_pipeline/begin_pass/fbf_split_plan)·`render_encoder`·`compute_inner_ops` 미전환이라 `lagfx_vk_init`의 dynamic rendering 거부는 유지(S8 GPU 가속 차단 지속), MSAA resolve·input attachment·Framebuffer Fetch, 최초 기능 조회의 버전별 분리, 제출 단위 지연 해제(Fence 기반), 커서 오버레이 픽셀 시험, 신규 APK 없음(S8 실행 경로 불변).
- lagfx e98db03(호스트/lavapipe 검증만; 실기기 미검증): (1) `render_encoder`의 begin/end를 렌더링 백엔드 인지로 전환(`lagfx_translate_render_begin_fmt`: 형식·샘플 수를 받아 Legacy에서 `lagfx_render_desc_t` 구성). 거부(아무것도 기록 안 함): 빈 color 슬롯, resolve attachment, samples>1, color 9개 이상. (2) `arm64_exec_run`: `begin_pass`/`tile_resume`이 `begin_fmt` 사용, `pipeline_for`가 Legacy에서 호환 Render Pass로 파이프라인 생성(표현 못 하는 모양은 거부+`exec.pipe.legacy_shape_refused` 계수). Legacy에서는 local read(Framebuffer Fetch)를 꺼서 해당 draw는 기존처럼 거부·계수. (3) `lagfx_pipeline_render_desc`: Depth/Stencil(dyn_state+ds 형식, 하나의 형식)과 depth-only(color 0개, blend 상태도 0개) 반영(리뷰어 지적 수용). (4) 동적 렌더링 거부는 기본 유지, `LAGFX_VK_LEGACY_RENDERPASS_GPU=1`이면 동적 렌더링 없는 장치도 초기화(호스트 검증 경로). (5) `device_lost` 고정 플래그: DEVICE_LOST 이후 `render_begin`/`draw_record`는 새 작업을 거부(LAGFX_ERR_BACKEND), 객체 해제는 허용(리뷰어 지적 수용; 주입 시험이며 실제 장치 손실 재현 아님). (6) 시험: `arm64-exec-run-unit`을 Legacy 강제(Validation Layer 활성)와 'dynamic rendering 미활성 장치'(`LAGFX_VK_FORCE_LEGACY_FEATURES=1`+옵트인, Validation 활성)에서도 실행 — 색/블렌드/MRT(빈 슬롯 제외)/depth/stencil/depth-only/tile 통과, 빈 슬롯은 Legacy에서 거부됨을 시험이 백엔드별로 확인; Validation 메시지 0건(메신저 전달 자체의 양성 대조는 별도 확인 안 함). `one_shot`은 Fence 대기 실패 후 장치 유휴 확인 전에는 해제하지 않음. 호스트 전체 182개 중 180 OK / 1 FAIL(기존 `shader translate`) / 1 SKIP. 전체 시험을 Legacy 강제로 돌렸을 때의 실패는 모두 설명됨(백엔드가 dynamic이라고 단언하는 시험, 형식 없는 구 begin API를 쓰는 `translate render`, MSAA 시험). 미해결: MSAA resolve, input attachment/Framebuffer Fetch, Legacy의 빈 color 슬롯, `compute_inner_ops`는 TODO 주석뿐(동적 렌더링 코드 없음), 제출 단위 지연 해제, 최초 기능 조회 분리, 커서 픽셀 시험. Henge: 시작 대화상자의 'GPU 실제 실행'이 ON이면 `LAGFX_VK_LEGACY_RENDERPASS_GPU=1`도 설정(동적 렌더링 있는 S26에는 영향 없음, S8에서는 내장 그래픽 대신 Legacy 경로 시도). S8 실기기 결과 없음.
- lagfx c1844de(호스트/lavapipe 검증만; 실기기 미검증): (1) Legacy에서 빈 Color 슬롯을 VK_ATTACHMENT_UNUSED로 지원(슬롯 위치 유지, Framebuffer·clear는 실제 Attachment만). (2) 거부 원인별 카운터(`legacy[pipes_refused= draws_dropped= gap_passes= pipe_* begin_*]`)를 `g7-gpu-pipe` 줄에 출력 — 이전에는 `legacy_shape_refused`가 집계만 되고 로그에 출력되지 않았음(앞선 안내의 오류). (3) 모든 vkQueueSubmit/vkWaitForFences(약 17곳)를 공통 함수로 옮겨 DEVICE_LOST를 한 곳에서 감지·이후 제출 거부. (4) Validation 양성 대조(일부러 규칙 위반 → 메신저 전달 확인) 추가. 그 결과 이전 "메시지 0건" 보고는 단언 없이 한 것이었음이 확인됨: Legacy 두 구성은 설명되지 않은 메시지 0건(의도된 경고 1종은 허용 목록), **기본 동적 백엔드 `arm64-exec-run-unit`은 e98db03에서도 동일하게 27건**(Local Read/Fetch 장벽·입력 어태치먼트 layout·ARM raster-order 플래그, Destroy 시 shader module 잔존) — 기존 문제이며 미해결(이 구성에서는 게이트하지 않고 NOTE로만 출력). (5) `shader translate (unit)`: LLVM 20(apt llvm-20)으로 통과 — 실패 원인은 환경(LLVM 18에 SPIR-V 타깃 없음)으로 확인. 시험이 llc의 spirv64 타깃을 확인해 환경 부족(SKIP)과 변환 실패(FAIL)를 구분하고, CI는 llvm-20 설치 + `LAGFX_REQUIRE_LLC_SPIRV=1`로 SKIP을 FAIL로 취급. LLVM 18만 있는 환경의 SKIP 분기는 직접 실행해 보지 못함. 외부 llc 변환기와 air2spv의 성공률·시간·크기·픽셀 비교는 아직 수행하지 않음. lagfx meson: 182 OK / 0 FAIL / 1 SKIP(기존 환경변수 게이트).
- lagfx ba38dbe(시험만 변경, 라이브러리 소스 무변경 → APK 재빌드 불필요; 호스트/lavapipe 검증): 동적 백엔드 Validation 27건 분류. (1) 6건 `vkDestroyDevice-05137`: `arm64-exec-run-unit`이 만든 shader module·descriptor set layout·pipeline layout을 시험이 해제하지 않은 것(create/destroy 추적으로 확인) → 시험 수정, 0건. (2) 3건 `ShaderFragmentOutputMismatch`: depth-only Pass에서 프래그먼트가 Color 출력을 선언 → 경고, 설명됨. (3) 18건(Local Read 장벽 08718/08719, Input Attachment layout 04151, renderPass NULL+InputAttachment 06061, ARM raster-order 플래그 06482): 설치된 Layer가 1.3.275로 `dynamic_rendering_local_read`(1.3.287~)보다 오래됨. 코드가 쓰는 layout 1000232000을 Layer가 "Unhandled VkImageLayout"로 보고하는 것은 이 추정과 일치하나 **무해함이 증명된 것은 아님** — 더 새 Layer로 재실행해야 확정. Layer가 1.3.287 미만일 때만 허용 목록, 새 Layer에서는 같은 메시지가 시험 실패. 동적 3개 등록에 `LAGFX_REQUIRE_VALIDATION` 적용. 새 Layer(≥1.3.287)로 18건 재확인과, 확인 후 S26 화면 문제와의 관련성 검증은 미수행.

- lagfx 5a46a2c(호스트/lavapipe 검증만; 실기기 미검증, 기존 항목 'Legacy 렌더패스' 하위): **라이브러리 기능 추가** — Legacy에서 MSAA(samples>1) + Color Resolve 지원(render_pass.c rp_locked/begin_desc, render_encoder.c begin_legacy; Depth/Stencil Resolve·단일샘플 resolve는 사유 카운트와 함께 거부). **테스트 개선** — arm64-msaa-guest-unit이 Legacy에서 Framebuffer Fetch+MS 2단계를 사유 출력과 함께 SKIP(Legacy에는 Local Read 없음), 강제 Legacy + LAGFX_REQUIRE_VALIDATION 등록. 결과: BGRA8/RGBA16F 4x resolve == CPU 기준, 전체 스위트 183 OK/0 FAIL/1 SKIP(pipefail, 환경변수 필요). 2x는 lavapipe가 제공하지 않아 미검증. Validation 18건(local-read)은 새 레이어 재시험 전까지 미해결.

- 검토 의견(Turnip, S8 Adreno 730): 별도 연구 항목으로 기록만 함(본 경로와 혼합하지 않음, 실행·다운로드 없음). docs/research/oss-turnip-validation.md §4. 확인된 것: libadrenotools는 루트 없이 앱 단위 드라이버 로딩(Android 9+, arm64), Banners-Turnip A6xx/A7xx 빌드가 8 Gen 1 범위를 대상으로 명시, 확인된 최신 빌드는 26.3.0-20260911(Vulkan 1.4.362). 검토 의견의 "27.0.0-devel / 1.4.368 / 11-26"은 검색에서 확인되지 않아 미검증. Adreno 730에서 Dynamic Rendering / Local Read / Rasterization Order 노출 여부와 KGSL 동작은 S8 실기기 조회 전까지 미검증. 제3자 ZIP은 제품 경로에 쓰지 않는 기존 원칙 유지; 실기기에서 제3자 드라이버 바이너리를 실행하는 시험은 사용자 결정 필요. S8 Legacy 개발(Framebuffer Fetch 등)은 계속.
- lagfx 408699f(호스트/lavapipe 검증만): Legacy resolve 모드 검사(lagfx_legacy_resolve_mode_ok; 요청 mode가 암묵 resolve(float/정규화=average, 정수=sample 0)와 다르면 거부), MSAA resolve 조합 시험(일부 resolve / 빈 슬롯+resolve / resolve+depth, 두 백엔드 픽셀 검증, 기대값 오류 시 실패함을 확인), MSAA 시험에 공통 validation 양성 대조 적용 및 dynamic 등록도 LAGFX_REQUIRE_VALIDATION. Resolve 대상 View 해제 후 캐시 재사용 시험과 Fence 기반 수명은 미완료. 시험 내부 SKIP(Legacy의 Framebuffer Fetch+MS 12, 12c)은 meson 집계와 별도 기록.

- lagfx 0f449c8(호스트/lavapipe 검증만): lagfx_vk_render_begin_desc(Legacy 분기)도 암묵 resolve와 다른 resolve_mode를 거부(직접 호출 경로, 0=average). 직접 호출 거부 시험은 Legacy 전용(Dynamic에서 BGRA8+SAMPLE_ZERO는 그 자체로 VUID-VkRenderingAttachmentInfo-imageView-06129 위반). 시험 종료(lagfx_vk_shutdown) 구간의 validation 메시지 수도 확인. Turnip 배포 정보 재확인: Banners-Turnip v27.0.0-20261127-r5 = Mesa main 1988f68, Vulkan 1.4.368, Standard 범위 Adreno 6xx/7xx — 검토 의견 맞음(이전 "미검증" 정정). S8 실행은 여전히 미검증. 드라이버 선택과 렌더 백엔드 선택은 독립 유지(기능 조회 결과로 자동 선택), 제3자 ZIP은 제품 경로 제외·독립 시험 한정, ICD 직접 dlopen vs libadrenotools(자식 프로세스 내부 초기화)는 비교 후 결정.

- lagfx 4f1cbaf(호스트/lavapipe 검증만; 실기기 미검증, 기존 'Legacy Framebuffer Fetch' 항목): **라이브러리 기능 추가(렌더패스 계층만)** — lagfx_render_desc_t.fetch_mask: Legacy에서 Color 슬롯 i를 Input Attachment i로 노출(서브패스 inputAttachments, GENERAL, 자기 의존성 BY_REGION). 변경: rpkey_t/desc_valid/make_key/rp_locked(render_pass.c), lagfx_render_desc_t(render_pass.h). **시험** — test_legacy_fetch: Fetch 패스에 맞춰 만든 파이프라인 + INPUT_ATTACHMENT descriptor로, 두 번째 Draw가 첫 Draw의 기록을 읽는 것을 픽셀로 확인; 음성 대조(기대값 오류 → 실패, fetch_mask 없음 → VUID-vkCmdDraw-renderPass-02684 / VUID-vkCmdPipelineBarrier-None-07889). **미구현(아직 호출처 없음)**: ARM64 exec 경로 연결(파이프라인의 compat pass에 mask, INPUT_ATTACHMENT descriptor 기록, RENDERING_LOCAL_READ 대신 GENERAL 전환, Legacy 펜스 barrier), MSAA Fetch, Rasterization Order 대체. 따라서 S8 APK에는 아직 반영되지 않은 기능이며 화면 출력 개선을 주장할 수 없음.

- lagfx d1faf85(호스트/lavapipe 검증만; 실기기 미검증, 기존 'Legacy Framebuffer Fetch' 항목): **라이브러리 기능 추가** — ARM64 실행 경로에서 Legacy 백엔드의 Framebuffer Fetch 1x 연결. 변경 함수: lagfx_vk_fetch_capable/_fetch_layout/_raster_order/_fetch_ms_capable, lagfx_legacy_fetch_mask(render_pass.c); begin_legacy(render_encoder.c, 호출자의 GENERAL 레이아웃으로 fetch_mask 결정); pipeline_for(Legacy 분기: 호환 패스에 같은 mask), prepare_pipeline, begin_pass, fbf_split_plan, descriptor 기록 레이아웃(arm64_exec_run.c); target begin/end 레이아웃(arm64_resources.c); 바인딩 매핑 게이트(arm64_pipeline.c). Legacy는 Rasterization Order를 가정하지 않아 겹치는 프리미티브는 기존 fbf_split_plan으로 분할. MSAA Fetch는 Dynamic 전용(Legacy는 거부·집계). fetch_mask 검사는 공통 desc_valid에서 분리해 Dynamic 경로가 제약받지 않게 함(검토 의견 ③). LAGFX_VK_LEGACY_FETCH=0으로 끌 수 있음. **시험** — 기존 exec-run Fetch 시험(두 Draw, 한 Draw 내 겹치는 프리미티브, 2 Attachment)이 강제 Legacy / Dynamic Rendering 없는 장치에서 통과(validation 필수, 미설명 메시지 0), Legacy에서 겹침 Draw가 실제로 분할됐는지 단언. **한계** — lavapipe는 순서대로 실행하므로 실GPU의 프래그먼트 순서를 증명하지 못함(분할은 구조상의 보장). Legacy에서는 모든 ARM64 패스의 Color 슬롯이 GENERAL이 되므로 Adreno 성능·압축(UBWC) 영향은 미측정. 미구현: MSAA Fetch(Legacy), Depth/Stencil resolve, 실기기 확인.

- 검토 의견(Turnip을 S26 오류 분석·성능 비교의 비교 드라이버로 확장): docs/research/oss-turnip-validation.md §5에 기록(계획만, 빌드·실행 없음). 확인된 것: Banners-Turnip에 A8xx 실험 빌드(Adreno 810/825/829/830/840) 존재, S26 로그는 Adreno 840 / api 1.4.295. 미확인: S26에서의 실제 동작(Android 17 GPU 정책, gen8 KGSL), tu_* 대응표(Mesa 소스를 읽지 않음). 재사용 가능한 기존 자산: 파이프라인 실패 번들(pipeline_bundle.h, pipeline-repro-unit, replay-pipefail-validate.sh), 렌더 리플레이 캡처(LAGFX_ARM64_DUMP_DATA, arm64-replay-unit), g7-probe/g7-gpu-feat. 원칙: 드라이버 선택과 렌더 백엔드 선택은 독립, 동일 입력·기대 픽셀로 5개 환경(lavapipe / S26 Qualcomm / S26 Turnip / S8 Qualcomm / S8 Turnip) 비교, 차이는 원인 범위를 좁힐 뿐 증명이 아님, Qualcomm 기본 유지·제3자 ZIP 제품 경로 제외. 선행 조건: 제3자 드라이버 실행 또는 고정 커밋 자체 빌드에 대한 사용자 결정.

- lagfx 3fdf7b0(호스트/lavapipe 검증만; 실기기 미검증, 기존 'Legacy Framebuffer Fetch' 항목): **라이브러리 변경(리뷰 반영)** — (1) `legacy_fetch` 활성 여부를 `lagfx_vk_init`에서 1회 결정(호출마다 getenv 제거). (2) `lagfx_a64_res_target_layout/fetch` 신설: Legacy에서 GENERAL은 1x이면서 실제 INPUT_ATTACHMENT usage를 가진 타깃에만, 나머지는 COLOR_ATTACHMENT_OPTIMAL; 파이프라인 캐시 항목에 fetch mask(`run_fetch_mask`) 추가, 렌더패스 compat도 같은 마스크 사용. (3) `lagfx_a64_res_target_begin` 배리어와 `rp_locked` 외부 의존성에 FRAGMENT_SHADER 스테이지 + INPUT_ATTACHMENT_READ 접근 추가(동적 경로도 usage 있으면 동일). (4) MSAA resolve 타깃 레이아웃을 target_begin이 둔 레이아웃과 일치시킴(불일치로 검증 오류 발견·수정). (5) 테스트: fbf split 경계 — 인스턴스 x2(sub-draw 2), indexed triangle strip 4 prim(sub-draw 4), 상한 초과 16385 인스턴스(capped=1, 비분할)를 legacy/dynamic 양쪽에서 실행, legacy는 카운터까지 고정. 전체 meson 183 통과/0 실패/1 skip. **미검증**: INPUT_ATTACHMENT usage가 없는 슬롯의 ARM64 단위 테스트(usage 제거 훅 없음, 렌더패스 계층 테스트만 있음), 분할 비용 측정, GENERAL 레이아웃 성능, 실기기(S8/S26) 동작.

- lagfx 상기 커밋(호스트/lavapipe 검증만; 실기기 미검증, 기존 'Legacy Framebuffer Fetch'·'Rasterization Order 대체' 항목, 리뷰 6c230fc5 반영): **라이브러리 변경** — (1) `fbf_split_plan`이 분할 상한(16384) 초과 시 draw를 그대로 실행하지 않고 **거부**(draws_skipped + fbf_split_capped, 대상 이미지 미변경). (2) Vulkan<1.3에서 triangle strip 분할 거부 제거: 해당 경로는 cull이 정적 NONE이고 stencil/FrontFacing을 쓰지 않아 front-face 반전이 커버리지에 영향이 없음(그 근거를 코드 주석에 기록; fbf_split_unsupported는 더 이상 증가 안 함). EXT_extended_dynamic_state·pipeline variant는 불필요하다고 판단했으나 실기기 미검증. (3) 신규 발견·수정: fetch 셰이더를 fetch 슬롯이 아닌(INPUT_ATTACHMENT usage 없음) 렌더패스로 빌드하면 VUID-VkGraphicsPipelineCreateInfo-renderPass-06038 — legacy `pipeline_for`에서 사전 거부(desc_unbound). (4) 테스트: usage 제거 훅 `lagfx_a64_test_drop_usage`, fetch mask 1→0→1 캐시 전환(재사용·미변경·검증 0건), RGBA16F 비포화 정확 카운트(100 인스턴스=25.0), apiVersion을 1.1.128로 낮춘 legacy strip 분할(4 sub-draw), render-compat 단위를 legacy 백엔드에도 등록. 한계: Vulkan 1.1 재현은 apiVersion 값만 낮춘 것(실제 1.1 드라이버·확장 부재와 동일하지 않음); 순서 보장 자체는 lavapipe가 순서대로 실행하므로 입증 불가; S26 공통 배리어 회귀 비교(캡처 전/후 픽셀)는 미수행.

- lagfx b7fcfc9(호스트/lavapipe 검증만; 실기기 미검증, 리뷰 f141da94 반영, 기존 'Rasterization Order 대체' 항목): **라이브러리 변경** — `fbf_split_plan`의 Vulkan<1.3 strip 분할을 암묵 가정이 아닌 명시 조건으로 제한(depth/stencil 어태치먼트가 없고 `A64_PRE13_APPLIES_RASTER_STATE==0`일 때만 허용, 아니면 거부+fbf_split_unsupported). 테스트: 순서 의존 시험(C=0.5C+(k+1)/16, 4 프리미티브 1 draw, RGBA16F 기대값 0x3620 — 순서가 바뀌면 다른 값; vs_order/fs_acc_order 셰이더 추가), render-compat 단위에 검증 양성 대조 추가 + legacy 등록에 LAGFX_REQUIRE_VALIDATION=1, 캐시 시험 로그에서 Dynamic에 대해 '0 validation messages' 주장 제거(legacy만 단언). 참고: gl_PrimitiveID는 분할 시 sub-draw마다 0이 되므로 순서 시험에 쓰지 않았고(번역기는 PrimitiveID를 내지 않음), 이를 확인하는 과정에서 정정함. 미검증: 일반(비-fetch) 셰이더의 마스크 0/1 파이프라인 각각 생성·재사용 시험, 실기기.

- lagfx f449332(호스트/lavapipe 검증만; 실기기 미검증, 기존 'Legacy MSAA Framebuffer Fetch' 항목 — 미구현에서 호스트 구현으로): **라이브러리 기능 추가** — Legacy 백엔드에서 멀티샘플 input attachment(subpassInputMS)의 샘플별 framebuffer fetch. 변경 함수: `lagfx_vk_fetch_ms_capable`(legacy: legacy_fetch && sampleRateShading), `fetch_valid`(MS fetch 슬롯 허용), `lagfx_legacy_fetch_mask`, `lagfx_a64_res_target_fetch`. 기존 Dynamic 경로의 SPIR-V msfetch 재작성·샘플 셰이딩 변형 코드를 그대로 재사용. 시험: arm64-msaa-guest-unit 12/12c가 legacy에서도 실행(샘플별 읽기, 샘플별 서로 다른 시작값 → 자기 샘플을 읽음, sample-rate shading 없으면 거부+집계, 검증 메시지 0건; 종료 시 harness 모듈 5건 미해제 메시지는 Dynamic에서도 동일). 또한 fbf_split_plan 주석에 gl_PrimitiveID가 sub-draw마다 0으로 재시작되는 제약 기록. 미검증: 실기기(S8 sampleRateShading 지원·성능), 2x MSAA. 미구현: Depth/Stencil resolve(양 백엔드, 기존 거부·집계 유지), Fence 기반 수명, feature probe 분리, cursor 픽셀 시험.

- lagfx 90dec40(호스트/lavapipe 검증만; 실기기 미검증, 리뷰 0ae70bcf 반영, 기존 'Legacy MSAA Framebuffer Fetch' 항목): (1) `lagfx_vk_render_begin_desc`(legacy)가 멀티샘플 fetch 슬롯을 `lagfx_vk_fetch_ms_capable` 없이 받아들이지 않도록 모든 호출자에 대해 검사(시험: vulkan-render-desc-unit, sampleRateShading 없음 → 거부). 공통 `fetch_valid`는 일반 Vulkan 규칙(포맷·레이아웃)만 보고 능력 검사는 호출 진입점에서 함. (2) 종료 시 VUID-vkDestroyDevice-device-05137 메시지의 소유자 확인: 모두 render-compat **시험 harness** 소유(msaa unit 5건 = 셰이더 모듈 3·파이프라인 레이아웃·디스크립터 셋 레이아웃, compat unit 23건 = FS_DISC 런별 셰이더 모듈) → `rc_teardown` 추가, 4개 실행 조합 모두 0건. 제품 코드 소유 객체는 없음. (3) S8 로그 확인: d32a7509-g7_lagfx_*.txt에 api=1.1.128, `VK_KHR_depth_stencil_resolve/1`, `VK_KHR_create_renderpass2/1` 광고가 실제로 있음(광고만 확인, 활성화·지원 모드 속성은 미확인). Depth/Stencil Resolve는 미구현 유지: 필요한 작업 = 장치 생성 시 확장 활성화(<1.2) + vkCreateRenderPass2(KHR) 로더, lagfx_msaa_dsres_probe를 KHR 경로로 확장, render_pass의 VkSubpassDescriptionDepthStencilResolve·framebuffer 뷰 순서, begin_dynamic의 depth/stencil resolve 필드, ARM64 msaa 게이트(depth_stencil_resolve_unsupported) 해제와 resolve 텍스처 연결, 호스트 depth 판독 시험.

- lagfx 3ca3608(호스트/lavapipe 검증만; 실기기 미검증, 기존 'Depth/Stencil Resolve' 항목 — 미구현에서 호스트 구현으로): **라이브러리 기능 추가** — (1) 장치 초기화: <1.2에서 VK_KHR_depth_stencil_resolve+VK_KHR_create_renderpass2 광고 시 활성화, vkCreateRenderPass2(KHR) 로드, supportedDepth/StencilResolveModes·independentResolve(None) 조회(공용 lagfx_msaa_dsres_probe가 1.1+KHR도 처리), 로그 'vk_init: depth/stencil resolve ...', 끄기 LAGFX_VK_NO_DS_RESOLVE. (2) render_pass: lagfx_vk_ds_resolve_ok, DS resolve가 필요한 패스만 vkCreateRenderPass2(기존 legacy 패스는 v1 유지), 지원 안 하는 모드는 두 백엔드 모두 begin_desc에서 거부, dynamic은 depth/stencil resolveImageView 설정. (3) render_encoder legacy begin의 DS resolve 거부 제거. (4) ARM64: 디스크립터 depth/stencil resolve filter 파싱, lagfx_a64_msaa_ds_plan/ds_resolve가 lagfx_msaa_dsres_choose/attachments 재사용, exact 모드는 못 기록하는 resolve를 구체 사유로 패스 전체 거부, compat는 store만+계수, 통계 ds_resolves. 시험: D32/D32S8 resolve 판독(dynamic·legacy·시뮬레이션 1.1 KHR 경로, validation 필수), ARM64 depth 판독(0.375 전 텍셀), 거부 사례. **한계**: lavapipe는 SAMPLE_ZERO만 제공 → MIN/MAX 실제 결과 미검증(장치가 제공하면 시험이 자동 실행); ARM64 패스 수준 depth는 core 1.3 미만(S8)에서 attach 자체가 안 됨(ds_no_device_support) → S8에서 DS resolve가 실제 호출되려면 pre-1.3 depth 경로(정적 depth state)가 먼저 필요(신규 항목).

- lagfx 상기 후속 커밋(호스트 검증만; 실기기 미검증, 신규 항목 'S8 전 파이프라인 거부(Int64)'): **S8 실기기 로그(g7_lagfx_1795844695556, build lagfx=f449332)에서 확인된 사실** — Adreno 730 api=1.1.128, shaderInt64 미지원, 'arm64 pipeline N: shader needs device capabilities that are not enabled (mask 0x1)' 19건, stub_missing_cap_int64=19, built=0/resolved=0 → **S8에서 draw가 한 번도 실행되지 않았음**. 원인(소스 확인): air2spv 프롤로그가 모든 셰이더에 OpCapability Int64를 무조건 선언. 조치: Int64를 첫 64비트 정수 타입 생성 시점에만 선언(Int8/16과 동일). 미검증: 실제 S8 셰이더 중 i64 타입을 만들지 않는 비율(AIR 입력이 이 호스트에 없음). i64 GEP 인덱스를 쓰는 셰이더는 여전히 거부되므로, 다음 단계는 i64→i32 낮춤(또는 거부 사유 로그에 i64 생성 지점 기록). 다음 APK 로그에서 stub_missing_cap_int64 감소 여부로 확인.
- lagfx d612731(호스트 검증만; 실기기 미검증, 항목 'S8 전 파이프라인 거부(Int64)' 후속): **i64 분석 결과** — 실제 AIR 픽스처의 i64는 zext(i32→i64), GEP 인덱스, 상수 등 인덱스/주소 산술이며 지연 선언만으로는 부족(atomic_rmw.air.bc도 INT64 필요). 조치: Int64 미지원 장치(caps_enabled에 INT64 없음)에서만 번역기가 i64를 32비트로 축소(상수는 하위 32비트, zext/trunc/sext는 OpCopyObject). 진짜 64비트 데이터(64비트 load/store/atomic, 64비트 bit-count/mulhi)는 축소하지 않고 모듈 거부. 용량 게이트는 그대로, S26(Int64 지원)은 축소 꺼짐. `LAGFX_NO_INT64_NARROW=1`로 끌 수 있음. 용량 거부 시 VS/FS SPIR-V·AIR를 LAGFX_ARM64_DUMP_DIR에 저장하고 i64 사용 보고 로그 추가. 진단: sampleRateShading 로그/활성화, pre-1.2 feature 조회로 supported=0 불일치 수정. 미검증: 축소된 SPIR-V의 spirv-val/드라이버 수용, 실제 S8 셰이더 중 축소로 통과하는 비율, 거부 셰이더 S26 대조. 다음 APK 로그: stub_missing_cap_int64 감소, 'rejected pair' i64 보고 확인.
- lagfx 4a772f6(호스트 검증만; 항목 'S8 전 파이프라인 거부(Int64)' 후속): 리뷰어 지적 검증 — (1) 4935e88에서 load/store의 재귀 i64 검사가 실제로 적용되지 않았음(치환 누락)을 확인하고 수정, 검사 불가 깊이는 unsafe 처리. (2) i64 상수는 32비트 범위 밖이면 거부, div/rem/우측 시프트/비상수·≥32 좌측 시프트 거부. add/sub/mul/비교는 '값이 2^32(부호 비교는 2^31) 미만' 가정으로 허용 — 증명 안 됨(미해결). (3) 픽스처 전수 시험을 저장소 시험으로 추가(air-int64-narrow-unit): 번역 성공 195개 중 Int64 필요 186, 축소 통과 189(축소 후 Int64 필요 0), 거부 6, spirv-val 축소 전용 실패 0(축소 통과 177, 기준 자체 무효 3). 이전 보고 '167 중 160 통과/4 거부/3 기준 무효'는 서로 다른 집계(non-lenient)였고 합이 167. (4) S26 f449332 기준선(리뷰어 집계): built=35 build_failed=2 draws=523 skipped=24 swaps=39; PSO 38/40 -13(동일 VS/FS)은 Int64와 무관한 별도 과제, 21초 이후 명령 정체·clone-003 BaseSystem 부팅·RGBA16F 이상값도 별도 추적. 미검증: 축소/비축소 lavapipe 실행 결과 비교, 번역 옵션의 컨텍스트화(현재 전역+스레드로컬), 실기기. 워크플로 핀 갱신.
- lagfx 5f773a5(호스트 검증만; 실기기 미검증; 워크플로 핀은 아직 4a772f6 유지 — 진행 중 CI APK(run 46115366484, Int64 단독 비교용)를 흐트러뜨리지 않기 위해 다음 APK에서 올림): (1) **Vulkan 1.1 정적 Depth/Stencil·Raster State 경로** — 1.3 미만 장치에서 VK_EXT_extended_dynamic_state가 있으면 활성화(feature 조회 후), cull/front face/depth test·write·compare/stencil test·op 진입점을 vk->eds로 한 번 해석(1.3은 core 이름, 그 외 EXT 이름). ARM64 실행기의 'core 1.3' 게이트를 '동적 encoder state 가능'으로 교체 → S8에서 depth/stencil attachment·cull·winding 적용 및 pass 단위 DS resolve 도달 가능. LAGFX_VK_NO_EDS1=1로 끔. 호스트 검증: lavapipe를 1.1로 시뮬레이션(LAGFX_VK_TEST_API_MINOR=1)+legacy VkRenderPass+validation으로 arm64-msaa-guest-unit 전체(깊이 resolve pass 포함) 통과, MALLOC_PERTURB 3종 통과. 이 과정에서 내가 넣은 해제 후 사용(dext)을 시험이 잡아 수정. 미검증: Adreno 730의 EXT 지원/동작, 실제 S8 draw. (2) 시험 보강: Int64 sweep이 거부 사유 필수·vulkan1.1spv1.4 spirv-val·strict+lenient atomics·CI validator 필수. 미해결: 잘못된 타입 인덱스 정책 외 Int64 산술 의미 보존, lavapipe 실행 결과 비교.
- **S8 실기기 결과(4a772f6 APK, g7_cboot_1795846826338, Adreno 730 api 1.1.128; lagfx 로그는 미수신)**: caps enabled에 int64 없음(missing=[int64,...demote,atomic64_*]) 상태에서 **용량 거부 0건, 파이프라인 resolved=3 failed=0 built=3 build_failed=0, xlate air2spv=6, draws=3507 중 ok=2758(이전 f449332: 0/2076), submit_failed=0, GPU swap 1752(unresolved=0, 1920x1080 RGBA16F)**. 즉 Int64 축소로 'S8 전 파이프라인 거부'는 해소(실기기 확인). 남은 문제: draws_skipped=749 = no_target(pso14/pso21 두 PSO가 반복), legacy[begin_begin=749] — Legacy VkRenderPass begin(LAGFX_LR_BEGIN: render pass/framebuffer 생성 실패 또는 device lost) 실패. 원인 에러 문구는 g7_lagfx 로그에만 있음(translate_render_begin / render_begin / framebuffer 관련 LAGFX_ERR) → 해당 로그 필요. 화면 정확성(실제 출력)은 미확인. 이 APK는 EDS1(5f773a5) 이전 빌드.
- lagfx 103f38d(호스트 검증만): **S8 draw 누락 749건의 원인 확정(g7_lagfx_1795846826338)** — 로그 'render_begin: framebuffer cache full (1024): a view is not being forgotten' 749회. 원인: arm64_resources.c obj_free가 attachment 뷰를 vkDestroyImageView만 하고 render-pass 캐시의 VkFramebuffer를 forget하지 않아 캐시가 가득 참(1024) + 재사용된 뷰 핸들이 낡은 framebuffer와 일치할 위험. 조치: destroy_view()가 lagfx_vk_render_forget_view 후 파괴(idle 증명 불가면 뷰를 유지). 회귀시험: legacy 강제 + LAGFX_RENDER_CACHE_MAX_FB=6으로 수정 전 abort, 수정 후 통과(188 통과). Dynamic 백엔드는 캐시가 비어 영향 없음. 미검증: S8 실기기에서 누락 0 및 화면 출력, forget의 vkDeviceWaitIdle 비용. 워크플로 핀을 이 커밋으로 갱신(EDS1 5f773a5 포함).
- lagfx 7838ce8(호스트 검증만): 리뷰어 후속 요청 반영 — framebuffer 캐시 카운터(created/destroyed/hits/live/peak/full, rp)를 g7-gpu-run 로그의 fb_cache[...]에 추가(다음 S8 로그에서 live가 attachment 뷰 수 근처로 유지되는지, full=0인지 확인), 4200회 target 생성·렌더·파괴 churn 시험(legacy: live 0→0, peak 2, created=destroyed=4200, full 0). 캐시 한도는 늘리지 않음(근본 수정만). 리뷰어 항목 중 미처리: begin 실패 pass 이후 Write-back/Swap 의미 검토(현재 pass는 draws_skipped로 집계되나 swap은 진행), 검은 화면 단계별 픽셀 비교, S26 dynamic 회귀(호스트에서는 dynamic 캐시가 비어 영향 없음; 실기기 미검증). 워크플로 핀 갱신.

- lagfx 6b2b643 (호스트 lavapipe 검증만): 프레임버퍼 캐시 forget이 DEFERRED일 때 obj_free가 Image/Memory를 해제하던 문제 수정 — 객체 전체를 누수 처리. forget_waits/forget_wait_ms/forget_deferred 카운터 추가, 실제 obj_free 경로에서 WaitIdle 실패 주입 테스트 추가. meson test 188 pass / 0 fail / 1 skip. 기기(S8/S26) 검증, CI/APK 상태, 검은 화면·커서 단계별 비교, Write-back/Swap 의미 검토는 미검증·미착수.

- lagfx 12db077 (호스트 lavapipe 검증만): 리뷰어 지적 반영 — forget DEFERRED 시 객체를 free(o)로 버리지 않고 limbo 목록에 통째로 보관, 이후 dead_flush와 종료 시 재시도, 끝까지 idle 증명 불가일 때만 누수 집계(limbo_leaked). forget_wait_max_ms 추가. 주입 시험이 보관·회수(프레임버퍼 파기 증가)·검증 메시지 없음을 확인. meson test 188 pass/0 fail/1 skip. 미검증: 기기 동작, 장시간 반복 시 자원 증가, CI/APK 생성 여부, 화면 단계별 분석, Int64 연산 의미, Depth/Stencil Resolve.

- lagfx f7352e7 (호스트 검증만, 진단·시험 보강): g7-gpu-run 로그에 limbo[parked reclaimed leaked live] 출력 추가, 주입 시험이 실행 중 flush에 의한 limbo_reclaimed 증가·limbo_live 0 및 프레임버퍼 파기를 직접 확인(종료 시 회수와 분리). realloc 실패 누수 로그 문구 정정. 12db077 APK(CI 46117492870)는 기능상 동일하며 limbo 로그 출력만 없음. meson test 188/0/1.

- 화면 출력 분석 1단계 (코드·기존 S8 로그 4a772f6 기준, 기기 재검증 아님): 로그에서 passes=3507, no_target=1498(렌더패스 begin 실패), mapped_written_back=3507. Write-back 대상은 exec 리소스 플래그(flags 2/4)로 정해지며 패스 성공 여부와 무관하므로, begin 실패 패스의 대상도 clear/draw 없이 이전 내용 그대로 게스트에 기록됨 → 검은/낡은 화면의 유력 후보(프레임버퍼 캐시 고갈 수정으로 사라질 가능성, 미검증). lagfx 4c48db4에 wb_after_refused_pass 카운터(g7-wb-sync) 추가해 구분 가능하게 함. 커서 좌상단 문제와 RGBA16F 변환·Swap 단계 픽셀 비교는 미착수. 12db077 APK 외에 f7352e7(limbo 로그)·4c48db4 핀 갱신.

- 화면 출력 분석 2단계 (코드·기존 S8 로그 4a772f6, 기기 재검증 아님; 리뷰어 f7352e7/4c48db4 검토 반영):
  - 정정: wb_after_refused_pass는 "실패 패스와 같은 exec에서 같은 서피스의 복사가 기록된 횟수"일 뿐 손상 화면 전송 횟수가 아님(같은 exec의 다른 패스 성공, 제출 실패는 구분 못 함). 검은 화면 원인으로 단정하지 않음 — 캐시 고갈 이전에도 draw 2,250회 이상 실행됐으므로 no_target만으로 전체를 설명할 수 없음.
  - 기존 호스트 시험 범위 확인(tests/arm64-mapped-unit.c): clear+draw → RGhA(RGBA16F) 서피스 → half-float 그대로 게스트 Write-back 정확 일치, 6색×4채널 binary16 수치, 65536 패턴 왕복, swap 모드 Write-back, 유실·재매핑 처리. 즉 "GPU 이미지 → Write-back" 구간은 호스트에서 이미 검증됨. 아직 없는 것: 셰이더로 계산한 삼각형/프래그먼트 값의 정확 비교(축소 ON/OFF), blend/resolve 전후, 커서 합성.
  - 커서: S8 로그 c1d5c57a에 g7-pvg-cursor/[cursor] 줄이 0건 → 해당 실행에서 게스트가 커서 glyph/move를 보낸 기록이 없음. 호스트 커서 위치 초기값이 (0,0)이므로(display.c) "좌측 상단 커서"는 게스트 커서 명령 미수신 가설과 부합(가설, 미검증).
  - 미착수: Depth/Stencil Resolve S8 적용 검증, Shader Demote EXT, Subgroup Size Control, Int64 ON/OFF 실행 결과 비교, 정적 Depth/Stencil 보완.

- [기능/버그 수정] lagfx a369aaf (호스트 lavapipe 검증): Int64 축소가 64비트 데이터로 거부한 fragment/vertex 함수가 translate_module에서 flat-colour 기준 stub(빨강 (1,0,0,1))으로 조용히 대체되어 "축소 성공"처럼 보이던 문제 수정 — 이제 LAGFX_ERR_PROTOCOL로 실패. 영향: 4a772f6~12db077 APK의 S8 로그 "Int64 reject 19→0, built=3"은 stub이 섞였을 가능성이 있어 재해석 필요(미확인). 이번 APK부터 거부는 xlatereject 덤프·로그로 드러남.
- [시험] 정수 intrinsic 실행 시험(38 픽스처)을 LAGFX_RUN_NARROW=1로 재실행하는 시험 추가: 축소 후 실행 14건 모두 CPU 기준값과 일치, 64비트 데이터 24건은 거부. 신규 i64 주소식 연산(mul/add/sub, signed·unsigned 비교, shl/and/or 상수) 픽스처 rt_i64idx + 음성 대조(부호 잃은 모델은 2110/4225 픽셀 상이) 추가. 축소 번역이 값 의미를 보존함을 이 범위(값 < 2^31, 비음수 가정)에서 실행으로 확인. 경계값(오버플로 ≥ 2^32, 음수 ashr)은 거부 정책이며 시험하지 않음. meson test 189 pass/0 fail/1 skip.
- 미착수(변경 없음): Depth/Stencil Resolve S8 적용 검증, Shader Demote EXT, Subgroup Size Control, 정적 Depth/Stencil, 커서 이미지 출처 분석.

- [기능] lagfx 18a548c: Int64 축소에 값 범위 추적 도입(translate_function.c nr_*). 정정: 이전 보고의 "오버플로는 거부 정책으로 처리"는 틀렸음 — a369aaf까지는 add/sub/mul 결과가 2^32를 넘어도 상위 비트를 관찰하는 연산(비교·float 변환)에서 조용히 틀린 값이 나왔음. 이제 모든 스칼라 i64가 보수적 구간을 가지며 비교(부호: int32 창, 비부호·동등: uint32 창)·float 변환·GEP 인덱스·재해석에서 구간이 32비트를 넘을 수 있으면 거부(reason 기록). trunc는 하위 32비트가 항상 정확해 허용. 구간 미기록 값(함수 인자·phi·호출 결과)은 [0,UINT32_MAX]로 "가정"(증명 아님). GEP 인덱스는 zext(id)+소량 오프셋 패턴을 위해 2^16 여유를 허용(가정, 증명 아님). 상위·하위 32비트 쌍 구현은 하지 않음(64비트 데이터는 여전히 거부).
- [시험] rt_i64wrap(2^32 초과 오버플로를 trunc로만 관찰: 축소 ON/OFF 모두 lavapipe 실행 결과가 CPU와 일치), rt_i64idx(마스크로 범위 증명), rt_i64ovf_{cmp,float,eq,signed}(축소 시 반드시 거부·비축소 시 번역 성공) 추가. 호출 인자·insertelement 등 일부 사용처는 범위 확인 훅이 없음(미해결 구멍). 픽스처 스윕: 번역 201(lenient)/182(strict), 축소 성공 135/118, 거부 66/64 (stub 제외 수치; a369aaf 기준 136/119는 범위 검사 전).
- [로그 재분석] S8 로그 c1d5c57a(4a772f6 APK): air2spv 번역 6건 모두 translate_function 성공 trace(undef_used) 6줄, "translate_function failed / falling back / stub / cannot be narrowed / xlatereject" 0줄 → 그 실행의 6개 셰이더는 실제 번역이며 stub은 없었음(WARN은 로그에 표시되는 수준임을 vk_init WARN으로 확인). 따라서 Int64 reject 19→0은 stub 은닉이 아님. 단 stub 경로는 다른 번역 실패 사유에서 여전히 존재하며 분리 집계는 미구현.

- [기능/버그 수정] lagfx 5d6220d (호스트 lavapipe 검증만, 기기 검증 아님): Vulkan 1.3 미만에서 Shader Demote를 VK_EXT_shader_demote_to_helper_invocation으로 활성화(instance.c: ext_demote/demote_ext_ok/demote_en 체인, LAGFX_VK_NO_DEMOTE_EXT=1로 끔). SPIR-V 쪽은 기존 caps.c가 SPV_EXT_demote_to_helper_invocation을 선언하고 번역기가 OpDemoteToHelperInvocation을 사용.
- [버그 수정] 1.2 미만 device-create 레거시 feature 체인에서 feat13.pNext 뒤에 나중에 연결한 구조체(EDS/demote 등)가 체인 꼬리 누락으로 사라지던 문제를 vkCreateDevice 직전 le_bda.pNext = feat13.pNext 재연결로 수정(QCOM 재시도 경로 포함).
- [시험] vulkan-render-desc-unit 시뮬레이트 1.1: demote ⇔ 확장, have_eds ⇔ EDS1 확장 확인(LAGFX_REQUIRE_DEMOTE_EXT=1). meson test 189 통과/0 실패/1 skip.
- [S8 로그 4a772f6 사실, 재검증 아님] subgroup size=64 min=64 max=64, subgroupSizeControl=0 → Adreno 730에서는 32 lane 고정이 불가능. 32 lane 가정 tile 커널은 에뮬레이션 또는 skip 문서화 필요(미구현).
- 미착수: 정적 Depth/Stencil(EDS 없는 기기), Depth/Stencil Resolve S8 검증, 화면 첫 검은 단계 비교(D), 커서 이미지 출처(E), 실번역 vs stub 분리 집계.

- [정정] Subgroup 결론 철회(리뷰어 지적 수용): 이전 "Adreno 730에서 32 lane 고정 불가"는 근거 부족이었음. 기존 코드가 min/max/제어 속성을 Vulkan 1.3 core 조건(core13p)에서만 읽었고 S8(1.1.128)은 확장을 켜지 않은 상태라 min=max=64는 1.1 고정값(sgp.subgroupSize)의 복사였음. 실제 EXT 조회 결과는 아직 없음.
- [기능] lagfx 6e51254 (호스트 lavapipe 검증만): 1.3 미만에서 VK_EXT_subgroup_size_control 조회(VkPhysicalDeviceSubgroupSizeControl{Properties,Features}EXT)·활성화(feat13.pNext 체인, 레거시 체인 꼬리 포함)·min/max/requiredSubgroupSizeStages 반영. 로그 g7-gpu-feat에 via=EXT|core13|none 추가(LAGFX_VK_NO_SGC_EXT=1로 끔). 컴퓨트 파이프라인의 requiredSubgroupSize 지정은 기존 arm64_tile.c(lagfx_vk_can_pin_subgroup32 조건) 그대로 사용. S8에서 min≤32≤max가 실제로 나오는지는 새 APK 로그(via=EXT, min/max)로 확인 필요.
- [시험] vulkan-render-desc-unit 시뮬레이트 1.1: sg_control ⇔ 확장 활성, EXT min/max 읽음 확인(lavapipe: size=8 min=8 max=8 control=1 via EXT). 
- [시험] lagfx 7c32ce9e1393b47b32575cb61198d2670085098d: depth/stencil/depth-bias 픽셀 시험(arm64-exec-run-unit: 깊이 포맷 4종·비교·쓰기·스텐실 Replace/IncrementClamp/Equal·depth bias)을 시뮬레이트 1.1 + 레거시 RenderPass + EDS1 조합으로 추가 실행(검증 레이어 clean, 통과). EDS1 끄면(LAGFX_VK_NO_EDS1=1) 같은 시험은 실패 = EDS 없는 기기에서는 상태 무시(정적 상태 미구현)임을 재확인.
- A 판단: S8은 EDS1 확장을 노출하므로(체인 수정 후) 정적 Depth/Stencil 구현은 EDS1 활성 여부를 새 로그로 확인한 뒤 필요 시 착수. 미착수: Depth/Stencil Resolve S8 검증, D(화면 첫 검은 단계), E(커서).

- [진단 보완] lagfx 510acd68829feef0c1b978814c729986caf75384: g7-gpu-feat에 computeFullSubgroups(supported)와 (enabled)=0을 분리 표기(지원≠활성화, 요청하지 않음). 기능 변경 없음.
- [D/E 로그 분석, S8 4a772f6 APK 로그 5390664a/c1d5c57a; 코드 변경 없음, 기기 재검증 아님]
  - 화면: 1920x1080 pvg_surface 프레임(g7-frame) nonblack_pct=0, boot-display-fallback-v2 surface nonzero_pixels=1324(전체 2,073,600 중), first=(x=13,y=0), first_value=0xff050405. 즉 최종 화면은 좌상단 소수 픽셀 외 전부 검정.
  - 검정의 최초 단계: render_begin "framebuffer cache full (1024)" ERROR가 반복, no_target=1498(passes 3507) → 렌더 패스 자체가 시작되지 못함(GPU 이미지 단계). wbverify hash_written==hash_guest는 게스트 페이지 왕복만 비교("no GPU image, no colour")하므로 Swap/RGBA16F 변환 단계의 정확성은 이 로그로는 증명도 반증도 안 됨. 변환·Swap 정확성은 호스트 시험(arm64-mapped-unit: binary16 65536 패턴)만 있음.
  - 이 원인(프레임버퍼 캐시 고갈)은 이후 커밋(forget_view/limbo)에서 수정됨 → 최신 APK에서 no_target·"framebuffer cache full" 감소 여부가 D의 판정 기준.
  - 커서: 같은 로그 cursor[ops_show=0 ops_glyph=0 glyph_updates=0 last=(0,0)] → 게스트가 CmdDisplayCursorGlyph/Show를 한 번도 보내지 않음. lagfx 호스트 커서 합성(display.c)은 glyph 픽셀을 읽지 않아(display_cursor_glyph: captured_len=0 TODO) 항상 그려지지 않고, Henge는 포인터 좌표(page 0xe00)만 전달하며 이미지를 만들지 않음. 따라서 호스트(lagfx/Henge)가 무지개 이미지를 생성하는 경로는 코드상 없음. 좌상단 0xff050405 부근 1324픽셀이 게스트가 그린 스캔아웃 내용(소프트웨어 커서/스피너 등)일 가능성이 있으나 픽셀 확인 전이라 가설. 확인: 새 APK의 g7_frame.bin 좌상단 크롭.
  - 포인터: ui_runner status pointer valid 6467/absent 9675, last=(0,0) flag=0; Android 앱에 포인터/터치 입력 주입 코드(hv_vm_mouse_move 호출)가 확인되지 않음 → 커서가 (0,0)에 머무는 것은 입력 미주입과 일치(미확인 추정).

- [정정, 리뷰어 지적 수용] 이전 항목의 "검정의 최초 단계 = framebuffer cache full / GPU 이미지 단계"는 단정이 아니라 가설로 낮춘다. 근거: 캐시 고갈 전(누적 draw 2250건까지)에는 draw가 누락 없이 실행됐으므로 캐시 고갈은 749건 draw 누락의 원인일 뿐 검은 화면의 최초 원인으로 입증되지 않음. nonblack 비율은 1324/2073600=0.064%(로그의 nonblack_pct=0은 정수 절삭). GPU 이미지 → write-back → scanout → 표시 변환 중 최초 불일치 단계는 미확정(기대 픽셀 비교 필요).
- [코드 확인] no_target=1498은 독립 실패 패스 수가 아님: arm64_exec_run.c에서 no_target은 (1) 패스 단계 실패(타깃/첨부/render_begin)와 (2) draw_ready의 "렌더 중 아님"으로 건너뛴 draw마다 +1을 모두 센다. lagfx 6615af5f5950968a3511da940fe238059da73748: no_target_pass / no_target_draw로 분리하고 g7-gpu-run 로그에 no_target=N(pass=P draw=D)로 출력. 시험(arm64-render-compat-unit): 실패 패스 1개 + draw 1개 → no_target=2 = pass 1 + draw 1 (호스트 확인, meson 190 통과/0 실패/1 skip). 새 APK 로그의 pass 값이 실제 실패 패스 수.
- [커서/입력 경로 확인] Android 입력 경로는 코드상 존재: VmDisplayActivity.handleTouch → nativeTouch → ui_jni.c → host/touch_input.c → (runner 공유 파일) → hv_vm_mouse_move. S8 로그 ui_runner status는 cmds popped 0 / ring pushed 0 popped 0 이므로 해당 실행에서는 입력 명령이 runner에 도달하지 않았음(화면을 터치했는지는 로그로 알 수 없음). 무지개 출처, 터치→게스트 좌표 변환, host glyph 수집(captured_len=0 TODO, glyph 포맷 [N] 미확인)은 서로 독립 항목으로 관리: glyph 수집은 포맷 확인 전 보류.

- [정정] no_target_pass는 "실패한 패스 수"가 아니라 패스 단계(타깃/첨부/begin) 오류 이벤트 수(한 패스에서 여러 번, 다른 첨부로 진행되는 패스에서도 증가 가능). 로그 라벨을 pass_events / draw_skipped로 변경. 실제 실패 패스 수 측정은 필요 시 별도 카운터로(우선순위 낮음).
- [시험, 호스트] lagfx 14e621e43d99595f06681ed74ec2646a8322388e: arm64-mapped-unit에 두 서피스 시험 추가 — 서로 다른 게스트 페이지를 가진 서피스 A/B를 각각 파랑/초록으로 렌더 → 각자의 게스트 페이지에만 자기 색이 기록, mapping id가 서로 다름, display swap이 B/A를 지명하면 해당 서피스로 해석(gpu_content +1, unresolved 변화 없음)되고 어느 쪽 페이지도 다시 쓰지 않음, A만/B만 재렌더해도 다른 쪽 페이지 불변. meson 190 통과/0 실패/1 skip. (미검증: Henge가 실제로 고르는 scanout surface 연결 — Henge는 별도 pvg_lite 구현이라 통합 시험은 아직 없음.)

- [분류 정정] lagfx 14e621e의 두 서피스 시험은 "서피스별 렌더·write-back 독립성 + swap 해석 카운터" 검증이다. SWAP_NAME은 lagfx_a64_display_count()만 호출하고 surface_resolved/gpu_content 카운터를 보므로, swap이 실제로 고른 서피스가 지명된 서피스와 같다는 직접 증명은 아님(리뷰어 지적 수용).
- [시험, 호스트] Henge tests/test_pvg.c s_scanout_select (신규, tools/pvg-test.sh plain+ASan 모두 통과, 227→245 checks): 서피스 A(mapping 3)/B(mapping 4)를 각자의 페이지 목록·데이터 페이지로 만들고 swap이 지명한 mapping 기준으로 hv_pvg_lite_live_surface_bgra 출력 픽셀을 비교. BGRA와 RGhA(RGBA16Float) 둘 다: A/B/A/B 교대(파랑/초록) 전 픽셀 일치, 보이지 않는 쪽을 다시 써도(A→빨강, B→파랑) 지명 전에는 출력 불변, 지명 후 새 내용 표시, 미매핑 id 지명은 프레임 없음(이전 서피스를 보여주지 않음). 비교 기준은 마지막 렌더 대상이 아니라 swap이 지명한 서피스. 한계: Henge pvg_lite는 lagfx와 별개 구현이라 lagfx 렌더 → Henge 표시의 실제 연결 시험은 아님; Android 최종 화면(공유 프레임 버퍼) 단계 미검증; 프레임 해시 연결 미구현.

- [S8 실기기 로그 분석: 신규 APK(lagfx 14e621e 이전 pin 포함) g7_lagfx_1795851359451 / g7_cboot_1795851359450, 180초 시한 실행; 기기 결과 — S26 아님]
  - 확인된 개선: framebuffer cache full 0건(이전 ERROR 반복), passes=3716 draws=3716 draws_skipped=0 no_target=0(pass_events=0 draw_skipped=0), fb_cache created=1861 destroyed=1860 live=1 peak=3 full=0 forget_deferred=0, limbo parked=0, submit_failed=0, pipeline resolved=3 failed=0 air2spv=6. 즉 캐시 고갈·draw 누락은 사라졌음.
  - 그럼에도 화면은 여전히 거의 검정(1920x1080 nonzero_pixels≈1324~1327, first x=13 y=0) → 캐시 고갈은 검은 화면의 원인이 아니었음(앞선 가설 반증).
  - 새 사실: 매 swap(1857회)마다 BLITOP 0x12c CopyFromBufferToTexture가 동일 인자(48x48, row 0xc0, 0x2400바이트)로 1회, 패스 2/swap, 패스당 draw 1개 → 게스트가 GPU로 그리는 것은 48x48 BGRA 이미지(커서 크기) 한 장뿐. 비검정 픽셀 수(≈1.3k, 48x48=2304 중)와 일치. 따라서 좌상단 "무지개"는 게스트가 GPU 경로로 그리는 커서 스프라이트(게스트 소프트웨어 합성)일 가능성이 높음(미확정: 48x48 내용 덤프 필요). cursor ops_show/glyph=0이므로 호스트 커서 합성과 무관.
  - 데스크톱/윈도우 내용 draw가 없음: 실행이 180초 시한(stop_kind=time-limit, macos_boot=not-determined, 마지막 샘플 user 단계, 첫 GPU swap +58s)에서 끝났으므로 게스트가 아직 데스크톱을 그리기 전일 가능성을 배제 못 함. 검정이 렌더 오류인지 게스트의 실제 상태인지는 더 긴 실행(앱 선택지 900/1800/3600/0초)으로 확인 필요.
  - Subgroup 실측(S8 Adreno 730): via=EXT, size=64 min=64 max=128 subgroupSizeControl=1 requiredSubgroupSizeStages=0x20(COMPUTE) computeFullSubgroups(supported)=1(enabled)=0 → 32는 [min,max] 밖이라 pin32 불가가 이제 측정으로 확정(EXT를 켠 상태의 값). lane-mapped tile 커널은 skip(범위여서 tile_simd_emul_width의 고정폭 에뮬레이션 조건 min==max에도 해당 안 됨 → 64 또는 가변폭 대응은 미구현).
  - Demote: caps enabled에 demote 포함(확인됨). EDS1: g7-vkdev에 확장 노출 확인; 활성/실행 여부는 이번 로그에서 draw에 depth/stencil 사용이 없어 미확인.
  - 입력: ui_runner status cursor doorbells 2, pointer last (0,0) flag 0 — 이번 실행에서도 포인터 이동 없음(터치 여부 불명).

- [뷰포트 확인, 코드+S8 로그] g7-gap-draw의 viewport/scissor 0x0은 "게스트가 그 인코더에서 설정하지 않음" 진단일 뿐: lagfx_vk_region_to_vk()는 m_vp_set/m_sc_set이 없으면 전체 렌더 타깃을 쓰고(draw_record.c:67,89), 로그의 viewport_degenerate=0·viewport_depth_set=3716이라 뷰포트 때문에 건너뛴 draw는 없음. 뷰포트는 검은 화면 원인 후보에서 낮춤(GPU 이미지 확인 전 단정은 아님).
- [기능, 호스트 검증] lagfx 2e80507918ddd56f00a5cbbd4e17ce5152f6b61b g7-gpu-image: display swap이 지명한 서피스의 GPU 이미지를 Vulkan 이미지에서 직접 readback(기존 wbverify는 게스트 페이지 왕복만 비교; 기존 LAGFX_GPU_READBACK은 환경변수 켜야 하고 A↔B 동일성만 봄). swap 1,2,4,8,… 번째마다(약 11회/1857 swap, LAGFX_NO_GPU_IMAGE_PROBE=1로 끔) 비검정 픽셀 수·비율, bbox, 첫 비검정 픽셀 raw, 알파, 서로 다른 비검정 색 수(16+), 전체 해시를 "g7-gpu-image:" 줄로 출력. 시험: arm64-mapped-unit에서 파랑/초록 서피스 probe가 전 픽셀 비검정으로 읽힘 확인(image_probes>=1, unavail=0). 새 APK 로그의 이 줄이 "GPU 원본도 검은가"를 결정: 비검정≈1.3k·bbox 48x48 부근이면 렌더 내용 자체가 커서뿐(셰이더/텍스처/게스트 상태 조사), 비검정이 많은데 화면만 검다면 write-back/Scanout/표시 경로 조사.

## 2026-11-28 S8 로그 1795853130054 (lagfx 2e80507) 분석 및 후속
- GPU 원본(g7-gpu-image) 11회: 99.936% 검정, 좌상단 ~40x40만 비검정(≈5/255 근처, 매 프레임 변경). 검은 화면은 렌더 내용 단계에서 이미 발생 (Write-back/Scanout/변환 아님). 단, 로그가 180 s 에서 종료 → 게스트가 데스크톱까지 도달했는지 미확인.
- 신규: draws_skipped=10 / 파이프라인 2건 vkCreateGraphicsPipelines -13 (VS ade84f52…, FS 107156c8…, BGRA8·RGBA16F, 2 colour attachment). LAGFX_PIPELINE_MATRIX 행 M0/M2/M4b/M9g-j 모두 -13 → 드라이버 측 원인으로 매트릭스 변형으로는 미해결. 원인 미확정.
- 리뷰어 지적 "dynamic_rendering=1": 실패 로그의 해당 문구가 하드코딩 문자열이었음(코드 확인). 실제 경로는 use_rp(legacy) 로 결정. 진단 문구를 render_path=legacy_renderpass|dynamic_rendering 으로 수정 (pipeline_build.c). 호스트 단위시험 갱신. 기기 미검증.
- UberCompositeFragment: air.sample_texture_1d_array.v4f32 미구현(typed undef 6회) + i64 상수 축소 거부. 1D array 는 소스에 처리 없음 → 신규 구현 필요(커널 kind 7 급: translate.c 인자 메타, translate_function 이미지 타입/핸들러, 리소스 1D_ARRAY 뷰). operand 순서는 실제 AIR 없이 추정 → AIR 캡처 필요. 미구현.
- i64 거부: 상수 값(0x…)을 거부 사유에 포함하도록 변경 → 다음 기기 실행에서 용도 판단 가능. 의미 보존 처리 경로는 미구현.
- g7-gpu-image 에 brightest/bright>=0.25 추가(커서가 실제로 어두운지 구분).

## 2026-11-28 (후속) 리뷰 반영 — 기능 구현
- 밝기 진단: 음수 half 를 0 으로 취급(pvg_half.h 클램프와 동일). 이전 brightest/bright 는 절댓값이었음(오류 수정).
- AIR 선별 캡처: lagfx LAGFX_AIR_CAPTURE_DIR — 번역 거부 AIR(xlatereject_<hash>.air.bc) + 파이프라인 실패 번들(SPIR-V, 상태, AIR)만 저장, 전체 덤프 아님. Henge G7CloneBoot: GPU 실행 ON 이면 항상 켬(덤프 체크 불필요), 폴더 g7_aircapture/run-*. 호스트 단위시험: LAGFX_AIR_CAPTURE_DIR 만으로 번들 디렉터리 선택. 기기 미검증.
- texture1d_array: 번역기가 air.sample_texture_1d_array 를 2D ARRAY 경로(높이 1, 좌표 (u,0.5,layer))로 낮춤. 인자 메타(texture1d_array)/struct 이름으로 kind 6 판정, MTLTextureType 1 을 레이어 이미지로 미러. lavapipe 기대 픽셀: 8x1x4 64픽셀 전부 일치, texture1d(비배열) 대조는 typed undef 유지, type 1 = type 3 동일 출력. operand 순서는 INFER(실제 AIR 미확보), offset/pixel sampler 미적용(경고). 기기 미검증.
- 파이프라인 실패 테스트에 legacy_renderpass 경로 추가. -13 원인(MRT 2 attachment 등)은 소스 정독으로 확정 못 함 → 다음 실행의 번들을 호스트 검증레이어 재생으로 분석 예정.
- Int64: 상수 용도 미확정 → AIR 캡처 후 데이터 흐름 분석. 미구현.

## 2026-11-28 (후속 2) 1D array 리뷰 지적 반영
- 높이: MTLTextureType 1 은 높이 1 일 때만 미러(높이 0 → 1, 2 이상 → 거부·계수 c_dims). 시험: 8x8 type 1 거부, 1행 type 1 + 4 레이어 수용(array view, draw 유지).
- use_arr: 샘플 명령이 가리키는 텍스처 operand 의 리소스 변수로 array 여부 판정(엔트리 인자와 매칭 안 될 때만 기존 함수 전체 스캔). 혼합 셰이더 전용 시험은 미작성.
- 미해결 유지: offset/pixel 좌표 미적용(경고), typed-undef 대조군은 arrayed 이미지 부재만 검사, 실제 AIR operand 미검증, 기기 미검증. pin lagfx 9523a113fb1c9f9c13ac384d36d98deca3f6728f.

## 2026-11-28 (후속 3) 입력·커서·텍스처 시험 (AIR 비의존 작업)
- 입력(Henge): 좌표 변환·탭/드래그 순서 시험은 기존 test_touch_transform/display/input_inject 에 이미 있음(plain+ASan 통과). 화면 밖 좌표(음수/아주 큰 값) 추가 → 게스트 모서리로 클램프. 기기 미검증(실제 hv_vm_mouse_move 도달·포인터 이동은 여전히 로그에서 0).
- 커서(lagfx): tests/cursor-composite-unit.c 신규(시험용 glyph, Apple glyph 형식 무관). 실제 버그 2건 발견·수정: (1) 셰이더 uv 가 상하 반전(음수 높이 viewport 가정, cursor.c 는 양수 viewport) → 64x64 glyph 이미지보다 작은 glyph 가 뒤집혀 quad 하단에 그려짐, (2) 반투명 픽셀이 target alpha 를 191 로 낮춤(srcAlpha=SRC_ALPHA) → ONE. 시험: 핫스팟 이동, 알파 블렌드, 좌상단/우하단 클리핑, 완전 화면 밖, glyph 없음 — dynamic·legacy 모두 통과. 단, 실제 Henge 경로에서 glyph 를 캡처(display_cursor_glyph captured_len=0)하지 않으므로 기기에서는 여전히 커서가 합성되지 않음.
- 텍스처: 1D/2D array 혼합 셰이더(각 호출이 자기 텍스처에 결합, 샘플 2개, spirv-val), texture1d 대조군은 OpImageSample 0개 + OpUndef(typed undef) 직접 확인. pin lagfx a9c31949eb172e8ec539d7d8a16f108697866752.

## 2026-11-28 (후속 4) 리뷰 2건(검증 범위 지적, 게스트 GUI·VBL 분석 요구) 반영
- 정정: 직전 (후속 3)의 "각 호출이 자기 텍스처에 결합" 은 당시 검증 범위(배열 이미지 바인딩 2개 + 샘플 2개 + spirv-val)를 넘은 표현이었음. 이번에 lagfx tests 에서 각 OpImageSample 이 SampledImage→Load→Variable 로 추적되어 서로 다른 이미지 변수·다른 Binding 을 읽는지 직접 검사(lagfx 커밋, 호스트 191 통과). 기대 픽셀 비교는 여전히 없음(혼합 셰이더 렌더 하니스 미작성).
- 게스트 GUI/VBL (S8 로그 7건 cboot 전수, 모두 180 s 종료): 전 실행에서 display_events=OFF, vbl ticks=0, db_nonzero=0(0x1014 읽기 4085회 전부 0), swap_events=0. 즉 호스트가 게스트에 VBL(0x8)·표시 원인 비트를 한 번도 전달한 적이 없음(oss-display-events.md 의 추정: 게스트는 mask +0x104=0xC 로 0x8 을 기대). 이 가설은 기기에서 검증된 적 없음.
- 첫 swap(op08) 시각이 실행마다 13 s / 58 s / 95 s / 98 s / 116 s 로 크게 다르고 전 실행이 180 s 에서 끝나 → "GUI 미진입"과 "렌더 오류"를 구분하려면 더 긴 실행이 필요. 이번 로그: 116 s 에 첫 swap, 이후 177 s 까지 1029회(≈17/s), 1920x1080 RGBA16Float.
- 다음 기기 실험(코드 변경 불필요, 기존 APK 옵션): "디스플레이 이벤트(VBL)" 체크 + 실행 시간 900 s 이상. 비교 지표: swap 수/초, 첫 swap 시각, g7-gpu-image 의 비검정 비율, vbl ticks, 0x1014 nonzero. 기기 미검증.

## 2026-11-28 (후속 5) 리뷰 정정 3건 수용 (devices/pvg_lite.c 직접 대조, 모두 리뷰어가 맞음)
- 비트 의미: 우리 소스(pvg_lite.c 1247행 주석)는 +0x104 enable 의 bit0=VBL, bit1=전환 완료, bit2=online, bit3=offline. 게스트 0xC 는 bit2+bit3 이며 bit0 은 한 번도 켜지지 않음. 후속 4 의 "게스트가 0x8(VBL)을 기대"는 외부 Henge 소스(oss-display-events.md, 0x8=refresh)의 추정을 우리 비트 정의에 그대로 옮긴 오류 → 게스트가 VBL 을 요청한다는 것은 미확정으로 정정. 현재 tick 은 bit0 과 bit3 중 게스트가 켠 것에 보냄(1380행 EXPERIMENT).
- "표시 이벤트를 한 번도 전달하지 않았다" 정정: display_events=OFF 에서도 swap 은 +0x100 에 0x2 를 OR(721행, ev_bit[1]++). 정확한 표현: 주기적 tick 과 display cause(+0x1014) 신호가 비활성이었음.
- VBL ON 은 tick + swap 의 cause 신호를 함께 바꿈 → 개선 시 LAGFX_VBL_EXP(tick_none/bit3_once/swap_no_or2/bit3_on_enable)로 분리.
- 시험 설계: 180 s OFF 와 900 s ON 만으로는 시간 효과가 섞임 → 동일 APK(74eca3b), 동일 900 s 의 OFF 대조 실행 필요. 비교 지표: 최초 swap 시각, tick 수, 0x1014 nonzero, 게스트 이벤트 소비(+0x100 clear), GPU 원본 비검정률, 신규 pipeline/shader 종류, GUI 진입.
- 혼합 배열 시험: Binding 이 서로 바뀐 경우는 여전히 통과 가능(AIR 인자별 대응 미검사). 기기 시험 우선, 보완 보류.

## 2026-11-28 (후속 6) S8 로그 1795861388558 (Henge 74eca3b / lagfx a9c3194, VBL OFF, 180 s) 분석
- 조건: 요청한 900 s 가 아니라 180 s(시험 시간 제한), display_events=OFF, vbl ticks=0. 즉 VBL OFF/ON 비교 자료 아님. AIR 캡처 켜짐(run-20261128-192308-559), 이번엔 번역 거부·pipeline 실패가 없어 저장된 AIR 가 없을 가능성이 높음(폴더 내용 미확인).
- 재현 확인(cboot g7-pvg-ops 10 s 간격): swap 0 (≤100 s) → 첫 swap 100.4 s → swap 2 (110~170 s) → 172 s 에 op22(ch3) 첫 등장 후 178 s 까지 114. execs 는 3 에 머물다 마지막에 343. 리뷰어의 두 공백(약 68 s, 70 s) 수치와 일치.
- 공백 동안 게스트 CPU 상태(cboot stats): 34~136 s idle 0~2%, wfi≈0/s, exc 20~30k/s, translated 7~43k/s. 즉 70 s 공백 동안 게스트는 이벤트를 기다리며 WFI 로 쉬는 것이 아니라 CPU 를 계속 쓰고 있음(11 s 시점만 idle 89%). "VBL/이벤트 대기로 멈춤" 가설에 불리, "느린 에뮬레이션 또는 게스트 내부 스핀/폴링"에 부합. 어느 쪽인지는 이 로그로 미확정(게스트 PC 샘플·프로세스 정보 없음).
- GPU 쪽: submit_failed=0, 최대 drain 225 ms → 공백은 호스트 GPU 처리 지연이 아님. draws_skipped=0, pipeline 실패 0 (이전에 실패한 셰이더 단계까지 못 간 것으로 추정, 해결 아님).
- GPU 원본: swap1~2 비검정 299px(24x38 부근, brightest raw=003c003c003c003c=흰색), swap4~64 1324px(40x40). 리뷰어의 "일반 포인터→대기 커서" 해석은 사진 기반 가설. 호스트 cursor ops=0/glyph=0 이므로 포인터는 게스트가 GPU surface 에 직접 그린 것으로 일관. 이는 WindowServer 가 합성 중이라는 근거이기도 하나, 배경이 검은 이유(미진행 vs 합성 실패)는 구분 불가.
- 다음: 900 s 이상(권장 1800 s)으로 VBL OFF / ON 각 1회. 추가로 공백 구간의 게스트 활동(PC 샘플/예외 종류)을 보는 진단이 필요할지 로그 후 판단.

## 2026-11-28 (후속 7) 기기 사진 2장(화살표 포인터 / 무지개 포인터) + 공백 구간 호스트 상태
- 사진: 검은 화면 좌상단에 흰 화살표(사진 1)와 무지개 원(사진 2). 화면 폭 대비 크기가 GPU 원본 통계(24x38 / 40x40, 1920x1080)와 대략 일치. 호스트 cursor ops=0/glyph=0 이므로 둘 다 게스트가 surface 에 직접 그린 것과 일관. 무지개가 움직이는 것은 swap 4+ 마다 해시가 바뀌는 로그와 일치(회전 중). 사진만으로 배경이 검은 이유는 구분 불가.
- 공백 구간의 호스트 상태(cboot g7-gpu/g7-gpu-sync 10 s 간격): mmio_reads 30(50~100 s) → 57(110~170 s) → 1395(178 s), compute_commands 6 → 15 → 587, cq_pending=0, barrier/timeout/vk_wait_timeouts=0. 공백 동안 호스트는 미완료 작업·보류 채널이 없고 게스트가 PVG 에 아무것도 보내지 않음. 게스트 CPU 는 busy(idle 0~8%, wfi≈0). 따라서 "호스트 completion 을 기다리는 hang" 증거는 없음. 두 공백이 비슷한 길이(~68/70 s)인 점은 게스트 내부 타임아웃/긴 작업일 가능성을 시사하나 근거 약함(가설).
- 이후 7 s 에 587 compute / 116 display submit: 게스트가 풀리면 호스트 GPU 는 병목이 아님.
- 판단 보류: 게스트 안에서 무엇을 하는지(PC 샘플/예외 종류) 로그 없음. 900 s+ 실행 결과 후 필요하면 게스트 PC 샘플 진단을 추가.

## 2026-11-28 (후속 8) S8 로그 1795861789541/2 (74eca3b / a9c3194, VBL OFF, 360 s) 분석
- 조건: 360 s(900 s 아님), display_events=OFF, vbl ticks=0, AIR 캡처 ON(run-20261128-192949-542). 실행은 verdict 줄 없이 끝남(로그 잘림 가능).
- 진행: 첫 swap 64.8 s, 90 s 166, 120 s 550, 150 s 755, 200 s 757 이후 360 s 까지 757 에서 정지(약 160 s 동안 swap 없음). op22 1295.
- 핵심 수치(g7-gpu-run 최종): draws=3821, draws_skipped=10526, no_pipeline=10508, seg_unsupported=306, pipeline_unresolved=4. draw 의 73% 가 파이프라인 없음으로 건너뜀. 원인 후보 2종: (a) 번역 거부 — A2Xghfc, TimgA2Xhfcn_IsrcCcl, UberCompositeFragment(i64 상수 0x807bff0000080092 / 0x807bff0000080a49), (b) vkCreateGraphicsPipelines -13 8건(번들 pipefail_* 8개 기기에 저장됨).
- i64 상수의 정체(추론): 두 값 모두 constexpr sampler 상태 word 와 같은 형태(bit63 + 0x807bff… = 기존 4개 captured word 와 동일 계열, constexpr_sampler.h 디코드: 0x…92 → s,t=repeat r=clamp_zero; 0x…a49 → s,t,r=clamp_to_edge, mag/min=linear). 즉 "64비트 데이터 연산"이 아니라 샘플러 상태 값이 데이터로 취급되어 거부되었을 가능성이 높음. 실제 사용 형태는 xlatereject AIR 필요. 무조건 해제는 하지 않음.
- GPU 원본이 드디어 비검정: swap1~2 포인터(299px), swap8~128 20x20 휠(344px), swap256 24.9% 비검정 bbox (0,0)-(959,539), swap512 99.875% 비검정 전체화면. swap512 (0,0) raw=66ae66ae66ae003c → 메모리순 half (-0.1,-0.1,-0.1,1.0) 로 해석(바이트순 해석은 003c=1.0 규약과 동일): 배경이 균일한 약한 음수(표시상 검정), brightest 1.0 at (924,996) = 화면 하단 중앙. 사용자 사진의 하단 중앙 작은 아이콘+글자 위치와 일치.
- 감마: op8 desc 는 첫 swap 한 번만 table(off 0x118000 count 257 checksum match, ramp_maxdev 0 = 항등), 이후 63건은 zero descriptor. 일부 lut-probe 의 ramp_maxdev=1.0 은 task=3(잘못된 task) 읽기라 무의미. 감마 페이드/적용 문제의 증거 없음.
- 요청: 기기 폴더 Android/data/dev.muns.hengeprobe/files/g7_aircapture/run-20261128-192949-542/ (xlatereject_*.air.bc, pipefail_* 8개) 전체.

## 2026-11-28 (후속 9) 리뷰 2건 반영: 정정 + Subgroup 32 (AIR 비의존)
- 정정 1: "배경이 균일한 약한 음수" 는 과했음. 확정 가능한 것은 swap512 의 (0,0) 한 픽셀이 약 (-0.1,-0.1,-0.1,1.0) 이라는 것뿐. 비검정 서로 다른 값 16종 이상, 전체가 균일하다는 근거 없음. 또 g7-gpu-image 는 mapping=4, 최종 swap 은 mapping=2 → 같은 surface 의 연속 변화로 단정 불가. 사진과 같은 프레임인지도 미확인.
- 정정 2: "array index operand is not an integer value -- layer 0" 경고는 1D 가 아니라 sample_texture_2d_array 경로(translate_function.c 6165행)에서 6회(셰이더 2회 번역 × 3 호출). 1d_array 호출 자체는 STRTAB 에 선언만 확인(경고 없음, 번역은 i64 거부로 도달 전 실패). 경고 조건은 layer operand 의 AIR 타입이 INTEGER 로 조회되지 않을 때이며, 실제로 정수가 아닌지 / 타입 조회 한계인지는 AIR 없이 구분 불가. 코드는 경고 후에도 operand 를 변환해 사용(강제 layer 0 아님: 값이 undef 일 때만 실질 0). AIR 필요.
- 정정 3: 카운터 구분 — build_failed=12(생성 실패 횟수), 실패 번들 8개(키별 1회), 상세 진단 6조합, 번역 거부 4회/3종. 같은 수가 아님.
- 미지원 카운터: storage_img_unsupported=18, mapped_unsupported=120, seg_unsupported=306 — 장부 항목으로 추가(영향 미분석).
- Subgroup 32(g7-gpu-tile: pipes=6 dispatches=0 no_sg32=1220, sg[pinned32=0 override=0 emulated=0]): 원인 확인. S8 은 subgroup 64, 범위 64..128, subgroupSizeControl=1. 기존 코드는 (a) 32 고정/핀(min<=32 필요) 또는 (b) 고정 폭(min==max)만 에뮬레이션 → 범위(64..128)는 둘 다 해당 없어 skip. 수정: lagfx_vk_wide_pin_subgroup()(범위, control 가능, min 이 32 의 2제곱 배수이면 min 반환) → 커널은 논리 32-lane 로 번역(t_simd_emul=32), 파이프라인은 requiredSubgroupSize=64 로 생성. 호스트: 결정표 시험(tile-simd-plan-unit) + 기존 W=16 에뮬 시험 통과, meson 192 통과/0 실패. 기기 미검증(Adreno 가 requiredSubgroupSize=64 를 받아들이는지, 에뮬레이션 결과 픽셀 정확도 모두 미확인). 에뮬레이션이 지원하지 않는 simd 연산을 쓰는 커널은 기존대로 pipe_unsupported_simd 로 계수됨.
- APK: 이 변경은 lagfx 커밋만(pin 미변경). AIR 기반 수정과 묶어서 한 번에 APK 를 만들 예정(반복 설치 방지).

## 2026-11-28 (후속 10) 900 s VBL OFF 전체 로그 (1795861789541/2 의 전체 내보내기: cboot 5371행 / lagfx 278781행) 분석
- 이전 첨부(360 s 근처에서 끝난 부분 내보내기)와 같은 실행의 전체본. 가동 900 s, VBL OFF(= OFF 대조군 900 s 확보), 74eca3b/a9c3194.
- GPU 명령이 끝까지 정지: swaps 757, op22 1295, execs 5500, mmio_reads 26622(320 s~720 s 불변) 로 마지막 명령 +756 s. g7-gap-final: gaps=3, 최장 504.8 s, 종료 시점에 마지막 명령 후 141.7 s 경과. draws=3821/draws_skipped=10526/no_pipeline=10508/seg_unsupported=306/mapped_unsupported=120 는 360 s 시점과 동일(이후 GPU 작업 없음).
- 게스트 CPU 상태 변화(cboot stats): 162 s idle 0% / exc 17k/s → 206 s idle 13% → 264 s idle 46% → 338 s 이후 idle ≈166~178%(2 vCPU 합산 약 83~89%), wfi 320~500/s, exc 270~1600/s. 즉 약 300 s 이후 게스트는 CPU 를 쓰지 않고 WFI 로 대기. 앞선 약 70 s 공백(CPU busy)과 성격이 다름: 후반 정지는 "느려서"가 아니라 "대기 중"이며, 이벤트(표시/VBL 포함) 대기 가설과 부합하나 그 자체로 VBL 원인을 입증하지는 않음(정적 화면에서 대기하는 정상 상태일 수 있음). VBL ON 900 s 비교가 필요.
- 마지막 gap 직전 pass(g7-gap-pass): colour attachment 2, slot0 load=clear (0,0,0,0), viewport/scissor 0x0(게스트가 설정 안 함), render_area 1920x1080.
- lagfx 진단 추가(기능 변경 아님): g7-gpu-unsup 줄 — seg_unsupported 의 type 별(1 compute / 4 information) 과 mapped_unsupported 의 거부 지점(12곳) 별 카운트. 현재 로그에는 분해값이 없어 306/120 의 구성은 미확인. 이 줄은 pin 미변경이라 기존 APK 에는 없음.
- 소스상 의미(코드 확인): seg_unsupported = exec segment type≠0(render) 이고 ≠2(blit) 인 것, 즉 compute(1)/information(4) segment 는 이 exec 경로에서 실행하지 않고 계수만 함(arm64_exec_run.c:1908). storage_img_unsupported = storage image 바인딩 대상 미러 텍스처가 linear(버퍼) 이거나 storage 불가 포맷(view 없음)일 때 descriptor 구성이 실패(arm64_exec_run.c:874). mapped_unsupported 는 12개 지점(디스크립터 미해석·surface 재생성 시 크기/포맷 불일치·payload 읽기 실패·너무 큼·테이블 가득·이미지 생성 실패·usage 부족 등)의 합.

## follow-up 11 (lagfx 커밋 참조 — 호스트(lavapipe) 검증만, 기기 미검증)
- seg_unsup_type 인덱스 `& 7` 에일리어싱 수정(type≥7 → 버킷 7). seg_t1=153/seg_t4=153은 기존 로그에 이미 존재(리뷰어 지적 타당).
- 컴퓨트(1)/정보(4) 세그먼트 본문 `[tag][size]` 레코드 census 추가: `g7-seg-census: FIRST/COUNT` 로그(tag별 크기 min/max, 첫 페이로드 64바이트). 상태 변경 없음. 목적: 캡처가 없는 컴퓨트 레코드 포맷 확보 → 다음 APK 로그로 구현 근거 마련.
- 회귀 테스트: mapped_unsupported == mapped_unsup_site[0..11] 합 (arm64-mapped-unit). 호스트 192 pass / 0 fail / 1 skip.
- 미구현: 독립 컴퓨트 세그먼트 실행(포맷 미확인), storage_img_unsupported=18 원인 분석, AIR 의존 항목(보류).

## follow-up 12 (lagfx c2a5e96 — 호스트 검증만, 기기 미검증)
- Census 보완: 파싱 중단 사유(size<8 / size-past-body / inner-limit / trailing) 로그 `g7-seg-census: STOP`(오프셋·32바이트), 64항목 초과 카운트(table_overflow), 대표 세그먼트 전체를 `LAGFX_AIR_CAPTURE_DIR/segdump_t<type>_<fnv>.bin`으로 저장(내용 해시 중복제거, 종류당 ≤12개, ≤256KiB). 단위 테스트는 없음(실기기 로그로만 확인 가능).
- Storage Image: `ext_storage_img_unsupported`를 원인별(linear / format_no_storage / view_failed)로 분리, 첫 (원인,VkFormat)마다 `g7-storage-img:` 로그. 소스상 원인: 포맷이 STORAGE_IMAGE 기능을 갖지 않으면 create_image가 STORAGE usage를 제거(fmt.dropped[0], 로그의 333). 실제 포맷은 다음 로그로 확인.
- Compute 사전 분석: src/handlers/compute/compute_inner_ops.c는 x86 경로 inner-op 표이며(내용은 Render 계열 opcode) ARM64 type-1 세그먼트 레코드 포맷과 무관 → 포맷 근거 없음. 재사용 가능 기반은 arm64_tile.c(파이프라인 resolve/scan_bindings, 버퍼·텍스처 슬롯 바인딩, 디스크립터 풀, gather, 배리어+vkCmdDispatchBase). 독립 실행에 추가로 필요: dispatch 종류(threadgroups/threads), 파이프라인 지정 태그, TGMEM 크기, 렌더패스 종료·메모리 동기화 — 모두 태그 번호 미확인.
- Henge 워크플로 lagfx 핀 a9c3194 → c2a5e96 (2곳). push는 빌드·정적검사만, APK 게시는 수동 승인.

## follow-up 13 (lagfx 4dd2300 — 호스트 검증만, 기기 미검증)
- Census를 src/protocol/seg_census.c로 분리(Vulkan 무관, 단위 테스트 seg-census-unit 추가: 정상/size<8/본문 초과/잔여 바이트/잘린 본문/24바이트 헤더/테이블 초과/덤프 성공·중복·쓰기 실패 재시도·256KiB 초과·파일 수 한도).
- 덤프: fopen/fwrite/fflush/fclose 모두 검사, 성공 후에만 해시 등록(실패 시 재시도), declared_len/captured_len/truncated 기록(잘린 경우 파일명 _trunc), 종류당 32개·256KiB 한도 초과는 dump_limit/dump_too_big 카운트 + 최초 1회 로그.
- overflow_records는 "고유 조합 수"가 아닌 "표에 못 든 레코드 횟수"임을 명시. STOP은 사유별 전체 누계를 SUMMARY(stops)에 출력, 로그는 사유별 처음 4회.
- g7-seg-census SUMMARY/PAIR 줄을 g7-gpu-unsup과 함께 주기 출력.
- Storage Image: 원인 4분류(linear / usage_missing_format_unsupported / usage_missing_format_supported / view_failed) — 장치 포맷 기능(STORAGE_IMAGE)과 usage 누락을 구분. 로그 조합 한도 16, 초과는 log_overflow 카운트.
- 워크플로 핀 → 4dd2300 (이전 c2a5e96 빌드는 대체). 기능 구현 아님: 독립 Compute 실행/Storage Image 지원은 미구현 유지.

## follow-up 14 (lagfx 824716b — 호스트 검증만, 기기 미검증)
- 리뷰 정정 수용: Depth/Stencil Resolve는 구현됨(render_pass.c vkCreateRenderPass2, arm64_exec_run.c:1249). 매트릭스 문서 정정(신규 성과로 계산하지 않음). "소스만으로 진행 가능한 것 없음" 결론도 정정.
- Pipeline -13 로그 재분석(소스+로그, 번들 없음): 실패 6조합 공통 VS ade84f52(2312B, 속성 4: f32x4@0, f32x2@16, f32x2@24, half4@32, stride 48). S8 caps: io16·ub16·pc16 미지원이지만 인터페이스는 항상 32비트(translate_function.c ~1036)라 해당 없음; DrawParameters 사용 없음; Float16/SB16/Int8 feature는 활성. 기존 M0..M10은 정점 입력/스테이지 분리/capability 선언을 변화시키지 않았음 → 원인 후보 미배제.
- 온디바이스 매트릭스에 행 추가(진단이 아닌 -13 국소화, 같은 로그에서 결과): M11a 실제 VS+스텁 FS, M11b 스텁 VS+실제 FS, M12 Half4 속성→Float4 선언, M13 미사용 Int8/16/Float16/Int64 capability 제거, M14 64비트 동적 인덱스→32비트. 어느 행이 BUILT가 되면 해당 단계/원인이 확정되고 수정으로 이어짐.
- 워크플로 핀 4dd2300 → 824716b. 게시(workflow_dispatch publish_start=true)는 권한 분류기가 거부 → 우회 안 함. 경로: GitHub Actions > "Android G7 lagfx APK" > Run workflow > branch research/g7-integ-apk > publish_start 체크.

## follow-up 15 (lagfx 443e3b8 — 호스트(lavapipe) 검증만, 기기 미검증)
- 리뷰 반영: M11b는 스텁 VS가 FS varying을 공급 못 하므로 FAIL은 비결정적(BUILT만 유의), M12는 선언만 바꾼 생성 시험(수정 아님)임을 로그 행 설명에 명시. 어느 행의 BUILT도 근본 원인 확정이 아님.
- 실제 구현(진단 아님): 공통 Compute 실행 기반 src/protocol/compute_exec.{c,h} — 임의 SPIR-V 커널의 compute 파이프라인(바인딩 명시, push constant), 버퍼/이미지/샘플러 디스크립터 바인딩(바인딩 번호로 매칭, 누락·중복·미지 바인딩 거부), vkCmdDispatch, 전후 메모리 배리어, 디스크립터 세트 재활용, dispatchThreads→그룹 수(비균일 격자 표시). 게스트 레코드 형식과 무관.
- 시험(compute-exec-lavapipe, CPU 기준값 비교): 균일/비균일 격자 1000스레드, 연속 두 dispatch 순서(배리어), 격자 밖 센티널 미변경, 거부 경로, 세트 풀 소진·재활용. 194 통과/0 실패/1 건너뜀. 아직 실제 게스트 compute 세그먼트에 연결되지 않음(태그 형식 미확인) → 독립 Compute 실행은 여전히 0/153, 미구현으로 유지.
- 워크플로 핀 → 443e3b8.

## follow-up 16 (lagfx c85628a — 호스트(lavapipe) 검증만, 기기 미검증)
- 적용(리뷰 B/C 부분): lagfx_pipeline_build_fallback — 기본 Pipeline 생성 실패 시 의미 보존 변형(양 스테이지에서 사용되지 않는 Int8/16/Float16/Int64 capability 선언 제거, lagfx_spv_variant_strip_caps)으로 재생성, 성공 시 캐시·실행(ARM64 draw 경로 pipeline_for 연결). 원래 실패의 로그·번들은 그대로, 성공 시 'pipeline-fallback:' 1줄 + 카운터 pipe_fallback_built(g7-gpu-unsup 줄). 스텁 셰이더/feature 제거/포맷 변경은 포함하지 않음. 시험: 원본 실패 주입 → 변형 빌드 성공(variant=1), 제거할 것 없으면 실패 유지, 실패 없으면 원본 사용(variant=0). 194 통과/0 실패/1 건너뜀.
- 의도적 미적용: 64비트 index32 변형은 M14 결과(기기)와 의미 보존 검증 전에는 일반 경로에 넣지 않음(리뷰의 "입증된 변환만" 기준). 
- 보류(근거): Half4→Float4 정점 데이터 변환 대체 — R16G16B16A16_SFLOAT의 VERTEX_BUFFER_BIT는 Vulkan 필수 기능이라 적합한 장치에서는 발동하지 않는 죽은 코드가 되며, Half4가 원인이라는 증거도 없음(M12 기기 결과 대기). M12가 BUILT일 때 데이터 변환 구현.
- 효과는 기기에서 검증되지 않음: unused capability가 S8의 -13 원인인지는 M13 결과/이 변형의 pipe_fallback_built로 확인.
- 핀 → c85628a.

## follow-up 17 (lagfx 8103b48 — 호스트 검증만, 기기 미검증)
- Pipeline 대체 생성: 재시도 대상을 제한 — 직전 vkCreateGraphicsPipelines 결과가 UNKNOWN / FEATURE_NOT_PRESENT / INITIALIZATION_FAILED / INVALID_SHADER_NV일 때만. 장치 손실·메모리 부족·Vulkan 호출 전 실패(정점 입력/프로토콜)는 재시도하지 않음(시험: 시도 카운터 불변). 대체 성공 로그/카운터는 유지.
- 공통 Compute 기반 보강: 지원 descriptor type 화이트리스트(그 외 생성 거부), 장치 한계(workgroup count, push constant) 검사(lagfx_cx_set_limits), 버퍼 null/오프셋 정렬·이미지 view·sampler 널 검사. Descriptor 세트 재사용은 호출자가 GPU 완료 후 recycle(계약 명시). 이미지 레이아웃 전환은 호출자 책임(문서화).
- 미완료(리뷰 지적, 인정): 대체 Pipeline으로 실제 Draw를 실행해 원본과 픽셀 동등성을 비교하는 시험은 아직 없음(원본 빌드를 실패시키는 호스트 방법이 주입 훅뿐). 게스트 compute 연결/Threadgroup 메모리/Int64/Storage Image/Texture View 미구현. Half4→Float4는 M12 결과 대기 조건부 보류(장치 미지원과 드라이버 조합 결함을 구분해 구현).
- 핀 → 8103b48.

## follow-up 18 (lagfx eac6e41 — 호스트 검증만, 기기 미검증)
- 리뷰(65d2560d) 지적 수용: (1) Matrix/Reduce 진단이 같은 함수로 다른 Pipeline을 만들며 thread-local g_last_vr을 덮어쓸 수 있었음(소스 확인) → 진단 종료 후 이 빌드의 VkResult 복원. (2) arm64-pipefail-unit이 파괴된 ShaderModule 핸들로 대체 시험을 하던 수명 오류 → 파괴를 마지막 사용 이후로 이동. (3) 대체 빌드 함수가 Vulkan 활성 블록 밖에 있던 구조 → 활성/비활성 분리, 비활성은 stub. 비활성 빌드는 실제 헤더 없는 환경에서 컴파일하지 못해 pipeline_build.c 자체의 오류가 없는지만 확인(헤더 충돌은 기존 문제).
- 실제 Draw 동등성 시험 추가(tests/pipeline-fallback-draw-lavapipe.c): 정상 Pipeline과 강제 대체(unused 능력 선언 제거) Pipeline로 같은 삼각형을 그려 16x16 BGRA8 전체 픽셀이 동일함을 legacy VkRenderPass 경로와 dynamic rendering 경로 모두에서 확인(삼각형 52px / 배경 204px, 전부 clear가 아님도 검사).
- 한계: g_last_vr 복원 자체를 판별하는 호스트 시험은 만들지 못함 — 복원 줄을 제거해도 시험이 통과(lavapipe에서 이 실패에 대해 성공으로 끝나는 matrix 행이 없음). 시험은 '가드'로만 표시. 복원은 코드 읽기로만 검증. 장치 손실·OOM 개별 거부 시험도 없음. 카운터 fallback_tries는 '대체 경로 진입 + 모듈 재작성 후' 증가(재호출 횟수 아님).
- 미완료: Threadgroup 메모리, 일반 Int64, Storage Image/Linear 대체, Texture View mip/layer, 게스트 compute 연결, Pipeline -13 원인(M11a–M14 결과/번들 필요).
- 핀 → eac6e41.

## follow-up 19 (lagfx 0d6cc2e — 호스트 검증만, 기기 미검증)
- 리뷰(89dd4d7f) 수용: Pipeline Fallback 내부 검증은 종료, 새 기능으로 이동. 이번 기능 = Threadgroup 메모리 인자.
- 구현: kernel 인자 key "air.threadgroup_buffer" → Workgroup T[N] 변수, N은 SpecConstant(SpecId 3+k, 단위=요소 수, 기본 1024, OpName lagfx.tgarg.<k>.<요소 바이트>). 인덱스 GEP로만 접근 허용; 요소 타입이 32/64비트 정수·float가 아니거나, 직접 역참조·접근 타입 불일치면 번역 실패(조용히 undefined 포인터로 두지 않음).
- 시험: air2spv-threadgroup-arg-lavapipe — i32/f32 커널(scratch[lid] 저장→barrier→이웃 읽기)을 4그룹×64로 실제 실행해 CPU 모델과 전 워드 일치(길이 지정 64 / 기본값 모두), 직접 역참조 fixture는 거부. 호스트 196 통과/0 실패/1 건너뜀(시험 수는 성과로 집계하지 않음).
- 한계(명시): metadata key 철자는 Apple AIR에 대한 해석이고 실제 캡처 모듈에서 아직 못 봄; fixture는 llvm-as 손작성(불투명 포인터). helper 함수의 threadgroup 포인터 인자, 64비트 요소의 실기기 Int64 요구, 디스패처가 setThreadgroupMemoryLength를 SpecId에 넣는 연결은 미구현(게스트 compute 레코드 형식 대기). 이 기능이 S8 화면/Pipeline -13에 영향을 준다는 증거 없음.
- 핀 → 0d6cc2e.

## follow-up 20 (lagfx 7a86763 — 호스트 검증만, 기기 미검증)
- 리뷰(58dd42ec) 수용·반영: (a) SpecId를 인자 등장 순서가 아닌 Metal [[threadgroup(n)]] 인덱스(air.location_index)로 지정(SpecId = 3+n, n 0..30; 인덱스 없음/중복은 번역 거부; 스테이지 키에 loc[] 추가). (b) 선언된 요소 타입과 접근 타입이 다르거나 접근 타입이 섞이면 거부(opaque 포인터 fixture로는 접근 타입 혼합만 시험 가능; typed 포인터의 '선언≠접근' 경로는 llvm-as로 만들 수 없어 미시험). (c) 공통 compute 기반에 lagfx_cx_pipe_create_ex: SpecConstant(pSpecializationInfo) 전달, 중복 SpecId 거부, 커널의 모든 threadgroup 인자에 명시 길이가 없으면 생성 거부(기본값 1024를 조용히 쓰지 않음), 정적+동적 Workgroup 메모리 합계를 maxComputeSharedMemorySize와, workgroup 크기를 장치 한계와 대조(신규 SPIR-V reflect: lagfx_spv_reflect_threadgroup_args / _workgroup_bytes; 합계는 패딩 없는 하한값).
- 시험: 두 인자(Metal 인덱스 5·2 → SpecId 8·5) 커널을 create_ex로 실행해 CPU 모델과 일치, 길이 누락/중복/공유메모리 초과/워크그룹 초과 거부. 같은 시험을 shaderInt64 없는 장치 + i64 narrowing 모드에서도 통과(S8 조건의 호스트 모의).
- 발견: narrowing 모드에서 출력 인덱스를 i64 곱(gid*64)으로 계산한 fixture는 'i64 index that may exceed 32 bits'로 거부됨(번역기의 기존 보수적 규칙). fixture를 i32 곱 후 zext로 바꿔 통과시켰음 — 이는 우회가 아니라 Metal 컴파일러의 통상 형태(uint 산술 후 zext)를 따른 것이지만, i64 곱이 실제 AIR에 나오면 일반 Int64 lowering이 필요함 → 다음 구현 대상의 근거.
- 미완료: i64 요소 threadgroup 실행 시험 없음, helper의 threadgroup 포인터 인자, 디스패처 연결(레코드 형식 대기), Apple 실제 AIR 확인. 핀 → 7a86763.

## follow-up 21 (lagfx 9ab409d — 호스트 검증만, 기기 미검증)
- 리뷰(134fcc90) 수용·반영: threadgroup 길이 0·workgroup 크기 0 거부, 공유메모리 크기를 정렬·오버플로 반영해 계산(분석 한도 초과 시 합계 대신 거부), 부분 specialization workgroup 크기는 SPIR-V 기본값으로 판단. 해당 거부 시험 추가(길이 0 / workgroup 0). Threadgroup 반복은 여기서 중단.
- 일반 Int64 lowering 구현(src/air2spv/spv_lower_int64): i64를 {lo,hi} uvec2로 표현(메모리 배치 동일). 구현된 연산: 상수·Undef/Null, Add/Sub/Neg(carry/borrow), Mul(OpUMulExtended), Shl/Shr/Ashr(워드 교차, 양 low 6비트), 비트 연산·Not, 비교 10종, Select, Phi, Load/Store, GEP 인덱스(low word), 32↔64 변환(번역기가 내는 bool→i64 변환 포함). 거부: Div/Rem, 실수 변환, Bitcast, bit counting, Atomic64, i64 벡터, i64 SpecConstant — 일부만 lowering한 모듈은 내보내지 않음.
- narrowing이 거부되면 translate.c가 i64를 넓게 유지해 다시 번역한 뒤 lowering(원 거부 사유는 lowering까지 실패하면 보존). 기존 'narrowing 스위프' 시험: spirv-val narrowing-only 실패 0.
- 시험(lavapipe, shaderInt64 끔): int64_ops fixture(25종 결과 × 256 스레드)가 CPU uint64_t 모델과 일치 — 직접 lowering 경로와 translate_module 경로 둘 다. Threadgroup fixture는 원래의 `mul i64 gid,64` 형태로 복원, 두 모드 모두 통과. 전체 호스트 197 통과 / 0 실패 / 1 스킵.
- 한계: 실제 기기(Adreno 730) 미검증; 장치가 shaderInt64 없는 Int64 모듈을 거부하는지는 lavapipe로 확인 못 함; Div/Rem·Atomic64 미구현(스위프 기준 narrowing 거부 63건 중 대부분 잔존); i64 요소 threadgroup 실행 시험 없음. 핀 → 9ab409d.

## follow-up 22 (lagfx 1bc4416 — 호스트 검증만, 기기 미검증)
- 리뷰(f6d89225) 수용: (1) Int64 lowering의 GEP/동적 벡터 인덱스가 상위 워드를 버리던 문제 수정 — 상위 워드≠0이면 0xFFFFFFFF(범위 밖 유지)로 보냄. 구조 시험(인덱스가 Select로 보호됨) 추가. (2) 공유메모리 오버플로: 이전 보고(follow-up 21)는 오류였음 — 실제로는 검사가 없었음. 이번에 곱셈·합산·정렬 올림 모두 checked 산술(2^40 상한)로 교체, 배열 stride를 요소 정렬로 올림(vec3→16). 단 u32 길이 × 요소 크기로는 오버플로 경로를 직접 유발하기 어려워 오버플로 분기 자체는 시험하지 못함. (3) i64 입력 Load→연산→Store 시험(상위 워드 포함) 추가; 혼합 구조체·ArrayStride·Uniform·Threadgroup i64 배열은 여전히 미검증.
- narrowing 거부 63건 분류(스위프, 거부 시점의 lowering 사유): 55건이 OpVectorExtractDynamic, 1건 OpVectorInsertDynamic의 i64 인덱스 → 구현 후 거부 63→13(strict 기준; lenient 15). 잔존: Atomic64 3, i64 벡터 2, OpSwitch(251) 2, 그 외 단건(비트 연산/변환/mul-extended 등). 'narrowed' 집계는 이제 lowering 성공 포함.
- 계약 변경: narrowing 모드의 번역은 '거부 또는 Int64 capability 없는 lowering 결과'. 이에 맞춰 기존 시험 2곳 갱신(스텁 폴백 금지는 크기 비교로 유지). 호스트 197 통과/0 실패. 핀 → 1bc4416.

## follow-up 23 (lagfx 31ccea2 — 호스트 검증만, 기기 미검증)
- 리뷰(f16d9a7f) 수용: (1) 인덱스 보호를 부호확장 인식으로 개선(상위 워드 0, 또는 hi=0xFFFFFFFF+lo 최상위 비트 1인 32비트 음수는 유지; 그 외 0xFFFFFFFF). 치환이 일어난 InBounds(Ptr)AccessChain은 일반 체인으로 강등. 디바이스 생성 시 robustBufferAccess를 지원되면 활성화(이전엔 어디서도 켜지 않았음 — 이번 변경). 동적 벡터 인덱스는 같은 보호를 쓰되 범위 밖 동작은 벡터 쪽 규칙(미정의)이라 메모리 접근과 같은 안전성은 아님. (2) chain_indices_guarded가 워드 5부터 검사해 첫 인덱스(워드 4)를 빠뜨리던 버그 수정 + PtrAccessChain 변형 포함. 변이 시험(보호를 low word로 되돌림)은 이 구조 검사가 잡음. 실행 시험(2^32+i 인덱스가 요소 i에 겹치지 않음, robust on) 추가·통과했으나 구조 검사가 먼저 실패해 '실행 시험 단독 변별력'은 확인 못 함. (3) Select 조건 정확성은 실행 시험 1건(상위 워드 비0)으로만 확인, 음수 오프셋(PtrAccessChain) 실행 시험은 없음.
- 한계: 실기기 robustBufferAccess 동작/성능 영향 미확인(Adreno 730). 핀 → 31ccea2.

## follow-up 24 (lagfx e85b6f8 — 호스트 검증만, 기기 미검증)
- 리뷰(c6e1a6b8) 수용: Int64 반복 고도화는 종료. 잔여 한계 명시: 음수 오프셋은 '비트 패턴'만 보존(PtrAccessChain에서 부호 해석은 실행 시험 없음); robustBufferAccess(기본)는 Workgroup 메모리·모든 접근을 보호하지 않으며 robustBufferAccess2가 아님; 장치 전체 적용이라 S8·S26 성능 영향 미확인.
- 새 기기 로그(g7_lagfx_1795868938238, 빌드 문자열 'Nov 28 12:24'로 정확한 lagfx 커밋은 로그만으론 불명; 'cannot be narrowed or lowered' 메시지가 있어 lowering 포함 빌드): draw 1941개 중 ok 847(43.6%), no_pipeline 1089. Pipeline -13: 7건 전부 VS ade84f52…(2312B) 동일, FS 6종·color_format 44/97 모두 실패, M11a(실제 VS+stub FS)도 -13 → 원인은 VS 또는 vertex input 상태(4속성: fmt109/103/103/97, stride 48)이며 FS·캡스트립(M13 n/a)·undef(M9)·SPIR-V 1.3(M2)·Half4→Float4(M12)·레이아웃(M4b) 모두 무관. pipeline-fallback 0회(벗길 capability 없음). 결정에는 번들 pipefail_f70da3b009b3b12b(run-20261128-212858-238)가 필요.
- Storage Image 실측: storage_img_unsupported 5건, 전부 cause=usage_missing_format_unsupported, 포맷 1종(VkFormat 44 = B8G8R8A8_UNORM, 74x74). (이전 '18건' 수치는 구 로그.) 구현: BGRA8 mirror 이미지를 MUTABLE_FORMAT|EXTENDED_USAGE|STORAGE로 만들고(장치가 vkGetPhysicalDeviceImageFormatProperties2로 가능하다고 답할 때만) R8G8B8A8 STORAGE 뷰를 사용, 모든 다른 뷰는 STORAGE 없는 usage 명시. 프래그먼트 셰이더는 spv_storage_swizzle로 R/B를 바꾼 변형을 사용(바이트 순서 보존: BGRA 이미지를 네이티브로 쓴 것과 동일). 의미를 단순 RGBA8 교체로 하지 않음. 호스트(lavapipe) 시험: 셰이더 절반 + 이미지 절반(BGRA 이미지 업로드→스위즐 커널→복사 readback) 통과, 전체 198 통과/0 실패.
- 한계: 기기 미검증(Adreno 730이 이 이미지 생성을 허용하는지 실제로 답해야 함 — 거부 시 기존 경로로 복귀); 컴퓨트 단계 storage image는 게스트 compute 디스패치 미연결로 미적용; 정점 단계 storage 바인딩은 스킵(계수 why[4]); 이 변경은 디바이스 전체에 영향 없음(BGRA8 이미지 중 STORAGE가 드롭된 것만).

## follow-up 25 (lagfx d2ec3ad — 호스트 검증만, 기기 미검증)
- 리뷰(dbf9b914) 수용. 이번 기기 로그(aab87f4/31ccea2, 빌드 'Nov 28 12:32:47')는 e85b6f8 이전이라 Storage 대체 구현의 검증 자료가 아님. 이후 올라온 같은 이름의 로그 2개는 같은 실행의 더 긴 기록(12.7MB→13.3MB, 마지막 통계 동일).
- Tile Compute 22건(전부 no_storage_usage, VkFormat 44) 대응: tile 경로가 BGRA8 imageblock을 unformatted(without-format + Vulkan 1.3 VkFormatProperties3 필요, Adreno 1.1.128에서 불가) 방식으로만 처리하던 것을, st_surr 이미지에 대해 RGBA8 storage view + R/B 교환으로 처리하도록 연결(분류 BGRA8_SURR, 번역기 Rgba8 imageblock + 읽기/쓰기마다 VectorShuffle 2,1,0,3, descriptor는 lagfx_a64_res_storage_view). 새 카운터 tile.bgra8_surr_dispatches(로그 g7-gpu-tile-bgra8 줄).
- 호스트 검증: BGRA8 저장 미지원 장치를 주입(format/imagefmt backend)한 lavapipe 실행에서 CPU 모델과 바이트 일치(전체/영역 dispatch, 변형 캐시). 교환 제거 변이 시 시험 실패 확인. 기기: Adreno가 이 이미지 생성을 허용하는지, 22건이 실제로 사라지는지 미확인.
- OpSwitch(opcode 251) 거부의 원인: 64비트 switch가 아니라, 번역기의 블록 dispatch switch(32비트 인덱스, case 리터럴 1..N)의 리터럴이 64비트 상수의 id와 같으면 lowering이 64비트 피연산자로 오인. 리터럴/레이블은 피연산자에서 제외(selector만 값), OpExtInst 명령 번호도 제외. 단위 재현 시험: 수정 없이 기기와 같은 메시지('unsupported 64-bit integer operation (SPIR-V opcode 251)'), 수정 후 통과. 실제 64비트 selector는 여전히 거부. 기기 미검증.
- 정정: 처음 구현했던 64비트 selector OpSwitch lowering은 번역기가 그런 switch를 만들지 않아 도달 불가능한 코드였고(변이 시험이 잡지 못해 발견) 제거함.
- 미해결: Pipeline -13(VS ade84f52, 번들 pipefail_* 필요), 독립 compute/Information segment 153건, Mapped Resource 120건, Linear Texture, Texture View mip/layer. 핀 → d2ec3ad.

## follow-up 26 (lagfx a8cce14 — 호스트 검증만, 기기 미검증)
- 리뷰(7eefe1fb) 수용. 보완: (1) tile BGRA8 대체 부분 영역 시험에 영역 안(CPU 모델 ±1)/바깥(clear 색 정확 일치) 픽셀 비교와 resume_failed/submit_failed 검사를 추가. 이전 장부의 '전체/영역 바이트 일치'는 부분 영역에 대해서는 과장이었음(그때는 dispatch 횟수·캐시만 확인). 전체 영역 시험은 unorm8 반올림으로 ±1 허용. (2) OpExtInst 명령 번호 vs i64 id 충돌 회귀 시험 추가(수정 전 소스에서는 switch 쪽이 먼저 실패해 ExtInst 단독의 변별력은 따로 확인하지 못함).
- Linear Texture: 코드 점검 결과 pull/push, 행 pitch/offset, wgen 기반 stale 판정이 이미 있고, 최신 기기 로그에서 linear_stale=0, storage 거부 why[linear]=0 으로 실패 근거가 없음. 새로 구현할 것이 확인되지 않아 이번에는 변경하지 않음(기기에서 linear 텍스처 사용 자체의 증거도 로그에 없음).
- Mapped Resource 120건(site 0): 전부 한 종류 — 'guest surface: fourcc 34323266 refused (only BGRA / RGhA)'. 공개 자료로 이 fourcc의 형식을 확정하지 못함(추측으로 구현하지 않음). 거부 시 descriptor 헤더(크기/row/alloc/원시 워드)를 distinct 별로 1회 로그하도록 변경 → 새 APK 로그에서 형식 확정 후 구현. 이 변경 자체는 진단이며 기능이 아님.
- 미해결: 독립 compute / Information segment 153건씩(segdump_*.bin 필요), Pipeline -13(pipefail_* 필요), Texture View mip/layer. 핀 → a8cce14.

## follow-up 27 (문서 정정 + 설계, 코드 변경 없음)
- 리뷰(67198801) 수용. 정정: follow-up 26의 'fourcc 34323266 형식을 공개 자료로 확정하지 못함'은 틀림. 0x34323266을 상위 바이트부터 읽으면 '422f' = kCVPixelFormatType_422YpCbCr8BiPlanarFullRange(8비트 YCbCr 4:2:2 2-plane full range). 로그의 'f224'는 리틀엔디안 바이트 순서 읽기였음. 형식은 확정, 미확정은 게스트 descriptor의 plane별 offset/pitch 위치뿐.
- 근거 있는 설계(구현 전): 같은 로그에 게스트 컴포지터 셰이더의 ycbcr_to_rgb 헬퍼와 ColorFillYCbCr류 plane_y/plane_uv 다중 렌더타깃 출력이 있음 → 게스트가 YCbCr<->RGB 변환을 셰이더에서 직접 하고 plane을 각각 별도 텍스처(Y=R8, CbCr=RG8, 가로 절반)로 다룰 가능성이 큼. 그렇다면 Vulkan YCbCr Conversion은 불필요하고, 422f surface를 plane별 R8 / RG8 기기 이미지 2장 + plane별 guest page 범위 업/다운로드로 처리하는 별도 경로가 맞음(BGRA/RGhA 분기에 bpp=2를 넣는 방식은 폐기). Vulkan 쪽 VK_KHR_sampler_ycbcr_conversion 확장은 기기 로그에 노출되어 있으나 G8_B8R8_2PLANE_422 샘플링 지원 여부는 미확인. 구현에는 descriptor의 plane offset/pitch 필요 → 새 APK 로그의 헤더 워드 기록으로 확보.
- Linear Texture: '기존 구현 존재, 기기 실행 미검증'으로 분류(완료 아님; linear_stale=0은 경로가 호출되지 않았을 가능성과 구분 불가).
- Texture View mip/layer: 코드 점검 결과 descriptor의 mip chain / array layer를 샘플 view로 쓰는 경로와 호스트 시험(arm64-exec-texview-unit)은 있음(g7-texview). 게스트가 만드는 '텍스처 view 객체'(타입 7, 8(linear 별칭), 0x1b)는 census O05 기준 0건 관측, obj_unsupported=0 이라 필요성 증거가 없고 레코드 형식도 코드/문서에 없어 추측 구현하지 않음. 기기에서 view 객체가 나타나면 그때 착수.
- 이번 단계는 신규 GPU 기능 구현으로 집계하지 않음. 독립 compute/Information segment/Pipeline -13은 각 자료(segdump_*.bin, pipefail_*) 대기이며 별도 관리.

## follow-up 28 (lagfx 403840f — 호스트 검증만, 기기 미검증, 아직 게스트 경로에 연결되지 않음)
- 리뷰(c6c973ef) 수용. 실제 코드: src/vulkan/planar422.{h,c} 신규 — 422f(2-plane 4:2:2) surface를 R8(Y) + R8G8(CbCr, 폭 ceil(w/2)) 기기 이미지 2장으로 미러. plane별 offset/pitch/크기는 입력(lagfx_p422_layout_t), 게스트 메모리는 오프셋 콜백이라 descriptor 해석부를 나중에 붙이면 됨. 함수: layout_check(홀수 폭, pitch, 경계(overflow 검사), plane 겹침), xfer_plane(행 단위 payload만; padding/간격은 읽지도 쓰지도 않음), create/free, upload(plane 지정, dirty 해제), download(dirty plane만, 실패 시 dirty 유지), mark_gpu_written, fill(GPU 쓰기 대용), remap(같은 크기: 레이아웃만 교체 / 다른 크기: 이미지 재생성 / 거부 시 이전 상태 유지).
- 호스트 검증(lavapipe, tests/planar422-unit.c): 라운드트립 바이트 일치(홀수 폭 7), plane 독립(Y만 업로드해도 CbCr 유지), dirty 게이팅, CbCr 0/255 인터리브, 재매핑 후 새 offset/pitch로 write-back, 재크기, 거부된 remap 후 상태 유지, 실패한 write-back의 dirty 유지. 변이 2종(dirty 검사 제거, padding 1바이트 덮어쓰기)이 모두 시험을 실패시킴.
- 미연결/미확인: 게스트 descriptor의 plane 필드, mapped texture(type 11) 경로 연결, 'plane별 텍스처로 쓰는가' 여부, Adreno의 R8/R8G8 지원(코드는 sampled+transfer 미지원 시 생성 거부로 안전하게 빠짐), storage 지원은 plane별로 보고만 함. 이번 항목은 '모듈 구현 완료, 게스트 연결 미완료'로 집계.
- Texture View mip/layer: 기존 texview 시험은 전체 mip chain/전체 layer 샘플링의 픽셀 검증까지만 있고, base mip / level count / base layer / layer count가 다른 부분 view의 픽셀 검증은 아직 없음(미착수, 정직하게 미완료). Linear Texture 회귀 시험도 미착수.

## follow-up 29 (lagfx 8b11eb1 — 새 기기 로그 분석(빌드 a8cce14) + 진단 코드 + 호스트 시험; 화면 개선 아님)
- 리뷰(6c0f8a95) 수용: 우선순위를 '검은 화면 제거'로 전환. 이번 로그(g7_lagfx_1795874047209, lagfx a8cce14)가 대체 경로/OpSwitch 수정이 들어간 첫 기기 로그.
- 기기에서 확인된 것: storage_img_unsupported 24→0, Tile 파이프라인 6개 failed=0, resume_failed=0, vk_submit_failed=0, 디스플레이 swap 223회 모두 게스트 write-back(written_back=223, unwritten=0).
- 화면을 막는 지점(로그 사실): draws=1116 실행 / draws_skipped=1901, 전부 no_pipeline(build 실패). pipeline built=39, build_failed=17. 실패 (VS,FS) 8쌍 중 6쌍이 같은 VS ade84f52…(2312B, 정점 속성 4개 stride 48), 그중 5쌍이 color_format=97(RGBA16F = 디스플레이 표면과 같은 형식). 이 VS는 실패 상태에서 가짜 FS와 조합해도 실패(M11a) → FS가 아니라 VS 또는 정점 입력/렌더 상태 쪽. M12(half4→float4)·OpUndef 변형도 실패. 원인은 미확정.
- 최종 표면: 1920x1080 RGBA16F의 write-back 검증 해시가 swap 0/2/100/221에서 동일(6b01942564bcb383), swap 161/205에서만 달라지고 그때 거의 모든 픽셀(≈2.07M/2.07M)이 음수 half. 표본 6개뿐이며 이 해시가 무엇의 해시인지(순색 후보 3종과 불일치)는 미확인.
- 기각한 가설: half 정점 입력으로 인한 storageInputOutput16 필요(io16은 기기에서 missing). 번역기는 이미 half 인터페이스를 32비트로 선언하므로 근거 약함 — 실제 SPIR-V 없이는 판정 불가.
- 진단 코드(실제 구현이 아님, 호스트 검증): 실패한 VS/FS SPIR-V 전체를 로그에 'pipeline-build-fail-spv:' hex 줄로 남김(해시별 1회, ≤40000B, 12모듈). scripts/spv-from-log.py로 .spv 복원. arm64-pipefail-unit이 바이트 일치·중복 없음을 검증, 일부러 마지막 줄을 빼면 시험 실패.
- 호스트 구현/검증: lagfx_a64_res_make_sub_view(부분 mip/layer view, 범위·타입 검증, 부모 이미지 별칭, 호출자 소유). arm64-exec-texview-unit이 실제 draw 경로로 4개 범위의 픽셀을 CPU 모델과 대조, 부모 갱신은 범위 안에서만 보임, view 해제 후 부모 정상, 11개 잘못된 범위 거부. baseMip를 0으로 바꾼 변형은 시험 실패. 게스트 경로(texture-view 객체 7/8/0x1b)에는 연결되지 않음 — 기기 효과 없음.
- 미착수: Linear Texture 회귀 시험, 독립 compute 공통 계층.

## follow-up 30 (lagfx 86c41fe — 리뷰 badee708 대조 검증 + 진단 필드 1개; 화면 개선 없음)
- 리뷰 수치 대조(로그 f19ff1fb 직접 확인): AIR 쌍 vs=43d3b13b/fs=4cd952bb의 no_pipeline = 1115건(전체 실패 1901의 58.65%), RT 2184x1344 fmt=97 — 일치. 다만 이 vs/fs는 게스트 셰이더(AIR) 해시이고 pipeline-build-fail 줄의 해시는 SPIR-V 해시라서, 두 쌍이 같은 pipeline이라는 것은 로그만으로 증명되지 않음(큰 FS 512968B 쌍 704550c5/378cd59c와의 대응은 추정). 그래서 실패 줄에 air[vs= fs=]를 추가(진단, 호스트 시험).
- GPU 이미지 읽기(g7-gpu-image): swap 8~128에서 nonblack 344~345px(0.0166%), bbox (0,0)-(20,20), 그중 332px이 밝기>=0.25(최대 1.0), 알파는 전 픽셀 비영. 즉 나머지는 불투명 검정. 작은 영역에는 실제 밝은 내용이 있음(swap 1~2는 bbox (19,15)-(42,52)). 합성 draw 누락과 일치하나 인과는 미증명.
- swap 정체: swap 223에서 약 150s 이후 멈춤. cboot 로그의 vCPU 실행 블록 증가율이 180s 전후로 약 16k/s → 약 1.5k/s로 급감하고 GPU 명령도 더 오지 않음(last_cmd_age 87s). 제출 실패/대기 실패/cq_pending 모두 0 → Vulkan 대기가 원인이 아님. 게스트가 유휴(정적 화면 또는 무언가를 기다림)일 가능성과 멈춤 가능성을 로그로 구분하지 못함. 메모리 압박(rss≈2.5GB, swap 435MiB, majflt 증가)은 180s 이후 증가분이 일정(+4053/30s)이라 정체의 직접 원인으로는 보지 않음.
- 422f: descriptor 512x512 row=512 alloc=524288 = Y(262144)+CbCr(262144) — plane 연속 배치 가설과 크기만 일치. plane offset은 확정 아님. 게스트가 plane을 다중 렌더타깃 출력으로 쓰므로 단일 텍스처 샘플이 아니라 렌더 대상일 가능성이 커서 연결 설계가 큼 — 미착수.
- 해결 불가 사유: 실패한 VS/FS의 SPIR-V(pipefail_* 번들)가 없어 Pipeline -13 원인 수정안을 만들지 못함. 이번 코드 변경은 진단뿐이며 완료 실적으로 집계하지 않음.

## follow-up 31 (Henge — 분석 번들 ZIP 내보내기 버튼; Java 로직만 호스트 검증, APK/UI 미검증)
- 요청 수용: 로그 내보내기처럼 g7_aircapture 실행 폴더(pipefail_*, segdump_*, 기타)와 같은 실행의 g7_lagfx_/g7_cboot_ 로그를 ZIP 하나로 내보내는 버튼(G7ExecActivity '분석 번들 ZIP 내보내기'). 공유/파일로 저장 선택, 최신·이전 실행 선택, 실행 중에는 막음.
- ZIP은 파일별 스트리밍(전체를 메모리에 올리지 않음), 이미 있는 ZIP은 덮어쓰지 않음(CREATE_NEW), 실패 시 반쯤 쓴 ZIP 삭제, export-info.txt에 실행 ID·개수·로그 이름·커밋·기기 기록. SPIR-V 40000B 로그 제한과 무관하게 pipefail_* 파일 원본이 들어감.
- 호스트 검증: tests/java/G7AirCaptureExportTest 12항목 통과(개수 규칙, 로그 시간 매칭, 원본 불변, 이름 규칙). 전체 tools/g7-exec-launcher-test.sh 통과.
- 미검증: G7ExecActivity의 UI 연결(안드로이드 SDK 없이 컴파일 불가), 실제 APK 빌드, 기기 동작. xlatereject_* 폴더는 기존 폴더 규칙(기타 파일)으로 들어가지만 별도 집계는 하지 않음.
- 이후 방향(리뷰 8c10ec31/ece7c42d 수용): S8 Qualcomm 전용 호환 개발은 Turnip 시험 결과가 나올 때까지 보류. 다음 단계는 Turnip 선택 APK.

## follow-up 32 (Henge — Turnip 소스 빌드 CI; 리뷰 ece7c42d/8c10ec31 수용 — 아직 APK에 연결 안 됨, 기기 미검증)
- 방향 전환 수용: S8 Qualcomm 전용 호환 개발(Pipeline -13, 422f, texview, linear)은 Turnip 시험 결과가 나올 때까지 보류. 기존 코드는 유지.
- 한 일: .github/workflows/android-turnip-build.yml — Mesa mesa-26.0.0(c10cba7e)을 NDK r27c/API34로 소스에서 빌드(-Dvulkan-drivers=freedreno -Dfreedreno-kmds=kgsl -Dandroid-stub=true). 서드파티 선빌드는 받지 않음. 3번 만에 성공(meson>=1.4 필요, NDK clang의 C++11 narrowing 오류 때문에 -Wno-c++11-narrowing 추가).
- 결과(CI 로그 사실): libvulkan_freedreno.so 14,791,048 B, sha256 a5a73b31…749e, NEEDED = libcutils, libhardware, liblog, libnativewindow, libsync, libm, libz, libdl, libc. vk_icdGetInstanceProcAddr는 export하지 않음(안드로이드 HAL 방식 — libadrenotools 경로 필요).
- 알게 된 제약(libadrenotools 헤더 확인): ① 훅 라이브러리를 nativeLibraryDir에 두어야 하고 useLegacyPackaging=true 필요 ② 커스텀 드라이버는 앱 내부 files 경로(sdcard 불가)에 둬야 함 ③ adrenotools_open_libvulkan은 '새 libvulkan 핸들'을 돌려주므로, 현재처럼 libvulkan을 정적 링크한 runner는 그대로는 Turnip을 쓰지 못함 — 핸들에서 dlsym으로 vk* 함수를 받는 점프 스텁(또는 함수 테이블)이 필요 ④ Turnip의 gen7(Adreno 730) 지원은 성숙하나 이 빌드가 S8에서 실제로 뜨는지는 미확인.
- 미완료(다음 단계): libadrenotools를 NDK로 빌드해 runner에 연결, 드라이버 선택 UI(기본/Turnip/자동), Vulkan 버전·확장·driverName 기록, 실패 시 기본 드라이버로 되돌리기, APK 패키징(.so 14.8MB 포함). 호스트에서 검증할 수 없는 부분이 대부분이라 APK 로그로 확인해야 함.

## follow-up 33 (Henge d0ae2df — Turnip 선택 runner + APK 포함; CI 빌드·링크·정적검사만 통과, 기기 미검증)
- 리뷰 f674b2f6 수용. 정정: NDK -lvulkan은 동적 링크가 맞음. 문제는 LAGFX가 vk* 심볼에 직접 연결돼 있어 별도로 연 드라이버 함수로 자동 전환되지 않는 점.
- 방식: Volk 대신 tools/gen-vk-stubs.py가 정적 라이브러리가 import하는 vk* 105개(nm -u)를 읽어 arm64 점프 스텁(adrp/ldr/br, 인자 무관)과 이름표를 자동 생성. host/vk_turnip.c가 libadrenotools(adrenotools_open_libvulkan, 핀 8fae8ce)로 libvulkan_freedreno.so(Mesa 26.0.0 소스 빌드)를 열어 dlsym으로 표를 채움. Turnip runner는 libvulkan을 링크하지 않아(NEEDED: liblog, libadrenotools, libm, libdl, libc) 스텁이 빠진 함수가 있으면 링크 오류가 남. 이번 라이브러리는 확장 함수를 직접 import하지 않음(105개 모두 core).
- 별도 바이너리 libg7cloneboot_tu.so(기존 libg7cloneboot.so·S26 경로 무변경). 시작 대화상자 'Vulkan 드라이버: Mesa Turnip' 체크(기본 꺼짐, 기억 안 함). Turnip 로드·probe 실패 시 RESULT: FAILED, TURNIP INIT FAILED로 VM을 시작하지 않고 시스템 드라이버로 바꾸지 않음. 필요한 파일(드라이버, libadrenotools, 훅 라이브러리)이 없으면 앱이 시작 전에 거부.
- 기록(runner 표준출력 'g7-turnip:' 줄): 로드된 진입점 수, 장치 이름/apiVersion/driverVersion, driverName·driverID·driverInfo, subgroup, shaderInt64·Float16·Int8·dynamicRendering·dynamicRenderingLocalRead·synchronization2, B8G8R8A8/R8/R8G8/RGBA16F 포맷 지원, 주요 확장 유무.
- CI(런 46155678675) 성공: libadrenotools+훅 4종 빌드, 스텁 105개, 안전 검사 사본(libadrenotools.so만 추가 허용) 통과, APK 빌드·검사 통과. APK sha256 4867490935a40afd83159319e441f2b76dae54995a98dd5c237421fafabe58e1(Henge d0ae2df, lagfx 86c41fe). Java 시험 전체 통과.
- 리뷰 6c69ca6a 반영: 확장 함수는 vkGet*ProcAddr 스텁을 거쳐 Turnip 로더가 돌려주는 주소를 쓰므로 "core 105개라 확장 문제 없음"은 부정확했음(실제 반환 주소는 기기에서 확인 필요). probe는 이제 driverID==MESA_TURNIP(18)일 때만 성공, 아니면 "NOT the Turnip driver"로 실패. nativeLibraryDir 직접 로드는 files 경로와 달라 기기 시험 필요. 기존 Pipeline 재현 도구(libg7pipelinerepro)는 Turnip에 연결하지 않음.
- 미검증: S8에서 Turnip이 실제로 뜨는지(adrenotools 훅이 이 기기·Android 버전에서 동작하는지, KGSL ioctl 허용 여부), 확장 목록, Pipeline -13 변화, 화면. 문서에 쓴 사실은 모두 로드 성공 이후의 기기 로그로 확인해야 함.

## follow-up 34 (Henge — 첫 Turnip 기기 시험 결과: 링크 오류, 수정 반영; 아직 재시험 전)
- 기기 로그 g7_cboot_1795877570837(빌드 d0ae2df, vk_driver=turnip): `CANNOT LINK EXECUTABLE ... libg7cloneboot_tu.so: library "libadrenotools.so" not found: needed by main executable`, 종료 코드 1. Turnip 로드 이전 단계에서 실행 파일 링크가 실패 — S8 Turnip 동작 여부와는 아직 무관한 결과. CI는 링크만 확인했고 실행 시 라이브러리 검색 경로는 확인하지 못했음.
- 원인: exec로 시작한 프로세스는 앱 nativeLibraryDir를 라이브러리 검색 경로로 쓰지 않음. 수정: 런너를 -Wl,-rpath,$ORIGIN으로 링크 + Turnip 런너 실행 시 LD_LIBRARY_PATH=런너 폴더(둘 다, 어느 쪽이 먹는지 기기에서 확인).
- 같은 시험의 부수 확인: 기존 시스템 드라이버 로그(g7_lagfx_1795874047209)가 다시 올라왔으나 이전과 동일한 파일.

## follow-up 35 (기기 로그 g7_cboot_1795878563933 / g7_lagfx_1795878563934, 빌드 eb20749, vk_driver=turnip — S8에서 Turnip 실제 구동)
- 로드 확인(로그 사실): 105/105 진입점 해석, 장치 'Turnip Adreno (TM) 730' api=1.4.335, driverName 'turnip Mesa driver', driverID=18(IS_MESA_TURNIP=1), driverInfo 'Mesa 26.0.0 (git-c10cba7efa)', 확장 144개. 기능: shaderInt64=1, Float16=1, Int8=1, dynamicRendering=1, dynamicRenderingLocalRead=1(기능 구조체), synchronization2=1, 포맷 44/9/16/97 모두 storage·sampled·color_att=1(BGRA8 storage 지원). 단, 확장 목록의 VK_KHR_dynamic_rendering_local_read=0으로 찍힘(기능 구조체와 불일치 — 확인 필요).
- 실행 결과: runner 정상 종료(시간 제한 180s, 디스크 쓰기 거부 0). pipeline-build-fail 0건(이전 17건). 그러나 draws 8229 중 ok 5506(66.9%), no_pipeline 2723. 이전 실행은 draws 3017 중 ok 1116(37%)로 실행 길이가 달라 직접 비교는 불가.
- 남은 no_pipeline: pso218/219(AIR vs=43d3b13b fs=4cd952bb) 1424+341, pso221/222(fs=30c631b5) 38+10, none_set 119. 이 4개 pso는 '빌드 실패'가 아니라 LAGFX 자체 거부로 보임: 로그에 `pipeline-build: vertex input location 0 ... source buffer -1 offset 0: source offset unknown while other inputs have one (the descriptor decoded 2 attributes); pipeline not built` 4건(pso 4개와 개수 일치, 시각 대응은 추정). 즉 드라이버가 아닌 공통 LAGFX 문제 후보.
- 화면: swap 1784회(이전 223회), 약 150s 정체 없음. 그러나 1920x1080 RGBA16F 이미지는 여전히 거의 검정(nonblack 1324~1326px, bbox 0..40), write-back 해시 6b01942564bcb383이 Qualcomm 실행과 동일. 새로 swap 1416 근처에서 3840x2160 표면 write-back이 나타남(해시 0f7752776a1bc383) — g7-gpu-image는 mapping=5(1920x1080)만 읽으므로 이 4K 표면의 내용은 아직 보지 못함.
- 판정 제한: 화면 개선은 확인되지 않음. 'Turnip이 S8에서 뜬다 / 기능이 모두 켜진다 / 빌드 실패가 사라졌다'까지만 확인.

## follow-up 36 (lagfx 0ab5cd3 — Local Read를 Vulkan 1.4 core 기준으로 활성화; 호스트 시험 통과, 기기 미검증)
- 리뷰 0f999d00 수용. 로그 확인: g7-gpu-feat local_read_enabled=0 dynamicRenderingLocalRead=1(core1.4=1 ext=0), 확장 목록에 VK_KHR_dynamic_rendering_local_read 없음, fbfetch 11개 no_local_read.
- 원인(소스 확인, src/vulkan/instance.c): 활성화 조건이 'ext_lr(확장 이름 존재) && 기능=1'이라 core 1.4 장치(Turnip)에서는 기능이 1이어도 꺼졌음. 수정: '(ext_lr || lr_core) && 기능=1'. 같은 feature 구조체(1000232000)를 한 번만 연결하고, 확장 이름은 장치가 목록에 둘 때만 요청.
- 한계: 인스턴스 apiVersion은 1.3으로 유지(변경 안 함). LAGFX는 새 local-read 명령을 이름으로 호출하지 않지만, Turnip이 인스턴스 1.3에서 이 기능을 실제로 받아 fbfetch 파이프라인이 만들어지는지는 기기 로그로만 확인 가능. 호스트(lavapipe)는 확장 경로라 이 core 분기를 실행하지 않음 — 새 분기의 호스트 검증 없음. 전체 스위트 200 통과/0 실패/1 skip.
- 이 APK의 다른 변경 없음(S26·Qualcomm runner 무변경, 다른 기능 추가 안 함).

## follow-up 37 (S26 Ultra에서 Turnip 시험: 장치 0개 — 사용자 확인으로 기기 확정)
- 로그 g7_cboot_1795880632464(빌드 09342f5, sdk 37, clone-003, vk_driver=turnip)는 S26 Ultra(Adreno 840)에서의 실행. 드라이버 로드·105/105 해석은 성공, 'physical devices: 0', probe -2, runner가 TURNIP PROBE FAILED로 VM 시작 없이 종료(코드 3). 기본 드라이버로 대체하지 않음(설계대로).
- 해석(제한적): Mesa 26.0.0 Turnip(gen8, KGSL)이 이 기기에서 장치를 만들지 못함. 원인(KGSL ioctl 차단/gen8 미지원/훅)은 로그에 없어 미확정. 이전 조사(oss-turnip-validation.md)의 '8xx+KGSL 미검증'과 일치.
- 결론: S26은 기존 시스템 드라이버 경로 유지, Turnip은 S8 전용 시험. 0개 원인 진단(열거 반환값, /dev/kgsl-3d0 접근 errno)은 추가하지 않음(지시 대기).

## follow-up 38 (Henge — S26용 A8xx Turnip 후보 + 드라이버 3택 메뉴 + 0개 진단; CI 빌드만, S26 미검증)
- 리뷰 48bef2ee 수용(S26 장치 0개는 Mesa 26.0.0이 Adreno 840을 만들지 못한 결과로 보임; KGSL 접근/GPU ID 중 무엇인지는 아직 미확정).
- 소스 확인 한계: Mesa gitlab은 이 환경에서 차단. 대신 Banners-Turnip 레시피 저장소(핀 275e2d56)를 읽음 — Mesa main 커밋 674c54fd(mesa_hash.txt) 위에 patches/a8xx_gen8.patch(A840/A830 등 GPU ID 항목 포함)와 a825_entry/a8xx_shared_mem/a8xx_no_double_threadsize 스크립트를 적용하는 방식. 이 patch가 840을 올바르게 다루는지는 소스 읽기가 아니라 기기 로그로 확인해야 함.
- CI(android-turnip-a8xx-build.yml, 런 46161897792 성공): 위 레시피를 핀된 커밋으로 실행해 libvulkan_freedreno_a8.so 12,349,016 B, sha256 9d145f7f…55e3 생성. 레시피 파일은 저장소에 복사·배포하지 않고 빌드 도구로만 사용(라이선스 GPL-3 스크립트, 산출물은 Mesa 기반). 실험용, 빌드 성공은 동작을 뜻하지 않음.
- 앱: 시작 대화상자 'Vulkan 드라이버'를 3택(Qualcomm 기본 / Mesa Turnip 26.0.0 / Mesa Turnip A8xx 실험)으로 변경. 선택은 기억하지 않음, 기본 Qualcomm. Turnip 선택 시 파일이 없거나 로드 실패면 시작하지 않고 기본으로 바꾸지 않음. runner는 환경변수 G7_TURNIP_DRIVER를 고정 목록 두 이름과만 대조해 받음. S26 기존 runner·S8 26.0.0 드라이버는 그대로.
- 진단 추가: 장치 0개일 때 vkEnumeratePhysicalDevices 개수와 /dev/kgsl-3d0, /dev/kgsl open 결과(ok 또는 errno 문구)를 'g7-turnip:' 줄로 남김.
- 미검증: A8xx 드라이버가 S26에서 장치를 만드는지, 3택 UI의 실제 동작(Java 테스트와 CI 컴파일까지만).

## 후속 39 — IPSW 병렬 다운로드를 앱 UI에 연결 (af799115)
- 이미 구현·테스트된 병렬 Range 엔진(host/ipsw_dl.c, `--parallel 1|2|4|8`)을 앱에서 쓸 수 있게 연결. 엔진 자체는 변경 없음.
- IpswDownload: `setParallel(n)`, `--full` 실행에만 `--parallel N` 전달(허용값 외에는 1).
- 다운로드 대화상자: 연결 수 선택(1/2/4/8), 기본 4 미리 선택, 사용자가 변경 가능.
- 진행 표시: `dl: SPEED <B/s> conns=<n> allowed=<n>` 줄을 파싱해 사용 중/허용 연결 수와 순간 속도를 표시, 평균 속도·이동평균·ETA(평균 기준/이동평균 기준) 표시. THROTTLE(429/503 감소)·PARALLEL·TIME 줄은 로그에 그대로 남김.
- 주의: 병렬 중 PROGRESS는 "수신한 바이트"(연속 확정 아님). 화면 문구를 '수신 기준, 확정 아님'으로 표기. 연속 확정량은 종료 시 마지막 PROGRESS/STATUS에서만 나옴. 재개·SHA-256 검증은 엔진 그대로.
- 검증: tools/ipswdl-test.sh 통과(엔진). Java UI는 CI gradle 컴파일까지만. 1/2/4/8 속도 비교는 기기 실행 필요 — 미검증.

## 후속 40 — 검토 af 후속: IPSW 표시 보완 + S8 정체 재분류 (66bb)
- IPSW: 속도 단위를 MiB/s로 수정(두 곳), 평균 속도 기준을 시작 오프셋(have)으로 변경(첫 PROGRESS 값 사용 제거), android/** · host/ipsw_dl.c · tests/ipsw_dl_tool.c 변경 시 APK 워크플로 자동 실행.
- S8 정체 재분류(로그 직접 확인): "게스트가 느림"이 아님. exec #11(자원 8개; fbfetch draw가 이 exec에 있었는지는 로그 스냅샷 간격 때문에 확정 못 함 — 직전 스냅샷 draws=4, 이후 5)의 fence가 2초 대기 후 180초 내내 신호되지 않음 → ch1 rp 0x338 고정, ch4 barrier 40000회 보류 후 2회 통과(submitted 0xb00은 이 pending exec 때문에 전진 못 함). 즉 barrier 시간 초과는 원인이 아니라 결과.
- 원인 미확정: GPU 정지인지 신호 누락인지 로그만으로 구분 못 함(device lost 없음). 추가: exec가 대기 후에도 미완료일 때 draws/fetch_draws/마지막 pipeline ref/타깃 크기·샘플 수를 'g7-gpu-pending:' WARN으로 기록(lagfx 3e364a45464ae1c7cb405cc3cda8ef8eb183f154).
- 보류: LAGFX_GPU_HARD_TIMEOUT_MS 기본 off 유지(FAULT 전환은 이후 exec를 모두 거부하므로 근거 없이 켜지 않음).
- 미검증: 새 진단 줄은 기기 실행 필요. Vertex Input offset unknown, 4K 읽기, 단계별 픽셀 비교는 이번 변경에 포함하지 않음.

## 후속 41 — 실행 시간 5분·10분 추가, S26 A8xx Turnip 첫 결과
- 실행 시간 선택지 {3분, 5분, 10분, 15분, 30분, 1시간, 제한 없음}. 선택값은 기존과 같은 경로(RUN_SECONDS_CHOICES 인덱스 → --seconds)로 Runner 제한에 반영. 기본 선택은 두 대화상자 모두 유지(복제본 부팅 3분, 다른 대화상자 15분 — 인덱스 대신 값으로 찾음). 3택 드라이버 설정과 무관하게 동일 적용.
- S26(Adreno 840) + libvulkan_freedreno_a8.so: 장치 1개 인식(name 'Adreno (TM) 840', api 1.4.368, driverID 18, Mesa 27.0.0-devel git 674c54fd), KHR_dynamic_rendering_local_read ext=1 core=1, Local Read 활성. 105개 진입점 해석 성공.
- 실행 결과: draw 185 중 23 ok, 162는 no_target. execs 51 중 submit_failed 39. 원인: exec #12가 fence 2초 대기 초과(vk wait timeout) 후 VK_ERROR_DEVICE_LOST(로그 20563행) → 이후 모든 제출 -4로 실패. 화면 쪽은 surface_resolved=3, gpu_content=3, written_back=2까지는 진행.
- 해석: S8(fence 미신호 정체)과 S26(DEVICE_LOST)은 모두 '여러 번 정상 실행 후 자원이 많은 exec에서 GPU 정지' 형태. 같은 원인이라고는 아직 말할 수 없음. dummy_vb 경고는 마지막 draw마다가 아니라 한 번만 찍히므로 구별 요인으로 쓰지 않음(검토 후 철회). 새 진단(g7-gpu-pending)은 이번 로그의 APK(a807d4b)에 없어서 두 로그 모두 draws/fetch_draws 정보가 없음.
- 미검증: 5/10분 메뉴의 실제 동작(Java 로직 테스트·CI 컴파일까지).

## 후속 42 — GPU 로그 공유를 '가장 최신 파일'에서 '이 실행이 가리키는 파일'로 (66bb 검토)
- 확인: 올려주신 두 쌍은 각각 일관됨(S8: g7_cboot_1795881659671/g7_lagfx_1795881659672, PID 6257, Adreno 730, Mesa 26.0.0 / S26: 1795916675996 둘 다, PID 13638, Adreno 840, Mesa 27.0.0-devel). 이번 현상(S26 콘솔 vs S8 파일)을 일으킨 앱 결함은 로그에서 확인되지 않음 — 서로 다른 실행의 파일이 섞였을 가능성이 가장 큼. 어느 쪽인지 단정하지 않음.
- 구조 결함(실재): `lagfx(GPU) 로그 공유` 버튼이 newestLagfxLog()(파일명 정렬 마지막)를 공유 → 현재 실행과 무관. 부팅 로그와 GPU 로그 시각이 따로 만들어져(예: …671 vs …672) 이름만으로 짝을 맞출 수 없음.
- 수정: 실행 로그 머리에 `g7-lagfx-log: <파일명>`(LAGFX_LOG_FILE로 넘긴 이름)을 기록. 공유 버튼은 최신 실행 로그의 이 줄이 가리키는 파일만 공유. 없거나 비었거나 줄이 없으면(이전 실행·GPU 로그 없는 러너) 다른 로그로 대신하지 않고 사유를 표시. 공유 직전 상태 칸에 실행 로그 이름·시각·기기 모델·설정(드라이버 포함)·옵션·GPU 로그 이름/크기 표시.
- 시험(JVM): 로그 없음 / 이 실행의 GPU 로그 없음(더 오래된 파일 대체 안 함) / 더 새로운 무관 파일이 있어도 지정 파일 반환 / 헤더 없는 이전 실행 거부 / GPU 로그 없는 러너 거부 — 모두 통과.
- 범위 밖으로 남김: 공통 Run ID 도입, Runner PID·GPU·커밋의 확인 화면(대화상자), ZIP/AIR 내보내기(이미 run-info로 실행 짝을 맞추는 구조 — 이번에 바꾸지 않음), 앱 강제 종료 후 시험. 앱 재시작 후에도 파일의 헤더를 읽으므로 동작해야 하나 기기에서 확인 못 함. 기존 로그 삭제·덮어쓰기 없음.

## 후속 43 — S26 A8xx Device Lost 분석 (66bb, 8ff1a4b9 검토)
- 두 기기 로그를 나란히 보니 공통 패턴: S8(26.0.0)은 pipe_build 34,217 ms(로그 18896행), S26(A8xx)은 26,027 ms(19266행) — 둘 다 첫 6개 빌드 중 하나가 수십 초 걸린 직후, 그 다음 exec의 fence가 2초 안에 신호되지 않음(S8: 이후 180초 미신호, S26: 55.7초에 VK_ERROR_DEVICE_LOST). 같은 원인이라고 단정하진 않음(상관만 확인).
- 후속 오류 구분: S26의 draw 생략 162, submit_failed 39, no_target 267은 DEVICE_LOST(20563행) 이후 연쇄로 보고 개별 과제로 세우지 않음.
- dummy_vb 경고: 로그에는 draw마다가 아니라 한 번(S8) / 두 번(S26)만 찍히고, arm64 경로는 정점 버퍼를 디스크립터로 읽어 이 바인딩이 무해할 수 있음. 정점 입력이 있는 파이프라인에서 실제로 쓰였는지는 확인 못 함 → 원인으로 지목하지 않음(P1 검토 항목으로만 유지).
- 추가한 진단(lagfx 71cff041e1a9b83ce791245466d977e328cf959f): 1초 이상 걸린 파이프라인 빌드를 'g7-pipe-slow:'로 기록(소요 ms, 성공 여부·변형, pipe_ref, 프레임버퍼 페치 여부, 바인딩 수, 컬러 슬롯 수). 앞서 넣은 'g7-gpu-pending:'(draw 수·fetch draw·마지막 pipeline·타깃)와 함께 다음 기기 실행에서 정지한 exec와 느린 빌드가 같은 파이프라인인지 확인 가능.
- 하지 않은 것: 타임아웃 연장, 오류 무시, 하드 타임아웃 기본 변경, Qualcomm/S8 경로 변경.
- 미검증: 두 진단은 기기 실행 필요. 26초 빌드가 드라이버 컴파일인지(HOLD_PIPE_BUILD는 lagfx_pipeline_build 전체를 잼) 셰이더 크기 때문인지는 이번 로그만으로 모름.

## 후속 44 — 로그 연결 보완(9d1883aa)과 -13 검증 보류(6d8317de)
- 지적 수용: lastLagfxLogName은 전역이라, LAGFX_LOG_FILE을 받지 않는 러너(lagfxEnv가 --shm 없이 일찍 반환)로 다음 실행을 하면 이전 이름이 헤더에 남을 수 있었음 → 실재 결함. lagfxEnv 맨 앞에서 매번 초기화하도록 수정(Run 객체 필드화는 하지 않음: 한 번에 하나의 실행만 허용(hasLive)되고 시작 직후 감시 스레드가 읽음. 설계상 Run 필드가 더 안전하다는 의견은 유지 과제).
- JVM 추가 시험(통과): lagfxEnv 이름 생성·LAGFX_LOG_FILE 일치, 다음 실행의 이름 초기화, 빈 GPU 로그 거부, 패턴 밖 경로 이름(../../evil.txt) 거부, 300초·600초가 --seconds로 러너 명령줄에 도달, 선택지 목록과 기본값(RUN_SECONDS=900) 유지. 앞선 5개 시험은 이 환경에서 직접 실행해 통과를 확인함(검토 측이 직접 실행한 것은 아님).
- 남음: 앱 강제 종료·재시작 후 공유, ZIP/AIR 내보내기의 실행 일치(이번 범위 밖), 원본 직접 부팅의 300/600초 전달(복제본 시작 경로로만 시험; 직접 시작은 같은 값을 같은 방식으로 받지만 별도 시험 안 함).
- -13 (6d8317de): S26 Turnip A8xx에서 -13이 안 나온 것은 해결이 아님. 6개 빌드 후 정지/DEVICE_LOST라서 Qualcomm에서 -13이던 파이프라인에 도달했는지 모름. 상태: 미해결/검증 보류. 독립 검증(Qualcomm vs Turnip 두 종류에서 같은 pipefail 번들을 재현 빌드)은 파이프라인 재현 러너가 시스템 Vulkan에만 연결되어 있어(Turnip 미연결) 이번에 만들지 않음 — 별도 작업(재현 러너 Turnip 연결)으로 남김.
- 구분: g7-gpu-pending, g7-pipe-slow는 원인 분석용 진단이며 GPU 정지 자체의 수정이 아님.

## 후속 45 — 진단 보완(1728448b): 단계별 시간 + 정지 exec의 전체 파이프라인 순서 + 정점 입력 증거
- g7-pipe-slow-vk: vkCreateGraphicsPipelines 하나만의 소요 시간, VkResult, vs/fs SPIR-V 크기와 FNV-1a 해시(1초 이상일 때). 셰이더 모듈은 resolve 단계(별도 측정)에서 만들어지므로, 26~34초 중 드라이버 컴파일 몫이 따로 보임. 재시도 변형 빌드 시간은 여전히 g7-pipe-slow(전체)와의 차이로만 알 수 있음.
- g7-gpu-pending: 마지막 파이프라인 하나가 아니라 exec 안의 (파이프라인, 패스, 페치) 변화를 draw 순서대로 최대 24개 기록(첫 draw 번호, 패스 번호, pipe_ref, fbfetch, 타깃 크기, 샘플). 마지막 항목을 원인으로 단정하지 않음. AIR 해시/Render Pass 객체 상세는 아직 없음.
- 정점 입력: 'source offset unknown'은 이번 두 로그(S8 Local Read, S26 A8xx)에 0건이라 이번엔 동작을 바꾸지 않음. 설계상 '추측 금지' 거절이므로 근거 없이 짝짓기 규칙을 바꾸지 않고, 거절될 때 g7-vin-evidence로 재구성된 입력 전체(src_known/unfed/buf/off)와 디코딩된 속성 전체(fmt/off/buf)·stride를 남김. 다음에 나오면 그 줄로 규칙 수정 여부를 판단.
- 구현 보류(규모): 재현 러너의 Turnip 연결(별도 러너 빌드·스텁 필요), 4K 표면 readback 및 단계별 픽셀 비교. 기기 시험 없이 가능한 일이나 이번 턴에 착수하지 못함 — 장부에 미구현으로 남김.
- 이 변경은 모두 진단이며 GPU 정지/DEVICE_LOST, -13의 수정이 아님.

## 후속 46 — Pipeline 재현 러너의 Turnip 연결 (2e9277d7 우선 개발 1)
- 새 파일: host/pipe_repro_turnip.c(진짜 main: G7_TURNIP_DRIVER로 hv_turnip_init 후 lagfx 재현 도구의 main을 -Dmain=lagfx_repro_main으로 바꾼 것을 호출; 장치 정보는 hv_turnip_probe로 출력, --list-rows는 기계가 읽는 출력이라 probe 생략), tools/pipe-repro-turnip-build.sh(VM 러너와 같은 방식: 라이브러리+예제가 쓰는 vk* 심볼 전부를 생성 스텁이 정의 → 빠진 함수는 링크 오류, libvulkan 미연결, 네트워크/프로세스 시작 import 금지, $ORIGIN runpath 검사). 산출 libg7pipelinerepro_tu.so.
- 앱: 'GPU 파이프라인 재현 시험' 대화상자에 드라이버 선택(VM 시작 대화상자와 같은 3택: Qualcomm / Turnip 26.0.0 / Turnip A8xx). 선택은 그 실행에만 적용(기억 안 함, 기본 Qualcomm = 이전과 동일 libg7pipelinerepro.so). Turnip 선택 시 LD_LIBRARY_PATH와 G7_TURNIP_DRIVER 설정, 필요한 파일(러너·드라이버·libadrenotools·hook)이 없으면 시작 전에 사유 표시. 보고서 머리에 'g7-pipelinerepro-vk-driver:' 줄.
- 같은 pipefail 번들을 드라이버만 바꿔 재현하면 VkResult와 소요 시간을 비교 가능(-13이 Turnip에서도 나는지 VM 부팅 없이 확인).
- 검증: JVM 시험(G7PIPEREPRO·G7CLONEBOOT OK), 래퍼 C 구문 검사, 스크립트 구문 검사. 링크·스텁 생성은 CI에서만 확인 가능(NDK). 기기 실행은 안 함 — 미검증. 또 이 도구가 실제 번들을 Turnip에서 만들 수 있는지는 기기 시험 필요.

## 후속 47 — S26 A8xx 새 로그(de8c6060/9dda9568) 검토와 가장 큰 단서: 354 KB Fragment 셰이더 (66bb)
- 검증한 것: 검토 자료의 핵심 주장(기존 Qualcomm -13과 같은 셰이더 조합)은 사실. 옛 Qualcomm 로그 1795845677474 21394행의 pipeline-build-fail에 vs 10268 B/22942f5e92793dde, fs 354024 B/880f6031205e078a가 있고 새 Turnip A8xx 로그의 g7-pipe-slow-vk 해시와 일치. 같은 셰이더가 Qualcomm에서는 -13, Turnip에서는 36.5 s 뒤 VkResult 0.
- 같이 볼 것: 옛 로그의 Pipeline Matrix 14행(원본, rasterization-order 제거, SPIR-V 1.3, 입력 어태치먼트 바인딩 3종, 디스크립터 스테이지, 렌더링 위치/인덱스 정보 3종, 레거시 RenderPass 2종)이 전부 같은 -13이며 각 15 ms 안팎에 실패. 즉 파이프라인 상태 변형으로는 풀리지 않았고, Qualcomm은 셰이더 자체에서 빨리 거절, Turnip은 36 s 컴파일. 공통 분모는 상태가 아니라 셰이더 크기/복잡도라는 가설이 가장 자연스러움(확정 아님).
- 새로 찾은 근거: 이 FS는 UberShader 계열이고(진입 함수 A2Xghfc), 변환 중 helper OpFunctionCall이 60번 발생(set_lum 13, set_sat 6, sat 6, vibrant_light/dark 각 3, box_sample 계열 등). src/air2spv에는 Metal function constant를 PSO 값으로 특수화(상수 접기 + 죽은 분기 제거)하는 코드가 없고, function constant 술어는 미해결 피연산자로 남는다(translate_function.c:1232, 7852 주석). 그래서 모든 분기가 그대로 SPIR-V에 들어가 354 KB가 됐을 가능성이 있음.
- 아직 모르는 것: 게스트가 PSO와 함께 function constant 값을 실제로 보내는지, 어디서 읽는지. 값을 모르면 추측으로 접지 않는다(추측 금지). 다음 작업은 PSO 디코드에서 function constant 값의 존재 확인 -> 있으면 AIR 변환 시 상수 접기.
- 구현(이번): exec가 실패(submit/fence 오류, DEVICE_LOST)로 끝날 때도 g7-gpu-pending 파이프라인 순서를 출력(전에는 PENDING일 때만 찍혀 S26 -4에서 안 남음). 24칸을 넘은 변화는 dropped=N으로 집계. lagfx 543f617.
- 분류: DEVICE_LOST, -13, 36 s 컴파일은 모두 미해결. Turnip 재현 러너(후속 46)는 CI 확인 중이며 기기 미검증.
- 이번 S26 첫 화면에 밝은 픽셀(최대 1.0, 비검정 1.142%)이 생긴 것은 보고 받은 대로이나, 이번 APK는 진단만 바뀌어 코드 개선 결과로 보지 않음.

## 후속 48 — 검토(ceb995c1) 수용: 셰이더 크기 정량화 진단, dropped 집계 수정
- CI: 46218535416/…28(e69b0aa)과 46218824117/…169(5b68885) 모두 성공. 5b68885 APK에 Turnip 재현 러너 링크·정적 검사가 포함됨(기기 미검증).
- 지적 수용(dropped 과다 집계): 24칸이 차면 마지막 '저장된' 항목과 비교해 같은 파이프라인 반복도 변화로 셌음. 마지막 '관측' 상태(ref/pass/fetch)를 따로 유지하도록 수정.
- 가설별 현재 근거(원인 확정 아님): (1) function constant 미특수화 — 변환기와 PSO 디코드(arm64_pipeline.c) 어디에도 function constant 값을 읽거나 접는 코드가 없음. 게스트가 값을 보내는지, AIR가 이미 특수화됐는지는 미확인. (2) helper 인라인 — 로그상 helper는 OpFunctionCall로 변환(본문 복제 아님)이라 호출 횟수만으로 크기가 늘지는 않음. 다만 호출된 helper 본문이 모듈에 포함되는 만큼은 기여. (3)(4) 제어 흐름·framebuffer fetch 코드 증가는 미조사.
- 구현: g7-spv-stats — 64 KiB 이상 SPIR-V를 드라이버에 넘기기 전에 모듈당 1회 기록(명령 수, 함수 수, 호출, 블록, 분기, 루프, phi, undef, 샘플, 로드/스토어, 가장 큰 함수 4개). 값 추측 없이 단어열만 센다. 저장소의 실제 .spv로 계수 점검(함수 2개 일치). 다음 기기 로그에서 354 KB가 어디서 오는지 수치로 나옴.
- 하지 않은 것: function constant 값 추측 접기, 최적화 패스. 의미 보존·렌더 결과 비교 수단이 없는 상태에서 넣지 않음.
- 미해결 유지: Device Lost, -13, 36 s 컴파일, Vertex Input, 4K readback.

## 후속 49 — 354 KB 셰이더를 실제로 열어 봄(093c9dec/877abb4b 수용) + S26 A8xx 3번째 재현
- 시험 대상: 저장소 픽스처 tests/fixtures/uber_a2xghfc_231501.air.bc를 변환기로 번역한 SPIR-V = 353,900 B(기기 로그의 354,024 B와 124 B 차이: 같은 UberShader A2Xghfc, 바이트 동일은 아님, 기기 쪽 정점 출력 시그니처 변환 차이로 추정(미확인)). spirv-val 통과.
- 구성(실측, 88,475 words): 함수 56개, 호출 162, 블록 723, OpSwitch 14, 진입 함수 하나가 42,140 words(48%), 둘째 10,141 words. phi 0개. Function 변수 3,172개. 워드 기준 상위: OpStore 14.5%, OpVariable 14.3%, OpConstant 10.3%, OpVectorShuffle 8.7%, OpLoad 8.7%. 즉 저장/변수/적재만 약 37%.
- 해석(가설): 모든 지역값이 메모리(Function 변수)로 번역돼 크기가 부풀었다. 변환기에 이미 있는 SSA 승격(LAGFX_SPV_SSA)은 명령 20,534→12,417(모드 1), MAXPHI=8이면 353,900→271,992 B(-23%).
- spirv-opt 일반 최적화는 도움이 안 됨(tools/spv-opt-experiment.sh): -O/-Os 9.5 MB(모든 함수를 인라인해 함수 1개), 지역 SSA 재작성만 1.06 MB(467갈래 switch 합류의 넓은 phi), DCE·죽은 분기 제거는 353,900 B 그대로(죽은 코드 없음). 따라서 '경로 B(값 없이 일반 최적화)'는 이 셰이더에서 효과 없음 확인. 부수 근거: 드라이버가 helper를 인라인하면 실효 크기가 수십 배라는 점은 36 s 컴파일과 앞뒤가 맞으나 확정 아님.
- 기존 시험: lavapipe 비트 단위 비교(LAGFX_SSA_TEST_BIG=1)는 이 UberShader에서 변형 하나당 수 분이라 이번에 9분 안에 끝나지 않아 결과 없음(미검증으로 표기).
- 구현: g7-spv-stats를 지적대로 보완 — 워드 기준 상위 opcode 10개(개수·워드·바이트·%), 함수별 워드, 첫 함수 이전 워드, image/access_chain 분류 수정(OpImage는 제외, Fetch/Gather는 샘플 쪽), 중복 억제 64개로 확대하고 가득 차면 한 번만 알림. '드라이버에 넘기기 전'은 'vkCreateGraphicsPipelines 직전(셰이더 모듈은 이미 있을 수 있음)'으로 정정.
- 시작 대화상자에 실험 항목 'SPIR-V SSA 승격 실험'(기본 꺼짐, 기억 안 함): LAGFX_SPV_SSA=3, MAXPHI=8. 목적은 다음 기기 시험에서 크기 -23%가 Turnip 컴파일 시간과 DEVICE_LOST에 영향을 주는지 보는 것. 제품 적용 아님(동일 결과 미증명). JVM 시험 추가·통과.
- 새 S26 A8xx 로그(4c9fdd94/5aa96d76, APK e69b0aa, lagfx 46d3575; g7-spv-stats는 아직 없음): 같은 FS 880f…가 pipe_ref=30으로 28.6 s 빌드(VkResult 0) → 같은 exec의 인덱스 draw 3건 → fence 대기 -4 DEVICE_LOST(exec 12). 이전 두 로그와 합쳐 S26 A8xx에서 3번 연속 같은 순서. 이 exec 직전에는 draw 26건이 정상 처리.
- 정정: 후속 41에서 dummy_vb를 '한 번만 찍힌다'로 정리했지만 이 로그에서는 DEVICE_LOST exec의 draw 3건 모두에서 찍힘. 다만 9dda9568 로그는 dummy_vb 0건인데도 DEVICE_LOST라 필요조건은 아님(원인 확정 불가, 계속 미해결).
- 정정(검토 지적): 후속 48의 '46218824117'은 IPA 빌드, APK CI는 46218824169.
- 미해결 유지: Device Lost, -13, 28~36 s 컴파일. Vertex Input, 4K readback, 단계별 픽셀 비교는 이번에도 미착수(다음 작업).

## 후속 50 — ANR(494bc5e7): 화면 스레드의 무거운 일 분리 + 정지 진단
- 소스 확인(G7ExecActivity/G7CloneBoot, 실제 ANR 스택은 없음): (1) cbootPoll이 2초마다 refreshCloneView → loadFullFrame을 화면 스레드에서 호출. 프레임 파일(1080p 약 8 MB, 4K 약 33 MB)을 읽고 setPixels까지 화면 스레드에서 수행(1초 제한이 있었지만 읽는 동안 입력 처리 불가). (2) Run.put이 synchronized 안에서 log.write+flush를 하는데, 화면 스레드의 r.tail()도 같은 락 → 디스크가 느리면(메모리 압박·스왑) 화면 스레드가 락 대기. 이 두 가지가 코드로 확인된 후보. 로그 TextView 전체 재생성(setText)은 이미 setIfChanged와 tail 6000자 제한이 있어 이번 후보에서 낮춤.
- 수정: (a) 프레임 읽기·디코딩을 작업 스레드로 옮기고 비표시 비트맵에 쓴 뒤 화면 스레드는 두 비트맵을 교체만 함(동시 읽기 1건, 다음 폴링이 최신 파일을 다시 요청). (b) Run.put을 파일 쓰기 락(logLock)과 메모리 락으로 분리: tail()이 기다리는 락은 메모리 추가 동안만 잡힘. (c) UI 정지 감시: 작업 스레드가 1초마다 화면 스레드에 틱을 올리고, 2초 넘게 안 돌면 화면 스레드 스택 14프레임을 한 번 찍어 틱이 돌았을 때 'g7-ui-stall: … ms … 스택' 한 줄을 실행 로그에 기록(활동당 최대 20건). 진단일 뿐 화면 동작은 바꾸지 않음.
- 시험: JVM — 쓰기가 멈춘 스트림을 꽂아도 tail()이 1초 안에 반환(통과), 풀어 주면 쓰기 완료. 소스 규칙 통과, APK CI 46222283718 성공(컴파일 확인). 화면 스레드 쪽 변경(비트맵 교체)은 기기에서 실행해 보지 않았음.
- 아직 모름: 이번 ANR이 위 두 후보 때문인지. 다음 ANR이 나면 로그의 g7-ui-stall 스택이 답. '갱신 일시정지'는 cbootPoll의 refreshCloneView를 건너뛰므로 프레임 읽기를 막지만, 락 경합(b)은 일시정지와 무관.
- 미착수·미확인: MainActivity 쪽 화면 스레드 작업(IPSW 화면 등) 점검은 이번 범위 밖. showSummary(디렉터리·/proc 읽기)는 poll()/netPoll() 경로(복제본 부팅 경로 아님)에서 화면 스레드로 도는 것을 확인했으나 이번에 옮기지 않음.

## 후속 51 — S26 A8xx 새 로그(933c87a1/171e2bef, APK 9b4f604, lagfx fc3f99d, SSA OFF = 시험 A) 및 ANR 감시 보완(d7fa6fa9)
- 설정 확인: spv_ssa=OFF, turnip-a8xx, GPU 실행 ON. g7-ui-stall 기록 0건(이번 실행에서 화면 스레드 2초 정지는 감지되지 않음; 감시가 동작했는지 자체는 로그로 구분 불가 — 정지가 없으면 아무것도 안 찍는 설계).
- g7-spv-stats가 기기 모듈(해시 880f6031205e078a, 354,024 B)에서 처음 찍힘: words 88,506, 명령 20,541, 함수 56, 호출 162, 블록 723, switch 14, phi 0, Function 변수 3,171. 워드 상위: OpStore 14.4%, OpVariable 14.3%, OpConstant 10.3%, OpVectorShuffle 8.7%, OpLoad 8.7%. 가장 큰 함수 42,150 words. 후속 49의 픽스처 분석(353,900 B, 88,475 words)과 거의 같아서 그 분석이 기기 셰이더에도 해당함이 확인됨(차이는 124 B, image_rw 2건 등 소폭).
- 컴파일 시간: 이번 17.5 s(pipe_ref=30, fbfetch=1). 이전 로그 36.5/28.6/26 s. 같은 셰이더 해시인데 시간이 크게 달라 단일 값으로 '드라이버 컴파일 36 s'를 말할 수 없음(기기 부하·열·메모리 영향 가능, 미확인). 컴파일이 짧아졌어도 같은 exec에서 DEVICE_LOST.
- 새 진단 첫 출력(exec FAILED): 실패한 exec = draw 2건, [seq0 pipe_ref=12 fetch=0] → [seq1 pipe_ref=30 fetch=1], 같은 pass, 1920x1080 샘플 0. 즉 DEVICE_LOST가 난 exec에 fetch 없는 draw 하나와 fetch draw 하나가 같이 있음. 어느 draw가 원인인지는 이 로그만으로 구분 불가. 이후 exec의 FAILED 항목(pipe 35/37, 68)은 DEVICE_LOST 이후 연쇄.
- ANR 감시 보완(d7fa6fa9 수용): 2초 시점에 'begin' 기록을 감시 스레드가 즉시 기록(화면 스레드가 복구하지 못해도 남음), 복구 시 'end' 기록. 프레임 로더는 스레드 재사용(단일 작업 스레드), 액티비티 종료·실행 교체 후 도착한 결과는 버림. 비트맵 재사용은 읽기 간 1초 이상 간격(읽기 제한)이라 RenderThread 사용이 끝난 뒤에 쓰기 시작하는 것으로 보나 명시적 확인은 없음(미검증). 로그 기록 큐·전용 스레드는 하지 않음.
- 남음: 시험 B(SSA ON) 로그. 다음 비교 항목: g7-spv-stats 크기(-23% 예상), pipe-slow-vk 시간, DEVICE_LOST 여부. ON에서 컴파일이 줄어도 DEVICE_LOST가 나면 해결이 아님.

## 후속 52 — 시험 B(SSA 승격 ON, d2cc27f6/7ad1f707): 크기는 줄었으나 컴파일 시간·DEVICE_LOST는 그대로
- 설정: 같은 APK 9b4f604 / lagfx fc3f99d, S26 Turnip A8xx, spv_ssa=ON(LAGFX_SPV_SSA=3, MAXPHI=8). g7-ui-stall 기록 없음.
- 승격 결과(로그 19259행): 문제 FS 20,541→14,666 명령, 354,024→272,100 B(-23.1%, 예상과 일치), Function 변수 3,135 중 2,782 승격(넓은 phi 317개는 메모리에 남김), store 4,262→1,445, variable 3,171→389, phi 0→60. 같은 실행에서 정점 셰이더도 10,268→8,756 B. 작은 셰이더들은 대부분 'unchanged (no promotable Function variable)'.
- 그러나: 같은 파이프라인(fbfetch, n_bind=32, color_slots=2)의 vkCreateGraphicsPipelines가 36,430 ms(VkResult 0), 이어서 같은 exec #12에서 VK_ERROR_DEVICE_LOST. 시험 A(OFF)는 17.5 s + DEVICE_LOST. 따라서 크기 -23%는 컴파일 시간도 DEVICE_LOST도 바꾸지 못했고, 시간은 같은 해시에서도 17~36 s로 흔들려 크기와 단순 비례가 아님(이번 시험은 각 1회라 통계적 결론은 불가).
- 실패 exec 구성: A는 [fetch 없음 pipe12 → fetch pipe30], B는 [fetch pipe39 ×2 draw → fetch 없음 pipe36]. 공통점은 둘 다 이 큰 FS를 쓰는 framebuffer-fetch 파이프라인 draw가 그 exec에 있다는 것. 아직 '그 draw가 원인'이라고 확정하지 않음(같은 exec의 다른 draw·barrier·layout 포함).
- 결론: SSA 승격은 SPIR-V 크기만 줄이는 기능이고 이 증상의 해결이 아니므로 기본 꺼짐 유지, 제품 적용 안 함. 실행 결과 동일성도 미증명. 원인 후보에서 '셰이더 크기'는 약화됨(-23%로 변화 없음), 남은 후보는 FS의 fbfetch/input-attachment 사용 방식, Turnip A8xx의 해당 경로, 동기화(local read·barrier), 큰 FS의 레지스터·스택 사용 등(모두 미검증).
- 다음: (1) 이 파이프라인을 fetch 없는 변형으로 만들어 같은 draw를 실행하는 비교(원인 격리용, Local Read 우회를 정상 구현으로 분류하지 않음), (2) 재현 러너에서 실제 draw 실행. 두 작업 모두 해당 AIR/pipeline 번들과 draw 입력이 필요함.

## 후속 53 — 검토(8a316315) 수용: dummy_vb 소스 확인, 느린 파이프라인 번들, AIR Capture ZIP의 빈 내용 설명
- AIR Capture ZIP(e23c7458/1eb1df2d): pipefail_bundles=0, segdump 0. 번들은 '파이프라인 생성이 실패(-13)할 때만' 쓰였는데 Turnip에서는 생성이 성공(VkResult 0)해서 재현 입력이 하나도 남지 않았음. 그래서 Turnip 재현 러너(후속 46)를 쓸 수 있는 번들이 없었음. 수정: 1초 이상 걸린 '성공한' 빌드도 같은 형식의 번들(pipefail_*, state/vs.spv/fs.spv + 가능하면 AIR)로 저장, state에 slow-build 표기(고정 문구라 파이프라인당 1개). 다음 AIR Capture ON 실행의 내보내기에 들어옴.
- dummy_vb 소스 확인(render_encoder.c 479/518): arm64 exec의 draw도 이 함수(lagfx_translate_render_draw_indexed)를 거치며, external_vb가 없으면 vkCmdBindVertexBuffers로 256 B 더미 버퍼를 binding 0에 실제로 바인딩함(공통 진단 문구가 아니라 실제 바인딩). 이번 로그에서는 실패 exec의 draw 3건 중 앞의 2건(fetch 파이프라인 pipe 39)에서 찍히고 3번째(pipe 36)에서는 안 찍힘. 파이프라인이 정점 입력 상태를 갖는지(n_vtx_inputs>0)에 따라 더미 256 B를 실제로 읽을 수 있음: 정점 입력이 없으면 무해, 있으면 stride×정점수가 256 B를 넘는 경우 범위 밖 읽기. 지금 로그로는 pipe 39가 어느 쪽인지 모름 → 원인 확정 불가. 이전 기록('한 번만 찍힌다')은 틀렸고(후속 49에서 정정), 9dda9568 로그는 dummy_vb 0건인데도 DEVICE_LOST였으므로 필요조건은 아님.
- 추가 진단: 새로 빌드되는 파이프라인마다 'g7-pipe-built: pipe_ref, vtx_inputs, pso_attrs, vtx_stride, vertex_reads_buffer, framebuffer_fetch, n_bind, build_ms' 한 줄(파이프라인당 1회). dummy_vb 메시지의 서식 오류('20%' 뒤 공백이 서식으로 해석돼 'Stage 20vertex'로 찍힘)를 수정.
- 검토 수치 정정: 'SSA ON이 컴파일을 +108% 늦춘다'는 단정 불가. 이전 SSA OFF 실행들이 26/28.6/36.5/17.5 s로 흔들렸고 ON은 36.4 s 1회뿐. 부수 지적(OFF 변수 3,171은 OpVariable 전체라 기준이 같음; 검토문의 '기준 다름' 주석은 해당 없음).
- 미해결 유지: DEVICE_LOST, -13, 컴파일 지연. 하지 않은 것: Vertex Input 수정(정점 입력이 있는 파이프라인이 더미를 읽는지 확인된 뒤에), 4K readback, 픽셀 비교.

## 후속 54 — 검토(4373dd4b/ef501cb3, 같은 내용 2건): 캡처 0건 원인, Export 메타데이터 UNKNOWN, 누수 경로
- 캡처 0건(소스 확인): 번들은 lagfx_pipeline_build()가 '실패'(-13 등)일 때만 쓰이는 구조였고(pipeline_build.c, pipeline_bundle.c), Turnip은 생성이 성공해서 쓸 기회가 없었음. 이미 후속 53에서 '1초 이상 걸린 성공 빌드'도 번들로 저장하도록 바꿈(다음 실행부터 적용, 이번 ZIP에는 없음). 번들 형식에 DEVICE_LOST 시점의 draw 상태·디스크립터·렌더 타깃은 없음(파이프라인 desc 기준): 이 부분은 이번에 구현하지 않음. 대신 실패 exec의 파이프라인 순서(g7-gpu-pending)와 파이프라인별 g7-pipe-built 줄이 로그에 남음.
- Export 메타데이터: run_henge_commit / run_libapplegfx_vulkan_commit / run_jit_exact가 UNKNOWN이던 원인은 이 값들을 dump 폴더의 run-info.txt에서만 읽어서(GPU 덤프 OFF 실행엔 파일이 없음). 실행 로그 머리(g7-gpu-options: build henge=… lagfx=…; jit_exact=…)에서 읽도록 보완하고 run_spv_ssa, run_vk_driver를 추가. 원본(run-info.txt)이 있으면 그 값 우선. JVM 시험 추가·통과.
- 'resources leaked'(arm64_resources.c): fence 대기가 DEVICE_LOST 등으로 실패한 exec의 자원은 일부러 해제하지 않음(GPU 작업 상태를 알 수 없음). DEVICE_LOST 이후에는 새 제출이 막혀(sticky) 누수는 그 exec 1건으로 한정됨. Vulkan 명세상 손실된 장치의 객체 파괴는 허용되나, Turnip A8xx에서 안전한지 기기 시험 없이 바꾸지 않음. 누수는 설계상 선택이며 미해결 오류 목록에는 넣지 않음.
- ANR 감시: 맞는 지적 — 'g7-ui-stall 0건'은 화면 스레드가 응답했다는 뜻일 뿐 로그 화면이 실제로 갱신됐다는 증거는 아님. 화면 갱신 예약·마지막 갱신 시각 검증은 하지 않았음(미착수).
- 두 ZIP이 같은 실행의 같은 로그라는 점은 확인(같은 run_id 20261129-131523, 로그 동일).

## 후속 55 — S8 Turnip 26.0.0 새 로그(cce5d9e5/182867d3, APK 9b4f604, lagfx fc3f99d, 180 s)
- 기기 'Turnip Adreno (TM) 730', Mesa 26.0.0, clone-001, spv_ssa=OFF. 같은 FS 880f6031205e078a(354,024 B, 기기 g7-spv-stats 구성은 S26과 동일: 88,506 words, 56 함수, switch 14)가 pipe_ref=70(fbfetch)으로 34.4 s 빌드(VkResult 0).
- 직후 exec: draw 2건 [seq0 pipe74 fetch 없음 → seq1 pipe70 fetch], 같은 pass 1920x1080. fence 2 s 대기 시간 초과 → 'g7-gpu-pending … fence NOT signalled'(DEVICE_LOST는 없음). 이 형태(fetch 없는 draw 뒤에 이 FS의 fetch draw)는 S26 시험 A와 같음.
- 이후: cq_pending=2, barrier_holds=19999 / barrier_drains=20000 / barrier_timeouts=1, vk_wait_timeouts=1 — 완료 큐가 정지한 exec 뒤에서 막힘(후속 38~40의 구조와 동일). submits=120 submit_failed=0 submit_pending=1, draws 30건 모두 ok.
- 지금까지 기록 정리(원인 확정 아님): 같은 해시의 FS를 쓰는 fbfetch 파이프라인 draw가 든 exec가 S8(Turnip 26.0.0)에서는 fence 미신호, S26(Turnip A8xx)에서는 DEVICE_LOST로 끝남. 컴파일 17~36 s는 두 기기 모두 같은 파이프라인에서 관측. 공통 변수는 이 FS(+fetch)이며, SSA로 크기를 23% 줄여도 S26 결과는 같았음(후속 52).
- 이 APK에는 g7-pipe-built와 느린 빌드 번들이 아직 없음. 최신 APK(CI 46226132060)에서 AIR Capture ON으로 실행하면 이 파이프라인의 번들이 export에 들어와 Turnip 재현 러너에 쓸 수 있음.

## 후속 56 — 검토(5a3288ff) 확인: 미지원 세그먼트 102건·mapped 40건의 실제 내용, 다음 시험 조정
- S8 로그(182867d3) 확인값: g7-vkdev subgroup size=128(VK_EXT_subgroup_size_control은 지원되나 enabled=0), 최종 seg_unsupported=102 = compute(type 1) 51 + info(type 4) 51(other 0), mapped_unsupported=40 전부 site 0(표면 디스크립터 디코드 실패). barrier 포기는 159202행('channel 4 gave up waiting for channel 1 … letting it through').
- site 0의 정체(로그 12922행, 중복 제거로 1회만 기록): fourcc 0x34323266, 512x512, row 512, alloc 524288(=512*512*2), desc 앞부분 0. BGRA/RGhA 외 포맷이라 거부됨. row=가로(1 B/px)이고 alloc이 정확히 2배인 점은 8비트 4:2:2 평면형(Y + 색차 2면)과 크기가 맞지만, 포맷 코드의 의미는 확인하지 못했으므로 추정일 뿐임. 화면(디스플레이) 표면이 아니라 512x512 보조 표면 1종이 40회 시도된 것으로 보임. 구현하지 않음(포맷 규격 없이 변환식을 짐작해 넣지 않기 위해).
- compute/info 세그먼트: census는 type 1 tag 203(28 B, payload 20 B: 0,1,7,0,0)과 type 4 tag 450(24 B)·460만 기록했고 덤프(segdump)는 기기 저장소에만 있어 이번 업로드에 없음. 이 payload가 무엇인지(디스패치 크기인지 정보 조회인지) 근거가 없어 해석·구현하지 않음. 이번에는 코드 변경 없음.
- 검토 제안 중 'S8에서 SSA ON 시험'은 S26 결과(크기 -23%인데 컴파일·DEVICE_LOST 동일, 후속 52)로 가치가 낮아 우선순위 낮춤. 더 필요한 시험은 최신 APK(CI 46226132060 이후)에서 AIR Capture ON 3분(느린 빌드 번들 + g7-pipe-built 확보).
- 미해결: DEVICE_LOST / fence 미신호 / -13 / 17~36 s 컴파일 / compute·info 세그먼트 미구현 / 512x512 보조 표면 포맷 / Vertex Input·4K readback·단계별 픽셀 비교 / 재현 러너 draw 실행.

## 후속 57 — 검토(92157d19) 수용: 후속 56 정정(422f는 이미 구현됨), 이번에 실제로 바꾼 코드
- **정정**: 후속 56에서 '422f 포맷 코드의 의미를 확인하지 못했다·구현하지 않았다'고 쓴 것은 틀림. src/vulkan/planar422.{c,h}(커밋 403840f)에 '422f'(kCVPixelFormatType_422YpCbCr8BiPlanarFullRange: Y R8 + CbCr R8G8 두 이미지, 평면별 dirty 추적, 패딩 보존 업/다운로드)와 tests/planar422-unit.c(lavapipe)가 이미 있음. 확인 결과 **호출자가 없음**(planar422.c 밖에서 lagfx_p422_* 사용 0건): 디스크립터 디코더(surface_writeback.c decode_impl)는 BGRA/RGhA만 받고 나머지는 거부하며, 헤더도 '디스크립터의 평면 필드는 아직 모름'이라고 명시. 즉 새 포맷 문제가 아니라 '구현은 있으나 실행 경로 미연결'이 맞음. 로그의 512x512 / row 512 / alloc 524288 = Y 262144 + CbCr 262144(가로 256샘플 x 2 B x 512행)로 이 모듈의 레이아웃과 정확히 맞음(가설 일치, 평면 오프셋 필드 위치는 여전히 미확정). 이번에 연결하지 않음: 평면 오프셋을 추측해 넣지 않기 위해.
- **구현(코드)**: (1) pipeline_bundle.c: GPU 실행 실패(fence 타임아웃·DEVICE_LOST)용 캡처. 컴파일이 1 s 미만으로 성공한 파이프라인도 최근 8개를 메모리에 보관(옵션 ON일 때만)하고, xd_dump(실패·PENDING 경로)에서 lagfx_pipeline_bundle_flush_recent()로 pipefail_<key>/ + exec-failure.txt를 기록. 별도 예산 8개, 실패/느린 빌드 예산과 분리. pipeline_build.c에 remember 호출. 단위 시험(pipeline-bundle-unit)에 추가: 아무것도 없을 때 0개, 같은 빌드 2회=1개, exec-failure.txt 내용, lagfx_bundle_load로 로드 가능, 재호출 시 재기록 없음. (2) tests/surface-4k-unit.c(신규, CPU 전용): 1920x1080/3840x2160 x BGRA8/RGBA16F, 페이지 섞임·행 패딩·첫 오프셋, 독립 계산한 기준 레이아웃과 전체 행 비교, GPU→게스트 쓰기 후 패딩/오프셋 앞부분 불변 확인. 발견: 4K RGhA는 행이 30720 B이면 디코더 한도(alloc 64 MiB)에 63.3 MiB로 들어가지만 행을 32 KiB로 패딩하면 거부됨(시험으로 고정). 실제 4K Vulkan 이미지 readback과 단계별 픽셀 비교는 아직 안 함. (3) arm64_exec_run.c: 비인덱스 draw의 정점 범위(first_vertex+count-1)*stride가 바인딩된 VB 남은 크기를 넘으면 'g7-vb-range' 경고(최대 8회). **진단이며 draw는 건너뛰지 않음**(인스턴스 단위 속성은 모델링 안 함).
- 더미 VB 소스 추적 결과: arm64 draw 경로는 파이프라인의 n_vtx_inputs>0일 때만 실제 VB를 바인딩(bind_for_draw, 1445행)하고, 그렇지 않을 때만 render_encoder가 256 B 더미를 바인딩함. external_vb는 한 번 true가 되면 상태가 유지됨. 따라서 정점 입력이 선언된 파이프라인이 더미를 읽는 경로는 이 코드에는 없음(입력 0개 파이프라인의 정점 읽기는 디스크립터 버퍼 경로). 남은 위험은 범위 초과(위 진단)와, 정점 풀링 셰이더의 버퍼 범위.
- 시험: lagfx meson test 201 OK / 1 skipped(호스트, lavapipe). Henge: LAGFX_SHA 2곳을 076aaacd로 갱신, APK는 CI 결과 대기(기기 미검증).
- 하지 않은 것: Compute/Info 세그먼트 처리 구조 변경, 422f 연결, 실제 Vulkan 4K readback·단계별 픽셀 비교, 재현 러너 draw 실행, 완료 큐 상태 회귀 시험.

## 후속 58 — 검토(d8bffcc9) 수용: 캡처를 '실패 exec이 쓴 파이프라인' 기준으로 교체, 정점 범위 진단 보강
- 지적 수용(소스 확인 후): 후속 57의 '최근 8개 빌드 보관' 방식은 실패 exec이 쓴 파이프라인과 일치하지 않을 수 있었고, flushed를 저장 전에 true로 두었으며, exec-failure.txt 쓰기 결과를 확인하지 않았고, mutex를 쥔 채 파일을 썼음. **교체(lagfx 719daece)**: 최근 빌드 보관(remember/flush_recent)을 삭제하고, exec이 draw 때 기록하는 로그(xd.log)에 파이프라인 객체 포인터를 함께 남겨, 실패·PENDING 시 xd_dump가 '그 exec이 실제로 쓴 파이프라인마다' lagfx_pipeline_bundle_write_exec()로 번들을 씀(파이프라인 객체가 자기 SPIR-V/AIR를 옵션 ON일 때 유지하므로 별도 복사 없음). 별도 예산 16개, 같은 파이프라인 상태는 1회(원인 문구는 상태에 넣지 않고 exec-failure.txt에만 기록), 파일 I/O는 잠금 밖, 쓰기 실패(exec-failure.txt 포함)는 실패로 반환하고 예산 예약을 되돌려 재시도 가능. 단위 시험(pipeline-bundle-unit): 번들 0개 → 쓰기 1개, exec-failure.txt 원인, 로드 가능, 같은 파이프라인 재기록 없음, 다른 파이프라인 추가 기록, SPIR-V 없는 desc 거부, 쓸 수 없는 디렉터리는 실패 + 이후 재시도 성공. 한계: AIR Capture 옵션이 꺼져 있으면 파이프라인 객체가 SPIR-V를 유지하지 않아도 되는 경로가 있는지는 이번 시험에서 확인하지 않음(옵션 ON 전제).
- 정점 범위 진단 보강(여전히 진단이며 draw를 건너뛰지 않음): 마지막 정점의 시작이 아니라 '가장 큰 알려진 속성 오프셋+1'까지 필요 바이트로 계산, indexed draw는 인덱스 버퍼가 호스트 매핑일 때 최대 1M 인덱스를 훑어 최대 index+base_vertex 사용, 곱셈·덧셈 오버플로 검사. 속성 포맷 크기와 인스턴스 단위 속성은 모델링하지 않음. 이 진단용 함수에 대한 단위 시험은 아직 없음(draw 경로 안의 static 함수).
- 4K 시험 범위 정정(검토 수용): 읽기 방향은 전 행 memcmp이나 쓰기 방향은 열을 97 간격으로 표본 검사하고 패딩은 행의 첫·끝 바이트만 확인함. '모든 바이트 검증'이 아님.
- 완료 큐 시험은 이미 있음(검토의 'P0 회귀시험 없음' 전제는 일부 부정확): tests/arm64-completion-unit.c에 test_order_and_batch(성공), test_slow_stays_pending(느림=PENDING 유지), test_hard_timeout_fault(하드 타임아웃 → 폴트·스탬프 실패 완료·객체 해제 안 함), test_fault_device_lost(DEVICE_LOST: 대기 스탬프 실패 완료, 이후 작업 거부·스탬프는 완료), test_barrier / test_barrier_processing_order(배리어 보류·타임아웃 포기 barrier_timeouts), test_teardown, test_threads 등이 있음. 새로 필요한 시험은 'barrier 포기로 통과한 뒤 의존 채널이 미완료 데이터를 읽는 경우의 의미'인데, 이는 정책 결정(포기 시 어떻게 할지)이 먼저라 이번에 추가하지 않음.
- 시험: lagfx meson 201 OK / 1 skipped(호스트). Henge LAGFX_SHA 2곳 719daece. APK는 CI 후 기기 미검증.
- 하지 않은 것(검토 우선순위 대비): P0 재현 러너 실제 draw 실행, P1 실제 Vulkan 4K readback·전 픽셀 비교, P1 422f 통합(합성 디스크립터 기반 인터페이스부터), P2 Compute/Info. 이번 턴 코드는 캡처 교체와 진단 보강에 그침.

## 후속 59 — 기능 구현 전환(검토 3649780e·78ca5c5e): 422f를 mapped 텍스처 경로에 연결, 재현 러너 draw 단계
- **422f 연결(실제 기능, lagfx 커밋 '422f: mapped textures…')**: 게스트가 만든 mapped 텍스처가 '422f' 표면을 가리키면(디스크립터 fourcc 0x34323266) Metal 픽셀 포맷 R8Unorm(10/A8 1)=Y 평면, RG8Unorm(30)=CbCr 평면으로 보고 평면마다 별도 msurf(R8_UNORM / R8G8_UNORM 이미지 + 스테이징)를 만들어 기존 업로드(ms_pull)·GPU→게스트 쓰기(finish_down)·공유/식별 경로를 그대로 탄다. 변경: surface_writeback.{h,c}(lagfx_guest_surface_t.plane, lagfx_guest_surface_decode_422f_plane, lagfx_guest_surface_fourcc, LAGFX_FOURCC_422F, xfer가 1·2바이트 화소 허용), arm64_resources.c(ms_desc(plane), ms_desc_for_fmt, ms_plane_for, msurf_t.plane, 조회 키·재생성 검사에 plane, 이미지 포맷 선택). 이전 S8 로그의 거부 40건(mapped_unsup_site[0])이 이 경로로 가면 줄어야 함(기기 확인 필요).
- **가정(확정 아님)**: 디스크립터의 평면 오프셋 필드는 여전히 모름. Y는 first_offset, CbCr는 그 바로 뒤 같은 pitch(c_off = pitch*height)로 가정(로그의 512x512/row 512/alloc 524288에 '정확히' 맞는 배치). planar422.h의 레이아웃 검사를 통과하지 못하면 거부. 사용 시 'g7-422f: … ASSUMED' 경고 1줄. 평면 순서·색차 인터리브 순서(Cb,Cr)도 모듈 규약을 따름. 게스트가 다른 배치를 쓰면 화면 색이 틀어질 뿐 크래시는 아님(범위 검사 유지).
- **시험으로 잡은 결함**: 처음 만든 CPU 시험(tests/surface-422f-unit.c)이 xfer가 bpp 4/8 외를 거부함을 드러냄 → 1·2바이트 허용으로 수정(시험 없이 연결했다면 모든 422f 전송이 실패했을 것). 시험 범위: 평면 decode, 페이지 섞인 게스트 메모리 xfer(읽기·쓰기), 두 평면 독립, 패딩 불변, 홀수 폭, 1080p, 거부 사례(alloc 부족·pitch 부족·타 fourcc·잘못된 plane). **exec 경로(msurf 생성·샘플링)를 통과하는 시험은 아직 없음**: GPU 쪽 평면 이미지는 planar422-unit(lavapipe)이 따로 검증, 두 시험 사이의 연결은 기기/통합 시험 필요.
- **재현 러너 draw 단계(시험 도구, 병행)**: LAGFX_PIPELINE_REPRO_DRAW(--draw, env LAGFX_REPRO_DRAW=1): 번들 파이프라인 build → 64x64 합성 타깃(색 n개·깊이) → 디스크립터 binding마다 합성 자원(버퍼/텍스처/샘플러/입력 어태치먼트) → 3정점 draw → submit → 제한 시간 fence → readback. 판정은 빌드 결과와 분리(COMPLETED / FENCE NOT SIGNALLED / DEVICE_LOST / SUBMIT FAILED / SKIPPED). lavapipe에서 단위 시험 통과. **합성 입력이므로 완료되어도 게스트 draw의 완료를 뜻하지 않고, 멈춤/DEVICE_LOST도 기록된 실패의 재현이 아님.** Android 실행 경로(host/pipe_repro_turnip.c, 앱 대화상자)에는 아직 연결하지 않음(env로는 켤 수 있음).
- 변화 없음: DEVICE_LOST, fence 미신호, Qualcomm -13, 화면 출력. Compute/Info 세그먼트(51+51)는 미착수(태그 의미 근거 없음).
- 시험: lagfx meson 202 OK / 1 skipped(호스트). APK는 CI 후 기기 미검증.

## 후속 60 — Info 세그먼트(type 4) 실제 구현 (검토 66bb 반영)
- **발견**: S8 로그의 info 태그 450·460은 x86 경로에 이미 있던 InfoDecoder 번호(0x1c2·0x1cc = 450·460, 범위 0x1c2..0x1d0 = 450..464)와 같고, 로그에 남은 payload가 문서화된 배치와 일치함: 450 = {ref 10, buffer_id 11, offset 0}(16 B, ComputePipelineStateInfo), 460 = {ref 10, objectType 10, buffer_id 11, offset 0x1c}(20 B, ObjectUniqueIdentifier; offset 0x1c = 450 응답(0x1c B) 바로 뒤). 앞서 '의미 근거 없음'이라 한 판단은 이 대응을 놓친 것이었음.
- **구현(lagfx)**: info_replies.c의 응답 생성부를 `info_build`로 분리(x86 동작 불변, info-replies-unit 통과), ARM64용 `lagfx_info_dispatch_a64(p, task, opcode, body, len)` 추가. ARM64에는 outer resource table이 없으므로 buffer_id를 task 객체표의 ref로 해석: 엔트리(type 1/19) → 헤더 {u64 length, …, u32 첫 페이지(16 KiB 단위)} → 응답을 task 주소 (page<<14)+offset에 쓴다(arm64_resources.c가 버퍼 페이지를 되쓰는 방식과 같음). 범위 규칙: offset+size ≤ length. arm64_exec_run.c: type 4 세그먼트를 walk해 태그 450..464에 응답, 나머지는 info_unknown으로 계수(추측 처리 안 함). 이제 type 4는 seg_unsupported에 더해지지 않음. 새 로그 `g7-gpu-info: info_segments / replied / noreply / failed / unknown_tag`.
- **시험**: tests/arm64-info-unit.c(CPU, 가짜 게스트 메모리+task 페이지 테이블): 450·460 응답 내용과 위치, no-reply 태그(0x1c5)·짧은 body는 0 반환·무기록, 쓰면 안 되는 7가지(텍스처 대상, id 범위 밖, offset ≥ length, 길이 걸침, 미매핑 페이지, 페이지 없음, offset 오버플로)·객체표 없음·NULL. lagfx 전체 203 OK / 1 skipped.
- **한계(미검증)**: 응답 값은 x86 경로의 고정값(maxThreads 1024, executionWidth 32 등)이며 ARM64 게스트가 기대하는 값인지는 기기 확인 전. 460의 objectType별 응답 내용은 기존 x86 구현 그대로(0으로 채움). buffer_id가 객체표 ref라는 해석은 로그 값(ref 10/buffer 11, 같은 ref 공간)과 일관되나 실기기 응답 후 게스트 동작으로만 확정됨. info 응답은 LAGFX_ARM64_EXEC=1일 때만 동작(exec 꺼짐 상태에서는 처리 안 함). 기기 미검증.
- **Compute(51건)**: 미구현. 샘플 payload가 태그 200(48 B)·203(20 B)·204·206·208·219 소수뿐이라 디스패치 크기/파이프라인/버퍼 바인딩의 필드 위치를 확정할 근거가 없음. 다음 기기 실행에서 g7-seg-census 덤프(segdump_t1_*.bin) 확보 후 Metal compute 인코더 명령과 대응시킬 계획(백엔드 lagfx_cx_*는 이미 존재).
- 변화 없음: DEVICE_LOST, fence 미신호, -13, 화면.

## 후속 61 — G7 실행 화면 1단계: 단계별 진행 카드 + 자세히 보기 접기 (검토: UI 3건)
- **변경(G7ExecActivity / G7Progress / G7ExecLauncher)**: ① 화면 맨 위에 단계 카드: IPSW·ROM·ECID·설치 디스크 준비 상태(기존 preflight와 같은 검사, Preflight에 항목별 boolean 추가)와, 복원이 시작된 뒤에는 **복원 도구가 실제로 보고한 단계만**(g7-step) 보고 순서대로 ✔ 완료(+그 단계에 쓴 시간, 재진입하면 합산)/▶ 진행 중(그 단계 자신의 %)/✖ 중단됨(비정상 종료)·• 마지막 단계(정상 종료)로 표시, 전체 경과 시간, 현재 단계 진행바(% 없으면 불확정). 전체 %·고정 순서·미보고 단계의 '대기' 행은 만들지 않음. ② '시작/취소' 외 모든 기존 뷰(시스템 종료 기록, 로그, 격리·삭제, 복제본·직접 부팅, GPU 진단, 네트워크 시험 등)를 같은 뷰·같은 리스너 그대로 '자세히 보기 / 고급 설정' 접기 영역으로 이동(삭제 없음). 복원이 0이 아닌 코드로 끝나면 자동으로 펼침. ③ 키보드·마우스 입력 도크는 복제본 부팅이 실제 실행 중일 때만 표시(복원 중 숨김). ④ 갱신: 단계 카드·로그는 바뀐 텍스트만 setText, 시스템 종료 기록은 펼쳤을 때만 2초마다 다시 읽음(접힘 상태에서는 갱신 안 함).
- **시험**: tests/java/G7ProgressTest 확장(보고된 단계만 행으로, 완료 시간, 재진입 합산, 잘못된 %, begin 초기화) 호스트 JVM 통과. Activity 코드는 CI 컴파일로만 확인, **기기에서 화면 확인 안 함**(레이아웃·접기 동작·깜빡임 개선 여부 미검증).
- **미구현(2단계)**: IPSW 다운로드·ROM 준비·ECID 생성의 G7 실행 앱 통합(현재 카드에 '없으면 Henge JIT Probe에서 준비'라고 안내), 복원 완료 후 VM 부팅 버튼 자동 전환, DFU 시험 없이 ECID만 생성하는 경로 확인. 공통 모듈 분리가 필요(MainActivity 2443줄에 얽혀 있음).
- GPU 쪽 작업은 후속 60(Info) 그대로, 이번 UI 작업과 별개.

## 후속 62 — UI 2단계 시작: 이 화면에서 ECID·ROM·IPSW 준비 (검토 UI 3건 + S26/Y700 로그)
- **변경**: MainActivity.ensureRom을 `RomPrep.ensure`(새 클래스, 본문 그대로)로 분리하고 MainActivity는 위임. G7ExecActivity 단계 카드에 '설치 파일 준비 (IPSW · ROM · ECID)' 버튼(없는 항목이 있고 복원 중이 아닐 때만 표시): 동의 상자(Apple 서버에서 받는 내용·여유 공간 표시) → 없는 항목만 순서대로: ECID(VmEcid.loadOrCreate, DFU 시험 불필요, 있으나 읽을 수 없는 파일은 보고만 하고 교체 안 함) → ROM(RomPrep) → IPSW(기존 IpswDownload, 4연결, 이어받기·SHA-256 확인은 기존 프로그램 그대로, '준비 중단' 버튼). 이미 있는 파일은 다시 받지 않음. 완료되면 단계 카드가 다시 계산됨.
- **미검증**: 기기 동작 전부(CI 컴파일만). 와이파이 확인은 넣지 않고 동의 문구에서 권장만 함. '복원 완료 후 VM 부팅 화면 자동 전환'(3단계)은 미착수.
- **S26 순정 드라이버 로그(lagfx fc3f99d, 이전 빌드)**: 109 exec, draw 531 중 506 처리·25 생략, DEVICE_LOST 0, 같은 FS가 BGRA8·RGBA16F 모두 -13(약 15 ms 즉시 거부), M11a(VS+스텁 FS) 성공·M11b(FS) 실패, 마지막 guest 명령 +20.9초 이후 158초간 명령 없음. 422f/Info/Compute 요청 없음 → 이번 구현 검증 안 됨.
- **Y700 복원 로그(g7_run_1795931269333)**: 복원 **실패**. UPLOAD_IMG(Cryptex1,SystemOS 043-18205-098.dmg.aea) 2,301,575,168 / 5,167,382,528 바이트(44.5%)에서 14:54:36.35 usbmuxd 계층이 'detected duplicate packet. Expected 47247/47248 received 47248…47258'을 연속 기록한 뒤 전송이 멈추고, 정확히 600초 뒤 15:04:36.48 `_restore_send_file_data: Failed to send data (-3)` → 'Unable to successfully restore device'. 이후 VM은 유휴(disk_done 고정). 패킷 시퀀스 어긋남(손실/중복 처리) 지점이 원인 후보이나 이 로그만으로 확정 불가; 해당 코드는 이 저장소 소스에 없음(미확인 위치).

## 후속 63 — Y700 복원 실패 후 VM이 계속 도는 문제: 실패를 확정하고 정리 + G7 화면에 원인 표시 (검토 74fe4ee4)
- **로그 확인(정정)**: Y700 로그는 잘리지 않았다. 15:04:36 idevicerestore가 `Unable to successfully restore device`를 찍은 뒤 `install: restore finished` 줄이 끝내 나오지 않았다(이후 1500 s까지 g7-alive만 반복, `progress=yes`는 CPU 블록 증가 때문). 즉 엔진 실패 후 정리 단계가 끝나지 않아 `hv_install_result`가 1로 남았고, 러너가 실패를 모른 채 VM을 계속 돌렸다.
- **변경**: restore.c 실패 지점에서 `hv_restore_failed_err`를 원자적으로 기록 → `HvG7RestoreOps.failed_seen`(선택 항목) → `hv_g7_restore_run`이 실패 관측 후 grace(기본 60 s) 안에 결과가 없으면 cancel 1회 + `FAILED` 반환(정상 결과가 grace 안에 오면 그 결과 우선). 러너는 VM flush/stop·conclude(페어는 in_progress 보존)·종료 코드 2로 끝나고 `g7-fail: reason=… engine_err=… last_step=… last_progress=…` 줄을 출력. G7Progress가 `g7-fail:`과 도구의 `Sending file data for X failed (sent a/b)` 줄을 읽어 G7 화면에 '복원 실패 … 전송 중단: 파일 (a / b 바이트)'와 설치 상태 실패(이어받기 미지원)를 표시.
- **시험**: tests/test_g7_restore(실패 관측+무결과→FAILED·cancel 1회, grace 안 성공은 성공) plain/asan 통과, G7ProgressTest 통과. 기기 동작은 미검증.
- **감사**: 전송 경로(`_restore_send_file_data`, `ipsw_extract_send`)의 크기·오프셋은 size_t(64비트)라 2/4 GiB 한계 원인은 아님. usbmuxd `send_packet`은 tx_seq 증가 후 usb_send가 실패하면 번호 구멍이 생기는 구조지만 이 로그엔 usb_send 오류가 없다. 순번 강제·누락 건너뛰기는 하지 않았다.
- **미해결**: 패킷 47248이 가상 USB 계층(libusb_shim/virtio_usb/usb_host) 또는 게스트에서 사라진 원인. 다음 Y700 재시도 시 유실 카운터(hv_vusb_lost_total 등)를 실패 줄에 함께 찍는 것이 다음 단서.

## 후속 64 — 가상 USB 대용량 스트리밍 독립 시험 + 실패 종료 안전성 + usbmuxd 순번 (검토 66bb)
- **독립 시험(복원 없이)**: `tests/test_usb_stream.c` + `tools/usb-stream-test.sh`(CI 연결). 가짜 게스트에 대해 OUT 2개(0x02·0x04, 전송 4개 동시 진행, 크기 1~65536·16 KiB 경계 포함)와 IN 1개(0x81, 게스트가 임의 길이로 부분 응답)를 동시에 흘리고 위치 키 패턴으로 모든 바이트를 순서·내용까지 대조, 게스트가 무작위로 멈춰 요청 링이 차게 함. 결과: 스트림당 2 GiB(합계 6 GiB, 스트림당 7만2천 패킷 > 65536)·스트림당 256 MiB 정지 과다 모드 모두 유실·중복·순서 오류·부분 전송·링 드롭 0, plain/ASan 통과. 즉 libusb_shim + virtio_usb 링 계층은 이 모델에서는 결함이 재현되지 않았다.
- **이 시험이 닿지 않는 곳**: 실제 virtq 전달(`deliver_requests`의 게스트 버퍼 크기·잘림), 게스트 드라이버, usbmuxd 상위 흐름(연결 창·ACK). 잘림은 `request … does not fit` 줄이 stderr에 남는데 Y700 로그에 없었다. 원인은 여전히 미확정.
- **usbmuxd 순번**: `send_packet`이 usb_send 전에 tx_seq를 올려, 넘기지 못한 패킷이 번호를 소비해 구멍을 만들 수 있었다. 이제 `usb_send_ex`로 데이터 전송이 libusb에 실제로 넘어간 경우에만 tx_seq를 올린다(번호를 만들어 끼우지 않고, 건너뛰지도 않음). 같은 경로의 이중 free(ZLP 실패 시 이미 큐에 들어간 버퍼를 다시 free)도 제거. 컴파일만 확인, 전용 시험은 없음.
- **실패 종료 안전성**: 도구가 자체 실패를 보고한 뒤 오는 성공 신호는 믿지 않고 FAILED(시험 갱신). 도구 스레드가 아직 살아 있으면 VM flush·stop 후 아무것도 해제하지 않고 `G7RUN RESULT` 줄을 찍은 뒤 `_exit`; flush/stop이 120초 넘게 멈추면 `g7-fail: reason=flush-or-stop-stalled`로 종료(코드 6).
- **카운터**: 복원 끝(성공·실패)에 `g7-usb:` 줄(성공·실패 전송 수, 누적 바이트, 링 드롭 수, 상태별 실패 수)을 출력, G7 화면 실패 문구에 '가상 USB: 실패 전송 N건, 링 유실 M건' 표시. 카운터 추가만으로 완료 처리하지 않는다.
- **iPad Air M1 검토**: 위 스트리밍 시험은 장치 없이 메모리만 쓰는 C 코드라 시험용 IPA(저장 공간 불필요)로 옮길 수 있으나, 현재 IPA 빌드에는 시험 진입점이 없어 이번엔 만들지 않았다. 필요 시 별도 작업.

## 후속 65 — 실제 virtq 경로 시험, 판정 순서 경쟁, 단일 스트림 (검토 b84da343)
- **판정 순서(검토 3번, 소스에서 맞는 지적)**: `hv_g7_restore_run`이 성공 신호를 `failed_seen` 확인 전에 반환할 수 있었다. 성공을 받기 전에 failed_seen을 한 번 더 확인해 같은 주기에 둘이 오면 실패 우선. 시험 추가(plain/asan).
- **실제 virtq 시험**: `tests/test_usb_stream.c`를 `-DVIRTQ`로 빌드하면 모의 함수 대신 실제 `devices/virtio.c`(pop/push/read/write)와 `virtio_usb.c`가 평탄한 가짜 게스트 메모리 위에서 돌고, 시험 코드가 게스트 드라이버(버퍼 게시·used 링 읽기·응답 버퍼 게시)를 맡는다. 시나리오: stream, stall_heavy, single(OUT 0x02 한 줄기), exact_buf(16390), big_buf(70000), small_buf(16384).
- **발견한 결함 양상**: 게스트 요청 버퍼가 6바이트 헤더+16 KiB 조각보다 작으면(16384) 장치가 데이터를 잘라 쓰는데, 게스트는 그래도 응답하므로 호스트 전송은 COMPLETED로 끝난다. 즉 '전송은 성공인데 데이터가 6바이트씩 짧은' 조용한 손상이 가능하다(시험에서 첫 틀린 바이트 위치 16378 재현). 이를 `out_truncated` 카운터(`hv_vusb_truncated_total`)로 세고 메시지를 속도 제한. 단, Y700 로그에는 `does not fit` 줄이 없어 그 기기에서 이것이 원인이었다는 근거는 없다(버퍼 크기는 게스트가 정함).
- **한계**: 게스트 메모리는 평탄한 모의, macOS 게스트 드라이버·usbmuxd 상위 연결 창은 여전히 범위 밖.

## 후속 66 — iPad Air M1 참조 시험용 IPA 1단계 (검토 df9a4b23)
- **범위(1단계)**: 별도 앱 `ios/RefTest`(HengeRefTest, Bundle ID com.henge.reftest, IPA 이름 HengeReferenceTest.ipa). macOS 설치·VM·JIT·IPSW/ROM/ECID·Husk·restore 스택 불필요, 기존 Henge 프로젝트·IPA 워크플로는 건드리지 않음. 새 워크플로 `.github/workflows/build-reftest-ipa.yml`(경로 필터, xcodegen → 미서명 빌드 → ad-hoc 서명 IPA 아티팩트).
- **USB 시험**: `tests/test_usb_stream.c`를 `-DREFTEST_LIB`로 라이브러리화(`hv_reftest_usb(시나리오, MiB, 출력버퍼, 크기)`). 한 프로세스에서 여러 시나리오를 연속 실행할 수 있도록 상태 초기화 추가(iOS는 fork 불가) — Linux에서 all→single 연속 실행으로 재실행성 확인. 메뉴: 기본 64 MiB×3, 단일 6 GiB, 2 GiB×3, 정체 256 MiB×3, 전체(버퍼 변형). 데이터는 메모리에서 생성, 저장 없음.
- **Metal 기본**: 지우기 색, MSL 셰이더 삼각형(BGRA8, RGBA16Float) 읽어 대조. 게스트 AIR·UberShader·422f·Compute·Barrier는 이번 단계에 없음(2·3단계).
- **범위 표기**: USB 시험은 libusb 대체층 + 실제 virtio 링 코드 + 시험용 게스트 드라이버이며, usbmuxd 패킷 계층과 macOS 게스트 드라이버는 포함하지 않는다(앱 화면에도 표시).
- **미검증**: Swift·iOS 빌드는 이 샌드박스에서 컴파일하지 못해 CI 결과에만 의존, 서명·설치·iPad 실행 모두 미검증. 결과 ZIP 내보내기·GPU 실패 번들 가져오기는 미구현(텍스트 공유만).

## 후속 67 — 게스트 버퍼보다 큰 요청을 자르지 않고 거부 + 실제 virtq 6 GiB (검토 a1852a11·3142371c)
- **실제 수정(`devices/virtio_usb.c deliver_requests`)**: 버퍼가 6바이트 헤더+페이로드보다 작으면 이전에는 잘린 데이터를 쓰고 정상 완료로 처리했다. 이제 데이터를 쓰지 않고 버퍼를 written=0으로 돌려주고, 요청을 버리며, 그 끝점에 `HV_VUSB_RSP_ABORT`를 응답해 호스트 전송이 COMPLETED가 아니라 ERROR로 끝나게 한다(usbmuxd는 TX 오류로 장치를 내림 = 조용한 손상 대신 명시적 실패). 요청 하나를 여러 게스트 버퍼로 나누는 규약은 이 링크에 없어(헤더가 전체 길이를 담음) 거부가 유일하게 정직한 처리다. 게스트 드라이버가 written=0 버퍼를 어떻게 다루는지는 실제 macOS 게스트에서 확인하지 못했다.
- **시험 기준 분리**: `small_buf`는 '전송 성공'이 아니라 '예상된 거부' 시나리오: 장치가 거부했고(계수), 호스트 전송이 ERROR로 끝났고, 게스트가 손상된 메시지를 본 적이 없고, 스트림이 끝까지 가지 않았음을 확인하며 출력에도 EXPECTED REFUSAL로 표시. 나머지 시나리오는 이전처럼 전량·순서·내용 일치를 요구. 시나리오를 한 프로세스에서 이어 실행할 때 앞 시나리오의 연결을 끝내 shim 상태가 넘어가지 않게 함(big_buf가 small_buf 뒤에서 실패하던 것으로 확인).
- **실제 virtq 단일 6 GiB**: OUT 0x02 한 줄기 6,442,450,944 바이트, 21만 6천 패킷(16비트 순번 경계 여러 번 통과), 105 s(Linux), 유실·중복·순서 오류·부분 전송·링 드롭 0. 모의 링 게스트의 앞선 2 GiB×3 결과와 별개의 실행이다. CI에서는 계속 64 MiB 기준이며 6 GiB는 `HV_STREAM_MB_SINGLE=6144 tools/usb-stream-test.sh`로 수동.

## 후속 68 — 복원 재개·체크포인트 검토 (검토 4bfb351e): 구현 없음, 소스 근거만
- **소스 확인**: ① idevicerestore에는 재개 옵션이 없다(소스에 resume 처리 없음). 이미지는 restored의 DataRequest에 응답해 FileData 조각을 연속으로 보내고 FileDataDone으로 끝내는 스트림이며 바이트 위치 프로토콜이 없다. ② Henge의 `hv_vm_snapshot`은 화면 캡처(BGRA)이지 CPU/RAM/장치 상태 저장이 아니다. VM 상태 저장·복구 구현은 코어에서 찾지 못했다(`save_state`류 없음). ③ usbmuxd 연결 창·순번은 호스트 프로세스 메모리 안의 상태라 VM만 되살려서는 맞지 않는다.
- **판단**: 중간 이미지부터의 이어받기(바이트 단위), 스냅샷 기반 개발 모드는 새 직렬화 계층이 필요한 큰 작업이며 이번에 시작하지 않았다. 실패 단계 재시도는 restored 쪽 상태(진행 중인 DataRequest)가 죽은 뒤에는 같은 세션에서 불가능할 가능성이 높으나 이는 프로토콜 지식에 따른 추정이고 이 저장소에서 시험하지 않았다.
- **현실적으로 이미 바뀐 것**: USB 코드 수정 시 복원을 반복하지 않도록 `tools/usb-stream-test.sh`(실제 virtq 6 GiB 포함)와 iPad 참조 앱이 같은 경로를 수십 초~수 분에 재현한다. 복원 중간 단계의 체크포인트·이어서 실행 메뉴는 구현하지 않았고 G7 화면에 비활성 표시도 넣지 않았다(미착수).

## 후속 69 — 거부 응답(ABORT) 누락 수정 + usbmuxd 전송 경로 전용 시험 (검토 cc08898f)
- **실제 결함(`devices/virtio_usb.c deliver_requests`)**: 한 번의 전달 주기에서 거부된 요청의 끝점을 `refused[16]`에 모았다. 요청 링은 256개라 게스트가 작은 버퍼를 17개 이상 올려 두면 17번째부터는 버려지는데 ABORT가 나가지 않았다. 특히 17번째 거부가 처음 보는 끝점이면 그 끝점의 전송이 응답 없이 대기하게 된다. 끝점당 비트(`ep_bit`, 이미 손실 응답 추적에 쓰던 것)로 모아 개수 제한 없이 끝점마다 ABORT 1개를 보내도록 바꿨다.
- **시험(`many_refused`, 실제 virtq)**: OUT 1에 20개, OUT 2~15에 1개씩 모두 8바이트 버퍼로 거부되게 한 뒤 15개 끝점이 모두 ABORT를 받는지 확인. 옛 코드에서는 15개 중 1개만 받아 실패, 수정 후 15개 모두 통과(plain·ASan). IN 요청은 페이로드가 없어 8바이트 버퍼에도 들어가므로 거부되지 않는다(올바른 동작이며 시험이 이를 반영).
- **usbmuxd 전용 시험(`tools/usbmuxd-send-test.sh`)**: `device.c`의 `send_packet`과 `usb.c`의 `usb_send_ex`/`tx_callback`을 모의 libusb 위에서 실행(제출 실패를 지정할 수 있고 완료 상태를 시험이 직접 부여). 확인 항목: ① 제출이 거부된 패킷은 순번을 쓰지 않고 버퍼는 한 번만 해제 ② 큐에 들어간 패킷은 ZLP가 실패해도 순번을 쓰고 버퍼는 전송이 소유(이중 해제 없음) ③ COMPLETED 외 6가지 상태(ERROR·TIMED_OUT·CANCELLED·STALL·NO_DEVICE·OVERFLOW)는 모두 장치를 죽은 것으로 표시하고 한 번만 해제 ④ ZLP가 필요한 크기(512 배수)에서 두 전송이 모두 완료·해제 ⑤ 거부된 패킷 앞뒤로 선로 순번이 0,1로 구멍 없음 ⑥ SETUP이 카운터를 초기화, 프로토콜 1은 순번 없음, MTU 초과는 제출 전 거부. plain과 ASan+LeakSanitizer 두 가지로 실행.
- **그 시험이 찾은 실제 결함**: `usb_send_ex`에서 ZLP 제출이 실패하면 ZLP용 1바이트 버퍼가 해제되지 않고 새고 있었다. 수정(`free(buffer)`) 전 `usb.c`에서는 LeakSanitizer가 1바이트 누수로 실패, 수정 후 통과.
- **범위 표기**: 모의 libusb 위의 단위 시험이며 실제 기기·macOS 게스트·Y700 복원은 포함하지 않는다. 이 수정이 Cryptex 44.5% 정지의 원인이라는 증거는 아니다(지금까지의 로그에는 "does not fit"·lost·usb_send 오류 줄이 없었다). 기기 시험은 여전히 필요.

## 후속 70 — 엔진 CI가 이 브랜치에서 돌지 않던 문제 (정정)
- **발견**: `android-engine.yml`(USB 스트림 시험, usbmuxd 시험, G7 복원 시험, 소스 규칙 검사를 포함)은 `research/android-port` 푸시에서만 자동 실행되도록 되어 있었다. 이 브랜치(`research/g7-integ-apk`)에서는 한 번도 자동으로 돌지 않았고, 후속 63~68의 USB 시험은 호스트에서 직접 돌린 결과였다. APK·IPA 빌드 성공은 이 시험들의 CI 통과를 뜻하지 않았다. 이전 보고에서 시험을 'CI 검증'처럼 읽힐 수 있게 쓴 부분은 이 정정으로 호스트 검증으로 고쳐 읽어야 한다.
- **조치**: 워크플로 트리거에 이 브랜치를 추가하고 수동 실행도 했다. 처음 실행에서는 USB 시험 이전의 소스 규칙 검사(`check-no-test-flags.sh`)가 실패했다. 이 브랜치의 ledger·한국어 복원 안내서·AIR 캡처 시험이 G7 실행 클래스 이름을 쓰는 것을 허용 목록이 모르고 있었기 때문이며, 허용 목록에 세 파일을 추가했다. 이후 실행(46241702050)은 android-ndk·linux-arm64 모두 성공, USB 스트림 시험(모의 링·실제 virtq, plain·ASan), usbmuxd 전송 시험(plain·ASan+LSan), `many_refused`가 CI에서 실행되어 통과했다.

## 후속 71 — OUT 완료 규약 확인 + G7 화면에 전송 중 파일 이름 표시 (검토 3d2a9cc6)
- **E 항목(COMPLETED인데 actual_length 부족)**: `host/libusb_shim.c`는 OUT 전송을 모든 조각의 응답을 받은 뒤에만 COMPLETED로 끝내며 이때 `actual_length`를 항상 `t->length`로 보고한다(응답에 바이트 수가 없으므로 부분 완료를 만들 수 없다). 부분 길이는 IN에서만 정상적으로 생긴다. 그래서 `usb.c tx_callback`이 상태만 보는 것은 이 규약과 모순이 없다. 코드 변경 없음, 실기기 로그에서 이상이 보일 때만 재검토.
- **UI 3단계 일부(G7Progress)**: 복원 도구의 `Sending <종류> for <이름>...` 줄에서 이미지 이름을 읽어 '이미지 전송' 단계 행에 `이미지 전송 · <이름>`으로 표시한다. 실패 줄(`Sending file data for … failed`)은 이름으로 쓰지 않고, 새 실행은 이름을 지운다. 전체 크기는 이 로그 줄에 없어서 표시하지 않았다(러너가 크기를 출력해야 함). `tests/java/G7ProgressTest.java`에 4건 추가, 전체 통과.
- **범위 표기**: 호스트 Java 시험까지. 기기에서 실제 복원 로그에 그 줄이 나오는지는 미검증. 실행 환경 한계로 GPU(Compute 203, FS -13, Barrier)·입력장치·iPad 2단계는 이번에 착수하지 못했다.

## 후속 72 — 병렬 에이전트 1차 병합 (D 입력, F iPad 2단계, A Compute, C 동기화, G 텍스처; H UI는 진행 중)
- **D(Henge)**: `inject move`(버튼 없는 포인터 이동, 새 이동이 이전 이동을 대체), 키 이름 6개, Android 키→게스트 키 매핑·하드웨어 키·hover 이동, 미리보기 클릭 기본 켬. 호스트 시험 통과. 기기 미검증, `G7ExecActivity`는 APK 빌드에서 처음 컴파일된다. 포인터 오버레이 렌더링과 절대 좌표 장치는 미구현.
- **F(Henge)**: 안드로이드 실패 번들 ZIP 가져오기(순수 C 파서, CRC·deflate 검증), 기본 MSL 5종 Metal 실행·PNG 저장, 결과 ZIP 내보내기. 원시 AIR·SPIR-V는 Metal 공개 API로 실행 불가라 사유만 기록. 호스트 C 시험 통과, Swift·Metal은 CI·기기 미검증.
- **A(lagfx)**: arm64 compute 세그먼트 디코더·실행(`LAGFX_ARM64_COMPUTE=1`과 `LAGFX_ARM64_EXEC=1` 둘 다 켰을 때만). 필드 순서가 확정되지 않은 태그는 '가정 레이아웃'으로 표시, 모르는 상태 변경 태그에서는 dispatch를 건너뜀. lavapipe 호스트 시험 통과. 기본 꺼짐이므로 기기 동작은 바뀌지 않는다.
- **C(lagfx)**: 무한 대기(`vkDeviceWaitIdle`·UINT64_MAX)를 유한 대기+retire로 교체, 신호 없는 fence 2회 후 장치를 영구 lost로 표시하고 이후 제출을 즉시 거절, blit 배리어 교체. **동작 변경**: 완료 큐 하드 타임아웃 기본값이 꺼짐(0)에서 30000 ms로 바뀜. S8에서 정상적으로 느린 draw를 실패로 처리할 위험이 있어 기기에서 확인 필요(환경변수 0으로 끌 수 있음).
- **G(lagfx)**: 공용 픽셀 변환(반올림), 4K readback 크기 64비트 계산, R8G8 readback이 4바이트로 잘못 계산되던 오류 수정. 422f 평면 배치는 근거가 없어 가정 그대로(코드 변경 없음). 4K는 lavapipe까지만 검증.
- **병합 검증**: lagfx 병합 후 전체 meson 시험 207 통과, 0 실패, 1 건너뜀. `tests/meson.build`에서 A·C·G의 항목이 겹쳐 수동으로 합쳤다. Henge는 D 병합 후 입력·런처 시험과 규칙 검사 통과, F 병합 후 `ios/RefTest/tests/run.sh` 통과. lagfx SHA를 15d2f2a로 올려 APK를 다시 빌드한다.
- **B(FS -13)**: 이 병합에 없음(아직 보고 안 됨).

## 후속 73 — 병렬 에이전트 2차 병합 (B 셰이더 축소, H UI 3단계) + 반복 단계 행 수정
- **CI 정정**: 1차 병합 커밋(9c4ff9b)에서 APK·엔진 CI가 실패했다. D가 넣은 `getCurrentFocus() instanceof EditText`가 '활동에 입력창 없음' 소스 규칙에 걸렸다(이 활동에는 입력창이 없어 검사가 불필요). 제거했다. 호스트에서 개별 에이전트 브랜치만 시험했을 때는 보이지 않던, 병합 후에만 나타난 실패다.
- **B(lagfx)**: SPIR-V 후처리 패스 `lagfx_spv_dce`(읽히지 않는 Function 변수·그 store, 결과가 안 쓰이는 순수 명령, 호출되지 않는 함수·미사용 타입 제거). 캡처한 UberShader fs 기준 353,900 → 255,288 B(-27.9%), Function 변수 3,135 → 367, spirv-val 통과·재실행 불변. **기본으로 켜져 있어 모든 셰이더 번역에 적용된다**(`LAGFX_NO_SPV_DCE=1`로 끔). Adreno 840의 -13이 이 축소로 사라지는지는 기기 증거가 없어 알 수 없고, fbfetch 선언·VariablePointers·OpUndef 가설은 건드리지 않았다. lavapipe는 원본도 성공하므로 -13 재현이 아니다.
- **H(Henge)**: 단계 전환 시 이미지 이름·전송 카운터 초기화, '현재 전송량/전체 크기·MB/s' 파싱, 복원 전용 진행 화면(`updateRunScreen`, 단계 ✔/▶/·), 복원 성공 시 부팅 메뉴로 이동(부팅 자동 시작 안 함), `in_progress` 쌍 가드(확인 후 격리), 메인 화면 격리 버튼, 설치 쌍별 실제 저장공간, preflight·저장공간·요약 계산을 백그라운드 스레드로 이동. 스크롤 정지의 원인은 **확정하지 못했다**(2초마다 UI 스레드에서 파일 검사가 돌던 것이 후보일 뿐). 러너가 복원 중 바이트 수를 내보내지 않아, 전송량은 복원 도구가 성공 중에도 `(sent a/b)` 줄을 출력할 때만 보인다(기기 미확인). 전체 진행률은 퍼센트가 아니라 '단계 k/N'.
- **반복 단계 표시 수정(Y700에서 확인된 표시 오류)**: 복원 도구가 `UPLOAD_IMG`를 파일시스템 단계 뒤에 다시 쓰면, 이전에는 첫 번째 행만 갱신되어 맨 위 이미지 전송 행에 진행률이 표시됐다. 이제 단계에 들어갈 때마다 독립된 행을 만든다(같은 단계가 반복되면 `이미지 전송 1차`, `2차`). 각 행이 자기 소요 시간·파일 이름을 가진다. 회귀시험: Y700 순서(DETECT…UPLOAD_IMG, UPLOAD_FS, VERIFY_FS, UPLOAD_IMG)에서 11%가 2차 행에만 붙는지 확인. 복원 실행 로직은 건드리지 않았다.
- **병합 검증**: lagfx(A·C·G·B 병합) 전체 meson 208 통과·0 실패·2 건너뜀. Henge는 G7 런처 시험 전체, 소스 규칙 두 가지, 입력 시험 통과. LAGFX_SHA 갱신.
74. **E1(Y700 USBMUX 순번 오류) 진단 추가 + 단계 시간 집계 수정**
- **오류 방향 정정**: "duplicate packet. Expected N received M"은 게스트(복원 대상 쪽)가 호스트가 *보낸* 패킷에 대해 내는 메시지다. 호스트 수신·조립 결함이 아니라 호스트→게스트 송신 순번 문제다. 원인은 아직 모른다(실패 위치가 44.54%→54.86%로 달라져 고정 오프셋이 아니라 경합/순서 문제로 보임). 기대 순번을 바꾸거나 오류를 무시하지 않았다.
- **추가한 진단**: `devices/virtio_usb.c`가 게스트로 쓰는 OUT 페이로드의 mux tx_seq 단조성을 검사하고 어긋나면 `virtio-usb: SEQUENCE written to the guest broke: after A came B`와 최근 이력을 남긴다; `drain_responses`를 `rsp_mu`로 잠금(이전엔 잠금 없는 static 요소 사용); usbmuxd `device.c`에 최근 송신 64개 링과 "duplicate packet" 수신 시 덤프. 시험: `seq_check` 시나리오(일반+ASan 통과).
- **단계 시간 집계 버그(네이티브)**: `g7ph_times`가 단계의 *처음 본 시각*부터 '다음으로 처음 본 단계'까지로 계산해, 재진입(FUD/UPLOAD_IMG)이 있으면 VERIFY_FS=847.6, UPLOAD_IMG=2.6처럼 틀렸다(실제 VERIFY_FS ≈ 86 s). 이제 방문마다 합산하고 재진입 단계는 `(2x)`로 표시, `prev_secs`는 방금 끝난 방문 기준. Y700 순서 회귀 시험 추가(ASan/UBSan 통과).
- **미해결**: 원인 미확정(다음 Y700 실행 로그의 SEQUENCE/tx-ring 줄 필요), 호스트 시험만 했고 기기 미검증.
75. **S26 E2(1차): 정체 판정 보강 — `io_quiet`**
- S26 로그: 디스크 완료 수가 4698에서 멈추고 RSS 1547→50 MiB, 스왑 ≈2 GiB인데도 `g7-alive`는 guest_blocks가 늘어 `progress=yes`였다. `g7-alive` 줄 끝에 `io_quiet=<s>s`(디스크 완료·USB 명령이 마지막으로 움직인 뒤 초)를 추가했다. `progress`의 의미·`g7-stall` 조건은 그대로, Java 모니터 정규식(`.*$`)과 호환.
- 시험: 호스트 `test_g7_watch`(ASan/UBSan) 통과. 기기 미검증.
- **미착수(증거 필요)**: 자식 프로세스 CPU 제한(limit=25), 스왑 밀림, foreground service/프로세스 중요도, SHA-256 속도 차는 코드만으로 원인 확정 불가. 서브에이전트(격리 작업 트리)는 권한 거부로 못 돌려 E2는 여기까지만 했다.
76. **E1 use-after-free 수정, E2 복원 경로 서비스 보호 (검토 74·75 반영)**
- **E1 (확인된 소스 결함)**: `send_packet()`이 `usb_send_ex()`에 버퍼를 넘긴 *뒤* 그 버퍼에서 `tx_seq`를 읽었다(큐에 들어간 버퍼의 소유권은 전송에 있고 완료 콜백이 먼저 free할 수 있음). 이제 넘기기 전에 값을 확보한다. 시험 8 추가: 제출 안에서 즉시 완료(콜백이 free)하는 mock. 예전 순서로 되돌리면 ASan이 `heap-use-after-free device.c:263`로 실패, 수정본은 통과(plain+ASan/LSan). 이 결함이 Y700 순번 오류의 원인이라는 증거는 없다(진단 줄 자체의 읽기였고 동작 경로는 아니었음).
- **E2 (소스에서 확정)**: 포그라운드 서비스·WakeLock(`G7RunService`)은 복제본 부팅 경로(`G7CloneBoot`) 세 곳에서만 시작됐고, **복원 경로(`G7ExecLauncher.start`)는 시작하지 않았다.** 두 기기 로그에도 `foreground service`/`wakelock` 줄이 없다. 복원 시작 시 서비스를 시작하도록 하고, 서비스의 '실행 중' 판단을 `G7ExecLauncher.hasLiveRun()`(복원+복제본)으로, 상태 줄(`runner_oom_score_adj` 등)과 `g7-service:` 로그 줄을 복원 실행에도 쓰게 했다. 알림 제목을 "Henge 실행 중"으로 일반화.
- **검증**: usbmuxd 시험 plain+ASan 통과, G7ExecLauncher Java 시험·소스 규칙 두 가지 통과. `G7RunService`/`G7ExecActivity`는 Android 클래스라 호스트에서 컴파일 못 함 → CI APK 빌드로 확인 필요. 서비스가 S26의 스왑·child CPU 제한을 실제로 막는지는 기기 미검증(서비스 보호는 cached 상태/freeze 방지이며, OS의 자식 프로세스 CPU 정책까지 면제하는지는 모름).
77. **S26: 서비스 '요청 승인'과 '실제 활성화' 구분 (검토 76 반영)**
- `G7RunService.isActive()/lockHeld()`(startForeground 성공~onDestroy, WakeLock 보유)를 추가. 복원 시작 3초 뒤 복원 로그에 `g7-service: after 3 s: foreground_active=<0|1> wakelock_held=<0|1>`을 남기고, 하나라도 0이면 화면에 주의 문구를 띄운다. 실행 자체는 막지 않는다(서비스가 거부되는 기기에서 복원을 아예 못 하게 되는 것은 사용자 정책 결정이라 보류; 서비스 활성화 후 실행기를 시작하는 구조는 미구현).
- 비교 기준: 새 S26 로그의 `g7-mem`(t=30/60/90/120s)을 기존 로그(RSS 810→1547→436→50 MiB, swap 600→2043 MiB, disk_done=4698에서 정지)와 같은 시간축으로 대조하고, `runner_oom_score_adj`·`app_oom_score_adj`는 `status:` 줄(60 s 간격)에서 읽는다. WakeLock·서비스가 스왑·자식 CPU 제한을 막는다고 단정하지 않는다.
- 호스트에서 컴파일 못 하는 Android 코드 → CI APK로 확인 필요.
78. **Y700 USBMUX: 전송 경로 정확성 점검(검토 '근본 해결' 반영)** — 병렬 전송량 유지, 비교용 모드는 기본 꺼짐
- **고친 것(소스에서 확인된 결함)**
  1. `hv_virtq_push`: used 링에 닿지 못해도 outstanding 상태를 먼저 해제하고 호출자에게 알리지 않았다. 이제 링 확인 후에만 상태를 풀고 `0/-1`을 돌려주며, `deliver_requests`는 실패 시 그 엔드포인트에 ABORT(정상 완료로 처리하지 않음). 다른 호출자는 반환값을 무시해도 동작 동일.
  2. `deliver_requests`: `hv_virtq_write`의 실제 기록 길이를 검증하지 않았다(게스트 메모리 일부가 매핑되지 않으면 짧게 쓰고도 정상 완료). 이제 `6+payload`와 다르면 버퍼를 빈 채로 돌려주고 ABORT, 카운터 `out_short`. 시험 `short_session`(buffer 뒷부분 미매핑 → ABORT).
  3. used 인덱스 갱신을 fence+memcpy에서 `__atomic_store_n(RELEASE)`로(2바이트 정렬일 때; 아니면 기존 방식).
  4. **연결 세션 귀속**: 벌크 전송이 `hv_vusb_send`/`hv_vusb_recv`로 '현재' 세션을 쓰고 있어, 전송 도중 연결이 재설정되면 옛 전송의 조각이 새 연결 스트림에 들어가거나 새 연결의 응답을 받을 수 있었다. `hv_vusb_send_bound`(같은 락 아래에서 세션 확인 후 큐잉)와 `hv_vusb_recv_ex(..., d->session)`으로 전송이 제출된 연결에만 묶었다. 시험 `session_bind`(옛 세션 조각 거부, 옛 세션이 새 응답 못 받음).
  5. 앞 단계: `send_packet`의 해제된 버퍼 읽기(UAF) 수정(ledger 76).
- **확인했지만 결함이 아닌 것/바꾸지 않은 것**: `g_active[]`는 쓰기만 하고 어디서도 역참조하지 않아 해제된 전송 객체를 읽는 경로가 없다(주소만 남음). `hv_virtq_pop`의 '이미 outstanding인 head 재등장'은 게스트의 프로토콜 위반이며 거부하면 큐가 멈추므로 경고를 유지(동작 불변). 게스트 JIT의 메모리 배리어 구현은 이번에 검토하지 못했다.
- **비교 시험용(기본 꺼짐, 해결책으로 채택하지 않음)**: `HV_USB_OUT_WINDOW=N`(OUT 미완료 조각 수 제한), `HV_VUSB_SINGLE=1`(poll 틱만 큐 처리), `HV_VUSB_VERIFY=1`(전달한 요청을 게스트 메모리에서 되읽어 비교, 불일치 시 ABORT+`GUEST MEMORY MISMATCH`).
- **시험(호스트)**: `tests/test_usbmuxd_send.c` 9번 — 한 스레드는 16259바이트 데이터 패킷, 나머지 3스레드는 36바이트 ACK를 60000부터(16비트 순환 포함) 총 4만 개 동시 송신, 와이어 순번의 중복·누락·다음 번호 검사. **락 제거 시 3회 모두 실패(중복·누락 1~1474건), 적용 시 plain/ASan/TSan 통과(TSan 경고 0)**. 기존 1~8번(제출 실패·ZLP·즉시 완료 콜백) 유지. 처리량은 측정하지 않았다(제출은 비동기, 락 구간은 제출 호출까지).
79. **Y700 USB: 검토 77·78 후속 4건 + JIT 배리어 소스 확인**
- **응답 경로(`drain_responses`)**: 게스트가 보낸 메시지는 이미 읽어 복사했으므로 `hv_virtq_push` 실패와 무관하게 호스트로 전달한다(버리면 오히려 손실). 반환값은 확인해 `rsp_pushfail`로 세고 로그. 요청 경로의 짧은 기록/버퍼 부족 경로도 `out_pushfail` 집계.
- **세션 격리 완성**: (a) `libusb_shim.c run()`은 전송이 '현재 장치'인지 확인과 동시에 epoch를 잡는다(이전엔 확인과 epoch 취득 사이에 재설정이 끼면 옛 장치+새 epoch 조합). (b) `g_left` 읽기·저장, `g_outstanding` 증감·초기화는 모두 같은 epoch일 때만 — 옛 연결 전송이 새 연결의 남은 IN 데이터·카운터를 건드릴 수 없다(저장 못 한 데이터는 해제). (c) `drain_responses`/`deliver_requests`는 시작 시 세션을 잡고, 응답·ABORT는 `put_msg_s`로 같은 락 아래 세션이 그대로일 때만 등록(아니면 `stale_dropped`로 버림). 시험: ABORT/응답 세션 드롭(`session_bind`). **shim의 g_left/g_outstanding epoch 가드는 경합을 결정적으로 재현하는 시험을 만들지 못했다**(코드 검토 + 기존 USB 시험 무회귀만 확인).
- **중복 디스크립터(`hv_virtq_pop`)**: '게스트 위반'이라고 단정하지 않는다. outstanding head를 다시 가리키는 avail 항목은 내주지 않고(첫 요청 버퍼를 덮어쓰지 않도록) 제자리에 두고 다음 notify/poll에서 다시 본다(이전 lap의 슬롯이 먼저 보인 경우는 저절로 풀림). `HV_VIRTQ_DUP_WAIT`(2000)번 봐도 그대로면 게스트의 반복으로 보고 건너뛴다(로그+`dup_skipped`), 원래 요청은 소유권 유지. 시험 `dup_head` 3건.
- **게스트 JIT 배리어(소스 확인만)**: DSB/DMB/SB는 번역 없이 호스트 명령으로 그대로 내보내고(`translate.c:1712`), LDAR/STLR/LDAXR는 `HV_MEM_ORDERED`/acquire 유지로 번역된다(`memop.h`, `translate.c:917`). 호스트가 ARM64라 순서가 그대로 보존된다고 보지만 **멀티 vCPU에서 avail/used/데이터/인터럽트 순서를 실제로 검증한 것은 아니다.**
- **시험(호스트)**: `tests/test_usbmuxd_send.c` 9번 — 한 스레드는 16259바이트 데이터 패킷, 나머지 3스레드는 36바이트 ACK를 60000부터(16비트 순환 포함) 총 4만 개 동시 송신, 와이어 순번의 중복·누락·다음 번호 검사. **락 제거 시 3회 모두 실패(중복·누락 1~1474건), 적용 시 plain/ASan/TSan 통과(TSan 경고 0)**. 기존 1~8번(제출 실패·ZLP·즉시 완료 콜백) 유지. 처리량은 측정하지 않았다(제출은 비동기, 락 구간은 제출 호출까지).
80. **검토 79 반영**
- **중복 디스크립터 판정을 '횟수'에서 '시간'으로**: `hv_virtq_pop`은 처리 중인 head를 다시 가리키는 항목을 내주지 않고 제자리에 두며, 같은 항목이 `HV_VIRTQ_DUP_MS`(1000 ms, 단조 시계) 동안 그대로일 때만 게스트의 반복으로 보고 건너뛴다(로그·`dup_skipped`). 호출 빈도와 무관. 이것이 '근본 해결'은 아니다: 호스트 쪽 가시성 문제가 아닌 게스트 위반이면 스펙이 허용하는 길은 NEEDS_RESET뿐인데 Apple 드라이버가 그것을 처리하는지 모르므로 쓰지 않았다.
- **완료 큐 반환 실패 후 상태**: `hv_virtq_push`가 실패하는 경우는 used 링에 닿지 못할 때뿐이고(큐 미설정/재설정 중), 이때 head는 outstanding으로 남는다. 가상 장치 재설정(`reset()`)이 모든 큐를 통째로 초기화하므로 그 상태는 재설정과 함께 사라진다. 같은 메시지를 다시 처리하는 경로는 없다(pop이 이미 항목을 소비). 별도 복구 큐는 만들지 않았다.
- **`stale_dropped`**: 락 해제 뒤 증가시키던 것을 락 안으로 옮김(다른 신규 카운터는 각자 락 아래: out_*는 d->mu, rsp_pushfail은 rsp_mu).
- **JIT 정정**: 앞 보고의 'LDAR/STLR/LDAXR은 acquire로 번역'은 부정확한 표현이었다. 실제로는 ORDERED 종류(LDAR/STLR/LDLAR/STLLR, LDAPUR/STLUR)는 **같은 명령어를 주소 레지스터만 바꿔 그대로 내보낸다**(`translate.c:1161`, imm9만 제거): LDAR은 LDAR(acquire), STLR은 STLR(release). LDAXR은 acquire를 유지하도록 별도 처리(`translate.c:917`). 멀티 vCPU에서 Virtqueue 데이터·인덱스·완료·인터럽트 순서를 실제로 검증한 것은 아직 없다.
81. **검토 80 반영: 설명 정정과 멀티스레드 Virtqueue 순서 시험**
- **정정(원장 80)**: `hv_virtq_push`가 `-1`을 돌려주는 경우는 세 가지다: head가 큐 범위를 벗어남, head가 outstanding이 아님(이미 완료됐거나 준 적 없음), used 링에 닿지 못함. '재설정 중에만 실패'라는 설명은 마지막 경우에만 맞다. 앞의 둘은 장치의 로직 오류나 게스트의 잘못된 완료 요청에서도 생길 수 있고, 그때 요청 쪽 호출자는 ABORT로 끝낸다(응답 쪽은 이미 읽은 메시지를 전달하고 카운트).
- **중복 디스크립터 1초 대기는 임시 대응이다**(근본 해결로 분류하지 않음): Y700에서 실제로 중복이 일어나는지는 아직 모르며, 새 APK 로그의 `skipped as a repeat`/`leaving it for later` 줄이 있어야 판단할 수 있다.
- **새 시험 `ring_order`(호스트)**: poll 틱·vCPU식 notify·송신 스레드 3개 + 드라이버(release store로 게시, used는 acquire로 읽음)로 150000개 요청(16비트 인덱스 2회 순환)을 256칸 링에 흘려, 모든 요청이 정확히 한 번·순서대로·자기 바이트로 도착하는지 확인(통과; 중복/짧은 기록/완료 실패/잘림 0). 호스트 쪽 순서 보장의 시험이며 게스트 JIT 코드나 실제 Apple 드라이버의 메모리 순서를 증명하지 않는다.
82. **검토 81 반영: 장시간·ASan·TSan·재설정 경합 시험, TSan이 찾은 실제 경합 수정**
- **TSan 발견(실제 결함, 수정함)**: `hv_virtio_interrupt`/`hv_virtio_config_changed`(장치 스레드: poll 틱, 다른 vCPU의 notify)와 게스트의 ISR 읽기(`bar_read`)가 `isr`와 인터럽트 선을 락 없이 바꿨다. 읽기가 옛 값을 돌려준 뒤 그 사이에 설정된 비트를 지우고 선을 내리면 **인터럽트 하나가 사라질 수 있다**(게스트가 used 링을 훑지 않아 완료를 늦게 본다). `isr_mu`로 ISR 비트·인터럽트 선 변경을 묶음(reset 포함). 모든 virtio 장치가 쓰는 공통 코드. 이 경합이 Y700 순번 오류의 원인이라는 증거는 없다(사라지는 것은 완료 통지이지 패킷 중복이 아님).
- **시험(호스트)**: `tests/test_usbmuxd_send.c` 9번 — 한 스레드는 16259바이트 데이터 패킷, 나머지 3스레드는 36바이트 ACK를 60000부터(16비트 순환 포함) 총 4만 개 동시 송신, 와이어 순번의 중복·누락·다음 번호 검사. **락 제거 시 3회 모두 실패(중복·누락 1~1474건), 적용 시 plain/ASan/TSan 통과(TSan 경고 0)**. 기존 1~8번(제출 실패·ZLP·즉시 완료 콜백) 유지. 처리량은 측정하지 않았다(제출은 비동기, 락 구간은 제출 호출까지).
- **하지 않은 것**: 실제 ARM64 JIT 명령을 거치는 메모리 순서 시험(게스트 코드 실행 포함)은 구현하지 못했다. 호스트 쪽 시험이며 Y700에서 해결됐다는 뜻이 아니다.
83. **검토 82 반영: 큐 상태 동기화 확인 → 락 추가**
- **확인 결과**: `reset()`과 드라이버의 큐 설정 쓰기(`common_write`: 크기·주소·enabled)는 vCPU 스레드에서, `hv_virtq_pop/push`는 poll 틱·다른 vCPU·완료 스레드에서 호출되는데 **큐 상태(`HvVirtq`)를 보호하는 락이 없었다**(USB 장치의 `d->mu`는 이 둘을 막지 않는다). 64비트 주소는 반쪽씩 써서 찢어진 값을 읽을 수 있다. 이전 `ring_reset`은 USB **세션 변경**만 포함했고 virtio 장치 reset·설정 쓰기는 포함하지 않았다(정정).
- **수정**: `HvVirtio.q_mu`로 `common_write`(reset 포함)와 `hv_virtq_pop/push`를 직렬화. reset 때문에 outstanding 상태가 지워진 뒤의 push는 이미 `-1`(ASSERT 아님)로 끝나고 요청 쪽은 ABORT.
- **시험**: `ring_reset`에 드라이버식 큐 설정 쓰기 스레드(같은 값을 MMIO 경로로 반복)를 추가. 락 제거 상태에서 TSan 경합 3건, 락 적용 후 0건(수정 전후 비교). usb-stream plain·usb-faults 통과. **완전한 virtio reset 후 드라이버 재초기화를 흉내 내는 시험은 만들지 못했다.**
- **미확인**: 인터럽트 설정 이후의 전체 경로(PCI→GIC→vCPU)의 동기화는 이번에도 증명하지 않았다.
84. **Y700 실기기 로그(g7_run_1795947718682)로 확정한 원인: send_packet의 송신 순번 경합**
- **로그 근거**: tx-ring에 `n=57601 seq=57600 len=16259`와 `n=57602 seq=57600 len=36`(같은 번호 2회), 다음이 `seq=57602`(57601 누락). virtio-usb의 SEQUENCE 검사(`after 57600 came 57600`)와 게스트의 `Expected 57601 received 57600/57602/57603…`가 같은 지점에서 일치. 즉 **호스트 송신 단계에서 이미 중복 번호가 만들어졌다**(게스트 오독 아님).
- **원인**: `send_packet()`이 `tx_seq` 읽기→헤더 생성→`usb_send_ex`→`tx_seq++`를 한 단계로 묶지 않았다. 호출은 클라이언트 스레드(`device_client_process`가 `device_list_mutex`를 풀고 `send_tcp`로 데이터 송신)와 USB 수신 쪽(`device_data_input`의 ACK)에서 동시에 올 수 있다. 내가 전에 `tx_seq++`를 "USB 전달 성공 뒤"로 옮긴 변경(제출 실패 시 번호 구멍 방지)이 경합 구간을 헤더 생성~제출 완료로 넓혔다. 원래 코드도 락은 없었으므로 이전 44.54%/54.86% 실패가 모두 이것이었는지는 **확정하지 않는다**.
- **수정**: `struct mux_device.tx_mu`(device_add에서 init, device_remove에서 destroy). `send_packet`에서 순번 읽기·헤더 생성·`usb_send_ex`·`tx_seq++`·tx-ring 기록을 tx_mu 한 번으로 보호(제출은 비동기 그대로, 완료 대기 없음). `rx_seq`는 수신 스레드가 쓰고 송신 쪽이 읽으므로 relaxed atomic. 락 순서: tx_mu 안에서 다른 락을 잡지 않는다(`usb_send_ex`는 libusb 제출+자기 collection만), libusb 완료 콜백은 별도 이벤트 스레드라 send_packet에 재진입하지 않는다.
- **시험(호스트)**: `tests/test_usbmuxd_send.c` 9번 — 한 스레드는 16259바이트 데이터 패킷, 나머지 3스레드는 36바이트 ACK를 60000부터(16비트 순환 포함) 총 4만 개 동시 송신, 와이어 순번의 중복·누락·다음 번호 검사. **락 제거 시 3회 모두 실패(중복·누락 1~1474건), 적용 시 plain/ASan/TSan 통과(TSan 경고 0)**. 기존 1~8번(제출 실패·ZLP·즉시 완료 콜백) 유지. 처리량은 측정하지 않았다(제출은 비동기, 락 구간은 제출 호출까지).
- **미확인**: 새 APK로 실기기 복원 성공은 미검증. 기존 UPLOAD_FS 2% 정체는 이 순번 오류 이후의 상태로 보이나 별도 회귀 가능성은 새 APK 로그로 확인해야 한다. hv_txring 덤프 읽기는 여전히 락 없는 진단 경로.
85. **이미지 전송 UI: 실제 로그 형식과 파서가 맞지 않던 문제 수정**
- **확인**: `G7Progress`는 `Sending <kind> for <name>...` 형식만 파일명으로 읽었는데, 실제 복원 도구 로그(Y700 g7_run_1795947718682)는 `Sending Ap,SystemVolumeCanonicalMetadata now (64489841 bytes)...`이고 이어서 `Ap,SystemVolumeCanonicalMetadata:  50.1%`를 찍는다. 그래서 실기기에서는 이미지 파일명이 화면에 나온 적이 없었고, 서로 다른 이미지가 모두 "이미지 전송 N차"로만 보였다(검토 지적과 일치). 또 `Sending` 줄이 `g7-step: UPLOAD_IMG`보다 먼저 나와 단계 전환 때 이름이 지워지는 순서 문제도 있었다.
- **수정**: `G7Progress.feed`가 `Sending NAME [now] (N bytes)`로 이미지별 크기를 기억(단계 전환에도 유지)하고, `NAME:  x%` 줄에서 이름과 이미지별 퍼센트를 갱신한다(`Uploading:` 줄은 제외). 복원 화면은 `이미지: NAME (61.5 MB) 50.1%`를 보여준다. 다음 이미지가 오면 이름·크기·퍼센트가 바뀐다.
- **시험(호스트)**: `tests/java/G7ProgressTest.java`에 실제 로그 형식 3건 추가, `tools/g7-exec-launcher-test.sh` 통과. 화면 확인은 새 APK 실기기에서 해야 한다(미검증).
86. **Y700 복원 성공 반영 + 이미지별 전송 이력**
- **실기기 결과(사용자 화면, g7_run_1795949014616.txt)**: 전체 14:02, outcome=SUCCESS_SIGNAL, last_step=100, pair=done, g7-exit=0, steps_seen=11, files=disk:written,gpt,aux-ok. 앱 PACKAGE_UPDATED 19:43:30, 실행 시작 약 19:44:47 → 84 APK(02ee934, 19:42 빌드) 설치 뒤 첫 실행과 시각이 맞는다. **로그 머리말의 커밋은 아직 보지 못했으므로 "84 APK에서 성공"은 정황이며 확정이 아니다.** 순번 수정이 성공의 원인이라는 것도 1회 실행으로는 증명되지 않는다(이전 실패도 매번 같은 지점이 아니었다). 전에 "새 APK로 처음부터 다시 돌려야 한다"고 한 보고는 이 성공 결과를 보기 전의 판단이었고, 이제 복원 재시험은 필요 없다.
- **이미지별 전송 이력**: `G7Progress`에 이미지 한 번의 전송마다 독립 기록(이름·크기·퍼센트·시작/마지막 시각)을 둔다. 다른 이미지가 오면 이전 기록은 그대로 남고(덮어쓰지 않음), 같은 이름이 다시 시작되거나 퍼센트가 되돌아가면 새 기록에 `재전송` 표시. 한 줄: `이름 (크기 MiB) 퍼센트 경과 평균 MiB/s 완료|진행 중|중단·다음 이미지로`. 단위는 전부 MiB(÷1048576)로 통일(앞서 "MB"로 잘못 표기했던 것 수정).
- **시험(호스트)**: `G7ProgressTest`에 3건(완료 기록 유지·진행 중 기록의 경과·MiB/s·재전송 표시) 추가, 통과. 화면 확인은 미검증.
- **refused_destinations=3**: `g7_runner_real.c`가 `ns.denied`(목적지 정책이 거부한 네트워크 연결 수)를 그대로 찍는다. 3건이 어떤 호스트인지는 요약 줄만으로 알 수 없고, 실행 로그의 거부 출력(docs/g7-new-destinations.md 절차)을 봐야 한다. 로그 원문 필요.
87. **검토 86 반영(UI 두 가지)**: ① 같은 이미지의 100% 보고가 반복돼도 재전송으로 보지 않는다 — 새 기록은 새 `Sending NAME (N bytes)` 줄(또는 다른 이름·퍼센트 역행)에서만 시작. ② 평균 속도는 진행률×전체 크기÷경과로 계산한 값이라 화면에 `≈… MiB/s(진행률 기준 추정)`로 표시(실제 바이트 계측 아님). G7ProgressTest 통과(호스트). 실기기 화면 미검증.
88. **키보드 주입 확장(입력 경로 D)**: 호스트 `input_inject.c` KEYS에 a–z, 0–9, 구두점, F1–F12 추가. Android `G7InputMap.keyNameForAndroid`/`keyChord(keyCode, metaState)`가 `cmd+ctrl+alt+shift+키`를 만들고, `G7ExecActivity.dispatchKeyEvent`가 사용. 러너 필터는 이름 최대 4개(`{0,3}`)라서 수식키 4개를 모두 누르면 Alt를 뺀다. 호스트 시험: `test_input_inject`(ASan/UBSan), `G7InputMapTest` 통과. 실기기 입력·게스트 소비는 미검증. "키보드 전달"을 켜고 실행 중이면 글자/숫자도 Android 쪽에서 소비된다.
89. **GPU 실제 실행 기본값 ON**: 기본값 OFF는 83번대 이전부터 있던 것(84번 신규 회귀 아님). 대화상자가 매 시작마다 값을 저장해서, 저장된 false가 선택인지 옛 기본값인지 구분되지 않는다. 그래서 새 키 `gpu_exec_v2`를 도입하고 옛 `gpu_exec`는 무시한다(업그레이드 시 한 번 ON, 이후 사용자가 끈 선택은 기억). `G7CloneBoot.GPU_EXEC_DEFAULT=true`, `gpuExecInitial(hasChoice, choice)`. 체크 상태→`LAGFX_ARM64_EXEC` 일치는 기존 `G7CloneBootTest`가 계속 시험(ON=1, OFF=변수 없음). 호스트 시험만; 대화상자 실기기 표시 미검증.
90. **GPU ON 부팅 로그(…764794, 84 APK)**: 이번에는 gpu_exec=ON이 맞게 적용됐다. 결과: 파이프라인 해시 09fbb7b8bbff30db의 FS(255,412 B, 13,803 instrs, 56 함수, loop 14, select 689)는 `vkCreateGraphicsPipelines`가 **24,993 ms** 걸린 뒤 VkResult 0(성공, -13 아님)으로 만들어졌고, 이 호출이 장치 락을 25 s 붙잡았다(dev_lock max 25,194 ms). 그 파이프라인의 첫 draw(target 1920x48, framebuffer_fetch=1)는 fence가 신호되지 않았고(2 s 대기, "not a slow guest"), 직후 `VK_ERROR_DEVICE_LOST`. 이후 `vkQueueSubmit failed (-4)` 56,547회(로그 34 MB), PVG swap은 8개뿐이고 모두 unresolved. macos_boot=not-determined. 즉 이번 막힘은 -13이 아니라 "거대 FS 컴파일 25 s + 실행 중 GPU 멈춤 → 장치 소실"이다. 증거 번들: `g7_aircapture/run-20261129-201244-794/pipefail_ceef4e05de456cda`, `pipefail_ec11767ed2949e94` (기기에 있음, 필요).
91. **검토 90 반영**: ① 수식키 4개+키 입력에서 Alt를 빼던 처리를 없애고 러너 필터를 이름 5개까지로 넓힘(호스트 입력 큐는 원래 8개). `G7InputMapTest` 통과. ② GPU 실행 상태 문구: 저장값 없음=`켜짐 … - 기본값`, 저장된 OFF=`꺼짐 (… 진단용 - 지난 실행에서 끈 값을 불러옴)`. ③ lagfx `lost_refused`는 atomic 반환값으로만 읽도록 수정, `queue_submit`이 소실된 장치에서 드라이버에 닿지 않고 DEVICE_LOST를 돌려주는 회귀시험 추가(`sync-guard-unit`). 전체 207→208 통과(첫 실행에서 1건 실패가 나왔고 재실행에서는 0건; 어떤 시험인지 못 잡아서 불안정 시험 가능성만 기록).
92. **로그 …820809(turnip 변형, GPU ON)**: 같은 FS `09fbb7b8bbff30db`가 31.8 s 컴파일(VkResult 0) 뒤 첫 draw(target 1920x48, framebuffer_fetch=1)의 fence 미신호. 이번엔 DEVICE_LOST 없이 exec 하나가 pending으로 남음(submit_failed=0), swap 8개 전부 unresolved. 드라이버 두 변형에서 같은 결과이므로 드라이버 고유 버그보다 이 셰이더/파이프라인 자체 문제일 가능성이 높다(증명은 아님). 소스 주석에 이미 Adreno 730에서 34 s·같은 패턴 기록이 있다. 컴파일은 `lagfx_pipeline_build_fallback`이 `channel_compute_dispatcher_drain` 안(장치 락 보유)에서 동기 호출한다. 락 분리는 draw가 파이프라인 핸들을 바로 쓰는 구조라 "빌드 중 해당 채널 drain 보류 후 재시도" 설계가 필요하다(명령 순서·완료 신호 보존). 미구현. 실기기에서 검증할 수 없는 큰 구조 변경이라 설계 확정 후 진행.
93. **전체 시험의 간헐 실패 추적(검토 92 요구)**: 전체 `meson test`를 반복했다. 실패한 시험은 매번 달랐다 — ① `command diagnostics (unit)`(SIGABRT, 0.20 s) ② `gpu sync guards (…lavapipe)`(SIGSEGV, 0.14 s; 출력은 `device_new:done`까지만, 첫 CHECK 전에 종료). 두 시험 모두 단독으로 반복하면 재현되지 않았다(diag-unit 단독 300회, 8병렬 1,200회, sync-guard-unit 단독 200회 모두 통과). 실패는 전체 시험을 병렬로 돌린 첫 실행에서만 나왔다. 부하 상황의 경쟁(lavapipe 스레드 포함 가능)으로 의심하지만 원인은 못 잡았다 — 원인 미확인, 불안정 시험 후보로 기록. 새 시험(`queue_submit` 소실 거절)과의 관계: ①은 그 시험을 쓰지 않는 다른 바이너리이고 ②는 첫 CHECK 이전에 죽으므로 새 시험이 직접 원인은 아니라고 본다(증명은 아님). 다음에 실패하면 코어/ASan 로그를 남겨야 한다.
94. **FS `09fbb7b8bbff30db` 호스트 재현 가능 범위**: 이 FS의 번들(`pipefail_*`)은 기기에만 있고 저장소·이 환경에는 없다(해시 검색 결과 원장 외 없음). `pipeline-repro`는 파이프라인 생성만 재현하므로 fence 미신호(실행 중 정지)는 재현하지 못한다. 번들이 오면 할 일: (a) 컴파일 전용 재현, (b) SSA 변환 전후 명령 수 비교, (c) 실행 재현(리소스·디스크립터·draw)을 `examples/`에 추가. 번들 없이 새로 확인된 사실만 기록: Y700에서 두 Turnip 변형 모두 같은 FS에서 정지, 화면 결과는 A8xx=검은 화면(DEVICE_LOST), 일반=수평 다색 노이즈(보고 기준 GPU FAULT 이후 데이터 게시) — 화면 게시 경로(fence 미완료 exec의 결과가 mirror surface에 복사되는지)는 코드 검토 필요.
95. **SSA 재시험 요청 철회(검토 93 반영)**: 앞 보고(92~94)에서 "다음 Y700 시험에서 SPIR-V SSA만 바꿔 비교"를 요청했지만, 원장 기존 기록(S26: OFF 17.5/26/28.6/36.5 s로 흔들림, ON 36.4 s 1회, SPIR-V 크기만 약 23% 감소, 실행 오류·화면은 변화 없음)을 먼저 확인하지 않은 요청이었다. 철회한다. 기존 기록상 OFF 컴파일 시간 자체가 17~37 s로 흔들려서 "SSA가 +108% 늦춘다"는 단정도 못 한다(ON이 1회뿐). SSA는 후순위로 내리고, 사용자에게 같은 시험을 다시 요청하지 않는다. 재시험이 필요해지면 바뀐 코드·가설·기대 효과를 먼저 적는다. 우선순위: fence 미신호 → 컴파일/장치 락 분리 → PVG surface 매핑·화면 게시 → 일반 Turnip 화면 깨짐 → Compute 203·422f → 입력 게스트 소비.
96. **보관본 삭제 정책(검토: g7-archive-002 0.0 MB·unknown·삭제 불가)**: 목록은 DB가 아니라 `vm/archives/` 폴더 검색(`G7Storage.inspect`)이고, `unknown`은 "상태 파일 내용이 state=in_progress/done이 아님, 또는 상태 파일 없음 + macos_* 파일 존재"일 때 나왔다. 변경: ① `Item`에 `detail`(파일별 논리·실제 크기, 바이트 포함), `measured`(크기 조회 실패 시 false, 화면 "측정 불가"), `forceable`, `reason`(ok/done/unknown_state_no_data/unknown_state_with_data/foreign_entry/not_dir/unreadable) 추가. ② 상태 불명이어도 데이터가 없으면(길이 0 이미지·상태 파일만) 일반 삭제 허용. ③ 상태 불명 + 실제 데이터는 새 `deleteArchivesForced`(화면의 "내역 확인 후 삭제"): 사용자가 본 `forceToken`(이름·상태·파일별 바이트)과 현재가 다르면 거부, 게이트(시작 스위치·실행 중·러너)·미완 격리 차단·이름 패턴 동일, done·낯선 파일 포함 폴더는 끝까지 불가. 알려진 파일만 같은 순서(상태 파일 마지막)로 삭제하므로 중간에 멈추면 남은 것은 일반 삭제 대상이 된다. ④ `reclaimable` 합계는 일반 삭제로 지울 수 있는 항목만. 호스트 시험: `G7ExecStorageTest` 16건 추가·통과. 소스 규칙 검사의 삭제 함수 수 3→4 갱신. **미확인**: 실제 기기의 g7-archive-002 내부 파일(어느 경우인지는 새 화면의 내역으로 확인), 화면 동작(Android 빌드·실기기).
97. **검토 96 보완(강제 삭제 확인 범위)**: ① 낯선 항목이 있는 폴더는 `measured=false`(그 파일 크기는 합계에 넣지 않았다고 목록에 표시). ② `reclaimableExact()` 추가, 화면은 측정 못한 항목이 있으면 "최소 … (일부 크기를 측정하지 못함)". ③ `forceToken`에 파일별 수정 시각·파일 키(`Files.readAttributes`의 fileKey)와 폴더 자신의 것을 포함(`Item.ident`): 같은 크기로 교체한 파일, 같은 이름으로 다시 만든 폴더를 거부. 파일 내용 해시는 하지 않음(대용량 디스크 때문; 같은 크기·같은 수정 시각으로 내용만 바꾸면 감지하지 못한다 — 한계). Android에서 fileKey가 null이면 수정 시각에만 의존한다. ④ `deleteArchivesForcedWith`는 폴더가 지금 일반 삭제 가능이어도 항상 토큰을 비교. 호스트 시험 7건 추가·통과(`G7ExecStorageTest`). **구분**: 시험 코드의 use-after-free(`arm64-completion-unit`, 시험이 mock을 먼저 해제) 수정은 엔진 안정성 개선이 아니다. 실제 엔진의 메모리 오류는 ASan 전체 시험에서 확인되지 않았다(간헐 실패 2건은 원인 미확인).
98. **Y700 Turnip 두 변형의 기능 비교(검토: Vulkan 호환성 비교 지시, 로그 …764794 대 …820809 실제 대조)** — `tools/vkdev-diff.sh LOG_A LOG_B`로 재현 가능. 같은 GPU(Adreno 725, driverID 18)이고 차이는 드라이버 빌드뿐: A = Mesa 27.0.0-devel(api 1.4.368, 적합성 1.4.6.1), B = Mesa 26.0.0(api 1.4.335, 적합성 1.4.0.0). 확장은 A 172개 대 B 143개, **B에는 없고 A에만 있는 것 29개**(B에만 있는 것은 0). 그래픽 실행과 관련 있는 차이: ① `VK_KHR_dynamic_rendering_local_read` — B에는 확장 없음(코어 1.4 기능만 `core1.4=1 ext=0`). 둘 다 `local_read_enabled=1`이고 함수 105/105가 해석됐으므로 코어 경로로 켜진다 — 이 경로가 framebuffer fetch(문제 FS가 쓰는 입력 어태치먼트)에 쓰인다는 점이 두 드라이버의 실행 차이 후보. ② `VK_KHR_maintenance5/6/7`, `VK_KHR_load_store_op_none`(B는 EXT만), `VK_KHR_shader_maximal_reconvergence`, `VK_KHR_shader_subgroup_rotate`, `VK_KHR_shader_float_controls2`, `VK_KHR_shader_quad_control`, `VK_EXT_mesh_shader` 등 A 전용. ③ 서브그룹: A min=32/max=128 + `requiredSubgroupSizeStages=0xf0`(32 고정 가능), B min=64/max=128 + `0x7fffffff`, `pin32=no`(32 고정 타일 커널 건너뜀). 서브그룹 기본 크기가 실제 FS 실행에 쓰이는지는 로그로 알 수 없다. ④ 서브그룹 연산 지원 단계: A는 모든 단계(0xff, TASK+MESH 포함), B는 0x3f(V+TC+TE+G+F+C)이고 `quadOperationsInAllStages` A=1/B=0. **한계**: 이것은 "기능 목록의 차이"이며 어느 차이가 fence 미신호나 다색 노이즈를 만드는지는 증명되지 않았다. 목록이 같아도 처리 결과가 다를 수 있으므로 같은 명령·같은 입력으로 결과를 비교하는 시험(검토 C/D)이 필요하고, 그 도구는 아직 없다. 호환성 표를 어느 Vulkan 함수가 어떤 인자로 호출되는지까지 만드는 전수 조사도 아직 하지 않았다.
99. **Turnip 두 빌드의 실제 구성(검토: Mesa 소스 차이·서브그룹)** — 소스는 `.github/workflows/`에서 확인: 일반 = 순정 `mesa-26.0.0`(`android-turnip-build.yml`), A8xx = Mesa main의 고정 커밋(674c54fd70) + 커뮤니티 A8xx 패치 묶음(`a8xx_gen8.patch`, `a825_entry.py`, `a8xx_shared_mem.py`, **`a8xx_no_double_threadsize.py`**; 외부 레시피를 빌드 도구로만 실행). 즉 Y700(Adreno 725)에서 두 드라이버의 차이는 (a) Mesa 26.0.0 ↔ main 커밋의 버전 차이와 (b) A8xx 패치 묶음 두 가지가 섞여 있고, 검토가 제안한 3분 비교(26 / main 무패치 / main+패치)는 지금 구성으로는 불가능하다(main 무패치 빌드가 없음). 서브그룹 최소 크기 차이(32 대 64)는 "double threadsize" 계열 설정과 관련이 있을 가능성이 있으나, 패치 내용을 이 환경에서 읽지 못했으므로 **추정**이다. 패치가 Adreno 725에서 실제로 실행되는 분기인지(GPU별 chip id 분기)는 미확인. **LAGFX 쪽 서브그룹**: simdgroup 32 에뮬레이션(`lagfx_air2spv_set_simd_emulation`, 논리 그룹 W=32)은 타일 커널(`arm64_tile.c`)에만 적용되고 그래픽 셰이더(FS)에는 적용되지 않는다 — FS의 서브그룹 연산은 장치 기본 서브그룹을 그대로 쓴다. 문제 FS가 서브그룹 연산을 쓰는지는 지금 로그로는 알 수 없어서, 큰 모듈마다 `g7-spv-caps` 줄(선언 capability, GroupNonUniform 계열 연산 수 333..366, ControlBarrier·MemoryBarrier·Kill·Demote 수)을 `g7-spv-stats` 옆에 추가했다(libapplegfx-vulkan `b2f79aa`). 같은 FS가 매 부팅마다 나오므로 새 시험 요청 없이 다음 부팅 로그에서 답이 나온다. 이 줄은 진단이며 렌더링 수정이 아니다. 호스트에서는 컴파일과 기존 208건 통과만 확인(64 KiB 이상 모듈로 새 줄을 직접 출력해 본 시험은 없음). APK 핀을 `b2f79aa`로 갱신.
100. **독립 GPU 호환 검사 도구(검토 99: Framebuffer Fetch / Local Read / Subgroup / 실제 출력 비교)** — 라이브러리 `tools/gpu-compat/gpucompat.c`(커밋 746e8c4): lagfx 코드를 전혀 쓰지 않는 순수 Vulkan 프로그램. 케이스마다 그리기 → 제출 → **제한 시간 fence 대기(기본 5 s)** → 이미지 readback → 픽셀 비교(초기값 0xEE로 "안 그려짐"도 실패로 잡음). 케이스: `basic`, `fbfetch_rp`(render pass input attachment + self-dependency, 순서 있는 2회 draw), `fbfetch_lr`(dynamic rendering local read, 2회 draw), `sg_fs`(프래그먼트 gl_SubgroupSize·ballot·shuffle·add 검증), `sg_fs_pin32`(FS를 32로 고정 시도; 장치가 FRAGMENT 고정을 지원하지 않으면 UNSUPPORTED). 결과는 PASS/FAIL/FENCE_TIMEOUT/DEVICE_LOST/UNSUPPORTED/ERROR 중 하나로만 끝난다. **호스트(lavapipe, Mesa 25.2.8)**: 5건 중 4 PASS, `sg_fs_pin32`는 UNSUPPORTED(lavapipe subgroup 8 고정, 고정 가능 범위 8..8). 음성 대조: 기대값을 일부러 틀리게 한 복사본에서 `fbfetch_*`가 FAIL로 잡힘. meson 시험 `gpu-compat`로 등록. **기기 미실행**: Henge 쪽은 `libg7gpucompat.so`(시스템 드라이버)와 `libg7gpucompat_tu.so`(Turnip 두 빌드, libadrenotools 스텁, libvulkan 미링크) 빌드 단계, `host/gpucompat_turnip.c`, `tools/gpucompat-turnip-build.sh`, `G7GpuCompat.java`(자식 프로세스 1개, 출력 상한, 시간 초과 시 트리 종료, `g7_gpucompat_<ms>.txt` 저장) 및 화면 버튼 "GPU 호환 검사"를 추가했다. JVM 시험 `G7GpuCompatTest` 12건 + 소스 규칙(프로세스 생성 1개, 삭제 없음) 통과. NDK 링크는 CI 결과 확인 전까지 미검증.
101. **S26 Ultra(Adreno 840, A8xx Turnip, Mesa 27.0.0-devel) 부팅 로그 …472564/…472565 실제 판독** — clone-004, `vk_driver=turnip-a8xx`, 180 s 시간 제한 종료. **이전 Y700 로그와 다른 점**: DEVICE_LOST 0건, submit_failed 0, PVG swap **2119건 전부 해결(unresolved=0, gpu_content=2119, written_back=2119)**, exec 6476 / pass 4255 / draw 4271 모두 ok, no_pipeline 0. 즉 "미러 표면 없음으로 미해결" 상태는 이 기기·드라이버에서는 나타나지 않았다. **남은 막힘 1건**: pipe_ref=86(framebuffer_fetch=1, n_bind=32, color_slots=2)의 FS 컴파일 20.1 s 후 첫 exec(draw 2, fetch_draws 1)의 fence가 한계 시간 내 미신호(`vk_wait_timeouts=1`, `cq_pending=1`, 스탬프 보류) → 마지막 22 s 동안 게스트 명령 없음(`longest_gap_ms=31216`). `pipefail` 번들 2개(ddcf…, 441f…)가 기기에 기록됨(내보내기 ZIP에는 로그 3개만 있어 번들은 없음). 화면 모습·macOS 진행은 이 로그만으로는 판정 불가(`macos_boot=not-determined`). 이 빌드의 lagfx 빌드 시각은 11-29 12:03(UTC) — 이번 세션의 device-lost 차단·`g7-spv-caps` 이전 APK로 추정(`g7-spv-caps` 줄 0건). 기기 검증 아님(사용자 로그 판독).
102. **Subgroup 조사 보완(검토 100)** — 사실 확인: `requiredSubgroupSize`는 타일 컴퓨트 파이프라인(arm64_tile.c)에서만 설정되고 그래픽 파이프라인(VS/FS)에는 어디에서도 설정하지 않는다; `instance.c`의 `sg_control`도 COMPUTE 스테이지 기준. 따라서 FS의 subgroup 크기는 항상 드라이버 기본값(일반 Turnip 64, 그 외 장치 값은 `g7-vkdev`). `g7-spv-caps` 통계를 `lagfx_spv_subgroup_info()`로 분리: 연산(OpGroupNonUniform 333–366, 구형 OpGroup 261–272, KHR ballot 4421–4432, quad 연산)뿐 아니라 **subgroup 내장변수 데코레이션(SubgroupSize, NumSubgroups, SubgroupId, SubgroupLocalInvocationId, Eq/Ge/Gt/Le/Lt 마스크)**도 센다; capability 배열 24→64, 초과 시 `TRUNCATED`와 `cap_total` 표시; 잘못된 모듈은 `valid=0`. 직접 시험 `spv-subgroup-info-unit`(glslang 실제 모듈 2종 + 합성 모듈: 내장변수만 있는 경우, 70개 capability 잘림, 구형/KHR/quad, 손상 입력 5종) 통과, 전체 `meson test` 210 OK / 2 SKIP / 0 FAIL(이번 실행). **미실시**: Mesa main 무패치 빌드(B) 추가, 32/64/128 레인 AIR→SPIR-V 변환 함수 비교(Shuffle/Ballot/Reduction/Broadcast/Quad). 이유: FS가 SIMD32 의미를 요구하는지는 `g7-spv-caps` 한 줄이 필요하고(위 로그는 그 줄이 없는 APK), 변환 함수 비교 시험은 다음 단계.
103. **Adreno 840 시스템(Qualcomm) 드라이버 부팅 로그 …766/…767(clone-004, vk_driver=system, 180 s)** — 같은 FS `09fbb7b8bbff30db`(vs `832025a0a2babf46`)가 이 드라이버에서는 컴파일 단계에서 `vkCreateGraphicsPipelines` **-13(VK_ERROR_UNKNOWN)**로 즉시(약 13 ms) 실패(색 형식 97과 44 두 건, 번들 `pipefail_59428d8b…`, `pipefail_d19c06e0…`). 결과: draws 2722 중 `no_pipeline=2112`로 건너뜀, execs 2772, swap 447(모두 해결, gpu_content 447), fence 미신호 0, DEVICE_LOST 없음. 세 드라이버의 같은 FS 결과: Qualcomm = 생성 실패(-13), Turnip(Y700 두 빌드·S26 A8xx) = 생성 성공 후 20–32 s 컴파일, 첫 framebuffer-fetch draw의 fence 미신호. 즉 FS 자체가 세 드라이버 모두에서 문제이고(드라이버별 증상만 다름) 화면 매핑 성공 여부와는 별개다. 이 APK(lagfx 빌드 12:03 UTC)에는 `g7-spv-caps`가 없다(0줄). **FS 번들이 있어야 진전 가능**: ZIP 내보내기에는 번들이 들어 있지 않다(로그 2개와 export-info만). 번들 폴더(`g7_aircapture/run-20261129-211432-565/pipefail_ddcf47fc09f178bb`, `…441f8fb713afc49e`, `…a04e726da8e455de`, 이번 `run-20261129-212338-767/pipefail_*`)를 'GPU 파이프라인 재현 시험' 또는 분석 번들 ZIP 내보내기로 올려야 호스트에서 FS 구조(framebuffer fetch 처리, 32 바인딩, color_slots=2)를 재현·축소할 수 있다.
104. **CI 상태(Henge ab7f32f)**: Android G7 lagfx APK / engine build **실패** — 원인은 소스 규칙 `check-g7-native-manifest.sh`가 새 `libg7gpucompat*.so`를 분류하지 않은 것(내 누락; 로컬에서 이 검사를 돌리지 않았음). `a82577b`에서 분류 추가, 같은 CI 단계 10개를 로컬에서 모두 통과 확인 후 재푸시. NDK 링크(시스템·Turnip 두 변형)는 아직 CI에서 한 번도 실행되지 않았다.
105. **FS 4cd952bb 파이프라인 미생성의 실제 원인과 수정(검토: 003 대 004 비교, P0 4cd952bb)** — 로그 …767(Adreno 840, 시스템 드라이버)에서 draw 2112건 생략 중 약 1,980건은 pso134/pso219(VS 43d3b13b + FS 4cd952bb)이고, 드라이버 오류가 아니라 **우리 쪽 거부**였다: `pipeline-build: vertex input location 0 ... source offset unknown while other inputs have one; pipeline not built`(2회, 캐시되어 draw마다 건너뜀) + `g7-vin-evidence`: 입력 loc0(c4)은 출처 추적 실패(src_known=0), loc1(c4)은 buf1@8; 디코딩된 속성은 {Float2@0, Half4@8}, stride 16. **수정(lagfx a… 이번 핀)**: `vin_pair_by_elimination()` — 출처 미확인 입력이 정확히 1개이고 나머지 입력이 각각 속성 하나로 확정되며 남는 미지정 속성이 정확히 1개일 때만 그 속성과 짝지음(둘 이상·모호·미일치면 종전대로 거부). 컴포넌트가 모자란 속성(Float2→vec4)은 Vulkan 형식 변환이 나머지를 채움. 단위 시험 6건(성공 1+형식·오프셋 확인, 남는 속성 2개/미확인 입력 2개/모호/미일치 거부); 기존 "혼합 미확인은 실패" 시험은 그대로 통과. **기기 미검증**: 이 PSO가 실제로 정상 그려지는지는 새 APK 로그(draw 요약의 4cd952bb no_pipeline 감소와 `g7-vin-elim` 줄)로만 확인 가능. 같은 로그의 FS a08c83bf(SPIR-V 09fbb7b8…)는 Qualcomm에서 -13(4건, 색 형식 97/44 × topology 3/1)로 별개 문제로 남음.
106. **clone-003 대 clone-004 로그 비교(검토: 부팅 환경 차이 우선)** — 이미 보관된 003 로그(…845677474, Nov-28 빌드, Adreno 840 시스템 드라이버)와 004(…767, 같은 드라이버) 대조: 003 = 180 s 중 마지막 GPU 명령 +21 s, swap 39(전부 해결), draws 547(생략 24), 디스크 쓰기 372회/5.2 MB, 파이프라인 built 35/failed 2(FS 880f6031…-13); 004 = 마지막 명령 +81 s, swap 447, draws 4834(생략 2112), 디스크 쓰기 55,668회, 파이프라인 built 48/failed 6. 003에서도 FS a08c83bf는 쓰이고(draw 24건 생략) 4cd952bb는 003에 **없음**. 해석(가설): 003은 짧고 단순한 복구형 UI(Choose Startup Disk)만 그리고 디스크 쓰기가 적다 — 정상 macOS 부팅(WindowServer 등)을 요구하는 004는 훨씬 많은 PSO를 쓴다. 단 003 로그는 스크린샷의 97번 APK 실행(경과 1:36)의 로그가 아니라 Nov-28 빌드의 것이라 같은 조건 비교가 아님; 실제 Recovery 여부는 로그만으로 미확정(AUX/NVRAM/boot policy 대조 미실시). 불필요한 재시험은 요청하지 않음.
107. **Recovery 여부·부팅 환경 객관 증거 조사(검토 107: 003의 Recovery 환경 역추적)** — 읽기 전용, 보관 로그만 사용(복원·재시험 요청 없음). ① 앱의 기존 판정 정규식 `iBoot… recovery mode`은 clone-001/003/004 **모든** cboot 로그(33개)에서 0건, 전부 `Local boot, Board 0x20 (vma2ap)`: iBoot 로그만으로는 003의 "Choose Startup Disk"가 Recovery인지 일반 부팅의 시동 디스크 유틸리티인지 **구분되지 않는다**(Recovery라는 증거도 아니라는 증거도 아님). ② NVRAM(aux 디스크) 관측: 003(Nov-28·Nov-29 빌드 모두) aux 읽기 460–461회/쓰기 9회, 004 읽기 149회/쓰기 2회; 세 로그 모두 auto-boot/boot-volume/boot-args/boot-command는 `never-seen`(NVRAM 항목 인식은 휴리스틱이라 값 자체는 못 읽음). 즉 003은 게스트가 aux를 훨씬 더 읽고 썼다 = 다른 부팅 경로를 탔다는 **정황**이지 원인 확정이 아님. ③ 003 대 004 GPU 구성은 106번과 같다(003 짧음·FS 4cd952bb 없음). ④ **확인 불가·미조사**: clone-001의 최초 복원 이력(어느 APK/옵션/완료 여부)은 이 저장소 원장에 기록이 없다(001 원장 언급은 Adreno 730 시험 한 줄뿐); 복제본 디스크의 볼륨 구성(Recovery/Preboot/System, BaseSystem.dmg)은 기기 파일이라 이 환경에서 읽을 수 없음. **다음에 필요한 최소 정보(재시험 아님)**: 기기에서 `clone-003`과 `clone-004`의 aux/NVRAM 파일 크기·수정 시각만 비교하는 읽기 전용 목록 — 앱 쪽 도구로 추가 가능하지만 아직 구현하지 않았다. 부팅 모드(정상/Recovery/시동 디스크) 선택 메뉴는 제안 단계: Apple 부팅 정책을 Henge가 지시할 수 있는지(NVRAM 변수 `recovery-boot-mode` 등) 미확인이라 구현하지 않음.

108. **FS 09fbb7b8bbff30db의 실제 번역 결함 1건 확정·수정(호스트 검증)**. 21:57 AIR 캡처 ZIP(`g7_aircap_20261129-213537-565`, clone-003·시스템 드라이버·이전 빌드 12:03:56)에 처음으로 `pipefail_03e2450c…`/`pipefail_b1c6015b…`(fs.bc/fs.spv/vs.*/state) 두 개가 들어 있었다(둘 다 FS 09fbb7b8·VS 832025a0, 컬러 포맷만 97/44, `-13`). 호스트 재생: lavapipe에서는 파이프라인이 빌드되어 **재현되지 않는다**(`-13`은 기기 드라이버 한정). 그러나 Khronos 검증 레이어가 `VUID-RuntimeSpirv-OpImageSample-06436`을 **12건** 보고했다 — ConstOffset 값이 4294967295. 원인: `sample_const_ivec2/3`가 `OpTypeInt 32 0`(부호 없음) 벡터로 오프셋을 만들어 -1이 0xFFFFFFFF가 되었다(FS의 ConstOffset 11개 중 -1 포함 5개). 수정: 부호 있는 `OpTypeInt 32 1` + `emit_const_sint32`. 검증: ① fs.bc를 수정 전/후 코드로 다시 번역(`air-translate`) → 06436 24건(2회 실행) → 0건, `spirv-val` 통과, 나머지 VUID(07988/07990/08743/06482)는 독립 번역기가 실제 경로의 후처리를 생략해서 수정 전후 동일하게 나오는 잡음. ② `air2spv texture sample options (unit)`에 레인 부호 검사 추가: 수정 전 코드에서 FAIL, 수정 후 OK(음성 대조). ③ 전체 meson 210 OK/0 FAIL/2 SKIP. **한계**: 이것이 Adreno 840의 `-13`의 원인인지는 **모른다** — 레이어 오류가 사라졌다는 것과 기기에서 파이프라인이 만들어진다는 것은 별개이고, 기기 검증 전이다. 다른 `-13` 후보(FS 크기 255 KB, 13803 instrs, OpImage 72개, InputAttachment 2개)도 그대로 남아 있다. lagfx e8fb457, APK 핀 갱신.

109. **내보내기 통합(리뷰어 지적 4건 중 소스에서 확인된 것 반영)**. 소스 확인: ① `choices()`는 최신 VM 로그 1건 + 덤프 폴더가 있는 실행만 목록에 넣고(덤프 OFF였던 과거 VM 실행은 로그가 남아도 누락), `G7AirCaptureExport.listRuns()`는 캡처 폴더만 기준이라 두 기준이 달랐다 — 사실. ② `G7CloneBoot.java:180`의 `gpuDumpDir == null` 조건(덤프 ON이면 AIR 전용 폴더를 만들지 않음) — 사실이나, 그 경우 같은 파일이 덤프 폴더에 들어가므로 통합 내보내기가 덤프 폴더를 같은 ZIP에 담으면 해결(`G7CloneBoot` 자체는 바꾸지 않음). ③ 분석 번들 내보내기가 로그를 시간 창으로 연결 — 사실(VM 로그의 `g7-lagfx-log:` 이름을 안 썼음). ④ 선택창에 clone/드라이버/APK 없음 — 사실. 제 직전 답("이전 ZIP을 잘못 골랐을 가능성")은 근거가 시각(21:26 대 21:35)뿐이었고, 이번 화면(두 목록 모두 003 최신 인식)에서 최신 실행 오인식은 재현되지 않았다 — 그러나 구조 문제는 별개로 실재해서 고쳤다. **구현**: `G7ExecDumpExport.unified()` — 모든 `g7_cboot_*` 로그가 한 실행(최신 순, 최신 기본 선택); 덤프 폴더는 `run-info.txt`의 `vm_log`로, 캡처 폴더는 "시작이 그 VM 로그보다 늦지 않고 120초 안"인 가장 최근 VM 로그로 소유자를 정해 **나중에 시작한 실행이 이전 실행 폴더를 물려받지 못한다**(003에 캡처 폴더가 없으면 "분석 번들 X"). VM 로그 없는 폴더는 "VM 로그 없음" 항목으로 따로. 라벨: clone·시각·드라이버·APK·GPU 로그/덤프/번들 유무. GPU 로그는 VM 로그가 쓴 `g7-lagfx-log:` 이름으로 정확히 연결(그 파일이 없으면 NONE FOUND로 보고하고 **다른 로그로 대체하지 않음**; 그 줄이 없는 옛 APK 로그만 시간 일치). 한 ZIP에 `logs/`, `dump/`, `aircapture/`, `export-info.txt`(aircapture_folder, pipefail/segdump 수). 화면: "내보낼 실행 선택" 하나로 통합, 분석 번들 버튼은 같은 목록을 연다. **시험**(`G7RunExportTest`, 11건; 호스트 JVM): 004→003 두 실행 모두 덤프 OFF / 003만 덤프 ON·캡처 있음 / 003에 캡처 폴더 없음 / 003의 GPU 로그 없음 / 앱 재시작 후 같은 목록 / 이전 실행 명시 선택 / 고아 폴더 — 003 내보내기에 004 자료가 없음을 확인, 소유 규칙을 일부러 깨면 5건 FAIL(음성 대조). 기기 검증 아님: 실제 ZIP이 기기에서 올바른지는 이 APK로 한 번 내보내 봐야 안다.

110. **리뷰 반영(109번 후속)**. 리뷰어 B 지적을 코드와 대조해 모두 사실로 확인하고 고쳤다. ① `ownerCboot()`의 `d >= -2000`은 캡처 폴더 **뒤** 2초 이내에 시작한 VM 로그를 소유자로 인정했다 — 1초 간격 부팅이면 나중 부팅이 앞 실행 폴더를 가져갈 수 있었다(시험 F로 재현: 옛 규칙에서 시험이 비정상 종료). 소유 규칙을 강한 순으로 고정: (1) run-info `vm_log`가 있으면 그 파일 그대로, 없으면 소유자 없음(시간 추정 금지), (2) VM 로그의 `g7-lagfx-log:`가 가리키는 GPU 로그 시작 시각이 폴더와 5 ms 이내, (3) 위 줄이 없는 옛 APK 로그만 시간 규칙(폴더보다 100 ms 이내로만 늦게 시작·120초 이내). ② run-info가 가리킨 VM 로그가 없으면 시간 검색으로 넘어가던 것 → "NOT FOUND … 다른 VM 로그로 대체하지 않음". ③ export()의 덤프 경로에서도 run-info/VM 로그가 가리킨 GPU 로그가 없으면 대체하지 않음. ④ 덤프 폴더 안의 `pipefail_*`/`segdump_*`도 집계(`countDeep`)해 선택창 라벨과 `export-info.txt`에 "pipefail N (aircapture a, dump d)"로 표시. ⑤ 분석 번들 버튼 삭제, 내보내기 버튼 하나로("실행 자료 내보내기"). 시험 6건 추가(F 1초 간격, G run-info가 삭제된 로그 지목, H 덤프 안에만 있는 pipefail, I 로그 이름이 시계와 어긋남, J 고아 덤프 실제 ZIP) — 전부 호스트 JVM, 기기 검증 아님. **A(남은 VUID)**: 독립 번역기가 아니라 실제 쌍 번역 경로(`air-pair-translate`: VS+FS를 함께 번역해 바인딩 재배치까지 적용)로 다시 확인 — 06436 24→0, 07988/07990/08743은 나오지 않고 06482/06061(구 레이어가 local read를 모르는 것, 허용 목록)만 남는다. 즉 앞서 본 07988/07990/08743은 독립 번역기 잡음이 맞았고 이제 실제 경로 증거가 있다.

111. **004의 `mapped_unsupported=160`(site 0 = 디스크립터가 해석되지 않음)의 원인을 로그에서 볼 수 있게 함**. 004(Qualcomm) 로그의 `g7-gpu-unsup`: 컴퓨트 세그먼트 204건 미지원(`by_type[1(compute)=204]`), 매핑 텍스처 160건이 전부 site 0이다(`why[...]` 전부 0). 그런데 어떤 디스크립터가 실패하는지는 로그에 한 줄도 없어 422f 추정과 "BGRA인데 이상한 것"을 구분할 수 없었다(성공한 273건만 `arm64 mapped texture:` 줄이 있고 tag 0x2f, format 80/115). 실패한 처음 8건을 `g7-mapdesc-undecoded:`(매핑 번호, 디스크립터 크기, FourCC, 요청 텍스처 Metal 포맷, plane, 앞 32바이트, decode 반환값)로 남기도록 했다(lagfx 새 커밋, 핀 갱신). 호스트 전체 시험 210 OK. **이것은 진단이지 수정이 아니다**: 160건이 422f 때문인지는 아직 모르고, 컴퓨트 204건도 건드리지 않았다. 새 APK로 004를 한 번 부팅하면 이 줄이 8건 나온다.

112. **clone-003 + A8xx Turnip(이전 빌드 12:03:56, 22:40:28 실행): 첫 실패는 FS 09fbb7b8의 실행 중 GPU 정지로 좁혀짐**. 로그 순서(`g7_lagfx_1795959628507`): ① `vkCreateGraphicsPipelines` 22216 ms에 **성공**(VkResult 0, pipe_ref 40, framebuffer_fetch=1, n_bind=32) — 컴파일은 끝났다. ② 곧바로 그 파이프라인을 쓰는 exec(draws=3, fetch_draws=2, target 960x24)의 fence가 한정 대기 안에 **신호되지 않음**(`exec not finished after the bounded wait`, 번들 pipefail_45fa… / 6a71…). ③ 이어 `+39 s`에서 다음 submit이 `VK_ERROR_DEVICE_LOST`(vkQueueSubmit -4), 이후 모든 exec 실패(submit_failed=103, no_target=666, mapped_unsupported 244 = site 8 create_image). 번들 5개: 3d2d592e(ref 38)·fe7e1ffc(ref 80)는 DEVICE_LOST **이후**의 실패(작은 셰이더, 호스트 재생에서 이상 없음), b9a8d88c(ref 45, 364 B 통과 FS)는 fence 미신호. **즉 앞서 "컴파일 20–32 s 후 fence 미신호"라고 적은 것은 컴파일 지연이 아니라 그 파이프라인의 실행 정지**로 읽는 것이 로그와 맞다(컴파일 시간은 별개의 지연). 새 가설(검증 전): 이 FS의 ConstOffset 11개 중 5개가 uint 0xFFFFFFFF(-1)였고(108번), Turnip이 이를 거대한 texel 오프셋으로 읽어 정지시킬 수 있다 — 같은 번들을 호스트에서 재생하면 레이어가 06436으로 잡던 바로 그 값이다. 108번 수정이 들어간 APK(`aaa1db9`, artifact 15313971009)로 **같은 조건(clone-003, A8xx)** 한 번 부팅하면 이 가설이 맞는지 보인다(정지 사라짐 = 맞음). 이 로그는 새 APK의 것이 아니다(`g7-vin-elim`/`g7-spv-caps`/`g7-mapdesc-undecoded` 0건). 화면은 Apple 로고+진행 막대에서 멈춤(180 s 제한 종료) — 시스템 드라이버의 003이 1:36에 Choose Startup Disk까지 간 것과 대비된다. 확인 안 된 것: ConstOffset과 정지의 인과(미검증), 기기 재현(없음).

113. **부팅 환경 정정(107번 갱신) + 리뷰 반영**. **정정**: 107번의 "iBoot `Local boot`가 모든 로그에서 같아 구분되지 않는다"는 부팅 인자를 놓친 판단이었다. 오늘(11-29) 동일 APK(Henge 1312ec0 / lagfx 75ff8fe)의 VM 로그 원본을 직접 대조(`g7-boot-fb: boot_args tail`, 3행 환경·184/204행): **003 기본(21:35)** `cmdline_len=196 deviceTreeLength=556016 cmdline=" rp0=file:///3D3287DE-280D-4619-AAAB-D97469CA9C71/boot/E019807B3A…/usr/standalone/firmware/arm64eBaseSystem.dmg"`, **003 A8xx(22:40)** 동일(196, 556016, 같은 UUID 경로), **004 기본(21:23)** `cmdline_len=0 deviceTreeLength=557200 cmdline=""`. 즉 003은 두 드라이버 모두 BaseSystem.dmg를 루트로 지정한 인자로 부팅하고 004는 인자가 비어 있다 — 드라이버가 아니라 그 이전(iBoot) 단계에서 갈라진다. 추가 관측: 003 기본 로그에는 iBootStage1 끝(t=95 ms)에 NVRAM 영역(aux_off=0xa00000, 512 KiB, 머리 `5a820200 'nvram'`) **쓰기가 한 번 더** 있고(n=84), 004에는 그 쓰기가 없다 — 003의 iBoot가 시작 단계에서 NVRAM 상태를 바꿨다는 뜻이다(어떤 변수인지는 모른다: 관측기가 이 저장소를 `3VVN` 형식으로 인식하지 못해 `store_headers=0`). **아직 모르는 것**: `BaseSystem.dmg` 루트 = 복구 환경인지(그렇게 보이나 로그만으로 확정 못 함), 004에 복구 볼륨이 있는지, 003이 그 경로를 고르는 조건(NVRAM/LocalPolicy). **다음 검증 수단(VM 부팅 없음)**: 앱에 이미 있는 "AUX 비교 실행"(각 복제본의 aux를 원본과 비교, NVRAM 단어 표시)을 003/004에서 한 번 실행. 동일 복제본에서 일반/복구 부팅을 고르는 기능은 아직 개발 불가: 부팅 대상 선택이 NVRAM/LocalPolicy에 있고 그 저장소 형식을 해석하지 못해 `nvram_preseed`(3VVN 전제)가 쓸 곳을 못 찾는다 — 형식 해석이 선행 작업. **구현(작은 것)**: 복제본 선택 목록과 내보내기 manifest에 부팅 인자 사실을 표시(`G7CloneHistory`: "커널 인자에 BaseSystem.dmg 루트 / 인자 없음 / 기록 없음", `export-info.txt run_boot_cmdline_len=`), 시험 3건(호스트 JVM, 실제 11-29 줄 사용). **리뷰 수용**: ① ConstOffset 가설을 "정지가 사라지면 맞고 아니면 틀림"으로 쓴 것은 지나쳤다 — 새 APK에는 여러 수정이 함께 들어 있어, 정지가 사라져도 ConstOffset 단독 효과인지 분리 못 하고, 계속돼도 다른 결함이 함께 있을 수 있다(분리하려면 이 수정만 되돌린 빌드가 필요). ② `g7-mapdesc-undecoded`를 "처음 8건"에서 **(FourCC, Metal 포맷, plane, rc) 고유 조합별 1회**(+10/100/1000회 카운트 줄, 최대 16종)로 변경(lagfx e9788f1, 호스트 210 OK). ③ 새 캡처 폴더에도 `run-info.txt`(run_id, lagfx_log, vm_log)를 써서 새 실행은 정확한 이름으로 연결(옛 폴더는 기존 규칙), 소유 규칙에 반영, 시험 K 추가. 공통 run_id를 VM·GPU 로그 헤더까지 넣는 것은 하지 않았다(현재는 `g7-lagfx-log:`와 두 폴더의 run-info로 연결). **미구현(정직)**: 컴파일 락 분리 — 파이프라인 빌드가 `arm64_exec_run.c`의 exec 실행 경로 안에서 동기로 호출되므로(`lagfx_pipeline_build_fallback`, 22 s 동안 exec 스레드 정지) 분리하려면 exec를 "파이프라인 대기" 상태로 나누는 구조 변경과 호스트 비동기 시험이 필요하다; 이번에 시작하지 않았다. Compute 204건, PVG 표면 게시, 4K, 게스트 입력 소비도 이번에 구현하지 않았다.

114. **복원 엔진(idevicerestore) 옵션 소스 조사(읽기 전용) + 리뷰 반영(lagfx 04ed889)**. **리뷰 반영(구현·호스트 시험)**: `ms_desc_undecoded_log`는 16종이 차면 `slot=-1, cnt=0, fresh=false`로 조기 반환에 걸려 하단의 "초과 종류" 경고가 실행될 수 없었다(리뷰 지적이 맞음). 초과 처리를 조기 반환 앞으로 옮기고 초과 건수를 `g_mdu_overflow`로 따로 센다(1/10/100/1000번째에 `OVERFLOW` 줄). 시험 `mapdesc-undecoded-unit`은 로그 파일을 실제로 읽어 확인한다(종류 16, 초과 1104, NEW-KIND 16줄, count 3줄, OVERFLOW 4줄; 스레드 4개×2000회 동시 호출에서 초과 카운트 보존). 초과 로그 조건을 일부러 깨뜨리면 시험이 실패함을 확인(음성 대조). 전체 meson 211건 OK(2회). **미해결 기록**: 전체 시험 첫 실행에서 1건 실패가 있었으나 어느 시험인지 보존하지 못했고 재실행 2회에서 재현되지 않았다 — 해결된 것이 아니라 원인 미상의 간헐 실패이며 `gpu sync guards` SIGSEGV와 같은지 모른다. 이후 시험 실패는 이름·종료코드·stderr를 먼저 저장한 뒤 재실행한다. **복원 엔진 조사 결과(소스 사실)**: ① Henge는 복원을 항상 `FLAG_ERASE`로 호출(`host/install.c:138`, 프리플라이트도 동일) — Update 복원, 설치 유형 선택, 복구 전용 설치는 호출 경로에 없다. ② idevicerestore는 빌드 매니페스트에서 `Erase Install (IPSW)` identity를 고르고(`idevicerestore.c:1053`), 별도로 `macOS Customer`(RecoveryOS) variant를 찾는다(1065); 있으면 그 identity의 `Info/RecoveryVariant`로 `recovery_variant`와 `tss_recoveryos_root_ticket`을 따로 서명 요청한다(1331–1350). ③ 복원 옵션(`restore.c:5719–5753`): macOS variant가 있으면 `InstallRecoveryOS=1`, `RecoveryOSUnpack=1`, `AuthInstallRecoveryOSVariant=<MacOSVariant>`, `AuthInstallRestoreBehavior=Erase|Update`(FLAG_ERASE 기준), `recoveryOSPartitionSize=58201`, `AutoBootDelay=0` 등을 보낸다 — 즉 정상 복원도 RecoveryOS를 **함께 설치**하며 복구 전용/일반 전용 선택은 이 도구에 없다. ④ 이 도구에서 "복원 후 부팅 대상"을 정하는 옵션은 찾지 못했다(`RestoreBootArgs`는 복원 램디스크용 인자이고 macOS 경로에서는 쓰이지 않는다; `recovery-boot-mode`·`boot-volume` 설정 코드는 Henge에 없고 `boot-volume`은 `nvram_preseed` 시험 입력으로만 존재). **따라서**: 003의 BaseSystem 부팅이 복원 중단 상태 계승인지, NVRAM/LocalPolicy의 결과인지는 이 소스만으로 결정되지 않는다 — `source_state`·`g7_state`·AUX 비교(기기 데이터)가 필요하다. 복원 완료 시 "일반 부팅으로 전환"하는 별도 단계는 idevicerestore 소스에서 찾지 못했다(전환은 게스트 쪽 ASR/FDR 이후 펌웨어가 하는 것으로 보이나 확인한 것은 아님). **아직 구현하지 않음**: 클론 목록·manifest에 `source_state`/출처/복제 시각/`g7_state` 표시(`G7Clone.originOf`는 출처만 읽는다 — `source_state`·시각을 읽는 함수가 필요), 공통 run_id, 시험 K의 ZIP 내부 검증, Recovery/일반 부팅 선택 기능, 컴파일 락 분리, Compute 204, PVG 게시, 422f, 4K, 게스트 입력, `gpu sync guards` 원인.

115. **S8(Adreno 730) 전용 상태와 공통 엔진 상태를 분리해 기록(리뷰 반영, 코드 변경 없음)**. 소스에서 확인한 사실(lagfx 04ed889 / Henge a2f9114): ① `src/vulkan/render_pass.c` `lagfx_vk_render_backend_select`: Dynamic Rendering이 없으면 `LAGFX_RENDER_LEGACY`(VkRenderPass), 환경 `LAGFX_VK_FORCE_LEGACY_RENDERPASS=1`이면 강제 — 구현됨. ② `G7CloneBoot`는 드라이버 3종(시스템 / `libvulkan_freedreno.so`(일반 Turnip 26.0.0) / `libvulkan_freedreno_a8.so`(A8xx))을 `libadrenotools`로 로드하고 파일이 없으면 이름을 알려주며 중단(자동 전환 없음). ③ APK에는 VM 없이 도는 **GPU 호환 검사**(`libg7gpucompat.so` 시스템, `libg7gpucompat_tu.so` Turnip; 그리기·Framebuffer Fetch·Fragment Subgroup)가 있고 버튼은 "GPU 호환 검사"(드라이버 선택). **S8 전용**: 기기 검증된 것 없음 — 위 구현은 전부 호스트/CI 수준이며, S8의 최신 실기기 로그는 이번 세션에 없다(원장 이전 항목의 S8 로그 182867d3 이후 새 APK 결과 없음). S8에서 ConstOffset 수정·4cd952bb 수정이 같은 효과를 내는지는 미검증(S8은 draw 생략 경로·Legacy 경로가 달라 S26 결과를 옮길 수 없다). **공통 엔진(S26과 공유)**: ConstOffset, mapdesc 진단, 통합 내보내기 — S26에서도 기기 미검증. **S8 다음 확인(VM 부팅 없이)**: 새 APK에서 "GPU 호환 검사"를 시스템 / 일반 Turnip(26.0.0)으로 각각 한 번씩 실행해 결과 줄을 비교(그리기 픽셀 일치, Framebuffer Fetch Legacy 경로, Fragment Subgroup, 장치 손실 여부). S8에서 Recovery/일반 부팅 선택 기능은 114번의 조사 결과대로 아직 없다 — S8은 003과 같은 부팅 환경을 만들 수단이 없다. 리뷰 문구 중 "S8에서 지원하지 않는 기능은 호환 구현"은 맞는 방향이며 Draw 생략/GPU 비활성으로 완료 처리하지 않는다 — 단 어느 기능이 S8에서 실제로 막히는지는 위 검사 결과가 없으면 알 수 없다.

116. **클론 목록에 복제 기록 표시(구현, 호스트 시험) + 리뷰 반영**. **구현**: `G7Clone.originInfoOf`가 `priv/clone_origins.txt`의 마지막 줄에서 출처·`source_state`·복제 시각(`t=`)을, `markerSourceState`가 복제본의 `clone_state.txt`에서 `source_state`를 읽는다(읽기 전용; 기록이 없거나 형식이 틀리면 null). `G7CloneHistory.label`은 클론 선택 목록에 "복제 기록: <시각> 복제, 복제 당시 원본 상태 in_progress(복원 미완료)/done(복원 완료)/기록 없음, 이 복제본의 g7_state <값>"을 한 줄 추가하고, 부팅 요약의 커널 인자 문구에 "마지막 부팅의"를 붙여 현재 디스크 설정과 구분했다(리뷰 지적 반영). 호스트 JVM 시험 6건 추가(마지막 줄 우선, 잘못된 from 거부, 기록 없음, marker 대체값), `g7-exec-launcher-test.sh` 전체 exit 0. **한계**: 이 값은 기기의 003·004 파일이 있어야 보인다 — 새 APK를 설치해 클론 선택 목록을 열면 003/004의 `source_state`가 보이며, 그 전에는 003이 복원 중단 상태를 계승했는지 알 수 없다. manifest(내보내기)에는 아직 넣지 않았다. **리뷰 반영(lagfx cb7880c)**: 동시성 시험의 `ovf >=`(최대 3200건 누락 허용)를 정확한 `ovf == 1104 + 4*2000`으로 교체, 5회 반복 통과. 리뷰의 해석("RecoveryOS를 함께 설치하도록 요청하므로 004에도 복구 볼륨이 있을 가능성이 높다")은 요청 옵션 사실에 근거한 가설이며 디스크의 APFS 볼륨 확인 전에는 확정이 아니다 — 복구 볼륨 확인(디스크 읽기)과 부팅 대상 선택 방식 조사는 아직 하지 않았다. **병렬 에이전트 11개 운영안**: 지시문만으로 에이전트·브랜치를 만들지 않았다(이 세션은 단일 작업 트리와 한 CI 파이프라인이며, 같은 파일을 여러 에이전트가 동시에 고치면 CI 핀·원장 충돌이 생긴다). 실제 구현은 이 세션에서 항목별로 순차 진행하고 각 항목의 구현/호스트/CI/기기 상태를 따로 적는다.

117. **116번 리뷰 반영(구현, 호스트 시험)**. ① 복제 기록: `clone_origins.txt`와 `clone_state.txt`의 `source_state`가 다르면 하나로 합치지 않고 "두 기록이 서로 다름(…/…)"으로 둘 다 표시. ② "마지막은 복구 모드 아님"을 "마지막 부팅에서 iBoot 복구 모드 문구 미관측"으로 정정(관측 못 한 것과 아닌 것을 구분). ③ 내보내기 manifest에 `run_clone_origin`, `run_clone_copied_at_ms`, `run_clone_source_state_origins_txt`, `run_clone_source_state_clone_state_txt`, `run_clone_source_state_agree`, `run_clone_g7_state_now`(내보낼 때의 값임을 명시) 추가. 호스트 JVM 시험 4건 추가, `g7-exec-launcher-test.sh` exit 0. **병렬 에이전트 — 실제 제약(보고)**: 이 세션의 디스크 여유가 약 1 GB뿐이다(`/` 98%). lagfx 작업 트리 1개와 빌드 디렉터리 1개가 각각 약 1 GB이므로 독립 worktree + 빌드를 여러 개 만들 공간이 없다. 사용자 소유일 수 있는 /tmp의 이전 빌드 디렉터리(약 5 GB)는 사용자 확인 없이 지우지 않았다. 에이전트는 시작하지 않았다. **미완료 항목(묶지 않고 12개)**: 1 Recovery·일반 부팅 선택, 2 Qualcomm -13 및 Turnip 실행 정지, 3 컴파일 락 분리, 4 Compute 세그먼트, 5 PVG 표면 게시, 6 422f·mapped texture, 7 S8·Y700 호환(기기 검사 결과 대기), 8 게스트 키보드·마우스, 9 4K, 10 `gpu sync guards` SIGSEGV, 11 공통 run_id, 12 시험 K의 ZIP 내부 검증. 모두 이번에 구현하지 않았다.

118. **독립 worktree 에이전트 첫 결과(lagfx 06d4eeb) + 부팅 인자 비교 실험 검토(소스 사실)**. **디스크**: /tmp의 meson 빌드 디렉터리(bG, bC, mb, lb, bd1)와 시험 로그 /tmp/lagfx.log를 지웠다 — 빌드 산출물이며 소스는 `git worktree` 5개(`wt-*`, 커밋·변경 없음, 브랜치는 이미 research/g7-integration에 포함)와 저장소에 있어 재생성 가능; 확인 후 정리, 여유 412 MB → 5.7 GB. `wtB`(작은 스크래치)와 `llv`(python venv)는 두었다. **에이전트(실제 실행, 각자 worktree, 푸시 안 함)**: **F(agent/F-mapped)**: 디코더 소스 변경 없음. repo 근거가 있는 shape은 '422f' 하나이고 이미 구현돼 있어, exec 경로 전체(디스크립터→mapped 텍스처→Y/CbCr plane→업로드·write-back)를 CPU 기준값과 비교하는 시험과 shape 24종(수용 7/거부 17) 표를 추가(커밋 9ddae30 → 06d4eeb로 가져옴, 전체 meson 214건 중 OK 212 / FAIL 0 / SKIP 2). 004의 160건이 어느 shape인지는 기기 로그의 `g7-mapdesc-undecoded` 줄이 있어야 안다 — 지금은 모른다. '422f'의 plane offset·pitch 필드 위치는 여전히 가정(기기 근거 S8 512x512 한 건). **D(agent/D-compute)**: 코드 변경 없음. 204개는 `lagfx_a64_exec_segment()`가 compute(type 1)를 `LAGFX_ARM64_COMPUTE=1`이 꺼져 있어 통째로 `seg_unsupported`로 세는 것으로 거의 확실하다(로그의 `g7-gpu-unsup by_type[1(compute)=…]`로 확인 가능, 004 로그 수치는 이 repo에 없음). **Henge는 이 환경변수를 어디서도 설정하지 않는다**(grep 결과 원장 문구 외 없음). 디코더·파이프라인·dispatch·write-back은 이미 있고(태그 200·202·203·208·211·219 실행, 212~216·227 no-op), 201·230(indirect), 204~207·209·210·217·218(sampler/texture/stage-in), 0xdc~0xe5는 와이어 레이아웃이 repo에 없어 TAINT로 건너뛴다; 200/202/203/208 레이아웃도 가정(기기 샘플은 203 한 개). 추측으로 구현하면 게스트 버퍼에 잘못된 쓰기가 나갈 수 있어 하지 않았다. **다음 단계(사용자 결정 필요 없이 가능한 것)**: Compute를 켜는 실험 옵션(기본 OFF)을 실행 화면에 추가하고 `g7-gpu-unsup`/`g7-seg-census` 줄을 받아 태그별 분포를 확인 — 아직 구현하지 않음. **C(컴파일 락 분리)**: 아직 실행 중, 결과 없음. **부팅 인자 비교 실험 검토(소스 사실)**: ① 호스트는 커널 인자(`rp0=file:///<UUID>/boot/…/arm64eBaseSystem.dmg`)를 만들지 않는다 — iBoot이 NVRAM/LocalPolicy의 부팅 대상에서 만들고(원장 135·239), Henge는 `boot-volume`을 쓰지 않는다. 따라서 "004에 같은 인자를 주는" 실험은 인자를 직접 넣는 것이 아니라 부팅 대상(NVRAM/LocalPolicy)을 바꾸는 것이고, 복구 볼륨의 UUID 경로는 복제본마다 다를 수 있다. ② ROM은 모든 복제본이 `roms.find(extVmDir, priv)`의 같은 경로에서 오므로(`G7CloneBoot.java:495`) 같은 파일을 쓰지만, 로그·manifest에 ROM 해시가 없어 003/004 ROM이 바이트 단위로 같다는 것은 확인한 것이 아니다. ③ usb 모드 4에는 복구 환경의 auto-boot를 고치는 쓰기(`autoboot_fix`)가 있고 `clone-001` 전용으로만 승인되어 있다(`ui_runner_vm_clone.c:323`) — 003/004에는 쓰이지 않는다. ④ 인자가 부팅 환경의 원인인지 결과인지는 구분되지 않았다(인자는 iBoot의 출력). **미구현**: ROM 해시를 manifest에 기록, NVRAM 형식 해석, 별도 시험 복제본으로 C/D 실험.

119. **복구 컨테이너 확인 수단(구현, 호스트 시험) — IPSW/디스크는 이 환경에 없음**. 이 개발 환경에는 실제 IPSW·BuildManifest·003/004 디스크가 없다(`/tmp`의 `*.ipsw`·`macos_disk.img`는 시험용 가짜 파일: 한 줄 텍스트 / 1 GiB 빈 희소 파일) — `BaseSystemVolume`이 IPSW에 직접 들어 있는지는 이 세션에서 확인할 수 없다. 소스 사실: idevicerestore는 복구 변종의 구성요소 목록에 `BaseSystemVolume`·`Ap,BaseSystemTrustCache`를 넣고(`restore.c:5284`) 크기 계산에 쓴다 — 즉 복원 엔진이 다루는 구성요소이며, 복원 옵션에 `recoveryOSPartitionSize`가 있어 **복구용 별도 파티션**을 만든다는 단서이다(확정 아님). **구현**: `G7DiskLayout`(읽기 전용)이 복제본 `macos_disk.img`의 GPT(512/4096 B 섹터)를 읽어 파티션 종류·이름·크기와 **APFS-Recovery 컨테이너 유무**를 보여준다(클론 선택 목록 한 줄 + 내보내기 manifest `run_clone_disk_*`). 한계를 문구에 명시: APFS 컨테이너 **안의** 볼륨(Recovery 볼륨 등)은 보지 못한다 — "없음"은 GPT에 대한 말일 뿐이다. 호스트 JVM 시험 5건(합성 GPT: 3개 파티션·복구 있음/없음·GPT 없는 파일·없는 파일). **기기에서**: 새 APK의 클론 목록에서 003·004의 "디스크 파티션" 줄을 보면 두 디스크의 파티션 구성이 같은지(복구 컨테이너 포함) 알 수 있다 — VM 부팅 불필요, 읽기만 한다. **아직 모름/미구현**: APFS 컨테이너 내부 볼륨 목록, `arm64eBaseSystem.dmg` 경로·크기 비교, 부팅 대상 선택 방식.

120. **컴파일 락 분리 — 에이전트 C 결과를 병합(lagfx bea9e5c = 671bb5b 가져옴) + 실행 옵션 추가, 기본 OFF**. **원인(코드로 확인)**: doorbell → `channel_compute_dispatcher_drain`이 a64 exec lock(재귀)을 잡은 채 `exec_begin/segment/end`를 돌리고, draw마다 `pipeline_for`가 캐시 miss에서 `lagfx_pipeline_build_fallback`(`vkCreateGraphicsPipelines`)을 **그 자리에서** 동기 호출 — 20~32 s 동안 doorbell/MMIO 처리와 exec lock이 같이 멈췄다. **구현(기본 OFF, `LAGFX_PIPE_ASYNC=1`일 때만)**: `src/vulkan/pipeline_async.{h,c}`(컴파일 워커 기본 2개 + (소유 pipeline, 캐시 키) in-flight 표, 같은 키는 한 번만 컴파일, 종료 시 대기 시간 제한·초과하면 detach + leak), `arm64_exec_run.c`(캐시 miss → PENDING이면 명령을 실패로 세지 않고 **링에 보류**, READY면 기존 경로, FAILED면 기존 실패 캐시, REFUSED면 동기; 같은 명령이 연속 8회 보류되면 동기로 빌드), `arm64_resources.c`(되돌릴 수 있는 `begin_undoable`/`abort` — 업로드·mirror 플래그 복원), `channel_compute_dispatcher.c`(보류된 채널 뒤의 exec/sync 명령은 순서 보존을 위해 같이 hold), `arm64_completion.c`(`submit_cancel`). Info/compute 세그먼트가 이미 게스트에 쓴 exec는 보류하지 않고 동기 빌드한다. **호스트 시험**: 새 시험 2개(`pipeline-async-unit` fake 빌더: 비차단·8스레드 같은 키 160회→빌드 1회·순서·실패 후 워커 생존·종료 제한 / `arm64-pipe-async-unit` lavapipe: 600 ms 컴파일 중 exec가 300 ms 안에 반환·poll 즉시 반환·재실행 픽셀이 동기 결과와 같음·뒤 exec가 추월하지 않음·실패 1회 보고·종료 시 1.5 s 이내); 새 시험 40회 반복 실패 0, 전체 meson 216건 중 OK 214 / FAIL 0 / SKIP 2(병합 후 확인). **한계(미검증)**: Adreno Turnip 실기기 검증 없음(20~32 s 컴파일은 sleep으로 모사), 같은 VkDevice에서 워커의 `vkCreateGraphicsPipelines`와 다른 호출이 동시에 일어나는 것이 Turnip에서 문제없는지 모름, mapped surface/linear/flag 0x04 조합의 롤백은 단위 시험이 없음(WindowServer 프레임으로 확인 필요), 보류 시간만큼 해당 채널 스탬프가 늦어져 게스트 watchdog에 걸리는지 모름, tile/compute 파이프라인·unnorm 셰이더 모듈은 여전히 동기. **Henge**: 복제본 부팅 대화상자에 "파이프라인 컴파일 비동기 실험(LAGFX_PIPE_ASYNC=1, 기본 꺼짐, 기억 안 함, 기기 검증 안 됨)" 체크박스 추가, 상속된 환경값은 지우고 실행 노트에 `pipe_async=ON/OFF` 기록, JVM 시험 2건. **기기에서 확인할 것**: 이 옵션을 켜고 003 A8xx(FS 09fbb7b8, 22 s 컴파일)를 부팅 — 컴파일 중에도 화면/타이머가 반응하는지, `g7-pipe-built async=1 build_ms`, 카운터 `exec_deferred_pipe`/`exec_redriven_pipe`/`pipe_async_ok`/`pipe_async_fail`/`pipe_defer_sync_fallback`, DEVICE_LOST 여부. 비교용으로 끈 상태도 한 번. **미해결**: 이 변경은 컴파일이 오래 걸리는 문제를 가리는 것이지 FS 09fbb7b8 실행 후 fence 미신호(DEVICE_LOST, 112번)를 고치는 것이 아니다.

121. **120번 리뷰 반영(호스트 시험)**. ① **긴 대기 시험**: `pipeline-async-unit`에 `LAGFX_LONG_TESTS=1`일 때만 도는 시험 추가 — 가짜 빌더 25 s(기기에서 본 Turnip 컴파일 시간), 2개 키 병렬 컴파일, 25 s 동안 1240번의 요청/poll 전부 최악 1 ms(기준 50 ms 미만), 결과는 24.9~27 s 사이에만 도착, 컴파일 도중 종료는 300 ms 한도에서 300 ms에 반환(워커 detach, 호출자가 객체를 leak). 기본 `meson test`에는 환경변수가 없어 건너뛴다(약 28 s 소요) — 손으로 한 번 실행해 통과 확인. ② **캡처 안내**: Render Replay 캡처(`LAGFX_ARM64_DUMP_DATA=1`)가 켜져 있으면 라이브러리가 되돌릴 수 없어 동기로 컴파일한다 — 옵션 문구와 실행 노트(`pipe_async=ON … no effect`)에 명시, JVM 시험 1건. **아직 안 한 보완(리뷰 목록)**: mapped surface·write-back 롤백 조합, Render+Info+Compute 혼합, 다중 채널 재실행 순서, 컴파일 중 VM/장치 종료 순서, 워커 추가의 RSS 증가 측정 — 단위 시험 없음. 이들은 기기 로그 없이도 호스트에서 시험할 수 있으므로 다음 작업이다. 3번(컴파일 락 분리)은 기기 검증 전까지 "구현·호스트 검증"이며 완료가 아니다.

122. **Compute 실행 옵션 연결 + ROM 해시 기록 + 긴 시험 보완(구현, 호스트 시험)**. ① **Compute 옵션**: 복제본 부팅 대화상자에 "Compute 실행 실험"(`LAGFX_ARM64_COMPUTE=1`, **GPU 실제 실행과 함께만**, 기본 꺼짐, 기억 안 함) 추가. 이 변수는 지금까지 Henge 어디에서도 설정되지 않았으므로(원장 118) 004의 `seg_unsupported` 204개는 게이트가 꺼진 탓일 가능성이 크다 — 켜면 라이브러리의 기존 compute 경로(디코더·파이프라인·dispatch·write-back)가 실행된다. 일부 레코드 배치(200·202·203·208)는 가정이고 기기 샘플은 203 한 개뿐이라 **게스트 버퍼를 잘못 쓸 위험이 있는 실험**이다(옵션 문구·실행 노트 `compute=ON … assumed`에 명시). GPU 실행이 꺼져 있으면 설정하지 않고 노트에 이유를 쓴다. 상속된 환경값은 지운다. JVM 시험 3건. ② **ROM 해시**: 실행 시작 때 ROM 파일의 SHA-256과 크기를 `g7-run-config`에 기록(`rom_sha256=… rom_bytes=…`), 내보내기 manifest에 `run_rom_sha256`·`run_rom_bytes`(옛 로그는 "not recorded"). JVM 시험 3건(알려진 해시 'abc', 없는 파일 'unreadable', 실제 ZIP 안 `export-info.txt` 확인). 이제 003과 004의 ROM이 같은지는 두 실행 자료의 해시 비교로 알 수 있다 — 아직 비교한 것은 아니다. ③ **긴 시험 보완(lagfx)**: 종료 한도 시험의 통과 범위를 300 ms 한도에 맞춰 250~700 ms로 좁히고(이전 1500 ms 미만), 두 번째 키의 완료 시간(24.9~27 s)을 따로 측정; `LAGFX_LONG_TESTS=1`로 2회 통과. 이 시험은 가짜 빌더이므로 **VM 전체 응답성의 증거가 아니다**(실제 Vulkan 컴파일·VM 장치 처리·게스트 화면 반응·Turnip 장시간 안정성은 미검증). **미구현**: 공통 run_id, 4K, PVG 표면 게시, 게스트 입력, 컴파일 비동기의 롤백 조합 시험 5건, Recovery 부팅 선택, `gpu sync guards`.

## 123. clone-003 A8xx Turnip, async OFF 기준선 실행 분석 (빌드 1f55cd3 / lagfx bea9e5c)

**관측(기기 로그·ZIP 사실)**: clone-003, 드라이버 turnip-a8xx, `pipe_async=OFF`, gpu_exec=ON, 180 s 시간제한 실행(`vm_stop_confirmed=1`, `disk_flush=ok`, `macos_boot=not-determined`, `g7-cboot-exit: 0`). 파이프라인 빌드는 대부분 0~10 ms, 1건 1012 ms(pipe_ref=60), 1건 **36219 ms**(pipe_ref=37, `framebuffer_fetch=1`, `n_bind=32`, `async=0`). 그 뒤 `g7-exec-fail-bundle`(fence NOT signalled) 3건이 기록됐고 세 번들(`pipefail_246200…`, `7b2b5e…`, `aba5b8…`) 중 `7b2b5e…`·`aba5b8…`은 vs/fs 바이트코드 해시가 같다(fs.bc 75600 B, 해시 접두 220d1096 / vs 8feeb5c9). 이후 로그 41055행에 `VK_ERROR_DEVICE_LOST`가 한 번 나오고 새 GPU 제출은 중단됨. VUID 줄은 0건. `mapped_unsupported`는 454까지 증가(전부 site 8), `seg_unsupported=0`(Compute 게이트 꺼짐과 일치). ZIP 안 `g7-mapdesc-undecoded` 줄은 이 빌드에 없어 0건(이 진단은 이후 커밋에서 추가됨 — 새 APK 실행 필요).

**manifest 사실**: `run_clone=clone-003`, `run_clone_origin=clone-001`, source_state 두 기록 모두 `in_progress`(일치), GPT: ISC 500 MiB + APFS Container + APFS-Recovery 컨테이너(5368668160 B) 존재, `run_boot_cmdline_len=196`(BaseSystem.dmg 루트 이름, 복구 환경 형태 부팅). ROM 해시 줄은 이 빌드에 없음(옛 빌드).

**해석(가설, 증명 아님)**: 36 s 컴파일 + 미신호 fence + DEVICE_LOST가 같은 프래그먼트 셰이더(framebuffer-fetch)에서 반복됨 — 이전 관측(FS 09fbb7b8)과 같은 양상이다. 두 번들의 FS가 동일하다는 것은 확인했으나, 이전 번들과 같은 셰이더인지는 해시 체계가 달라 대조하지 않았다. async 컴파일은 긴 컴파일을 가릴 뿐 fence 미신호를 고치지 않는다(원장 120). 원인이 framebuffer-fetch 경로의 Turnip A8xx 드라이버/GPU 문제인지 우리 쪽 렌더 패스 구성인지는 **미확정**.

**상태**: 구현 없음(분석만). 호스트시험 해당 없음. CI 해당 없음. 기기 검증: 이 실행은 수정 효과의 증거가 아니라 async OFF 기준선이다.

**다음 비교(사용자 기기 실행 필요)**: 같은 설정(clone-003, turnip-a8xx)에서 async ON 실행의 `g7-pipe-built async=1 build_ms`, DEVICE_LOST 여부, 새 빌드의 `g7-mapdesc-undecoded`·`run_rom_sha256`.

## 124. clone-003 Qualcomm 시스템 드라이버(Adreno 840), async ON 실행 분석 (빌드 1f55cd3 / lagfx bea9e5c)

**관측**: clone-003, `vk_driver=system`(Qualcomm Adreno Vulkan Driver 0x8034a013), `pipe_async=ON`, gpu_exec=ON, pipeline_matrix=ON, 180 s 시간제한 정상 종료(`vm_stop_confirmed=1`, `disk_flush=ok`). `g7-pipe-built` 44건 모두 `async=1`, 최대 build_ms=70(Turnip 기준선의 36219 ms 같은 장시간 빌드 없음). `VK_ERROR_DEVICE_LOST`·`exec-fail-bundle` 없음. 대신 `pipeline-build-fail: VK_ERROR_UNKNOWN(-13)` 3건(distinct_failures 1·2…)과 `pipeline-build-fail-spv` 75줄(vs 832025a0…: 60, vs ffc34082…: 17). 실패 쌍 중 하나는 vs 7628 B / fs 255588 B이며 color_format=97·44 등으로 나타남. 실패 번들 3건(`pipefail_df70989c…` 등; 두 번들의 fs.bc 해시 접두 220d1096는 003 Turnip 실행의 번들과 같음).

**핵심 사실(대조)**: 원장 123의 Turnip A8xx 미신호 fence 번들(vs 7628 B, fs 255588 B)과 이번 Qualcomm -13 실패 쌍이 **같은 셰이더 쌍**이다(바이트 크기와 fs.bc 해시 접두 일치). 즉 한 드라이버에서는 즉시 -13으로 실패하고 다른 드라이버에서는 긴 컴파일·미신호 fence로 나타난다.

**해석(가설)**: 드라이버별 버그가 아니라 이 셰이더/파이프라인 입력 자체(fs 255588 B 대형 모듈, 또는 입력 구성)가 두 드라이버 모두에 부담이라는 쪽이 더 유력하다. 단 증명은 아니다 — 두 드라이버가 서로 다른 독립 버그를 가진 경우를 배제하지 못함.

**async 효과**: Qualcomm에서는 컴파일이 즉시 실패하므로 async 켜짐의 이점·위험을 이 실행으로는 판단할 수 없다. Turnip A8xx에서 async ON 비교는 아직 없다.

**상태**: 구현 없음(분석만). 호스트시험·CI 해당 없음. 기기 검증: 수정 효과 증거 아님. 이 빌드에는 `g7-mapdesc-undecoded`·ROM 해시가 없다(0건).

**다음(호스트 가능)**: 번들(`pipeline-repro`)로 lavapipe에서 같은 쌍을 재빌드해 fs 255588 B 모듈이 SPIR-V 검증·최적화(spirv-val/opt) 단계에서 문제를 일으키는지, 그리고 SPIR-V 크기 축소(미사용 함수 제거) 시 두 드라이버 증상이 바뀌는지 시험할 후보를 설계.

## 125. clone-003 A8xx Turnip, async ON 비교 실행 분석 (빌드 1f55cd3 / lagfx bea9e5c)

**관측**: clone-003, turnip-a8xx(Mesa 27.0.0-devel, Adreno 840), `pipe_async=ON`, gpu_exec=ON, 180 s 시간제한 정상 종료(`vm_stop_confirmed=1`, `disk_flush=ok`). 느린 빌드는 1건: `g7-pipe-slow-vk: vkCreateGraphicsPipelines alone took 53932 ms (VkResult 0) vs_spirv=7628 B hash=832025a0… fs_spirv=255588 B hash=42efc320…`(pipe_ref=40, framebuffer_fetch=1, n_bind=32, `async=1`, build_ms=53938). 그 파이프라인을 쓰는 exec 직후 `VK_ERROR_DEVICE_LOST` → 이후 `exec FAILED(submit or fence wait error)` 번들 6건(`fence NOT signalled` 문구 아님), 그 뒤 무관한 파이프라인(fs 364 B, 3404 B, 1272 B 등)도 장치 상실 상태라 줄줄이 실패. `DEVICE_LOST` 16줄. 다른 빌드는 21~25 ms 수준.

**대조(원장 123·124와 함께)**: 같은 셰이더 쌍(vs 7628 B / fs 255588 B)에 대해
- Qualcomm 시스템 드라이버: 즉시 `VK_ERROR_UNKNOWN(-13)` (원장 124)
- Turnip A8xx async OFF: 36 s 컴파일 후 fence 미신호 (원장 123)
- Turnip A8xx async ON: 54 s 컴파일(워커에서) 후 제출 시 DEVICE_LOST (이번)
세 실행 모두 이 쌍에서 실패한다. async는 컴파일 대기를 호스트 스레드에서 떼어 냈을 뿐 결과를 바꾸지 못했다(예상대로 — 원장 120).

**해석(가설)**: 실패의 중심은 이 파이프라인 입력(fs 255588 B, framebuffer-fetch, n_bind=32)이며 드라이버 하나의 문제로 보기 어렵다. 다만 증명은 아니다. 다음 질문은 "fs 255588 B가 왜 이렇게 큰가"(air2spirv 산출물 크기·미사용 코드·framebuffer-fetch 변환 방식)이다.

**상태**: 구현 없음(분석만). 호스트시험·CI 해당 없음. 기기 검증: async ON이 DEVICE_LOST를 막는다는 가설은 **기각**(막지 못함). 이 빌드에는 `g7-mapdesc-undecoded`·ROM 해시가 없다(0건). 이 실행 번들 7건 중 `pipefail_554e60…`·`e56c99…`이 문제 쌍(fs.bc 해시 접두 220d1096).

**다음(호스트)**: 번들의 fs.spv(255588 B)를 spirv-dis/stats로 분해해 크기의 주 원인(함수 수·인라인·switch/phi 규모)을 파악하고, 줄일 수 있는 변환 단계를 찾는다. 줄인 결과로 lavapipe 정확성 시험을 유지한 채 후보를 만든다.

## 126. 문제 셰이더 쌍 fs.spv 호스트 분해 (번들 pipefail_554e6075…, 원장 123~125의 쌍)

**호스트 측정(spirv-dis/opt, 이 번들 한정)**: fs.spv 255588 B, 13819줄, 함수 56개, `OpFunctionCall` 162, 기본 블록(OpLabel) 723, `OpLoopMerge` 14, `OpSwitch` 14, `OpPhi` 0, 이미지 읽기/가져오기/샘플 74, `OpAccessChain` 195, Function 저장소 변수 367, 가장 많은 명령은 OpConstant 1691·OpLoad 1628·OpStore 1506·OpVectorShuffle 921·OpSelect 689. 캡: Int64·Float16·Int8·Int16·InputAttachment·StorageBuffer 8/16bit 등. `spirv-val` 오류 없음. 죽은 함수 없음(`--eliminate-dead-functions` 후 크기 동일). 호출을 모두 인라인하면 447264 B, `spirv-opt -O` 후 9275828 B(약 9.3 MB)로 커진다.

**해석(가설)**: 이 셰이더는 호출 162회·루프 14·switch 14를 가진 큰 함수 묶음이다. 드라이버 컴파일러가 인라인·전개를 하면 크기가 수십 배로 불어날 수 있어, Turnip의 36~54 s 컴파일과 Qualcomm -13이 이 구조와 관련될 **가능성**이 있다. 단 `spirv-opt -O`는 드라이버(ir3 등)의 실제 동작이 아니므로 인과의 증거는 아니다.

**미확인**: 이 fs가 어떤 AIR 함수에서 왔는지(air[fs=a08c83bf]), 루프·switch 14개가 어디서 생기는지(texture 샘플러 상태 분기 같은 것인지), framebuffer-fetch 변환과의 관계.

**상태**: 호스트 분석만, 코드 변경 없음, 기기 검증 없음.

## 127. 126 정정 + spirv-opt 패스별 크기 + Raster-order 실험 옵션

**정정**: 126번은 이 셰이더(A2Xghfc, fs 255588 B)를 처음 분해한 것처럼 썼으나, 같은 셰이더는 원장 후속 49(함수 56·호출 162·블록 723·OpSwitch 14·phi 0, spirv-opt -O/-Os 9.5 MB, 지역 SSA 재작성 1.06 MB)와 후속 52(SSA 승격 ON: 354→272 KB(-23%)인데도 컴파일 36 s·DEVICE_LOST 동일)에서 이미 분석되어 있었다. 126의 "크기·인라인이 원인일 가능성"은 후속 52로 **이미 약화된 가설**이며, 126의 수치는 재확인일 뿐 새 증거가 아니다. (이번 번들 fs 255588 B는 기기 번들이고 49의 354 KB는 저장소 픽스처로 크기가 다르다 — 같은 AIR 함수 A2Xghfc, 번들과 픽스처의 차이는 미확인.)

**새로 측정한 것(이번 번들 fs.spv, 호스트, spirv-opt 패스 단독)**: 255588 B 기준 — 인라인 447264 / 지역 SSA 재작성(`--eliminate-local-multi-store`·`--ssa-rewrite`) 965812 / 인라인+SSA 1155808 / `--merge-return` 단독 258348 / `--merge-return`+인라인 868468 / 그 위에 SSA까지 쌓은 `-O`형 사슬 9.32 MB, `-Os` 9.27 MB. 나머지 단독 패스(ccp·simplify·redundancy·scalar-replacement·loop-unroll·if-conversion 등)는 ±3% 이내(`--unify-const` -6.7%). `-Os` 결과는 OpPhi 7794개, 최대 한 phi가 약 468 갈래, phi 피연산자 약 216만 토큰 — 크기는 코드가 아니라 `merge-return`이 만든 단일 반환 블록의 넓은 phi 때문. 즉 9.3 MB는 spirv-opt 고유 현상(merge-return+인라인+SSA 조합)이고 드라이버 동작의 증거가 아니다. 이 번들 fs는 SPIR-V 반환 70(값 반환 68).

**AIR 쪽(llvm-dis, fs.bc 75600 B)**: 함수 56개(SPIR-V와 같음, 변환이 함수를 늘리지 않음), `switch` 31, `ret` 56, `phi` 129, 8139줄. SPIR-V에는 phi 0(지역값이 Function 변수로 번역됨, 후속 49와 일치), OpSwitch 14(AIR 31 → SPIR-V 14로 줄어듦: 일부는 select·cmp로 바뀐 것으로 보이나 미확인). 함수명 `UberShaderIDhfE…box_sample_8_tap` 등 → Apple UberShader<half,float>의 샘플 변형들.

**구현**: Henge 시작 대화상자에 실험 항목 'Raster-order 접근 끄기'(`LAGFX_VK_NO_RASTER_ORDER=1`, 기본 꺼짐, 기억 안 함, 상속값 제거, 실행 노트 `raster_order=…`). 근거: 번들 파이프라인은 raster-order 접근 활성 + 입력 attachment 2·color 2·n_bind 32(검토 지적)이고, 저장소의 pipe13-analysis.md가 이 노브(c4)를 계획만 해 두었으나 Henge에서 켤 방법이 없었다. 가설: framebuffer-fetch를 raster-order 플래그 없이 만들면 Turnip A8xx의 36~54 s 컴파일 또는 DEVICE_LOST가 달라질 수 있다 — 달라진다는 근거는 없고 **가르는 시험**일 뿐이다. 부작용: 겹치는 조각에서 오래된 값을 읽을 수 있어 제품 적용 아님. JVM 시험 2건 추가, 전체 743 PASS / 0 FAIL(`tools/g7-exec-launcher-test.sh`).

**상태**: 구현·호스트시험 있음(Henge 쪽 환경변수 전달만; lagfx 쪽 `LAGFX_VK_NO_RASTER_ORDER` 처리는 기존 코드). CI 미확인. 기기 미검증. **미구현/미확인**: 큰 FS를 줄이는 변환기 수정(후속 52로 크기 감소가 증상을 바꾸지 못함 → 우선순위 낮음), fbfetch 변환 전후 구조 비교, lavapipe 정확성 비교(후속 49: 변형당 수 분).

## 128. 127 검토 반영: CI·번들/픽스처 차이·raster-order OFF의 실행 경로 차이 (구현 아님, 호스트 분석)

**CI**: 7ca5d83의 Android G7 lagfx APK, Android engine build, Build Henge IPA 모두 success(직전 43606ab의 APK 실패는 Maven Central 의존성 해석 실패 — 코드 원인 아님, turnip·turnip-a8xx 작업은 성공).

**구분(검토 8)**: 127의 Raster-order 항목은 **실험 수단 추가**이지 문제 해결이 아니다. UberShader·Framebuffer fetch는 미완료로 유지.

**번들 FS 255,588 B vs 픽스처 354 KB(검토 2)**: 번들의 `fs.bc`(75600 B)와 저장소 픽스처 `tests/fixtures/uber_a2xghfc_231501.air.bc`는 **바이트 동일**(cmp 차이 없음, llvm-dis 8139줄·함수 56개 동일). 현재 변환기로 픽스처를 번역하면 255,496 B(번들은 255,588 B, 92 B 차이 — 이후 파이프라인 단계(정점 출력 시그니처 등)로 추정, 미확인). 원장 49·52의 354 KB는 옛 변환기(lagfx fc3f99d)의 출력이므로, **같은 AIR 입력에서 변환기 버전 사이에 SPIR-V가 약 28% 줄었다**(어느 커밋 때문인지는 추적하지 않음). 줄어든 뒤에도 Turnip 지연·DEVICE_LOST, Qualcomm -13이 그대로라는 또 하나의 자료이며 크기 가설을 더 약화시킨다(여전히 인과 배제는 아님).

**호스트 재현(`pipeline-repro`, lavapipe llvmpipe)**: 이 번들의 파이프라인은 3.7 s에 3회 모두 빌드 성공(기록은 0 = 성공, 호스트와 기기의 장치·capability mask 차이는 도구가 경고). 즉 호스트 SPIR-V 검증·lavapipe 컴파일에서는 문제가 재현되지 않는다 — 실패는 기기 드라이버 쪽에서만 관측된다.

**Qualcomm에서 raster-order 가설은 이미 약함(원장 79·80)**: 기기 매트릭스에서 ROAA 플래그가 없는 변형까지 모두 -13, 실패는 FS 모듈 본문을 따라간다. 따라서 이번 Raster-order 시험은 사실상 **Turnip(A8xx)의 지연·DEVICE_LOST** 질문에만 새 정보를 준다.

**Raster-order OFF가 바꾸는 실행 경로(검토 4, 소스 확인 — lagfx instance.c:875, arm64_exec_run.c:605·1555)**: ① 장치 생성 때 `rasterizationOrderColorAttachmentAccess` 기능·확장을 켜지 않음(로그 `raster_order_enabled=0`로 확인 가능; 이전 실행은 `raster_order_enabled=1`). ② fetch 파이프라인의 color-blend `RASTERIZATION_ORDER_ATTACHMENT_ACCESS` 플래그가 꺼짐(파이프라인 키도 달라짐). ③ fetch draw에서 (primitive×instance)>1이면 **primitive마다 sub-draw로 쪼개고 사이에 by-region barrier**를 넣음(상한 16384, 초과 시 draw 거부=`fbf_split_capped`, 화면 누락). 따라서 결과 해석 시 컴파일 시간뿐 아니라 `fbf_split_draws/subdraws/capped`, `draws_skipped`, barrier 수를 같이 봐야 한다(검토의 판정표 수용).

**미실시(검토 3·6)**: framebuffer-fetch 변환 전후 SPIR-V 구조 비교, lavapipe 비트 단위 정확성 시험(변형당 수 분; 이번 턴에는 시작하지 않음). 둘 다 미완료로 남김.

## 129. 번들 vs 변환기 출력의 명령어 단위 비교(fbfetch 변환 전후) — 호스트, 구현 없음

**방법**: 현재 변환기 출력(`air-translate`, 픽스처 AIR, 255,496 B)과 기기 번들 fs.spv(255,588 B)를 `spirv-dis`로 풀어 id 번호를 지우고 diff.

**결과(검토 3·원장 128의 92 B 차이 규명)**: 본문(함수 56개·루프·switch·제어 흐름)은 **동일**하고 차이는 파이프라인 단계의 인터페이스 변환뿐이다: ① `OpCapability InputAttachment` 추가, ② 입력 `OpLoad`(vec4) 3개 → `OpImageRead`(SubpassData 입력 attachment 2개, 타입 `OpTypeImage … SubpassData`와 UniformConstant 변수 2개), ③ 디스크립터 Binding 번호 재배치(0.. → 16.. 등 25행), ④ `gl_FragCoord`·`gl_PointCoord` Input 변수 노출, ⑤ StorageBuffer 구조체/포인터 몇 개(바인딩 레이아웃 반영). 따라서 **framebuffer-fetch 변환은 셰이더 본문을 건드리지 않고 읽기 지점 2곳과 인터페이스만 바꾼다** — 255 KB 본문의 복잡도(제어 흐름·Function 변수 3171·분기 구조)는 fbfetch 변환과 무관하게 이미 변환기 출력에 있다. (fbfetch 변환 전후의 *코드 크기 차이*는 약 92 B뿐이므로 "fbfetch가 코드 팽창을 만든다"는 가설은 기각.)

**한계**: 동일 본문이 fbfetch가 없는 파이프라인에서 Turnip/Qualcomm으로 빌드·실행되는지는 이 비교로 알 수 없다(번들에는 fbfetch 사용 파이프라인만 있음). 그 대조(같은 FS를 fbfetch 읽기 없이 만든 변형)는 `pipeline-repro` 변형 매트릭스에서 이미 d2(stub VS + 실제 FS) FAIL로 기록되어 Qualcomm에는 해당 정보가 있다(원장 79·80, fbfetch 여부와 무관하게 FS 본문을 따라 실패).

**lavapipe 정확성 시험(검토 2·6)**: `LAGFX_SSA_TEST_BIG=1 tests/spv-ssa-lavapipe`를 시작했다(원본과 SSA 승격본의 비트 단위 출력 비교, 시드 3개, 음성 대조 포함). 작은 변형들은 모두 bit-identical이고 음성 대조(OpFAdd→OpFSub)는 예상대로 차이를 보였다. 큰 셰이더(login_xgc, uber_a2xghfc)는 변형당 수 분: 이 기록 시점에 약 8분 경과, 결과 미확정(아래 갱신 참조). 이 시험은 SSA 승격의 의미 보존만 보며 **GPU fence 완료·기기 정확성은 검증하지 않는다**.

## 130. Raster-order OFF 기기 실행(clone-003, Turnip A8xx, async ON; Henge 7ca5d83 / lagfx d803327)

**설정 확인(로그)**: `raster_order=OFF (LAGFX_VK_NO_RASTER_ORDER=1…)` 노트, 라이브러리 쪽 `raster_order_enabled=0`(요청이 실제로 적용됨), `pipe_async=ON`, gpu_exec=ON, 180 s 정상 종료. 새 빌드라 `rom_sha256=fd4973e42e609751830df6f3dd2d2b2ad2309fe38f0ca0f5aba02dcbefe45f91`, `rom_bytes=214904` 기록됨(003 값; 004 값과의 비교는 004 실행 자료가 있어야 함).

**결과**: 같은 셰이더 쌍(vs 7628 B hash 832025a0…, fs 255588 B hash 42efc320…)의 `vkCreateGraphicsPipelines`가 **38409 ms**(VkResult 0)로 여전히 느리고(async=1, build_ms 38419), 그 파이프라인(pipe_ref=28, fetch)을 쓰는 exec(1920×1080, draws=1, fetch_draws=1)에서 `VK_ERROR_DEVICE_LOST`(8줄, exec-fail-bundle 4건)가 다시 발생. 즉 **raster-order 접근을 끄고 framebuffer-fetch draw를 분할해도 증상이 그대로**다.

**검토 6 조건 확인**: 이 draw는 실제로 분할되어 실행됐다(`fbf_split draws=1 subdraws=2 capped=0 unsupported=0` — 상한 초과로 거부된 것이 아님). 따라서 "DEVICE_LOST가 사라진 것이 draw 거부 때문"인 경우는 해당 없고, 반대로 분할 실행에서도 DEVICE_LOST가 난다. **Raster-order 가설은 Turnip에서도 약화**(Qualcomm은 원장 79·80으로 이미 약화). 단 모든 요인 배제는 아니다: fetch 입력 attachment 자체의 사용(IADROP 형 시험), 큰 FS 본문 등은 남음.

**mapped_unsupported(site 8)의 성격**: 118건 전부 site 8(create_image 실패)이고, `g7-gpu-unsup`의 마지막 0 줄(501610행)이 DEVICE_LOST(501669행)보다 앞서므로 **장치 상실 이후에 생긴 후속 결과**로 보인다(순서 근거; 직접 인과 증명은 아님). `g7-mapdesc-undecoded` 줄이 0건인 것은 이 진단이 site 0(디스크립터 해석 실패)에만 로그를 남기기 때문이고 site 0 카운터가 0이므로 정상이다 — 즉 지금까지 "해석 못 하는 mapped 디스크립터 160건"이라 본 수치는 이번 Turnip 실행들에서는 DEVICE_LOST 후속 create_image 실패였고, 해석 실패 종류 조사는 해당 없음(기본 드라이버 실행 자료에서 site 0이 0이었는지는 별도 확인 필요).

**다음 후보(호스트)**: 증상이 raster-order·async·크기와 무관하게 이 FS+fetch 파이프라인에서 반복 → 남은 후보는 ① fetch 읽기(입력 attachment 2개)를 제거한 같은 FS 변형이 Turnip에서 빌드·실행되는가(기기 필요, 번들 변형 도구 `spv-variant` 존재), ② FS 본문 자체. 다음 기기 시험은 IADROP류 변형 1회로 제한.

**lavapipe 정확성(원장 129 이어서)**: `LAGFX_SSA_TEST_BIG=1` 실행은 약 9분 시점에서 login_xgc까지 완료·uber 변형 진행 중(미완료 — 결과 미확정).

## 131. 완료 poll 과다 호출 제한 구현(검토 5의 P1) — 구현, 컴파일 점검만

**관측(로그 `g7-gpu-hold` poll[n=…] 10 s 구간 최댓값)**: Turnip async OFF 18,943 / Qualcomm async ON 5,816 / Turnip async ON 164,823(앞 실행) → 173,343(Raster-order OFF 실행). 즉 Turnip async ON에서만 초당 약 17,000회 `lagfx_device_poll_completions` 호출, 10 s 창 중 약 1.2~1.3 s(12~13 %)를 라이브러리 안에서 보냄. 원인(소스): `hv_pvg_lite_poll`이 CPU0 틱마다 `hv_pvg_lagfx_poll`을 부르고(주석은 "최대 10 ms 간격"이지만 실제 호출 빈도는 훨씬 높음), 완료 대기 stamp가 남아 있는 동안 매 호출이 장치 잠금을 잡고 라이브러리를 호출. async 빌드가 exec를 보류하는 수십 초 동안 `pending_completions != 0`이 유지돼 이 호출이 계속 이어짐.

**구현**(devices/pvg_lagfx.c): `lagfx_device_poll_completions` 호출을 **최소 1 ms 간격**으로 제한(`CLOCK_MONOTONIC`, atomic 시각, 시계 역행·첫 호출 처리). `diag_tick`과 `pending_completions` 확인은 그대로. 영향: fence가 신호된 뒤 stamp 완료·인터럽트가 최대 약 1 ms 늦을 수 있음(기존 상한 10 ms 안). 이 변경이 Barrier timeout 4건·Barrier holds 7만 회와 관련 있는지는 **미확인**(holds는 별도 경로 수치이며 이 변경은 건드리지 않음).

**검증 상태**: `gcc -fsyntax-only -DHV_WITH_LAGFX`로 컴파일 점검만 통과. 호스트 단위시험 없음(`tests/test_pvg.c`는 lite 경로이고 lagfx 연결은 `HV_WITH_LAGFX` 빌드에서만 존재), CI·기기 미검증. 효과(poll 횟수 감소, 로그 용량 감소, 지연 증가 없음)는 다음 기기 로그의 `g7-gpu-hold poll[n=…]`로만 확인 가능.

**lavapipe 정확성(129 이어서)**: `LAGFX_SSA_TEST_BIG=1` 시험은 이 기록 시점에 약 15분 경과, uber 변형 결과 미확정.

## 132. 점검(재개 후): CI·lavapipe 시험 상태 정정, 기존 `--draw` 재현 도구로 호스트 draw 실행

**CI**: 6bf2cb8의 APK·engine·IPA 모두 success.

**정정 1**: 131번 말미에 "실제 draw까지 수행하는 독립 재현 프로그램은 아직 없다"고 썼으나 `pipeline-repro --draw [--draw-timeout ms]`가 이미 있다(렌더 타깃·합성 입력·submit·fence·읽기 포함). 새로 만들 필요가 없었고, 그 도구로 호스트에서 실행했다.

**호스트 draw 실행(번들 pipefail_554e6075…, llvmpipe, 약 69 s)**: 번들 해시 일치(vs 832025a0…, fs 42efc320…), 바인딩 32개 레이아웃 생성, AS-IS 재빌드 3회 OK, `DRAW: COMPLETED: submit OK, fence signalled, 64x64 readback 0 of 4095 pixels differ from pixel 0, centre pixel bf8040ff (clear colour 0.25 0.5 0.75 1)`, verdict 1(completed). 즉 **호스트 lavapipe에서는 이 파이프라인의 draw가 제출·fence 완료까지 정상**이다. 단 입력이 합성이라 결과 픽셀이 지움 색과 같다 = 의미 있는 렌더링 결과를 검증한 것이 아니다(완료 여부만 의미 있음). 기기(Adreno 840 Turnip/Qualcomm)와 장치·capability mask가 달라 실패가 재현되지 않는 것은 예상 범위이며 드라이버 결함을 입증하지 않는다.

**정정 2**: lavapipe SSA 정확성 시험(`LAGFX_SSA_TEST_BIG=1`)은 세션 일시중지 동안 프로세스가 사라졌고, 기록은 login_xgc 기준 결과(3 시드, 시드 간 상이·참조 실행 정상)까지만 있다. uber 변형 결과는 **얻지 못했다(미완료)**. 이전 보고의 "진행 중"은 "중단됨"이 맞다. 이 시험은 SSA 승격의 의미 보존만 보며 기기 문제 해결과 무관하다(후속 52로 크기 감소가 증상을 바꾸지 못함).

**남은 일**: `--draw`의 입력을 번들의 실제 디스크립터·텍스처 값으로 채우는 확장(합성 입력 한계 해소)은 미구현. 기기 시험은 6bf2cb8 APK로 poll 횟수 확인 1회만 요청.

## 133. `pipeline-repro --draw` 출력 판정 보강(검토 1) — 구현, 호스트 확인

**64×64에서 "4095"의 의미**: 코드(repro_draw.c)가 픽셀 0을 기준으로 나머지 4095개를 비교하고 분모를 `RT_W*RT_H-1`로 찍는다. 값 오류가 아니라 집계 방식(1픽셀 = 기준 픽셀).

**실제 결함 발견·수정**: 같은 파일이 `res->center_nonclear = 1`을 **무조건** 대입하고 있었다(이름과 달리 의미 없음; 이 필드를 읽는 곳은 없음). 또 "COMPLETED"는 제출·fence 완료만 뜻하고 프래그먼트 셰이더가 색을 바꿨는지는 보지 않았다. 변경: BGRA8(44)·RGBA8·RGBA16F(97)에서 모든 픽셀을 지움 색과 비교해 `center_nonclear`를 1(출력이 바뀜)/0(전부 지움 색)/2(미지원 형식)로 정직하게 채우고 `DRAW: FRAGMENT OUTPUT: CHANGED | NOT PROVEN | UNKNOWN` 줄을 추가.

**호스트 재실행(번들 pipefail_554e6075…)**: `COMPLETED … 0 of 4095 pixels differ` 후 `FRAGMENT OUTPUT: NOT PROVEN - every pixel still holds the clear colour`. 즉 이 합성 draw는 프래그먼트 셰이더가 색을 쓴 것을 증명하지 못한다(클리핑·전부 discard·쓰기 없음 중 어느 쪽인지 미구분). 가능한 원인은 합성 입력(텍스처·uniform이 0)으로 UberShader가 다른 분기로 가 아무것도 쓰지 않는 것으로 추정(미확인). 따라서 133 이전의 "호스트 draw 정상 완료"는 **제출·fence 완료만 확인**이며 렌더링 정확성은 미입증.

**미실시(검토 2~8)**: 실제 디스크립터·텍스처·정점·uniform 복원, Android에서 VM 없이 `--draw` 실행, 최소 실패 셰이더 축소, fetch 제거 변형(원인 분리용으로만), lavapipe 시험 계측(단계별 시간·중간 저장), Barrier timeout 4건·mapped_unsupported 118건 추가 분석, Poll 제한 단위시험(HV_WITH_LAGFX 연결부라 현재 호스트 시험 틀이 없음) — 모두 미착수. Poll 횟수 확인 전용 기기 시험은 보류(통합 APK에서 확인).

**변경**: lagfx 82ca6c4(Co-Authored-By 없음), Henge CI의 lagfx 핀을 82ca6c4로 갱신.

## 134. repro --draw 출력 판정: 전 attachment·허용오차·회귀시험 (133 검토 반영)

**구현(lagfx 0d14453)**: ① 모든 color attachment를 읽어 와 각각 판정(attachment k는 버퍼 오프셋 k*W*H*16), ② 지움 색 비교를 순수 함수 `lagfx_repro_count_off_clear`로 분리 — UNORM8은 채널별 ±1(0.5가 127/128로 변환되는 드라이버 차이 흡수), RGBA16F는 ±1 단위, 그 밖의 형식은 known=0(절대 "변함"으로 판정하지 않음), ③ 결과에 `out_known_mask`·`out_changed_mask` 추가(제출/fence 완료 verdict와 분리; verdict 값 자체는 호환 때문에 그대로 OK이므로 자동화는 이 마스크를 봐야 함), ④ 보고줄 `FRAGMENT OUTPUT colour k: CHANGED|NOT PROVEN|UNKNOWN` + 마스크 요약.
**호스트 시험**: 신규 단위시험 `repro-draw-verdict-unit`(GPU 없음; 무변화·±1 허용·진짜 다른 픽셀·RGBA/BGRA 채널 순서·F16·미지원 형식 known=0·두 번째 attachment만 변경) 통과, 실제 번들 재실행: 두 attachment 모두 NOT PROVEN(마스크 0x0 / 확인 0x3). 즉 합성 입력으로는 어느 렌더 타깃도 쓰이지 않았다.
**미반영(검토 지적 3번)**: 지움 색 기준을 "clear-only 실행 결과"로 대체하는 것은 하지 않고 ±1 허용으로 대신함(Turnip 같은 드라이버에서 반올림이 ±1을 넘는지는 미확인).
**미착수**: 실제 디스크립터·텍스처·정점·uniform·push constant·viewport·scissor 복원, Android 독립 `--draw`, 최소 실패 셰이더 축소, fetch 제거 변형, Barrier timeout 4건·mapped_unsupported 118건 추가 분석, Poll 제한 단위시험, lavapipe 시험 계측·재개, 003/004 ROM·디스크·AUX 비교(004 자료 필요), Recovery 부팅 선택. 독립 에이전트·worktree는 이번 턴도 쓰지 않았다(순차 처리).

## 135. 병렬 에이전트 4건 통합(A 입력 복원, E/F 분석, I 부팅 비교) + barrier·poll 구현

**구현 통합(lagfx c552368, 전체 meson 216 OK / 0 Fail)**
- **A(cf165ef)**: 실패 번들에는 파이프라인 서술자·레이아웃·SPIR-V만 있고 타깃 크기·버퍼/텍스처 내용·draw 인자·viewport·scissor는 없음을 소스로 확인. 새 exec 번들 캡처가 `exec.target/pipe_ref/first_draw/pass/fetch`를 기록하고 `--draw`가 이를 읽어 타깃 크기를 REAL로 쓰며, 입력 항목마다 `DRAW INPUT … REAL|SYNTHETIC|NONE` 줄과 "SYNTHETIC이 있으면 기록된 실패의 재현이 아님" 요약을 출력. 실제 입력은 Render Replay(`LAGFX_ARM64_DUMP_DATA=1`, `..._PIPE=<exec.pipe_ref>`)에 있고 `render-replay`가 이미 재생함(중복 개발 안 함). Render Replay 캡처를 `pipeline-repro`로 연결하는 것은 미구현.
- **barrier(fc1ebd5)**: 아래 E 분석에 따라 `lagfx_arm64_barrier_gate`가 차단 채널이 async 빌드를 기다리는 동안(`a64_pipe_wait_mask`)에는 재시도 예산을 쓰지 않고 HOLD만 한다(`barrier_pipe_holds` 신규 카운터, `g7-gpu-sync`에 출력). 단위시험 4b/4c 추가(예산 10배 호출해도 timeout 0 → 빌드 종료 후 정상 한도 적용 → 다른 채널의 빌드는 면제 아님).
- **poll(e20607b, Henge)**: `devices/poll_limit.h` + `tests/test_poll_limit.c`(일반·TSAN 통과).

**E 분석(에이전트, 로그 라인 근거)**: `barrier_timeouts=4`는 모두 ch4(swap)가 ch1 stamp를 기다리다 `letting it through`된 것. ch1의 head exec(0x43)가 async 파이프 빌드(pipe_ref=28, 38.4 s)로 14.5~52.9 s 홀드돼 ch1 stamp가 0x200에 고정 → **async 홀드의 결과**(강한 증거). 4건 모두 DEVICE_LOST(501669행)보다 앞 → DEVICE_LOST의 결과도 원인도 아님(시간순; 4번째는 79행·약 12 s 앞). `holds=79996/drains=80000`은 `retry_limit=20000`이 **호출 횟수**(시간 아님)를 세기 때문(4×19999, 4×20000으로 정확히 일치); 호출 주체는 셸 poll. 따라서 poll이 빠를수록(17k/s) 빌드 중 timeout이 반복된다 — poll 제한(1 ms)은 이를 5배 이상 늦추고 위 barrier 수정은 빌드 중 timeout 자체를 없앤다(둘 다 기기 미검증). DEVICE_LOST 자체의 원인은 로그에 없음(미확인).
**F 분석**: `mapped_unsupported=118`(site 8, create_image 실패)은 `g7-gpu-unsup` 501610행 값 0 → DEVICE_LOST(501669행) 이후 534962행에서 118로 처음 관측. 개별 실패 로그·vkCreateImage 코드는 남지 않아 형태(fourcc/format/크기) **미확인**. 가장 그럴듯한 원인은 장치 상실 후 create_image 말미의 submit_wait 즉시 실패(직접 증거 없음, 추정). `g7-gpu-fmt refused(...)`는 전부 0이라 포맷 거부는 아님. 로그 보강(site 8의 실패 단계·VkResult 기록)은 미구현.
**I 분석(003 vs 004, 읽기 전용)**: 호스트 입력은 같고 cmdline만 다름(003: 196 B `rp0=…arm64eBaseSystem.dmg`, 004·001: 0). 003은 iBoot 초기에 aux 512 KiB 통째 쓰기가 추가되고 NVRAM 'system' 파티션 첫 항목이 `boop-storage-non…`(001/004는 `auto-boot=true`). 이 NVRAM은 `3VVN`이 아니라 헤더 `5a820200 'nvram'`(iBoot 형식; `store_headers=0`과 로그 헤더 바이트를 직접 확인)이라 기존 `g7nv_preseed`는 항상 쓰지 못함. 호스트에 정상/Recovery 선택 코드는 없음. 004의 ROM 해시·GPT·LocalPolicy 자료 없음. 계획: ① aux NVRAM 영역(0xa00000~0xb00000) 읽기 전용 덤프 도구 → ② 003/004 평문 항목 비교 → ③ 파서 확정 후 쓰기·새 복제본에서만 시험. 1단계 미구현.
**미완료**: B(Android VM 없는 draw 실행) 에이전트 진행 중. UberShader 축소·fetch 제거 변형·lavapipe 시험 계측/재개·site 8 로그 보강·NVRAM 덤프 도구 미구현. 기기·CI 미검증.

## 136. barrier pipe-hold 상한 + 보고 형식 고정

- lagfx bca923f: `a64_pipe_wait_mask` 면제에 상한(`LAGFX_ARM64_BARRIER_PIPE_MS`, 기본 120000 ms) 추가. 상한을 넘으면 기존 호출 횟수 예산이 다시 적용되어 명령이 통과한다. 면제 시작 시각은 슬롯별로 기록하고 blocker 해제·let-through 시 초기화. 단위시험 4d(마스크가 영원히 켜진 상태에서 60 ms 후 면제 종료 → 1 timeout). 전체 meson 216 OK / 0 Fail / 2 SKIP. 기기 미검증.
- 미확인: 빌드 실패·취소·종료 시 마스크가 모든 경로에서 해제되는지는 읽기로만 확인(set 1곳, clear 3곳), 경로별 시험 없음 → 항목 4 부분 구현. barrier timeout이 DEVICE_LOST와 무관하다고 결론짓지 않음(미해결).
- 보고 형식과 전체 관리 항목 목록을 `report-format-and-master-list.md`에 고정.
- Henge LAGFX_SHA를 bca923f로 갱신.

## 137. 에이전트 B 통합(Android 독립 `--draw`)

- 에이전트 B(27d9485)를 research/g7-integ-apk에 병합. 기존 앱의 VM 없는 pipeline repro 대화상자에 Draw 옵션(기본 꺼짐, 1–120 s 타임아웃, Reduce와 동시 사용 불가), 환경 정리(`LAGFX_*` 전부 제거 후 드라이버 변수 재설정), 보고서의 `DRAW:` 요약 블록, 번들 목록 확장(`g7_pipefail_import` 드롭인 폴더) 추가. runner 바이너리·CI는 기존 것 그대로.
- 호스트: `tools/g7-exec-launcher-test.sh` ALL PASS(신규 `G7PipeReproDrawTest` 포함). 미검증: `G7ExecActivity` 컴파일(CI Gradle에서만 확인 가능), APK 생성, 세 드라이버의 기기 `--draw` 실행. runner 종료코드는 빌드 재현 여부이며 draw 판정은 `DRAW:` 줄로만 확인.
- 항목 9: 구현 중 → 구현 완료·검증 대기(CI APK·기기 확인 전).

## 138. APK CI 실패 수정 + Draw 판정·타임아웃·실험 조건 + 관리 목록 분리

- **정정**: 병합 6917e3b의 Android APK CI가 실패했다(`G7ExecActivity.airCaptureRoot()` 중복 정의, 에이전트 B 병합 시 발생; 보고에서 "CI 진행 중"으로만 적고 결과를 놓침). 중복 1줄 제거로 수정. 호스트 JVM 시험은 Android 클래스를 컴파일하지 않아 이 오류를 못 잡는다 → 재현 방지 시험은 없음(CI Gradle만이 확인).
- Draw 단계 판정(`G7PipeRepro.drawVerdict`): NONE / BUILD_FAILED / SKIPPED / SUBMIT_FAILED / FENCE_TIMEOUT / DEVICE_LOST / COMPLETED_OUTPUT_CHANGED / COMPLETED_NOT_PROVEN / COMPLETED_UNKNOWN, SYNTHETIC 입력이면 "재현 아님" 표시. 보고서에 `g7-pipelinerepro-draw-verdict:` 줄.
- Draw 펜스 제한을 대화상자에서 5/10/30/60/120 s 중 선택(이전: 내부 지원만, UI는 10 s 고정). Reduce 체크 문구에 Draw 불가 안내.
- 실험 조건 명시 선택: Raster-order 끄기 체크박스(기본 꺼짐) → `LAGFX_VK_NO_RASTER_ORDER=1`만 재설정, 보고서 머리 `env=`에 기록. 그 밖의 `LAGFX_*`는 계속 제거(SSA 등 다른 조건은 아직 선택 불가).
- 호스트: `G7PipeReproDrawTest`에 판정 9건·환경 2건·헤더 기록 추가. 기기·APK 미검증.
- 관리 목록: 관리 항목(M1)과 기술 과제(T 28건)를 분리 집계, 부분 구현 항목(Compute, 422f, 키보드·마우스)은 기존 구현/남은 세부로 구분.

## 139. 검토 반영(29d3a31 이후) + 병렬 에이전트 6건 착수

- **CI**: 29d3a31 Android G7 lagfx APK / IPA / engine 모두 success(앞 보고에서 확인 대기였던 것). APK 설치·기기 실행은 미확인.
- 기술 과제 #29(Android 전용 코드 사전 컴파일 검사) 등록 → 기술 과제 29건.
- Draw 판정: FENCE WAIT FAILED는 라이브러리의 `device_lost=1`일 때만 DEVICE_LOST, 아니면 FENCE_WAIT_FAILED_OTHER. SUBMIT FAILED는 `VK_ERROR_DEVICE_LOST` 문자열이 있을 때만 DEVICE_LOST. 출력 변화(COMPLETED_OUTPUT_CHANGED)는 렌더링 정확성의 증거가 아님(정확성 기준은 아직 없음, #17 남은 과제).
- 환경 옵션: 정적 전역 대신 스레드별(ThreadLocal) 보관.
- 시간 제한 범위: 프로세스 제한(기본 180 s: 빌드+matrix+기본 fence 10 s) + 사용자가 기본보다 길게 고른 fence 만큼 연장(120 s 선택 시 290 s). 보고서 머리 `limits=`에 기록. 파이프라인 빌드·matrix 개별 제한은 아직 없음(계측 필요).
- 병렬 에이전트(각자 worktree, push 안 함): A #8 / B #10·11 / C #4·27 / D #13·14·15 / E #12·24 / F #6·7·29. 결과 통합 전이라 해당 과제 상태는 그대로.
- 디스크: 내 시험 실행이 남긴 /tmp/clone* 1584개 삭제(여유 214 MB→12 GB).
## 140. 에이전트 D: NVRAM 읽기 전용 덤프 도구 + 003/004 비교 + 부팅 선택 설계

- 구현: `tools/g7-nvram-dump.py`(aux 0xa00000~0xb00000, `rb` 전용, CHRP/`5a820200 'nvram'` 형식 파싱, 변수명 가정 없음), `tools/g7-nvram-dump-test.sh`(합성 픽스처, ALL PASS). 실제 기기 이미지 미실행.
- 문서: `recovery-boot-selection.md`(003/004 표, 설계). 형식은 공개 apple-nvram crate 문서 기준 [I]; 서명 0x5a/0x70과 체크섬은 원장의 헤더 바이트와 일치함을 계산으로 확인했으나 섹션 크기·파티션 배치는 실제 이미지 필요. 쓰기 기능은 구현하지 않음.

## 141. 병렬 에이전트 5건 통합(A·B·C·E·F; D는 140)

- lagfx 3cba2b8(전체 meson 219 OK / 0 Fail / 2 SKIP, 호스트·lavapipe): A `--capture`로 Render Replay 입력 복원(#8 부분), B 원인분리 사다리 v·w군(#10·#11), C 마스크 해제 버그 3건 수정(ring reset·타임아웃·exec_free 단독)+`LAGFX_PIPE_DEFER_MS`(기본 120 s) 상한+시험 9종(#4·#27), E create_image 실패 단계/VkResult 로그(#12)와 #24 원인 후보 분석(미확정).
- Henge: F의 poll CI 편입·skew 결함 수정·clock 실패 fail-open·`tools/check-g7exec-java.sh`(#6·#7·#29). `LAGFX_SHA`/`G7_LAGFX_SHA`를 3cba2b8로 갱신.
- 미검증: 전부 기기 미실행. C의 120 s 한도는 임의값, 강제 동기 빌드가 드라이버 hang이면 VM 스레드가 막힘(async 이전과 동일). 에이전트 B 사다리 행은 lavapipe BUILT뿐이라 Adreno에 대해 아무것도 말하지 않음. #24: sync-guard-unit 종료 시 WaitIdle 부재가 유력 후보(미재현).
- 정정: 이전 보고에서 #4를 '부분 구현(상한만)'으로 적었으나 점검 결과 미해제 버그 3건이 실제로 있었고 이번에 수정됨.

## 142. 병렬 에이전트 2차(A2·C2·H·I·K 통합, J 진행 중)

- **CI(e36e473)**: APK·IPA 성공, 새 Poll/Java 검사 스텝 통과. Android engine 빌드는 `tests/test_ipsw_dl.py:309`의 동시성 시험이 ACT=[0,9](>8)로 실패 — 이번 변경과 무관한 기존 시험의 플레이키 가능성, 재실행 요청·원인 조사는 에이전트 J(신규 과제 #30).
- lagfx ed5c271(meson 220 OK / 0 Fail / 2 SKIP): A2(attachment 초기 내용·depth/stencil·mip 복원; 판정 기준을 clear 색 → 복원된 초기 내용으로 변경), C2(강제 동기 전환: 워커 결과 재사용/orphan, static 테이블 레이스 2건 수정; shutdown wait-idle 상한; #24는 비재현이라 미증명), K(#19·#21·#23 문서 3건 + 4K shared-state 크기 단일화).
- Henge: H(Render Replay `--capture` 선택 UI, `inputs: N REAL / M SYNTHETIC` 요약) — 소스 규칙(화면에 직접 입력 없음) 위반하던 숫자 입력칸을 선택 목록으로 교체; I(`G7BootEnvCompare` 읽기 전용 부팅 환경 비교 메뉴: ROM SHA-256, GPT, AUX NVRAM 파싱, 두 복제본 비교, 보고서 저장).
- 미검증: 새 UI 전부 Android 컴파일(CI FULL 모드)·기기 미확인. 실제 캡처·실제 003/004 AUX로 실행한 적 없음. 강제 동기 빌드가 드라이버 내부에서 막히는 경우는 해결 불가(호출 취소 불가).
- 정정: Y700 GPU를 Adreno 725로 적어 왔으나 확인 근거 없음(웹은 730으로 표기, 기기 로그 없음) → 미확인.

## 143. 에이전트 J 통합(#16·#25·#26·#30) + CI 결과

- CI: 9e513e9(H·I 병합) APK·IPA·engine 모두 success. e36e473의 engine 실패는 `tests/test_ipsw_dl.py` 시험 서버 카운터 결함(다운로더가 8을 넘겨 연결하지 않음)이었고 J가 수정(t18b 간헐 실패도 수정).
- lagfx 2393232(meson 221 OK / 0 Fail / 2 SKIP): `lagfx_progress.h`(단계 시간·하트비트·fsync 저널·blob), `pipeline-repro --resume`, spv-ssa 계측, 진행 단위시험(SIGKILL 후 이어하기).
- Henge: `G7RunId`(한 run_id), `G7ZipVerify`+`export-members.txt`(내보내기 형식 변경), 시험 연결.
- 주의: `G7RunExportTest` A/B/C/F/J가 병합 직후 한 번 FAIL로 찍혔으나 /tmp 정리를 병행하던 중이었고, 정리를 멈추고 재실행하면 FAIL 0. 공용 /tmp 상태에 의존하는 불안정성 가능(원인 미조사). J도 기준선에서 B 한 번 FAIL 관측.
- 미검증: 전부 기기·CI FULL 모드 미확인.

## 144. GPU 단계별 성공률 센서스 + SHM 4K + 시험 임시 디렉터리 격리 + GPU 로그 run_id

**센서스(기존 로그 34런, 기기 시험 없음; docs/research/gpu-census.md)**
- 스톡 Qualcomm A840: Uber 쌍(VfxXgh/A2Xghfc) `vkCreateGraphicsPipelines` -13이 5/5 런, 번역기 SPIR-V 4변형 모두 동일(20~331 ms 안에 실패). 전체 파이프라인은 191 built / 15 failed(92.7%)이지만 Uber가 실패하면 그 draw는 건너뛰므로 생성률은 GPU 지원 수준을 뜻하지 않음.
- Turnip 27(a8xx) A840: Uber 빌드 10/10 성공(17.5~53.9 s, 중앙값 32.4 s) 후 **9/10 DEVICE_LOST**. 결함 없이 끝난 1건(clone-004, 20.1 s 빌드)은 원인 불명 1회성. 조건 변경(SSA, async, raster-order, compute)은 효과 없음(일부는 동시 변경이라 분리 불가).
- 최종 GPU 실패(빌드 성공 후 DEVICE_LOST/hard timeout) 11건. Uber 정상 렌더링까지 확인된 런 0건. nonblack 최대 1.14%(결함 런 공통, 해시 동일).
- 로그에서 알 수 없음: 쌍별 총 시도 수(카운터는 누적뿐), 180 s 이후, Adreno 730/725 호스트 모델.
- 정정: 이전 보고의 "생성 성공 사례"를 GPU 지원 개선 근거로 쓰지 않는다 — 생성 성공 후 DEVICE_LOST면 최종 실패로 분류한다.

**통합**: lagfx 5f94fa7(meson 222 OK / 0 Fail / 2 SKIP): GPU 로그 첫 줄 `g7-run-id:`(번들 상태 해시에는 넣지 않도록 되돌림). Henge: SHM 16 MiB 한도 제거(sparse 파일, 최대 8192x4320, 버전 2, 검증 함수, 호스트 95건·기존 스위트 통과), `g7-exec-launcher-test.sh` 호출별 private 작업 디렉터리·FAIL 있으면 종료 코드 실패(동시 2회 + 삭제 루프에서 FAIL 0).
- 미검증: SHM의 JNI/runner 코드 NDK 미컴파일, 4K 기기 실행·락 시간 미측정, `G7RunExportTest` 실패 원인은 재현 못 해 확정 못 함(격리로 가능 원인 제거).
- 지시 중 '기존 핵심 개발 항목 20개' 목록은 저장소에 없어 항목별 작동 성공률 표는 아직 작성하지 못함.

## 145. 센서스 정정(clone-004) + 핵심 20개 항목 명문화
- **정정**: ledger 144/센서스의 "TU27/A840 10회 중 9회 DEVICE_LOST, 1회(clone-004) 무오류"는 틀렸다. clone-004 런(1795954472564)의 lagfx 로그 `:210157`에 `exec not finished after the bounded wait (fence NOT signalled) draws=2 fetch_draws=1 last_pipe_ref=86 target=1920x1080`, 최종 `cq_pending=1 vk_wait_timeouts=1 held_exec_mask=0x2`가 있다. Uber draw는 그 런의 마지막 pass(4255)였다. 시험은 fence 대기 만료(약 2 s) 직후(lagfx now=+180421, hang은 약 +180.3 s)에 끝났으므로 hang 후 관측은 약 0.1 s이다(Agent A, 147; 이전 표기 '21 s'는 같은 exec의 빌드 20.1 s + 대기 2 s를 잘못 읽은 것). 그 뒤 결과는 알 수 없다. 다른 런은 같은 순서(fence 미서명 → 이후 DEVICE_LOST; 예: 1795959628507은 :21460 hang, :21517 DEVICE_LOST, 1795969353071은 :20620 hang, :41055 DEVICE_LOST)이다.
- 결론(146에서 판정 정정): TU27/A840 Uber 생성 10/10, DEVICE_LOST 9/10, **완료 미확인 1/10**(fence 미서명 상태로 시험 종료), 정상 실행 입증 0/10. TU26/A730 1795927374589도 완료 미확인, TU26/A725 1795951220809는 fence 미서명 후 hard timeout(실패). `tools/gpu-census.py`에 `UNCONFIRMED:uber_built_fence_unfinished_at_end` 분류 추가.
- 검토 지시 "clone-004만 오류 없음 → 조건 비교"의 전제가 사라졌다. 003과 004의 차이는 성공/실패가 아니라 첫 Uber draw 시점(+23~56 s 대 +137 s)과 관측 시간뿐이다.
- 핵심 20개 항목은 `report-format-and-master-list.md` 섹션 C에 명문화(검토자 목록 복원).

## 146. 센서스 판정 세분화 + 핵심 항목 연결 + 병렬 에이전트 A–J 시작
- 검토 수용: `exec not finished after the bounded wait`만으로 최종 실패로 분류하지 않는다. `tools/gpu-census.py`: 이후 DEVICE_LOST/hard timeout 줄이 있으면 FINAL_FAIL, 없이 시험이 끝났으면 `UNCONFIRMED:uber_built_fence_unfinished_at_end`(완료 미확인). 해당: TU27/A840 clone-004(1795954472564), TU26/A730 1795927374589. TU26/A725 1795951220809는 fence 미서명 후 `cq: GPU FAULT (hard timeout)`(실패). 145의 "시간이 없었다" 표현은 추정이라 삭제.
- 수정 수치(Uber, TU27/A840): 생성 10/10, DEVICE_LOST 9/10, 완료 미확인 1/10, 정상 실행 입증 0/10. Qualcomm A840: 생성 0/5(-13), 정상 실행 0/5. 핵심 지표를 '생성 성공률'이 아니라 '실행 완료율'로 둔다.
- 아직 안 된 것: 개별 Submit(seq)과 Fence 완료 기록을 연결한 '지연 성공' 판정(Agent A/J 진행 중). 현재 도구는 줄 순서 기준.
- 핵심 20개 중 과제 미연결 8개를 기술 과제 #32~#39로 등록(MSAA, AIR Atomic, Gamma, Blit·Fill·Copy, Apple 로고, VBL, JIT, RAM·Swap)하고 #40(GPU 실행 완료율·올바른 출력·이전 APK 비교)을 추가. 기술 과제 31→40, 남은 27→36. 상태는 저장소 문서·기존 항목의 근거만 반영(#32 MSAA lavapipe 구현, #38 JIT g7-jit3 구현은 기기 미검증).
- 병렬 개발: 에이전트 A–J를 각자 worktree(wt6-X-henge/lagfx)에서 시작(기준 Henge f590485 / lagfx 5f94fa7). A 역할은 공통 실패 조건·정체 시점으로 조정, D에 캡처 목록 표시 항목(셰이더명·pipe_ref·draw·타깃·fetch) 지시, J에 판정 세분화 지시.


## 147. 병렬 에이전트 1차 통합(I, H, A, B, E) — 호스트 전용, 기기 검증 없음
- **정정(A)**: ①'항상 fence 미서명 → 이후 DEVICE_LOST'는 불완전하다. clone-003 TU27/A840 9런 중 6런은 같은 2 s 대기 안에서 -4(DEVICE_LOST)가 반환(exec_end 2003~2011 ms, 별도 `exec not finished` 줄 없음), 3런은 대기 만료 후 다음 submit에서 발견(≤0.3 s, ≤10.8 s, 2.2~13.5 s). ②'정상 Uber draw 완료 0건'은 부정확: TU26/A730 1795881659671과 TU27/A725 1795950764794에서 첫 Uber draw(242x8 fmt44, pass 5)가 든 exec의 fence는 서명됐다(145 ms/133 ms; readback 없어 출력 미검증). 이후 더 큰 타깃의 Uber draw가 정체. ③정체 exec은 항상 framebuffer-fetch Uber 파이프(n_bind=32, color_slots=2)를 포함(pending 목록 있는 10런), 정체 타깃은 960x24/1920x1080(fmt44·97)/1920x48로 퍼져 하나로는 갈리지 않는다. 산출: gpu-census.py 타임라인 컬럼·`--out-timeline`, docs/research/uber-conditions.md, tools/gpu-census-test.sh.
- **정정(H)**: '1.14% nonblack, 해시 14244aecb5b02f7a' 이미지는 렌더 실패가 아니라 Apple 부팅 로고+진행 막대다(내보낸 PNG·스크린샷 확인). Uber hang/DEVICE_LOST 후에는 swap이 계속돼도 게스트 페이지가 쓰이지 않아 unresolved → PVG surface 검정 → boot framebuffer(막대만) 전환. Qualcomm stock 런 1795969796135는 Choose Startup Disk 창(27~38%)까지 표시 → draw가 실행되면 GPU→write-back→shm 경로는 정상. 코드: 마지막 non-black PVG surface를 유지하는 `--hold-last-surface`(기본 OFF, 런처 미연결), 공개 API `lagfx_display_gamma_apply_bgra8`(arm64 경로에는 기존 gamma 적용이 닿지 않음; Henge 호출 미연결), 4K chain/live4k 시험, VBL은 코드 결함 못 찾음(변경 없음). 문서 `boot-diagnostic-contract` 옛 SHM 상수 수정.
- **I**: `tools/gpu_exec_verdict.py`(판정 8종, `exec_completion_pct`), 부팅 구간 표(34런: 첫 swap 840 13~42 s, 730 58.6~116 s, 칩 0x7030002 57.8~69.7 s; APK 순서에 따른 추세 없음), JIT flush 31런 전부 '코드 영역 가득 참'(재번역이 병목이라는 근거 없음), swap PSI 미수집, xHCI 소비 증거 카운터(`guest_consumed`), `tools/caps-verdict.py`+프로필 4개, `G7GpuIdentity`(export-info에 GPU 식별), 칩 id 0x7030002('Turnip 725' 3건)와 0x7030001(730) 구분 — Y700 귀속은 미증명. seq↔fence 연결은 로그에 없어 불가(로그 변경 필요).
- **B**: Uber fs 구조 분석(56함수, 호출 깊이 1, 엔트리 473블록, 64비트 동적 인덱스 761건, 입력 어태치먼트 2, OpPhi 0), CH10/CH11 플립은 현재 모듈에서도 오프라인 재현. 원인 미확정. 기본 OFF `lagfx_spv_variant_sink_input_loads`(매트릭스 행 o, 사다리 y/YSINK, `LAGFX_PIPE_FALLBACK_SINK_INPUT=1`). 기기에서 돌릴 8행 우선순위: R0V, CH11, CH10, IW1.all, XG354.null, YSINK, LKALL, FBKDL. Uber 외 번역 거부: 최신 로그 4개는 0건, A730 Int64 narrowing 거부는 현재 코드에서 해소(호스트 확인).
- **E**: 부팅 모드 선택 구조(`G7BootMode`, `--boot-mode`): 일반만 연결, Recovery·자동은 '미확정 — 사용 불가'로 거부(공개 자료에서 Apple silicon 게스트의 Recovery 변수 근거 못 찾음, `recovery-boot-mode`는 Intel 시기 자료뿐). NVRAM 복사본 편집기(`g7-nvram-edit.py`/`G7NvramWrite`, Python·Java byte-identical, 앱은 호출 안 함). 비교 보고서에 '[Recovery 선택 후보]' 단락. 통합 중 E 코드의 형 오류(`const char *known = int`) 수정.
- 센서스는 병합본 도구로 재생성: UNCONFIRMED 2(1795927374589, 1795954472564), TU26/A725 1795951220809는 hard timeout.

## 148 — 새 기기 실행(1796011443753, APK 132da77, Qualcomm stock A840, 300 s) 분석 + 에이전트 C·J 병합 + 입력 증거
- **기기 실행 결과(사용자 기기 로그; 이번 세션 수정의 검증이 아님)**: 마지막 PVG 프레임(t60s·t284s)에 'Choose Startup Disk'(Macintosh HD macOS 15.6.1, Restart 비활성) 정상 표시, 기존 깨진 사각형 미관측. 첫 swap +14.6 s, swap 409(전부 gpu, unresolved 0). submit_failed·fence/cq hard timeout·barrier timeout·DEVICE_LOST 0; barrier hold 927/drain 929. draw 3688/3870 실행(95.3%, 이는 '실행 시도' 비율이며 출력 정확도 아님), no_pipeline 108(Uber 쌍), 건너뜀 182. 파이프라인 52/55 빌드.
- **-13 3건은 별개 둘로 구분**: Uber(A2Xghfc, fs 255,588 B, raster_order ON) 2건 + attachment_clear_frag_lph(fs 444 B, raster_order OFF, color_write_masks 0 15 15 15) 1건. 444 B 번들은 호스트 lavapipe pipeline-repro에서 3/3 빌드 성공 → 해당 입력 자체의 결함이 아니라 드라이버 특이로 추정(원인 미확정, 추정임). #2에 반영.
- **입력**: 로그상 클릭 15회(down/up 15쌍), 마우스 이벤트 버퍼 전달 11,3xx건, 키보드 보고 95건, 둘 다 pending 0·drop 0. 그러나 guest pointer 0,0, GPU 커서 op 0(doorbell 2, x=0 y=0), 화면 반응 미확인. 상단 ABC/입력 소스 표시는 자동 표시이므로 입력 성공의 근거로 쓰지 않는다(이전 판단 철회). 이 APK 로그에는 xHCI 소비 카운터가 없어 '게스트가 읽었는지'는 미확인.
- **새 코드(호스트 시험)**: virtio 마우스에 recycled(게스트가 처음 게시한 버퍼를 다 쓴 뒤 다시 게시한 수 = 게스트 virtio-input 드라이버가 소비한 증거, 커널 드라이버 수준이며 WindowServer 동작은 증명 못 함)·event_buf_empty·config_queries 카운터와 단위시험 3건, 주기·종료 로그 `input:` 줄(+ xHCI guest_consumed 줄)을 INJECT와 무관하게 출력. #22를 P0로 상향.
- **Agent J 병합**: 단계별 성공률 요약 모드(--staged), 판정 모듈 연동, ZIP 검증 시간대 독립 수정(G7RunId.nameMatchesId), 플레이키 3건 수정(test_c0b0, test_c1shm 2곳), spv-ssa-lavapipe 낡은 임계값 수정, host-test-all.sh. 충돌 1건(gpu-census.py/test.sh) 해결 + J의 시험 기대값을 현재 분류(UNCONFIRMED)에 맞춰 수정. 전수 2회·FULL Java 검사는 미실행.
- **Agent C 병합**: exec-failure 번들이 build 시점 desc 대신 기본 desc를 써서 repro가 어긋나던 결함 수정(실제 오류 수정, 호스트 시험 전/후 확인), 옵션 3개는 모두 기본 OFF의 진단·임시 경로: LAGFX_PIPELINE_CACHE, LAGFX_DISPATCH_MAX_ITERS, LAGFX_SKIP_UBER(임시 호환 경로, 정식 해결 아님; g7-uber-skip 줄에 건너뛴 draw 수). hang 원인은 미확정. 런처에 세 옵션 모두 체크박스로 연결(기본 꺼짐·기억 안 함).
- **#25·#26 완료 처리**: 실제 기기 ZIP에 프로젝트 검증기 실행 `ZIP OK: 153 members`, run_id 일치; 목록 152개 크기·CRC 독립 대조 불일치 0.
- **Y700 관련 검토 의견 대조**: 검토 의견은 'Y700 2세대 = A730'을 전제하나 우리 로그는 칩 0x7030002('Turnip 725', swap 0·available 4 GiB대 대용량 RAM 기기)와 S8급 0x7030001을 구분해 둔다. 어느 기기의 로그인지 기록이 없어 Y700 세대·GPU는 여전히 미확인. 새 기기 시험 없이 Y700의 기존 export-info 한 개가 있으면 확정 가능.
- 통합: lagfx 병합 후 meson 전체(223+ OK, 실패 0, skip 2), push edd40b2. Henge 런처 시험 648 PASS·FAIL 0, pin을 edd40b2로 상승, push 992660a. 이전 CI 실패 원인(`check-no-test-flags`: G7GpuIdentity의 로그 토큰 문자열)은 수정.

## 149 — Agent F 병합(GPU 동기화·종료·자원 수명) + 통합 APK 준비
- 실제 수정(호스트 시험): (1) `render_forget_view`·arm64 res destroy의 무제한 `vkDeviceWaitIdle`을 제한 대기로 교체(막힌 큐 시험: 구 코드 무한 대기 rc=124, 신 코드 약 150 ms 후 DEFERRED; 최종 코드는 통과 시험만); (2) 시간 초과한 원샷 submit fence를 `m->hung`으로 추적해 작업 중 객체가 해제되지 않게 함(시험 훅 11); (3) pipeline_async orphan 경로의 `abandoned` 데이터 레이스(mutex 밖 읽기) 수정.
- #24 SIGSEGV 원인은 여전히 미증명(종료 wait-idle 제거 재현 0/40). 방어 수정 후 ASAN·TSAN 시나리오별 200회 총 2,400회 lagfx 프레임 보고 0(TSAN의 lavapipe 내부 보고는 제3자로 분류).
- #27: android-engine.yml에 `lagfx-host-tests` job 추가(CI 실행은 이 푸시 이후 확인).
- 통합: lagfx meson 229건 중 OK 227·실패 0·skip 2, push 33015e6, Henge pin 갱신. 기기 검증 없음.

## 150 — Agent F 코드에 대한 검토 지적 반영 + 엔진 CI
- 엔진 CI(59a6677) 성공(신규 `lagfx-host-tests` 잡 포함), APK·IPA 성공.
- 검토 지적을 소스에서 확인: (1) `m->hung` 배열 realloc 실패 시 fence가 추적되지 않아 `hung_busy()`가 그 작업을 모름; (2) `hung_busy()`가 NOT_READY 외 모든 결과(예: OUT_OF_HOST_MEMORY)를 '완료'로 취급. 수정(lagfx 4dce3eaf5a527a907ce7e2bc89967dc296d3913c): 추적 실패 시 `hung_untracked`를 켜고 bounded queue-idle 관측 전까지 busy 유지; 완료로 보는 결과는 SUCCESS·DEVICE_LOST뿐, 그 외 오류는 fence를 유지하고 객체 해제 보류. 호스트 시험: OOM 훅 12로 untracked 경로 시험 추가. 오류 결과(OUT_OF_HOST_MEMORY 등) 경로는 주입 수단이 없어 시험하지 못함(코드 검토만).
- 검토 지적 중 미반영: render_forget_view의 submit 오류와 wait 오류 구분, pipeline async 종료 시 abandoned 검사와 객체 파괴 사이 수명 — 별도 검토 필요(미착수). #24 원인은 계속 미해결.
- Y700: 검토 의견은 TB320FC·Adreno 730이라고 하나 원본 export-info는 우리 쪽에도 없어 귀속 미확정.

## 151 — 150번 검토 반영(시험 보강·forget_view 오류 구분·#24 재분류)
- 시험 보강(호스트): 실제로 막힌 큐(VkEvent 대기 cb) 위에서 hook 12로 timed-out 원샷을 추적 불가로 만든 뒤 — untracked 유지, 삭제 요청한 객체는 주차(해제 안 됨), flush에도 해제 안 됨, 큐를 풀면 다음 probe에서 플래그 해제·정리 — 확인. 이전 OOM 시험은 큐가 idle이라 '해제 방지'를 직접 보이지 못했다는 지적이 맞았다.
- render_forget_view: submit 성공 후 wait가 TIMEOUT뿐 아니라 다른 오류(OUT_OF_HOST_MEMORY 등)를 내도 probe fence를 파괴하지 않고 idle_pending으로 유지(큐가 아직 신호할 수 있음). submit 자체 실패·fence 생성 실패는 이전처럼 파괴. 오류 주입 시험은 만들지 못함(코드 검토만).
- 미반영 지적: pipeline async 종료 시 abandoned 검사와 Vulkan 객체 파괴 사이의 수명, DEVICE_LOST 반환과 기존 device_lost 래치의 연동 확인(FAULT 후에도 device_lost를 켜지 않는 기존 동작은 그대로) — 미착수.
- #24: 원인 미확정이므로 '구현 완료·검증 대기'에서 '부분 구현'으로 재분류(대기 15→14, 부분 8→9).
- export-info의 기기 줄에 SoC(제조사·모델, API 31+) 추가. GPU 식별(deviceName·deviceID·chip id)은 G7GpuIdentity 줄이 이미 담당. 호스트 Java 검사만(android.* 미검사).

## 152 — 병렬 에이전트 결과 병합(G2·H2·E2·K·R) + 호환성 관리 착수 (기기 검증 없음)
- **G2(S8/Y700 신원, #21)**: 실제 코드 — 로그에서 런별 GPU 신원 표를 만드는 도구, VM 로그 `g7-run-config`에 `device=` 추가, export-info `gpu_identity=` 줄, lagfx `caps-verdict --identity`(호스트 시험). 렌더링·게이팅은 바꾸지 않음. 사실: export-info에 기종이 남은 10개 런은 전부 SM-S948N(Adreno 840); 칩 0x7030001(14런)·0x7030002(3런)은 어느 기기인지 기록이 없음 → S8/Y700 귀속은 여전히 미확정(분석 중 유지). 중복 SoC 문구는 이미 제거된 상태였음.
- **H2(PVG·4K·감마)**: 제품 코드 변경 없음, Java 4K 읽기 시험 1건. 감마: 이 로그에서는 파싱·읽기 실패가 없고 유일한 테이블이 항등 램프 — '적용 안 됨'은 결함이 아니라 적용할 변환이 없는 것(비항등 캡처 없음). 4K 호스트 체인 시험 통과, 오버레이 프레임은 같은 seq여도 앱이 객체 동일성으로 갱신하므로 가려지지 않음(단 '화면 요청' 버튼 때만 갱신·1초 제한). 로고·VBL 결함 증거 없음.
- **E2(Recovery 선택, #13~#15)**: Recovery 변수는 증명되지 않아 Recovery/자동 부팅은 여전히 거부. 구현: `--nvram-capture`(기본 OFF, 변수 이름·길이 관측)·런처 체크박스·`g7-nvram-edit.py --plan`(읽기 전용)·BootEnvCompare 안내. 증거 문서 `boot-mode-nvram-evidence.md`(NVRAM 은행 2개, clone-003 계열만 system 첫 항목이 boop-storage…, 이전 문서의 +0x10000 간격 서술은 정정). 호스트 시험 통과, 러너 바이너리 안전 검사는 로컬 미실행(CI 확인 대상).
- **K(Compute·422f)**: compute 실행 로직은 추가하지 않음(로그에 커널 정보 없음). 기본 ON 로그 전용 `g7-cmp-probe`(커널 인자 종류 판정)·`g7-422f-layout` 후보별 slack 판정 추가. `seg_t2`는 Blit 수, `compute_commands`는 링 카운터라는 해석 정정. 타일 커널은 buffers_only가 아님을 fixture로 확인. lagfx meson 227 OK·0 실패·2 skip.
- **R(호환 감사, 신규 #41)**: origin/main 대비 Henge 784파일·lagfx 780파일 분류. 공통 엔진 70파일(+vendored 복원 34파일). 가드 없이 Apple/Linux 기본 동작을 바꾸는 변경 D1~D20 목록 — 특히 D2(SCTLR 강제 비트)·D3(CNTVOFF)·D9(pvg_lite 검증 강화)·D16(부팅 화면 복사)·D18(libusb_shim) 은 Apple 실행 미검증(소유자 판단 필요). lagfx descriptor 첫 멤버 콜백 추가로 바이너리 호환 깨짐 → mos-qemu 재빌드 또는 구조 변경 결정 필요. 증명된 결함은 못 찾아 되돌리지 않음. 이 호스트는 x86라 arm64 엔진 시험·macOS/iOS 빌드는 실행 못 함(CI가 게이트).
- **CI 강화**: 엔진 CI의 핵심 장치 시험(linux test_devices 빌드·실행, Android devices 빌드) continue-on-error 제거 — 직전 CI에서 모두 성공 상태였음을 확인한 뒤 적용. `platform-compat-gate.sh`는 정보용 step. check-no-test-flags 허용 목록에 감사 TSV 추가(경로 이름만 담은 문서).
- 미완: Agent C2(444 B clear -13·async 수명·DEVICE_LOST 래치) 진행 중, 결과 미병합. 핵심 20 중 해결된 항목 없음(0/20). 기기 시험 요청 없음(사용자 가시 기능 없음).

## 153 — Agent C2 병합(셰이더 번역 결함·async 종료 수명·DEVICE_LOST 래치) (기기 검증 없음)
- **#2 분석 결과**: 444 B clear -13 번들에서 colorWriteMask 0 정규화는 데이터가 뒷받침하지 않아 구현하지 않음(write mask 15 15 15 15인 -13 번들도 5건). 같은 desc의 쌍이 Turnip에서는 빌드 성공, stock에서만 -13(6건 전부 stock). 이 번들은 FS가 아니라 VS 단독 실패(pipeline-matrix M11a FAIL / M11b BUILT).
- **실제 번역기 결함 발견·수정(호스트 시험)**: 그 VS가 spirv-val(vulkan1.3)에서 거부됨 — (1) i16 vertex_id를 32비트 uint builtin으로 읽어 같은 폭 `OpUConvert` 생성, (2) `air.vertexFetchFunction` wrapper의 키 순서가 함수 인자 순서와 달라 instance_id를 못 찾아 VertexIndex builtin 2개(VUID-09658 위반). `translate_function.c`·`vertex_fetch.[ch]` 수정, 실제 번들 vs.bc fixture 시험(수정 전 FAIL → 후 PASS, 수정 후 spirv-val 통과). 이것이 기기 -13의 원인이라는 것은 가설이며 고쳐졌다는 주장 아님(lavapipe는 수정 전 SPIR-V도 수용). 832025/42efc3 쌍(FS 255 KB 단독 실패)은 spirv-val 통과, 원인 미확정. 다음 런을 위해 g7-pipe-built에 n_color/formats/mask 기록 추가 여지.
- **async 종료 수명 결함 수정(실제 버그)**: worker가 드라이버 호출 중일 때 exec 쪽은 `leak_pipes`만 세우고 `lagfx_vk_shutdown`이 VkDevice·pool·instance·state를 파괴 → detached worker의 use-after-free. `leak_device` 추가로 worker가 남은 경우 device 이하를 전부 leak. sync-guard-unit mode 4(수정 전 exit 85 FAIL → 후 통과)·arm64-pipe-async-unit·`test_abandoned_late_success`(회귀 방지) 추가. 캡처 중에는 async가 조용히 꺼지는 제약(`LAGFX_ARM64_DUMP_DATA=1`+`LAGFX_PIPE_ASYNC=1`) 확인, pending 중 게스트는 동기 컴파일과 같은 정지(코드 판독, 기기 아님).
- **DEVICE_LOST 래치 일관성**: `arm64_resources.c hung_busy`·`render_pass.c` forget 경로에서 DEVICE_LOST fence를 retire만 하고 래치를 세우지 않던 두 곳 수정(주입 시험, 수정 전 FAIL 확인). 나머지 경로는 래퍼 경유로 래치됨을 코드로 확인. → 검토 지적 2건(async 수명, 래치 일관성) 호스트 시험 수준에서 해결.
- 통합: lagfx meson 227 OK·0 실패·2 skip, push, Henge pin 갱신. 기기 검증 없음; 이 변경은 Vulkan 경로(lagfx)만 영향, Apple Metal 경로 비해당.

## 154 — lagfx ABI 호환 복원(Agent A) + 입력 경로 관측(Agent I3) + 호환 게이트 강화 (기기 검증 없음)
- **ABI 문제 확인(소스 대조)**: origin/main 대비 `lagfx_shell_callbacks_t`가 64→80 바이트로 커지고(display_command·get_surface_desc 추가) `lagfx_device_descriptor_t`가 112→136 바이트로 밀림(shell 뒤 모든 오프셋 이동, ring_page_shift·protocol_mode 추가). 원래 헤더로 만든 호출자는 shell 뒤 필드와 descriptor 끝을 잘못 읽는 상태였음.
- **복원(호스트 시험)**: shell 콜백은 원본 8멤버·64바이트, descriptor는 원본 112바이트·모든 오프셋 동일. 새 기능은 `reserved[0]` 자리의 `const lagfx_device_ext_t *ext`(struct_size 포함, 덮는 필드만 읽음)로 전달; ext가 NULL이면 x86·링 시프트 12·콜백 없음(기존 호출자와 동일). 잘못된 ext(struct_size<12, 알 수 없는 protocol_mode, shift 범위 밖, flags≠0)는 거부. `lagfx_abi_version()` 추가(기존 심볼 20개 유지). 시험: 원본 헤더 사본(`tests/abi/upstream_v1.h`)과 새 헤더의 sizeof/offsetof diff, 원본 헤더로만 컴파일한 호출자가 새 라이브러리를 호출하는 시험, ext 경로·짧은/긴 ext·거부 5종. lagfx meson 229 OK·0 실패·2 skip. Henge `pvg_lagfx.c`는 ext 방식으로 변경, `-fsyntax-only`만 확인(전체 링크는 CI). 실제 mos-qemu 바이너리로는 시험하지 않음(원본 헤더 호스트 호출자로 대체), 32비트 ABI 미측정.
- **입력(#22) 증거 정리**: 게스트 virtio 드라이버 수준 소비는 증거 있음(이벤트 약 10.5k건 8바이트 전체 기록, pending·drop 0, 큐 최대 1024), 키보드 xHCI 인터럽트 IN 95건 전달. 그러나 게스트 커서 페이지 0,0·cursor doorbell 2건(0,0)이라 WindowServer까지 가지 않음. 이번 S26 로그에는 config_queries·recycled·xHCI guest_consumed 줄이 없어 게스트가 장치를 마우스로 분류했는지는 불명. 저장소에는 'USB 절대 포인터를 기대한다'는 증거가 없어 USB 포인터 장치는 구현하지 않음(xhci 1슬롯 구조라 증거 없는 리팩터링은 위험). 대신 관측 추가(기본 동작 불변): virtio-input select·EV_BITS 질의 타입·ABS_INFO 축 기록, xHCI ep0 요청·디스크립터 타입 카운터, `input:` 로그 확장. Tab/방향키/Space/Return 시퀀스의 호스트 HID 보고서 변환 시험 추가(호스트 쪽 틈 없음). Startup Disk 반응은 미검증. #22는 부분 구현 유지(핵심 입력 아님).
- **호환 게이트 강화**: 엔진 CI의 `platform-compat-gate`를 정보용에서 차단으로 변경, 기준 브랜치(origin/main)를 반드시 fetch하고 없으면 실패(`PLATFORM_COMPAT_REQUIRE_BASE=1`). 한계: 이 게이트는 위험 파일의 문서 기재만 확인하며 Apple 실행·ABI·VM 이미지·Metal 출력은 검사하지 않음(ABI는 위 meson 시험이 맡음).
- 임시 정리: `/tmp/tmp.yQT2JKL8FX`(javac 로그만, 사용 프로세스·worktree·VM 이미지 없음) 및 내가 만든 `/tmp/mb-int`, `/tmp/mb-int2` 삭제, 여유 3.9 GB. 다른 에이전트의 `/tmp/tmp.*` 빌드 디렉터리는 손대지 않음.
- 핵심 20 완료 0/20. 기술 과제 집계 변동 없음(#41 부분 구현 유지: ABI 복원은 진전, Apple 실행 확인과 D2/D3/D9/D16/D18 판단은 남음).

## 155 — 다음 통합 APK의 기기별 목표 명시 (S8·Y700) (코드 변경 없음)
- 검토 의견(S8/Y700 시동 디스크 화면 도달을 다음 APK의 명시 목표로)을 수용. 현재 APK는 S8·Y700 호환 구현이 끝난 버전이 아님.
- **기록 정정**: 검토 표의 "Y700 VM 부팅·GPU 초기화 확인, S8 부분 확인"과 "Y700에서 일반 Turnip·A8xx Turnip 시험"은 우리 로그로는 귀속을 확인할 수 없음. 기종이 기록된 런은 SM-S948N(Adreno 840) 10개뿐이고, 칩 0x7030001(14런)·0x7030002(3런: Turnip 26 1런, Turnip 27 a8xx 2런)가 S8/Y700 중 무엇인지는 미기록(ledger 152, `gpu-identity-table.tsv`). 새 APK의 `device=`·`gpu_identity=` 줄로 이후 귀속 가능.
- **다음 통합 APK의 완료 기준(장치별, 호스트·CI 근거 + 기기 확인 항목 분리)**: (1) GPU DEVICE_LOST·fence 정체 없음, (2) 장시간 컴파일로 인한 부팅 정체 감소(C3), (3) 깨진 사각형·검은 화면 해소(F3), (4) Choose Startup Disk, Macintosh HD, macOS 버전 정상 표시, (5) S26 기존 정상 출력 유지(A2 회귀). 단순 GPU 초기화 성공·Swap 횟수 증가는 완료 기준이 아님. 반영 대상: G3(A730류 대체 경로), C3, F3, K2, A2, I4, E3, R2 결과 중 병합·CI 통과분.
- 기기 시험은 위 구현이 병합된 통합 APK에서 한 번에 요청(S26·S8·Y700 각 1회, 정상 부팅 후 로그 내보내기).

## 156 — 에이전트 8건 병합(A2·K2·C3·G3·E3·I4·F3·R2) + lagfx pin 갱신 (기기 검증 없음)
- **A2(ABI)**: 154의 reserved[0]-ext 방식을 대체. `lagfx_shell_callbacks_t` 64 B·`lagfx_device_descriptor_t` 112 B 원본과 동일, 새 설정은 명시 함수 `lagfx_device_new_v2(desc, ext, err)`의 `lagfx_device_ext_t`(struct_size·MAGIC)로만 전달. `lagfx_device_new`는 `reserved`를 읽지 않음(초기화 안 된 포인터 위험 제거). Henge `pvg_lagfx.c`는 `#pragma weak`로 v2·abi 심볼 없는 구 라이브러리를 거부. 시험: 레이아웃 diff·구 호출자·ext 경로(가드 페이지 포함)·2856dc2 기준선과 양방향 동등성.
- **K2**: `LAGFX_ARM64_COMPUTE_TEX=1`(기본 OFF) texture/sampler/storage-image compute를 손으로 쓴 fixture 커널 1종에서 CPU 기준값과 일치 확인; `LAGFX_422F_LAYOUT=consistent`+BT.601/709 변환(가정 기반, 관측 표면은 512x512뿐).
- **C3·G3**: C3 = 파이프라인 채널 hold(`LAGFX_PIPE_CHAN_HOLD=1`, 기본 OFF). G3 = 새 호환 코드 없음(`LAGFX_VK_NO_DYNAMIC_RENDERING=1` 시험 seam과 검증만); S8/Y700 칩 귀속은 여전히 불명.
- **E3·I4**: 부팅 모드 plan/diff·NVRAM 캡처 관측과 입력 경로 관측/시험 — 구조·관측이며 사용자 가시 기능은 아님. **F3**: 프레임 자동 갱신, 감마 scanout 필터(`LAGFX_GAMMA_APPLY=1`만), virtio SYN 원자성(D21 공통 수정, D22 coalesce 기본 OFF, D23 scanout 필터 기본 NULL). **R2**: D9/D16/D18 기본 OFF 격리, D2/D3 유지.
- 병합 충돌 `host/vm.h`·`platform-compat-audit.md`는 양쪽 유지·D21→D23 재번호로 해결.
- **검증(호스트)**: lagfx 병합본(23b0d4f) meson 236 OK·0 실패·2 skip. Henge: check-no-test-flags·launcher-source·install-plan-isolation·platform-compat-gate(REQUIRE_BASE) 통과, g7-input·frameview(asan 47)·scanout-hook·launcher·xhci-keys 시험 통과. 미해결: 17개 masked-dynamic-rendering 하네스 실패, c0b0 TSAN 단발 실패 미확인, 실제 mos-qemu 바이너리 결합·Apple 실행 미검증. CI(APK/IPA/엔진) 결과는 push 후 확인.
- 핵심 20 완료 0/20, 기술 과제 집계 변동 없음(41 / 6 / 14 / 10 / 11). 기기 시험 요청 없음.
- **156 추가(CI 발견 결함)**: R2 병합 후 엔진 CI의 C1-2 시험이 `tests/vm_fake.c`에 `hv_vm_set_pvg_surface_fallback` 스텁이 없어 링크 실패(호스트에서 이 시험을 병합 전에 돌리지 않아 놓침). 스텁 추가, 호스트 x86에서 Part A(plain/asan/tsan·strace) 통과 확인; Part B(arm64)는 CI 확인 대기.

## 157 — Recovery·입력 오픈소스 조사 검토 + xHCI interrupter 0 옵션 (기기 검증 없음)
- **검토(원문 대조)**: QEMU vmapple.c 확인 — `usb-kbd`+`usb-tablet` 기본 장치, `conditional-intr-mapping` on, GPIO pin 3 전원 버튼(powerdown 요청)은 맞음; Recovery·boot-command·NVRAM 관련 코드는 **없음**. QEMU 패치 설명: macOS xHCI 드라이버가 INTx 핀 하나뿐인데도 event ring 1·2로 이벤트를 보내려 해서, pin 모드에서는 모든 이벤트를 interrupter 0으로 강제. Tart의 `startUpFromMacOSRecovery`는 `VZMacOSVirtualMachineStartOptions`에 값을 넣는 것뿐이고 NVRAM/aux 변경 코드는 없음 → Recovery 신호는 Apple 프레임워크 내부(호스트 쪽)라 소스로 알 수 없음. 붙여넣은 글의 `github.com/openai/tart` 주소는 틀림(실제 cirruslabs/tart). orchard-ios 문서는 가져오지 못해 `boot-command=recover`·`iboot-failure-reason=0x65` 서술은 **미검증**. VZ 옵션·Asahi boot-volume·QEMU 문서는 E2 문서에 이미 있던 내용(새 근거 아님). GPIO pin 3은 전원 종료 요청이지 Recovery 진입이 아니며, Henge는 PL061을 이미 생성하고 pin을 세우는 호스트 경로는 시험 코드에만 있음.
- **새 가설과 코드**: Henge xHCI도 interrupter 4개를 광고하고 TRB가 지정한 interrupter로 이벤트를 보내며, ring이 설정되지 않았으면 이벤트를 조용히 버림(`event_to`). macOS가 ring 1·2를 지정하면 키보드 이벤트가 사라질 수 있다는 가설(증거는 아직 없음: S26 로그에 `guest_consumed` 줄 없음). `hv_xhci_set_force_intr0`(기본 OFF, 공통 엔진 기본 동작 불변, 감사 D24)와 카운터 `intr_remapped`/`intr_dropped`(상태 줄에 출력), 런타임 `--xhci-intr-zero`(clone 러너, 기본 OFF) 추가. 호스트 시험 2건(OFF: 버림+계수, ON: ring 0 도착). 효과는 미검증.
- **USB Tablet**: QEMU의 기본 구성이라는 근거는 확인됐으나 Henge 마우스(virtio-input)가 틀렸다는 증거는 아님. 구현하지 않음; 위 interrupter 로그를 먼저 확보하는 것이 순서.
- 핵심 20 완료 0/20, 집계 변동 없음(#22 부분 구현 유지, #15 분석 중 유지).

## 158 — masked-dynamic-rendering 시험 실패 분류 (lagfx 23b0d4f, 호스트 lavapipe, 코드 변경 없음)
- 구성 정정: `LAGFX_VK_NO_DYNAMIC_RENDERING=1`만 주고 전체 스위트를 돌리면 설계대로 init이 거부돼(`LAGFX_VK_LEGACY_RENDERPASS_GPU=1` 필요, G7CloneBoot가 GPU 실행 시 세팅) 31건이 실패 — 구성 오류이지 결함이 아님. 두 변수를 함께 주면 **227 OK / 8 실패 / 3 skip**(마스크 없음: 236 OK / 0 / 2). 리뷰가 말한 17건은 이 호스트에서 재현되지 않았고 그 수치의 출처 구성은 확인하지 못함(원장 156의 17건은 구성 미기록).
- 8건 분류(코드 읽기+출력 확인; 제품 결함 증거 없음): ① 기본 백엔드가 dynamic rendering임을 단언하는 시험 — `vulkan init`, `vulkan render`, `translate render`, `vulkan < 1.2 feature path`(마스크 하에서 거부를 단언하는 부분도 포함) 4건; ② dynamic-rendering 전용 `lagfx_pipeline_build`(render pass 인자 없음)를 직접 부르는 저수준 하네스 — `vulkan msaa colour path`, `vulkan msaa coverage vs CPU reference`, `vulkan descriptor binding layout`(검증 메시지 3건은 원인 미확인) 3건; ③ `VK_QCOM_tile_shading` 결정 시험 1건(마스크와의 관계 미확인). 실제 레거시 렌더패스 제품 경로(`exec render, dynamicRendering masked`, `msaa guest path, legacy VkRenderPass`, `render compat legacy`)는 마스크 하에서 통과.
- 즉 G3의 "호환 코드 없음"은 맞고, 이 시험들은 S8 대체 경로 결함의 증거도, 호환성 확보의 증거도 아님. 남은 일: ②를 레거시 경로용으로 바꾸거나 명시적 skip 사유 표기, ③ 원인 확인. 실제 S8 정상 화면은 여전히 미검증.

## 159 — 병렬 개발 10개 역할 배정 (착수만, 결과 없음)
- 검토 반영: xHCI 옵션의 전역 상태 초기화, "모든 non-zero 대상 강제"와 QEMU 조건부 매핑(MSI 비활성일 때만)의 차이, 사용자 선택 연결 — F4에게 지시. masked-DR 8건은 SKIP 없이 백엔드별 시험으로 분리·원인 확인 — A3. Recovery는 APK 읽기 전용 부팅 환경 내보내기(GPT·APFS 볼륨·NVRAM 은행·LocalPolicy 해시, VM 이미지 불필요) — E4.
- 배정(각자 독립 worktree wt10-<ID>-{henge,lagfx}): A3 S8·Y700 Vulkan(#21 #32), B3 Qualcomm -13(#2 #10 #11 #12), C4 Turnip·비동기(#1 #3 #4 #5 #27), D3 PVG 게시·4K(#19 #23 #34 #36 #37), E4 Recovery(#13 #14 #15), F4 입력(#22), G4 Compute·422f·Atomic·Blit(#18 #20 #33 #35), H3 성능(#38 #39 #40), R3 ABI·플랫폼 호환(#41, 공개 헤더 소유), T1 독립 회귀(#8 #16 #17 #24 #29 #30). K3(통합)는 통합자가 수행. 대용량 빌드는 `heavy-build.sh`로 동시 2개 제한, 감사 번호는 에이전트별 구간(A3 D30~, … R3 D70~).
- 완료 건수 변동 없음(착수와 병합만으로 증가시키지 않음). 기기 시험 요청 없음.
## 160 — R3: D2/D3 업스트림 직접 대조, 공통 엔진 diff 재검토, ABI 동등성 시험, 전체 스위트 재실행 (기기 검증 없음)
- **D2/D3**: 원본 업스트림(github.com/Leviidev/Henge main 7b55730, 접근 가능)을 shallow clone해 대조. SCTLR 강제 비트 줄, 리셋값 0x30d00980, `cpu->cntvoff = m->cntvoff`, `hv_vmapple_reset_cpu`의 `cntvoff = hv_counter()`, `translate_counter`의 CNTVOFF 감산(Apple 경로), `HV_CPU_CNTVOFF 0x4f8`이 줄 단위로 동일(업스트림 1f570ef에 이미 존재). fork의 origin/main(11-09)이 업스트림보다 오래된 스냅샷일 뿐 → 가드 추가 안 함(가드하면 오히려 업스트림과 달라짐). D1(HV_SWITCH_FLUSH 기본 OFF)도 업스트림과 동일. Apple 실행은 없음(텍스트 대조).
- **공통 엔진 재검토**: 감사 기준 f20814d 이후 11개 파일을 줄 단위로 읽음 → 새 무가드 동작 변경 없음. 발견 1건: D24 `intr_dropped`가 index>=4(실제로는 ring 0으로 전달)도 '버림'으로 셈 → 정정+relaxed atomic(라우팅 불변). 감사 D70-D74 추가.
- **ABI(lagfx)**: `abi-orig-symbols-unit`(원본 헤더만으로 20개 심볼 실호출, memset descriptor, 콜백 단독/전체 NULL, reserved 쓰레기, read_memory가 0 반환), `abi-v2-edge-unit`(NULL desc/errp, 가드 페이지, struct_size 밖 flags, 긴 ext) 추가, 모두 통과. 공유 라이브러리 `nm -D`로 20개 + v2 + abi_version 노출 확인. 결함 없음(헤더 주석 위치만 정정). 미검증: 실제 mos-qemu, 32비트, 원본 라이브러리와의 차분 실행.
- **스위트**: lagfx 238 OK/0 fail/2 skip(신규 2건 포함); 마스크(두 변수 모두) 229 OK/8 fail/3 skip — 8건은 158의 분류와 동일 이름, 17건은 재현 안 됨. Henge 호스트: no-test-flags, launcher-source, install-plan-isolation, platform-compat-gate, test-xhci-keys(75 PASS), g7-input-test, c1vm Part A, pvg-test(249), emitfail(42), pointer-overlay, aux-persist, poll-limit, c0b0(850, 3회 구성 모두 0 실패) 통과. check-runner-vm-clone-*safe는 빌드된 러너 바이너리가 필요해 실행 못함(CI).
## 161 — D3 (구 159b): 게스트 GPU 프레임 → Android 화면 경로 점검, 연속 표시(D45) (호스트 시험만, 기기 미검증)
- 경로(코드 확인): 게스트 swap(op08) → lagfx `lagfx_a64_display_count`가 표면 해결·GPU 내용·게스트 기록 여부만 집계 → Henge `cb_display_command` → `pvg_lite display_swap`이 `last_mapping`만 갱신 → (프레임 기록은 별도: 렌더 exec의 flag 4/동기화 또는 `LAGFX_ARM64_MAPPED_WRITEBACK` 모드가 게스트 페이지에 쓴 바이트) → 러너 루프 100 ms마다 `hv_runner_pump_frame` → `hv_vm_boot_display`(D16: `hv_pvg_lite_live_surface_bgra`가 장치 락 안에서 게스트 페이지를 읽고 RGhA→BGRA, 전부 검정이면 boot_args로 대체) → 바운스 버퍼 → `hv_dispbuf` → 공유 파일 `hv_shm_publish` → ("frame" 요청 때만) `g7ff_publish` → g7_frame.bin → Java `G7FrameFile.Reader`(FRAMEFILE 줄이 올 때, 1초 이하 간격 제한).
- 확인한 사실: 펌프는 swap 수와 무관하게 100 ms마다 새 프레임을 만든다(최근 로그 frames published 2820 / swaps 409). 기록·읽기는 모두 장치 락 아래(도어벨 MMIO와 CPU0 tick이 락을 잡음)라 write-back과 읽기가 찢어지는 경로는 코드상 없음. 4K: 3840x2160 RGhA는 alloc 66.4 MB < 64 MiB 한도(67.1 MB), 행 30720 < 65536, 페이지 4050 < 4096 으로 통과(여유 약 1%); HV_DISP_MAX_DIM 4096·Java MAX_DIM 4096 이므로 4096 초과 폭은 거부(call_errors). 최근 S26 로그는 기본 모드(되쓰기 실험 꺼짐)에서도 written_back 409/409.
- 실제 결함 1(수정, lagfx 0249498): `=swap` 모드(와 실패한 write-back의 재시도)는 표면을 '빚'으로만 표시하고 다음 디스플레이 명령에서만 갚았다 → 게스트가 조용해지기 직전의 마지막 렌더가 게스트 페이지에 영영 도달하지 않음. 이제 완료 타이머(`lagfx_arm64_poll_completions`)가 대기 없이 빚을 갚고(`lagfx_a64_res_present_idle`, 16 ms 간격, `LAGFX_PRESENT_IDLE=0`으로 끔), `lagfx_device_pending_completions`가 빚이 있는 동안 타이머를 유지. 시험: arm64-mapped-unit 3d-idle(lavapipe). 기본 모드(flag 4)에는 영향 없음.
- 실제 결함 2(수정, D45): g7_frame.bin은 "frame" 줄(버튼, 또는 2~5 s 자동 갱신 체크박스)에서만 쓰여 앱 화면이 요청 사이에 갱신되지 않았다. 러너 `--frame-file-auto-ms N`(기본 0=끔; G7CloneBoot가 1000으로 전달)이 화소 해시가 바뀐 때만 파일+FRAMEFILE 줄을 쓴다(10 s 유지 재발행). 시험: tests/test_frame_auto.c(tools/frame-auto-test.sh, plain+ASan 21개), G7CloneBootTest 2개.
- 가설(미증명, 로그 증거 없음): swap이 가리킨 표면의 서술자가 잠깐 무효일 때 `hv_vm_boot_display`가 boot_args 그림으로 대체해 깜박일 수 있음 — 업로드된 로그에 `pvgpix live ... no descriptor` 줄이 0건이라 수정하지 않음.
## 162 — 부팅 환경 읽기 전용 내보내기·비교기 (E4, #13 #14 #15; 호스트 합성 시험만, 기기 검증 없음)
- 추가: 러너 `--boot-env-export`(기본 꺼짐, 복제본 전용, 머신 생성 전에 종료)와 `host/g7_bootenv.h`(GPT, APFS 컨테이너·볼륨·Preboot/Recovery/LocalPolicy 이름·sha256, aux CHRP 은행 2개의 변수 이름·길이와 system 구역 원시 바이트; ECID 미출력), 런처 체크박스, `tools/g7-bootenv-compare.py`(003 대 004 차이 태그별 출력), 합성 픽스처 생성기와 시험(`tools/g7-bootenv-test.sh`, ASAN/UBSAN, 손상 복사본 60개). 감사 행 D50. 상세·정직한 상태표: `docs/research/boot-env-export.md`.
- 선택자는 구현하지 않음: 공개 자료(Asahi fw/boot·fw/nvram, Virtual-iBoot-Fun README)도 recovery 선택 변수를 말하지 않고, orchard-ios의 `boot-command=recover`·`0x65`는 README에서 찾지 못해 미검증, TECHNICAL.md는 접근 불가로 못 읽음. `CONFIRMED={true,false,false}` 유지. 결정에 쓸 필드는 문서 3절의 표.
- 한계: 파서와 생성기가 같은 형식 이해를 공유하므로 실제 이미지 파싱은 미증명. 러너 링크·앱 컴파일은 이 호스트에서 못 함(CI).

## 163 — 병렬 10개 역할 병합·통합 검증 (K3; 호스트 시험과 CI 대기, 기기 검증 없음)
- 병합: lagfx A3 B3 C4 D3 G4 R3 T1, Henge R3 H3 C4 D3 E4 F4 T1. 충돌은 원장·감사표(양쪽 유지), Java·C(손병합), xhci.c(F4 판 + R3 카운터 조건), 러너 옵션 목록 스크립트(소스에서 재생성)에서 났고 모두 손으로 풀었다.
- 병합 중 내가 만든 결함 3건을 호스트에서 잡아 고침: ① `G7CloneBootTest.java` 중괄호 1개 누락(F4 병합, javac 실패 → launcher 시험이 잡음), ② `boot-env-export.md`가 실행 화면 클래스 이름을 적어 check-no-test-flags 위반(문구 수정; 이 호스트 grep(ugrep)은 `./` 접두가 없어 허용 목록 필터가 맞지 않으니 이 점검은 CI 결과를 기준으로 본다), ③ c1vm 링크용 `hv_vm_set_pvg_surface_fallback` 스텁(앞서 수정).
- 마스크 전용 실패 1건 발견·분류: C4의 `arm64-pipe-stall-unit` DEVICE_LOST 시험이 마스크(레거시 render pass) 경로에서 결정적으로 abort(12/12). 원인은 두 가지: (a) lagfx 제품 순서 — DEVICE_LOST 스킵 검사가 레거시 render pass 생성 뒤에 있어 lost 상태에서 NULL을 캐시할 수 있었다(검사를 앞으로 이동, 수정), (b) 시험이 "스킵 카운터 증가"라는 경로 의존 가정을 단언 — 마스크 경로는 pass 준비 실패로 먼저 끝나 카운터가 오르지 않는다. 단언을 속성(빌더 재호출 없음 + 실패로 계수 + 대기 없음)으로 바꿨다. SKIP으로 숨기지 않았다.
- 결과(호스트, lavapipe): lagfx 병합 트리 plain 242 OK / 0 fail / 2 skip(환경 변수 없을 때 자체 skip), 마스크(두 변수) 240 OK / 0 fail / 2 skip(T1 병합 전 기준). Henge: no-test-flags, launcher-source, install-plan-isolation, runner-stdout, platform-compat-gate, launcher 시험(javac 포함), c0b0(plain·asan·tsan), c1vm Part A, jit-release, g7-log-tools, frame-auto(21/21 plain·asan), bootenv, check-android-jni-c 통과. 앱 Java/NDK 실컴파일은 CI.
- T1(독립 검증) 결과 병합: #17 `pipeline-repro --expect` 자동 판정(lavapipe 합성 draw만 증명, Adreno 미증명), c0b0 TSAN 간헐 = 시험 스케줄링 가정(display_buf 결함 아님, 수정), `pipeline_build_test` 간헐 수정(가설, 재현 증명 없음), #24 SIGSEGV는 원본 로그가 없어 560회 ASan 반복에도 재현 못 함(원인 미확정), #30은 fac3b76 수정이 이미 있고 1회 통과만 확인(반복 부족), #29 Android JNI C 사전 컴파일 검사 추가.
- 완료 건수 변동 없음: 이번 단계에서 '완료'로 올린 항목 없음(코드는 늘었으나 기기·CI 검증 전). 기기 시험 요청 없음.
- CI(Henge df6239f, lagfx 2a71b6d): IPA 성공, Android G7 lagfx APK 성공, Android engine build 성공(수동 재실행). 첫 실행(076e9c3)은 실패 2건을 보였고 호스트에서 못 잡은 항목이었다: ① T1의 `repro-judge.c`가 repro 도구 빌드 2곳에 빠져 링크 실패(두 빌드에 추가), ② T1의 JNI C 점검이 CI 러너에 Vulkan 헤더가 없어 실패(두 워크플로에 `libvulkan-dev` 설치 추가; 점검을 건너뛰게 하지 않음).
- 미해결 간헐: 둘째 실행(c4131c6)에서 TSAN `arm64-pipe-async-bound-unit:forced_sync_orphan`이 5회 중 1회 비정상 종료(lagfx 프레임 보고 0, ICD 단독 보고만). 로컬 TSAN 120회(부하 80회 포함)에서 재현되지 않았고, 재실행은 통과했다. 시험은 150 ms 한도·900 ms 빌더의 시간 가정이 있어 느린 러너에서의 시간 경합이 의심되나 증거는 없다. 원인 미확정: 다음 실패에서 로그가 남도록 sanitizer 루프가 실패 실행의 로그 끝을 출력하게 했다(lagfx 2a71b6d).
- 이 단계에서 기기에 닿은 변경은 없고, 모든 검증은 호스트·CI까지다.
## 164 — 외부 검토 2건 반영: 성과 재분류, C4 120초 이후 동기 컴파일 제거 (호스트 시험·CI, 기기 검증 없음)
- **재분류(검토가 맞았다)**: 163 직전 에이전트별 표는 G4를 "Compute·422f·AIR Atomic·Blit 일부 연결"로 적어 누적 구현과 섞었다. G4의 이번 신규 커밋은 `e845218`(Blit 거부 사유 기록 `g7-gpu-blit rej_why`) 하나이고 실행 동작 변경이 없다 → **진단**. A3는 마스크 시험 8건 수정(**검증**) 외에 제품 변경 2건이 있다: `VK_KHR_sampler_mirror_clamp_to_edge`를 Vulkan 1.2 미만 경로에서 활성화(그 전에는 mirrored-repeat 근사였음), subgroup 속성을 core 1.1 구조체로 조회(ff6a999) → **호환성 개선**. T1의 `pipeline-repro --expect`는 **검증 도구**. 앞으로 결과는 제품 기능 / 제품 결함 수정 / 호환성 개선 / 성능 개선 / 진단 도구 / 검증 도구로 나눈다.
- 분류 요약: 제품 기능 — F4(USB 태블릿, xHCI interrupter 0 옵션), D3(마지막 프레임 write-back, 프레임 파일 자동 게시). 제품 결함 수정 — B3(SPIR-V 정규화), C4(컴파일 중 해제 비차단, DEVICE_LOST 래치, 채널 레이스), R3(intr_dropped 카운터). 호환성 개선 — A3(mirror clamp, subgroup), R3(ABI v2 시험). 성능(실험) — H3(JIT 페이지 반환, 기본 꺼짐). 진단 — G4(Blit 거부 사유), E4(부팅 환경 내보내기), D3 일부. 검증 도구 — T1, A3 마스크 시험 수정.
- **C4: 120초 이후 동기 컴파일 제거(제품 변경, lagfx fb77994)**: `LAGFX_PIPE_DEFER_MS`(기본 120000)가 지나면 그 명령은 마지막으로 한 번 더 실행되어 **끝난 빌드가 있으면 쓰고, 없으면 실패**한다. exec 락 안에서 동기 컴파일을 새로 시작하지 않는다(워커가 아직 드라이버 안이면 abandon: 늦은 결과는 워커가 파괴). 실패는 `pipe_deadline_failed`와 `pipe_build_failed`로 계수되고(정상 완료로 세지 않음) 실패가 파이프라인 캐시에 기록되어 같은 파이프라인을 다시 요청하지 않는다. 로그: `g7-pipe-deadline:`, 통계줄 `deadline_failed=`. 그 draw는 그려지지 않고 pass의 clear만 실행된다(시험으로 확인). **남은 동기 경로**: 연속 8회 지연 뒤의 `pipe_defer_sync_fallback`(시간이 아니라 횟수 한도)은 그대로이고, async 꺼짐(기본)에서는 원래부터 동기 컴파일이다. 기본값은 바꾸지 않았다.
- 시험(같은 커밋 fb77994): lagfx plain 242 OK/0 fail/2 skip, 마스크(두 변수) 242 OK/0 fail/2 skip. 이전 "마스크 240 / plain 242"는 T1 병합 전후로 커밋이 달랐고, 이번 값이 같은 커밋의 두 구성 결과다. ASan·TSan 루프(`forced_sync_orphan`, `timeout_releases`, `shutdown_clears`, stall) 6회씩 비정상 종료 0, lagfx 프레임 보고 0. TSAN `forced_sync_orphan` CI 간헐(163)은 이 시나리오가 새 동작으로 바뀐 뒤에도 원인 확정이 아니므로 미해결로 유지한다.
- 기기 검증 없음. 완료 건수 변동 없음(6/41, 핵심 0/20).
- CI(Henge 32701f5, lagfx pin 1f9da8d): IPA·Android G7 lagfx APK·Android engine build 모두 성공(엔진은 수동 실행). APK artifact `henge-g7-lagfx-test-apk` id 15379779159(zip digest sha256:2ab381c96ad3d06edbbccce6e3ec2e535c86026041c3c43bd74198d63f332a11), 실행 https://github.com/muns5965/Henge/actions/runs/46423142593. 이 호스트는 artifact를 내려받을 수 없어(프록시 차단) APK 파일 자체의 SHA-256은 계산하지 못했다.
- 추적 항목(코드 변경 보류): 연속 8회 지연 뒤의 `pipe_defer_sync_fallback`(횟수 기준 동기 폴백)은 시간 기준 경로와 달리 아직 비차단 실패로 바꾸지 않았다. 비동기 컴파일을 켠 시험에서 이 경로가 실제로 쓰이는지(`g7-pipe-async-stats`의 `defer_sync_fallback` 값)를 S26 시험 로그로 먼저 확인한 뒤 통일 여부를 정한다. 실패 캐시 때문에 해당 파이프라인을 쓰는 화면이 계속 빠질 수 있다: 이는 정체 방지이지 정상 렌더링 보장이 아니다.

## 165. 게스트 패닉 판정 분리 (리뷰 3차 대응, 호스트 시험까지)
- 기기 로그(S26, APK 32701f5, clone-003): 두 실행 모두 약 1초 안에 `rootvp not authenticated after mounting @bsd_init.c:974` 패닉, GPU 실행 0, 입력 미도달(configured=0). 이전 VERDICT는 이를 outcome=restart 계열로 읽을 여지가 있었음.
- 변경: `hv_vm_guest_panic()`(host/vm.c, 첫 정지 사유가 HV_HALT_PANIC일 때 1) → 러너 VERDICT `outcome=guest-panic`(재시작 아님), `G7RunVerdict.GUEST_PANIC`, 앱 판정 문구 "게스트 커널 패닉". 호스트 시험: G7RunVerdictTest 4c, G7RestartPolicyTest(guest-panic는 psci 값과 무관하게 재시작 안 함). 런처 시험 스크립트 전체 통과.
- 미검증: 기기 실기동, 패닉 원인(003 게스트 상태 vs 코드 회귀) 미판정. 스크린샷 프레임(830/1027)은 확인하지 못함.
- 내보내기: 이전 실행 선택은 GPU 덤프가 있는 실행에 한해 이미 제공됨(`OLDER RUN`). 덤프 없는 이전 로그는 목록에 없음(미구현, 필요 시 후속).
- `--boot-env-export`: 가상 머신 없이 읽기 전용으로 종료(코드 확인). 003/004 각각 실행 후 `G7BootEnvCompare`로 비교 예정(기기 필요).

## 166. 실시간 전체 화면(D4/F5) 1차, guest_panic 독립 필드, 이전 로그 내보내기 정정 (호스트 시험까지)
- 정정: ledger 165와 직전 보고의 "덤프 없는 이전 로그는 목록에 없음"은 틀렸음. 현재 코드의 내보내기 목록(`G7ExecDumpExport.unified`, ebb2f51)은 GPU 덤프 유무와 무관하게 g7_cboot_* 로그마다 한 실행으로 나열함(시험 G7RunExportTest). 이전 성공 실행의 로그가 안 보였다면 파일이 앱 폴더에 없는 다른 원인(앱 재설치·데이터 삭제 등)을 확인해야 함. T2는 신규 구현 없음.
- 7c41625 IPA 실패: 코드가 아니라 "The job was not acquired by Runner" (GitHub 러너 미배정, 인프라).
- VERDICT: `guest_panic=0|1` 독립 필드 추가(aux_flush_failed 뒤). outcome이 not-confirmed/engine-fatal로 우선돼도 패닉 사실이 남음. `G7RunVerdict.guestPanic`.
- 실시간 전체 화면(신규, 기기 미검증): `G7LiveXform`(확대 1~8배·이동·뷰→게스트 좌표, 호스트 시험 19건), `G7LiveView`(한 손가락=포인터, 짧은 탭=클릭, 두 손가락=확대·이동), 가로 고정·몰입 모드 대화상자, VM 유지, 화면 키 패널(Shift/Ctrl/Alt/Cmd 포함, 입력창 없음), 더블클릭 단추, 확대 초기화, 닫기. 실시간 모드의 프레임 읽기 간격 150 ms, 이동 명령 40 ms/2픽셀. 런처 옵션 "빠른 화면 게시"(250 ms, 기본 꺼짐). 매니페스트에 configChanges(회전 시 액티비티 재생성 방지).
- 한계(정직): 드래그(버튼 누른 채)는 러너에 명령이 없어 미지원, 화면 게시는 최대 4 FPS(러너 최소 250 ms, 파일 쓰기 방식). 15~30 FPS(H4)는 공유 메모리 경로가 필요해 미착수. 입력 지연은 `--usb-tablet`(절대 좌표)을 켠 시험이 필요. Android API 사용은 스텁 검사만 통과(APK CI 필요).

## 167. 리뷰(원장 166) 반영: 최종 좌표·여백 터치·메뉴 접기·드래그·패닉 재시작 금지 (호스트 시험까지)
- dded28c: 엔진·lagfx APK·IPA CI 모두 성공(실제 android.jar 컴파일 포함). 앱 기기 검증은 없음.
- G7LiveView: 첫 터치와 탭 클릭은 그림 영역 안에서만 인정(검은 여백에서 시작하면 포인터·클릭 없음, 두 손가락 확대는 가능). 이동 제스처가 끝나면 마지막 좌표를 강제 전송. 경계 보정(viewToGuestClamped)은 이동 중에만.
- 전체 화면 메뉴: 오른쪽 가장자리 중앙의 작은 ☰ 단추로 접힘(기본 접힘).
- 드래그(F6): 러너 `inject down X Y` / `inject up` 추가(host/input_inject.c, 누른 채 `move`가 드래그), 앱은 0.45초 길게 누르기로 시작. 해제 보장: 손가락 뗌, 취소, 두 번째 손가락, 화면 닫기, 앱 일시정지, 뷰 분리, `abort`, 러너의 20초 무명령 가드. 호스트 시험(plain/ASan): 드래그, abort, 가드, 연속 이동 중 가드 무발동, 마우스 장치 없음 시 REJECTED.
- 패닉 재시작 금지: `G7RunVerdict.isRestart()`는 guest_panic=1이면 거짓, `G7RestartPolicy`가 먼저 막음. 시험 기대값 수정(실제 러너 형식 시험은 guest_panic=0에서 재시작 인정, 1에서 불인정).
- 미착수: H4 공유 메모리 프레임 경로(15~30 FPS). 파일 게시 방식은 최대 4 FPS.

## 168. 업스트림 대조 1차(입력)와 절대좌표 직접 경로 (호스트 시험까지)
- 업스트림 Leviidev/Henge main(7b55730) 확인: `hv_vm_touch`/`_frame`/`_button`과 포트 2 Magic Trackpad 2가 업스트림에만 있고 이 포크에는 없음(검색으로 확인). 이 포크의 폐루프 터치, 명령 큐, USB 태블릿, 드래그 명령은 독자 구현이며 업스트림 트랙패드와 기능이 겹침. 근거와 분류는 `docs/research/upstream-input-comparison.md`, 원칙은 `AGENT-COMMON.md`.
- 지연 원인 하나 제거(df15930): 태블릿이 포인터이면 입력 주입기가 상대 폐루프를 거치던 것을 없애고 절대 위치 보고 1회 + 20 ms 정착 후 버튼. 호스트 시험 4건(plain/ASan). 기기 미검증.
- IPA 8cecc37 실패는 러너 미배정(인프라). 엔진·APK는 성공.
- 미착수: 트랙패드 이식(F7/R4/D6), 전체 41개 과제의 업스트림 대조, H4.

## 169. H4 공유 메모리 실시간 화면 연결과 절대좌표 경로 보완 (호스트 시험·구문 검사까지)
- H4(70303d7): 러너 `--shm-frame-ms`, 앱 `G7ShmFrame` + `g7shm_jni.c`(기존 frame_shm.c 그대로), 전체 화면 읽기 스레드·fps 표시. 이 단계는 NDK 컴파일·기기 실행 없음.
- 검토 반영(후속 커밋): 러너 PID가 일치하는 파일만 열기(ui_jni.c와 같은 규칙), 하트비트 3초 정지·PID 불일치 시 파일 방식으로 자동 복귀 후 재연결, 세대 번호로 이전 스레드·대기 UI 작업 무효화, UI에 대기 중인 그림이 있으면 새 그림을 읽지 않음(Bitmap 2장 고정), fps를 읽음/화면 갱신/러너 게시로 구분(실제 표시 FPS는 미측정), 공유 메모리 가능 시 파일 게시를 500 ms로 완화(진단 유지).
- 절대좌표: strict 켜짐이면 우회하지 않음, 실제 태블릿이 없으면(`hv_vm_mouse_abs` 반환 0) 해당 작업은 상대 폐루프, 로그 문구를 장치별로 구분(virtio-input 오표기 제거), `up`은 순서를 지키되 큐가 가득 차면 오래된 move를 버려 자리를 만들고 그래도 없으면 즉시 해제.
- 문서: 업스트림 비교 문서 정정(`hv_vm_key_hid` 있음, 공통 조상 17e9ed9, snapshot.c 별도 후보, dt_fixup.c는 인증 해결책 아님), 마스터 목록 제목 41건·#22·#23(H4 연동) 갱신.
- 미검증: NDK 컴파일, APK의 henge_g7shm.so 포함·16KiB 페이지 호환, 실제 FPS·복사 시간·메모리, 입력 지연, 기기 동작.

## 170. 리뷰 반영(2차)과 화면 이력 계측 (호스트 시험까지)
- 7bdceb4 CI: 엔진·APK·IPA 모두 성공(70303d7은 JNI 스텁 누락, 36fb984는 일반 소스에 "G7Exec" 이름이 있어 check-no-test-flags 실패 → 각각 수정). APK 파일 SHA-256은 CI 요약에 출력되나 아티팩트 다운로드는 프록시에 막혀 이 환경에서 확인하지 못함.
- 공유 메모리: 이전 세대 UI 작업이 새 세대의 대기 플래그를 지우던 문제 수정(세대가 같을 때만 해제), 하트비트가 정상이어도 읽기 30회·변환 10회 연속 실패하면 파일로 복귀 후 재연결(정지 화면의 "새 그림 없음"은 실패로 세지 않음). 러너 대기는 다음 게시 시각까지 남은 시간으로 계산(고정 10 ms 격자에서 33 ms 설정이 약 40 ms가 되는 문제 제거), 게시 주기는 누적 방식(드리프트 없음). 실제 효과는 미측정.
- 계측: 전체 화면 문구에 그려짐 fps(onDraw), 입력→다음 새 그림 ms 추가(원인 증명은 아님).
- 입력: 큐가 가득 차고 눌림 대기 중인 down이 있으면 up이 그 down을 취소(해제 명령 유실 방지). 시험 추가.
- CI 검사: APK에 libhenge_g7shm.so 포함·AArch64·16 KiB 정렬 검사 추가(tools/check-g7exec-apk.sh, 가짜 APK 시험 3건 추가).
- 화면 이력(진단, 기본 꺼짐): 러너 `--screen-history-dir/-ms/-max`(host/screen_history.h, 변화 시 480x270 PNG, 기본 1초 간격·60장·32 MiB 상한), 로그 줄 `FRAME-STAMP t_ms seq hash`(FRAMEFILE 줄은 앱이 정확히 파싱하므로 그대로 둠), `SCREEN-FIRST kind=first-picture|first-nonblack`, `SCREEN-HISTORY n t_ms ... file`. 앱: 옵션 체크박스, 로그 내보내기 ZIP의 screen_history/ (그 실행의 VM 로그가 가리키는 폴더만). 분석: tools/frame-lines-to-png.py(기존 로그의 FRAME hex 줄을 PNG로 복원, --timeline). 시험: tools/screen-history-test.sh(정책·다운스케일·PNG 복호).
- 하지 않은 것: Apple 로고·진행 표시줄·Choose Startup Disk·Macintosh HD의 자동 판별(사진으로 사람이 판별), 기기·APK별 도달 시간 비교표 자동 생성(로그의 t_ms로 수동 작성 가능), 첫 GPU 실행·첫 Swap의 t_ms는 기존 로그에 상대 시각이 없어 이번에 추가하지 못함.
- #29 완료 처리, #30은 CI 연속 3회 성공 전까지 관찰 중(로컬 7회 반복 결과는 로그를 남기지 않아 근거로 쓰지 않음). 마스터 집계 완료 7/41.

## 171. S26 기기 로그(2429b9a, clone-003) 분석, 패닉 분류 정정, 화면 이력 정책 보완 (호스트 시험까지)
- **로그(g7_cboot_1796099803515)**: clone-003, 화면 이력 ON·빠른 화면 게시 ON(FRAME-AUTO 500 ms)·USB 태블릿 ON(포트 2에 존재, 포인터는 태블릿으로 전달됨). 시작 약 1초 뒤 `guest reported a panic (pvpanic event 2)` + `rootvp not authenticated after mounting @bsd_init.c:974`, 이어서 PSCI SYSTEM_RESET. GPU 명령 8건·swap 0, xHCI configured=0(입력 미도달), 그림 한 장도 게시되지 않음(SCREEN-FIRST·FRAME-STAMP·final 줄 없음은 이 때문이며 계측 오류가 아님). 로그의 `clone_origin_at_start=clone-001/in_progress`는 003이 in_progress 표시의 001에서 만들어졌다는 기록이며, 이것이 패닉의 원인이라는 증거는 아님. 같은 증상이 APK 32701f5(ledger 166)에서도 있었으므로 이번 APK의 변경(H4·입력·화면 이력)이 만든 문제가 아님. 003 상태 대 코드 회귀는 이 로그만으로 구분할 수 없음(같은 APK로 clone-004 실행 필요).
- **정정**: ledger 166·169의 "패닉은 outcome=guest-panic으로 분류된다"는 이 로그에서 성립하지 않았다. 이 로그의 VERDICT는 `outcome=restart ... guest_panic=0`. 원인: XNU는 pvpanic 이벤트 2(crash loaded, 비트 1)를 쓰는데 장치는 비트 0일 때만 HV_HALT_PANIC으로 멈추고, 그 뒤 커널의 PSCI SYSTEM_RESET이 첫 정지 사유가 됨. 그래서 `hv_vm_guest_panic()`이 0이었음. 이대로면 앱이 이를 재시작으로 읽어 되풀이 시작할 수 있었음.
- **수정**: pvpanic으로 보고된 모든 이벤트를 누적(`panic_events |= v`, devices/vmapple.c)하고 `hv_vm_guest_panic()`이 어떤 이벤트든 있으면 1(host/vm.c). 정지 동작은 바꾸지 않음(비트 0만 정지). 호스트 시험: 기존 Java 판정·재시작 정책 시험(guest_panic=1이면 재시작 아님)은 통과; pvpanic 쓰기→VERDICT 전체 경로의 C 시험은 전체 머신이 필요해 추가하지 못함(구문 검사·기기 확인 대기).
- **화면 이력 보완(리뷰 반영)**: 60장 도달 시 중단 → 저장 간격을 저장 수에 따라 늘림(기본 1초 × 2^(저장수/12), 최대 32초; 60장으로 약 370초 커버, 호스트 시험으로 확인), 첫 비검정 그림은 간격과 무관하게 저장, 종료 직전 마지막 그림을 상한과 무관하게 1장 추가 저장(hist_final_*), 저장 실패는 저장 횟수·해시에 반영하지 않고 실패 횟수로 분리(2초 후 재시도, 연속 5회면 포기), 진단 비용 줄 `SCREEN-HISTORY-COST`(look 평균/최대 ms). 앱: 읽음/바뀐 그림(해시 기준)/화면 갱신/그려짐(onDraw)을 따로 표시, 읽기 실패 카운터는 "새 그림 없음(rc=0)"에서 초기화(연속 실패만 계산). 도구: tools/screen-timeline-table.py(로그별 도달 시간 비교표).
- 하지 않은 것: 첫 GPU 실행·첫 Swap의 같은 시계 시각(기존 로그에 상대 시각이 없음), 입력 이벤트와 화면 변화의 연관 계측, 진단 옵션 켬/끔 성능 비교(비용 줄만 추가).

## 172. S26 3차 로그(clone-004) 분석, 부팅 단계/그래픽 단계 분리, 패닉 회귀 시험 CI 연결, 부팅 설정 화면 개편 (호스트 시험까지)
- **로그(g7_cboot_1796100047892, APK 2429b9a, clone-004, origin install-pair/done)**: 패닉 없음, 가동 180초(시험 시간 제한). cmdline_len=0, 커널 약 2초·사용자 공간 약 5초. 화면 이력 60장: 약 55초(1920x1080, 비검정 1%)에 깨진 애플 로고, 약 155초(640x1136 기록)에 진행 막대. GPU: swap 364(RGBA16Float 1920x1080) 모두 GPU 내용·되쓰기 364, draws 5825(성공 5724, no_pipeline 101), 명령 없는 구간 2회(최장 42.6초). 같은 APK·같은 설정에서 clone-003은 약 1초 만에 rootvp 패닉 → **이 패닉은 APK 회귀가 아니라 clone-003 상태 쪽 문제로 좁혀짐**(원인 확정은 아님: 003은 BaseSystem 루트 부팅·cmdline 196·origin in_progress, 004는 cmdline 0). 003/004 부팅 환경 내보내기 비교가 필요.
- **분류**: 부팅 단계 실패(커널·루트 마운트, 003)와 그래픽 단계 문제(004의 로고 깨짐·긴 무명령 구간)를 분리해 다룬다. GPU 코드는 이 분리 전에 바꾸지 않는다.
- E5·#15를 P0로 올림(마스터 목록 반영).
- **패닉 회귀 시험**: tests/test_panic_latch.c(pvpanic 이벤트 2 → SYSTEM_RESET = guest-panic) 포함 g7-input-test를 엔진 CI에 연결(커밋 95eee62).
- **UI(Android UI만, 엔진 변경 없음)**: 부팅 설정 대화상자를 G7BootDialogUi로 재배치 — 항목명은 첫 " (" 앞의 짧은 이름, 나머지는 ⓘ로 펼침; 그룹(기본 실행 설정·화면·입력 열림 / Vulkan 드라이버 선택 / GPU 고급·성능 실험·로그·진단 기본 접힘, 개발자 고급 모드에서만 표시 / 부팅 환경 내보내기 별도 그룹); 선택 항목 색·굵기·배경 표시; 프리셋 3종(일반 실행용·화면·입력 시험용·GPU 진단용), 기본값으로 되돌리기, "선택된 기능: N개"와 시작 시 적용 요약. 모든 옵션 객체·기본값 유지. 기기 화면 확인은 안 됨.
- 하지 않은 것: 004 로고 깨짐 원인 분석, 003/004 환경 비교, 첫 GPU·Swap 시각 같은 시계 기록, 입력↔화면 연관, 진단 성능 비교.

## 173. 외부 비교 분석(11/29 ZIP 2개 vs 12/1 clone-004) 검토 (분석만, 코드 변경 없음)
- 내가 12/1 로그로 직접 확인한 것: draws 5825 중 성공 5724·건너뜀 101(98.27%), execs 2715, passes 2067, swap 364, seg_unsupported 204, 최종 GPU 로그 시점까지 submit_failed 0. 화면 이력의 출처 크기가 약 34초에 1920x1080(PVG)로 바뀌고 약 134초에는 다시 640x1136(부팅 framebuffer 크기)로 돌아감 → "전부 부팅 framebuffer"가 아니라는 정정은 맞고, 끝부분의 진행 막대는 PVG가 아닌 부팅 framebuffer 크기의 그림이다.
- 내가 확인하지 못한 것(11/29 ZIP이 이 작업 공간에 없음): 11/29 수치(56.31%, Swap 447, JIT flush 8회 등)·셰이더 해시 비교·"첫 비검정 PVG 33.9초"(내 화면 이력의 첫 비검정 1%는 약 55초; 측정 기준이 달라 같은 값으로 쓰지 않음)·2,960장.
- 합의: 003(BaseSystem 루트)과 004(cmdline 0)는 부팅 환경이 달라 그래픽 회귀로 단정하지 않음. P0: Recovery 부팅 경로(#15), 003 rootvp 패닉(E5), 미지원 Compute 204·Mapped Texture 160 처리. 004 깨진 로고 원인은 미확정.

## 174. 검토 반영: 프리셋·요약·배경색·화면 이력 정밀도·ZIP 시험 구조화·우선순위 (호스트 시험까지)
- 화면·입력 시험용 프리셋: 빠른 화면 게시·USB 태블릿·xHCI 인터럽터 0·화면 이력 ON, 호스트 포인터 표시 OFF, USB 모드 C, 실행 300초. "기본값으로 되돌리기"는 USB 모드도 A로 되돌림.
- 시작 시 적용 요약에 USB 모드·화면 되쓰기 추가. RAM은 이 대화상자에 선택 항목이 없어 요약에 넣지 않음(요청 대 실제 적용 비교는 미구현).
- 선택 배경색은 optionRow로 만든 행에만 적용(GPU 실제 실행 등 행 밖 체크박스가 넓은 레이아웃을 칠하지 않음). 실기기 확인 대기.
- 화면 이력: 원본 종횡비 유지(검정 여백), SCREEN-HISTORY/FIRST 줄에 `nonblack_ppm`(백만분율) 추가(FRAME 줄은 앱 정규식 때문에 변경 없음). 60장 제한 개선은 0b849fb에서 이미 반영(간격 확대 + 최종 그림 보존).
- ZIP 시험: 맨 "004" 검색 대신 clone-004·MARK4로 검사(13자리 시각·로그 파일명은 오래된 실행 ZIP의 export-info가 최신 실행 이름을 언급하므로 증거에서 제외).
- 우선순위: #18 Compute, #20 Mapped Texture, #36 Apple 로고를 P0로.
- 정정: rootvp 패닉은 "APK 회귀가 아니다"가 아니라 "004는 같은 APK에서 패닉이 없었다; APK와 003 상태의 상호작용은 배제하지 못함".
- 하지 않은 것: pvpanic MMIO→VERDICT 통합 시험(실제 VM 필요), 004 로고 깨짐 원인 분석, Compute 204·Mapped Texture 160·-13 분석 착수.

## 175. 두 번째 검토 반영 + #18/#20 기존 로그 분석(12/1 clone-004, 코드 구현 전)
- 반영: 화면 이력 `nonblack_ppm`을 `canvas_nonblack_ppm`(검정 여백 포함 480x270 기준)과 `content_nonblack_ppm`(실제 그림 영역 기준)으로 분리(host/screen_history.h `hv_sh_content_px`, 시험 추가). 프리셋은 인덱스 숫자 대신 상수·값(USB_PORT_PROBE, 300초 값 검색)으로 선택. 적용 요약에 RAM 2048 MiB·CPU 2 표시(G7CloneBoot.RAM_MB/CPUS를 러너 인자와 같은 상수로 사용). ledger 174의 시각 식별자 설명을 코드와 일치시킴.
- **#18 Compute 204건**: 전부 `by_type[1(compute)=204]`, 각 segment 260 또는 240 바이트(aircapture segdump_t1_*.bin이 ZIP에 있음). 이 실행의 옵션은 `compute=OFF (unset)`이고, arm64_compute.h 설명대로 LAGFX_ARM64_COMPUTE=1이 없으면 type 1 segment는 실행하지 않고 seg_unsupported로만 센다 → **204건은 "미지원"이 아니라 "실험 기능을 켜지 않아 집계된 것"**. 켠 실행 결과가 없어 진짜 미지원 건수는 알 수 없음.
- **#20 Mapped Texture 160건**: 전부 `by_site[0=160]`. 로그 `g7-mapdesc-undecoded`: fourcc 0x34323266('422f'), mtl_format 541, plane 0. `ms_plane_for()`가 1·10(휘도)·30(색차)만 알고 541은 0을 돌려줘 site 0에서 거부됨. 3840x2160 'format 123' 로그 156건과 규모가 맞음. **541이 무엇인지는 근거가 없어 구현하지 않음**(추측 구현 금지); 필요한 것은 541을 쓰는 draw의 AIR/텍스처 사용 방식.
- 다음 기기 시험 요청(한 번): "Compute 실행 실험"만 추가로 켠 실행 1회(보고된 가정 레이아웃이라 게스트 버퍼에 쓰는 실험임).
- 하지 않은 것: 541의 의미 확정, Compute 켠 실행, -13 분석, 004 로고 깨짐 분석.

## 176. S26 4차 로그(clone-003, 일반 부팅 재실행, 2429b9a) 분석 — 부팅 환경 가설 수정
- 로그(g7_cboot_1796103802367): clone-003, `clone_origin_at_start=clone-001/in_progress`, usb_mode 0, 입력 옵션 모두 꺼짐(기본 설정). 약 2초에 `rootvp not authenticated after mounting @bsd_init.c:974` 패닉, 이어서 SYSTEM_RESET. GPU 명령 exec 0, 디스크 쓰기 0건(root·aux). **`cmdline_len=0`** (빈 커널 명령줄).
- **가설 수정**: 이전 요약은 "003은 BaseSystem 루트(cmdline 196)로 부팅하고 004는 cmdline 0"라 003/004 차이를 cmdline으로 설명했다. 이번 003은 cmdline 0인데도 패닉 → **cmdline 차이는 원인이 아니다.** 4개 관찰이 일관됨: (1) 004(origin install-pair/done)는 같은 APK·cmdline 0에서 정상 진행, (2) 003(origin clone-001/in_progress)은 두 APK(32701f5, 2429b9a)와 두 번의 실행 모두 같은 패닉, (3) 11/29 003의 정상 화면은 BaseSystem(Recovery) 경로였음, (4) 이번 003은 디스크에 쓰지 않았음. 따라서 가장 유력한 후보는 "003의 시스템 디스크가 완료되지 않은 복원 상태에서 복제되어 루트 볼륨 인증이 실패함"이다. 확정하려면 003/004 부팅 환경 내보내기(디스크 레이아웃·AUX 비교)가 필요하며, 아직 없음.
- 이 실행도 APK 2429b9a라 `guest_panic=0 / outcome=restart` 오분류가 그대로 나옴(패닉 래치는 0b849fb 이후 빌드부터).
- 시사점: 일반 부팅 시험은 004(done)를 쓰고, #15 Recovery 경로는 완료된 설치 쌍에서 새 clone을 만들어 BaseSystem으로 부팅하는 설계로 가야 함. 003은 삭제·재복원하지 않고 보존.
- 하지 않은 것: 부팅 환경 내보내기 비교, Recovery 선택 구현.

## 177. clone-003 실행 이력 정리(기존 로그 7건 대조) + Metal 포맷 541 식별 (분석만, 코드 변경 없음)
- **clone-003 실행 시간순**(모두 같은 복제본: copied_at_ms=1795695799315, origin clone-001/in_progress, 같은 ROM 해시):

| 실행(KST) | 빌드 | USB | cmdline_len | 결과 |
|---|---|---|---|---|
| 11/30 01:22~01:35 (3회) | 1f55cd3 | A | 196 (BaseSystem) | 패닉 없음, 호스트 정지 |
| 11/30 03:02 | 7ca5d83 | A | 196 | 패닉 없음 |
| 11/30 13:04 (300초) | 132da77 | A | 196 | 패닉 없음; **root 쓰기 915건(11.6 MB), aux 쓰기 10건(1 MiB), 시작 시 NVRAM 영역 512 KiB 쓰기**, aux 읽기 462 |
| 12/1 00:13 | 32701f5 | C | (기록 없음) | **rootvp 패닉** ~1초, aux 읽기 138·쓰기 3건(18 KiB), NVRAM 512 KiB 쓰기 없음 |
| 12/1 13:36 | 2429b9a | C | (패닉) | 같은 패닉 |
| 12/1 14:43 | 2429b9a | A | **0** | 같은 패닉, aux 읽기 139 |

- 판독: (1) 패닉은 USB 모드·빠른 화면 게시·화면 이력과 무관(A에서도 발생). (2) 패닉 이전 마지막 실행(13:04)에서 게스트가 root에 915건, aux에 10건을 썼다 — 이 실행에서 003의 부팅 상태가 바뀌었을 수 있다. (3) 그 뒤 첫 실행부터 iBoot이 NVRAM 영역을 다시 쓰지 않고(512 KiB 쓰기 사라짐), aux 읽기가 462→약 138로 줄었으며 cmdline이 196→0으로 바뀜 = **iBoot이 다른 부팅 대상(BaseSystem 대신 설치된 시스템 볼륨)을 고른 것으로 보이며, 그 볼륨이 복원 미완료(in_progress)라 루트 인증이 실패하는 것이 가장 유력.** (4) 그러나 같은 시점에 빌드도 132da77→32701f5로 바뀌었고(그 사이 host/devices 변경 33개 파일: xHCI 옵션, USB 태블릿, JIT release, frame-file-auto, boot-env export 등), 003의 상태가 이미 바뀐 뒤라 **엔진 회귀 여부는 003으로는 분리할 수 없다.** 분리하려면 004(상태 변경 없음)로 구·신 빌드를 비교하거나 003의 변경 전 백업이 필요(백업 없음).
- 설명 못한 것: 00:13 실행 시작 시 root·aux 파일 수정시각이 모두 00:13:34로 같음(그 직전 실행 기록 없음).
- **Metal 포맷 541**: 공개 역공학 자료(shinyquagsire23 gist)를 직접 열어 확인: `MTLPixelFormatRGB8_422_2P = 541`, `YCBCR8_422_2P = 502`, RGB8_420_2P 540, RGB8_444_2P 542, RGB10_422_2P 544 (500–510, 540–544만 정의, 비공식). 로그의 `'422f'` 표면(2평면 4:2:2)과 부합. 단 이 포맷을 R8/RG8 한 평면으로 처리하면 안 되며(ms_plane_for의 1·10·30 규칙을 재사용하지 말 것), 두 평면 결합 방식과 샘플링 반환값의 의미(RGB인지 변환 필요한지)는 미확정 → 구현은 AIR의 해당 텍스처 사용 방식을 확인한 뒤.

## 178. S26 5차 로그(clone-001, 2429b9a): 003 패닉의 빌드 회귀 가설을 분리
- 로그(g7_cboot_1796105003632, 15:03): **clone-001**(`clone_origin_at_start=no_record`), 2429b9a, USB A·입력 옵션 모두 꺼짐, 180초(시간 제한). `cmdline_len=196`(BaseSystem 경로), **패닉 없음**, root 쓰기 424건(4.9 MB)·aux 쓰기 3건, 시작 후 약 100 ms에 NVRAM 영역 512 KiB 쓰기(이전 003 정상 실행들과 같은 패턴), aux 읽기 455. GPU: exec 152·draw 610(건너뜀 40)·swap 52 전부 GPU 내용·되쓰기, seg_unsupported 0·mapped_unsupported 0, 화면 분류 many-colors-content(비검정 약 17%) — Recovery 계열 화면으로 보이나 이 로그만으로 화면 내용을 판정하지 않음(화면 이력 OFF).
- **결정적 비교**: 같은 APK(2429b9a)·같은 설정(USB A)에서 clone-001은 BaseSystem 경로로 정상 진행, clone-003은 14:43에 약 2초 만에 rootvp 패닉. → **현재 APK의 부팅 엔진이 BaseSystem 부팅을 막는 회귀가 아니라, clone-003의 상태(마지막 정상 실행 11/30 13:04에서 게스트가 root 915건·aux 10건 기록 후 바뀐 것으로 보임)가 원인**이라는 쪽의 근거가 강해짐. 확정에는 003 부팅 환경 내보내기 필요(NVRAM boot-volume 비교).
- 주의: clone-001은 복제 원본이다. 직접 부팅하면 게스트가 원본에 씀(이번 424건). 원본에서 파생할 새 복제본이 필요하면 원본을 더 쓰지 말 것. 앱에서 원본 직접 부팅이 의도된 경로인지 확인 필요(코드 미확인).
- 하지 않은 것: 003의 NVRAM boot-volume 확인, 001 상태 보존 여부 검증, Recovery 화면 내용 판정.

## 179. GPT 검토(COW 차등 디스크, 53e041d 기준) 검증 + COW 디스크 계층 1단계 구현
- **검토 주장 대조(소스)**: (1) `G7Clone.java`는 SEEK_DATA/SEEK_HOLE 희소 복사 + 검증 + `clone_state.txt` 마커 — 맞음, 복제본마다 실제 데이터를 독립 복사(COW·reflink 없음). (2) `host/disk.c`는 `hv_disk_open/read/write/flush/close`로 분리되어 있고 `pread/pwrite/fsync` 사용 — 맞음, `devices/virtio_blk.c`도 이 함수를 호출. (3) 검토가 "추가 확인 필요"로 남긴 **fd 직접 접근**: 부팅환경 내보내기(`host/g7_bootenv.h`, `G7BeDev`)가 자기 fd로 `pread`함 → COW 디스크에서는 기준만 읽으므로 **반드시 논리 디스크 읽기로 바꿔야 함**(이번 단계에서 하지 않음, 아래 미연결). 그 외 `host/ipsw_dl.c`의 fd는 IPSW 다운로드 전용이라 무관.
- **검토 정정**: 표의 "설치 원본 직접 실행 지원"은 설치 쌍(vm/)에 한함(`G7CloneBoot` 원본 직접 부팅, 별도 입력 동의). clone-001은 복제본이라 일반 복제본 부팅 경로로 부팅되며 **원본 보호 장치가 없음**(복제 출처로 쓰인 사실만 `clone_origins.txt`에 남음). COW 기준 디스크로 쓸 때는 기준 변경을 막는 장치가 필요 — 이번 구현이 그 검사를 한다.
- **reflink**: 기기에서 FICLONE을 시험하지 못했다. Android `/data`는 보통 f2fs/ext4이며 둘 다 reflink를 제공하지 않는 것이 일반적이지만(미확인, 기기 확인 전 단정 안 함) 그래서 호스트 쪽 COW를 먼저 만들었다.
- **구현(호스트 시험 통과, 기기 미연결)**: `host/disk_cow.c/.h`. 기준 raw는 `O_RDONLY`로만 열고, overlay 헤더에 기준 크기·mtime(ns)·숨김 오프셋을 기록해 열 때마다 대조 → 불일치 시 `ESTALE`(기준을 직접 부팅해 바뀌었으면 섞인 디스크 대신 거부). 64 KiB 블록, 쓴 블록은 **명시적 비트맵**(0으로 덮어쓴 블록 ≠ 안 쓴 블록). 데이터 영역은 논리 위치에 그대로 놓은 희소 파일이라 재매핑 표가 없음. flush는 데이터 fsync → 비트맵 쓰기 → fsync 순서(디스크에 남은 비트는 항상 데이터가 뒤에 있음; flush 전 비정상 종료 시 첫 쓰기 블록은 기준 내용으로 읽힘). 쓰기는 mutex(부분 블록 RMW 보호), 읽기는 락 없이 acquire 비트 확인(데이터 → 비트 release 순). 짧은 마지막 블록 처리. `create force=1`이 초기 상태 복귀. `host/disk.c`에서 `#include "disk_cow.c"`로 한 번역 단위에 넣어 **기존 모든 빌드 목록(Makefile·CI·Android)을 바꾸지 않음**, `HvDisk.cow==NULL`이면 기존 경로 그대로. 기존 `disk-stats`·`g7-nvram`·`aux-persist` 시험 통과, gcc/clang `-Wall -Wextra -Werror` 통과.
- **시험(`tools/disk-cow-test.sh`, 40건 × 일반/ASan+UBSan/TSan)**: 빈 overlay=기준 동일, 부분 쓰기 병합, 기준 파일 해시 불변, 0 덮어쓰기 구분, 블록 경계 걸침, 짧은 마지막 블록, 끝 초과 거부, 쓰기 카운터, flush 후 재열기, 비정상 종료 모사(미flush 첫 쓰기=기준 내용 / flush하면 유지), 기준 변경 ESTALE(바이트를 되돌려도 mtime으로 거부), 초기화, 헤더 손상 EINVAL, 4스레드 겹치는 블록 쓰기 무손실+재열기, AUX식 16384 오프셋(다른 오프셋으로 열기 거부), 1 GiB 기준에 8블록 → overlay 실제 0.5 MB·기준은 구멍 그대로. CI(`android-engine.yml`)에 단계·경로 추가.
- **미연결(이 커밋의 한계)**: `host/vm.c` 연결, `G7Clone`의 overlay 복제본 생성, `G7CloneBoot` 실행 경로·UI, 부팅환경 내보내기(논리 읽기로 교체), AUX 복제본별 독립 복사·초기화, 기준 삭제 방지·의존 관계, 저장공간 부족 복구, 실제 기기 용량 측정, reflink 검사. 기존 복제본은 자동 변환·삭제하지 않는다.
- **검토 수치 주의**: "72GB→19.5GB, 52.5GB 절감"은 검토가 가정한 계산(복제본당 0.5 GB)이며 실측 아님. 001 실행의 root 쓰기 4.9 MB는 180초 BaseSystem 화면까지의 값이고 64 KiB 블록 확대로 실제 overlay는 더 커질 수 있음 — 기기에서 측정해야 함.
- **복제본 보존 판단(사용자 방침 반영)**: 001 매우 높음, 004 높음, 003은 패닉 분석용으로 낮음. 이 판단은 사용자 결정이므로 삭제·복원은 하지 않았고, 003 부팅환경 내보내기를 한 번 받는 안은 유효.

## 180. 검토(f9bc5a1 COW 디스크 계층) 대조와 보강 — #42를 P0로 상향
- **엔진 CI(f9bc5a1)**: Android engine build·IPA 모두 success(이전 보고의 "진행 중" 해소).
- **지적 대조**: (1) `force=1`의 `O_TRUNC`이 기준과 같은 파일이면 기준을 자를 수 있다 — **맞음**(검사 없이 열었다). 수정함. (2) 초기화 중 실패 시 기존 overlay 소실 — 맞음, 수정함. (3) 크기·mtime만으로 교체 식별 불충분 — 맞음, 보강함. (4) 열린 동안 기준 변경 감지 없음 — 맞음, flush마다 재확인. (5) 프로세스 간 잠금 없음 — 맞음. (6) `hv_disk_stats`가 기준 크기·mtime만 보여줌 — 맞음, COW 필드 추가. (7) "동시 읽기·쓰기 시험 없음" — 맞음, 추가했으나 아래 정정 참고. (8) "TSan 통과 ≠ 전원 차단 안전" — 맞음, 실제 SIGKILL 시험은 추가했고 **전원 차단 자체는 시험하지 못함**.
- **정정/한계**: 검토가 지적한 "이미 소유한 블록의 덮어쓰기는 flush 전 비정상 종료 시 이전 flush 상태로 완전히 돌아가지 않을 수 있다"는 설계상 사실이며 일반 raw 디스크와 같다(flush 이후 데이터만 보장). 바꾸려면 쓰기마다 블록 재매핑(진짜 COW 로그)이 필요해 이번에는 하지 않았다. 또 동시 읽기·쓰기 시험 중 **같은 4 KiB 페이지를 쓰는 중에 읽으면 ASan 실행에서 찢어진 값이 한 번 관찰**됐다 — 호스트 파일시스템의 페이지 단위 비잠금 읽기 때문이고 일반 raw 이미지도 동일하므로(게스트가 겹치는 I/O에 의존하지 않음) 시험 가정을 "쓰이지 않는 페이지는 항상 기준값, 쓴 페이지는 최종적으로 작성자 값"으로 바꿨다. 이를 숨기지 않고 기록한다.
- **보강(`host/disk_cow.c`)**: 만들기: overlay==기준(같은 dev·inode: 같은 경로·심볼릭·하드링크)이면 아무것도 만들기 전에 EINVAL. 임시 `<overlay>.new`에 헤더·길이 기록→fsync→없을 때는 `link`(원자적 "없을 때만"), 교체 때는 `rename`→디렉터리 fsync. 실패하면 임시 파일만 지우고 기존 overlay 그대로(임시 이름이 디렉터리로 막힌 경우로 시험). 열기: 헤더 CRC·크기·mtime(ns)·숨김 오프셋 + **기준 3지점(처음·중간·끝 64 KiB) 내용 지문** 대조(같은 크기·같은 mtime으로 바꿔치기해도 처음 구간이 다르면 거부, 시험함 — 중간·끝 구간만 바뀌면 지문이 맞출 수 있다는 한계는 남음), overlay `flock(LOCK_EX|LOCK_NB)`로 같은 overlay를 두 번(프로세스 포함) 열 수 없음. flush: 기준 크기·mtime 재확인, 달라졌으면 비트맵을 쓰지 않고 ESTALE.
- **연결**: `HvVmConfig.disk_overlay`(기본 NULL, 모든 runner가 memset) → `vm.c`가 `hv_disk_open_cow`로 루트 디스크를 연다. **어떤 runner도 아직 이 값을 설정하지 않는다**(기존 경로 동일).
- **시험(`tools/disk-cow-test.sh`, 73건 × 일반/ASan+UBSan/TSan, 3회 반복 안정)**: 기존 40 + 같은 경로·심볼릭·하드링크 거부와 기준 해시 불변, 초기화 실패 시 기존 overlay 보존, 남은 `.new` 정리, 둘째 열기(프로세스 내·fork) 거부, 열린 중 기준 mtime 변경 → flush ESTALE, 지문 불일치, 쓰기 한도(RLIMIT_FSIZE) 초과 시 블록이 안 쓴 상태로 남음·`write_failed` 집계, 비트맵 쓰기 실패 시 flush 실패 보고 후 공간 복구하면 다음 flush 성공·재열기 후 유지, 실제 SIGKILL(자식 프로세스) 후 flush된 페이지 전부 존재·찢어진 페이지 0, 2쓰기+2읽기 스레드 경쟁, 통계의 COW 필드.
- **우선순위**: #42를 P0로 상향(기기 시험을 막는 저장공간 문제). #15·#18·#20·#2·#36 분석은 병행 유지.
- **하지 않은 것**: runner 인자·복제본 검증(`hv_clone_open`)의 overlay 지원, `G7Clone`의 overlay 복제본 생성·초기화, `G7CloneBoot`·UI, **앱 차원의 기준(001·004) 부팅·삭제 금지**, `g7_bootenv.h` 논리 읽기, AUX 약 32 MiB 독립 복사·초기화, ENOSPC 실기기 확인, 기기 저장공간 측정. 기존 복제본 자동 변환·삭제 없음.

## 181. 검토(a023ebc) 2차 대조와 COW 디스크 계층 보강 2차
- **엔진 CI(a023ebc)**: Android engine build·IPA 모두 success.
- **지적 대조(소스 확인)**: (1) 실행 중 overlay를 `rename`으로 교체하면 `flock`을 우회 — **맞음**: flock은 inode(열린 파일)에 걸리므로 새 inode는 잠기지 않았다. (2) flush는 크기·mtime만 확인(지문 미확인) — **맞음**. ledger 180과 이전 보고의 "flush마다 기준을 다시 확인한다"는 표현은 과장이었다(정확히는 크기·mtime). (3) 고정 `.new` 이름의 동시 생성 경쟁, (4) 디렉터리 fsync 실패 무시, (5) 지문 실패가 0 값으로 반환, (6) 헤더 CRC 위치 변경인데 magic 동일 — 모두 맞음. (7) 같은 페이지 찢어진 읽기는 시험 조건 변경으로 덮었다 — 맞음, 아래 측정으로 보강. (8) RLIMIT_FSIZE는 실제 ENOSPC가 아님 — 맞음. (9) VM에서 AUX 열기 실패 시 Root COW 해제 — 확인: `vm.c`에는 `hv_disk_close` 호출이 아예 없었음(raw 디스크도 실패 시 닫지 않는 기존 동작).
- **수정**: (1) 별도 `<overlay>.lock` 파일에 `flock(LOCK_EX|LOCK_NB)`: 열린 디스크가 수명 동안, create가 교체 동안 잡는다(잠금 파일은 inode가 바뀌지 않음) → 실행 중 초기화·두 번째 열기·동시 create 모두 `EWOULDBLOCK`(시험: 실행 중 reset 거부, 같은 inode 유지). create 시 `.lock` 자체가 기준과 같은 inode인 경우도 거부. (2) flush에서 크기·mtime에 더해 **지문을 최대 1초에 한 번** 다시 읽음(flush마다가 아닌 이유: 비트 단위 CRC 비용을 테이블 CRC로 줄였어도 게스트 flush가 잦을 수 있어 간격을 둠; 시험: mtime을 복원하고 중간 구간만 바꾼 기준을 1.2초 뒤 flush가 ESTALE로 잡음). (3) 고정 `.new`는 수명주기 잠금 안에서만 쓰므로 동시 생성 불가. (4) 디렉터리 fsync 실패는 create가 `1`("제자리에 있으나 디렉터리 항목 내구성 미확인")로 반환. (5) 지문 계산은 상태코드와 값을 분리(읽기 실패 시 EIO). (6) magic을 `HVCOWv02`로 올리고 v01은 EINVAL(시험함, 배포된 적 없음). (9) `vm.c`에 `close_disks()`를 두고 AUX 열기·JIT·보드 생성·ROM 읽기 실패 경로에서 호출(호스트 시험 불가, 코드 검토와 문법 검사만).
- **변경 방지(협력적)**: 열린 COW 디스크는 기준에 공유 `flock`을 잡고, `hv_disk_open`의 쓰기 가능 열기는 배타 잠금을 시도했다가 바로 놓는 탐침으로 충돌 시 `EWOULDBLOCK`으로 거부(같은 프로세스의 일반 이중 열기에는 영향 없음). 시험: COW 실행 중 기준의 쓰기 가능 열기 거부·읽기 전용 허용·닫으면 다시 허용. **이것은 우리 코드 경로끼리의 협력적 잠금**이고 다른 앱·셸·Java의 삭제는 막지 못한다. 앱 차원 보호(기준 부팅·삭제·복원 금지)는 아직 없다.
- **같은 페이지 읽기·쓰기 비교(검토 요청 반영)**: 4 KiB 한 페이지를 쓰는 동안 읽는 시험을 raw 경로와 COW 경로에서 각각 600 ms 측정(`INFO`, 단언 아님). 일반 실행: raw 찢어짐 45,902/209,780회, COW 19,781/221,619회. TSan: raw 4,220/16,172, COW 129/12,177. ASan: raw 12,501/46,357, COW 9,889/44,851. → **raw 경로가 같은(더 높은) 비율로 찢어진다**. 호스트 파일시스템(tmpfs)이 읽기에 잠금을 걸지 않기 때문이며 COW 계층이 새로 만든 문제가 아니다. 그래도 게스트가 겹치는 I/O를 하는 경우를 막는 추가 잠금은 만들지 않았다(이전 가정을 사실로 승격하지 않고 측정만 기록; 다른 파일시스템 f2fs/ext4에서는 미측정).
- **실제 ENOSPC(`tools/disk-cow-enospc-test.sh`, 1 MiB tmpfs, CI는 mount 불가 시 실패)**: 블록 쓰기가 ENOSPC로 실패 → `write_failed` 집계, 실패 블록은 쓴 것으로 표시되지 않고 기준값으로 읽힘, 실패 전 블록은 모두 읽힘. **가득 찬 상태의 flush는 실패로 보고**(이번 실행), 공간을 돌려주면 다음 flush 성공, 재열기 후 실패 전 블록 전부 유지. **fsync 실패 주입, 전원 차단은 시험하지 못했다.**
- **시험**: `tools/disk-cow-test.sh` 87건 × 일반/ASan+UBSan/TSan 안정, ENOSPC 8건. 기존 disk-stats·g7-nvram·JNI C 검사 유지 확인은 다음 커밋 후.
- **여전히 하지 않은 것**: 네이티브 runner 인자와 복제본 검증, `G7Clone`·`G7CloneBoot`·UI, 앱 차원의 기준(001·004) 보호, `g7_bootenv.h` 논리 읽기, AUX 독립 복사·초기화, 기기 측정. 검토가 제안한 "추가 호스트 시험 중단, 통합 APK 우선"을 따라 다음 단계는 실행 경로 연결이다.

## 182. 검토(aea9f41 재검토) 대조 + COW 네이티브 runner 연결
- **엔진 CI(aea9f41)**: Android engine build·IPA 모두 success. (ENOSPC 단계가 러너에서 mount되어 통과했음을 의미 — 단계가 mount 불가 시 실패하도록 넣어 두었으므로 성공 = 실제 실행.)
- **지적 대조**: `LOCK_EX` 직후 `LOCK_UN`(탐침)은 **COW가 먼저 실행된 경우만 막고, raw 쓰기 열기가 먼저 실행된 뒤 COW가 시작하는 경우는 막지 못한다** — 맞음(소스 확인). 수정: 쓰기 가능 `hv_disk_open`은 배타 flock을 **디스크가 열려 있는 동안 유지**하고, COW는 기준에 공유 flock을 유지 → 어느 순서든 충돌(시험: raw 먼저→COW 거부, COW 먼저→raw 거부, 닫으면 해제, 같은 기준에 overlay 둘은 공존). 부작용 점검: 쓰기로 같은 파일을 동시에 두 번 여는 기존 경로가 있는지 조사 — `vm.c`(디스크·AUX는 서로 다른 파일), 시험들(순차 열기)만 확인. `test_aux_persist`·`g7-nvram`·`disk-stats`·`g7-preflight` 통과. 아키텍처 의존 시험(`test_install_g0`, `test_devices`, `test_c1vm`)은 이 호스트에서 돌리지 못했고 CI(arm64)에서만 확인된다.
- **구현**: (1) `hv_cow_open_fds/hv_disk_open_cow_fds`: 이미 검사된 fd(기준 읽기 전용, overlay 읽기·쓰기, 잠금 파일)를 소유권째 받는다(경로 열기는 이를 부르는 래퍼). (2) `host/cow_clone.h`: COW 복제본 폴더 검증. 폴더는 `<vm폴더>/clones/clone-NNN`, 파일은 `macos_aux.img`(독립 AUX)·`macos_disk.cow`·`macos_disk.cow.lock`·`cow_state.txt`만 허용(그 밖의 파일은 거부), 모두 평범한 단일 링크 파일(원본 쌍의 inode 아님), `cow_state.txt`는 정확히 5줄(`state=cow_clone_complete`, `base=clone-MMM`, `base_disk_bytes`, `aux_bytes`, 이 ECID의 `ecid_tag`). 기준은 **기존 `hv_clone_open`으로 그대로 검증·열기**(마커·ECID·원본과 다른 inode) → 기준 폴더가 잠기므로 이 COW 복제본이 도는 동안 기준을 일반 부팅할 수 없고 두 번째 COW 실행도 기준 때문에 거부된다(**기준당 한 번에 한 runner**: 같은 기준의 COW 시험 환경을 동시에 둘 돌리는 것은 아직 안 됨). (3) runner `--cow-clone-dir`(`--clone-dir`·`--direct`와 배타, `--boot-env-export`는 아직 거부), `HvVmConfig.overlay_fds_valid/overlay_base_fd/overlay_fd/overlay_lock_fd` → `vm.c`가 dup한 fd로 연다(runner의 fd는 그대로). 종료 때 cow 쪽을 닫는다.
- **시험(호스트)**: `tools/cow-clone-test.sh`(30건, 일반·ASan+UBSan): 정상 수락, 같은 COW 복제본 두 번째 runner 거부, **COW 실행 중 기준의 일반 부팅 거부**, 같은 기준의 둘째 COW 거부, vm.c와 같은 dup한 fd로 디스크 열기·쓰기·병합 읽기, **기준 복제본의 디스크·AUX 해시 불변**, 실행 중 raw 쓰기 열기 거부, 종료 후 기준 재부팅 가능, 초기화(overlay 재생성)·실행 중 초기화 거부, 거부 사례(다른 ECID, 기준 크기·AUX 크기 불일치, 없는 기준, 자기 자신이 기준, 경로 포함 이름, 낯선 파일, overlay 없음, 완료 아님, overlay가 심볼릭 링크, 원본 AUX와 같은 파일, 상대 경로, ECID 없음, 일반 복제본).
- **한계/미확인**: 이 runner 변경은 이 호스트에서 문법 검사(gcc/clang 경고 포함)만 했고 **runner 전체를 실제로 시동하지는 않았다**(arm64·Vulkan 필요). `--cow-clone-dir`로 게스트가 부팅되는지는 기기에서만 확인된다. 부팅환경 내보내기는 COW에서 아직 거부.
- **남은 연결(다음 단계, Java·UI)**: (a) `G7Clone`: 기존 clone-001/004를 **복사 없이** 기준으로 지정해 COW 복제본 폴더 생성(AUX 약 32 MiB 복사 + `hv_cow_create` 상당의 빈 overlay + `cow_state.txt`) — overlay 생성은 Java가 못 하므로 runner에 `--cow-create`류 모드를 두거나 헤더 형식을 Java가 쓰는 방안 중 선택 필요; (b) 초기화: overlay 재생성 + AUX 기준 복사; (c) 앱의 기준 복제본 일반 부팅·삭제 금지(목록에서 "기준" 표시, 의존 COW 복제본이 있으면 삭제 거부); (d) UI(실행/초기화 후 실행/실제 사용량); (e) `g7_bootenv.h` 논리 읽기.

## 183. 검토(42b8db2) 대조 + COW 복제본 생성·초기화·삭제·부팅 목록의 Java·UI 연결
- **CI(42b8db2)**: Android engine build 성공. IPA 실행은 `cancelled`(실패가 아니라 취소; 단계 기록 없음)로 확인되어 이 변경과 함께 다시 확인한다.
- **지적 대조**: (1) 기존 삭제 기능은 이미 있다(`G7Storage.deleteClone`, 한 번에 하나, 실제 할당량 표시, 확인 대화상자, 실행 중 거부) — **맞음**, 신규 메뉴를 만들지 않고 확장했다. (2) 의존 COW 확인이 없어 001을 참조하는 COW가 있어도 기준을 지울 수 있었다 — **맞음**. (3) COW 보호 경로에서 잠금 실패가 `EWOULDBLOCK`이 아니면 통과한다 — **맞음**(`disk_cow.c` 열기 3곳): 이제 어떤 잠금 오류든 열기를 거부한다. 기존 raw `hv_disk_open`의 관대함은 호환을 위해 그대로 둔다. (4) 생성을 Java가 헤더로 쓰지 말고 네이티브로 — 수용: runner 관리 모드.
- **C(host/cow_clone.h, runner)**: `hv_cowclone_make(ecid_dir, ecid, name, base, reset)`: 기준은 기존 `hv_clone_open`(검증, 폴더 잠금: 실행 중 기준은 거부), 새 폴더 mkdir→잠금→AUX를 `.new`로 복사·fsync·rename→`hv_cow_create`(빈 overlay)→`cow_state.txt`를 마지막에(.new, fsync, rename, 폴더 fsync). 만들기 실패는 이 호출이 만든 것만 지우고 폴더도 지운다. 초기화는 폴더 잠금 후 표식을 `cow_reset_in_progress`로 바꿔(이 순간부터 실행 불가) AUX 복원, overlay를 force로 재생성, 마지막에 `cow_clone_complete`. 중단되면 진행 중 표식이 남아 실행은 거부되고 초기화를 다시 하면 고쳐진다. runner 인자 `--cow-make NAME --cow-base BASE` / `--cow-reset NAME`(+ `--ecid-dir`만; 기계·ROM·공유 메모리 없음).
- **Java**: `G7CowClone`(만들기/초기화: START_LOCK 안에서 격리 gate·라이브 실행·부팅/복제·runner 상태·번들 확인, 여유 공간 512 MiB, 다음 번호, runner 시작·120초 제한, 출력의 `RESULT: OK`가 있어야 성공, 목록·검증), `G7Storage`: COW 폴더 판별·`cowBase`·`cowDependents`(읽을 수 없는 COW 표식은 모든 기준에 의존하는 것으로 보아 fail-closed), 삭제는 의존 COW가 있는 기준을 거부하고 COW 삭제 때 `cow_state.txt`를 맨 먼저 지운다(그 순간부터 복제본이 아님), 목록에 종류(희소/COW/기준) 표시. `G7CloneBoot`: COW 폴더는 `--cow-clone-dir`로 시작(`G7CowClone.validate`), 의존 COW가 있는 기준의 **일반 부팅은 거부**, COW의 부팅 환경 내보내기는 거부(미구현), 부팅 목록 `listBootable`(복사 원본 목록 `listValid`는 그대로), `describeAll`에 COW 표시. UI: "COW 복제본 만들기"(기준 선택, 디스크 복사 없음 안내), "COW 복제본 초기화", 삭제 목록에 종류 표시와 삭제 불가 사유.
- **시험(호스트)**: `tools/cow-clone-test.sh` 47건 × 일반/ASan+UBSan(만들기: 디스크 이미지 없음·정확히 4파일·열림·쓰기, 실행 중 초기화 거부, 존재하는 이름·잘못된 기준 거부와 실패 시 폴더 없음, 초기화 후 AUX 복원·기준 읽기, 중단된 초기화 거부→재초기화로 복구, 기준 해시 불변), `tests/java/G7CowCloneTest.java`(가짜 프로세스: 만들기·실패·RESULT 없는 exit 0 거부·게이트 4종·공간 부족·번들 없음·COW 기준 금지, 초기화, 검증 5종, 부팅 인자 `--cow-clone-dir`, 기준 일반 부팅 거부, 내보내기 거부), `G7ExecStorageTest`에 COW 삭제 8건. `tools/disk-cow-test.sh` 91건 × 3모드, `tools/g7-exec-launcher-test.sh` 전체, 소스 규칙, 플랫폼 호환 게이트 통과. Java는 스텁 모드 컴파일(Android API 사용은 CI APK 빌드에서 확인).
- **한계/미확인**: runner를 이 호스트에서 시동하지 못했다(문법·경고만 확인). COW 만들기·초기화·부팅은 **기기에서 실행된 적이 없다**. `hv_cowclone_make`는 Linux 호스트 시험만이고 Android f2fs/ext4의 flock·`/proc/self/fd` 동작은 기기 확인 전이다. UI 흐름(대화상자·버튼 활성화)은 컴파일만 했다. `G7CowClone`은 `ProcessBuilder`를 하나 더 가진다(소스 규칙은 통과하지만 "프로세스 생성 지점" 원칙의 예외라 CI 규칙과 함께 점검해야 한다). 부팅 환경 내보내기의 COW 논리 읽기, 실제 저장공간 측정, S26 정상 디스크 화면 재현은 남았다.
- **정정(183 후속, 같은 날)**: IPA 외에 APK 빌드(3c822f4)가 실제로 **실패**했다. 원인: `tools/check-runner-vm-clone-lagfx-safe.sh`·`check-runner-vm-clone-safe.sh`가 부팅 runner의 허용 옵션 목록을 고정하고, 또 "runner·`clone_dir.h`는 파일을 만들거나 이름을 바꾸거나 지우지 않는다"를 정적으로 보장한다. 앞서 runner에 넣은 `--cow-make/--cow-reset` 관리 모드는 이 보장의 취지를 깬다. **관리 기능을 부팅 runner에서 떼어 별도 프로그램 `host/cow_tool.c`(`libg7cowtool.so`)로 옮겼다**(`hv_cowclone_make`는 `host/cow_make.h`, 부팅 runner는 이 헤더를 포함하지 않음). 부팅 runner는 `--cow-clone-dir`(읽기 전용 검증과 열기)만 남고 옵션 목록 검사는 `--cow-clone-dir` 하나만 추가했다. 새 도구는 `tools/check-cow-tool-safe.sh`(네트워크·프로세스 시작 심볼, 기계·복원 코드, ecid/경로 옵션, NEEDED, 아키텍처)로 검사하고 g7exec·g7lagfx 워크플로가 빌드·복사하며, `check-g7exec-apk.sh`는 실행 APK에 `libg7cowtool.so`가 있어야 통과하고 일반 APK에는 없어야 한다. 시험: `tools/cow-clone-test.sh`가 실제 `cow_tool` 바이너리를 만들어 `--make/--reset`, 사용 오류(종료 코드 2), 기준 해시 불변을 확인(56건 × 일반/ASan+UBSan). **교훈**: 이번 변경은 새 CI 정적 검사(runner 옵션 목록·파일 쓰기 금지)를 로컬에서 돌리지 않고 올렸다(그 검사는 arm64 바이너리가 필요해 로컬에서 못 돌린다). 앞으로 runner 소스 변경 때는 해당 검사 스크립트가 보는 문자열(옵션 목록, 금지 호출)을 먼저 `grep`으로 대조한다.

## 184. 검토(7861e6d COW 통합 APK) 대조와 보완 3건
- **확인**: 7861e6d APK 빌드 성공(run 46634978461, 아티팩트 ZIP은 검토가 SHA-256 9439cf90…으로 보고). **APK 파일 자체의 SHA-256은 CI 요약에 이미 있다: 1aaca73d8a9a45763b922c20f8e48a4b38006e0f4f6002bf79dc8c4974a54277**(서명 인증서 SHA-256 eb9cad5e…). 이 세션은 아티팩트 내려받기가 프록시에서 막혀 파일을 직접 해시하지 못했고, 이 값은 CI 로그에서 읽은 것이다. IPA 실행은 새 푸시에 밀려 취소(실패 아님)됨.
- **지적 대조**: (1) 기준 복제본 보호가 읽기 전용 부팅 환경 내보내기까지 막는다 — **맞음**(`exportNow` 예외가 없었다): 내보내기는 기계를 만들지 않고 디스크를 쓰기로 열지 않으므로 허용. (2) 512 MiB 검사가 AUX 복사를 따로 보지 않는다 — **맞음**: 필요 공간 = AUX×2(복사본과 rename 전 임시본) + 512 MiB. (3) 120초 후 강제 종료만 하고 종료를 확인하지 않는다 — **맞음**: `destroyForcibly` 뒤 10초 대기로 종료 확인, 끝나지 않으면 `hasLive()`가 만들기·초기화·삭제를 막는다.
- **시험**: `G7CowCloneTest`에 기준의 읽기 전용 내보내기 허용, 공간(AUX 한 개분 부족 거부/두 개분 충분 허용), 종료되는 도구·끝나지 않는 도구·끝난 뒤 재허용 6건 추가. 전체 Java 시험·소스 규칙 통과.
- **하지 않은 것**: COW 논리 디스크 기반 부팅 환경 내보내기(런타임이 COW를 읽어 export하는 부분), COW 복제본별 overlay 사용량 표시, 기기 실행.

## 185. 검토(30c6e6e) 대조 — 공통 실행 검사·초기화 공간 검사
- **지적 대조**: (1) `G7CowClone.hasLive()`가 삭제·만들기·초기화에서만 보인다 — **맞음**. 시작·복제·삭제·만들기가 모두 쓰는 공통 검사 `G7ExecLauncher.hasLiveRun()`에 포함시켜 모든 경로가 한 곳에서 막힌다. (2) 초기화에는 공간 검사가 없다 — **맞음**: 기준 AUX×2+512 MiB를 같은 식으로 검사. (3) "rename은 파일을 다시 복사하지 않으므로 AUX×2가 필수는 아니다" — **맞음**: 정정한다. AUX×2는 rename 때문이 아니라 임시 파일(`.new`)이 기존 파일과 같은 시점에 존재하기 때문에 잡은 **보수적 여유**이며, 생성 때는 기존 AUX가 없어 실제 최대 필요량은 AUX 1개분+메타데이터다(초기화는 기존 AUX와 `.new`가 동시에 존재하므로 2개분이 실제로 필요).
- **시험**: 초기화 공간 거부/허용, 끝나지 않는 도구를 공통 검사가 보고, 그동안 부팅 시작 거부, 종료 후 재허용(`G7CowCloneTest`). Java 전체 시험·소스 규칙 통과.
- **COW 재설계는 하지 않는다**: 이후는 S26 결과로만 수정한다. 004 화면 깨짐은 COW로 해결되지 않는다(COW는 저장공간·상태 보존이며 그래픽 수정이 아니다) — #36·#20·#18·#2를 병행해야 한다.

## 186. 검토(004 ZIP 직접 분석 + 단계별 원본 프레임 캡처 요청) 대조 — Henge 쪽 구현
- **기존 계측 조사(소스)**: `libapplegfx-vulkan`의 `LAGFX_GPU_READBACK`(src/vulkan/gpu_readback.c)는 **A(GPU 이미지)·B(write-back staging)·C(게스트 페이지)를 같은 swap에서 비교하되 해시·픽셀 수만 로그에 남기고 원본 바이트는 저장하지 않는다**(자체 sync 비용 계측 있음). Henge는 PVG 표면을 `hv_pvg_lite_live_surface_bgra`로 읽어 `g7_frame_pvg_surface_*.png`(변환 후 BGRA)만 저장한다. 즉 **변환 전 RGBA16Float 원본·swap/mapping 식별·공유 프레임과의 동일성 검증은 어디에도 없었다**(요청 내용과 일치).
- **구현(Henge, 기본 꺼짐 `--frame-capture-dir`, 기억 안 함)**: ① `devices/pvg_lite.c: hv_pvg_lite_capture` — 장치 잠금 한 번 안에서 표면 원본(RGhA 8 B/px 또는 BGRA)과 swap 번호·mapping id·fourcc·크기·게스트 row pitch·페이지 목록 개수/첫·끝 페이지/해시(표면 세대)를 함께 읽고, 변환은 잠금 해제 후(기존 live 경로와 동일 방식). ② `host/frame_capture.h`(헤더 전용): SHA-256, 트리거 판정(최초 PVG 출력 / 경로·해상도 전환 / 32×18 격자 휘도 25% 이상 변화, 자동 간 최소 3 s), 한도(8세트·400 MiB, 자동은 6세트까지만 써서 수동 2세트를 남김, 쓰기 전 검사), `set-NNN/` 기록(meta.txt는 마지막에 써서 meta 없는 폴더=미완성, 실패 시 만든 것만 삭제). ③ 러너: 250 ms마다 공유 프레임(D)을 보고 트리거 시 C를 다시 읽어 **D와 C의 BGRA가 같은지 비교(`same_frame_C_vs_D=yes/NO`, 최대 4회 재시도)**, boot_args 프레임버퍼 복사, 세트 기록; stdin 낱말 `capture`가 수동 요청; `FRAME-CAPTURE`·`FRAME-CAPTURE-COST` 로그. 러너 자체에는 파일 생성 호출이 없다(헤더 함수 호출, screen_history와 같은 방식). ④ 앱: 진단 체크박스, "지금 단계별 프레임 캡처" 버튼, 로그 내보내기 ZIP의 `frame_capture/set-NNN/` 포함(미완성 세트·이름 규칙 밖 파일·`g7_frame_capture*` 밖 폴더는 제외), export-info에 `frame_capture=` 줄.
- **A·B는 이번에 만들지 않았다**: `gpu_render.raw`, `guest_surface.raw`는 meta.txt에 `not collected`로 기록된다. 이유: 두 단계는 `libapplegfx-vulkan`의 readback·write-back 경로(다른 저장소)에서만 읽을 수 있다. 다음 작업으로 `LAGFX_GPU_READBACK` 표본의 A·B 원본을 같은 swap/mapping id로 저장하는 변경을 해당 저장소에서 한다(기존 sync 비용 계측 재사용). **D의 Android Bitmap 단계**도 이번에는 러너 쪽 공유 프레임(앱이 Bitmap으로 만드는 입력)까지만이며, 앱이 실제 그리는 Bitmap 저장은 미구현이다.
- **한계 정직 기록**: 스캔아웃 필터가 켜진 실행에서는 D가 C와 달라 `same_frame=NO`가 나올 수 있다(필터가 적용된 사본이기 때문, 이 자체가 정보). 표본은 250 ms 간격이라 그 사이의 swap은 놓칠 수 있다. 비용(읽기·변환·쓰기 ms)은 로그에 남지만 **기기에서 측정한 적 없다**. 완료 기준은 "저장 기능"이 아니라 화면 정상 출력이며 #36·#40은 계속 열려 있다.
- **시험(호스트)**: `tools/frame-capture-test.sh`(SHA-256 표준 벡터 4종, 트리거, 한도, 세트 쓰기, 실패 시 세트 미집계; ASan+UBSan), `tools/pvg-test.sh`에 `hv_pvg_lite_capture` 6건(원본 바이트, 변환 일치, 세트 식별, 누락 페이지 실패, 작은 버퍼) 255건 통과(일반·ASan), `G7ExecDumpExportTest` 5건 추가, 러너 3종 옵션 목록 갱신, 구문 검사(vm.c·pvg_lite.c·러너). CI 편입(android-engine.yml). 러너 전체 시동·기기 실행은 하지 않았다.
- **분석 쪽 병행(요청 7·8·11)**: 004 로그 전체를 이번 턴에 다시 분석하지 않았다. 다음 턴 작업으로 #20(541)·#18·#2를 기존 캡처 범위에서 분석한다. 같은 그래픽 코드로 004 시험 반복은 요구하지 않는다: 새 APK(캡처 포함)로 한 번의 004 시험이 필요하다.

## 187. 새 Y700(TB320FC, Adreno 730, 시스템 Qualcomm 드라이버) 001 로그 분석 — #2 -13의 원인 후보 좁힘
- **이 로그의 출처**: `run_henge_commit=02ee934`(원장 84 시기 빌드; COW·캡처 빌드가 아님), clone-001, Henge GPU 덤프 OFF, 옵션 `wb_verify` 강제 ON. 화면 이력·프레임 캡처 자료는 ZIP에 없다(해당 기능이 없는 빌드). 따라서 이 실행으로 **화면 픽셀 자체는 분석할 수 없고**, 로그만 분석했다.
- **화면 출처 타임라인(VM 로그)**: boot_args 프레임버퍼 640×1136 t=2.0 s부터 사용 → t=47.0 s PVG 표면 1920×1080 읽기·non-black → t=52.0 s `pvg_surface_black`. 이후 PVG 표면 프레임 1229장이 게시되었으나 로그에는 black 이후 non-black 재전환이 없다(= 화면은 검거나 이전 상태 유지로 추정, 픽셀은 미확인). GPU 명령 마지막 수신 +119.9 s, 간격 30.2 s, swaps=158, 180 s 시간 제한으로 종료(VM 종료·디스크 flush 성공).
- **draw 완료율(#40)**: draws=5990, ok=1415(23.6%), `no_pipeline`=4575(76.4%), 모두 `vk_build_or_bind`, unbound=0, other=0. (진단 표의 distinct 128/128 포화, table_overflow 3809건 → 개별 PSO 분포는 일부만 보인다.)
- **#2 -13 직접 증거**: `vkCreateGraphicsPipelines -13(VK_ERROR_UNKNOWN)` 13건, 서로 다른 (vs,fs) 쌍 6개. ① vs e8bd…(7604 B)+fs a135…(412,340 B, 21,650 instr, 723 블록): `pipeline-matrix` M11a(진짜 vs + 스텁 fs) **BUILT** → vs 단독은 정상, fs(거대 UberShader) 또는 조합이 원인 후보. ② **vs bff4…(1,628 B) + 서로 다른 작은 fs 5종(1.3~3.6 KB)이 모두 실패** — 이 쌍의 M11a(진짜 vs+스텁 fs)도 **FAIL**. 즉 작은 MVP 정점 셰이더 하나가 단독으로 -13을 일으키며, draw 실패 상위(pso61 외)와 일치한다. 로그에 SPIR-V 전체가 덤프되어 복원·`spirv-val`(1.3 환경 외에는 통과)·역어셈블했다.
- **bff4 vs 내용(복원)**: SPIR-V 1.4, Float16·GLSL.std.450, 입력 4개(loc0 float4, loc1·loc2 float2는 미사용, loc3 float4→`OpFConvert`로 half4), SSBO(4×float4)를 읽는 MVP 곱, `OpUndef`(vec4·struct{vec4,half4})와 `OpCompositeInsert/Extract` 사슬, half4→float4 되돌림 출력. 정점 입력 상태: 속성 4개 `loc0 R32G32B32A32 @0, loc1 R32G32 @16, loc2 R32G32 @24, loc3 R16G16B16A16 @32`, stride 48, 레거시 VkRenderPass. **반면 e8bd vs는 정점 속성이 0개(정점 가져오기)이며 vs 단독으로 BUILT** → 두 vs의 차이는 정점 입력 상태, half 사용, 집합체(OpUndef+Insert/Extract)다.
- **기존 행으로 배제된 것**: M2(SPIR-V 1.3), M4b(스테이지 플래그), M9g/h/j(OpUndef→Null), M12(Half4→Float4 속성), 모두 FAIL. 미배제: 정점 입력 상태 전체, 집합체/half 변환 사슬 자체, 파이프라인 상태 일반.
- **구현(libapplegfx-vulkan 1ab1238, pin 갱신)**: `pipeline-matrix` 행 **M15**(디코딩된 정점 속성을 버리고 반사 기반 tight-pack, BUILT면 "정점 입력 상태가 원인") 와 **M16**(스텁 vs + 스텁 fs = 상태만, FAIL이면 셰이더 없이도 실패 → 상태/레이아웃/렌더패스, BUILT면 셰이더 본문). lavapipe 시험 242건 통과(M16 BUILT 단언 추가). **Adreno에서의 결과는 아직 없다**: 다음 Y700 실행에서 `LAGFX_PIPELINE_MATRIX`가 켜진 채로 같은 쌍이 다시 실패해야 M15·M16 결과가 나온다.
- **다음 단계**: M15/M16 결과로 갈린다. (a) M15 BUILT → 정점 입력 상태 문제(속성 형식/오프셋/미사용 입력 처리)를 air2spirv·pipeline_build에서 수정. (b) M16 FAIL → 레이아웃·렌더패스·포맷. (c) 둘 다 FAIL이고 M16 BUILT → 셰이더 본문(half 사슬/집합체)을 scalarize하는 translator 변경. 거대 fs(412 KB)는 별개 과제(#1·#10·#11 계열 축소 변형)로 남는다.

## 188. 같은 Y700·같은 빌드(02ee934)·clone-001, Turnip(a8xx) 실행 로그 분석 — 시스템 드라이버 실행(187)과 대조
- **조건**: Lenovo TB320FC, `vk_driver=turnip-a8xx`(Turnip Adreno 725 표기, Vulkan 1.4.368, Mesa 27.0.0-devel), GPU 덤프 OFF, ZIP에는 로그 2개뿐(화면 이력·캡처 없음). 187의 시스템 드라이버 실행과 **드라이버만 다른 실험**이다(같은 기기·같은 이전 빌드).
- **결과 대조**: 시스템(Qualcomm) = 파이프라인 -13 13건, draw 5990 중 ok 1415, swap 158건 전부 GPU 해석, GPU 명령 +119.9 s까지. Turnip = **-13 0건**, 그러나 **draw 28,708 중 ok 21**, 나머지 28,687은 `other:no_target`, **swap 1,422건 전부 unresolved(mapping 0, 0x0)**, `op09`류 표면 해석이 한 번도 안 됨. 화면 출처: boot_args 2.0 s → PVG 표면 55.7 s read → 같은 시각 `pvg_surface_black`(이후 non-black 없음).
- **원인 사슬(로그에서 확인된 부분)**: Turnip에서 vs 7,628 B + **fs 255,412 B**(hash 09fbb7b8…) 파이프라인 한 개의 `vkCreateGraphicsPipelines`가 **24,533 ms**(성공, VkResult 0) → 이어서 그 파이프라인을 쓰는 제출이 fence를 bounded wait 안에 신호하지 못함(`g7-exec-fail-bundle`, "느린 게스트가 아님") → +54.5 s `VK_ERROR_DEVICE_LOST` → 이후 `vkQueueSubmit -4` **55,540건**, GPU 작업 전부 중단. 즉 Turnip의 문제는 컴파일 실패가 아니라 **거대 UberShader 실행 중 GPU 행(DEVICE_LOST)** 이며 이후 모든 draw가 무효가 된다(#1). swap unresolved 1,422건이 DEVICE_LOST 이후의 상태인지, 그 이전부터인지는 로그만으로 분리하지 못했다(op08 첫 수신 +54.5 s와 DEVICE_LOST가 같은 시각 → 후자로 보이나 미확정).
- **두 드라이버의 공통점**: 둘 다 **거대 fs(412 KB / 255 KB 계열 UberShader)** 가 문제의 중심에 있고(#10·#11 축소 변형의 근거), 시스템 드라이버는 추가로 **작은 MVP vs bff4(-13)** 때문에 76% draw를 잃는다(187). 화면은 두 경우 모두 PVG 표면 read 직후 black.
- **개발 방향 갱신**: (1) 시스템 드라이버: M15/M16 결과를 얻는 실행이 필요(새 pin 1ab1238 APK). (2) Turnip: 거대 fs 대신 축소 변형(#10 UberShader 축소, #11 fbfetch 제거)을 같은 쌍에 적용해 DEVICE_LOST가 사라지는지 보는 시험이 필요하며, 이는 기존 pipeline-repro/Android 독립 Draw 경로(#9)로 호스트 없이 기기에서만 가능하다. 새 기기 로그가 필요한 항목은 위 두 가지뿐이다.

189. **셰이더 본문 변형 M17–M21 구현(libapplegfx-vulkan 655e1e9, pin 갱신)** — 검토 의견의 P0 변형을 진단 행으로 추가했다. 구현·호스트 시험만 완료, **기기 미검증**.
- **M17** 반환 구조체 CompositeInsert/Extract 평탄화(Extract→CopyObject, 죽은 Undef·Insert 정리). **M18** = M17 + float→half→float FConvert 쌍을 OpQuantizeToF16으로(반올림·비정규수는 구현 정의 → 진단 전용) + Float16 타입/capability 제거. **M19** 미사용 Undef·상수·타입·StorageBuffer/Uniform 변수(+Decorate/Name/EntryPoint 인터페이스) 연쇄 제거 + 미사용 capability(Int8/16/Float16/Int64) 제거(사용 코드 불변). **M20** FMul(x, splat Shuffle) → OpVectorTimesScalar. **M21** = 전부.
- 각 행은 패턴이 없으면 n/a(가짜 BUILT 없음). VS·FS 각각 적용 여부가 note에 분리 표시. 이미 실패한 변형(SPIR-V 1.3, stage flag, Undef→Null, Half4→Float4, 실 VS+stub FS)은 반복하지 않았고 기존 행 그대로. GPU 이름 분기 없음(진단 행은 LAGFX_PIPELINE_MATRIX 켰을 때만).
- 호스트: bff4 MVP vs 픽스처로 단위 시험 `spv-body-variants-unit`(spirv-val vulkan1.1spv1.4 통과, 체인 적용 후 구조체·half·Float16 capability 없음, 재적용 0건), matrix 시험에 M17–M21 보고 확인, meson 전체 243 OK / 0 FAIL / 2 skip. 미확인: 의미 동일성(좌표·색·반올림)은 lavapipe 렌더 비교가 아직 없어 **검증 안 됨**(M18 한정 반올림 차이 가능).
- 기기 시험 필요: Y700 시스템 드라이버, clone-001, LAGFX_PIPELINE_MATRIX 켜고 M15/M16/M17–M21 결과(특히 M17 단독 vs M18 vs M16)를 받아야 -13 원인이 구조체/half/SSBO/상태 중 무엇인지 갈린다.

190. **M17–M21 검토 반영(libapplegfx-vulkan b2f111b, pin 갱신)** — 소스 검토 지적을 코드로 확인해 수정했다(구현·호스트 시험만, 기기 미검증).
- **M18**: 지적대로 "원래 타입으로 복귀"만 검사했다. 이제 결과 float 폭 32 → 중간 폭 16 → 같은 레인 수일 때만 QuantizeToF16으로 바꾼다. 음성 시험(f32→f64→f32, 역방향 f16→f32→f16)이 건드려지지 않음을 확인.
- **M20**: 지적대로 항상 첫 벡터에서 추출했다. 이제 인덱스 ≥ 첫 벡터 레인 수면 두 번째 벡터에서 (c−n1)을 추출하고 범위·성분 타입을 검사한다. 시험: 4+4의 5→두번째[1], 첫번째[2], 2+4의 3→두번째[1].
- **M19**: 지적 일부는 사실이었다. 리터럴을 ID로 센 결과가 실제 시험에서 나타났다(OpTypeVector의 레인 수 4가 %4를 살려 둠 → SSBO가 안 지워짐). 주요 opcode의 리터럴 위치를 구분하도록 고쳤고, 목록에 없는 opcode는 계속 보수적(과대 계수=코드 유지)이다. EntryPoint 인터페이스 1024 초과는 조용한 절단 대신 실패로 처리. Decoration ID형(332/5632/5633) 대상 정리 추가, 데코레이션 그룹이 있으면 전역 제거를 하지 않는다. DCE 반복 32회 제한은 유지(고정점 도달 못 하면 남을 뿐 잘못 지우지 않음).
- **분리 행 추가**: M17v/f, M18v/f, M19v/f, M21v/f(VS만·FS만), M18b(FConvert 변환만, Float16 타입·capability는 유지) → 성공 행이 나오면 VS/FS, FConvert/capability가 분리된다.
- **시험**: 실제 FS 87ecc059(1272 B)는 이 환경에 파일이 없다(export에는 해시·로그만, pipefail 번들 미포함) → 같은 특징(미사용 8비트 SSBO + Float16 왕복 + Int8/8·16비트 저장 capability, SPIR-V 1.4 인터페이스)을 spirv-as로 만든 합성 FS로 대체. 실제 파일 시험은 번들 확보 후 필요. ASan/UBSan 통과, meson 243 OK/0 FAIL/2 skip. CI(ci.yml)에 LAGFX_REQUIRE_SPIRV_VAL=1을 추가해 spirv-val 부재 시 실패.
- **미수행**: lavapipe 렌더 비교(좌표·색), pipefail 번들 ZIP 포함. M18은 반올림·비정규수 차이 가능성 때문에 계속 진단 전용.

191. **실제 FS 복원 + SPIRV-Tools 비교 + M22(libapplegfx-vulkan e55a869, pin 갱신)** — 리뷰 두 건("로그에서 FS 복원 가능", "SPIRV-Tools 재사용")을 확인하고 반영했다(호스트 시험만, 기기 미검증).
- **실제 FS 복원**: 지난 보고에서 "FS 파일 없음"이라 한 것은 export에 pipefail 번들이 없다는 뜻이었으나, 로그의 `pipeline-build-fail-spv` 줄(fs 10줄, vs 13줄)이 모듈 전체를 담고 있어 복원 가능했다(정정). 복원 FS 1272 B, SHA-256 3f3bb551…503d9f(리뷰 값과 일치), VS는 기존 bff4와 바이트 동일, 둘 다 spirv-val(vulkan1.1spv1.4) 통과. 합성 FS 대신 실제 FS를 단위 시험 고정 데이터로 사용(합성 FS는 경계 시험용으로 유지).
- **실제 FS 결과**: FS는 SSBO(Binding 16, 8/16비트 멤버)가 entry-point 인터페이스에만 이름이 있을 뿐 함수에서 쓰이지 않는다. M17–M21 체인 적용 결과 318 → 106워드, capability 5 → 1(Shader만), 구조체 3 → 0, SSBO 제거, FConvert 쌍 → OpQuantizeToF16 1, spirv-val 통과. 같은 모듈에 spirv-opt(simplify + aggressive DCE + dead const/variables/members)와 -O를 적용하면 318 → 301워드이고 capability 5·SSBO가 그대로다(인터페이스 목록 참조를 사용으로 취급, FConvert 쌍도 유지). 즉 이 모듈에서는 spirv-opt가 대체재가 되지 못한다. (VS bff4: 원본 407 → 체인 349워드·capability 2→1·FConvert 0·구조체 1; spirv-opt 373워드.)
- **SPIRV-Tools 재사용 판단**: 호스트에서는 교차 검증용 기준값으로 사용(tools/spv-compare.sh). 기기 안 in-process 경로는 SPIRV-Tools를 링크하지 않는다(Android 빌드에 spirv-opt가 없고, 위 결과처럼 FP16 왕복·인터페이스-전용 SSBO를 처리하지 못함). 기기에서 어떤 변형이 -13을 바꾸는지 확인된 뒤에 필요한 패스만 정책으로 승격한다. 변형 의미(FP16 보존)가 필요한 부분은 직접 구현 유지.
- **M22(신규)**: 리뷰 지적대로 VS는 Location 1·2 입력을 선언하고 읽지 않는다(Location 0·3만 사용). 읽히지 않는 Location Input 변수를 셰이더·entry-point 인터페이스에서 제거하는 행 M22, 거기에 디코딩된 vertex attribute 제거(M15 방식)를 더한 M22n. 파이프라인 쪽 attribute는 셰이더가 쓰지 않아도 합법이라 그대로 둔다.
- **분류 정정 반영**: 636d180b는 필수 GPU 기능 부재가 아니라 변환 코드/파이프라인 구성과 Qualcomm 컴파일러 호환성 문제로 분류(모듈은 accepted, 실패는 vkCreateGraphicsPipelines -13). Compute 204건·541 mapped texture 160건은 셰이더 변형으로 해결되지 않는 별도 구현 항목(#18·#20)으로 유지.
- 미수행: lavapipe 렌더 비교, 드라이버 id/버전 기반 정책 구조(vkd3d-proton식 quirk) — 기기에서 성공 변형이 나온 뒤에 설계.

192. **외부 오픈소스 조사(읽기 전용) + 실제 모듈 7종 시험(libapplegfx-vulkan 4f1640d, pin 갱신)** — 코드 변경은 시험·픽스처뿐, 과제 완료 처리 없음. 확인한 것과 못 읽은 것을 구분한다.
- **metal2vulkan REFUSALS.md 직접 확인**: 변환기 장치 프로파일 하한 1.2(`device/derive.rs from_queries`, `ash_interop/query.rs`), 런타임은 apiVersion 1.3 미만 거부(`metal2vulkan-runtime/src/floor.rs decide`). README는 "런타임 1.2"라 적어 두 문서가 어긋난다 → REFUSALS의 1.3이 더 구체적이므로 정정 수용. `shaderInt64` 없는 장치는 64비트 정수 산술을 **거부**(`lower/arith/legal.rs check_scalar`)하며 대체 구현 언급 없음(Y700은 shaderInt64 없음). Framebuffer Fetch: 자기 attachment를 읽은 뒤 계산값을 쓰는 형태는 거부(`lower/fragment/fetch.rs computed_write_refused/plan_sample`), WindowServer/RenderBox의 RGB10A8_2P_XR10 attachment fetch 사례 기록. Raster Order Group: FragmentShaderPixelInterlock 없으면 거부, "어느 장치에서도 구현 안 됨"(`lower/fragment/rog.rs mode`). Subgroup: `device/subgroup.rs subgroup_tier`, `lower/simd/mod.rs finish` — 32 불가 시 거부, **64/128 분할은 REFUSALS에 언급 없음**(앞선 검토 문서의 "64/128을 32로 분할" 주장은 이 문서로는 확인되지 않음). FP16: REFUSALS에 없음. FAST-PATHS.md에는 half 변환·반올림을 기본 장치 변환(`half_rounding = Native`)으로 두고 정확 모드 스위치를 제공(행 6–10), 구조체/집합체 평탄화 언급 없음. Qualcomm/Adreno 언급 없음. 다중 평면 surface는 DRM 4평면 제한(`runtime/src/surface.rs`), MSAA resolve는 REFUSALS에 없음.
- **미확인**: METAL-COVERAGE.md 본문(페이지 크롤 결과에 본문 없음), 검증 crate 소스, 소스 `.rs` 파일들, 다른 REFUSALS 구간(페이지 100000/181358자까지만 읽음). 검증 체계: README의 "Not published"는 패키지 미배포이며 비공개 corpus와 구분해야 한다는 지적을 수용하나, 검증 코드 자체는 아직 열어 보지 못했다.
- **reims-vgpu README**: PVG 프레임워크를 대체하되 "계약은 문서화된 wire 프로토콜이 아니라 게스트 드라이버가 관찰하는 동작", arm64는 게스트 드라이버 설치 불필요, x86-64는 ReimsVgpu.kext, Linux/Vulkan(RTX 5080)·Apple silicon/Metal 시험. Compute·VBL·Swap은 README에 없음(구현 부재의 증거는 아님, `crates` 미조사). 라이선스 GPL-2.0-or-later OR LGPL-3.0-or-later.
- **ANGLE vk_renderer.cpp**(페이지 offset 270000 이후 구간): `supportsShaderFloat16`/`supports16BitUniformAndStorageBuffer`는 `&& !isSamsung`일 뿐 **Qualcomm에는 FP16 제한이 없다**(Samsung GPU 한정 → Adreno 730에 적용할 근거 없음, 앞선 검토의 판단과 일치). Qualcomm 독점 드라이버 조건: `preferDynamicRendering` = !(<512.801.0), imageless framebuffer 버그 = <512.806.0, `supportsTileMemoryHeap` = !(<512.875.0), `preferPrecomputedVertexTransform` = isQualcommProprietary, `cachePipelineBinariesForLinkedPipelines`·`preferGlobalPipelineCache` = isQualcommProprietary. `preferDrawClearOverVkCmdClearAttachments`의 조건식은 이번에 읽은 구간에서 직접 확인하지 못했다(검토 문서의 512.762.12는 미검증 인용).
- **Y700 드라이버 버전**: 로그 `driverVersion=0x80267060`(Adreno 730, api 1.1.128, driver build 700cfb7ebe, 2025-02-14). Qualcomm의 10/10/12비트 포장으로 해석하면 512.615.96(내 해석이며 ANGLE 파서로 확인하지 않음). 그렇다면 위 임계값(512.801/806/875)보다 모두 낮은 구형 드라이버라 Dynamic Rendering·Local Read 부재와 방향이 일치한다. LAGFX는 imageless framebuffer를 쓰지 않는다(src 검색 0건).
- **실제 모듈 시험**: 같은 로그에서 모듈 7종 전체를 복원(fs 5, vs 2; 큰 UberShader fs a1354/a08c83bf는 **로그에 덤프가 없다** — 가장 큰 fs 덤프가 3616 B). 원본 모두 spirv-val 통과, M17–M22 체인 적용 후에도 모두 통과, 크기 증가 없음, Output 변수·EntryPoint 수 불변: fs87ecc 318→106워드(cap 5→1), fs cb01 568→367(6→4), fs ce94 867→661(7→5), fs fbe1 904→878, fs e200 812→786, vs bff4 407→309(M22 포함, cap 2→1), vs e8bd 1901→1823. `tests/spv-real-modules-unit.c`(+`tests/data/y700-fail-spv`)로 고정, meson 244 OK.
- **판정**: 외부 조사는 현재까지 "그대로 가져올 구현"을 확정하지 못했다. 참고로 확정된 것은 (1) metal2vulkan도 Int64·Raster Order·일부 Framebuffer Fetch를 거부한다 = 이 영역은 Apple 전용 구현이 필요, (2) FP16은 ANGLE이 Samsung에만 제한한다 = Qualcomm 드라이버 FP16 문제는 선례가 없는 별도 조사 대상, (3) 드라이버 버전 정책은 ANGLE의 `driverVersion` 임계 방식이 선례. 큰 UberShader는 새 덤프(번들 또는 로그 확장)가 필요.

193. **외부 조사 정정(소스 직접 확인) + 실제 모듈 시험 강화(libapplegfx-vulkan c838f5c, pin 갱신)** — 코드 변경은 시험뿐, 과제 완료 처리 없음. ledger 192의 REFUSALS 기반 결론 일부를 소스로 확인해 **정정**한다.
- **Raster Order Group(정정)**: `lower/fragment/rog.rs mode()` 소스를 직접 읽었다. 프래그먼트 단계에서 `fragment.pixel_interlock`이 있으면 `ExecMode::PixelInterlockOrdered`를 반환하고, 없으면 `needs_any_of(FragmentShaderPixelInterlock)`로 거부, 비프래그먼트 단계는 not_implemented. 즉 "어느 장치에서도 구현 안 됨"은 **오독**이었다(REFUSALS 행은 거부 조건 목록). 사용되지 않는 입력·읽지 않는 color output은 `declared()`가 인터록 불필요로 거른다(`mode()`는 이를 보지 않음, 호출 관계는 이 파일로는 미확인). Y700(Adreno 730)은 rasterizationOrderColorAttachmentAccess=0이고 pixel interlock은 로그에서 별도 확인 필요.
- **Subgroup(정정)**: `device/subgroup.rs`에 NoSubgroup/Linear/Direct/Cluster32/PartialFragment/Emulated 6계층, `cluster_size()`는 [64,128] 중 단계가 허용하는 첫 값, 커널은 `full_subgroups` 필요, `tier()`는 커널에서 실패 시 `emulable`(Quad/CrossLane/Matrix)이면 Emulated(워크그룹 메모리+barrier). 정점·프래그먼트는 Direct(32 가능)→Cluster32→PartialFragment 순이며 matrix class는 32폭이 아니면 거부. 필요 기능: SubgroupSizeControl(고정 불가 단계), ComputeFullSubgroups, min/maxSubgroupSize 한도. "64/128 분할 없음"은 오류였다. **Y700 로그**: subgroup size=64, 지원 단계 F+C(정점 단계 없음), 연산 BASIC+VOTE+ARITH+BALLOT+SHUF+SHUFREL+QUAD, quadOperationsInAllStages=0, VK_EXT_subgroup_size_control 지원·활성. → 컴퓨트에서 Cluster32가 적용 후보(정점 단계는 subgroup 연산 자체가 안 됨). LAGFX의 현행 `pin32=no` 처리와 대조는 아직 안 했다(#18/#21 후속).
- **Framebuffer Fetch(확인)**: `lower/fragment/fetch.rs` — input attachment 읽기는 Draw 사이 barrier로만 순서 보장(`UnorderedFetchWithinDraw`, rasterization-order 접근 미사용), 텍스처 읽기, MSAA는 SampleId(sample_rate_shading 필요, 없으면 거부). 거부(`computed_write_refused`): 패딩된 extended-range attachment의 blend, 한 워드 일부 코드 쓰기, 채널 회전 attachment의 셰이더 blend, Apple extended-range 형식 fetch/blend. 같은 Draw 내부 순서는 보장하지 않는다. LAGFX UberShader의 실제 fetch 형태와의 대조는 미수행.
- **ANGLE(확인 확장)**: `preferDrawClearOverVkCmdClearAttachments = isQualcommProprietary && driverVersion < 512.762.12` 원문 확인. 같은 구간에서 `supportsSPIRV14 = !(isQualcommProprietary && driverVersion < 512.829.0)`, `supportsMultisampledRenderToSingleSampled`는 <512.822, `preferMSRTSSFlagByDefault`는 >=512.777. 버전은 `ParseQualcommVulkanDriverVersion(properties.driverVersion)`으로 얻음(함수 본문 미확인). **Y700 driverVersion 0x80267060을 10/10/12비트로 읽으면 512.615.96** → 해석이 맞다면 ANGLE은 이 드라이버를 **SPIR-V 1.4 미지원**으로 취급한다. LAGFX는 모든 셰이더를 SPIR-V 1.4로 생성하고 VK_KHR_spirv_1_4를 켜서 사용 중이다. M2(1.3 다운그레이드)는 이미 실패했으므로 1.4만이 -13의 단독 원인은 아니지만, 1.4 관련 이상(인터페이스 목록에 모든 전역 포함 등)과 다른 요인이 겹쳤을 가능성은 남는다 → 1.3 + M17–M22 조합 행이 후속 후보. FP16: ANGLE은 Samsung만 제한(Qualcomm 선례는 미확인이며 "없다"고 단정하지 않음).
- **미확인/검증 불가**: Mesa `nir_lower_int64.c`는 검토 문서가 제시한 것이며 이번에 직접 열어 보지 못했다. ANGLE의 시험 제외 목록(expectations)·`ParseQualcommVulkanDriverVersion` 본문, reims-os-vgpu·Asahi 실험·Windows 파생 저장소, metal2vulkan `METAL-COVERAGE.md` 본문·검증 crate는 아직 읽지 않았다. FAST-PATHS.md는 내가 읽을 때는 조회됐으나 검토 측은 master 404로 보고 → 어느 쪽이 맞는지 확인하지 않았고 인용은 보류.
- **UberShader 확보**: 이 환경에 남은 자료(Y700 로그 2건)에는 대형 fs 전체 덤프가 없다. 이전 세션의 S26/S8/Y700 AIR 캡처·ZIP은 현재 환경에서 찾지 못했다(탐색: /tmp, 파일시스템 전체의 .spv/aircapture/pipefail_* 검색). 사용자가 보유한 이전 실행 ZIP에 `g7_aircapture`가 있으면 그것으로 시도 가능하며, 없으면 pipefail 번들을 ZIP에 자동 포함하는 수정이 먼저 필요하다.
- **시험 강화**: `tests/spv-real-modules-unit.c`가 이제 `MANIFEST.sha256`로 7개 파일명·SHA-256을 고정(정확히 7개), 각 변환 단계마다 spirv-val, Output 변수 (id, 포인터 타입, Location/BuiltIn) 서명 불변, EntryPoint 수 불변, 크기 비증가를 검사한다. 여전히 **의미 동일성 검증이 아니다**(lavapipe 렌더 비교는 미구현).

## 194. 대형 UberShader 오프라인 확보·재현, 1.3 조합 행 M23, Y700 ZIP에 번들이 없던 원인 (libapplegfx-vulkan 9fb9250)

- **정정(원장 193)**: "이전 세션의 S26/S8/Y700 AIR 캡처·ZIP은 찾지 못했다"는 틀렸다. `/tmp` 아래 `g7_aircap_*`·`g7_export_*` ZIP과 풀린 `aircapture/pipefail_*`가 있었고, 검색 범위가 좁았을 뿐이다. 대형 FS(`fs.spv` 255 KB급)·`fs.bc`(75,600 B)가 166개 파일로 존재하며 **해시로는 5종**(AIR 1, SPIR-V 4개 빌드: 255288/255412/255496/255588 B)이다.
- **OpCopyLogical**: 최신 255588 B 모듈(`spirv-dis`)에서 0건. 검토문의 검사와 일치. ANGLE #343218484의 결함 명령은 이 모듈에 없다.
- **같은 셰이더 계열(구조 일치)**: Y700 로그의 FS a1354671b7dbcd8b(412,340 B)와 255 KB 모듈은 blocks 723, br 625, br_cond 14, image sample 72가 같다. 해시가 같다는 뜻은 아니다.
- **Int64**: 255 KB 모듈은 Int64·Int8·Int16·Float16·InputAttachment·VariablePointers를 선언한다. Y700은 `shaderInt64=0`이고 실패 로그의 `caps_mask=0x113f89e`는 bit0(INT64)=0이다. 즉 Y700용은 Int64가 좁혀진 번역이다.
- **오프라인 재현**: `fs.bc`를 현재 소스로 번역: 좁힘 끔 → 255,496 B(기존 `bnew`와 SHA-256 동일), 좁힘 켬 → **412,424 B / 103,106 words**(Y700 a1354: 412,340 B / 103,085 words). 약 0.02% 차이는 빌드 시점·VS 키 연결(여기선 NULL) 때문으로 추정하며 확정은 아니다. 좁힌 모듈은 Int64 타입·capability가 없고 `spirv-val` 통과.
- **M17–M21 체인 효과(UberShader)**: 255,588 B → 252,268 B(−1.3%), 좁힌 모듈 103,106 → 102,129 words(−0.9%). `spirv-opt` DCE는 0% 감소. capability는 Int8·Int16·Float16(·Int64)이 모두 실제 사용 중이라 제거되지 않는다. **결론: M17–M21은 UberShader 축소 변형(#10)이 될 수 없다.** 축소하려면 함수 상수/분기 특수화 등 다른 방법이 필요하다(미설계).
- **M23(신규 행)**: SPIR-V 1.3(`downgrade13`) + M17–M22 조합. `downgrade13`은 헤더만 바꾸지 않고 OpEntryPoint 인터페이스의 비 Input/Output id 25개 제거, 스칼라 조건 벡터 OpSelect 29개를 bool 벡터 조건으로 재작성한다(UberShader 기준). 실제 모듈 7종 전부와 UberShader 두 형태가 `spirv-val --target-env vulkan1.1`을 통과(`tests/spv-real-modules-unit.c` 확장).
- **`tests/uber-offline-unit.c`**: `LAGFX_UBER_AIR`로 받은 AIR를 좁힘 유무로 번역해 Int64 유무, 두 형태의 구조 수 일치, 1.4·1.3 체인의 단계별 spirv-val을 검사. Apple 유래 AIR는 저장소에 넣지 않고 없으면 meson skip(77).
- **Y700 ZIP에 번들이 없던 원인**: 08:15 실행은 `pipefail_*` 8개를 `g7_aircapture/run-20261202-081504-684/`에 기록했다(로그 확인). 그러나 그 ZIP을 만든 APK는 Henge `02ee934`(현재 HEAD보다 223커밋 앞선 빌드)이고, `aircapture/`를 ZIP에 넣는 내보내기(`ebb2f51`, 원장 109)가 그 빌드에는 없었다. 현재 HEAD의 내보내기는 실행 목록에서 "분석 번들"이 있는 실행의 `aircapture/`를 포함한다. 새 APK를 같은 앱 위에 설치하면 기기에 남은 번들로 다시 내보낼 수 있을 것으로 예상되나 **기기에서는 미확인**.
- **호스트 시험**: meson 244 OK / 0 FAIL / 3 skip. 제품 그래픽 경로 변경은 없다(진단 행 M23과 시험만 추가).
- **미완료**: lavapipe 렌더 비교, `pin32=no`↔Cluster32 대조, Mesa int64 lowering·reims-os-vgpu 조사.

## 195. Int64 lowering의 +61% 원인 분해와 수정 (libapplegfx-vulkan, 제품 셰이더 출력 변경)

- **원인(명령어 단위, 오프라인 재현 FS)**: 좁힘 끔 63,874 words → 켬 103,106 words. 증가분은 **같은 9개 명령어 패턴 782회**(ShiftRightLogical, Not, LogicalOr/And, IEqual 2, INotEqual, CompositeExtract 2, Select) = `spv_lower_int64.c`의 `guard_index64`가 64비트 동적 인덱스(`OpVectorExtractDynamic/InsertDynamic`, access chain)마다 새로 만든 범위 가드(hi==0 또는 음수 확장이면 lo, 아니면 0xFFFFFFFF)다. 서로 다른 64비트 원본은 **25개**뿐(`%108` 356회, `%156` 212회, `%110` 117회).
- **정정**: `spv_lower_int64.c`는 단순 narrowing이 아니라 v2uint(lo/hi) 표현의 lowering이고, 지원하지 않는 64비트 연산은 오변환하지 않고 "unsupported 64-bit integer operation"으로 실패한다. 다만 Mesa NIR와의 연산별 대조(carry, 64비트 곱, 주소 계산)는 아직 하지 않았다.
- **참고 측정**: `spirv-opt`의 블록 로컬 중복 제거+단순화만으로 103,106 → 62,203 words(−39.7%), Int64 유지본(61,828)과 거의 같다. 즉 증가분은 의미 있는 연산이 아니라 중복이다.
- **수정**: 가드 결과를 (64비트 원본 id, 기본 블록)별로 기억해 같은 블록 안에서는 재사용(OpLabel에서 초기화, 전체 all-ones 상수도 블록당 1개). SSA라 정의가 바뀌지 않고 블록 안에서는 앞 명령이 뒤 명령을 지배하므로 의미가 같다. 결과: 같은 FS **412,424 → 337,072 B**(103,106 → 84,268 words), Int64 유지본 대비 증가 +61.4% → +31.9%, 가드 782 → 421. `spirv-val` 통과, 기존 244건 + 신규 1건 모두 통과.
- **남은 증가분**: 421개 가드는 블록이 달라 재생성된 것이다. 블록을 넘는 재사용은 정의 지점에 가드를 두는 방식(지배 관계 필요)이 필요하며 미구현.
- **시험**: `tests/spv-lower-int64-guard-memo-unit.c`(합성: 한 블록 3회·다음 블록 2회 사용 → 가드 정확히 2개, spirv-val), `tests/uber-offline-unit.c`에 증가율 상한 40%.
- **검증 범위**: 호스트 구조 검증과 lavapipe 기존 Int64 시험까지. Y700 실기에서 이 변경이 -13을 바꾸는지는 **미검증**. 렌더 출력 동일성 비교도 아직 없다.
- **#10 분류 정정**: M17–M21 방식은 UberShader 축소에 효과가 없음이 확인됐으므로(−1.3%, spirv-opt DCE 0%) #10을 "구현 완료·검증 대기"에서 **부분 구현**으로 내린다. 이번 Int64 가드 중복 제거가 실질적 축소 경로이며 특수화 설계는 미착수.

## 196. Int64 가드의 진짜 원인은 "상수 인덱스"였다 (정정 + 제품 수정, libapplegfx-vulkan 본 커밋)

- **정정(보고 수치)**: 원장 195 보고의 "UberShader가 25% 작아졌다"는 틀렸다. 412,424 → 337,072 B는 **−18.3%**였다(가드 782→421, −46.2%). 검토문 지적이 맞다.
- **검토문의 255,496 B ↔ 61,828 words 불일치 질문**: 같은 모듈의 서로 다른 단계다. Int64 유지 번역 = 255,496 B = 63,874 words(원본). 61,828 words(247,312 B)는 그 모듈에 `spirv-opt`를 적용한 결과다. 모순이 아니다.
- **spirv-opt 패스별 기여(좁힌 412,424 B 기준)**: `--simplify-instructions` **단독 254,676 B**(−38%), `--local-redundancy-elimination` 334,584 B, `--redundancy-elimination` 332,392 B, DCE·CCP·vector-dce·merge-blocks·scalar-replacement는 거의 0. **지배적 패스는 CSE가 아니라 simplify(상수 접기)**였다.
- **원인 확정**: 782개 가드 중 가장 많이 쓰인 원본 `%108`(356회)·`%156`(212회)·`%110`(117회)가 모두 **상수**(`OpConstantNull`(0,0), `OpConstantComposite`(3,0), (1,0))다. 즉 685/782(88%)는 값이 컴파일 시점에 정해지는 인덱스였다. 이전 원장 195의 "블록 단위 재사용"은 부분 해결이었고 근본 해결이 아니었다.
- **수정**: `guard_index64`가 상수 인덱스(상위 워드 0, 또는 음수 32비트의 부호 확장)를 만나면 하위 워드 **상수 id를 그대로 반환**(명령어 0개). 그 밖의 상수와 비상수는 기존 경로(블록별 1회 재사용). `OpConstant`·`OpConstantNull`의 64비트 값을 id별로 기록해 사용.
- **결과(같은 FS)**: 412,424 → **259,912 B**(103,106 → 64,978 words). Int64 유지본 255,496 B 대비 **+1.7%**(원장 193 시점 +61.4%). `spirv-val` 통과. 새 출력에 `--simplify-instructions`를 다시 적용해도 254,556 B로 거의 변화 없음(남은 여지 약 5 KB, 1.6%).
- **검토문 질문 "캐시 키가 충분한가"**: `guard_index64(l, idx)`는 인덱스 id 하나만 입력으로 받고 범위·부호·결과형 매개변수가 없다(결과는 항상 U32, 허용 범위는 사실상 `[0, 2^32−2]` 고정). 함수 경계는 `OpLabel`에서 캐시가 초기화되므로 넘지 않는다. 지배 관계는 같은 기본 블록 안에서만 재사용하므로 성립한다. 서로 다른 원본이 합쳐지지 않는지는 시험으로 고정했다.
- **시험**: `tests/spv-lower-int64-guard-memo-unit.c` 4케이스(상수 인덱스 → 가드 0 / 상위 워드가 0이 아닌 상수 → 일반 경로 / 로드한 인덱스 1개 → 블록당 1회 / 로드한 서로 다른 인덱스 2개 → 병합 안 함), `uber-offline-unit`의 증가율 상한 40% → 10%. `air-int64-narrow-unit`의 스텁 판별 조건 `n1 >= n0`을 `n1 >= 90% × n0`으로 수정(상수 접기로 정상 결과가 32 B 작아져 낡은 대용 조건이 깨짐; 스텁은 훨씬 작다는 의도는 유지). meson 245 OK / 0 FAIL / 3 skip(데이터 경로가 없는 시험).
- **블록 간 가드 재사용(자체 구현)은 보류**: 남은 이유가 없다(상수 접기 후 증가 +1.7%).
- **적용 범위**: 이 변경은 Int64 lowering을 쓰는 기기(`shaderInt64=0`, 예: Y700)에만 영향을 준다. S26처럼 `shaderInt64=1`이면 lowering이 실행되지 않아 영향이 없다(경로 선택 로직은 변경하지 않음).
- **미검증**: Y700 실기에서 -13이 바뀌는지, 렌더 출력 동일성(lavapipe 변환 전후 비교).

## 197. 상수 접기 보완(할당 실패·경계 시험)과 568ddf2 APK 빌드 실패 원인

- **검토 지적 수용(할당 실패)**: `spv_lower_int64.c`는 `klo_id/klo_val/khi_val/kok` 4개를 할당하고 사용처는 `kok`만 검사했다. `kok`만 성공하고 다른 배열이 NULL이면 역참조가 가능했다(실제 기기 충돌은 관측되지 않음, 소스상 결함). 수정: 하나라도 실패하면 4개를 모두 해제하고 NULL로 두어 접기를 끈다(가드는 기존대로 생성). 실패 경로는 `LAGFX_TEST_NO_CONST_FOLD=1`로 강제해 시험한다.
- **경계 시험 14케이스**(`tests/spv-lower-int64-guard-memo-unit.c`): OpConstantNull(UberShader의 `%108`), 0x00000000FFFFFFFF, 0xFFFFFFFFFFFFFFFF(−1), 0xFFFFFFFF80000000(부호 확장), 상위 워드가 0이 아닌 상수 2종(0x100000002, 0xFFFFFFFF00000001은 일반 경로), OpVectorInsertDynamic·OpAccessChain의 상수/로드 인덱스, 서로 다른 인덱스 비병합, 접기 비활성 경로. 접힌 케이스는 가드 수뿐 아니라 **첫 인덱스 피연산자가 기대한 32비트 OpConstant 값**임을 검사한다(구조만이 아니라 값). 모든 케이스 spirv-val 통과. 단, 실행 결과 비교(렌더/수치)는 아직 아니다.
- **568ddf2 APK 빌드 실패(검토 보고 확인)**: `turnip` 성공, `turnip-a8xx` 실패, `apk` 건너뜀. 실패 로그: Mesa(`gitlab.freedesktop.org/mesa/mesa.git`) clone 중 `RPC failed; curl 56 Recv failure: Connection reset by peer` / `early EOF`. 셰이더·lagfx 코드와 무관한 외부 저장소 네트워크 오류. 따라서 상수 접기가 적용된 APK는 568ddf2에서 생성되지 않았고, 065dfb1 APK(블록별 재사용만 적용, UberShader 337 KB 수준)가 마지막 성공 빌드다.

## 198. 36fcce1 APK 빌드 결과(재실행 포함), 서명·덮어쓰기 조건

- **568ddf2 APK 실패 = 외부 네트워크 오류**(원장 197): `turnip-a8xx`의 Mesa clone 연결 끊김. 36fcce1 재빌드에서 `turnip-a8xx`는 성공했다.
- **36fcce1 첫 `apk` 작업 실패 = Maven Central HTTP 429**(`jsr305-3.0.2.pom` 등 192회 `Too Many Requests`). `gh run rerun --failed`로 실패 작업만 재실행해 **성공**(run 46825131818: apk/turnip/turnip-a8xx 모두 success). 코드 변경 없음.
- **APK(36fcce1)**: `app-g7start.apk` 20,241,854 B, SHA-256 `79cd790db448d3b859221413b34150b3e5e69d8a0fdd1058e45ed34f2c47c47c`, package `dev.muns.hengeprobe`, versionName `0.2+36fcce1`, versionCode 28967405, libapplegfx-vulkan `bb26504`(Int64 상수 접기 + 할당 실패 처리 + 경계 시험 포함). artifact `henge-g7-lagfx-test-apk`(17 MB).
- **서명·덮어쓰기**: 서명 인증서 SHA-256 `eb9cad5e…0141fec`은 065dfb1 빌드·Y700 시험에 쓰인 02ee934 빌드(versionCode 28722843)와 **동일**하고 패키지명이 같으며 versionCode가 증가했다. 같은 키로 서명된 앱 위에는 덮어쓰기 설치가 가능한 조건이다. 단, 기기에 실제로 설치된 앱이 그 키로 서명됐는지는 기기에서 확인되지 않았다(이 환경에서는 artifact 다운로드가 프록시에 막혀 APK 파일 자체의 검사는 못 했고, 위 값은 CI 로그의 `apksigner`/`aapt2` 출력이다).
- **참고**: 이 원장 커밋(문서만)도 새 CI를 시작한다. 시험에 쓸 APK는 run 46825131818(36fcce1)이다.

## 199. #14/#15 검토 반영: 부팅 전후 환경 자동 기록(--boot-env-auto) 구현 + 새 복원 로그 확인 (18:14·18:19 검토)
- **검토 주장 대조**: (1) 001도 BaseSystem 경로 — 원장 178로 확인(001, 2429b9a, cmdline 196, 패닉 없음). (2) 003의 cmdline 196→0 전환과 rootvp 패닉 — 원장 177 표로 확인(196은 11/30 5회: 1f55cd3 3회·7ca5d83·132da77, 12/1 00:13부터 패닉). 검토문의 "11/30 11회"는 원장 표에 없어 확인 못 함. (3) "boot-volume/recovery-boot-mode가 선택자"는 **여전히 가설**: boot-env-export.md §0이 말하듯 Asahi 자료에 recovery-boot-mode가 없고 선택자는 증명되지 않음. 이번에도 선택자는 구현하지 않았고 G7BootMode는 {normal만 허용} 그대로.
- **이미 있던 것**: `--boot-env-export`(머신 없이 읽기 전용 내보내기, 수동 1회 실행)와 비교기. **없던 것**: 부팅 전후 자동 기록, COW 복제본 지원(러너가 `--cow-clone-dir`을 거부: 논리 디스크 읽기 미구현).
- **구현(이번)**: 러너 `--boot-env-auto`(기본 꺼짐): 같은 읽기 전용 내보내기를 (a) 머신 생성 전, (b) 정지 확인·quiesce 성공 후(최종 flush 뒤, 설명자 닫기 전) 한 번씩 출력. `g7-bootenv-phase:` 표지로 구간 구분, NVRAM 원시 바이트 제외(`G7BeIn.no_raw`). 직접/COW/`--boot-env-export`와 함께 쓰면 러너가 거부, 런처는 직접·COW에서 거부하지 않고 "skipped"로 로그에 남김. 정지 미확인이면 after는 "skipped"로만 기록. 새 `G7BootEnvAuto`(순수 자바): 표지 사이 줄을 실행 로그 이름표와 같은 폴더 `g7_bootenv_<stamp>/{before,after,diff,info}.txt`로 분류, before는 구간이 끝나는 즉시 저장(이후 크래시에도 남음), 구간 중간에 프로세스가 끝나면 부분 파일 + FAILED + diff 없음. 내보내기 ZIP(`G7ExecDumpExport`, `G7AirCaptureExport`)은 같은 이름표 폴더를 `bootenv/`로 포함, 매니페스트에 `bootenv_record=` 한 줄. 다이얼로그 체크박스 "부팅 전후 환경 자동 기록"(기본 켜짐, 기억 안 함; 코드 필드 기본은 꺼짐).
- **호스트 시험**: JVM `G7BootEnvAutoTest`(분류·diff 다중집합·구간 중단·skipped·폴더 찾기) 전부 통과, `G7CloneBootTest` 새 4건 통과(플래그 1회, 기본 꺼짐, 레코드 줄이 VM 로그에 안 들어감, 4개 파일 생성), 소스 검사(`check-g7exec-launcher-source.sh`: g7be_export 호출 2곳·helper 호출 2회 고정) 통과, 러너 `-fsyntax-only` 오류 없음, 기존 C 시험 `g7-bootenv-test.sh` 통과.
- **검증 못한 것**: 러너 링크·실행(arm64 전용, CI/기기), `no_raw`의 C 단위 시험 없음(기존 시험은 raw 출력 쪽), ZIP에 bootenv/가 실제로 들어가는 시험 없음(컴파일만), 실제 macOS 이미지에서의 파서 정확성(원장 boot-env-export.md §4의 한계 그대로), 기기에서 before/after 실제 출력, 크래시(SIGSEGV) 시 after 누락은 설계상 불가피.
- **새 첨부(a6502400) 확인**: 21:49~22:02 IPSW 복원 로그의 뒷부분(821.6초, restore finished 0, `outcome=SUCCESS_SIGNAL`, `pair=done`, "no pair, no state file: a clean start"). 이전에 쓰는 쌍이 없던 새 쌍에 대한 복원. 체크포인트 중 부팅 환경을 바꾸는 것: set_one_time_boot_command, set_nvram_variables, persistent_boot_args, bless_system_volume, generate_boot_policies, set_boot_command, set_bootable, set_autoboot_delay, cleanup_boot_command(모두 result=0). 로그 앞부분이 없어 날짜·어느 쌍인지·기존 쌍과의 관계는 이 파일만으로 알 수 없음. 공용 주소(17.111.103.72:443) 3건은 승인 이름이 없어 거부됨(복원은 성공). **이 복원의 NVRAM 변수 값은 로그에 없다** — 이 쌍을 복제해 새 자동 기록을 돌려야 실제 값 비교가 가능.
- 하지 않은 것: Recovery 선택자 구현, COW 복제본 논리 디스크 읽기, 003/004 실제 비교(기기 필요).

## 200. 18:42 검토 반영: 자동 기록 보완(저장·완전성·flush·시간) + 부팅 선택 변수 값 출력
- **검토 주장 대조(코드 확인)**: ① 저장 실패와 `ok` 분리 안 됨 — 맞음(write는 error 문자열만 설정). ② `diff.txt`를 "만들지 않는다"는 내 보고는 부정확 — 맞음(실제는 "no diff: ..." 파일 생성). ③ 불완전 기록끼리 identical 판정 가능 — 맞음(러너 `end` 줄의 cap·checksum·read 실패와 `truncated=yes`를 보지 않았음). ④ 검사 스크립트의 같은 3줄 중복 — 맞음. ⑤ after 조건에 flush 결과 없음 — 맞음(`confirmed && qok==1`만).
- **수정**: `G7BootEnvAuto`가 추출 성공(runner rc), 파일 저장 성공(saved), 완전성(complete)을 따로 기록. 완전성 판정: `end` 줄 존재, `io_cap_hit/line_cap_hit=no`, `bad_checksums=0`, `read_failures=0`, `truncated=yes`·`status=unresolved`·`adler=MISMATCH` 줄 없음, Java 30000줄 상한 미도달. 하나라도 어긋나거나 before/after 중 하나가 없거나 저장 실패면 `comparison=NOT POSSIBLE` + 사유 목록, `diff.txt`는 "COMPARISON NOT POSSIBLE …"로 시작하며 identical/차이 판정을 하지 않음. 러너는 after 시작 표지에 `flush=ok|FAILED|not-attempted`를 싣고(skipped 표지에도), 각 구간 끝 표지에 `ms=`(추출 시간)를 싣는다 → `info.txt`의 `stop_final_flush=`, `export_ms=`. 부팅 시간과 분리됨(VM 부팅 시간은 기존 로그의 단계 시각 그대로). 중복 검사 줄 제거.
- **부팅 선택 변수 값**: NVRAM 변수 중 `auto-boot, boot-volume, boot-command, one-time-boot-command, update-volume, upgrade-boot-volume, recovery-boot-mode, base-system-path, root-live-fs, boot-image`만 값을 `val=`로 출력(저장된 형태 그대로 이스케이프, 160바이트 이하). 그 외 변수는 이름·길이·해시만, 원시 바이트 덤프는 여전히 자동 기록에서 제외. 선택자 구현은 하지 않음(근거 미확보).
- **호스트 시험**: JVM `G7BootEnvAutoTest`(불완전 4종·truncated·end 없음·저장 실패 2종·flush·중단·skipped 등) 통과; 두 ZIP 종류(`G7ExecDumpExport`, `G7AirCaptureExport`)에 `bootenv/` 4파일 바이트 일치·다른 실행 폴더 미포함·export-members 목록·info 줄 시험 추가·통과; C `no_raw`(raw 줄 0, 변수·구역·GPT·APFS 줄 동일)와 `val=` 화이트리스트(boot-args 등엔 없음) 시험 통과; 소스 검사·러너 `-fsyntax-only` 통과.
- **검증 못한 것**: 러너 링크·실행(CI/기기), 실제 macOS 이미지에서의 `val=` 해석, 저장 실패의 실제 기기 재현(호스트에서는 폴더 자리에 파일을 둔 모의), CI 결과(7cfb732 및 이번 커밋).
- 기존 003/004/001은 부팅 전에 수동 `--boot-env-export`로 현재 상태를 먼저 보존하는 순서를 사용자 시험 1순위로 둔다(부팅하지 않음).
- **CI(7cfb732)**: Android G7 lagfx APK 성공, IPA 2종 성공, **Android engine build 실패** — 원인은 이번 변경이 아니라 원장 198이 g7 start 빌드 이름을 적은 것을 `tools/check-no-test-flags.sh`(허용 목록에 원장이 없음)가 막은 것(로컬 재현 후 허용 목록에 원장 추가, 통과 확인).

## 201. 19:26 검토 반영(자동 기록 마무리) + 19:28 #15 P0 상향
- **검토 대조(코드 확인, 모두 맞음)**: complete 표시가 실패·중단 구간에서 yes일 수 있음(중단 시 `why()`를 안 돌림); flush 실패가 비교 판정에 영향 없음; info/diff 저장 반환값 미확인; `val=` 160바이트 초과 시 사유 없이 생략; 주석의 "비밀 없음" 단정 부적절.
- **수정**: `complete = 구간 종료 && rc 성공 && 절단 없음 && 저장됨 && Java 상한 미도달`(하나의 정의); 중단 구간도 `no end line` 사유 기록. `guest_changes_saved=confirmed|UNCERTAIN`: flush 실패면 `comparison=possible`이어도(읽힌 데이터 비교) diff 첫 줄에 "최종 저장 상태의 증거가 아님" 표시. diff를 먼저 쓰고 `diff_saved=`를 info에 기록, info 저장 실패는 `infoSaved()`로 노출. 비교 불가 시에도 두 구간이 정상 종료됐고 NVRAM 은행·checksum이 온전하며 cap/읽기 실패/end 줄 문제가 없으면 ROM+NVRAM 줄만의 `LIMITED EVIDENCE` diff를 덧붙임(전체 동일성 주장 안 함). C `val_status=escaped_raw|omitted_length_limit` 추가(값의 의미 해석 아님), 주석에서 "비밀 없음" 단정 삭제(경로·명령에 기기별 식별자가 있을 수 있음, 진단 파일로 취급). 시험 추가(complete=no, flush FAILED/ok, diff·info 저장 실패, limited/no-limited). C의 `omitted_length_limit` 경로는 픽스처에 긴 값이 없어 시험하지 못함.
- **#15 P0 상향(19:28 지시)**: 추적 상 #15를 P0로 올림. 현재 근거 상태: Recovery 진입 조건은 미특정(원장 176·177의 cmdline 196↔0, NVRAM 512 KiB 쓰기 유무가 단서일 뿐 선택자 증명 아님). 새 복원 로그(a6502400)의 체크포인트(set_one_time_boot_command, set_nvram_variables, set_boot_command, set_bootable, cleanup_boot_command)는 복원기가 부팅 대상을 정하는 NVRAM 단계가 있음을 보이나 값은 로그에 없음. 구현에 필요한 다음 데이터는 기기에서 001·003·004의 부팅 없는 `--boot-env-export` 결과(이제 `val=`로 boot-volume/boot-command/recovery-boot-mode 값 포함). 그 전에 쓰기 기반 선택자는 만들지 않음.

## 202. 19:38 검토 반영: #15 Recovery 선택 독립 출처 분석 (문서만)
- **조사(웹)**: Apple 포럼(`startUpFromMacOSRecovery`, 방식 설명 없음), UTM issue 3904 comment(macOS 12 우회법: 부팅 불가 디스크→강제 종료→Startup Disk→Recovery, NVRAM·boot-args·시작 옵션 미언급), steven-michaud gist(방식 없이 위 코멘트 링크만), Asahi 부팅 모드 표, Apple Platform Security. **vma2 Recovery 선택자를 확정한 자료 없음.**
- **후보 정리**: `recovery-boot-selection.md` §7 표(A NVRAM boot-command, B iBoot 프롬프트+USB, C 부팅 실패 후 Startup Disk 경유, D Virtualization.framework 비공개 옵션, E 하드웨어 신호, F boot-volume/Preboot, G Intel식 변수). 구현 가능성 높은 순: B(기존 코드, 새 복제본, 읽기 먼저) → A(값 확인 후 한 변수) → F.
- **하지 않은 것**: 쓰기 기반 선택자, G7BootMode 변경(normal만). 기기 시험 요청은 기존 001→003→004 읽기 전용 `--boot-env-export`뿐.

## 203. 12/3 검토 2건 반영: 화면 출처 정책 수정 + 검증 대기 12건 전수 재검증
- **화면 출처(구현, 88627b3)**: `host/display_policy.h`(순수 함수) + `host/vm.c`. 유효(비검정) PVG 화면을 한 번 본 뒤에는 검정 프레임을 그대로 표시하고 boot_args framebuffer로 돌아가지 않는다. 첫 swap이 검정이면 유효 화면이 아니다(부팅 framebuffer 유지). 상태 6종(boot_framebuffer / pvg_new / pvg_black / pvg_black_gpu_lost / held_old_picture / pvg_read_failed)을 전환 시 로그(`display-policy:`), 종료 요약에 상태별 프레임 수. hold-last-surface는 기본 OFF 유지, 켰을 때만 이전 화면(HELD로 따로 집계). 머신 생성 시 상태·보관 화면 초기화. macOS/iOS/Linux 경로는 `pvg_surface_fallback` 꺼짐이라 이 코드에 닿지 않음(변경 없음). 단계별 캡처의 `is_pvg`에 검정 PVG 표시(6)를 포함.
- **미연결**: `gpu_lost` 입력은 `hv_vm_set_gpu_lost_probe`로 받게 했으나 설정하는 러너가 없다(lagfx 공개 API에 장치 손실 조회가 없음). 따라서 지금은 DEVICE_LOST 뒤의 검정도 `pvg_black`으로 기록된다. 읽기 실패 뒤에는 표시할 PVG 그림이 없어 부팅 framebuffer를 쓴다(상태는 `pvg_read_failed`로 구분).
- **호스트 시험**: `tests/test_display_policy.c` 15건(일반·ASan+UBSan), `tools/surface-hold-test.sh`가 FAIL에도 rc 0을 내던 결함 수정 후 CI(android-engine) 편입. vm.c·러너 구문 검사, c1vm·fbprobe·frame-capture·소스 검사 통과. 기기 미검증.
- **VBL(분석만)**: `tick_bits = en & 9u` 확인. 검토문의 "bit3=Offline" 우려와 달리 업스트림 Henge(`oss-display-events.md` F1·F2)는 0x8을 refresh/VBL로 쓰고 마스크 0x8로 게이트하며, 이 게스트는 0xC를 건다. 공개 자료 두 곳이 bit3의 의미를 다르게 적는다 → 어느 쪽인지 기기 자료 없이는 확정 불가. 코드 변경 없음. 무명령 구간의 원인이 VBL이라는 것은 가설이다.
- **422f(소스 확인, 지난 보고 정정)**: "매핑 경로와 연결되지 않았다"는 부정확했다. 평면별 텍스처(Metal 포맷 10·1=Y, 30=CbCr)는 `ms_plane_for`로 연결되어 있다. 거부되는 것은 2평면 결합 포맷 541 하나다(plane 0 → site 0).
- **검증 대기 12건 재검증(lagfx bb26504 + 시험 수정 b3dcb8f, 호스트)**: meson 전체 245 OK / 0 FAIL / 3 skip(데이터 필요). ASan·TSan 빌드에서 completion·hold·progress·async 계열 8개 실행. 결과: ASan에서 async-bound의 RSS 상한 단언이 병렬 부하 중 1회 실패(ASan quarantine 탓, 단독 재실행은 통과) → ASan에서는 그 단언을 건너뛰게 수정. LeakSanitizer 보고는 시험 하니스(mk()가 프로토콜 미해제)이며 제품 경로 아님. TSan 보고 6건은 모두 lavapipe 내부 스레드 간(lagfx 프레임 없음).
- **완료 처리 7건**: #3 #4 #5 #12 #16 #27 #30(기준·증거는 관리 목록 표). #16은 대형 FS 이어하기를 이번에 처음 확인(200 s SIGKILL → 258/308행 저널 재사용). #30은 CI 시험 스텝 5회 연속 성공 + 로컬 10회(한 번은 내가 실행 중 폴더를 지워 무효, 다시 실행해 채움).
- **검증 대기 유지 5건**: #9·#11·#32(실제 기기 GPU 필요, VM 부팅 불필요 — 한 번의 독립 GPU 시험으로 묶음), #13(001·003·004 읽기 전용 내보내기), #38(부팅 구간 비교 필요).
- lagfx 포크에는 GitHub Actions 실행 기록이 조회되지 않는다. lagfx의 CI 근거는 Henge "Android G7 lagfx APK" 빌드(컴파일·링크)뿐이고 단위시험은 로컬 실행이다.

## 204. 12/3 09:27 검토 반영: 화면 정책 보완, GPU 손실 조회, 학습형 파이프라인 격리, Int64 실행 동등성 (에이전트 2 + 직접)
- **검토 대조(소스, 모두 맞음)**: ① 읽기 실패 시 부팅 framebuffer 복귀 ② `pvg_new`가 새 swap 수가 아니라 비검정 읽기 횟수 ③ 직접 GPU 프레임 경로가 정책 앞에서 반환 ④ `gpu_lost_probe` 미연결 ⑤ 시험이 순수 상태 함수뿐.
- **화면 정책(Henge 02b8a83, 7b3e385)**: 유효 화면 뒤 읽기 실패는 새 프레임을 내지 않음(화면 유지). 실패가 5초(`HV_DP_GONE_MS`) 지속되면 표면이 사라진 것으로 보고 유효 상태를 내리고 부팅 framebuffer 허용(게스트가 디스플레이를 다시 시작한 경우). swap 수(`hv_pvg_lite_swaps`)로 새 swap/같은 swap 재읽기를 따로 집계(복사 전에 표본 → 그 사이 swap은 다음 프레임에 귀속, 계수 전용). 직접 GPU 프레임도 유효로 반영(정책을 쓰는 러너만). 선택 계층 `host/display_select.h`를 vm.c에서 분리해 실제 픽셀 버퍼·hold·필터·부팅 콜백으로 시험(31건, 일반·ASan). **한계**: 실제 PVG 장치·게스트 swap까지 포함한 전체 경로 시험은 아님(머신 필요). 5초 값은 근거 없는 선택.
- **GPU 손실 조회**: lagfx `lagfx_device_gpu_lost()`(86f3efd, 원자 로드 1회). Henge 글루는 weak 참조(구 라이브러리면 "손실 없음")로 `hv_vm_set_gpu_lost_probe`에 연결 → 손실 뒤 검정은 `pvg_black_gpu_lost`.
- **학습형 격리(lagfx ccbe279, #1)**: `LAGFX_QUARANTINE_FILE`. 장치 손실 시 사용 중이던 파이프라인(실행 중 exec / 대기 중 fence / 동기·비동기 컴파일)을 (vendor, device, driverVersion, driver name 해시, vs·fs SPIR-V 해시)로 한 줄씩 기록, 다음 실행에서 같은 기기·드라이버의 그 파이프라인은 만들지 않고 draw를 건너뜀(no_pipeline 경로, `g7-quarantine` 계수). 컴파일 시간·크기 기준 아님. sticky 래치는 그대로. 앱: 체크박스 "문제 파이프라인 격리"(기본 켜짐, 파일 `g7_lagfx_quarantine.txt`), 꺼짐이면 env 제거. **한계**: 첫 손실은 막지 못함(다음 실행부터); exec가 쓴 파이프라인 전부를 기록(과잉 격리 가능, 만료 없음 — 파일 삭제 또는 드라이버 버전 변경으로만 해제); 대기 중 exec는 다른 원인의 손실에도 기록될 수 있음; exec당 32개 초과분 미기록; 시험의 손실은 전부 lavapipe 주입 — **Turnip 실제 효과 미검증**.
- **Int64 실행 동등성(lagfx f9f5077)**: compute 모듈 98개를 원본/lowering/접기 끔 3가지로 lavapipe 실행, 출력 버퍼 비트 일치(정의된 입력 3002세트, 미정의 421세트는 접기 켬/끔만 비교). **결함 2건 발견·수정**: 부호 있는 32비트↔64비트 변환이 spirv-val에 거부되는 모듈을 냈음(bitcast로 수정). **남은 것(시험에 KNOWN으로 고정)**: 접기 끔 경로에서 64비트 상수로 구조체 멤버 선택 시 무효 모듈(접기 표 할당 실패 때만 도달); ExtractDynamic 결과의 64비트 변환은 거부("unsupported"); 범위 밖 상수 인덱스 ExtractDynamic은 접기 켬/끔 결과가 다름(원본도 미정의). 나눗셈·부동 변환 등 설계상 거부 연산, lavapipe 외 드라이버, AIR 번역기가 해당 경로를 실제로 내는지는 미확인.
- **시험 하니스 누수(lagfx ff3ab1a)**: `unmk()`로 제품 순서 해제. LeakSanitizer 보고 11/10/12/22/108 → 3/2/2/2/4. 남은 제품 측 2건(의도된 동작으로 보임): 컴파일 워커가 종료 시한을 넘기면 파이프라인 객체를 해제하지 않음(3024 B), 실패한 fence 대기 뒤 fence 미해제(192 B). 다른 8개 시험은 미수정.
- **통합**: lagfx d7e8d31(병합) meson 249 OK / 0 FAIL, pin 갱신. Henge JVM 전부 통과, 화면 시험·pvg·c1vm·소스 검사 통과.
- **하지 않은 것**: 541 결합 포맷 구현, -13 자동 재시도, 장치 재생성 설계, VBL 기기 판정, #15 Recovery(기기 내보내기 대기), 실제 기기 검증 전부.
- **205 (12/3 10:50, 10:22 검토문 b8cf0d40 처리 통합)**
  - **격리 v2(lagfx 03744f2)**: 키에 파이프라인 descriptor 해시(`desc=`, 첨부 포맷·샘플 수·블렌드·정점 배치) 포함, 라이브러리 빌드 해시(`lib=`)와 실행 id(`run=`), 줄당 영향 파이프라인 수 `n=`. 증거 수준: STRONG(`why=compile`, 그 파이프라인 컴파일 중 DEVICE_LOST)만 즉시 적용, SUSPECT(exec/pending)는 n=1이거나 서로 다른 2회 실행에서 기록된 경우만 적용, 나머지는 SUSPECT_PENDING(기록·계수만, 적용 안 함). 모드 `LAGFX_QUARANTINE_MODE`: apply만 건너뜀, 미지정·record는 기록 전용. v1 줄은 계수만 하고 적용하지 않음. **Henge 앱: 기본 OFF, "격리 기록만" / "격리 적용" / "격리 목록 초기화" 체크박스(전부 기본 꺼짐)**. 호스트 시험은 lavapipe 주입 손실뿐 — Turnip 실제 효과 미검증.
  - **병합(lagfx 7fe2405, meson 252 OK / 0 FAIL / skip 3(fixture·spirv-val 없음))**: agent/int64-b(구조체 멤버 인덱스·배열 길이 64비트 상수는 항상 32비트 OpConstant, ExtractDynamic 결과 변환 허용, 렌더 동등 약 199만 픽셀 비트 일치), agent/fmt541(`LAGFX_422F_RGB541=1` 옵트인 변환, 쓰기 반영 없음 — 의미 전부 가정), agent/gpucompat-msaa(MSAA 해결 3종·fetch 제거 대조·인덱스/인스턴스 draw). tests/meson.build 충돌은 양쪽 유지로 해결.
  - **화면 정책 v2**: 5초 읽기 실패를 제거로 보지 않음. 부트 프레임버퍼 복귀는 디스플레이 epoch 변경(게스트의 디스플레이 페이지 재공지) 또는 머신 리셋일 때만. 31개 시험.
  - **Henge pin**: LAGFX_SHA / G7_LAGFX_SHA → 7fe2405.
  - **하지 않은 것**: 제품 측 누수 2건 분류, -13 자동 재시도, Compute 204, 541 의미 검증, #15 Recovery, VBL 판정, 기기 검증 전부.
- **206 (12/3 12:10, 검토문 4b4167ab 처리)**
  - **#9/#11/#32 독립 GPU 시험 일괄 실행**: 기존 "GPU 호환 검사" 창의 "전체 일괄 + ZIP" 버튼(`G7GpuCompatBatch`). APK에 있는 드라이버(system, turnip, turnip-a8xx)를 차례로 한 번씩 실행, 드라이버별 요약(`summary.txt`) + 보고서를 ZIP 하나로 공유. 없는 드라이버는 "APK에 없음"으로 기재. JVM 시험 4건. 기기 실행 없음.
  - **#18 Compute 204건의 정체(에이전트 조사, ledger 1495·1037 인용)**: opcode 204개가 아니라 compute 세그먼트(type 1) 204개이며, `LAGFX_ARM64_COMPUTE`를 켜지 않아 `seg_unsupported`로만 센 값. 즉 "미지원 204건"이 아니었음. 태그 200/203/204/206/208/219는 디코더가 이미 처리, 201·230은 미지원, 205·207·209·210·217·218은 TAINT. 이 태그들이 실제 204건에 있는지는 로그 없음 → 레이아웃을 추측해 구현하지 않음. 대신 미적용 레코드를 태그별(unsup/taint/bad)로 세는 `g7-gpu-compute-unsup:` 줄 추가. 다음 기기 실행(Compute 실행 실험 켬) 1회로 최빈 태그가 나옴.
  - **#2 Qualcomm -13 자동 재시도(lagfx bb585d4, 기본 OFF)**: `LAGFX_PIPE_RETRY=1`일 때 원본·기존 변형이 -13으로 실패한 뒤에만 사다리 실행. 의미 보존 rung S1-sink·S2-dce·S3-idx32·S4-spv13, 근사 rung A1-undef0·A2-nanmax·A3-fetch0는 `LAGFX_PIPE_RETRY_APPROX=1`을 따로 켜야 하며 로그에 APPROX. 한도 rung 8·60 s, 키별 첫 성공 rung 캐시, DEVICE_LOST·다른 VkResult는 즉시 중단(sticky 래치 유지). 시험 7개(lavapipe 주입). **Adreno에서 어떤 rung이 성공하는지는 모름, 의미 보존 rung도 렌더 동일성은 미확인.** 앱: 체크박스 2개(기본 꺼짐).
  - **격리 키 일치 확인**: 동기 skip·비동기 컴파일 기록·exec 기록 모두 값 기반 같은 descriptor 해시(핸들 없음), 비동기 worker 일치는 기존 시험(arm64-quarantine-unit)이 검증. 수정 없음.
  - **디스플레이 epoch**: 다른 페이지 공지일 때만 증가, 같은 페이지 재공지는 `announces`로 따로 계수, vm.c 로그에 `epoch=`·`announces=`.
  - **통합**: lagfx de87c09 meson 253 OK / 0 FAIL / skip 3. Henge pin 갱신.
  - **하지 않은 것**: #15 Recovery(기기 내보내기 대기), Apple 로고 비교, 541 GPU 변환, 누수 2건 분류, 장치 재생성, COW 논리 읽기, 기기 검증 전부.
- **207 (12/3 13:50, 검토문 8301f33b: 001·004 NVRAM 비교 → Recovery 선택 시험)**
  - **근거와 한계**: 검토문은 사용자가 낸 001·004 부팅 환경 내보내기를 읽고 다음을 보고했다. 001 활성 NVRAM(세대 50, 뱅크 0xA80000): boot-command=recover, recovery-boot-mode=iboot, iboot-failure-reason=0x65, boot-volume 없음, auto-boot=true. 004(세대 19, 뱅크 0xA00000): 위 셋 없음, boot-volume=EF57347C-…:FE866C76-…:67A17420-…, auto-boot=true. ROM·AUX 크기·디스크 크기·GPT 배치 동일, 004에도 약 5 GiB RecoveryOSContainer 있음. **이 원본 내보내기 파일은 저장소·업로드 폴더에 없어 이 값은 인용이다(재확인 못 함).** 같은 방향의 공개 자료: 복원 마무리의 cleanup_boot_command가 recovery-boot-mode·iboot-failure-reason을 지우고 bless_system_volume이 boot-volume을 설정(공개 로그를 직접 확인하지는 못함). 즉 001은 복원 마무리 전 상태, 004는 마무리 후 상태라는 해석이 가능하나 **추정**이다.
  - **구현(`G7RecoveryExp`, 호스트 시험 17개 통과)**: COW 복제본의 AUX NVRAM만 편집. 단계 R0 기준(변경 없음) / R1 boot-command=recover / R2 recovery-boot-mode=iboot / R3 R1+R2 / R4 R3+boot-volume 제거 / R5 R4+iboot-failure-reason=0x65. 안전: ① G7CowClone.validate 통과한 COW 복제본만 ② 복제본 AUX가 기준 AUX와 바이트 단위로 같을 때만(초기화 안 한 복제본은 거부 → 매 시험이 같은 시작 상태) ③ G7NvramWrite.editAll(세대+1, 다른 뱅크, Adler, 나머지 항목 원본 바이트 유지) ④ 쓰기 전에 결과를 다시 읽어 세대·Adler·값 확인, 쓰다 실패하면 원래 영역 복구 ⑤ 새 변수는 auto-boot가 있는 섹션에, 기존 변수는 있는 섹션에 ⑥ boop-storage-*, krn.*, breadcrumbs, LocalPolicy, ROM, ECID는 건드리지 않음 ⑦ 기준 복제본·디스크는 쓰지 않음. 기록: `g7_recovery_exp.txt`(단계·diff·결과), 실행 자료 ZIP에 `recovery_exp.txt`로 포함.
  - **앱**: "Recovery 선택 시험 준비(COW 복제본의 AUX만 편집 · 실험)" 버튼. 편집 뒤에는 그 복제본을 **일반 부팅**으로 시작한다(G7BootMode의 Recovery·자동은 그대로 닫힘, 정식 기능으로 처리하지 않음). 소스 검사: G7NvramWrite 호출은 G7RecoveryExp만, G7RecoveryExp 호출은 활동만.
  - **모르는 것**: ① iboot-failure-reason 값의 형식(문자열 "0x65"인지 숫자인지) — 문자열로 가정, R5(마지막)에서만 사용 ② 새 변수가 어느 섹션에 있어야 iBoot가 읽는지 ③ 실제 기기에서 쓰기 결과를 iBoot가 받아들이는지(읽기 호환만 확인된 파서) ④ 004의 Recovery 이미지가 실제로 부팅 가능한지 ⑤ krn.zine의 역할(복사 금지).
  - **하지 않은 것**: 기기 부팅 시험 전부, 정식 Recovery 모드 개방, LocalPolicy·AVPBooter 분석.

## 208. 읽기 전용 내보내기 판정 수정 · APFS 인ode/xattr 진단 (adf71f3d, c071604a)

  - **원인(확인)**: 러너의 `--boot-env-export`는 `VERDICT:` 줄 없이 `ui_runner_vm_clone RESULT: OK, boot environment exported …`만 남긴다. 앱의 `G7CloneBoot.Run.verdict()`는 `VERDICT:` 줄만 보고 없으면 "결과 줄을 남기지 않고 끝남 · 비정상 종료 가능"으로 표시했다. 즉 정상 종료가 비정상으로 보인 앱 쪽 오판정.
  - **수정**: `RESULT:` 줄도 저장. 내보내기 `RESULT: OK`는 "읽기 전용 내보내기 정상 종료(VM 미생성·쓰기 없음)", `RESULT: FAILED …`는 "시작 전 거부/실패(VM 시작 안 됨)"로 구분. 결과 줄이 둘 다 없으면 기존처럼 비정상 가능. JVM 시험 2건 추가(OK→정상, FAILED→실패, "비정상" 문구 없음). 전체 호스트 시험 PASS 1110, 실패 0.
  - **APFS 진단(host/g7_bootenv.h)**: 크기 0·심볼릭 링크·decmpfs/ResourceFork 항목에 `inode_mode, inode_flags, dstream, uncompressed, xattrs, decmpfs, rsrcfork, symlink_xattr, target`을 출력. 호스트 시험 5건(tests/test_g7_bootenv.c test_inode_xattrs). 가설(미확인): arm64eBaseSystem.dmg 0 B는 심볼릭 링크 또는 dstream 없는 압축 파일이라 검사기가 크기를 0으로 읽은 것. 이 값은 다음 읽기 전용 내보내기에서야 확인된다.
  - **하지 않은 것**: 기기 검증 전부, Recovery 진입 구현 완료 주장, 새 NVRAM 쓰기 경로. #15는 "분석 중" 유지. 사용자에게 001/004 재추출을 요청하지 않는다(새 APK가 CI를 통과한 뒤 004 복제본 1회 내보내기만 필요).

## 209. 종료 코드 검증 · xattr 연결 시험 · boot-volume GUID 자동 대조 (ec0f8c36)

  - **종료 코드**: 내보내기 `RESULT: OK` 뒤 종료 코드가 0이 아니면 "성공 줄을 남긴 뒤 비정상 종료 · 결과 신뢰 불가"로 표시(정상 종료로 보지 않음). 회귀시험 추가(OK 줄 + 종료 코드 139). 전체 JVM PASS 1111, 실패 0.
  - **xattr 연결**: 이미 직전 inode의 object id가 같을 때만 붙도록 되어 있었다. 다른 id의 xattr가 붙지 않는 시험 추가. 실제 IPSW 복원 디스크에서의 B-tree 순회 순서는 여전히 미검증(단위시험은 합성 자료).
  - **boot-volume GUID**: 검토문의 004 값으로 확인된 규칙 — NVRAM 문자열은 바이트 순서 그대로, GPT 출력은 앞 3개 필드(4·2·2바이트)가 뒤바뀜. 종류 GUID·파티션 GUID는 변환하면 일치, 세 번째 볼륨 그룹 UUID는 **변환하지 않고** 그대로 일치. `g7be_guid_swap()`과 내보내기 줄 `boot-volume-check type_gpt= part_gpt= group_uuid= part_in_gpt= type_in_gpt=`(디스크 GPT에서 실제로 찾았는지 자동 대조)를 추가. 호스트 시험으로 검토문 값(EF57347C… ↔ 7C3457EF…)을 확인. 이는 검토문에 적힌 값을 근거로 한 변환 규칙이며, 제가 원본 로그를 다시 읽은 것은 아니다.
  - **하지 않은 것**: 004 System Recovery 경로(02BEDC07…)와 LocalPolicy·심볼릭 링크의 자동 대조, Update 볼륨 로그 분석, BaseSystem.dmg 실제 데이터 읽기, Recovery 선택 기능 구현(#15 분석 중 유지), 모든 기기 검증.

## 210. 통합 읽기 전용 진단: Recovery 대상 대조 · BaseSystem 데이터 읽기 · Update 로그 · NVRAM 후보 · 판정 매트릭스 (25ca213f)

이번 변경은 **진단 기능**이며 Recovery 선택 기능의 구현·완성이 아니다(#15 분석 중 유지). 모두 호스트 합성 fixture로만 시험했고 실제 IPSW 복원 디스크·기기에서는 확인하지 않았다. `host/g7_bootenv.h`의 새 출력 줄(전부 읽기 전용, 아무것도 쓰지 않음):
  - **xattr를 object id 기반으로 수집**(`G7BeXa`): 순서·leaf 경계·다른 id가 끼어드는 경우에 의존하지 않고 순회 뒤 같은 id의 inode에 붙임. inode보다 먼저 온 xattr, 복수 xattr, 스트림 xattr, 고아 xattr(셈만 하고 붙이지 않음) 시험. decmpfs 헤더(유형·압축 해제 크기)를 읽음. `apfs-vol-tree`에 `xattrs=… xattr_orphans=…` 추가.
  - **`recovery-image`**: `…BaseSystem.dmg` 항목마다 종류·데이터 위치(extents/symlink/compressed-decmpfs/no-data-stream)·논리/저장 크기·extent 수와 바이트·앞 64 KiB 해시·앞 8바이트·UDIF 꼬리 `koly` 확인·암호화 표시·읽기 실패 여부. 심볼릭 링크는 같은 볼륨 안에서 대상을 따라가(상대/절대, `..`, 최대 8단계) 대상도 같은 줄 형식으로 검사. 전체 복사는 하지 않음. 압축(decmpfs/rsrc)된 데이터의 실제 압축 해제는 하지 않는다(확인 불가로 표시).
  - **`recovery-target` / `recovery-target-boot`**: Preboot의 `/<UUID>` 디렉터리마다 어느 볼륨의 uuid/그룹에 해당하는지, `boot/<hash>` 디렉터리 수, 각 hash의 BaseSystem 유무·크기, LocalPolicy 파일 수, 검토문이 적은 System Recovery UUID(3D3287DE-280D-4619-AAAB-D97469CA9C71)와 같은지, 예상 rp0 경로(`rp0_candidate`). 경로에 쓰이는 이름은 안전 문자만 남김.
  - **`boot-volume-check`**: 원본 GUID 3개, 정규화(앞 3필드 바이트 교환) 값, GPT 종류·파티션 일치와 인덱스, **교환 없이도 일치하는지**(인코딩 가정 점검), APFS 컨테이너 일치, 볼륨 그룹 일치(그룹 UUID는 교환하지 않음; 현재 확보한 사례에 맞는 규칙이며 모든 환경에서의 인코딩은 미검증), Recovery 대상(Preboot 그룹 디렉터리+boot hash) 일치. 뱅크마다 값이 다르면 `banks_differ=yes`.
  - **`update-file` / `update-text`**: `restore.log`(뒤 256 KiB 안에서 error·fail·recovery·bootstrap·result 등을 포함한 줄과 마지막 15줄, 최대 90줄)와 `last_update_result.plist`(XML이면 줄, 이진이면 문자열만; 최대 80줄)를 이스케이프해서 출력. 크기·해시·읽은 구간 표시.
  - **`nvram-recovery-plan`**: 가장 높은 세대 뱅크의 boot-command·recovery-boot-mode·boot-volume·iboot-failure-reason·boot-breadcrumbs·failboot-breadcrumbs의 현재 상태(없음/있음·길이·섹션)와 검토문이 적은 001 후보값. `verified_on_device=no write=none(read-only)`로 표시, 어떤 값도 쓰지 않음.
  - **판정 매트릭스**: RESULT×종료 코드 7조합 JVM 시험(OK/0 정상, OK/1·139 비정상, FAILED/0·1 실패, 결과 없음/0 확인 불가, 결과 없음/137 비정상). 정상 문구는 ①프로세스 정상 종료 ②내보내기 성공 줄 확인 ③분석 결과 정확성은 판정하지 않음을 구분해서 표시.
  - 호스트 시험: bootenv 시험 통과(fixture A/B, 훼손 사본 60개 ASAN/UBSAN), 런처 JVM PASS 1118, 소스 규칙 OK.
  - **알 수 없는 것**: 실제 004에서 BaseSystem 0 B가 심볼릭 링크인지 압축인지 데이터 스트림 누락인지(다음 읽기 전용 내보내기 1회), 압축 파일 내용, 실제 복원 디스크에서의 B-tree 순회, iBoot가 편집 변수를 따르는지, 변수값 형식.

## 211. 압축 BaseSystem 진단 보강 · Recovery 시험 부팅 준비(R3 기본·NVRAM 백업/되돌리기·단계 요약) (77f05d1b, cdb92a57)

검토문 두 건을 받았다. **원본 내보내기 ZIP은 업로드에 없어 수치(1,257,562,411 B, decmpfs_type=8, 02BEDC07…, NVRAM 세대 19/18 등)는 모두 검토문 인용값이며 제가 다시 읽은 것이 아니다.** 인용값이 맞다면 BaseSystem 0 B는 일반 데이터 스트림이 없는 LZVN 리소스 포크 압축 저장 방식으로 설명되며(검토문의 해석), 도구의 출력(`decmpfs_type=8, dstream=no, rsrcfork=1, xattr_stream=1`)과 모순되지 않는다. 이미지 전체 무결성은 아직 아무도 검증하지 않았다.
  - **도구 결함 3건 수정(검토문이 지적한 것이 실제로 내 코드의 범위 문제임을 코드로 확인)**: ① `recovery-target`이 컨테이너별로만 대조해 `matches=none` → 이제 모든 컨테이너를 모은 뒤(`g7be_recovery_report`) Preboot 디렉터리·소유 볼륨·BaseSystem 이미지·SystemRecovery 링크를 컨테이너를 가로질러 연결(`match_container`, `preboot_dir_in`, `image_part`, `recovery-link`). ② Preboot에서 `System` 같은 디렉터리를 부팅 해시로 오인 → 이름이 전부 16진수·12자 이상일 때만 해시로 취급. ③ 압축 파일의 크기 표시 → `logical_size`, `datastream_size`, `rsrc_stored_size`를 분리하고, decmpfs type 8이면 리소스 포크 스트림의 앞 오프셋 표(`chunks`, `first_offset`, `expected_first`, `last_within_fork`)만 읽어 **형태가 맞는지** 확인(압축 해제는 하지 않으며 `decompress=not-attempted`로 표시, 읽기 실패 `read_failed`와 구분). 합성 fixture에 decmpfs type 8 + 리소스 포크 스트림 파일을 추가해 시험(디스크3 이미지가 디스크2 Preboot·디스크1 볼륨과 연결되는지 포함). 실제 Apple 이미지의 오프셋 표 배치(처음에 (청크+1)개의 u32 오프셋)는 문서 기반 가정이며 기기 확인 전이다.
  - **Recovery 시험 부팅 준비(앱)**: ① 준비 대화상자 기본 단계를 **R3**(boot-command=recover + recovery-boot-mode=iboot를 한 번에, 001 상태 재현)으로 — 실패하면 R1·R2로 원인 분리. ② 편집 전 NVRAM 영역 1 MiB만 백업(`g7_recovery_nvram_backup_<복제본>_<시각>.bin`, 33 MB AUX 전체는 복사하지 않음; 복제본 AUX가 기준과 같을 때만 편집하므로 시작 상태도 기준과 같음). ③ 버튼 "Recovery 시험 NVRAM 되돌리기": 백업이 유효한 NVRAM(Adler)일 때만, 영역만 되돌린 뒤 다시 읽어 비교하고 틀리면 원상 복구. ④ 준비한 복제본은 '복제본 부팅 시작' 대화상자에서 미리 선택됨. ⑤ 게스트 디스크 쓰기는 COW 차등 디스크에만 기록되고 기준 복제본은 바뀌지 않음(디스크까지 되돌리려면 COW 복제본 초기화; NVRAM 되돌리기는 디스크를 되돌리지 않음). ⑥ 실행 자료 ZIP에 `recovery_stages.txt`: 그 실행 로그에서 커널 명령줄, rp0 경로의 UUID·부팅 해시, 패닉 줄 수, 마지막 프레임·생존 줄을 읽기만 해서 요약하고 로그로 알 수 없는 것(Recovery kernelcache 로딩, 사용자 공간 실행, 'Choose Startup Disk' 여부)을 명시. 정식 Recovery 모드(G7BootMode)는 계속 닫힘; 변수값은 검토문이 적은 001 후보값이며 iBoot가 따르는지는 미확인.
  - **기존 결함 1건 발견·수정**: ZIP 검증기가 최상위 `recovery_exp.txt`, `bootenv/`, `screen_history/` 멤버를 허용하지 않아, 그런 멤버가 든 실제 내보내기는 "ZIP PROBLEMS"로 보였을 것이다(시험 ZIP에는 그런 멤버가 없어 지금까지 드러나지 않음). 허용 이름에 추가하고 시험함.
  - 호스트 시험: bootenv 시험(gcc·clang) 통과, JVM 1133 통과, 소스 규칙 OK. `G7ExecActivity`는 호스트에서 컴파일할 수 없어 안드로이드 심볼을 제외한 문법 오류만 점검했으며 컴파일은 CI가 확인한다.
  - **하지 않은 것**: 004에서의 실제 Recovery 부팅(기기), LZVN 압축 해제, 001 recoverylogd 로그 읽기 추출(Hardware 볼륨, 4.3 MB; 다음 작업), LocalPolicy 서명 검증, Recovery 모드 정식 개방.

## 212. 복제본 선택 화면 통일 · Recovery 부팅 대화상자 통합 · R3 첫 기기 실행(clone-005) 기록 (사용자 업로드 g7_export 20261203-155355-773)

**기기 실행 자료(제가 직접 읽음)**: 715908a APK, clone-005(기준 clone-004), R3(boot-command=recover + recovery-boot-mode=iboot) 적용 뒤 일반 부팅 180초. `recovery_exp.txt`: NVRAM 활성 세대 19→20, 뱅크 0→0x80000, 49바이트 변경 2구간. 부팅 로그: iBootStage1·2 도달, 커널 인자가 **`-rootdmg-ramdisk root-dmg=file:///67A17420-91D0-487B-95B9-87773AA78C4D/boot/50C967CF…/usr/standalone/firmware/arm64eBaseSystem.dmg`**(218바이트). 004의 평소 부팅은 인자 없음(cmdline_len=0)이었으므로 **NVRAM 편집이 부팅 경로를 BaseSystem 루트 쪽으로 바꾼 것은 로그로 확인됨**. 단, 가리킨 디렉터리는 검토문의 System Recovery(3D3287DE…/02BEDC07…)가 아니라 UUID 67A17420…·해시 50C967CF…(004의 일반 부팅 `krn.zine` 해시와 같은 앞부분)이다. 이 경로가 004의 어느 볼륨인지, 그 디렉터리에 BaseSystem이 있는지는 이 로그만으로 모른다. 커널 첫 관측 4초·사용자 영역 7초(추정)·화면 30초, 화면 프레임 1,773(PVG 면 1,589), guest_panic=0, 디스크 쓰기 781회(COW 변경분만). **화면이 Recovery/Choose Startup Disk인지는 로그로 판정할 수 없고, 기기 화면 관찰이 필요하다(사용자 보고 대기)**. 내보내기에는 화면 PNG가 없다.
  - **도구 결함 1건 수정**: `recovery_stages.txt`가 `guest_panic=0`이 든 VERDICT 줄을 패닉으로 세어 `panic_lines=1`로 잘못 표시했다. `guest_panic=0`은 제외. 또 `root-dmg=` 형태의 경로(`-rootdmg-ramdisk`)를 읽지 못해 `rp0=-`로 나왔다 — 이제 `rp0=`와 `root-dmg=` 둘 다 UUID·부팅 해시로 파싱(실제 이 줄을 시험에 넣음).
  - **UI**: 공통 선택 화면 `G7ClonePicker`(라디오·테두리·"자세히" 접기·하단 "선택된 …: 이름") — COW 만들기(기준 복제본 고르기, 별도 "COW 복제본 생성" 버튼, 선택 전에는 만들지 않음), 복제본 부팅, Recovery 대상 선택에 적용. 행에는 이름·복원 상태·실제 용량·생성 시각 한 줄만, 부팅 로그·파티션 요약은 "자세히" 안. 한 줄 문구는 순수 함수(`G7CloneHistory.briefLine`)로 시험. COW 생성 중 진행 표시, 완료 시 신규 이름·기준·실제 사용 용량 표시, 신규 COW가 Recovery 부팅 대화상자에서 자동 선택.
  - **버튼 이름**: "Recovery 부팅 (실험 · COW 복제본만)"(대화상자에서 대상·시험 방식 R3 선택, 시작 시 NVRAM 1 MiB 자동 백업 후 설정 적용), 적용이 성공하면 같은 복제본이 선택된 부팅 대화상자가 "Recovery 부팅 시작" 단추로 열림(부팅은 그 단추를 눌러야 시작), "기존 부팅 설정 복원". 내부 시험 단계 이름(`G7RecoveryExp.LEVELS`)과 로그 형식은 바꾸지 않음. 한 번에 부팅까지 이어지는 완전 통합은 부팅 옵션이 많아 하지 않았다(두 대화상자).
  - 호스트: JVM 전체 통과(새 시험: 한 줄 문구 3, 단계 요약 2), 소스 규칙 OK. `G7ExecActivity`·`G7ClonePicker`는 호스트에서 컴파일하지 못해 CI가 확인한다.
  - **하지 않은 것**: 실제 Recovery 화면 확인, 67A17420/50C967CF 경로가 004의 어느 볼륨인지 확인(읽기 전용 내보내기 필요; 새 내보내기는 요청하지 않음 — 이 실행의 `--boot-env-auto` 자료는 ZIP에 없음), R1/R2/R4 분리, recoverylogd 추출.
  - **검토문 반영(16:05, 사용자 관찰 포함)**: 사용자 보고로 R3 뒤 clone-005가 RecoveryOS 화면(1920×1080, 한국어 선택, 방향키 입력)에 도달. 이 로그와 부합하는 것: 커널 인자 변경, 마지막 프레임 1920×1080, 키 이벤트 58개 전달·게스트 소비 yes, 마우스 102개 전달. 화면 내용 자체는 로그로 판정하지 못하므로 사용자 관찰에 의존. 아직 미검증: Recovery 메인 메뉴, 네트워크·사운드(이번 실행 꺼짐), 일반 macOS 부팅. 완전 초기화 상태 연속 설치 시험도 없음. #15는 분석→부분 구현(15/8)으로 옮김; 완료 처리 안 함.

## 213. 검토문(16:23) 반영: 일반 부팅 정체 분석 · Recovery 부팅 한 흐름 · 항목 재분류

**일반 부팅 정체 분석(올려 주신 기존 로그 전수 확인, 새 시험 요청 없음)**: 업로드된 g7_cboot 로그 중 clone-004 일반 부팅 2건(11/29 두 번, 12/1 한 번)과 clone-001·003 일반 부팅까지 **전부 `stop_kind=time-limit, uptime_s=180`(일부 300)으로 끝났다.** 즉 지금까지 어떤 일반 부팅도 "게스트가 멈춰서 끝난" 것이 아니라 **시간 제한 종료**이고, 3분으로는 macOS가 끝까지 가는지 알 수 없다. 12/1 004 일반 부팅(g7_cboot_1796100047892)과 12/3 005 Recovery 부팅(…1796280835773)의 같은 패턴: 프로세스 RSS가 30~40초에 약 2.75 GiB(최대)에서 60~120초에 약 1.1 GiB로 떨어지고 swap이 1.7~1.9 GiB로 늘며, 게스트 실행 속도(`stats` blocks/s)가 0.1~0.25 M/s에서 0.01 M/s로 떨어진다. 폰 전체의 사용 가능 메모리 최저 약 850~900 MiB(`g7-mem`). 004 일반 부팅에서는 마지막 약 37초 동안 gfx 채널이 조용했고 마지막 화면은 부팅 프레임버퍼(640×1136, 진행 막대)였으며 마지막 PC 샘플 둘은 같은 커널 PC. **읽을 수 있는 것**: 메모리 압박(swap 재탐색)으로 게스트가 매우 느려진 패턴이 두 실행에서 같다 — 키보드 반응 지연의 후보이기도 하다. **읽을 수 없는 것**: 이것이 일반 부팅 정체의 원인인지, 단순히 느린 것인지(180초 제한 때문에 구분 불가). 원인으로 확정하지 않는다. #39(RAM·Swap)에 이 측정을 반영.
  - **구현**: ① `recovery_stages.txt`에 `progress:` 블록(종료 이유, 게스트 blocks/s 처음·최대·마지막, 프로세스 RSS 최대·마지막·swap 최대·폰 사용 가능 메모리 최저, gfx 채널 정지 시간, 메모리 압박 패턴 여부 — 숫자만 복사하고 "멈춤"이라 단정하지 않음). 두 실제 로그로 확인(위 수치가 출력됨). ② 부팅 대화상자의 실행 시간 기본값을 일반 15분·Recovery 10분으로(전에는 3분; 사용자가 3분을 고를 수 있음).
  - **Recovery 부팅 한 흐름**: 대화상자 한 개에서 대상(자동 선택) 확인 → "Recovery 부팅 시작" 한 번으로 NVRAM 백업 → R3 적용 → 부팅 시작(기본값: 기억된 옵션 · GPU ON · JIT 256 MiB · 10분). R1~R5 시험 방식은 "고급 설정(개발자용)" 안으로. 쓰기 동의는 이 대화상자의 문구(COW 변경분·NVRAM만, 기준 복제본은 쓰지 않음)와 시작 단추로 대체하고 일반 부팅 대화상자의 동의 체크는 그대로 시작 때 꺼져 있음(소스 규칙 유지). 부팅 대화상자는 자동으로 열려 같은 복제본으로 시작한다(깜박임).
  - **재분류(근거 있는 것만)**: #19 분석 중→부분 구현(기기에서 PVG 면 1,589장 게시·Recovery 화면 관찰). #15는 이미 부분 구현. #22는 키보드 실사용 성공을 근거로 남기되 마우스 클릭 반응·지연 미측정이라 부분 구현 유지. #42는 004→005 생성·독립 AUX·차등 쓰기(781회)·부팅까지 기기 성공, **남은 검증**: 초기화·삭제의 기기 실행, 기준 복제본이 실행 뒤에도 바이트 동일한지 확인, 같은 기준 복제본의 동시 실행 거부. #13은 원본 ZIP·Java 메뉴 기기 실행 없이는 완료 불가(조건: G7BootEnvCompare 기기 1회), #17은 clear-only 판정 기준 확정 전 완료 불가. **#34 Gamma·#40 GPU 실행 완료율은 이 대화에서 근거 자료를 새로 보지 못해 분석 중 유지**(#40은 이 Recovery 실행에서 submit 실패 0이지만 완료율 비교표는 별도). 완료 14건은 그대로 — 건수를 늘리지 않음.
  - **검토문의 004 경로 표(disk2 Recovery 볼륨 idx=2 = 67A17420/50C967CF)**: 제 손에 004 APFS 내보내기 원본이 없어 직접 대조하지 못했고, 이전에 인용값으로 기록한 위치(disk3 RecoveryOSContainer 3D3287DE/02BEDC07)와 이 표가 서로 다르다. 어느 쪽이 맞든 R3 부팅이 이 경로의 BaseSystem으로 RecoveryOS 화면까지 갔다는 사실은 로그·사용자 관찰로 유지한다. 대조는 해당 내보내기 ZIP이 있으면 한 번에 가능.
  - **하지 않은 것**: IPSW 다운로드→복원→부팅 4단계 통합 흐름(기존 기능 연결 설계만 필요, 이번 변경에는 없음), Qualcomm -13 독립 재현 시험, 입력 지연 분해 측정(10 fps 게시·입력 전달·GPU 지연), 20/30/60 fps 게시 비교, 일반 macOS 부팅 완주(15분 실행은 사용자 기기 시험 필요).

## 214. 메모리 압박 계측(매핑별) · 단계 4 "macOS 부팅(자동 준비)" · R3 중복 적용 인식 · 경량 프리셋 (d7a6c0d9, e9ee059e)

검토문 두 건을 받았다. 기존 자료에서 정정할 것을 먼저 기록한다.
  - **Recovery 경로 정정(검토문 수용)**: 004 내보내기에는 두 경로가 모두 있다 — disk2 설치 OS 대응 Recovery(67A17420…/50C967CF…)와 disk3 System Recovery(3D3287DE…/02BEDC07…), 두 BaseSystem 모두 논리 1,257,562,411 B·decmpfs type 8. R3는 첫 번째 경로를 골랐다. ledger 213에서 "서로 다르다"고 쓴 부분은 모순이 아니라 서로 다른 두 경로다. 내보내기 원본은 제 손에 없어 이 표는 검토문 인용이며 직접 대조하지 않았다.
  - **#34·#40**: 새 자료가 없다는 이유로 기존 근거를 빼지 않는다. #34는 LUT 읽기·체크섬 일치 확인됨/실제 적용·화면 정확성 미검증, #40은 기기 Draw 성공률 측정됨/렌더링 정확성·여러 앱 완료율 미검증으로 상태 문구에 반영(분류는 그대로).
  - **사용자 시험 지시 모순 정정**: "복제본 재생성 요청 안 함"은 004·005를 다시 만들지 않는다는 뜻이고, 일반 부팅용 새 COW는 기준 clone-004에서 앱이 새로 만든다(005는 건드리지 않음). 이번 변경에서는 이것을 앱이 자동으로 한다(아래).
  - **실행 시간 옵션**: 30분(1800 s)·1시간·제한 없음(0)은 이미 선택지에 있었다(`RUN_SECONDS_CHOICES = 180·300·600·900·1800·3600·0`). 새로 추가한 것이 아니다. 화면 변화가 없다는 이유로 자동 종료하지 않으며(그런 규칙이 코드에 없음), 안전 조건은 기존 메모리·프로세스 종료 감시 그대로.
  - **메모리 압박은 15분으로 해결되지 않는다는 지적 수용**. 인과는 미확정(blocks/s는 유휴·작업 종류에 따라서도 변함). 수치 표기: 2,816/1,126 MiB 같은 대표값은 서로 다른 시점의 값이라 정밀 비교가 아님.
  - **구현(메모리)**: `host/g7_mem.h`에 `/proc/self/smaps` 매핑별 집계 추가 — 30초마다 `g7-mem-map:` 줄로 가장 큰 6개 매핑의 크기·상주·swap·권한·이름(경로 없이 마지막 부분 24자). 게스트 RAM·JIT 영역·공유 메모리·GPU를 하나의 RSS 숫자에서 분리해 읽고, shmem이 게스트 RAM과 중복 집계인지(같은 매핑의 다른 보기인지)도 이 줄로 판단한다. 실행 자료의 `progress:`가 마지막 표본의 상위 매핑을 복사한다. **기존 계측이 `pswpin=?`로 나온 이유는 아직 확인하지 못했다**(/proc/vmstat·PSI 읽기 권한 추정, 미확인) — 대체 지표(스레드별 majflt·cpu_ms, 매핑별 swap)가 이번 줄로 생겼다. 호스트: 합성 smaps 시험·실제 smaps 읽기·clang -Werror 컴파일 통과, 기기 미확인.
  - **구현(단계 4)**: 설치 화면 단계 카드에 "macOS 부팅 (복제본·COW 자동 준비)" 버튼(설치 쌍이 정상 완료 상태일 때만). 복제본이 없으면 기존 복제 창으로 복제(자체 동의·진행 표시)한 뒤 끝나면 이어서, 있으면 기준 선택 → 새 COW 생성 → 새 COW가 선택된 부팅 대화상자가 15분 기본값으로 열림(부팅 시작 단추가 동의). 기존 기능만 연결, 새 엔진 없음. 설치 다운로드·준비·복원은 이미 같은 화면의 ①②단계로 구현돼 있고 복원 완료 뒤 부팅 메뉴로 이동하는 동작도 기존. **하지 않은 것**: 단계별 실패 원인 표시·재시도·이어서 실행을 하나의 상태 기계로 묶는 일(현재는 각 기존 창이 각자 보여 줌), 한 화면 전체 진행률.
  - **구현(R3 중복 적용)**: 이미 R3(또는 R1·R2)이 적용된 COW 복제본에서 "Recovery 부팅 시작"을 다시 누르면 활성 NVRAM을 읽어 이미 같은 값이면 백업을 덮어쓰지 않고(편집된 상태가 좋은 백업을 대체하는 사고 방지) 초기화도 요구하지 않고 바로 부팅. 시험: R3 적용 뒤 R3·R1·R2 인식, R4·R0·기준·짧은 AUX·잘못된 단계는 불인식, 복원 뒤 불인식.
  - **구현(경량)**: 부팅 대화상자 프리셋에 "경량(진단 끔)" 추가("일반 실행용"과 같지만 Draw 진단도 끔, GPU 실행은 유지) — 진단 비용 A/B용. 프리셋·되돌리기의 실행 시간도 15분(Recovery 10분)으로 맞춤(전에는 3분으로 되돌아갔음). 실제 메모리·속도 영향은 기기 비교 전까지 모른다.
  - 호스트: JVM 전체·mem 시험·소스 규칙·clang 컴파일 통과. 기기 미확인, CI 결과는 아래 보고.
  - **하지 않은 것**: Qualcomm -13 독립 재현·수정(Adreno 기기가 있어야 재현 가능, 호스트에서 대체 불가), 입력 지연 단계별 계측, 화면 게시 20/30/60 fps 비교(메모리 부담 포함), LMKD·PSI 대체 계측, 일반 macOS 부팅 완주.

## 215. 개발 방향 재조정: 영역 A~E · 기기·드라이버 검증표 · 화면 갱신 속도 선택 (d76ab9ad)

검토문의 방향(메모리를 전체의 선행 조건으로 두지 않고 5개 영역을 병렬로 추진)을 수용한다. 메모리 계측은 E 영역의 한 항목이며 A·B·C·D의 시작 조건이 아니다.
  - **새 문서** `docs/research/device-driver-matrix.md`: 42개 과제와 별도로 ① 영역 A~E ↔ 과제 대응, ② 기기×드라이버 검증표(원장 근거가 있는 칸만; 검토문 표와 다른 칸 2개는 근거를 적음), ③ 영역 D 미구현 목록. 앞으로 보고는 A~E별로 구현·호스트·CI·기기를 나눠 쓴다.
  - **구현(영역 B)**: 부팅 대화상자에 "화면 갱신 속도" 10/20/30/60 fps(러너의 공유 메모리 게시 간격 100/50/33/16 ms, 10 fps는 러너 기본이라 명령줄에 아무것도 넣지 않음). 기억하지 않음. 기존 "빠른 화면 게시" 체크와 함께 쓰면 속도 선택이 우선. 기기에서 어느 속도가 입력 반응과 메모리 부담에 어떻게 나오는지는 미확인(10 fps 제한이 지연의 원인인지도 미확인 — 앞선 두 실행에서는 게스트 속도 저하가 먼저 관찰됨).
  - **정정**: 검토문이 "Dynamic Rendering 가능하면 Legacy에 고정하지 않기"를 요구했는데, 라이브러리는 이미 장치가 동적 렌더링을 지원하면 그 경로를 쓰고 없으면(S8) 레거시를 쓰는 분기를 가진다(ledger 285~316). 다만 미전환 호출부는 동적 렌더링 전용이라 S8 가속이 끝난 것은 아님.
  - **하지 않은 것(영역 D·C)**: 드라이버 자동 선택, 외부 Turnip 불러오기(무결성·ABI 검사 포함), Lavapipe 앱 선택지, Dynamic/Legacy 사용자 선택, Y700 GPU 식별 분기, S26 A8xx Turnip 빌드 확보·시험(이번 환경에서 외부 빌드 확인 불가), Qualcomm -13 독립 재현·수정, GPU 도구 확대. 이들은 외부 드라이버 파일·Adreno 기기 실행이 필요해 이번 호스트 작업으로는 구현·검증할 수 없었다. 다음 작업으로 가장 작은 것부터(드라이버 자동 추천 표시, 외부 드라이버 파일 검증기) 진행한다.
  - 호스트: 소스 규칙 통과. APK 컴파일은 CI.

## 216. 검토 ffdd5892 수용: 개발 영역별 실제 구현 (B·D·E) + 직전 커밋의 컴파일 오류 정정

수용한 지적: ledger 215는 관리 문서 중심이었고 구현은 fps 선택 한 건뿐이었다. launcher 시험이 100초 제한으로 끝나지 않은 것을 통과로 세지 않는다.
  - **정정(중요)**: 215의 `25dd84d`는 `G7ExecActivity`에서 `fpsSel`을 선언 앞에서 쓰는 컴파일 오류를 담고 있었다(같은 문장 줄에서 먼저 쓰고 뒤에서 선언). 소스 규칙 검사는 컴파일하지 않아 통과했고 APK는 CI Gradle에서만 컴파일된다. 선언을 앞으로 옮겨 고쳤다. 따라서 `25dd84d`의 APK 빌드는 실패할 수 있다(CI 결과 확인 전).
  - **launcher 시험**: 제한 없이 끝까지 실행해 `ALL PASS`·`^FAIL` 0건·종료코드 확인(변경 전 상태 기준; 이번 변경 후 재실행은 이 항목의 마지막에 결과 기록).
  - **B**: 화면 갱신 속도를 마지막 선택값으로 저장(기본 10 fps), 10 fps 초과를 고르면 "빠른 화면 게시" 상자보다 우선한다는 안내를 라벨에 표시(상자 자체는 유지: 파일 게시 간격도 같이 바꾸는 기존 기능).
  - **D**: 외부 GPU 드라이버 추가·선택(`G7ExternalDriver` + 러너 `vk_turnip.c`의 `ext-<hex12>.so` 경로). 호스트: 순수 검사기 시험 16건 통과(AArch64·ET_DYN·ICD 내보내기·비정상 파일 거부·같은 파일 중복 가져오기·한도 초과), 러너 C는 `clang -Wall -Werror -fsyntax-only` 통과. 미검증: `G7ExecActivity` 컴파일(CI), Android에서 해당 파일 적재(`dlopen` 정책·SELinux), 외부 드라이버로 부팅.
  - **E**: 입력~새 화면 게시 지연 계측(`host/g7_lat.h`, 시험 11건 `tools/g7-lat-test.sh` 통과, 러너 구문 검사 통과). 기기 값 없음.
  - **보고 도구**: `tools/report-status.sh`가 관리 문서 표에서 42건의 이름·상태를 읽어 집계한다. 표 행으로 세면 완료 14 · 검증 대기 6 · 부분 구현 14 · 분석 중 8(합 42)이며, ledger 214의 14/5/16/7과 맞지 않는다. 표를 기준으로 삼고 원인(분류 차이)은 따로 확인한다.
  - **정정(검토문 4절 관련)**: 독립 재현 실행기(`G7PipeRepro`, 축소 사다리·매트릭스·`--draw`)와 -13의 기기 재현은 이미 있다(ledger 77~78, 836, 1214). "독립 재현 실행기 미구현"은 사실과 다르다. 이번에도 미착수인 것은 -13의 원인 수정이며, 그 작업은 셰이더 축소·대체 변형 쪽에서 계속한다.
  - **하지 않은 것**: GPU ID 기반 자동 선택, 외부 드라이버의 호환 검사·재현기 선택지, Lavapipe 앱 선택지, Dynamic/Legacy 사용자 선택, Y700 세대 분기, 설치 상태 기계(이어하기), 화면 확대·전체화면 개선, 네트워크·사운드, RAM 절감 구현.

## 217. 검토 dbe3280d 수용: 기술 장애 돌파 방안 (제시된 방법과 현재 반영 상태)

검토문이 지적한 "진단·문서만 늘고 돌파가 적다"는 점을 수용한다. 아래는 제시된 방법을 저장소와 대조한 결과이며, 해결된 것은 하나도 없다.
  - **확인한 사실(원장 기준)**: -13의 두 유형(Uber fs 255,588 B + raster_order ON / attachment_clear_frag_lph fs 444 B + raster_order OFF, color_write_masks `0 15 15 15`)은 이미 별개로 기록돼 있다(ledger 1300행). 444 B 번들은 lavapipe에서는 3/3 빌드 성공이라 호스트로는 재현되지 않는다. #9~#11·#32의 독립 실행 기능은 구현돼 있고 기기 실행이 없는 상태다.
  - **A 일반 부팅(구현)**: 복제본 NVRAM에 `boot-args=-v serial=3`을 쓰는 새 시험 단계 `V1`을 Recovery 시험 선택 목록(고급)에 추가했다. 대상은 COW 복제본의 NVRAM 영역뿐이고 기존 백업·되돌리기 경로를 그대로 쓴다. V1은 Recovery가 아니라 일반 부팅 대화상자로 이어진다. 호스트 시험 2건 추가. **미검증**: 이 게스트 펌웨어가 `boot-args`를 실제로 커널 명령줄에 넘기는지(Boot Policy 필터링 가능성)는 기기 로그의 cmdline로만 알 수 있다. 시리얼 출력이 앱 로그에 잡히는지도 미확인.
  - **A GPU OFF·Turnip 비교**: 기존 부팅 대화상자의 GPU 체크와 드라이버 선택(+ 이번의 외부 드라이버)으로 A1~A3 조건은 만들 수 있다. 새 코드는 없다.
  - **C 444 B 우회 후보(미구현)**: attachment clear 전용 셰이더를 `vkCmdClearAttachments`(감쇄 대상 attachment만 선택)로 바꾸는 방법. 내 판단으로는 Vulkan의 clear 명령은 color write mask의 영향을 받지 않으므로 mask 0인 attachment 0을 제외하고 1~3만 지우면 같은 결과가 될 수 있다(규격 문장은 아직 확인하지 않았다 — 구현 전에 Khronos 명세 확인 필요). scissor·렌더 순서 동일성 검증 후에만 대체한다.
  - **C SPIRV-Tools**: `spirv-val`/`spirv-opt`/`spirv-reduce`가 이 환경에 있는지, 기존 축소 사다리(`pipeline_reduce`)와 어떻게 연결되는지 미확인. 원장 78행: spirv-opt 자산 10개는 APK에 들어 있지 않아 사다리에서 "CRASH"로 표시됨(미실행).
  - **D 외부 드라이버**: 커뮤니티 A8xx 빌드(AdrenoToolsDrivers 등)를 앱에 추가하는 경로는 ledger 216의 외부 드라이버 가져오기로 마련됐다. 이 환경은 외부 사이트에 접근할 수 없어 해당 파일을 받아 검사하지 못했다. Android에서 실제 적재·`vkCreateInstance` 성공 여부는 기기 시험이 필요하다.
  - **독립 GPU 시험 화면(F)**: 현재는 "GPU 호환 검사"(드라이버별·전체)와 "파이프라인 재현" 대화상자가 따로 있다. 검토문이 요구한 **한 번에 시작하는 전체 독립 시험 + 실패 항목 재시험 + 결과 ZIP**은 아직 없다. 다음 구현 후보 1순위.
  - **S8 미전환 호출부(D)**: draw_record·render_encoder·pipeline_build의 Legacy Render Pass 전환은 이번에도 하지 않았다(lagfx 저장소 작업이며 호스트 lavapipe 시험으로 개발 가능한 부분).
  - **B UI 독립화**: Recovery 프레임 파일을 이용한 가상 화면 시험은 없다. 미착수.

## 218. 검토 efad6b41 수용: 드라이버 일치 검사 · 444 B 정정 · 집계 통일

  - **CI**: `79c527e`의 APK(lagfx)·엔진·IPA 모두 성공(`7ba0b5c`의 APK도 성공). `25dd84d`의 APK 실패는 `fpsSel` 선언 순서 오류였고 `7ba0b5c`에서 해결됨. 앞으로 푸시 전에 `tools/check-g7exec-java.sh`(STUB 모드에서도 변수 선언 순서 오류는 잡는다)를 실행한다 — 이번에 실행해 현재 소스 통과를 확인.
  - **D 드라이버 일치 검사**: 검토문 요구(driverID·driverName·driverInfo·실제 적재 경로 대조)의 앞 세 가지는 이미 있다 — `hv_turnip_probe`가 `driverID == MESA_TURNIP`(18)이 아니면 `probe FAILED`로 반환하고 러너는 부팅하지 않는다(`ui_runner_vm_clone.c`). 추가한 것: 실제 프로세스에 매핑된 Vulkan 드라이버 파일 경로(`/proc/self/maps`)를 `g7-turnip: mapped-driver chosen/SYSTEM:` 줄과 요약 줄로 기록(Android 16+ SONAME 충돌처럼 System 드라이버가 먼저 매핑되는 경우를 로그에서 볼 수 있다). 구문 검사 통과, 기기 미검증. Eden의 수정 사례·libadrenotools 소스는 이 환경에서 접근할 수 없어 읽지 못했다(참고 필요: libadrenotools `driver.cpp`의 namespace 처리, Eden 저장소의 SONAME 관련 커밋 — 파일·커밋 목록을 사용자가 확보해 주면 대조).
  - **C 정정(중요)**: 검토문은 444 B 실패를 "write mask `0 15 15 15`와 Fragment 셰이더" 문제로 보고 `vkCmdClearAttachments` 대체를 제안했다. 그러나 원장 1338행: 이 번들은 **FS가 아니라 VS 단독 실패**(pipeline-matrix M11a FAIL / M11b BUILT)이고, write mask 15 15 15 15인 -13 번들도 5건이며, 같은 desc 쌍이 Turnip에서는 성공했다. 즉 write mask가 원인이라는 데이터는 없다. 그 VS에서는 `spirv-val`이 거부하는 구조(같은 폭 `OpUConvert`, VertexIndex builtin 중복)가 실제로 발견돼 번역기와 정규화 패스(`spv_normalize`)로 고쳐졌다(호스트 시험). **이 수정이 기기 -13을 없앴는지는 아직 기기로 확인된 적이 없다.** 따라서 clear 명령 대체는 지금 만들지 않는다: 원인이 번역 결함이었다면 우회가 필요 없고, 우회는 이 한 파이프라인만 가리며 Draw와 같은 결과(blend·scissor·depth/stencil)임을 입증하기 전에는 위험하다. 우선순위는 수정이 들어간 APK에서 444 B 번들의 -13 재현 여부를 한 번 확인하는 것이다(독립 재현 실행기로 가능, 복원·부팅 불필요).
  - **C spirv-opt 자산 "10개 누락" 정정**: 누락이 아니라 입력과 같거나(중복 제거) 약 9.5 MB로 너무 커서 일부러 뺀 변형이다(`assets/red/MANIFEST.txt` 2~4행, 현재 38개 파일 25 MB). 사다리의 "CRASH" 표기는 ledger 이전 항목에서 이미 "실행 안 됨"으로 정정됐다. 크기 제한을 풀 필요가 있는지는 별도 판단 사항.
  - **집계 통일**: 요약 줄이 #10·#14를 "부분 구현"으로 적고 있어 표 행(#10 구현 완료·호스트 시험 통과, #14 분석 중)과 달랐다. 행을 기준으로 요약 줄을 14 / 6 / 14 / 8로 고치고 `tools/report-status.sh`가 줄과 행이 다르면 실패하도록 했다.
  - **하지 않은 것**: S8 Legacy Render Pass 미전환 호출부 전환, Dynamic Rendering 강제 비활성화 시험 환경, 재현기·GPU 호환 검사에서 외부 드라이버 선택, 통합 독립 시험 화면, UI(확대·전체화면·터치·설치 이어하기), 네트워크·사운드 조사 — 이번 턴에는 착수하지 못했다.

## 219. 정정: S8 Legacy Render Pass "미전환 호출부" 목록은 낡은 정보였다

ledger 313행(과거)의 "미전환: draw_record, render_encoder, pipeline_build, arm64_exec_run"을 ledger 215·216·217·218의 문서와 이전 보고가 그대로 되풀이했고, 검토 3건(d76ab9ad·dbe3280d·efad6b41)도 그 목록을 전제로 했다. lagfx `de87c09` 소스를 직접 확인한 결과(호스트 소스 판독, 기기 아님):
  - `lagfx_vk_render_backend() == LAGFX_RENDER_LEGACY` 분기가 `draw_record.c`, `render_encoder.c`(`begin_legacy`: MSAA·resolve·깊이/스텐실 resolve·fetch 포함), `arm64_exec_run.c`(765·899·1713행), `pipeline.c`(passthrough·cursor), `composite.c`, `draw_emit.c`에 있다. `lagfx_vk_init`은 동적 렌더링이 없다는 이유로 거부하지 않는다.
  - 강제 Legacy 시험이 이미 여럿 있다: arm64 exec render(legacy forced), arm64 render compat(legacy forced), msaa guest path(legacy VkRenderPass, 프레임버퍼 캐시 6칸 포함), depth/stencil resolve(Vulkan 1.1 시뮬레이션) 등. 기존 빌드로 3건을 다시 돌려 모두 OK(lavapipe + validation; 빌드 디렉터리가 소스 최신인지는 확인하지 않았다).
  - 따라서 "S8 Legacy 경로 전환"이라는 구현 과제는 코드 기준으로는 대부분 끝나 있고, **남은 것은 S8 실기기에서의 실행 확인**(프레임버퍼 캐시 가득 참 수정 후 Draw 누락 749건의 재확인)이다. 이전 보고에서 이 항목을 "미구현"으로 쓴 것은 잘못이며 정정한다. 아직 남은 Legacy 제한은 `render_pass.h` 머리말의 "NOT here yet"(다중 서브패스 등)뿐이다.
  - 내가 잘못 전제한 것: ledger 215~218의 해당 문장. 같은 이유로 "다음 작업 3. S8 Legacy 전환"도 철회한다.

## 220. COW 기준을 복원 완료 원본 설치 쌍으로 직접 지정 (중간 전체 복제 불필요)

검토 02673be4·최신 검토: 이미 복원된 Y700·S8·S26의 설치 쌍을 전체 복제 없이 COW 기준으로 쓴다.
  - **구현(C 엔진)**: `host/cow_clone.h`·`host/cow_make.h`가 기준 이름 `original`을 받는다. 기준은 `hv_direct_open`(g7_state `state=done`, ECID 태그 일치, 일반 파일, flock)로만 열고, 읽기 전용이다. 디스크는 복사하지 않고 독립 AUX와 빈 변경분 파일만 만든다.
  - **구현(Java)**: `G7Storage.ORIGINAL_BASE`, `G7CowClone`(검증·생성·초기화), `G7Isolation`(COW가 남아 있으면 원본 이동 거부), `G7CloneBoot`(COW가 남아 있으면 원본 직접 부팅 거부).
  - **구현(화면)**: COW 만들기 대화상자에 "복원 완료 설치 쌍을 기준으로 사용"(기본 켜짐, 설치 쌍이 `done`일 때). 단계 4 자동 흐름은 복제본이 없어도 전체 복제를 건너뛰고 원본 기준 COW를 만든 뒤 부팅 대화상자로 간다. Recovery 시험 경로도 기준이 `original`이면 설치 쌍 AUX와 비교한다. 전체 복제는 기존 버튼으로 남은 선택 기능이다.
  - **호스트 시험**: `tools/cow-clone-test.sh` 72 통과(일반·ASan/UBSan), `G7CowCloneTest` original 블록 10건 통과, 전체 `g7-exec-launcher-test.sh` EXIT=0·PASS 1172·FAIL 0, 소스 규칙·STUB 컴파일 통과.
  - **S8 Legacy 확인(리뷰 요구)**: lagfx de87c09를 새 빌드 디렉터리에서 처음부터 빌드(662 타깃)하고 강제 Legacy 시험 6건(arm64 exec render, render compat, exec depth/stencil+EDS1, MSAA 경로, 프레임버퍼 캐시 6칸, fallback 화소 동일) 통과. 실기기 S8 확인은 아직 아니다.
  - **CI 기준 빌드**: 79c527e의 CI 3종 성공 → 기기 검증용 고정. 이후 커밋은 개발용.
  - **하지 않은 것**: 기기 실행, 저장 화면에서 원본 항목의 의존 COW 표시, 복원 직후 자동 COW(복원 종료 이벤트 연결 — 현재는 단계 4 버튼에서 자동), S26·S8 기기 시험.

## 221. upstream 대비 변경 1차 감사(#41 원칙 재확립)

검토(공통 소스 유지·Android 분리)를 받아 `git merge-base`(17e9ed9) 기준으로 실측했다. 추가 776·수정 89·삭제 0, 수정 파일의 줄 변화 +7,724/-777. 원본 경로에 영향을 줄 수 있는 후보 1건을 구체화했다: `host/disk.c`가 쓰기 열기마다 배타 flock을 건다(COW 기준 보호용이지만 Apple 경로에도 적용). 삭제량이 큰 `img4.c`·`libusbmuxd.c`·`xhci.c`·`vm.c`·`pvg_lite.c`는 함수 단위 대조가 남았다. 상세: `docs/research/upstream-diff-audit.md`.
  - **하지 않은 것**: 함수 단위 대조, flock 조건부 전환(Apple 시험 없이 바꾸면 COW 기준 보호가 약해져 보류), Apple 기기 회귀 확인.

## 222. 목표·수단 정리: 정상 복원본 직접 일반 부팅이 최종 성공 기준 (검토 후속)

- **최종 성공 기준**: COW 없이 정상 복원본(004 또는 원본 설치 쌍)의 직접 일반 부팅으로 macOS 데스크톱 진입. COW·복제본·R3·V1은 모두 시험 수단이며, COW 성공은 일반 부팅 성공이 아니다.
- **사실(기존 로그 전수, ledger 213)**: 일반 부팅 004 2건·12/1 1건·001·003 모두 `stop_kind=time-limit`(180~300초). 패닉·정지로 끝난 것이 아니다. Apple 로고·진행 막대까지 관찰, 데스크톱 완주 미확인. 부팅 대화상자 기본 실행 시간은 일반 15분(ledger 213)이다.
- **보호 규칙 유지**: COW 복제본이 남은 기준(004, 원본)은 쓰기·삭제·직접 부팅이 거부된다. 최종 직접 부팅 검증을 하려면 사용자가 의존 COW를 먼저 정리해야 하며, 보호를 풀거나 강제 부팅하지 않는다.
- **개발 순서**: ① COW(새로 만든 것)에서 V1 일반 부팅 15분 이상 → 메모리·정지 지점 확인 ② 수정은 공통 엔진에 반영 ③ COW 없는 직접 부팅으로 최종 검증. COW 기능 추가 개발은 여기서 멈춘다(추가는 기존 시험에서 드러난 결함 수정만).
- **하지 않은 것**: 일반 부팅 완주 확인(기기), 메모리 하락 원인(#39) 수정.

## 223. 단계 4 부팅 선택 창(부팅 방식 × 디스크 사용 방식), 기기 시험 순서 분리 (검토 3b… · caf6f588)

- **구현(UI, 6b881d7에는 없음)**: "macOS 부팅" 버튼이 선택 창을 연다. 부팅 방식 = 일반 / 일반 진단(V1) / Recovery, 디스크 사용 = **원본 직접(기본)** / COW 안전 시험. 원본 직접 + 일반 → 기존 원본 직접 부팅 대화상자(자체 동의). 진단·Recovery는 NVRAM을 쓰므로 COW에서만(원본에는 쓰지 않음). COW + 일반 → 기존 COW 생성 후 부팅 창. COW가 강제되지 않는다. Recovery 대화상자의 방식 기본값을 V1(6)/R3로 미리 선택한다. 기존 대화상자·보호 규칙은 바꾸지 않았다.
- **호스트**: STUB 컴파일·소스 규칙 통과, 전체 launcher 시험 EXIT=0.
- **기기 시험 순서(검토 수용)**: 한 번에 하나만 바꾼다. 1차 004 기반 신규 COW + 일반 부팅(V1 없음) 30분, 2차 별도 COW + V1 30분, 3차 원본 직접 일반 부팅. 6b881d7은 위 선택 창이 없어 기존 버튼으로 같은 시험을 한다.
- **flock**: 실제 회귀가 확인될 때까지 변경하지 않는다(유지).
- **APK(6b881d7)**: Actions 실행 47075229925, 산출물 `henge-g7-lagfx-test-apk`(17,249,880 B), 산출물 ZIP sha256 f16ed215c385250d9920f03aa9b7dbfee802eb7b0367bb6605e2427116dca3d6. APK 파일 자체의 sha256은 이 환경에서 내려받지 못해 계산하지 못했다.
- **하지 않은 것**: 위 UI의 기기 확인, 004 기반 1차 시험, upstream 부팅 호출 순서 대조.

## 224. 부팅 시작 직후 앱 종료 대응: 앱 크래시 기록 보존 + 시작 예외 표시 (기기 보고 19:48)

- **증상**: 부팅 설정 창은 열리고 "부팅 시작"을 누르는 순간 "Henge JIT Probe이(가) 계속 중단됨". 로그 없음 — **원인은 확정하지 못했다.**
- **구현**: `G7CrashLog`(새 파일): 처리되지 않은 Java 예외를 프로세스가 죽기 **전에** 앱 파일 `g7_app_crash.txt`에 기록(스레드·스택·직전 동작 표시 "boot start pressed clone=… usb=… seconds=…"), 64 KiB 한도, 기존 처리기에 그대로 넘김. 다음 실행 때 상태 창에 "직전 앱 오류"로 표시. 부팅 시작 클릭 본문은 RuntimeException/Error를 잡아 화면에 이유를 표시하고 기록한다(앱이 닫히지 않음). 네이티브 충돌은 기존 종료 기록 화면(tombstone 보존)이 맡는다.
- **715908a→현재 부팅 시작 경로 대조(코드만)**: 변경점은 fps 선택(범위 보정 있음), 외부 드라이버 선택(이름·폴더 검사 있음, 환경 변수에 null 넣지 않음), 실행 시간 기본값 15분(`indexOfSeconds`는 없으면 0), 선택기 `pick[0]`(항상 0 이상 초기화), 원본 의존 COW 거부(부팅을 시작하지 않고 메시지 반환). 서비스 시작은 `G7RunService.start`가 RuntimeException을 잡는다. **이 코드 읽기로 크래시를 재현하거나 특정하지 못했다.**
- **호스트**: STUB 컴파일·소스 규칙 통과.
- **하지 않은 것**: 크래시 원인 확정(로그 필요), 기기 확인.

## 225. 부팅 시작 단계 추적 + 시작 실패 정리 시험, WSM 검토문 처리 (검토 d6037b80 · WSM 2건)

- **구현**: `G7CrashLog.step()` — 부팅 시작 단계를 단계 실행 **전에** 줄 단위로 기록·동기화(`g7_boot_steps.txt`, BOOT-STEP-01이 새 파일 시작). 현재 기록 지점: 01 버튼, 02 설정 읽기, 03 디스크·AUX·COW 검증, 04 명령·환경 생성(실행 직전), 05 서비스 시작 요청, 06 러너 프로세스 생성. 07~09(VM·Vulkan·iBoot)는 러너 자체 로그가 맡는다(앱 쪽 기록 없음). 다음 실행 때 마지막 단계가 상태 창에 표시된다. 또 `G7CloneBoot`의 러너 생성에서 `IOException`뿐 아니라 `RuntimeException`도 시작 거부로 처리하고 로그 파일을 닫는다(전에는 RuntimeException이 호출부로 샜다).
- **호스트 시험**(새): `G7CrashLogTest` 13건(처리 안 된 스레드 예외 기록·이전 처리기 호출, 단계 파일 순서·새 파일, 기록 후 다음 실행 표시, 크기 한도, 디렉터리가 없을 때 쓰기·읽기가 던지지 않음, 설치 전 기록 무시, 2회 설치 무시)와 `G7CloneBootTest`의 "spawn 중 RuntimeException → 시작 거부, 살아 있는 실행 없음, 이어서 정상 시작" 2건. 전체 launcher 시험 EXIT=0, PASS 1185, FAIL 0.
- **하지 못한 것**: 앱 프로세스 안의 네이티브 충돌 기록(불가, 종료 기록 화면 CRASH_NATIVE로만), 서비스 안에서 나는 예외의 별도 기록(서비스는 같은 처리기를 거침, 기기 미확인), 디스크 잠금 해제 확인(잠금은 러너 프로세스가 잡으므로 앱에는 없음), 기기 확인.
- **WSM 검토문(같은 내용 2회 수신)**: 내용은 외부 저장소(`mxhm11cr/WSM`)에 대한 검토문이며 이 환경에서 소스 단위로 대조하지 못했다. README를 가져와 보니 Reims-vGPU는 감사 문구에만 이름이 있고(주소·라이선스·버전 없음), 검토문이 말한 Metal2Vulkan은 README에서 확인되지 않았다 — 의존성 목록은 **미확인**으로 둔다. 채택 후보: ① 실제 화면 기반 부팅 완료 판정(현재 로고·진행 막대·시간 제한 종료만으로 판단 → Setup Assistant 화면 인식은 이미 있는 화면 이력과 연결 가능, 미구현) ② 변경 프레임 즉시 게시·입력과 화면 분리(이미 공유 메모리 게시·지연 계측이 있음, 개선은 입력 지연 과제로) ③ Recovery 터미널(Shift+Command+T) 읽기 전용 조사(Recovery 메인 메뉴 진입이 선행). **주의(결정 필요)**: lagfx는 clean-room 재구현이라는 원칙(저장소 CLAUDE.md)이 있으므로, Reims-vGPU·Metal2Vulkan의 **소스를 읽고 구현을 따라 하는 것**은 라이선스와 clean-room 원칙을 확인하기 전에는 하지 않는다. 공개 문서·동작 수준 비교만 한다.

## 226. 설치 파일 준비 버튼을 항상 표시 + 상태 창 + IPSW 연결 수 선택 (기기 보고 20:04)

- **원인(소스 확인)**: `applySteps`가 IPSW·ROM·ECID가 모두 있으면 `prepBtn`을 `GONE`으로 숨겼다(`missing ? VISIBLE : GONE`). 이미 복원한 기기에서 메뉴가 안 보이는 것은 버그가 아니라 이 조건 때문이었다. 하나라도 없는 기기에서 안 보이는 경우는 별도 오류로 조사(재현 정보 필요).
- **구현**: 버튼을 준비·복원 실행 중이 아니면 항상 표시(모두 있으면 "설치 파일 상태 · IPSW 다운로드 설정 (모두 준비됨)"). 모두 준비된 상태의 창은 정보 전용(받기·바꾸기 없음, 복원 완료 디스크·AUX 불변), IPSW 파일명·크기·여유 공간 표시. IPSW 다운로드 연결 수 1/2/4/8 선택(기본 4, `ipsw_parallel`로 저장, 다음 다운로드부터 적용 — 전에는 4 고정). 동의 체크는 실제로 받을 것이 있을 때만(규칙 유지: 동의는 저장하지 않음).
- **호스트**: STUB 컴파일·소스 규칙 통과(Android API 사용은 CI가 판정). 
- **하지 않은 것**: 기존 IPSW 무결성 재검사(다운로더는 받은 직후에만 SHA-256 확인; 기존 파일 단독 검사 경로 미구현), 재다운로드 선택(삭제 코드가 필요해 이번에 넣지 않음), 다운로드 속도·남은 시간 표시(진행률 GiB·%만 있음), 기기 확인.

## 227. IPSW 관리 완성(무결성 검사·안전한 다시 받기·속도/남은 시간), WSM 사실 정정, APK 제공 (검토 8376fb9d · 1b4fdb4a)

- **WSM 정정(소스 확인)**: ledger 225의 "Metal2Vulkan은 README에서 확인되지 않음"은 README만 본 판단이었다. `src/wsm-core/src/vm_manager.cpp` 70행 주석이 `reims-graphics-pci`(PCI 1234:5247)를 Metal2Vulkan에 대응시키고 74행이 `enable_reims_vgpu`일 때 그 장치를 구성한다(직접 확인). 의존성의 **존재 근거는 확인됨**, 정확한 저장소 주소·커밋·라이선스 종류는 **미확인**(`build-release.ps1`는 이번에 열지 못했다: 가져오기 제한). clean-room 원칙은 유지, 공개 문서·동작·Vulkan 명세 수준 조사는 진행 가능.
- **구현(IPSW 관리, 기존 `IpswDownload`/`libipswdl.so` 재사용, 새 다운로더 없음)**: ① 설치 파일 상태 창에 **IPSW 무결성 검사**(기존 최종 파일이 있으면 프로그램이 네트워크 없이 SHA-256만 확인, 불일치여도 지우거나 바꾸지 않음) ② **IPSW 다시 받기**: 기존 파일은 지우지 않고 `ipsw_redl/` 새 폴더에 받아(이어받기) 프로그램이 SHA-256을 확인한 뒤에만 `G7IpswReplace`가 원자적 이름 바꾸기로 교체(같은 이름·정확한 크기만, 실패·취소 시 기존 파일 유지, 비운 임시 폴더만 정리). 여유 공간 17.4 GiB 미만이면 시작 안 함. ③ 받는 동안 **속도(MiB/s)와 남은 시간**(평활 평균) 표시, 최초 준비 다운로드에도 같은 표시. ④ 연결 수 1/2/4/8 저장은 75c1815 그대로. 격리 미완료일 때만 막는다(복원 완료 기기는 막지 않음 — `clean`은 "설치 쌍 없음"이라 쓰지 않았다).
- **호스트 시험**: `G7IpswReplaceTest` 9건(없는 파일·크기 불일치·이름 불일치·같은 경로·폴더 자리 거부 시 기존 파일 보존, 정상 교체, 임시 폴더 정리, 기존 파일 없는 설치). STUB 컴파일·소스 규칙 통과. **실제 Android UI 동작, 다시 받기의 실제 다운로드·교체, 무결성 검사 실행은 기기 미검증.**
- **APK**: 75c1815 CI 3종 성공(APK 빌드는 Maven 429로 한 번 실패해 실패한 작업만 재실행 후 성공). Actions 실행 47092550530, 산출물 `henge-g7-lagfx-test-apk`(17,252,488 B), APK sha256 `e7d0be26…d7f2`(전체는 실행 요약), 서명 인증서 SHA-256 `eb9cad5e…1fec`(6b881d7과 같음 → 업데이트 설치 가능, versionCode 29070341). 이 APK에는 크래시 기록·단계 기록(a51d4c1)과 IPSW 상시 표시(75c1815)가 들어 있고, 이번 IPSW 관리 완성은 들어 있지 않다.
- **하지 않은 것**: 위 기능의 기기 확인, 앱·서비스·러너 로그의 같은 실행 ID 연결(리뷰 지적, 미구현), 일반 부팅·GPU·UI 개발.

## 228 — 앱 오류·종료 기록을 한 ZIP으로 내보내기 (부팅 시작 전에도 가능)

- **요청**: 복제본 "부팅 시작"에서 앱이 종료되는 현상이 계속된다. 이미 저장되는 기록(g7_app_crash.txt, g7_boot_steps.txt, 시스템 종료 기록, VM 로그)을 재실행 후 한 ZIP으로 저장·공유할 수 있게 하고, 정상 부팅을 시작하지 못한 경우에도 되게 할 것. 계측을 더 늘리지 말 것.
- **구현(새 계측 없음, 기존 기록 연결만)**: 새 `G7CrashExport`(Android 클래스 없음)가 `g7_crash_export_<ms>.zip`을 만든다. 담는 것: `crash-export-info.txt`(앱 버전·빌드 종류·Henge/lagfx 커밋·기기·시각, 각 기록의 있음/없음), `g7_app_crash.txt`, `g7_boot_steps.txt`, `exit-info.txt`(ApplicationExitInfo 10건 텍스트), `g7exitinfo/tombstone_*.pb`(앱이 이미 보존한 것만), 최신 `g7_cboot_*` 3개(각 8 MiB 초과 시 끝부분만), `export-members.txt`. 없는 기록은 "MISSING"으로 적고 만들어 내지 않는다. 원본은 읽기만 하며 지우거나 바꾸지 않는다(새 ZIP만 CREATE_NEW, 쓰기 실패 시 그 반쯤 쓴 새 파일만 제거).
- **화면**: 기존 "실행 자료 내보내기" 바로 아래 "앱 오류·종료 기록 내보내기" 버튼. 기존 저장 창(REQ_SAVE_ZIP)·공유 시트·`G7LogProvider`를 그대로 쓴다(허용 파일명에 `g7_crash_export_<13자리>.zip`만 추가). 실행 기록이 하나도 없어도, 부팅이 진행 중이어도 동작한다(읽기만 하므로).
- **호스트 시험**: `G7CrashExportTest` 17건(빈 설치에서도 ZIP 생성·전부 MISSING 표기, 모든 기록 포함·바이트 동일, tombstone만 포함, VM 로그 최신 3개, lagfx 로그 제외, 같은 ms 재내보내기 이름 충돌 없음, 원본 불변, 제공자 허용 이름, 거대 로그 끝부분 보존). 소스 규칙·STUB 컴파일 통과.
- **하지 않은 것**: 충돌 원인 수정(아직 기록을 받지 못해 원인 미확정), 앱·서비스·러너 공통 실행 ID, 기기에서의 내보내기 확인.

## 229 — 부팅 시작 직전 앱 종료의 실제 원인과 수정 (기록 ZIP으로 확인)

- **받은 기록**: `g7_crash_export_1796302331717.zip`(APK 3a4b864, SM-S948N, SDK 37). `g7_app_crash.txt`에 2건(21:25:59, 21:51:08), 같은 예외: `java.lang.OutOfMemoryError: Required array size too large` ← `Files.readAllBytes` ← `G7CloneHistory.allocatedOf`(148행) ← `G7ClonePicker.of`(35행) ← `rowsOf` ← `G7ExecActivity.confirmCloneBoot`(929/933행, 복제본 선택 목록을 여는 버튼 클릭). 시스템 종료 기록도 CRASH(Java)이며 네이티브 충돌 아님(tombstone 0개). `g7_boot_steps.txt`가 없는 것도 일치: **충돌은 "부팅 시작" 단계(BOOT-STEP-01)에 닿기 전, 복제본 선택 목록을 만들 때** 일어났다.
- **원인**: COW 복제본 폴더는 디스크 이미지(수 GiB)를 담는다. `G7ClonePicker.of`는 COW일 때 폴더의 **모든 파일**에 `allocatedOf`(마커 텍스트를 `readAllBytes`로 통째로 읽음)를 호출해, 큰 이미지를 메모리로 읽으려다 OOM. COW 기능(ledger 220대) 추가와 함께 들어온 회귀이며, 이전에 짐작한 시작 경로·서비스 쪽이 아니었다.
- **수정(리뷰 지적 반영: OOM을 삼키지 않고 전체 읽기 자체를 제거)**: ① COW 폴더의 모든 파일에 `allocatedOf`를 부르던 3곳(`G7ClonePicker.of`, `G7CloneHistory.label`, COW 생성 직후 메시지)을 새 `G7CloneHistory.allocatedDir`로 교체. 이 함수는 파일 **내용을 읽지 않고** 기존 `G7Storage.Sizer`(앱이 `Os.stat().st_blocks*512`를 넣음)로 일반 파일의 실제 할당량만 합산한다. 측정 실패·Sizer 없음은 **-1 → "측정 불가"**(0으로 표시하지 않음; 일부만 실패해도 부분합을 정확한 값처럼 보이지 않음). ② `allocatedOf`는 일반 파일이고 64 KiB 이하일 때만 읽고, 나머지는 -1. OOM catch는 넣지 않았다. 복제본·디스크 파일은 건드리지 않는다.
- **호스트 시험**: `G7CloneHistoryTest`에 회귀 추가(128 GiB·3 GiB 희소 파일이 있는 COW 폴더, 손상 파일, 하위 폴더, Sizer 없음/실패/정상, 정상 소형 상태 파일, 누락 파일). **JVM 힙을 48 MiB로 제한해도 통과**(파일 크기에 비례한 메모리 사용 없음). 전체 launcher 시험·소스 규칙 확인.
- **하지 않은 것**: 기기 확인. 이 수정 뒤 "부팅 시작" 이후의 진짜 부팅 단계는 아직 한 번도 기록되지 않았다.
- **CI 정정(3a4b864, 704e35f 엔진 빌드 실패)**: 원인은 `tools/check-no-test-flags.sh`의 "G7 실행 런처 이름은 g7exec 소스 집합·허용된 시험에만" 규칙이었다. 새 `tests/java/G7CrashExportTest.java`(G7ExecLauncher.logFile 사용)가 허용 목록에 없었다. ledger 228 보고에서 이를 `test_devices` 타이밍 항목의 일시 실패로 추정한 것은 **틀린 판단**(해당 FAIL 줄은 실패 단계의 원인이 아니었음). 허용 목록에 `G7CrashExport` 추가, 로컬에서 `check-no-test-flags.sh` 통과 확인.

## 230 — macOS 복원 메뉴 상시 표시 (설치 파일 관리 · 복원 · 부팅 분리)

- **요청(리뷰)**: IPSW 파일이 있다는 것과 macOS 복원이 끝났다는 것은 다른 상태인데, 새 복원 진입이 기존 복원본 상태에 가려져 있었다. 복원 메뉴를 항상 보이게 하고 상태만 제어하며, 기존 복원본은 자동 삭제·덮어쓰기 금지, COW 의존 보호, 기존 복원 엔진 재사용.
- **확인한 소스(704e35f)**: 실제 복원 시작 버튼("시작")은 접힌 고급 영역에 있었고 메인 카드에는 복원 진입이 없었다. 복원본이 있으면 메인 카드에는 "기존 설치 쌍 격리(보관)"만 보였다. 격리 엔진(`G7Isolation.isolate`)은 이미 COW 복제본이 원본을 기준으로 쓰면 거부한다(보호는 엔진에 있음).
- **구현(UI 진입만 추가, 엔진 변경 없음)**: 메인 카드에 항상 보이는 **"macOS 복원 · 상태 확인 / 새 복원"** 버튼. 누르면 현재 복원 상태(복원본 없음/완료/끝나지 않음/격리 미완/읽을 수 없음), 설치 파일 유무, 이 복원본을 기준으로 쓰는 COW 복제본 목록을 보여 주고, 상태에 맞는 동작만 제안한다: 복원본 없음+파일 준비됨 → "새 복원…"(별도 동의 상자, 저장 안 함, 기존 `G7ExecLauncher.start` 그대로); 파일 부족 → "설치 파일 준비"; 복원본 있음(완료·미완·불명) → "기존 복원본 보관 후 새 복원…"(기존 격리 흐름: 이름만 변경, COW 의존 시 거부); 격리 미완 → 격리 복구; 복원 진행 중 → 제안 없음. 고급 영역의 "시작"도 같은 `startRestore`를 쓴다. 판단은 순수 함수 `G7UiPolicy.restoreOffer/restoreStatus`(IPSW 유무를 복원 상태로 쓰지 않음).
- **호스트 시험**: `G7UiPolicyTest` 4건 추가(상태별 제안 전체 조합, 완료 복원본은 바로 새 복원 불가·격리 먼저, COW 의존 표시, 복원본 없음/읽을 수 없음 문구).
- **하지 않은 것**: 설치 파일 관리·복원·부팅·고급 4구획으로 화면을 완전히 재배치하는 일(기존 뷰와 리스너는 그대로 두고 복원 진입만 추가), 기기 화면 확인. 이 변경은 소스·호스트 시험 수준이다.

## 231 — 복원 메뉴 보완 3건 (66ce0a1 리뷰)

- COW 복제본이 복원 완료 원본을 기준으로 쓰면 "보관 후 새 복원" 버튼을 아예 내지 않고(엔진이 어차피 거부) 이유를 표시한다(`RestoreOffer.BLOCKED_BY_COW`, 엔진과 같은 판정: `?`만 있는 목록은 막지 않음).
- 보관(archives)은 삭제가 아니지만 현재 앱에서 되돌리거나 부팅할 수 없다는 점을 확인 전 안내문에 명시.
- 상태를 읽을 수 없는 복원본은 안내("아무것도 옮기지 않음")와 정책을 일치시켜 보관·새 복원을 제안하지 않는다(`RestoreOffer.UNREADABLE`).
- 호스트 시험 3건 추가(`G7UiPolicyTest`). 추가 UI·보조 기능 개발은 리뷰 지시대로 여기서 멈추고, 다음은 기기 확인 후 일반 부팅.

## 232 — 복원 메뉴: COW 의존 목록 "?" 처리 일치 (2879240 리뷰 유지보수 항목)

- 엔진(`G7Isolation.isolate`)은 clones 폴더가 **있는데** 읽을 수 없어 의존 목록이 "?"이면 격리를 거부하고(fail closed), 폴더가 아예 없을 때만 통과시킨다. UI 정책은 "?"만 있으면 무조건 보관을 제안해 어긋나 있었다. `blockedByCow(deps, clonesDirExists)`로 엔진과 같은 판정으로 맞췄다(읽을 수 없는 clones 폴더 → 보관 버튼 없음·이유 표시).
- 고급 메뉴("기존 설치 쌍 격리")와 복원 메뉴의 보관은 모두 같은 `G7Isolation.isolate`를 호출하므로 COW 보호 정책이 두 경로에 동일하게 적용된다(소스로 확인: G7ExecActivity 129행·1639행). 호스트 시험 1건 추가(`G7UiPolicyTest`).
- CI: 2879240 엔진(linux-arm64)·IPA는 20분/15분 시점에 취소되어(코드 오류 로그 없음, 66ce0a1에서는 같은 엔진 작업이 성공) 재실행함. APK는 성공.

## 233 — 메인 화면 제목 아래에 APK 빌드 정보 상시 표시

- **요청(리뷰)**: 설치된 APK가 최신인지 화면에서 바로 구분(앱 이름·아이콘이 같음). Henge 커밋 7자리, 빌드 날짜·시각(CI 자동), versionCode, lagfx 커밋; 눌러서 전체 커밋·Actions 실행 번호·앱 종류·상세 버전 확인과 복사. 기존 UI 재배치 없이 제목 아래 한 줄만.
- **구현**: 제목 바로 아래 한 줄 `APK: 2879240 · 2026-12-04 05:12 UTC · code N · lagfx de87c09`(누르면 상세 대화상자 + "복사"). 값은 기존 `BuildConfig.G7_HENGE_SHA/G7_LAGFX_SHA/VERSION_CODE`에 새 `G7_BUILD_TIME`·`G7_RUN_ID`를 추가해 연결. 두 값은 워크플로(`android-g7lagfx.yml`)가 `date -u`와 `github.run_id`로 자동 주입(손으로 입력하지 않음); 로컬 빌드는 "빌드 시각 미상(로컬 빌드)"·"unknown"으로 표시하고 값을 지어내지 않는다. 문자열 조립은 Android 클래스 없는 `G7BuildInfo`. 같은 소스 집합이라 g7exec(시작 스위치 OFF)·g7start(ON) 빌드 모두에 동일 적용(상세에 앱 종류 표시).
- **호스트 시험**: `G7BuildInfoTest` 5건(CI 줄 형식, 로컬 빌드 표기, 짧은/없는 sha, 상세 항목과 실행 URL, 실행 번호 없을 때 URL 미생성). 전체 launcher 시험·소스 규칙·`check-no-test-flags` 통과.
- **하지 않은 것**: 자동 최신 버전 확인(요청 범위 밖), 일반 개발 앱(`src/main`)의 화면 — G7 실행 화면만 대상으로 했다. 기기 확인 미실시.

## 234 — HyperWin 비교 GPU 분석 2건 검토 (lagfx de87c09 소스로 확인; 코드 변경 없음)

- **수용 범위**: 두 검토(GPU 구조 비교 / 공통·Android 전용 수정 분류)는 *방향*이며 신규 코드 요구가 아니다. 기존 구조(드라이버 로더 분리, 비동기 파이프라인, 캐시, 지연 write-back)는 재구현하지 않고, 실기기 측정 없이 대기 코드를 제거하지 않는다. HyperWin은 동작·문서 수준 참고만 하며 소스는 읽거나 복사하지 않는다(lagfx 클린룸 원칙).
- **lagfx 소스로 직접 확인한 사실**
  - `command.c`: `lagfx_vk_end_frame`은 non-blocking 제출이고 pending 슬롯은 **하나**(`pending_fence`/`pending_cmdbuf`), `frame_fence`도 하나. `lagfx_vk_drain_pending`은 `vkGetFenceStatus`만 호출해 아직 안 끝났으면 `LAGFX_ERR_BACKEND`를 돌려줄 뿐 기다리지 않는다.
  - `display.c:1474`: `display_submit_rendered_frame`은 image→buffer 복사 제출 뒤 슬롯 fence를 **최대 1초 대기**(`lagfx_vk_wait_fences`)하고 나서 게스트 메모리에 기록 — 검토의 "화면 출력 경로의 동기 대기"와 일치.
  - `qcom_tile.c`: 진단 문자열이 `chosen_path=compute_emulation qcom_native_path=not_implemented` — 확장 조회·활성화 판단만 있고 Qualcomm 네이티브 타일 실행 경로는 **없음**(검토와 일치).
  - `pipeline_async.c`: 작업 스레드 `pthread_create`로 파이프라인을 비동기 컴파일(일치). AHardwareBuffer 참조는 lagfx에 없음(Android 전용 계층에서 다룰 신규 연구 항목, 일치).
- **새로 보인 위험(미확정, 수정 안 함)**: `end_frame`에서 이전 제출이 아직 끝나지 않았을 때 경고 후 `drain_pending`을 부르지만 NOT_READY여도 그대로 진행해 같은 `frame_fence`를 `vkResetFences`하고 다시 제출하며 `pending_cmdbuf`를 덮어쓴다. 이전 제출이 실제로 진행 중이면 Vulkan 사용 규칙 위반(사용 중인 fence 재설정)과 cmdbuf 누수가 된다. 실제로 발생하는지(호출 순서상 대개 begin에서 drain되는지)는 미확인이라 **측정/호스트 재현 전에는 고치지 않는다**. 후보 수정은 NOT_READY일 때 제한 시간 대기 후 진행(정의된 동작)이며, 이는 lagfx 공통 수정(핀 변경 필요)이다.
- **보고 구분(리뷰 지시, 이후 모든 변경 보고에 적용)**: Henge 공통 / lagfx 공통 / GPU 종속(Qualcomm 등) / Android 전용. 이번 단계(1~233)는 대부분 **Android 전용**(앱 UI·IPSW·복원·COW·기록)이고 Henge 공통·lagfx 공통은 변경 없음(핀 de87c09 유지).
- **우선순위(리뷰 7항 반영, 변경 없음)**: 일반 macOS 부팅 → GPU 파이프라인 실패 → System/Turnip 실기기 검증 → 복사·Fence·Submit 병목 측정 → AHardwareBuffer 출력(Android 전용 신규) → 복수 GPU 작업 동시 처리 → Qualcomm 타일(연구) → 공통 Vulkan Wrapper(필요 시) → AVF(보류).

## 235. GPU 기능 프로필 실험 (Henge 쪽 연결)

- lagfx b081343: `LAGFX_ARM64_GPU_PROFILE` = default | no_tile | no_imageblock | no_tile_imageblock. ARM64(VMAPPLE) CmdGetDeviceInfo2의 키 0x17(TileShaders)·0x18(ImageBlocks)만 0으로 보고. default는 바이트 동일, 0x21/0x25·Metal 셰이더 버전·x86은 그대로. 호스트 단위 시험 통과.
- Henge(Android 전용): 시작 대화상자에 "GPU 기능 프로필" 선택(기본값, 기억 안 함). GPU ON/OFF·Vulkan 드라이버 선택과 독립. G7CloneBoot.lagfxEnv가 상속된 값을 지운 뒤 선택한 값만 설정하고 시작 로그 note에 `gpu_profile=`을 남김. lagfx 로그에 실제 반환한 0x17/0x18 값이 기록됨.
- 미검증: 이 프로필이 macOS의 렌더링 경로를 바꾸는지는 기기 시험 전까지 알 수 없음. 명령을 건너뛰어 화면이 깨지면 성공이 아님.
- 핀: android-g7lagfx.yml LAGFX_SHA / G7_LAGFX_SHA → b081343.

## 236. 부팅 사전 거부의 기록·표시·대체 경로 (Android 전용)

- 원인(코드 확인): 다른 COW 복제본의 기준(예: 004)을 일반 부팅하면 G7CloneBoot가 로그 파일을 만들기 전에 거부 → 오늘 로그 없음, 공유·복사는 마지막 g7_cboot_*를 읽어 어제 005 로그가 표시됨. 거부 사유는 상태 문구뿐이었음. 오늘 실행이 실제로 이 경우였는지는 기기 확인 전까지 미확정.
- 거부는 시도마다 별도 파일 `g7_start_refused_<ms>[-n].txt`(덮어쓰기 없음, g7_cboot_*와 분리). 선택·실제 대상·종류·부팅 모드·제한 시간·USB·동의·거부 사유·의존 COW·빌드 줄 기록. 60개 한도 이후 새로 쓰지 않을 뿐 삭제하지 않음.
- 거부 팝업. 기준 복제본이면 "의존 COW 복제본 부팅" 또는 "그 기준에서 새 COW 만들기"(기존 COW 생성 대화상자에 기준 미리 선택)로 연결. 아무것도 삭제·변경하지 않고 COW 보호 조건은 그대로.
- 선택 목록에 일반 부팅 불가 경고(의존 확인 불가 "?"는 거부될 수 있음으로 표시). 시작 버튼은 막지 않음(눌러야 대체 경로 안내가 뜸).
- 로그 공유·복사: 파일 수정 시간이 아니라 파일명 시각으로 마지막 시도를 판단. 마지막이 거부면 거부 기록을 보여주고, 이전 VM 로그에는 경고를 붙임. 복사·공유 시 종류·시각 표시.
- 크래시 ZIP: 최근 거부 10개를 refused/에 담고 info에 '크래시 아님'으로 구분.
- 미변경: Henge CPU/JIT·Vulkan·lagfx·GPU 기능 프로필. 005 독립 복제본 전환은 보류.

## 237. 부팅 거부 팝업 문구·구성 간소화 (Android UI만)

- 제목 "<복제본> 직접 부팅 불가", 본문은 사유 1문장 + "기존 데이터는 변경되지 않았습니다." 한 번씩. 로그 파일명·크래시 ZIP·기술 사유는 접힌 "자세히"로 이동(선택 복사 가능).
- 버튼 순서: 새 COW 복제본 만들기 / <의존 복제본> 부팅(기존 변경사항 유지) / 취소(최하단). 기준 복제본이 아닌 거부는 "확인" 하나.
- 선택 목록 경고는 한 줄: "⚠ 직접 부팅 불가 (clone-005 사용 중)", 확인 불가는 "⚠ COW 의존 여부 확인 불가".
- 거부 기록·COW 보호·부팅 로직은 변경 없음. 기록 파일의 실제 내용은 기기에서 아직 미검증.

## 238. 입력 좌표 경로 점검·진단 로그·태블릿 안전 전환 (Henge 공통 입력 + Android 안내)

- 점검(코드): 터치→게스트 좌표(G7LiveXform)는 FIT_CENTER 여백·확대·패닝을 같은 수식으로 반영하며 시험이 있음(변환 오류 증거 없음). 앱이 `display W H`로 보내는 값은 라이브 프레임 크기이고, 러너의 닫힌 루프는 게스트 포인터 피드백(hv_vm_pointer, 게스트 모드 픽셀)과 비교함. 두 공간이 다르면 목표가 어긋날 수 있었음(기존엔 같다고 가정). 스크린샷의 `클릭 X,Y`는 앱이 계산한 요청 좌표이며 게스트 커서 위치가 아님.
- 수정: 러너가 게스트 포인터 공간(hv_vm_pointer_space = 게스트가 받은 표시 모드)을 주입기에 알리고, 앱 그림 크기와 다르면 목표를 게스트 공간으로 비례 변환(INPUT-SPACE 줄, 변경 시 1회).
- 진단 로그: 버튼 누름 직전·뗀 직후·이동 완료 때 `INPUT-POS` 한 줄 — 경로(상대/절대), 앱 요청 좌표, 앱 그림 크기, 게스트 공간, 게스트 공간 목표, 게스트 포인터(확인/추정), 오차, 피드백 상태(확인/동결/오픈루프), 경과 ms. 기존 동작(2.5초 안에 도착 못 하면 "clicking anyway", 엄격 모드는 클릭 생략)은 그대로이며 이제 오차가 로그에 남음.
- 태블릿: 존재만이 아니라 게스트가 주소 지정·구성한 뒤에만 포인터 경로로 사용(hv_xhci_tablet_ready). 인식 전·실패 시 기존 virtio 상대 마우스가 계속 동작(이전에는 태블릿이 있으면 virtio가 끊겼음). 태블릿은 xHCI 두 번째 포트라 USB 모드 A~E와 무관(코드 확인) — 체크박스 설명에 반영.
- 시험: g7-input-test(같은 공간 오차 ≤2 px, 960x540↔1920x1080 변환 후 중앙 클릭, 알림 1회, 절대 경로 로그), test_xhci_keys(ready 3건) 통과. 실제 기기 미검증.
- 미변경: GPU·JIT·lagfx, 복제본·COW 보호.

## 239. 19:41 실행(7ec11ff, 프로필 no_tile_imageblock) 분석과 입력 경로 보강

- 입력(로그 확인): 게스트 포인터 피드백(표시 페이지 +0xe00)이 0,0에서 변하지 않음(상태 줄 14회 모두 x=0 y=0 flag=0) → 주입기가 "동결"로 판단해 추정 이동(ESTIMATE ONLY 264건), 클릭 30건은 도착 확인 없이 전송. ledger 392에 따르면 이 게스트는 커서 글리프·표시 명령을 보내지 않으므로(소프트웨어 커서 추정) +0xe00은 쓰이지 않는 것으로 보임 — 추정이며 검증 전. 상대 마우스는 macOS 가속 때문에 피드백 없이는 정확할 수 없음 → 정확도는 태블릿 경로에 의존.
- 수정: (1) hv_xhci_tablet_ready에 IN 엔드포인트 실행 조건 추가. (2) vm.c: 버튼을 누르는 동안 포인터 경로(태블릿/virtio)를 고정(latch) — 누름과 뗌, 드래그 이동이 같은 장치로 감(경로가 중간에 바뀌어 한쪽 버튼이 눌린 채 남는 것 방지). 이 래치는 vm.c(전체 엔진 필요)라 단위 시험 없이 문법 검사와 CI 빌드만 확인함.
- 2.5초 강제 클릭: 피드백이 없는 한 도착 확인이 불가능해 모든 클릭이 추정 기반이 됨. 기본 정책을 "확인 안 되면 클릭 생략"으로 바꾸면 상대 마우스 클릭이 전부 사라지므로 유지하고, INPUT-POS의 feedback=not-confirmed로 구분. 엄격 모드는 기존대로 선택 가능.
- GPU: 프로필 no_tile_imageblock이 lagfx에 실제 반영됨(0x17=0, 0x18=0, TLV 40쌍 기록). 같은 셰이더 쌍 b3ff20df/a08c83bf의 파이프라인 생성 실패(-13)는 기본 프로필(12-03 로그, pso38/40)에서도 동일 → 프로필이 이 실패를 바꾸지 않음. fbfetch 파이프라인은 두 실행 모두 존재(12 / 21개). 실행 시간·화면이 달라 수치 비교는 참고용.
- 일반 부팅인데 복구 진입: clone-005는 12-03 R3 실험(recovery_exp.txt: boot-command, recovery-boot-mode)으로 AUX NVRAM이 복구 부팅으로 바뀐 복제본. 일반 부팅 시험은 004 기준 새 COW 복제본 사용.
- 미해결: 메모리·JIT(스왑·JIT 전체 초기화 6회) 분석 미착수, 파이프라인 -13 재현 미착수.
- CI 경로 보강: 러너가 APK에 들어가므로 host/ui_runner_vm_clone.c, vm.c/h, input_inject.*, touch_input.*, devices/xhci.*, devices/pvg_lite.* 변경도 APK 빌드를 일으키도록 android-g7lagfx.yml의 push 경로에 추가(5fc146f는 이 경로가 없어 APK가 안 만들어졌음). 빌드 설정만 변경.

## 240. 같은 복제본에서 일반 부팅 ↔ Recovery 부팅 전환

- 원인: clone-005의 AUX NVRAM에 12-03 R3 실험 값(boot-command=recover, recovery-boot-mode=iboot)이 남아, "일반 부팅"도 Recovery로 진입. 새 복제본을 매번 만드는 것은 우회일 뿐이라 같은 복제본에서 전환 가능하게 함.
- 구현: G7RecoveryExp.hasRecoverySettings(읽기 전용), clear(boot-command / recovery-boot-mode / iboot-failure-reason만 삭제; 다음 세대·다른 뱅크·Adler-32, 쓰기 전 재확인, 실패 시 롤백, 이미 없으면 변경 없음), logClear(g7_recovery_exp.txt). AUX==기준 조건은 요구하지 않음(이미 부팅한 복제본도 해제 가능).
- UI: 부팅 대화상자의 "부팅 시작"에서 Recovery 값이 남은 복제본이면 3택 확인(설정 해제 후 일반 부팅 / 그대로 부팅 / 취소). 해제 전 NVRAM 1 MiB 백업을 먼저 만들고, 백업 실패 시 해제·부팅 모두 하지 않음. Recovery 부팅 흐름에서는 묻지 않음.
- 한계: R4/R5가 지운 boot-volume은 해제로 복구되지 않음(기존 "기존 부팅 설정 복원"의 백업 복원 사용). 005의 macOS 디스크는 건드리지 않음. 실기기 미검증.
- 시험: G7RecoveryExpTest 12건 추가(없음→무변경, R3 해제, 다른 변수 유지, 세대 +1, 두 번째 해제 무변경, R5 후 해제, NVRAM 없는 AUX 거부, 로그).

## 241. 검토안(SPIRV-Tools 패스·LLVM/Mesa 구조화) 호스트 실측 — 문제 셰이더 fs 255,588 B (12-04 19:41 ZIP, 번들 203bfae7…/d3bcfb95…)

- 대상 확인: 12-04 ZIP의 두 실패 번들은 같은 쌍(vs 7,628 B + fs 255,588 B, translator b0813430)이며 spirv-val(vulkan1.2) 통과. 기존 분석(uber-13-host-analysis.md)의 쌍과 같음.
- 도구 추가(lagfx f27303f): tools/spv_ptrarg_audit.py(+offline 시험). 함수별 포인터 인수의 저장 클래스·읽기/쓰기·피호출 호출부 인수 출처·같은 root 별칭·인라인 차단 요인을 표로 냄. 모듈은 바꾸지 않음.
- 실측 [V]: 포인터 인수 32개 = UniformConstant 15(전부 읽기, 인수는 전역 변수) + StorageBuffer 16(**전부 읽기 전용, store 0**, 인수는 전역 또는 전역의 AccessChain 40/전역 14) + Function 1(읽기/쓰기, 지역 변수). 호출 중 같은 root를 두 포인터 인수로 넘기는 경우 **0건**(별칭 위험 없음). PtrAccessChain 인수로 넘기는 호출 **0건**(OpPtrAccessChain 61개는 피호출 함수 안의 인덱싱) → CreateFixFuncCallArguments가 OpAccessChain만 본다는 점은 이 모듈에서는 문제가 아님.
- 인라인이 막히는 이유 [V]: spirv-opt --inline-entry-points-exhaustive로 호출 162→57, 그러나 남는 함수 13개는 모두 **루프 1 + Switch 1 + 반환 2개**(번역기의 dispatch-loop 구조, 14개 함수에 Switch case 총 597개)이고, 값 인수만 있는 함수도 같은 이유로 남음. 즉 포인터 인수가 인라인을 막는 것이 아니라 "루프 안 조기 반환"이 막음(검토안의 "포인터 인수 정리를 먼저"는 이 모듈에서는 순서가 맞지 않음).
- 패스별 [V](모두 spirv-val 통과, --preserve-bindings --preserve-interface): 인라인만 명령 13,814→22,816(+65%), 포인터 인수 함수 정의는 그대로(죽은 함수 미제거). 인라인+--eliminate-dead-functions: 함수 56→14, 포인터 인수 32→6, 명령 20,233(+46%), 256→393 KB. --fix-func-call-param(CLI 이름): 효과 없음(+200 명령, 호출·인수 수 불변). --combine-access-chains / --remove-dont-inline: 변화 없음. --trim-capabilities: StorageBuffer16BitAccess(4433)만 제거; **VariablePointersStorageBuffer(4441)는 남음** — 남은 dispatch-loop 함수 223(1,406 명령, 12회 호출)이 StorageBuffer 포인터 인수 2개를 계속 받기 때문. 전체 체인(인라인→접근 체인 결합→지역 접근 변환→SSA→분기 제거→CFG 정리): 19,638 명령, 그러나 phi 696·1.1 MB.
- 기존 기기 결과와의 관계: 크기·지역 변수를 줄인 변형은 이미 시험됨(SSA 승격 -23%: 컴파일 36 s·DEVICE_LOST 동일, 후속 52; spirv-opt inline/ssa/local-single-block/scalar/O 변형은 이전 라운드 자산으로 존재). 이번 인라인 변형이 기기에서 어떻게 되는지는 **시험하지 않았음**(자산 파일을 만들었을 뿐 기기에 올리지 않음). 이 호스트 결과는 -13의 원인을 가리키지 않음.
- 검토안 중 새로 확인된 것: (1) 인라인 차단 원인 = dispatch-loop+조기 반환(14개 함수/597 case) (2) StorageBuffer 포인터 인수는 읽기 전용·별칭 없음 → 인라인 가능한 소형 함수(9·10개)를 인라인하면 포인터 인수가 32→6으로 줄고, 나머지는 dispatch-loop 함수 223·269에 집중 (3) VariablePointers 제거는 함수 223의 구조화 없이는 불가.
- 하지 않은 것: dispatch-loop 구조화(검토안 5번, 신규 구현), LLVM/Mesa 코드 이식(clean-room 규칙상 코드 복사 없음, 알고리즘 참고만), Strict 모드로 미처리 AIR 함수 목록(1번), 기기 시험. 다음 후보: 함수 223의 dispatch-loop을 구조화 가능한지(블록 92개, case 86개) 호스트에서 먼저 판정.

## 242. 241번 정정 + merge-return 실측 + 오피코드 68/70 오류 수정

**정정(241번 서술의 수정)**
- "별칭 위험 없음"은 과한 표현이었음. 정확히는 "한 호출 안에서 같은 root 변수를 쓰는 포인터 인수는 발견되지 않았고, 서로 다른 변수가 같은 (DescriptorSet, Binding)을 공유하는 쌍도 발견되지 않았다(다른 root 쌍 166개는 비별칭이 증명된 것이 아님)". 이 모듈의 증거는 거기까지.
- 인라인 차단 원인 "루프+반환 2개"는 추정(suspect)이었으나 CFG 분석으로 확정: 루프 영역 안에 OpReturn/OpReturnValue이 있는 함수 14개(SPIRV-Tools 인라이너의 HasNoReturnInLoop 조건과 같은 종류). dispatch loop(루프 머리 또는 그 직접 후속에 Switch 대상 3개 이상) 14개, case 597.
- 오피코드 오류(진단 도구): spv_ptrarg_audit.py가 OpInBoundsPtrAccessChain을 68로 썼으나 SPIRV-Headers 값은 70이고 68은 OpArrayLength. 수정함. 이 모듈에는 OpArrayLength가 0개라 기존 수치(PtrAccessChain 61 등)는 바뀌지 않음.
- 같은 오류가 lagfx 본체에도 두 곳 있었음(진단 전용, 번역 결과에는 영향 없음): src/vulkan/caps.c:365(Int64 접근 체인 인덱스 카운터가 68을 체인으로 취급하고 70을 놓침), src/vulkan/pipeline_build.c:91(g7-spv-stats의 chain 합계가 65..68 → 65,66,67,70). 둘 다 수정. 번역기·spv_ssa·spv_dce·spv_reflect·spv_lower_int64는 이미 70을 올바르게 썼음(전수 확인). 이 두 곳을 직접 검사하는 전용 시험은 없음(lagfx 전체 시험 254 통과·0 실패·3 건너뜀).
- 241번 보고의 "UI 확대·전체화면·입력 패널 미착수"는 틀림: 전체 화면 실시간 보기, 확대/초기화, 소프트 키보드, 소형 측면 키보드가 코드에 있음(G7ExecActivity). 기기 검증 여부는 별개로 아직 기록 없음.

**분석 도구 보강(lagfx tools/spv_ptrarg_audit.py)**: 포인터를 OpAccessChain 계열·CopyObject·Bitcast·Phi·Select와 함수 호출을 통해 따라가며 load/store/copy-target/copy-source/atomic-write/atomic-load/array-length/passed-on/stored-as-value/other로 분류, 호출 그래프 고정점으로 "호출을 통한 쓰기"까지 판정, 분류 못 한 사용은 unproven. 반환의 루프 내 위치는 CFG 도달 가능성으로 계산. 시험 8건(오피코드 번호, 호출 경유 쓰기, CopyMemory, Atomic, Select 합류, 같은 root, 실제 모듈 사실).
- 재산출(실제 fs 255,588 B): 포인터 인수 32 = UniformConstant 15 read-only, StorageBuffer 16 read-only, Function 1 write. 간접 쓰기·합류·분류 불가 0건.

**Strict(미처리 AIR) 확인 [V]**: 같은 번들 vs.bc/fs.bc를 air-pair-translate로 재변환하면 fs.spv가 번들과 바이트 동일(255,588 B). LAGFX_LOG_LEVEL=trace로 버려진 AIR 명령 0건("dropping unhandled" 0), 인식 못 한 호출은 llvm.lifetime.start/end(void 표식) 각 2회뿐. LAGFX_UNDEF_SITES: OpUndef 2,148곳 중 1,874는 shufflevector의 undef 레인, 107+74는 undef/poison 상수, 72는 희소 텍스처 상태 필드(translate_function.c:6388) — 미처리 함수 아님. 변환기에 "Strict 모드"라는 이름의 스위치는 없고, 위 두 환경변수가 그 역할.

**merge-return 실측 [V]** (SPIRV-Tools v2025.1, --preserve-bindings --preserve-interface, 전부 spirv-val vulkan1.2 통과):

| 변형 | 바이트 | 명령 | 함수 | 블록 | 호출 | 다중 반환 함수 | Switch / case | 포인터 인수 | PtrAccessChain | VPSB |
|---|---|---|---|---|---|---|---|---|---|---|
| 원본 | 255,588 | 13,814 | 56 | 723 | 162 | 14 | 14 / 597 | 32 | 61 | 유지 |
| 인라인+죽은함수제거 | 393,216 | 20,233 | 14 | 681 | 57 | 14 | 14 / 597 | 6 | 90 | 유지 |
| merge-return만 | 258,348 | 14,035 | 56 | 765 | 162 | 0 | 28 / 597 | 32 | 61 | 유지 |
| merge-return+인라인+죽은함수제거 | 761,048 | 41,547 | 1 | 2,138 | 0 | 0 | 116 / 1,673 | 0 | 387 | 유지 |
| 위 + trim-capabilities | 761,040 | 41,546 | 1 | 2,138 | 0 | 0 | 116 / 1,673 | 0 | 387 | 유지 |

- merge-return은 반환 문제를 실제로 해결함(다중 반환 함수 14→0, 이후 인라인으로 함수 1개·호출 0·포인터 인수 0). 비용: 명령 3배(41.5k), 761 KB, 블록 2,138(-O 변형과 같은 모양). Switch가 28로 늘고(반환 합치기용 추가) 인라인 후 116 / case 1,673.
- VariablePointersStorageBuffer는 포인터 인수가 0이어도 남음: OpPtrAccessChain 387개가 있고 Element가 상수 0이 아닌 것 381·동적 6(원본도 60·1)이라 OpAccessChain으로 단순 대체 불가. VPSB 제거는 이 구조에서는 불가능하며 spirv-opt --trim-capabilities가 못 지우는 이유도 그것(해당 명령이 존재함).
- 해석: 인라인 제한은 기존 오픈소스 패스로 풀림(신규 CFG 구조화 엔진 불필요, 지시 7번 충족). 그러나 결과 모듈이 훨씬 커서 Adreno에서 -13이 사라질지는 오히려 불리할 수 있음(이전 기기 결과: 크기를 줄인 변형도 증상 불변, -O 계열은 같은 2,138 블록 형태). **기기 시험 없음. -13 원인 확정 아님.**
- 다음 후보(미실행): (a) 인라인 없이 merge-return만 적용한 변형(+0.2k 명령)을 기기 행으로, (b) 부분 인라인(소형·값 인수 함수만), (c) 기존 기기 행 결과표와 대조해 크기 가설이 약화됐다는 기록(후속 52)을 재확인.

## 243. Strict 재변환 정정 + OpPtrAccessChain 61개 전수 + 변형 3종을 독립 기기 행으로 동봉

**정정**: 242번의 "변환기에 Strict 모드라는 이름의 스위치는 없다"는 틀림. 내가 getenv 문자열만 검색해 env_flag1("…") 호출을 놓쳤다. translate_function.c:11227에 LAGFX_STRICT_INTRINSICS=1(기본 OFF: non-void air.* 호출 중 미처리 항목이 있으면 모듈 거부)과 LAGFX_ALLOW_UNLOWERED_LLVM(기본: 미낮춤 llvm.* 호출을 이름으로 거부, void 표식 llvm.lifetime.* 제외)이 있다. 242번의 "버려진 AIR 명령 0건"은 **trace 검사**(기본 설정)이고, 아래가 **Strict 검사**다. 둘을 구분해 기록한다.
- Strict 검사 [V]: LAGFX_STRICT_INTRINSICS=1로 같은 번들(vs.bc/fs.bc)을 air-pair-translate로 재변환 → 종료 0, 거부 없음, vs.spv·fs.spv가 번들과 바이트 동일. 즉 non-void 미처리 intrinsic 없음이 Strict 설정에서도 확인됨.

**OpPtrAccessChain 61개 전수 [V]** (원본 fs 255,588 B):
- 61개 전부 **베이스가 함수 매개변수**(피호출 함수 안의 `p[i]`), StorageBuffer, 추가 인덱스 없음. 함수별: 223(상수 Element 1..6, 총 28개 v4f32), 206(2), 230(4), 247·248·251·252(각 2 또는 3), 249·250·253·256(각 4), 258(3), 183(동적 Element 1개, f16). 원소 형식은 v4f16 / v4f32 / f16. 호출부가 넘기는 값은 `AccessChain(root, 0, K)`(K 상수, 223은 0,7,14,…)이고 그 K가 매개변수의 시작 원소.
- StorageBuffer 포인터 인수 16개·호출부 54곳 전부: **root 전역 변수가 (피호출 함수, 매개변수)당 정확히 1개**, 체인 인덱스는 전부 상수(마지막 인덱스 동적 0건). 인수 3개(223 p6, 271 p1, 272 p1)는 root 자체(Block 구조체 포인터)를 넘김.
- 따라서 이론상 동등 표현이 있다: `p[i]`(= root 배열의 K+i번째 원소)를 `AccessChain(root, 0, K+i)`로, 즉 포인터 매개변수를 정수 시작 위치(또는 상수 접어넣기)로 바꾸고 피호출 함수가 root를 직접 참조. 이러면 StorageBuffer 포인터 매개변수와 OpPtrAccessChain이 모두 사라져 VariablePointersStorageBuffer 없이 표현 가능. **구현·동등성 검증은 하지 않음**(조건: 포인터 타입의 ArrayStride가 root 배열 stride와 같을 것, 223 p3의 12개 K 패턴은 정수 매개변수로, 단일 패턴은 상수로). 번역기 쪽 생성 코드(translate_function.c의 DATABUF/OpPtrAccessChain 경로, 6820행 근처)를 고치는 방식이 SPIR-V 후처리보다 안전하다고 판단되나 아직 시작 안 함.

**독립 재현 행 3종(원본 포함 4행으로 비교)**: lagfx에 F 행 `mergeret`, `inline-deadfn`, `mr-inline-deadfn` 추가(원본은 R0/R0V 행). 파일 3개를 현재 fs 해시 42efc320b0621ead로 assets/red에 동봉(258,348 / 393,216 / 761,048 B, spirv-val 통과, MANIFEST에 sha256). `mr-inline-deadfn`은 명령 3배라 기본 처리로 채택하지 않는 **실험 행**. 렌더링 결과 동등성 검증과 Qualcomm 기본 드라이버 vs Turnip 비교는 기기에서 하는 것이며 아직 안 함. 아이패드 Metal 참조 시험 연계는 검토만(같은 AIR·리소스 재현은 번들의 vs.bc/fs.bc/state가 이미 있음) — 시작 안 함.

**회귀 시험(오피코드 68/70)**: tests/spv-int64-report-unit.c(lagfx_spv_int64_report의 access_chain_indices): 65/66/67/70은 64비트 인덱스를 세고 68(OpArrayLength)의 리터럴 멤버는 세지 않음. 수정 전 코드로 되돌리면 정확히 2건 실패함을 확인.

## 244. 기기 로그 g7_cboot_1796395498046(APK 1c7335b / lagfx b081343, clone-001) 분석 + F 행 해시 정정

**대상 구분**: 이 실행은 Henge 1c7335b + lagfx b081343 APK다. 243의 F 행(mergeret / inline-deadfn / mr-inline-deadfn)과 lagfx 8983b2b는 **포함되어 있지 않다**(F 행은 이번에 시험되지 않음).

**기기 사실(로그에서)**: build_failed 12회 = 실패 번들 8개(pipefail 디렉터리), vkCreateGraphicsPipelines -13 12회(`VK_ERROR_UNKNOWN`), 전부 legacy_renderpass 경로, caps_mask=0x113f89e. 실패 쌍: (1) VS e8bd67312dd9d2e5(7,604 B)+FS **a36dd71adce5424f(260,004 B)**, air vs=b3ff20df fs=a08c83bf, color_format 44와 97 두 가지, 정점 입력 0개. (2) VS bff42686ad34ddb5(1,628 B, 정점 속성 4개 fmt109@0/fmt103@16/fmt103@24/fmt97@32, stride 48, air vs=636d180b)와 FS 4종(1,272 / 2,272 / 3,116 / 3,248 B) — 작은 셰이더 쌍도 실패. 행렬(LAGFX_PIPELINE_MATRIX, 2쌍만 확장): 우버 쌍은 M2·M3·M4·M6a·M9·M17~M21 모두 -13, VS 단독(+스텁 FS) BUILT, 상태만(M16) BUILT, 스텁 VS+실제 FS는 -13(참고용). 작은 쌍은 VS 단독(+스텁 FS)도 **-13**, 상태만 BUILT → 이 VS(bff42686…) 자체가 거부됨(과거 ade84f52 VS 기록과 같은 계열; M12는 half4 속성 없음으로 n/a).

**F 행 해시 정정(내 오류)**: 243에서 F 파일을 해시 42efc320b0621ead(255,588 B 모듈)로 만들었으나, 이 기기의 우버 FS는 **a36dd71adce5424f(260,004 B, FNV-1a64 43df39148c87f489)** 로 다른 모듈이다(기기의 caps_mask에 따른 번역 결과가 호스트 측정과 달랐을 가능성; 원인 미확정). 그대로면 F 행이 기기에서 n/a가 된다. 기기가 실제로 만든 fs.spv(pipefail_411c…)에서 같은 3종을 다시 만들어 a36dd71adce5424f 이름으로 동봉: mergeret 262,764 B / inline-deadfn 398,752 B / mr-inline-deadfn 771,424 B(전부 spirv-val spv1.4 통과, 입력과 다름, sha256은 MANIFEST). 42efc… 파일은 남겨둠. 기기 실행 전.

**화면/VM 쪽(로그 사실만)**: pvg_new 프레임 1,673, GPU swap 90회(RGBA16F 1920x1080) 후 약 30초 명령 정체(gap 30,260ms), 이후 swap #91 mapping=1. vbl ticks=0. 이 실행에서 입력 이벤트는 0(마우스·키보드·태블릿 delivered 0). JIT 전체 flush 6회, swap 0. 원인 추정은 하지 않음.

## 245. 기기 로그 g7_cboot_1796395993738(23:53, 붙여넣기 일부: 76~101초 구간만, 머리말·APK 식별 없음, lagfx 로그·export 미수신)

**로그에서 읽힌 사실만**: 이 실행은 파이프라인 -13이 아니다(g7-gpu-pipe resolved=11 failed=0 built=11 build_failed=0). 대신 GPU 명령 정체 후 fault: t=81s에 passes=12 draws=25 submits=13 submit_pending=1 cq_slow=2 vk_wait_timeouts=1 barrier_timeouts=1 barrier_holds=24,627 held_chan_mask=0x10 held_exec_mask=0xa ch1 pend=240(age 22.8s); t=91s에 cq_hard_timeouts=1 fault=1 cq_fault_completed=3 cq_fault_rejected=38; t=100s에 cq_fault_rejected=4,354, exec_received=774인데 passes=12 draws=25 그대로 → fault 이후 명령이 실행되지 않고 거부됨. swap 29회 전부 unresolved(no mirror surface: no exec ever drew into it), 화면 pvg_black/all-black. 첫 swap은 +74.8s(이전 실행은 +51s에 GPU 내용 있는 swap 90회).
**기타**: vbl ticks=0(이전과 동일), 입력 이벤트 0, JIT 전체 flush 5, swap 0, RSS 3.0 GiB / peak 4,714 MiB(이전 실행 3.1 GiB).
**미확인**: 어떤 submit이 끝나지 않았는지, fault가 복구되는지, 원인(드라이버 hang / fence 재사용(234) / 배리어 대기)은 이 로그로 알 수 없음. lagfx 로그의 vk wait/fence/barrier 줄과 export가 필요함. 추정하지 않음.

## 246. 245 정정·확정: 23:53 실행은 Turnip 드라이버(vk_driver=turnip), 우버 FS 해시 두 가지의 정체 + 정체 지점

**식별(lagfx 로그·export 수신)**: g7_cboot_1796395993738 = Henge 1c7335b / lagfx b081343 / clone-001 / **vk_driver=turnip**(`Turnip Adreno (TM) 725`, Mesa 26.0.0, api 1.4.335). 23:44 실행(…498046)은 시스템 드라이버(Qualcomm)였다. 245의 "APK 식별 없음"은 이로써 해소.

**해시 의문 해소(244 정정)**: Turnip 실행의 우버 쌍은 VS 832025a0a2babf46(7,628 B) + FS **42efc320b0621ead(255,588 B)**, 즉 지난번 F 파일이 기준으로 삼은 모듈이다. Qualcomm 실행의 FS는 a36dd71adce5424f(260,004 B). 드라이버(기능 목록)에 따라 번역 결과가 달라진다. → 42efc… F 파일은 **Turnip용**, a36d… F 파일은 **Qualcomm용**으로 둘 다 유효. 어느 쪽도 버리지 않음.

**Turnip에서 일어난 일(로그 사실)**: 우버 파이프라인(pipe_ref=27, color_format 44, 정점 입력 0, topology_plus1=4)은 **생성 성공**(result 0, -13 없음). 그러나 그 파이프라인으로 첫 pass의 첫 draw(1920x48 타깃, framebuffer_fetch=1, DrawIndexedPrimitives16 idx=6 inst=1)를 그리면 fence가 신호되지 않음: `vk wait: timeout`(2,007 ms) → exec 보류(stamp deferred) → 30초 한도에서 `GPU FAULT (hard timeout)` → 대기 stamp 실패 처리, 이후 새 exec 거부(cq_fault_rejected 4,354건, 패스 12/draw 25에서 정지). 같은 draw 직전에 로그 전체에서 단 한 번 `translate_render_draw_indexed: using dummy_vb placeholder (Stage 20% vertex buffers not wired)`가 찍힘(이 draw가 그 유일한 건). 상관만 확인한 것이며 이 placeholder가 hang의 원인인지, 셰이더 자체(255 KB, 루프 14개)가 원인인지는 미확정. 정체 번들 pipefail_544521050f1079de(exec-failure.txt 포함).

**의미**: 같은 우버 FS가 Qualcomm에서는 생성 단계 -13, Turnip에서는 생성은 되지만 실행에서 GPU hang — 드라이버 컴파일러 버그 하나로만 설명되지 않음(번역 산출물 또는 입력 쪽 가능성 포함). 미확정.

## 247. 기기 로그 g7_cboot_1796396957246(2026-12-05 00:09, 붙여넣기 일부: 약 59~94초, 머리말 없음 → 드라이버·APK 미확인)

**로그에서 읽힌 사실**: GPU fault 없음(cq_hard_timeouts=0, fault=0, vk_wait_timeouts=0, cq_ok=8,595). swap 290회 전부 GPU 내용(unresolved=0, RGBA16F 1920x1080), 표시 상태 pvg_new, 화면에 비검정 픽셀 56,717개(t=90s, 이전 Turnip 실행은 검정). 파이프라인 resolved=56 failed=0, built=46 build_failed=12(t=60s는 4) — 실패 쌍은 (b3ff20df/a08c83bf)와 (636d180b/3213e6a3·8b239e1b·5702c812·937c7b38·8767f728·941a28c1) 계열로 23:44 Qualcomm 실행(build_failed=12)과 같은 모양. draws 11,023 중 ok 8,395, no_pipeline 2,628(24%). framebuffer-fetch 파이프 13개 draw 64건은 이 실행에서 정상 처리(Turnip 실행의 hang과 대비). vbl ticks=0, 입력 0, JIT 전체 flush 5, swap 0, RSS 3.0 GiB.
**미확인**: 드라이버(헤더 없음; 실패 패턴이 Qualcomm 실행과 같아 시스템 드라이버로 보이나 확정 아님), APK 커밋, lagfx 로그 미수신. 화면 정확성(렌더 결과)은 로그로 판단하지 않음.

### 247 보정 (00:14 수신: cboot/lagfx 로그/export zip)
export-info 확인: run_henge_commit=1c7335b, lagfx=b081343(구버전 APK, 8983b2b 이전), run_vk_driver=system(Qualcomm), gpu_exec=ON, pipeline_matrix=ON, 300초 시험 제한 종료(g7-cboot-verdict: 시험 시간 제한). lagfx 로그에 GPU FAULT/hard timeout 없음, vkCreateGraphicsPipelines -13 반복. 즉 Qualcomm 시스템 드라이버 실행은 -13이 나도 fault 없이 끝남(Turnip의 draw hang과 대비). 이 APK에는 F행 파일 없음.
CI: cc51d85 "Android G7 lagfx APK" 실패 원인 = Maven Central 429(Too Many Requests, jsr305 pom) — 코드 문제 아님. 실패 job 재실행 → 성공(run 47358576432).

## 248. Y700(Adreno 730) 300초 로그 검토 → 작은 VS(-13) M22를 실제 빌드 경로에 연결 (lagfx af51e3e)

**검증한 사실(로그)**: 기기는 Adreno 730(vendor 0x5143, api 1.1.128, 시스템 드라이버), Henge 1c7335b / lagfx b081343. 작은 VS bff42686ad34ddb5(AIR 636d180b) + FS 87ecc05959232c29 쌍의 매트릭스: M0/M2/M11a 실패, M16·M22·M22n·M23 BUILT. M22 = 미사용 Location 입력 2개 + 명령 6개 제거만으로 vk=0. 이 쌍만 펼쳐짐(프로세스당 2쌍 제한, 나머지 FS 쌍 cb01…/e200…/c97c…는 "NOT expanded"). 우버 쌍(e8bd…/a36d…)은 M22 n/a, M23 FAIL.
**정정(리뷰문 vs 로그)**: "M11a 실패"는 작은 VS 쌍에서만 해당(우버 쌍에서는 M11a BUILT). M22가 다른 FS 쌍에서도 성공하는지는 로그에 없음(미확인).
**구현(lagfx af51e3e)**: 원본·caps 제거(variant 1)가 모두 실패했을 때, 양 stage의 미사용 Location 입력을 제거한 모듈로 재시도하는 variant 4를 기본 ON으로 추가(끄기: LAGFX_PIPE_FALLBACK_UNUSED_IN=0). 값 보존 변환이며 정점 입력 state/stride는 유지(M22, M22n 아님). 실패 경로에서만 비용 발생.
**호스트 시험**: 전체 255 OK / 0 FAIL / 3 SKIP. 신규: pipeline-fallback-draw-lavapipe에 미사용 입력 2개가 있는 VS(주입 "드라이버"가 거부) → variant 4 빌드 → 원본과 픽셀 동일(legacy+dynamic), 옵트아웃 시 실패 유지. pipe-retry-unit은 래더 격리를 위해 variant 4를 끔.
**미검증**: Adreno 730 실기기 빌드(-13 해소 여부), 실제 draw 완료/fence/화면 개선, 다른 FS 쌍에서의 성공, 렌더 동등성(기기). 완료 판정은 기기에서 draw 실행·화면 개선·fault 없음까지.
Henge: android-g7lagfx.yml의 lagfx 핀 8983b2b → af51e3e.

## 249. 로그 g7_cboot_1796398370472 (00:32, 180초): 여전히 구버전 APK
export-info: Henge 1c7335b / lagfx b081343, 시스템 드라이버, Adreno 730. variant 4(af51e3e) 로그 "BUILT with unread Location inputs" 0건 → 새 APK가 아님. -13 13건, GPU FAULT/hard timeout 없음, 시험 시간 제한 종료. 새 APK(6281969, CI run 47365257412 성공)로 설치 업데이트 후 재시험 필요.

## 250. 기기 로그 g7_cboot_1796399040109 (Y700 Adreno 730 시스템 드라이버, Henge 6281969 / lagfx af51e3e, 180초): variant 4 첫 기기 검증
**로그 사실**: variant 4 "BUILT with unread Location inputs removed" 8건(VS 2입력·6명령 제거 6건, FS도 일부 제거 2건) → build_failed 12→4(built 51). draws 8,315 중 ok 8,213, no_pipeline 102(1.2%; 이전 실행은 24%). 남은 no_pipeline은 전부 우버 쌍 b3ff20df/a08c83bf(pso36/pso65). cq_hard_timeouts=0, fault 0, swaps 840. 시험 시간 제한(180초) 종료.
**해석 한계**: 파이프라인 빌드와 draw 완료는 확인. 화면 정확성(렌더 동등성)은 로그로 판단하지 않음(이미지 별도 확인 필요). 우버 쌍은 여전히 -13(F행 시험 대상).

## 251. 기기 로그 g7_cboot_1796400327701 (Y700 Adreno 730, Henge 6281969 / lagfx af51e3e, clone-002, 300초)
**로그 사실**: variant 4 8건 BUILT(재현), built=55 build_failed=4(우버 쌍 등), draws 3,454 중 ok 3,366 / no_pipeline 88(2.5%), GPU 타임아웃·fault 0, GPU swap 128(clone-001 실행은 840). 시험 시간 제한 종료, macos_boot=not-determined.
**화면(PNG 직접 확인)**: t60s·t252s 모두 검정 화면 + 좌측 상단 포인터, nonblack_pct=0. 즉 파이프라인 빌드·draw 실행이 늘어도 이 실행(clone-002)에서는 화면이 그려지지 않음. clone-001(00:09) 실행과 부팅 대상이 달라 직접 비교 불가(clone-002 origin 기록 없음).
**해석 한계**: 검정 화면의 원인(게스트가 아직 그리지 않음 / 렌더 결과 오류 / 다른 clone 상태)은 로그만으로 구분 불가.

## 252. 기기 로그 g7_cboot_1796400990937 (01:16, 305초): 다시 clone-002 (요청한 clone-001 아님)
Henge 6281969 / lagfx af51e3e, Adreno 730 시스템 드라이버, clone-002(origin 기록 없음). variant 4 2건 BUILT, built=16 build_failed=2, draws 129 중 ok 116 / no_pipeline 13, swaps 24, fault 없음, 화면 nonblack_pct=0(검정+포인터), macos_boot 미판정. 게스트 GPU 활동 자체가 매우 적음(draw 129건; clone-001 실행은 8,315건). clone-002는 GPU 활동이 거의 없는 상태로 보이며 variant 4의 화면 효과 판정에는 부적합 → clone-001 재시험 필요.

## 253. Render Replay 실제 실행: 20261205-011630-937 캡처(clone-002, 71 pass)를 lavapipe에서 재생
도구: `render-replay capture <dump> <out>`(이미 구현됨; pass별 captured/replay PNG + 바이트 비교). **실행 결과**: 71 pass 중 pass 24 / FAIL 11 / SKIP 36(캡처된 post 이미지 없음), 비교한 68,645,712 픽셀 중 1,802,715 차이.
- **작은 차이(FAIL 5건: pass 2,7,8,13,14)**: 픽셀 1~17개, 최대 오차 0.0039(=1/255) 이하 → 반올림 수준, 렌더 오류로 보지 않음(미확정).
- **실질 차이(FAIL 6건: pass 28,30,31,33,36,38)**: slot0는 0 차이, **slot1만** 90k~722k 픽셀 차이(worst inf). 캡처본(기기 Adreno 730 출력)의 slot1에는 좌상단 320x384 영역에 NaN/Inf·잡음 값이 있고, lavapipe 재생은 같은 영역이 0. → 최초 기기-재생 불일치 지점은 pass 28 slot1.
- **검은 화면과의 관계**: 마지막 pass들(61~71)의 slot0는 캡처와 재생이 일치하고 둘 다 검정. 즉 엔진이 받은 명령이 검정을 그리는 것이 기기·재생에서 같이 재현됨 → 이 clone-002 실행의 검은 화면은 렌더 엔진의 마지막 단계 오류라는 증거가 없고, 게스트가 아직 내용을 그리지 않은 쪽과 합치(단정 아님).
- **미확정**: slot1 잡음이 (a) 기기에서 초기화되지 않은 attachment(loadOp DONT_CARE/LAYOUT_UNDEFINED) 읽기인지, (b) 기기 셰이더 연산 차이인지. 원인 미확정이라 소스 수정은 하지 않음. 한계: 재생은 lavapipe(Adreno 아님), 캡처는 256 draw/128 MiB 제한, clone-002(GPU 활동 적은 실행).

## 254. pass 28 slot1 NaN/Inf 조사 (캡처 index.txt + 원본 blob 직접 분석) — 리뷰문 8항목 중 확인된 것
- **slot1 속성(pass 28)**: ref=110, RGBA16Float(vkfmt 97), 1920x1080, **load=0(DontCare)**, store=Store. 2 draw: draw63(전체화면 quad, blend=0) + draw64(indexed, **blend=1**, 7 바인딩, 샘플 텍스처 img131=BGRA8 전체 캡처 trunc=0). write_mask=15, color_fmts=97,97.
- **pre/post 이미지(원본 blob)**: pre(img129) 0 픽셀 비영(전부 0, NaN/Inf 0). post(img130)는 좌상단 (0,0)-(319,383)에 비영 90,400px, **NaN/Inf 51,891px**, 그 밖은 0. → 기기에서 이 pass가 해당 영역에 NaN/Inf를 만들었고, 같은 입력의 lavapipe 재생은 0.
- **리뷰문 가설 정리**: (a) 엔진 mirror의 pre는 0이라 "게스트가 쓴 쓰레기를 읽음"은 아님. (b) 그러나 엔진 mirror와 실제 VkImage는 별개이며, Vulkan loadOp=DONT_CARE + blend(dst 읽기)에서 타일 기반 GPU(Adreno)는 타일을 메모리에서 채우지 않아 dst가 미정의일 수 있음(lavapipe는 0) → **미배제**. (c) 셰이더 half 정밀도 오버플로(relaxed precision) 가능성도 미배제. 샘플러 binding 20 idx -1은 엔진이 default sampler로 처리(arm64_exec_run.c:1322)하므로 replay의 "left unbound" 메모는 무관.
- **구현(lagfx 7fb495b)**: Metal→Vulkan colour load op 매핑을 color_load_op.h로 분리, 단위시험(Clear/Load 불변, DontCare 기본 불변). 옵트인 A/B 스위치 LAGFX_COLOR_DONTCARE_LOAD=1(DontCare→LOAD; DontCare에서 항상 합법). **기본 OFF — 원인 미확정이라 영구 수정으로 적용하지 않음**(정상 LOAD 불변, 호스트 시험 256 OK/0 실패).
- **미완**: 이 스위치를 Henge 실행 옵션(G7CloneBoot env)으로 노출하는 연결과 새 APK는 아직 없음 → 기기 A/B(스위치 ON/OFF에서 pass 28 slot1 NaN/Inf 유무) 미실시. Henge 핀은 이 항목으로 갱신하지 않음.
- **36개 비교 불가 pass**: SKIP 사유는 "no captured post image"(캡처 제한 256 draw/128 MiB, blob trunc=1 13건)로 확인됨. 분류 도구 보강은 미착수.

## 255. pass 28 slot1 NaN/Inf의 직접 원인 후보 확정(SPIR-V 분석) + 수정 (lagfx 29a63d6)
**SPIR-V 분석(캡처된 셰이더, 기기 시험 불필요)**: draw63 FS(364 B)와 draw64 FS(3,404 B) 모두 **Output은 Location 0 하나뿐**이고 Location 1은 *Input*(varying)이다. 그런데 두 draw의 파이프라인은 color_fmts=97,97 / write_mask=15로 **attachment 1(slot1, RGBA16F)에도 쓰기가 켜져 있다**. 즉 셰이더가 쓰지 않는 attachment에 Vulkan이 *정의되지 않은 값*을 기록(draw64는 blend=1: dst 혼합까지) → Adreno에서 NaN/Inf, lavapipe는 0. Metal은 셰이더가 쓰지 않는 attachment를 변경하지 않음(가정: Metal 동작 근거 기억 기반, 기기 확인 전). 리뷰문의 "Draw63이 slot1을 초기화하지 않았을 수 있다"가 정확히 맞았음.
**수정(실제 런타임 경로)**: pipeline_build.c — FS SPIR-V에서 Output Location 마스크를 읽어(lagfx_spv_fragment_output_mask; Location 없음/배열·구조체 출력/비 SPIR-V면 "전부 기록"으로 보수 처리), 쓰지 않는 attachment의 colorWriteMask=0·blend 끔. independent_blend 지원 시, ncol>1일 때만. 끄기: LAGFX_UNWRITTEN_OUTPUT_MASK=0. 한 번만 로그 "colour attachment mask … never written".
**A/B 보강**: LAGFX_COLOR_DONTCARE_LOAD=2(DontCare→CLEAR(0)); 모드=0 off/1 LOAD/2 CLEAR. Henge 시작 화면에 두 진단 체크박스(LOAD, CLEAR 우선), G7CloneBoot env + 부팅 노트 "dontcare_mode=". 로그: "color-load: DontCare attachments are mapped to …".
**호스트 시험**: 전체 257 OK / 0 실패 / 3 SKIP. 신규: 캡처 draw63 FS로 출력 마스크 =1 확인, 비 SPIR-V 보수 처리, load op 매핑(모드 0/1/2). **미시험**: 이 수정이 Adreno에서 NaN/Inf를 없애는지(기기), 다중 attachment 파이프라인 회귀의 화면 영향(기기). 정확한 완료 판정은 기기에서 pass 28 slot1 NaN/Inf 0 + 화면 개선까지.
**미해결·미착수**: draw별 중간 출력 캡처, Compute 84건 / mapped 70건 분류, pass 61~71 입력 텍스처 역추적, 우버 F행, framebuffer fetch 배리어 점검.

## 256. 리뷰 반영: 출력 마스크 보강 + 실제 2-attachment 렌더 회귀시험 + 기기 A/B 옵션 (lagfx 42bc3ef)
**정정**: 255의 "직접 원인 확정"은 과함 — 정확히는 *셰이더가 쓰지 않는 attachment에 쓰기가 켜져 있다는 결함을 소스로 확인*했고, Adreno에서 NaN/Inf가 실제로 사라지는지는 기기 확인 전. "Metal은 미출력 attachment를 변경하지 않는다"는 가정은 검증 전(Apple 예제는 출력하지 않는 attachment의 쓰기를 명시적으로 끔) → 이 수정은 "쓰지 않는 attachment는 쓰지 않는다"로 해석되며, Metal이 다른 값을 기록하는 경우는 기기/Metal 기준 대조 필요.
**보강(pipeline_build.c)**: 선택된 FS entry point의 interface에 있는 Output만 분석; Component 데코레이션·변수/Location/타입 테이블 한도 초과·배열/구조체 출력·entry 없음이면 분석 포기(= 아무것도 마스크하지 않음)로 보수 처리; 선언 기반이며 OpStore를 따라가지 않는 한계를 헤더에 명시. 집계 카운터 4종(마스크된 파이프라인 수·attachment 수·independentBlend 부재로 미적용 수·분석 포기 수); 로그는 처음 8건.
**회귀시험(신규 mrt-unwritten-output-lavapipe)**: 실제 두 attachment draw(legacy render pass와 dynamic rendering 각각, blend 끔/켬): Location 0만 쓰는 FS → attachment 0에 삼각형·attachment 1은 전 픽셀 clear 색 유지, 두 출력 FS → attachment 1에도 삼각형, 출력 attachment 0은 동일. **수정 없이(LAGFX_UNWRITTEN_OUTPUT_MASK=0) 실행하면 attachment 1이 덮어써져 시험이 실패(판별력 확인)** — lavapipe도 미정의 값을 기록한다는 뜻(앞선 재생에서 0으로 보인 것은 우연한 값).
**호스트 시험**: 261개 중 258 OK / 0 실패 / 3 SKIP.
**기기 A/B 옵션(Henge)**: 시작 화면 진단 체크박스 "쓰지 않는 attachment의 쓰기 마스크 보정 끄기"(같은 APK에서 수정 전/후 비교), 부팅 노트 `unwritten_output_mask=`. 핀 42bc3ef.
**미완**: 기기에서 NaN/Inf 수와 화면 비교(clone-002 동일 캡처 조건 + clone-001), DONT_CARE/LOAD/CLEAR 3조건 비교, independentBlend 없는 기기 대응(미적용 상태 유지, 카운터만).

257. **G7ExecActivity 기본 화면 재구성 + 메뉴 명칭 사용자화 (구현만, 컴파일은 CI, 기기 미확인)**: 기본 화면 순서 = ① macOS 설치 파일 다운로드 → ② 설치 환경 테스트·상태 확인 → ③ macOS 설치 시작(동의·취소 유지) → ④ 복제본 관리(선택): macOS 복제본 만들기 · 기존 복제본 복사 · 저용량 복제본(COW) 만들기가 인접 → ⑤ macOS 실행: 복제본 실행 · 원본 macOS 실행 · 복구 모드 실행 · 중지. 저장공간·보관·삭제·COW 초기화·진단은 접이식 '고급'에 그대로(같은 View·리스너 재배치, 삭제 없음). 복원 완료 시 고급을 펼치지 않고 안내 문구만 갱신. 명칭: G7·희소·IPSW/ROM/ECID(상세만)·부팅→실행·복원→설치. 실패 경로의 고급 펼침은 유지. 실제 화면 순서 확인은 CI APK 빌드 후 기기에서.

258. **검토 반영(메뉴 2차, 구현만 · CI 컴파일/기기 미확인)**: ① 실제 '복원 환경 테스트' 기능은 앱에 없음(30초 시험은 존재하지 않음) → 버튼을 오해 없게 '설치 상태 확인'으로 정정(기능은 기존 상태 대화상자 그대로), 대화상자 제목·버튼을 설치 용어로. 새 시험 기능은 만들지 않음. ② autoBootBtn을 설치 준비 카드에서 '4. macOS 실행' 그룹 맨 위로 이동(표시 조건 그대로: 설치 완료 쌍). ③ '저장공간 관리'(보관·삭제·사용량·COW 초기화)와 '고급 설정 및 진단'을 각각 별도 접이식으로 분리. ④ 상태 의존 활성화: 새 복제본·원본 실행=설치 완료 쌍 필요, 복제본 실행·복사·복구 모드=유효 복제본 필요(기존 복제본은 원본 없이도 실행 가능), 이유를 안내 문구로 표시. ⑤ 대화상자 일부 명칭 통일(나머지 상태 문구의 '복원/부팅'은 미정리).

259. **GPT 리뷰(검은 입력 텍스처·Compute 84·mapped 70·Replay 8 MiB) 직접 검증 — 캡처 ZIP 011630-937 기준**
  - **ref 99 (1920x1080 BGRA8, gen 323)**: 자료 일치(blob 71/75 모두 0바이트 외 값 없음). 단 해석은 달라짐: 캡처 안에서 ref 99에 쓰는 pass는 22 하나뿐(139 att 중 1건)이고 그 draw 46은 전체 화면 사각형(정점 0..1920x0..1080)을 정점 속성0=(0,0,0,0)으로 칠하며 FS 바인딩이 없음 → 제로 채우기와 일치. 이후 pass 23~71은 이 면을 다시 쓰지 않음. 따라서 '생성/전달 실패'가 아니라 '게스트가 0으로 칠한 뒤 다른 곳(예: compute task 3, 캡처 밖 쓰기)이 채우지 않음'이 현 단계 가설. 확정 아님.
  - **Compute 84**: 모두 type 1 세그먼트, Tag 219/208/203/206/204/200 반복(826 내부 명령). 소스 대조: 여섯 태그 모두 arm64_compute.c에 디코더가 이미 있고(레이아웃 일부 ASSUMED), 기본 OFF(LAGFX_ARM64_COMPUTE=1 필요, Henge 진단 옵션 'Compute 실행 실험'). 즉 84건 = '미구현'이 아니라 'OFF로 미실행'. Tag 200 첫 payload 4,8,1,32,32,1은 가정한 배치(u64 groups[3], u64 threadsPerThreadgroup[3]; 총 56 B)와 모순 없음(그룹 4x8x1, 스레드 32x32x1=1024).
  - **mapped 70**: 전부 site 0 = 'descriptor does not decode'. 로그 g7-mapdesc-undecoded: fourcc 0x34323266('422f' 8비트 이중평면 4:2:2) + Metal 포맷 541 + plane 0. GPT 표의 포맷 123은 별개 요청이고 70건과 대응 확인 안 됨. 541은 ms_plane_for(541)=0 이라 거절; 이미 opt-in 경로(LAGFX_422F_RGB541=1, 변환 의미 ASSUMED, 쓰기 되돌림 없음)가 있음 → Henge 진단 옵션 'Henge 422f 영상 면 RGB 변환 실험' 추가(기본 꺼짐, 기억 안 함, boot note rgb541=).
  - **Replay 8 MiB**: 사실. 1080p RGBA16F=15.8 MiB, 캡처 객체 한도 기본 8 MiB(LAGFX_ARM64_DUMP_DATA_MAX_OBJ) → 546/1080행만 저장. 수정: 기본 32 MiB; render-replay는 잘린 post 이미지를 전체 일치 PASS로 세지 않고 PARTIAL(rc 78)로 분리.
  - **이전 보고 정정**: '마지막 pass 61~71 출력 일치'는 잘린 546행 비교였고(재실행: 전체 PASS 0, PARTIAL 4, FAIL 1(pass 62: 거의 전 픽셀 최대 1 차이), SKIP 6(post 이미지 없음)), 전체 화면 일치의 근거가 아님.

260. **기기 로그 093546-352 (APK 02a0c15, clone-001, Render Replay OFF, 132 s, 사용자 취소)**: Henge 02a0c15·lagfx 42bc3ef(쓰기 마스크 보정 포함) 빌드. 결과: build_failed=0, pipeline_unresolved=12 → no_pipeline 108/615 draw(전부 pso0 none_set: 파이프라인 참조가 해석되지 않은 draw, 컴파일 실패 아님), seg_unsupported=204(전부 compute, OFF), mapped_unsupported=160(전부 site 0, 전부 '422f' + 포맷 541 — 이전 로그와 같은 종류), 화면 출력 단계 도달(30 s 표기), 게스트 화면 정상 여부는 로그로 판정 불가. 이 로그에는 쓰기 마스크 보정이 적용됐는지 보이는 줄이 없었음 → lagfx 9a84824에서 g7-unwritten-mask 줄(마스크 적용 파이프라인/attachment 수) 추가. 이 실행만으로 보정 효과·화면 개선은 판정하지 못함.

261. **리뷰 2건(S23 Ultra, Adreno 740, 093546-352) 검증·반영**: 이 로그의 기기는 SM-S918N(Adreno 740, Vulkan 1.3.128) — 이전 Y700(Adreno 730) 로그와 다른 기기.
  - **fbfetch 12건**: 확인(LAGFX 31568행 'framebuffer-fetch pipeline not built (no_local_read)'). 앞서 ledger 260의 '컴파일 실패 아님, 참조 미해석' 설명은 부정확했음: 108 draw의 실제 원인은 이 12개 Fetch PSO가 Local Read 부재로 만들어지지 않은 것(pso0 표기는 진단상 참조 소실). 소스 확인: Legacy VkRenderPass 백엔드에는 입력 첨부(GENERAL 레이아웃, 겹치는 primitive 분할) 기반 fetch가 이미 구현돼 있으나 백엔드는 'Dynamic Rendering 유무'로만 선택되어 S23이 사각지대였음. 수정: lagfx bbbe1eb에 opt-in `LAGFX_VK_AUTO_LEGACY_NO_LOCAL_READ=1`(Dynamic Rendering 있고 Local Read 없을 때 Legacy 선택; 정책 단위시험 추가, 호스트 259/0). 기본 OFF인 이유: 모든 draw의 기록 방식이 바뀌고 Legacy는 lavapipe에서만 검증됨. Henge 진단 옵션으로 노출. 효과(108건 감소, 화면)는 기기 미확인.
  - **-13 4건**: 확인·이전 작업과 일치(변형 4=M22로 복구 4/4, build_failed=0의 이유). 리뷰 표의 write mask 15 0 15 15는 덤프 기록 그대로이며 '마스크만으로 해결 안 됨'은 맞음(-13은 M22로 해결). M22 출력 정확성(미읽기 입력 제거가 의미를 바꾸지 않는지)은 호스트 시험 draw 동등성으로만 검증됨, 실기기 픽셀은 미확인.
  - **Viewport 0x0 의혹**: 코드로 반박 — 게스트가 설정하지 않으면(m_vp_set=false) lagfx_vk_region_to_vk가 렌더 대상 전체 크기를 기본값으로 쓴다(draw_record.c:67). 로그의 0x0은 '게스트가 설정 안 함' 진단값. 실제 Vulkan 전달값 기록과 단위시험은 아직 없음(미완).

262. **리뷰(백엔드 선택·G7 생략 부팅) 검토**:
  - **G7 생략 주장은 로그와 맞지 않음**: S23 실행 로그의 clone-001은 'install-pair/done'에서 복사(원본 state=done, 복제본 state=done, 둘이 일치). state=done은 앱의 복원 실행기(runner)가 쓰는 값뿐이라(G7ExecLauncher/G7Storage) '실제 복원이 끝난 쌍'이 이 기기 저장소에 있었다는 뜻이다. 그 복원이 언제 어느 APK에서 있었는지는 이번 자료에 없고(S23 복원 로그 미보유), 사용자가 '복원 테스트'로 부른 버튼은 상태 대화상자(디스크를 쓰지 않음)다. → G7 단계 생략이 아니라 '이전에 끝난 복원 재사용'이 소스·로그와 일치. 사용자 확인 필요(질문: S23에서 G7 실제 복원을 언제 했는지).
  - **Legacy fetch 기존 시험**: 'arm64 exec render, legacy render pass forced'(lavapipe+검증층)가 fetch 두 draw 상호 읽기, 겹치는 primitive 한 draw의 분할(fbf_split) 후 '두 번째 fragment가 첫 번째 쓰기를 읽음' 픽셀 단언을 이미 수행한다(두 백엔드). 한계: lavapipe는 순서대로 실행하므로 실제 GPU의 겹침 순서 보장은 증명하지 못함(분할 카운터로만 고정). RGBA8/RGBA16F 혼합, LOAD/STORE 보존, Dynamic-Legacy 결과 직접 비교 시험은 없음(미작성).
  - **Viewport/Scissor**: lagfx viewport-default-unit 추가(미설정=렌더 대상 전체, 두 크기, y 뒤집기 유무; 명시 0x0 viewport=EMPTY, 명시 빈 scissor는 별개, 큰 scissor 클램프). 실제 Vulkan 전달값 로그는 아직 없음.
  - **검은 화면 단서(CBOOT 2368~2408)**: +72.5 s~+102.7 s 사이 30.18 s 동안 게스트 GPU 명령이 없다가(g7-gap) 방향키 직후 재개; 재개 후 swap #32~#34가 mapping 1·3·1(RGBA16Float, 간격 전 mapping 10과 다름)에서 일어나고 draw 2건(viewport 미설정=기본값 적용). 최종 표시 mapping은 black. 이 mapping들의 내용(0인지)·생성 경로는 이 로그만으로 미확인.

263. **리뷰(ledger 262) 반영**:
  - **정정**: ledger 262의 'G7 생략 주장은 로그와 불일치'는 부정확. 정확한 정리: '기존 복원 완료 원본(install-pair/done)이 있었다는 것은 로그·소스와 일치. 이번 작업에서 G7 실제 복원을 실행하지 않았다는 사용자 설명과 모순되지 않으며, 기존 복원 완료 원본을 재사용했을 가능성이 높다. 최초 복원 시점·APK는 미확인(개발은 이와 무관하게 진행).' 메뉴 개선(복원 완료 원본이 유효하면 G7 실제 복원 생략 가능을 상태 안내에 표시)은 검토 항목으로 남김(미구현).
  - **30 s 공백**: 정적 UI 입력 대기일 수 있어 오류로 단정하지 않음. 
  - **새 사실(093546-352 로그 직접 확인)**: ① display-policy 전이: swap 1 비검 → 2 검 → … → **swap 30 비검(마지막 비검은 화면) → swap 34 검(키 입력 후 첫 검은 swap)**; swap 31~33은 전이 기록이 없어 비검 유지. ② no_pipeline 108 draw의 시간대(multi_pairs)는 모두 ~0.2–39.8 s로 **키 입력 이후(≥102 s)에는 없음** → Fetch 12건 누락은 방향키 이후 검은 화면(swap 34)의 직접 원인 후보에서 약해짐(그 구간 draw는 이미 본 PSO 조합이라 'new' 로그가 없고 ok였을 가능성이 큼, 확정 아님). ③ 이 실행은 GPU 덤프 OFF라 mapping 1·3의 픽셀·생성 경로는 이 자료로 추적 불가 → swap 32~34 구간을 Render Replay/덤프로 캡처해야 함(LAGFX_ARM64_DUMP_DATA_DRAWS 범위 지정 가능).
  - **그래픽 시험**: mrt 회귀시험을 BGRA8 + RGBA16Float(S23 로그의 렌더 타깃 포맷), 명시적 기대 바이트(clear (0,0,1,1), FS 색 (1,0,0,1))로 확장, dynamic/legacy 양쪽 통과(lagfx f99a957). 마스크 끄면 실패하는 판별력 유지. 아직 없음: LOAD/STORE 보존, Dynamic-Legacy 결과 비교, 혼합 포맷 fetch, MSAA fetch.


## 264 — pass 62 ±1 차이 분류 + Replay SKIP 분류 (lagfx 커밋 위 참조)
- pass 62 slot0 "1047814/1048320 differ, worst 1"은 **알파 채널만** 다름. RGB는 캡처·재생 모두 546행 전부 0(검은색), 알파는 캡처 1.0 / 재생 0. 원인: load=1이지만 pre 이미지 blob이 캡처되지 않아(pre blob=0) 재생이 0에서 시작. 렌더 오류의 증거 아님(단, RGB 전부 검정이라 이 패스는 판별력도 없음 — 기기에서도 해당 546행은 검정).
- render-replay: RGB/알파 최대차 분리 보고, 캡처의 비검정 픽셀 수 보고, pre 미캡처 + 알파만 차이 + 전부 검정이면 PARTIAL(78)로 분류.
- SKIP 20개 분류: 텍스처 포맷 미지원 3(pass 1/4/12), 홀수 pass 39~71 17개는 slot0/1 post 이미지 없음(재생 PNG만).
- 새로 보임(미조사): pass 28~38 slot1에서 worst inf(캡처 쪽 NaN/Inf 추정) 90400픽셀; pass 2/7/8/13/14 소수 픽셀 1/255 차이(반올림 추정). 후속 분석 대상.

## 265 — pass 28~38 slot1 NaN/Inf 원시 분석 (lagfx 15a173f)
- 캡처 post(blob 77, ref 110, load=0 DontCare)를 FP16 원시로 직접 집계: 1,048,576px 중 NaN 51,889px, Inf 2px, 비영 90,400px. 비영 영역은 x<320, y<384(행당 2560바이트)로 한정, 나머지는 0. 값은 무작위(RGBA8로 보면 노이즈), 패턴 0xFFFF/0x00FF 반복 다수. 렌더 결과 모양이 아님.
- 재생 쪽 NaN/Inf = 0. 따라서 비교 프로그램 오류가 아니라 **캡처(기기 GPU 이미지) 쪽 값**. 5개 패스(28/30/31/33/36) + 38은 NaN 52,096 / Inf 11로 동일 양상.
- 해석(가설, 기기 확인 전): slot1은 DontCare, 파이프라인 blend 켜짐(blend=1, add) → 기기는 정의되지 않은 목적지 값 위에 합성. lavapipe 재생은 0 초기화라 일치 불가. 미기록(write mask)만의 문제인지, blend 대상 DontCare인지는 slot1 마스크/FS 출력 확인 필요. 이전 LAGFX_COLOR_DONTCARE_LOAD=2(CLEAR 0)가 기기 A/B 후보.
- 이 쓰레기값이 이후 샘플링되는 리소스라면 NaN 전파로 화면 이상 가능(미확인).
- render-replay: capture/replay NaN·Inf 픽셀 수, capture-only/replay-only NaN 집계, [FAIL_NONFINITE] 태그 추가. 판정 상위 분류는 유지(FAIL).
- 나머지 FAIL 5개(pass 2/7/8/13/14)는 worst ≤0.0039(8비트 반올림 수준), 허용오차 분류 후속.

## 266 — Ref 110 전파 추적 / ref 99 정정 / NaN 재현 시험 (lagfx 위 커밋)
- 병렬 분석 2건(읽기 전용) 수행. **Ref 110 후속 사용**: 캡처 범위(pass 1~71)에서 ref 110(및 pass 28~38 slot1의 ref 113/122/80/106)은 `cap_att slot=1 load=0`으로만 등장, use=tex/cap_bind/mapped/디스플레이 mapping(1,3,10) 어디에서도 읽히지 않음 → 이 캡처 범위에서는 쓰기 전용. NaN이 swap 34 검은 화면의 직접 원인이라는 증거 없음(우선순위 하향). pass 71 이후 사용은 캡처 한도로 미확인. (ref 106은 gen 330의 242x137 BGRA8과 gen 505+ 의 1920x1080 RGBA16F slot1이 서로 다른 리소스임.)
- **ref 99 정정**: 이전 "compute 의존성" 가설은 근거 없음. ref 99는 RGBA8 1920x1080 렌더 attachment(pass 22 slot0, load=1, 생성 tag 0x7ec000)이고 compute 출력도 mapped 입력도 아님. pass 22의 draw(pipe_ref 13)는 pre/post 모두 전체 0 → 그 draw가 검정만 출력. 이후 pass 22~70(24건)이 이 텍스처를 샘플링하는데 blob 75 전부 0. 즉 검정은 pass 22 draw의 입력(맵드 표면 등) 쪽에서 시작했을 가능성(미확인). compute 세그먼트 204개는 ref와 연결되지 않음. 422f/541은 `arm64_resources.c` 127–140/703–736, 의미는 가정, 렌더 pass가 541을 샘플링하는지는 캡처에 근거 없음.
- **blend 기본값 발견**: `pipeline_build.c`는 `blend_set==0`이면 정책 기본으로 premultiplied src-over(blendEnable=TRUE, dst=1-srcA)를 켬. 디코딩된 draw(blend_set=1)에는 해당 없음. 캡처 pass 28 draw 1은 blend=0, draw 2는 blend=1(rgb src=1 dst=7 op=0; enum 해석은 미검증).
- **호스트 시험 확장** (mrt-unwritten-output-lavapipe): FP16 NaN clear 후 (a) 1출력 FS(slot1 마스크) → 전 픽셀 NaN 유지(NAN-03), (b) 2출력 + blend 끔 → 삼각형은 덮어써 유한(NAN-02/08), (c) 2출력 + src_alpha/1-src_alpha blend → 삼각형 NaN 유지, dst NaN*0=NaN 전파(NAN-01). Legacy·Dynamic 모두 동일. DontCare 값 자체는 단정하지 않음.
- 아직: pass 28 slot1 FS Location 출력/Write Mask 확인(ref 97 `TimgA2Xhfcu_Isrc`는 air-translate가 라이브러리 번들을 열지 못함 st=-4), pass 22 draw 입력 추적.

## 267 — pass 22 / ref 99 정정, 병렬 구현(A3·A7), 셰이더 ref 97 (lagfx f99f0aa, Henge e2fac85)
- **pass 22**: draw 1개(pipe 13 `SimpleColorFragment`, 6정점 전체화면), attr0(색)=(0,0,0,0), attr1(위치)=전체 화면. blend 꺼짐, write mask 15, 입력 텍스처 없음 → 게스트의 투명 검정 전체 채우기이며 입력 리소스 오류·정점 퇴화·마스크 문제가 아님.
- **ref 99 샘플 pass는 24가 아니라 22개**(정정). 샘플되는 ref 99 blob 75는 전부 0. pass 28 이후 draw n=64(pipe 98 `TimgA2Xhfcu_Isrc`)의 FS 바인딩은 이미지 1개(ref 99)+샘플러 2개(19=samp 22, 20=idx -1)뿐. idx -1은 `arm64_exec_run.c:1324`에서 셰이더 inline 샘플러(기본 샘플러)로 바인딩되어 미바인딩 아님. 캡처에는 blit 레코드가 없고 ref 99에 쓰는 pass는 pass 22 하나뿐 → ref 99에 내용을 채우는 다른 경로(Blit/compute/pass 71 이후)가 있는지가 다음 확인점.
- 캡처의 pass 28~70 slot0 post 행은 RGB 0, 알파 1(546행 한도). 어떤 pass도 비검정을 내지 않음. 데스크톱 mapped 표면(ref 90 3840x2160 등)을 샘플하는 pass는 이 캡처에서 못 찾음(미확인).
- **ref 97 FS(`TimgA2Xhfcu_Isrc`)**: SPIR-V Output 변수 1개(Location 0), Location 1 OpStore 0건 → slot1은 이 FS가 쓰지 않음. 직전 st=-4는 번들 입력 오류이며 `examples/dump-translate`(metallib 함수 추출)로 우회 가능. pipe 13 FS(`SimpleColorFragment`)는 캡처에 saved_size=0이라 바이트 없음.
- **PSO ref 보존 구현**(A3, f99f0aa): `set_pipeline`(tag 116)이 해석 실패 시 요청 ref를 버려 `pso0`로 합쳐지던 문제. `pipe_req_ref` 추가, dd_report/cap draw_enter에 요청 ref 사용. 새 단위 시험은 아직 없음(L3, L4 미충족).
- **CI 개선 구현**(A7, e2fac85): lagfx pin 2곳 d3423ad로 갱신, APK에서 sha256·package·versionCode·versionName·서명인증서·henge/lagfx 커밋을 재계산해 build-info와 비교(불일치 시 실패)하는 단계, G7 생략 안내(유효 원본 파일 검증 `validateOriginal` 기반). CI 실행 중, 결과 미확인. 인증서 줄 추출은 처음 도는 것이라 오탐 가능.

## 268 — UniXNU 조사 반영 (외부 구현과 Henge 적용 가설 분리)
- 확인(WebFetch, 패치 원문): `0007-turnip-darwin-sysmem-feedback-flush.patch`는 **A830 포팅 프로젝트의 Mesa 공통 코드 패치**(A740 검증 아님). 조건: sysmem 패스에서 draw가 자기 attachment를 읽을 때(FS dynamic input attachment, 또는 num_samp>0 + subpass input attachment; `TU_DEBUG=fbflushall`은 feedback-loop/raster-order까지 확대). 순서: CCU color/depth clean → cache invalidate → blit cache clean(A7XX+) → CP_WAIT_MEM_WRITES → wait-for-idle → CP_WAIT_FOR_ME. 비활성 플래그 `nofbflush`(bit 38), `fbflushall`(bit 39). Henge가 쓰는 Android Turnip의 Mesa 소스와 직접 diff는 아직 못 함(소스 미보유).
- Henge 쪽 선행 사실(소스 확인): 같은 패스 내 fetch 의존은 Vulkan 정식 경로로 이미 처리 — dynamic local read 경로는 `arm64_exec_run.c:1362~1369` BY_REGION 배리어(COLOR_ATTACHMENT_OUTPUT|FRAGMENT_SHADER → 동일 + INPUT_ATTACHMENT_READ), Legacy는 `render_pass.c:214~225` self-dependency(BY_REGION, INPUT_ATTACHMENT_READ). 즉 Vulkan 명세상 필요한 동기화는 있으나 Adreno sysmem 경로의 CCU/UCHE 캐시 가시성이 드라이버에서 충족되는지는 기기 확인 필요(가설).
- GPU 완료→write-back→swap 순서(소스 확인): `arm64_resources.c`의 swap write-back은 전용 swap copy 커맨드버퍼+`sw_fence`, fence 신호 후에만 `owed` 해제·`swap_flushed` 집계(1956~1963). S23 로그 `g7-gpu-run`: swap_events=0 / swap_flushed=0, mapped_written_back=293 → S23 실행에서는 지연 swap 경로가 사용되지 않고 exec 완료 경로로 write-back됨. 순서 오류 증거는 없고(미시험), swap 34 직전 write-back 시점과 GPU 완료 시점의 대조는 후속.
- Ref 수명 진단(제안 항목: generation, image/memory handle, layout, last writer/reader, upload/readback hash, retirement fence)은 설계만, 미구현.
- metal2vulkan-air 독립 파서, Turnip 패치 빌드, A740 재현 프로그램 9종은 미착수(외부 소스 필요/기기 필요).

## 269 — 자원 수명 진단(LAGFX_RES_LIFE) / PSO ref 회귀 시험 / fetch 시험 현황 (lagfx 4b59f9e)
- **구현**: `LAGFX_RES_LIFE=1`이면 주기 진단에 `g7-res-life` 줄(최대 16개, 샘플 많은 순): task, ref, generation, image 핸들, format, 크기, writer(횟수·마지막 exec), reader(횟수·마지막 exec), upload/download(횟수·4 KiB FNV 해시), 재생성 횟수, `sampled_before_written`. 기본 꺼짐. 아직 없는 것: layout, 메모리 핸들, submission/fence 필드.
- **PSO ref 회귀 시험**: `pso-ref-preserve-unit`(해석 실패해도 pso=요청 ref, 해석 성공 시 기존 동작) meson 등록, 통과.
- **fetch 시험 현황(신규 작성 대신 기존 확인)**: BGRA8+RGBA16F 혼합 MRT fetch는 `arm64-render-compat-unit`(명시 값 검증, legacy 강제 실행 포함), 4x MSAA fetch(BGRA8·RGBA16F, 샘플별 값, 음성 대조)는 `arm64-msaa-guest-unit`(dynamic·legacy 모두)이 이미 검증. 새 시험은 만들지 않음(중복). 프로세스 간 legacy==dynamic 바이트 동등 비교 자체는 아직 없음.
- 호스트 시험: 263 OK / 0 fail / 3 SKIP. 기기 검증 없음.

## 270 — UI 표면 경로(캡처 범위 한계) / 부팅 분석 / 캡처 시작 draw 옵션
- **A2/A4 (읽기 전용)**: 캡처는 cap_pass 71개 / cap_draw 116개에서 끝남(S23 `g7-gpu-run`: passes=272, draws=507, execs=696) → draw의 약 23%만 포함. 종료 원인은 draw 상한(256)이 아니라 총량 한도 추정(미확정). mapped 표면: task 2 ref 90(3840x2160 BGRA, mapping 6)이 데스크톱 후보이나 pass 1~71 어디에서도 샘플되지 않음; task 3의 3840x2160, 512x512 `422f`(mapping 5/7/8/9)도 마찬가지. 캡처 구간에서 tex로 읽힌 큰 표면(ref 91/99/104, 1920x1080)은 전부 0, 비영은 작은 텍스처(ref 93 242x137 약 8%, ref 63 1920x48 3.7%)뿐. → "UI가 캡처 구간 밖(pass 72~272)에서 합성"이 유력, 현 캡처로는 ref 90이 읽히는지 판정 불가. 캡처 구간 이동이 필요.
- **A6 (읽기 전용)**: Recovery 부팅 미구현(`G7BootMode.java:15,37`), 이번 S23 실행은 일반 부팅. `validateOriginal`은 파일·크기·state·ECID 검사(상태 플래그만 아님), 복제는 `clone-NNN`을 새로 mkdir(덮어쓰기 없음), COW는 max+1. 원본 직접 부팅(`startDirect`)은 원본을 수정하며 그 뒤에도 done 마커가 남음(복구 불가 위험). **키 입력**: 로그 전체에서 `xhci-input key_events=0 delivered=0 guest_consumed=no_buffer` → 키가 xHCI 경로로 게스트에 전달된 흔적 없음(포인터는 virtio-input, 키보드는 xHCI port 1) → swap 34 직후 검은 화면 조사의 새 단서(미확정). JIT 영역 가득 참으로 전체 flush 4회(회당 약 257 MB, 총 3,520,350 블록) → +72~103 s 공백과의 시점 대조는 미실시. 기기별 설정 분기는 코드에 없음(RAM 2048MB/CPU 2/JIT 256MB 공통).
- **A8**: 외부 코드 받기·빌드가 자동 승인 검사에서 거부되어 시작 못함(우회하지 않음). 읽기 전용 조사로 Android Turnip 빌드가 `mesa-26.0.0` 태그 고정(`.github/workflows/android-turnip-build.yml`)임은 확인. 업스트림 `tu_cmd_buffer.cc`의 해당 태그 내용은 gitlab robots 차단으로 WebFetch 불가 → A830 패치와의 diff 미실시.
- **구현**(A1, 4b59f9e): `LAGFX_RES_LIFE=1`일 때 `g7-res-life` 리소스 수명 진단(task/ref/gen/image/format/크기/writer·reader/upload·download 해시/재생성/sampled_before_written). 매핑 표면(msurf) 쪽 해시는 미포함. PSO ref 회귀시험 `pso-ref-preserve-unit`(해석 실패 시 요청 ref 유지) 등록 → 호스트 263 OK. 혼합 MRT fetch/4x MSAA fetch는 기존 `arm64-render-compat-unit`/`arm64-msaa-guest-unit`에 이미 존재(중복 시험 미추가).
- **구현**(A7, 미커밋→이번 커밋): Henge 캡처 옵션에 "draw 시작 번호" 입력 추가 → `LAGFX_ARM64_DUMP_DATA_DRAWS="<n>-"`, `MAX_TOTAL=256MiB`. 컴파일·화면은 CI/기기 확인 필요.

## 271. 캡처 구간 진단·입력 경로·직접 부팅 표시·S23 Legacy 자동 선택 (2026-12-05)
- 실제 그래픽 엔진 변경: lagfx 098947d. dynamic rendering은 있고 local read가 없는 GPU(S23 Adreno 740: fetch PSO 12개 미생성, 108 draw 건너뜀)에서 Legacy VkRenderPass를 기본으로 자동 선택(기능 지원 여부로 판단, 기기명 아님). LAGFX_VK_AUTO_LEGACY_NO_LOCAL_READ=0이면 끔. Y700/탭 S8은 이미 Legacy라 변화 없음. 호스트(lavapipe) 시험만 통과, 실제 Adreno 740 미검증.
- 캡처/진단(화면 개선 아님): cap_window 필드, 캡처 종료 사유와 범위(per_blob_skip/draw_recording_ended/failure), exec_lost 집계, 항상 켜진 g7-exec-census, LAGFX_EXEC_TRACE, swap/pass/ref 선택 캡처.
- 정정: 캡처 중단 원인은 총량 상한으로 확정되지 않음. 소스상 blob 총량 초과는 그 blob만 건너뛰고 draw 기록은 계속됨. draw 상한(256)은 draw 기록 시점에 소모되지만 index의 cap_draw 줄은 exec가 GPU 완료로 끝날 때 쓰여, 끝나지 않거나 실패한 exec의 draw는 index에 남지 않고 상한만 소모될 수 있음(가정). 보유한 S23 로그는 캡처 카운터가 0이라 캡처 ZIP과 같은 실행의 로그가 아닐 가능성이 있어 캡처율 22.9%/26.1%는 재검증 필요.
- 정정(입력): S23 기록에서 key_events=0은 첫 주입 이전 값이었음. 이후 xHCI key_events 4, delivered 4, guest_consumed=yes. G7 확대창 화면 키보드(방향키)는 nativeKey가 아니라 'inject key down' → 러너 stdin → hv_vm_key 경로로, 로그의 INJECT key down code 108(KEY_DOWN)과 같은 경로임(소스 G7ExecActivity.liveKey). 따라서 방향키 입력은 게스트에 전달·소비됨. 키 시점과 GPU 명령 공백 종료(+102.7s)가 겹쳐 게스트 입력 대기 가능성이 있음(인과 미증명). JIT full flush는 총 6회, 공백 후반 22.7초는 flush 없음.
- 원본 직접 부팅: direct-boot-used.txt 부가 기록과 경고 문구 추가. validateOriginal 불변, 기존 done 원본 유효 유지. 기기 확인 전.
- 외부 소스(Mesa mesa-26.0.0 Turnip, UniXNU, AdrenoMetal, metal2vulkan) 비교는 실행 환경 승인 절차로 거부됨. 우회하지 않음.

## 272. S26 Adreno 840 장치 손실 분석, Recovery 부팅 선택, 렌더 경로 선택 (2026-12-05)
- 실행 정정: 13:18·13:22 실행은 S23이 아니라 S26 Ultra(Adreno 840, Turnip a8xx, Mesa 27.0.0-devel). 백엔드는 Dynamic(local_read=1, reason=dynamic_ok). 이 장치 손실은 Legacy 자동 선택과 무관.
- 최초 정지 지점(로그 18784·23897·69143행): fs SPIR-V 255,588 B / vs 7,628 B(해시 42efc320b0621ead / 832025a0a2babf46, PSO ref 31, MRT BGRA8+RGBA16F, raster_order=1, framebuffer_fetch=1)를 동기 빌드 40.5초, 이 draw를 포함한 exec(1920x48)의 펜스가 신호되지 않음, 다음 제출이 VK_ERROR_DEVICE_LOST. PSO가 직접 원인인지는 미확정.
- fs.spv 구조(A8): 함수 56개, OpFunctionCall 162, OpLoopMerge 14개(각각 OpSwitch와 짝, 반복 상한 65536) = 상태 기계 디스패치 루프, derivative가 루프 안에 있음, spirv-opt -O로 9.28 MB까지 팽창. lavapipe 파이프라인 생성 약 3.3초 성공(재현 아님).
- 보호 기능(근본 수정 아님): g7-pso-suspect(기록만), g7-device-lost 요약과 이후 exec 즉시 거절.
- 근본 개선 후보: AIR→SPIR-V 변환기의 구조화 제어 흐름(A3b 분석 중). Raster Order OFF A/B 시험은 앱의 기존 체크박스로 가능.
- Recovery: 매 시작마다 일반/Recovery/기존 NVRAM/취소 선택, Recovery는 이미 부팅된 복제본에도 R3를 다시 적용(applyToClone, 백업 후 쓰기, 실패 시 원상 복구). 호스트 시험 통과, 실제 Recovery 화면 진입은 기기 미검증.
- 렌더 경로: 앱에서 자동(기본)/Dynamic 유지/Legacy 강제 선택 추가(기억 안 함).

## 273. S26 시스템 드라이버 실행(13:45:43) 분석 (2026-12-05)
- 실행 조건: run_vk_driver=system(Qualcomm, Adreno 840, api 1.4.295), 백엔드 Dynamic(dynamic_ok), 번역기 git 098947d(구조화 변환 이전 빌드), 300초 제한 종료.
- 결과: execs 13,848, draws 46,884 실행 / 66 skip(no_pipeline), 스왑 1,050 전부 resolve·write-back, submit_failed 0, 장치 손실 0, 느린 파이프라인 없음.
- 정정(중요): 이전에 "시스템 드라이버에서는 같은 셰이더가 정상"이라 본 해석은 틀림. skip 66 draw는 전부 vs 832025a0a2babf46 / fs 42efc320b0621ead(255,588 B, Turnip에서 hang한 바로 그 fs)이며, Qualcomm 드라이버는 이 파이프라인을 vkCreateGraphicsPipelines -13(VK_ERROR_UNKNOWN)으로 즉시 거절함(pipefail 번들 4개, PSO ref 28/67, color fmt 44/97). 즉 두 드라이버 모두 이 fs를 그리지 못함: Turnip=hang→DEVICE_LOST, Qualcomm=빌드 실패→skip. 원인은 드라이버 한쪽 문제가 아니라 이 셰이더(상태 기계 루프 14개, 25만 바이트)가 공통 엔진 쪽 문제일 가능성이 큼(미증명).
- 화면: GPU 이미지(mapping 12, 1920x1080 RGBA16F) 비검정 99.99%, 첫 픽셀이 매 스왑 동일(raw 66ae66ae66ae003c ≈ 1.2e3)이고 최대값 43392 등 비정상적으로 큼 → HDR 정상값이 아니라 잘못 계산된 출력일 가능성. 실제 화면 정확성은 미확인. boot-fb 640x1136 불변.
- 미해결: seg_unsupported 255(전부 compute), create_image 실패 0, 이 fs 대상 구조화(acyclic) 변환 효과는 새 APK로 재시험 필요.

## 274. GPT 검토(273) 반영: FP16 해석 정정, 구조화 변환 호스트 비교 (2026-12-05)
- FP16 정정(GPT 지적 맞음): g7-gpu-image의 raw는 메모리 바이트 순서 출력. raw=66ae66ae66ae003c → R=G=B=0xAE66≈-0.0999756, A=0x3C00=1.0. 273의 "약 1.2e3"은 u64로 잘못 읽은 것(철회). 최대값 43392(raw …794c…)는 실제 FP16 값(0x794C)이며 B 채널.
- 영향: 이 진단은 음수 채널도 비검정으로 셌음(표시는 0으로 clamp). "비검정 99.99%"는 과대. 수정: 음수 채널은 검정 처리(lagfx 69856af). 이전 로그의 비율은 신뢰 불가, 재측정 필요. 실제 화면 정확성 여전히 미확인.
- 구조화 변환 호스트 비교(S26 pipefail 번들 fs.bc, air-pair-translate): 구 fs 255,588 B / OpLoopMerge 14 / OpSwitch 14 / 13,819줄 → 신 fs 292,332 B / 루프 1 / OpSwitch 1 / 16,584줄(+14%, 크기는 줄지 않음). vs 7,628→8,164 B. spirv-val 둘 다 통과, lavapipe 파이프라인 생성 둘 다 약 3초 성공(구/신). Qualcomm -13과 Turnip hang은 호스트에서 재현 불가, 기기 확인 필요. 픽셀 동등성 미검증.
- APK f92fbb5: Run 47482223757, artifact 15916773833(henge-g7-lagfx-test-apk) ZIP sha256 abed3db5…f5634(API digest로 확인), lagfx dbf3df6 포함(워크플로 로그), Recovery 8ad99c9 포함(조상 확인). APK 개별 sha/versionCode/인증서는 다운로드 차단으로 미확인.

## 275. 5498f59 CI 확인, 부팅 모드 스피너 정리, 남은 루프 위치 (2026-12-05)
- CI 직접 확인: 5498f59 Android G7 lagfx APK(run 47483650955) / IPA(47483650953) 성공. ZIP sha256·artifact id는 GPT 보고 값(15917825947, 0aa6e526…bacde53)이며 이 세션에서는 API digest 재확인 전. APK 개별 sha·versionCode·인증서 미확인(다운로드 차단).
- 정리: 시작 대화상자의 낡은 "부팅 모드" 스피너(Recovery 미확정·사용 불가 항목)를 한 항목 "시작할 때 선택 (일반 / Recovery)"로 대체. 실제 선택은 시작 버튼 후 askBootMode가 담당. G7BootMode.LABELS는 시험·로그 라벨용으로 유지. 소스 규칙 검사 통과, 안드로이드 컴파일은 CI 확인 필요.
- 신 변환기 fs에 남은 루프 1개: 함수 %223(vec4 반환, 약 1,550줄), OpSwitch 85+ 케이스, 반복 상한 65536. 이름 정보가 없어 AIR 함수명은 미확인. 이 함수의 CFG에 실제 순환이 남아 구조화되지 않은 것으로 추정(미증명). 루프 유지 이유와 픽셀 동등성은 후속 분석.

## 276. 남은 상태 기계 루프의 실체 (2026-12-05)
- 변환기에 g7-air-cfg 측정 추가(lagfx f47c433): 비순환 변환이 불가능한 함수의 역간선·SCC·진입 블록 수를 로그.
- S26 fs(42efc320…)에서 남은 함수는 UberShader<half>::apply_color_opcode_noinline(색 프로그램 opcode 해석기, AIR 이름 확인). 블록 87, 간선 155, 자기 루프 7, 비자명 SCC 14개(최대 5블록), 진입점이 둘 이상인 SCC(비환원) 0개.
- 해석: 이 함수에는 실제 자연 루프 14개가 있고 모두 단일 진입이라 환원 가능. 즉 구조화(OpLoopMerge 루프 14개)가 이론상 가능하며, 지금은 함수 전체를 85+ 케이스 상태 기계 하나로 감싸는 것이 문제. 14→1은 '루프 개수'가 줄었을 뿐 이 함수가 가장 복잡한 상태 기계로 남음(GPT 지적 맞음). 다음 단계: SCC별 자연 루프 구조화 구현.
- 이 항목은 진단·분석이며 엔진 변경 아님. 호스트 269 OK 유지.

## 277. 자연 루프 구조화 구현, 부팅 선택 로깅, A4 추적 결과 (2026-12-05)
- 엔진 변경(A3): AIR→SPIR-V 변환기에 환원 가능·단일 진입 자연 루프를 구조화된 OpLoopMerge 가드 체인으로 내보내는 경로 추가(lagfx 11f2b64, 끄기 LAGFX_DISPATCH_LOOPS=0). 거대 fs(42efc320…): OpSwitch 상태 기계 0개, 반복 상한(65536) 제거, 루프 14개는 실제 소스 루프, 크기 300,168 B, spirv-val 통과, lavapipe 파이프라인 생성 성공. 호스트 269 OK. 픽셀 동등성·Qualcomm -13·Turnip hang 해결 여부는 미검증(기기 필요). 시험 기대치(Uber: 스위치 0)를 새 동작에 맞게 갱신.
- 부팅 선택창: 소스상 모든 수동 복제본 시작은 askBootMode를 거침(자동 재시작 경로 1425행·원본 직접 부팅 938행 제외). 14:58 실행에서 선택창이 안 떴다는 보고의 원인은 로그 원본이 없어 미확정(APK 커밋 불명). 대응: 선택창 호출·선택 결과를 BOOT-STEP-03/04로 기록, 호출 실패 시 조용히 시작하지 않고 사유 표시.
- 14:58 실행 분석(화면 깨짐→검정, 마우스 좌표 오차)은 GPT 요약만 받았고 원본 로그·캡처는 이 세션에 없음: 숫자는 미검증으로 취급.
- A4(43392 추적, 기존 S26 시스템 드라이버 로그): mapping 12는 표시 중인 이중 버퍼의 한쪽(짝수 스왑 524개, 홀수는 10→50→1)이며 g7-gpu-image는 짝수 스왑만 샘플. 값은 유한(half_nonfinite=0). 스왑 160엔 1.0 초과 0픽셀, 스왑 260엔 695픽셀 → 극단값은 스왑 160~260 사이 등장, 셰이더 집합은 스왑 85 이후 고정이라 코드가 아니라 데이터·상태 변화. 66 skip draw는 스왑 ~60 이후 없음, 직접 원인 가능성 낮음. 첫 픽셀 (-0.1,-0.1,-0.1,1)은 화면 바닥값. 미해결: pass별 load/store/blend, 스왑 256의 PSO 해시(표 128개 초과), 타일 블러·서브그룹 에뮬레이션·fbfetch가 의심 후보(증거 없음). 필요 시 최소 진단: 스왑마다 최대 채널 로깅(홀수 포함), 첫 극단 프레임의 draw별 readback.

## 278. S23 14:56 실행·언어 선택 이후 검정/깜빡임 보고 처리 (2026-12-05)
- 자료 상태: GPT가 분석한 S23 Ultra(clone-001, Turnip 26.0.0, Henge 5498f59/lagfx 69856af, run 20261205-145602-644)와 S26 14:58 실행의 원본 파일은 이 세션에 업로드되지 않음. 그 분석의 수치(Device Lost exec 122/PSO 64, 비검정 픽셀 299↔2,073,600, 마우스 좌표 등)는 GPT 요약 기준이며 미검증.
- 직접 대조 가능했던 것: S26 pipefail 번들 4개의 AIR 해시가 GPT가 인용한 S23 해시와 일치(FS AIR 220d1096699aafe1…, 75,600 B / VS AIR 8feeb5c96a14b5dd…, 6,096 B). S23 쪽 해시는 파일이 없어 미대조. 또 GPT가 인용한 S23 변환 결과(FS 292,332 B, VS 8,164 B)는 내 호스트의 5498f59급 비순환 변환 결과와 크기가 일치 → 그 실행이 구조화 이전(남은 디스패치 루프 1개) 빌드라는 설명과 모순 없음.
- 정정 수용: Device Lost 이후 추가 GPU 작업 차단은 이미 구현·작동(g7-device-lost). 내가 '미착수'라 한 것은 제출 전 위험 PSO 식별이지 사후 차단이 아님.
- dummy_vb: 번들 상태에서 이 셰이더 쌍은 vertex 입력이 0개(n_vtx_inputs 0)라 256 B 대체 버퍼는 이 쌍에서는 무해. 다른 draw에서도 무해한지는 미확인.
- 언어 선택 진입은 사용자 관찰 기준. 완료 기준을 '언어 선택 이후 화면 유지·깜빡임 제거'로 둠. 검정 화면 숨기기·이전 화면 유지 방식은 쓰지 않음.
- APK 96d27db: Run 47487169053 성공, artifact 15919470637 ZIP sha256 386512139b60d92ad5510d57ca5cfce5571a5effb36cb38aef44aa40d0ee1d84. APK 개별 sha·서명 미확인.

## 279. 병렬 개발 착수, 96d27db APK 개별 정보 (2026-12-05)
- APK 96d27db(Run 47487169053)의 개별 정보는 CI 로그(build-info 단계)에서 확인: apk_sha256 0c02d2dcf3aa466075fdd0a4bd5152e4f988d40908b810568ab05d63c0164965, versionCode 29225163, versionName 0.2+96d27db, signing_cert_sha256 eb9cad5ef0acd5789690b84a31ed8320623a655b9590cda143642901f0141fec(이전 Recovery APK와 같은 인증서 = 기존 앱에 덮어쓰기 가능), artifact 일관성 검사 통과. CI는 이미 build-info.txt에 이 값들을 기록하므로 별도 CI 개선은 불필요(이전 '미확인'은 아티팩트 다운로드 차단 때문이었고 로그로 해결).
- 에이전트 착수(파일 소유권 분리, git 쓰기 금지): A5 구/신 변환기 픽셀 동등성 시험(tests/, examples/ 신규), A2 일반 Compute 실행기 실제 Dispatch(arm64_compute.*와 신규 시험), A6 마우스 포인터 피드백 정지·좌표 오차(host/touch_input.*, input_inject.*). 결과는 도착 후 별도 기록. 이 항목은 착수 기록이며 구현 성과로 세지 않음.

## 280. 부팅 선택 UI 직접화 / 입력 보정 / Compute 실커널 시험 (2026-12-05)
- 9634236: 부팅 대화상자 자체에서 일반 / Recovery / 기존 NVRAM 그대로를 고르게 변경. 별도 팝업 의존 제거. 팝업이 안 뜬 원인은 여전히 미확정(기기 APK 버전 미확인). 기기 검증 없음.
- 9634236 CI: APK job 성공(artifact sha256 60d337a1…), 단 "Android engine build"의 G7 INPUT TEST가 실패. 원인: A6의 touch_input.c 변경이 9634236에 섞여 들어갔으나 input_inject.c/시험 변경이 빠져 있었음.
- ad6b072: 나머지(입력 로그 ESTIMATE 표기, 청크 home, 학습 gain, 재-home, 시험 11건) 반영. 호스트에서 g7-input-test plain+ASan/UBSan 통과. CI 결과는 아래 확인 전.
- lagfx 647b42b: 실제 S23 compute 커널을 ARM64 세그먼트 실행기로 디스패치하는 시험 추가. dispatch=1 확인. 단 번역된 커널에 OpImageWrite/OpImageSample 없음(정수 텍셀 write 미지원, 루프 안 sample 미방출) → 출력 0/1512 정확. compute_dispatches>0만으로는 성공 아님. sampler table(tag 204) 미해석.
- A5(스펙 픽셀 동일성 하네스) / A2 / A6 결과는 위와 같음. 기기 시험 없음.

## 281. Compute 실커널 출력 일치 (lagfx b2fb80d, 2026-12-05)
- 실제 S23 VTMTSComputeFunction을 ARM64 세그먼트 실행기로 lavapipe에서 실행: 기대 1512 텍셀 중 1512 일치(이전 0), 영역 밖 변경 0, spirv-val 통과. 시험은 기본 strict(LAGFX_TEST_ALLOW_GAP=1일 때만 이전 동작).
- 원인 4건 수정(air2spv): (1) 정수 텍셀 write 미처리 → uint/sint 저장 이미지 + 정확한 성분 타입, (2) <N x i32> shufflevector를 float로 타입 → uint, (3) air.pack.unorm4x8 미지원 → GLSL PackUnorm4x8, (4) compute 단계 sample이 ImplicitLod(유효하지 않음) → Lod 0 명시.
- 추가 발견(범용 미스컴파일): `getelementptr %struct, ptr %buf, i64 N, ...` 처럼 구조체 buffer 인자에 0이 아닌 첫 인덱스를 쓰면 첫 인덱스가 조용히 버려져 항상 원소 0을 읽었음(ext[1].left가 ext[0] 읽음). 이제 해당 인자를 { struct[] } Block으로 선언. 렌더(vs/fs)에도 영향이 있을 수 있는 수정이라 실제 화면 영향은 기기 검증 필요.
- 층별 중복 decoration(OpMemberDecorate 중복) 오류를 전역 dedup으로 수정.
- 아직: sampler table(tag 204) 미해석(기본 샘플러 사용), 비균일 소스 샘플링과 실제 3840x2160 BGRA 표면은 미검증, 호스트(lavapipe)만 확인, 기기 미검증. 입력/Recovery 항목 변경 없음.

## 282. 구조체 배열 GEP 수정 영향 전수 조사 (2026-12-05)
- 방법: 수정된 번역기에 로그(g7-gep-structarray)를 넣고 저장소 AIR 234개와 S23/S26 기기 캡처 VS/FS 20개(거대 fs 포함)를 재번역.
- 결과: 구조체 배열 경로를 타는 셰이더 0개. 즉 이 수정은 기존에 확보된 렌더 셰이더의 출력을 바꾸지 않았고, Y700/S26 화면 깨짐의 원인이라는 증거는 없음. 실제 컴퓨트 커널(VTMTSComputeFunction)만 해당.
- 정수 shufflevector 수정의 렌더 영향은 이번에 별도 집계하지 않음(미조사).
- APK 230df62 서명 인증서 SHA-256: eb9cad5ef0acd5789690b84a31ed8320623a655b9590cda143642901f0141fec (ad6b072와 동일, 덮어쓰기 설치 가능).
- 아직: tag 204 샘플러 테이블, 비균일 컴퓨트 입력 시험, 후속 렌더패스 연결, 기기 검증.

## 283. 샘플러 테이블(tag 204) 적용 / 정수 shufflevector 조사 / S26 21:13 로그 (2026-12-05)
- lagfx 58d8a55: Compute 실행기가 tag 204 샘플러 테이블을 Metal sampler index별로 해석해 VkSampler를 만들어 적용(상태별 캐시 16, unnormalized면 level0 뷰). 항목 없음/읽기 실패/캐시 가득이면 기본 샘플러로 대체하고 카운터만 증가(로그 줄 없음). 테이블 모양·tag-3 payload·상태 비트 위치는 모두 추정이며 기기 미검증.
- 시험(호스트 lavapipe): 실제 VTMTS 커널, 비균일 소스(그라디언트/체커/단일 밝은 점/테두리/해시), nearest·linear × clamp/repeat/mirror, 픽셀 좌표, 2x2 그룹·dispatchThreads 64x32, 3840x8 행(16KiB 초과 pitch, 패딩 독 바이트) 31건이 CPU 기준과 전 텍셀 일치(허용 ±3). 샘플러 적용을 끄면 27건 실패해 시험이 실제로 상태를 검증함. 전체 272 OK / 0 fail / 3 skip.
- 한계: 3840x2160이 아니라 3840x8. 비균일 dispatchThreads 48x32는 거부(skip_nonuniform). lavapipe가 3840 폭 정규화 linear를 텍셀 중심에서 이웃 텍셀로 돌려주는 현상을 관찰(실행기 문제로 보이나 미분리) → 시험은 1/4 텍셀 오프셋 사용. min≠mag 필터, LOD clamp, anisotropy, border, compare 샘플러 미시험. samp_binds=2인 이유 미조사. air2spv 변경은 불필요(unnormalized는 네이티브 샘플러로 처리; 실제 GPU 드라이버가 implicit LOD + unnormalized를 허용하는지는 미확인).
- A5 시험 추가: 구조체 배열 GEP / 정수 shufflevector lavapipe 시험과 픽스처. 정수 shufflevector 수정은 번역 가능한 AIR 214개에서 SPIR-V 바이트 동일(렌더 출력 변화 없음). opaque pointer 형태의 구조체 buffer 인자는 여전히 조용히 잘못된 코드를 만들 수 있음(미수정).
- S26 21:13 로그(APK 230df62, clone-005): 일반 부팅. 렌더 draw 596 중 492 실행, 104 no_pipeline(거대 fs 해시 86f4f2660c20cfb1이 시스템 드라이버에서 VK_ERROR_UNKNOWN -13, 매트릭스 M0–M21 전부 실패). op_swap=31이 보고된 줄도 있어 swap 카운터가 시점별로 0 / 31로 나뉨 — 추가 확인 필요. swap_events=0, db_nonzero=0, compute_dispatches=0. 마지막 표면 프레임은 검정. 언어 선택 도달 여부는 프레임상 미확인.
- 기기 검증 없음. Henge는 lagfx 58d8a55로 핀 변경(APK 재빌드 필요).

## 284. S26 21:27 로그: Compute 옵션 연결 누락 수정 (2026-12-05)
- 21:27 실행(APK 230df62, lagfx b2fb80d, clone-005, S26 SM-S948N, 시스템 드라이버, Compute 체크 ON): VTMTSComputeFunction 세그먼트 204 → pipes=0 pipe_failed=204 dispatches=0. 원인은 소스 확인: 체크박스가 LAGFX_ARM64_COMPUTE=1만 설정하고, 텍스처/샘플러/저장 이미지 커널은 LAGFX_ARM64_COMPUTE_TEX=1이 추가로 필요(arm64_compute.c kernel_get). 사용자 설정 문제 아님.
- 수정(구현, 호스트 시험): G7CloneBoot가 Compute 체크 하나로 두 변수를 함께 설정, OFF/GPU 실행 OFF면 두 변수 모두 제거, 실행 머리말에 COMPUTE_TEX=1 표기. G7CloneBootTest 보강, g7-exec-launcher-test 통과.
- lagfx 8454431: 거절된 커널마다 사유 로그(g7-gpu-compute-reject, compute_tex ON/OFF, 최대 16줄), 샘플러 카운터를 기기 로그 줄(g7-gpu-compute-sampler)로 출력, 샘플러 캐시 16→64. 272 OK / 0 fail / 3 skip.
- 로그 사실: 이 실행은 Setup Assistant "시작" 화면(多언어 문구+버튼)까지 그려졌으나(+30s, +60s) 가운데 손 글씨 그래픽이 가로줄로 찢어지고, +271s 프레임은 검정+커서. draw 5947 중 5842 실행, 105 no_pipeline(거대 fs 86f4f2660c20cfb1, -13, PSO 29/64), swap 363, swap_events 0, GPU 명령 공백 30s/97s/110s. 입력 이벤트는 이 실행에서 0건이므로 깨짐은 입력과 무관(키보드/태블릿 이벤트 수치는 로그 요약에서 재확인 필요).
- 찢어진 글자가 Compute 미실행 때문인지는 미확인(Compute 켜진 새 APK로 확인 필요). 기기 검증 없음.
- 아직: 샘플러별 unnormalized 처리(현재 커널 내 하나라도 unnormalized면 2D 뷰 전부 level0), 비균일 dispatchThreads, 3840x2160, Compute→Render 동기화, opaque-pointer 가드, 거대 fs -13.

## 285. APK 75d0bc1 정보 + Y700 21:46 로그 (2026-12-05)
- APK 75d0bc1(lagfx 8454431) Android G7 lagfx APK job 성공(run 47521291877): apk sha256 7d04fd93f84edb40600a820e70515b75e15ec124cdd652ca74da49b856bb80a4, versionCode 29249091, 인증서 eb9cad5e…1fec(이전과 동일), artifact 15933258266 ZIP sha256 46675cefb2e6618ec8aeb858684269c5c25b5d16851175e28e819bde09c193f3. 같은 커밋의 Android engine build는 이 기록 시점 진행 중, IPA 성공.
- Y700(Lenovo TB320FC, Adreno 730, Vulkan 1.1.128) 21:46 로그: 구 APK 2be0196/lagfx 58d8a55, clone-002, Compute OFF, 일반 부팅. draw 147 중 116 실행, 31 no_pipeline, op_swap 13. 프레임은 검정+커서(+60s, +286s). GPU 명령 15회 제출 후 정체. 실패 PSO 5개 전부 VK_ERROR_UNKNOWN(-13): 거대 fs e4e3546a821b3663(304,584B, vs VfxXgh)에 더해 작은 쌍(vs bff42686ad34ddb5 1,628B + fs 87ecc059…/1,272B, aadcfd7f…/3,208B; vertex attr fmt109/103/97). 즉 -13은 거대 셰이더 한정이 아니며 Y700 드라이버에서는 작은 셰이더도 거절됨. 작은 fs의 SPIR-V 능력은 Float16/Int8/StorageBuffer8·16BitAccess(해당 기능은 장치에 활성). 원인 미확정, 기기 검증 없음.
- 이 실행은 Compute OFF·구 APK이므로 Compute TEX 수정과 샘플러 경로는 검증하지 못함.

## 286. Y700 22:08 로그: 언어 선택 화면 정상 출력 (2026-12-05)
- Y700(TB320FC, Adreno 730), 구 APK 2be0196/lagfx 58d8a55, clone-002, 일반 부팅, Compute 체크 ON(TEX 미연결 빌드), 300초 시간 제한. 마지막 프레임(+261s)과 캡처 프레임들에서 macOS 언어 선택 화면(글로브, 언어 목록, 화살표 버튼)이 깨짐 없이 렌더링됨. 프레임 분류는 +60s 부근부터 many-colors(25% 비검정). 21:46 같은 기기 실행은 검정이었음.
- 카운터: draw 291 중 254 실행(draw_captured 254), 37 no_pipeline(-13 PSO 4개: 거대 fs e4e3546a821b3663 / 작은 fs 87ecc05959232c29 1,272B), op_swap 17, compute_segments 0(이 실행에서는 Compute 세그먼트가 발생하지 않아 Compute 경로 미시험), exec 70건, 키보드·태블릿 입력 0건, 종료 사유 time-limit.
- 같은 기기·같은 APK인데 21:46은 검정(compute 세그먼트 123 unsupported, exec 339), 22:08은 정상 화면(compute 세그먼트 0). 두 실행은 Compute 옵션도 달랐으므로(OFF/ON) 차이의 원인은 미확정. 게스트가 다른 경로를 탄 것일 수 있어 단정하지 않음.
- 기기 검증 범위: Y700 언어 선택 화면 도달·표시 정상(부분). 이후 진행(입력, 언어 선택 통과)은 이 실행에서 시험하지 않음.

## 287. Y700 22:32 로그: macOS Recovery 화면 도달 (2026-12-05)
- Y700(TB320FC), APK 75d0bc1/lagfx 8454431, clone-002, 실행 구성 boot_mode=normal, Compute ON(+TEX), usb_tablet=off. 같은 복제본의 AUX NVRAM을 22:08:49에 부팅 대화상자의 Recovery 선택(R3 R1+R2: boot-command, recovery-boot-mode)으로 편집한 뒤 시작한 실행들이다.
- 로그 사실: 부팅 cmdline에 -rootdmg-ramdisk root-dmg=file:///E486E914-.../boot/BBE5...(rp0, BaseSystem 형태, target_class=basesystem-root-other-uuid). 마지막 프레임(+854s)은 한국어 macOS 복구 화면(Time Machine 복원 / macOS Sequoia 다시 설치 / Safari / 디스크 유틸리티, 계속 버튼, 메뉴 막대, 포인터 표시)을 깨짐 없이 렌더링. 즉 NVRAM 편집 방식 Recovery 진입이 Y700에서 실제로 동작한 것으로 보인다(기기 로그 근거). 같은 복제본 22:08 실행의 '언어 선택' 화면은 Recovery 언어 선택일 가능성이 높으나 확정하지 않음. 21:46(편집 전)은 검정.
- 카운터: draw 4849 중 4802 실행, 47 no_pipeline(-13: fs e4e3546a821b3663 304,584B / 87ecc059…1,272B / 5fd93a11bb4866d5 1,524B 신규), op_swap 1192, compute_segments 0(Compute 경로는 Recovery 화면까지 한 번도 발동하지 않음, g7-gpu-compute 줄 없음), swap_events 0, GPU fault 0, swap 0MiB.
- 입력: USB Tablet OFF, 가상 마우스 상대 이동(폐루프/dead reckoning), 게스트 포인터 피드백 (0,0)으로 ESTIMATE. 마지막 프레임의 포인터 위치(약 840,365)와 로그의 마지막 요청 좌표(1266,943)가 달라 정확도는 미검증. 키보드 보고 0건. 복구 화면 항목 선택/계속 클릭이 통했는지는 이 로그로 확정하지 못함.
- 기기 검증 범위: Y700 Recovery 화면 표시(부분). Recovery 이후 단계(디스크 유틸리티, 설치)는 미시험.

## 288. 287 정정: 키보드 입력, 집계 시점, 성능 수치 (2026-12-05)
- 정정(원본 cboot 직접 확인): 287의 "키보드 보고 0건"은 로그 끝 붙여넣기(약 590초 시점)만 보고 쓴 오류. 실행 전체의 최종 xhci-input 줄은 key_events=80, delivered=80, kbd_events=80, guest_consumed=yes. INJECT-CMD key는 down 21, tab 10, enter 6, right 2(합 39, GPT는 40으로 집계; 나머지 1건 종류는 미확인), 마우스 up 4. HID 리포트 80건은 모두 게스트 USB 드라이버가 소비. 단 드라이버 소비는 앱(복구 화면)이 동작했다는 증거가 아님.
- 입력 위치: INPUT-POS move_done 128건(이동 명령 기준)/좌표 기록 138건 모두 feedback=not-confirmed, 게스트 포인터 피드백 (0,0) 고정, PVG 커서 op 0. USB Tablet OFF라 상대 마우스(dead reckoning)였고 위치 정확도는 미검증.
- 집계 시점: 최종 draw 4849 / 실행 4802 / 누락 47(=99.03%), swap 1192는 lagfx 종료 집계. cboot의 중간 집계(draw 3442 등)와 혼용 금지. 최종 누락 47건은 전부 vs b3ff20df / fs a08c83bf 쌍(거대 셰이더). 작은 셰이더의 최초 생성 실패는 우회 후 최종 누락과 별개로 취급.
- 성능(원본 wd 줄): dev_lock 최대 14,159ms·누적 952,041ms(스레드 합계), cpu_sync 최대 7,967ms. GPU 명령 공백 최대 약 130s, 둘째 약 55s(GPT 집계, 이 세션에서는 last_command_age 100~120s대 값만 직접 확인). 원인은 미조사.
- 실행 머리말의 boot_mode=normal은 사용자의 부팅 모드 선택이 아니라 러너 실행 모드이고, 실제 게스트 대상은 recovery-stages의 cmdline/rp0(BaseSystem)로 판단해야 함.
- GPT 주장 중 이 세션에서 직접 확인하지 못한 것: S23 Recovery 디스크 유틸리티 실행 성공(사용자 확인 가능성), Y700 22:08 로그의 rp0 BaseSystem(22:08 로그는 이 세션에 없음, 22:32는 확인).

## 289. 입력: USB 태블릿 기본 ON·기억, 좌표 변환 9점 왕복 시험 (2026-12-05)
- 조사: G7LiveXform의 그리기(left/top/scale)와 터치 역변환(viewToGuest)은 같은 수식을 쓴다. 9개 게스트 지점(모서리 4, 변 중점 4, 중앙)을 가로/세로 뷰 4종 × 소스 1920x1080·640x1136 × 확대 1·2·4배 × 이동 유무로 왕복 시험한 결과 터치 가능한 194점이 모두 정확히 일치(불일치 0). 즉 화면 확대·이동·여백에 의한 좌표 오차는 이 변환에서는 재현되지 않음(호스트 시험). 그리기 경로와 별개인 게스트 쪽 오차(상대 마우스 가속, 포인터 피드백 없음)는 이 시험의 범위 밖.
- 구현: 부팅 대화상자의 'USB 태블릿 포인터'를 기본 켜짐으로 바꾸고 마지막 선택을 기억(SharedPreferences usb_tablet_v2). '기본값으로 되돌리기'도 켜짐으로 복원. 러너 쪽 변경 없음: 게스트가 태블릿을 아직 구성하지 않았으면 기존 상대 마우스로 대체(vm.c tablet_pointer), 절대 이동이 거부되면 해당 작업만 상대 경로. 기기 검증 없음.
- 미해결: 상대 경로에서 게스트 포인터 피드백이 (0,0)으로 고정된 경우의 처리(이미 FROZEN/not-confirmed로 표시하고 추정치임을 명시), 절대 경로의 기기 정확도 재확인(S26 이전 실행에서 2점 오차 0 보고는 이 세션에서 직접 확인하지 못함), 클릭이 이동 완료 전에 나가는지, 키 입력의 앱 동작.

## 290. 입력 실행기: 태블릿 경로 정리(strict 예외 제거, 상대 목표 해제, 도착 불일치 시 1회 재전송)
- 검토 대상: GPT 소스 검토 4건. 확인 결과: ① "도착 못 해도 2.5 s 뒤 클릭"은 사실이나 기본값은 strict off의 상대 경로 한정이며 strict on이면 클릭하지 않음(기존 시험 있음). ② USB 태블릿 20 ms는 위치→버튼 순서(한 FIFO) 보장용 대기이고 도착 확인은 없었음 → 사실. ③ 상대 추정 클릭 → 사실(기존부터 'ESTIMATE ONLY'로 로그). ④ 태블릿 이동 중에도 hv_touch_tick 상대 제어기가 돌고 남은 상대 목표가 있으면 겹칠 수 있음 → 가능성 확인, 코드상 방지책 없었음. 추가로 strict on이면 태블릿 경로 자체가 꺼지는 조건 확인.
- 구현: (a) strict는 상대 폐루프에만 적용, 절대 장치 경로는 strict에서도 사용. (b) 절대 보고 직전 hv_touch_clear_target()으로 남은 상대 목표 해제(버튼 상태는 건드리지 않음). (c) 설정 대기(20 ms) 후 게스트 피드백이 신뢰 가능(확인됨·비동결)하고 목표와 6 px 넘게 다르면 위치 보고를 1회 재전송하고 다시 대기, 그래도 다르면 로그 남기고 클릭(태블릿 보고가 기록상 위치). 피드백이 없으면 기존 동작.
- 호스트 시험: test_input_inject 86 PASS(strict+태블릿 경로, strict+태블릿 없음 시 무클릭, 불일치 재전송 1회, 일치·무피드백 시 재전송 없음 신규), test_touch_display/openloop/transform PASS. 기기 검증 없음. CI 재실행 필요(0ba8e2e APK는 Maven 429로 실패, 코드 원인 아님).

## 291. 입력 실행기 2차: 재전송 주기화, strict 일관 적용, 절대 작업 중 상대 tick 차단, 0,0 피드백 무효 처리
- GPT 검토 4건 확인: 재전송 후에도 불일치 시 즉시 클릭, 재전송 반환값 미검사, hv_touch_tick이 절대 처리보다 먼저 실행, strict 의미(태블릿에서 무검증 클릭) — 모두 코드와 일치.
- 구현: (a) 신뢰 가능한 피드백이 목표와 다르면 설정 간격(20 ms)마다 위치 보고를 재전송하고, 도착 기한(2.5 s)까지 일치할 때만 클릭. 기한 후에도 불일치하면 비strict는 로그와 함께 1회 클릭, strict는 클릭하지 않음. (b) 재전송 mouse_abs() 반환값 검사: 거부되면 클릭하지 않고 해당 작업을 상대 폐루프로 전환. (c) strict는 절대·상대 모두 '게스트 확인 도착' 필요(태블릿+피드백 없음=무클릭). (d) 절대 작업 진행 중에는 hv_touch_tick 미실행. (e) hv_vm_pointer: 게스트가 0,0 외 위치를 한 번도 쓰지 않았다면 0,0은 '미기록'으로 보고 피드백 없음 처리(실제 원점과 구분). 이전 FROZEN(0,0) 로그의 직접 원인 후보이나 기기에서 확인되지 않음.
- 호스트 시험: test_input_inject 92 PASS(느린 게스트 3회 재전송 후 단일 클릭, 영원히 불일치 비strict 1회 클릭/strict 무클릭, 재전송 거부 시 상대 전환, 절대 작업 중 상대 이동 0, strict+피드백 일치). vm.c 변경은 macOS 헤더 때문에 호스트 컴파일 불가: 같은 논리의 독립 단위검사만 실시. 기기 검증 없음.

## 292. 장치 잠금 병목: Y700 22:32 로그 귀속 분석 + exec_end 3분할 계측, 입력 3건 추가 반영
- 분석(g7_lagfx_1796477570565, hold 요약 52줄): 10 s 창마다 drain 3.1~6.1 s(31~61 %)가 장치 잠금 아래에서 소비됨. 그 안에서 exec_end가 2.4~4.6 s(대부분)이고 write-back 4~5 GB/창. 단일 exec_end 최대 7.9 s(bytes 16.6 MB), 같은 급 5.6 s는 bytes=0. 'vk wait: timeout'은 0건이고 fence 대기 한도는 2 s(LAGFX_GPU_WAIT_MS)이므로 7.9 s는 대기 타임아웃으로 설명되지 않음 → 제출(vkQueueSubmit 큐 락), 대기 사이의 반복, 또는 대기 후 복사/정리(exec_finish) 중 하나. 현재 계측으로는 구분 불가.
- 구현(계측만, 동작 변경 없음): lagfx 9f899f9aa2d84d14a3165a842b50049604d34cdc — exec_end를 x_submit / x_wait / x_finish로 분할해 hold 요약과 g7-gpu-slow 줄에 노출. 다음 Y700 로그에서 어느 구간이 7.9 s인지 확정되면 그 구간의 락 범위 축소/비동기화를 구현한다(추정으로 먼저 고치지 않음). S26(21:27)은 exec_end 단건 307 ms/33 MB write-back, pipe_fail 843 ms(실패 진단이 락 아래), drain 최대 1 s.
- 입력(GPT d313110 검토 3건): (a) 절대 작업이 시작되는 같은 주기의 상대 tick도 차단, (b) 재전송 간격을 20→40→80…640 ms로 백오프(2.5 s 동안 최대 약 9회, 시험으로 고정), (c) hv_vm_pointer의 ever_written을 디스플레이 페이지 주소에 묶어 페이지가 바뀌면 초기화. 호스트 시험 test_input_inject PASS(vm.c는 호스트 컴파일 불가, CI 확인). 기기 검증 없음.

## 293. 장치 잠금: 4~5 GB/창 write-back의 출처 확인(Y700 22:32 설정), x_finish 세분 계측
- 확인(원본 g7_cboot_1796477570565 옵션 줄): 이 실행은 'write-back experiment ON, immediate (LAGFX_ARM64_MAPPED_WRITEBACK=1)'와 'write-back verify ON'으로 돌았음. 즉 4~5 GB/창(mapped_bytes_down 누적 37 GB, written_back 2284회, 평균 약 16 MB/회, pages_skipped=0 = '변하지 않은 페이지 생략'은 없음)은 기본 동작이 아니라 사용자가 고른 즉시(immediate) 실험 모드의 결과. 기본(꺼짐)과 deferred(=swap) 모드는 이 부하가 없거나 줄어듦. 따라서 'exec_end 대부분이 write-back 복사'라는 이전 해석은 이 설정에 한정됨.
- 한계: 바이트 0인 5.6 s exec_end 건은 write-back으로 설명되지 않음(제출/대기/큐 락 후보 그대로). 확정은 새 계측 로그 필요.
- pipe_fail 843 ms(S26)/435 ms(Y700): 코드 확인 결과 진단 파일 저장이 아니라 실패하는 드라이버 컴파일 + 값 보존 변형 재시도 자체의 시간. 비동기 빌더가 이미 있으나 이 경로(r->committed 등)에서는 동기 폴백. 1~2회/실행이라 우선순위 낮음, 락 밖 이동은 하지 않음.
- 구현(계측만): lagfx eaf2a7c48be8856e68e38eb142689cbf7f8d0985 — x_finish의 bytes를 실제 write-back 바이트로 기록(surface xfer + linear/texture download), f_wb/f_hook/f_free 세분, 대기 시간이 지난 뒤 poll 경로의 완료(exec_finish)도 같은 계측. 호스트 시험 272 OK / 0 fail / 3 skip.
- 중복 write-back 조사: 같은 표면을 exec마다 다시 쓰는 것이 immediate 모드의 정의(주석: swap 모드는 한 프레임의 여러 exec를 한 번의 복사로 합침). 변경 페이지 비교 생략은 비용(게스트 페이지 읽기)이 이득을 넘을지 측정 전이라 구현하지 않음.

## 294. write-back verify 독립화, 절대 이동의 '도착' 판정, lagfx skip 3건 사유, 제출 파일 대조
- write-back verify: 이전에는 write-back 모드 1/2이면 체크박스와 무관하게 LAGFX_WB_VERIFY=1을 강제했음(S23 d313110 로그 'wb_verify_requested=OFF / effective=ON / reason=immediate_writeback'이 이것). verify는 읽기 전용·최대 8회 비교·10 s 간격이라 성능 원인은 아니지만, 설정 표시와 실제 적용이 달랐고 모드 간 비교에 섞일 수 있었음. 이제 verify는 자기 체크박스로만 켜짐; 노트 reason도 체크박스 기준만. G7CloneBootTest 갱신, g7-exec-launcher-test 통과(G7CLONEBOOT OK).
- 입력: 절대 이동(move)이 위치 보고와 같은 주기에 'move_done after_ms=0'으로 기록되던 문제 수정. 이제 'move_sent'로 기록하고 설정 시간 뒤 판정해 move_done / move_done_MISMATCH / move_done_unverified로 구분하며, 신뢰 가능한 피드백이 다르면 백오프 재전송. 시험 test_input_inject PASS(move 4건 추가). S23 로그의 '이동 99건 중 0건 일치, (4,4) 9건'에서 앞쪽 상당수가 이 즉시 판독 때문이었을 가능성이 있으나, S23 원본 로그를 받지 못해 숫자는 직접 확인하지 못함(GPT 집계 인용).
- lagfx skip 3건 사유(meson 로그): triangle .air.bc fixture 없음(2건: triangle-extract-only로 재생성 필요), 캡처된 macOS .air.bc 없음(captured-metallibs 필요), spirv-val 없음. 코드 결함이 아니라 환경/자료 부재이며, 이 때문에 해당 경로는 이 호스트에서 검증되지 않음.
- 제출 APK 대조: 올려준 henge-g7-lagfx-test-apk.zip은 0.2+0d9e967(versionCode 29256870, lagfx 9f899f9)로 ZIP sha256 aa478f22…fcff1 = 이전 보고와 일치, build-info의 apk_sha256 3242dadc…442d·인증서 eb9cad5e…fec 기록 확인. bd49055(29258046)가 아님에 주의. apksigner가 없어 서명 자체는 이 환경에서 독립 확인하지 못함(v2/v3 서명이라 META-INF 인증서 파일 없음).

## 295. 화면 깨짐/부분 누락을 P0 항목으로 등록 + 코드로 확인되는 부분 (S23 원본 로그는 받지 못함)
- 등록: '화면 깨짐·일부 구성요소 누락'을 정확성(P0) 항목으로 분리. 완료 기준은 로그의 성공 카운터가 아니라 화면(촬영)에서 정상 출력.
- GPT가 인용한 S23 수치(draw 69,231 중 1,394 생략, no_pipeline 586, desc unbound tex 808 = c_mapped_bad 808, mapped_unsupported 2,177, lookup_miss 1,939, 파이프라인 -13 40회·build_failed 12)는 원본 로그를 받지 못해 직접 확인하지 못함. 첨부 이미지는 GPT가 밝히듯 실제 S23 화면이 아닌 유사 이미지이므로 증상의 증거로 쓰지 않음.
- 코드/이전 로그로 확인되는 것: (1) c_mapped_bad·mapped_unsupported는 이전 S23 실행(093546-352, 원장 260)에서 전부 site 0, '422f' + Metal 포맷 541(3840x2160)이었음. 이 면을 샘플링하는 draw는 통째로 건너뜀(desc unbound tex) → '일부 요소 누락'의 유력 후보. 541→RGB 변환 경로(LAGFX_422F_RGB541=1)가 이미 있고 부팅 대화상자 옵션('422f 영상 면 RGB 변환 실험')이 있으나 기본 꺼짐이며 변환 의미(BT.601, 전범위 등)는 ASSUMED, GPT가 안내한 S23 설정에는 꺼져 있었음. (2) no_pipeline의 'none_set' 표기 버그: set_pipeline이 해석 실패 시 pipe_set=false로 두는데 진단이 !pipe_set을 먼저 검사해 해석 실패(unresolved)도 none_set으로 찍혔음 → 586건이 '파이프라인 지정 없음'인지 '해석 실패'인지 구분 불가였음. 수정(lagfx 7ba23b1762a33158e291008f844ca8baa9e66637): pipe_failed를 먼저 검사. 시험 pso-ref-preserve-unit 보강, 272 OK/0 fail/3 skip. 다음 로그부터 no_pipeline_why 두 칸과 줄 표기가 일치.
- 하지 않은 것: 8개 실패 파이프라인 오프라인 재현(S23 export ZIP 미수령, spirv-val 없음), 정상 생성 파이프라인의 출력 정확성 검증(캡처 없음, Replay 선택 캡처 미구현), 정점/인덱스 해석 점검.

## 296. 입력 경로 전수 조사: 공통 Henge vs G7 (코드 읽기, 변경 없음)
- G7(안드로이드 g7exec) 입력은 공통 터치 변환 경로가 아니라 **텍스트 명령 경로**: G7ExecActivity → G7InputMap('inject click|move|down|up|dclick|key x y' 문자열) → 클론 러너(host/ui_runner_vm_clone.c)의 stdin → hv_inject_command(host/input_inject.c) → 싱크(hv_vm_key / hv_vm_mouse_move·button / hv_vm_mouse_abs[USB 태블릿]). hv_inject_init의 호출처는 ui_runner_vm_clone.c 하나뿐 → input_inject.c의 이번 변경(재전송·strict·move 판정)은 G7 클론 러너에만 영향. 다른 러너(ui_runner_vm.c, _g4, _installed)와 iOS(ios/Henge/Native/henge-vm.c: hv_vm_key/mouse_move/mouse_button를 직접 호출, 태블릿·폐루프·포인터 피드백 없음)는 이 코드를 호출하지 않음.
- 공통으로 쓰이는 하위 계층: hv_vm_key / hv_vm_mouse_* / USB HID 장치(devices/xhci.*, host/vm.c). hv_vm_mouse_abs(USB 태블릿)는 현재 클론 러너만 싱크로 연결. 이번에 바꾼 hv_vm_pointer(vm.c의 0,0 무효 처리)는 포인터 피드백 읽기이며 이를 소비하는 곳은 input_inject / touch_input 폐루프(클론 러너 및 안드로이드 ui_jni)뿐.
- host/touch_input.c: 안드로이드 일반 앱(ui_jni.c: hv_touch_event/tick, 싱크에 mouse_abs 없음 = 상대만)과 input_inject.c가 공유. 이번 변경은 hv_touch_clear_target() 함수 추가 1건(기존 동작 불변). 호스트 시험 test_touch_display/openloop/transform 통과.
- 결론: '공통 입력장치(HID/태블릿)'는 이미 공통 계층에 있고 G7이 새로 만든 것이 아님. G7 고유 부분은 (a) 터치→게스트 좌표 변환(G7LiveXform, 9점 시험), (b) 명령 문자열 + input_inject의 도착/재전송 판정, (c) 게스트 포인터 피드백(PVG 표시 페이지 +0xe00)이며 (c)만 GPU/PVG 상태에 의존. GPU OFF에서 피드백이 없으면 상대 폐루프는 추정 위치로 동작하고, 태블릿 절대 경로는 피드백과 무관하게 같은 위치 보고를 보냄. GPU ON/OFF 입력 차이의 실측 비교 로그는 이 세션에 없음(미확인).
- 하지 않은 것: 초기 Henge부터의 입력 구현 이력 전수 비교(git 이력 대조), iOS 실행 경로 시험(Mac/iOS 환경 없음).

297. **422f/541 외부 조사 대조 + Y700(Adreno 730) 22:32 export 분석(검토: GPT 외부 구현 조사, CI 확인)** — 종류: 원인 조사·대조(진단/기능/화면 수정 아님). 코드 변경 없음.
- **CI(gh 직접 조회)**: c980b9b 엔진 빌드 success(원장 대기 해제), c980b9b APK/IPA success. 90d72dd APK 잡 failure → `--failed` 재실행(진행 중), IPA success. 43cc472 IPA success.
- **422f/541 대조**: lagfx planar422 모듈은 이미 NV16 배치(Y = w×h, CbCr = 2·ceil(w/2) 바이트 × 전체 높이, NV12 아님), R8/R8G8 두 평면, 541 = MTLPixelFormatRGB8_422_2P 명칭(gist 원문 확인)을 반영하고 있다. 독립 double 기준식 대조·홀수 폭·패딩·full/video·4:2:2 크로마 공유·3840×2160 변환 시간 시험이 이미 있다(planar422-csc/rgb541/unit). 새로 확인된 외부 사실은 없고, GPT 표의 501 = YCBCR8_420_2P는 오류(gist: 501 = YCBCR8_422_1P, 502 = YCBCR8_422_2P, 503 = YCBCR8_444_2P). 541의 색 행렬·샘플링 의미는 여전히 공개 소스에서 확인되지 않은 가정(BT.601 full, 좌측 co-sited). 호스트 4K 변환 15 ms/면(CPU, 이 샌드박스); 기기 비용은 p541_convert_ns 로그로 측정 필요. GPU 변환은 의미가 확정되기 전에는 착수하지 않음.
- **Y700 export(1437f58b, Adreno 730, Vulkan 1.1.128, 드라이버 2025-02)**: 번들 8개 = 쌍 3종(작은 VS bff42686 + FS 87ecc059 ×색상형식 2종, 작은 VS + FS 5fd93a11, 거대 FS e4e35468(304,584 B)+VS 098f2706 ×2). lavapipe + 검증 레이어 재생(tools/replay-pipefail-validate.sh): 8개 모두 **재현 안 됨**, 검증 오류 0(spirv-val도 통과). 즉 오프라인으로는 드라이버 거부를 재현할 수 없고(기존 2026-11-26 결론과 동일), 기기 쪽 시험만 가능.
- **기기 로그 사실**: 작은 쌍(VS 미사용 Location 입력 2개)은 `pipeline-fallback ... unread Location inputs removed`(variant 4)로 6건 모두 생성 성공 — 작은 셰이더 -13은 우회 완료 상태(매 쌍 첫 실패 1회 비용만). 남은 실패는 거대 쌍(b3ff20df/a08c83bf, 정점 입력 0개라 이 우회가 적용 안 됨)뿐: draw 4,849 중 ok 4,802, no_pipeline 47(1.0%), 전부 이 쌍(RT 960×24 / 783×43 / 800×600 / 480×442 / 64×64 / 1920×24 / 1920×1080). → Y700의 화면 이상은 파이프라인 손실이 주원인이 아니다. pipe_fail 435 ms(1회)는 장치 락 안에서 실패 번들 기록 + 실패 빌드가 함께 든 값(분리 계측 없음).
- **Replay 선택 캡처는 미착수가 아님**: lagfx에 draw 범위(LAGFX_ARM64_DUMP_DATA_DRAWS), 참조(REFS), 파이프라인(PIPE), 실패 모드(FAIL), 크기 상한(MAX_OBJ/TOTAL/EXEC/DRAWS), PNG가 구현돼 있고 Henge는 draw 시작 번호(captureDrawFrom)만 부팅 대화상자로 노출한다. swap/pass 범위 선택은 index.txt에 `cap_window_sel`로 기록되나 Henge UI 노출은 없음 — 남은 일은 UI 노출과 특정 draw의 정점/인덱스/출력 이미지 동시 저장 확인.
- **하지 않은 것**: 거대 FS의 기기 축소 시험(오프라인 불가), 541 의미 확정(Apple Metal 환경 없음), S23 원본 로그 분석(미수신).

298. **541 재변환 코드 확인 + 거대 셰이더 기존 시도 정리(검토: GPT 후속)** — 종류: 코드 읽기 + 진단 계수 1개(lagfx 0a810c5, 아직 Henge에 핀하지 않음).
- 541 재변환: `ms_pull_541`은 `!o_hv(o)`일 때만 호출되고(리소스 플래그 bit0 = 게스트가 내용을 바꿈 → host_valid 해제), 한 번 호출되면 두 평면 전체를 게스트에서 다시 읽고(약 16 MB) 전체 변환한다. 내용 해시로 건너뛰는 로직은 없다(변경 표시가 없는 표면은 건너뜀). 라이브러리 호출은 셸 장치 락 안(BQL)이라 변환 시간이 그대로 락 보유 시간. 4K 변환 호스트 15 ms/면. 추가: `p541_convert_max_ns`를 g7-422f-rgb541-stats 줄에 `convert_ms_max`로 출력.
- 거대 FS(e4e35468, 304,584 B) spirv-opt 실험(tools/spv-opt-experiment.sh): -O 905,384 B(함수 1개로 인라인), -Os 897,540 B, 로컬 SSA+DCE 313,900 B, DCE 304,584 B(변화 없음), 모두 spirv-val 통과 → 도구 최적화는 크기를 줄이지 못함. 기기 판정이 필요한 spirv-reduce 계열은 이미 기기 하네스(G7PipeRepro, VM 없이 번들 재빌드)와 축소 사다리(M0–M22, XN/XG 행 최대 400)로 수행됐고 전부 -13(docs/research/reduce-round2.md, uber-13-host-analysis.md). 새 후보 없음.
- 정정 수용: Y700의 no_pipeline 47건(1.0%)이 화면에서 맡는 역할은 미확인(RT 960×24 / 783×43 / 800×600 / 480×442 / 1920×24 / 64×64 / 1920×1080 fmt97 pass 63 포함). "주원인이 아니다"는 철회, "draw 비율 1%, 역할 미확인"으로 기록.
- `90d72dd` APK 성공(run 47541500977, artifact henge-g7-lagfx-test-apk ZIP sha256 9a326f1630df4e0dc5ecccd826352bfc141382822c7a8cbe682148ea98239673).

299. **장치 락(dev_mu) 소스 감사와 단계 설계(검토: GPT, 락 축소 착수 요구)** — 종류: 소스 분석·설계(코드 변경 없음). 문서: docs/research/device-lock-narrowing-design.md.
- [V] 락 소유: core/machine.c가 self_locked가 아닌 모든 MMIO에 기계 전체 `dev_mu`(비재귀)를 건다. lagfx gfx 창은 self_locked가 아니므로 doorbell 한 번의 drain(exec_end/파이프라인 빌드/write-back 전부)이 dev_mu 안에서 실행되고, 그동안 모든 vCPU의 xHCI/virtio MMIO가 대기한다. CPU0 tick(`tick_locked`)도 dev_mu 안에서 lagfx poll을 호출한다. lagfx 쪽에는 drain/poll/signal을 직렬화하는 자체 mutex가 없다(teardown 가드만).
- [V] 단순히 doorbell을 dev_mu 밖으로 빼면 안 되는 이유: 라이브러리 콜백(display hook → hv_pvg_lite_command, surface hook, display_cause → signal_display)이 dev_mu로 보호되는 pvg_lite 상태를 만지므로 lagfx_mu→dev_mu와 tick의 dev_mu→lagfx_mu가 교차(교착), dev_mu는 비재귀. pvg_lite.c는 Apple 헤더라 이 호스트에서 빌드 불가 → 락 변경은 기기 실행으로만 검증 가능.
- [V] 대기 시간 단축은 해법이 아님: exec 대기 중(PENDING)에 들어온 새 exec은 `busy_skipped`로 버려진다(draw 손실).
- 단계안: 0 계측(완료) → 1 콜백을 자체 락 큐/원자 비트로 분리해 역전 제거 → 2 lagfx_mu + tick trylock + 환경변수(HV_PVG_LAGFX_OWNLOCK, 기본 OFF) → 3 기기에서 dev_waits/입력 지연 비교.
- 정직한 기대치: write-back OFF 기본 설정에서 측정된 락 보유는 작다(pipe_build 39 ms, pipe_fail 435 ms 1회). 7.7 s/5.6 s exec_end는 immediate write-back 실행이거나 0바이트 장시간 건(단계 분해 미확인). 따라서 1순위는 write-back 모드 선택과 0바이트 장시간 건의 x_submit/x_wait/x_finish 분해이고, 락 축소는 입력 응답성 개선이지 해당 호출을 짧게 하지 못한다.
- `90d72dd` APK(로그의 aapt2/apksigner 줄): versionCode 29262059, versionName 0.2+90d72dd, 서명 인증서 SHA-256 eb9cad5ef0acd5789690b84a31ed8320623a655b9590cda143642901f0141fec(이전과 동일), ZIP sha256 9a326f16…9673.

300. **락 분리 1단계 호스트 모듈 구현 + 정점/인덱스 경로 소스 점검(검토: GPT, b645d4e 설계 검토)** — 종류: 기능 코드(미사용 모듈) + 소스 점검. 기기 영향 없음.
- 수용한 보완: surface hook은 `const uint8_t*`를 즉시 반환하는 동기 콜백이라 큐로 못 보냄(설계 문서 6절: dev_mu를 직접 잡고, tick만 반대 방향이며 trylock; 포인터 수명은 stage 2 전에 hv_pvg_lite_surface를 읽어 확정할 열린 항목). display opcode 1/2/8 순서는 FIFO + "포화 시 거부(폐기 없음) → 호출자가 먼저 drain 후 인라인 실행"으로 유지. 39 ms/435 ms는 immediate write-back 실행의 단일 구간 값이며 OFF 상태 락 점유율의 증거가 아니라고 문서에 정정.
- 구현: core/hv_evq.h(HvEvq: 복사 소유 FIFO, 항목/바이트 상한, 거부 계수, 단일 소비자·핸들러는 뮤텍스 밖 실행; HvPendBits: 원자 OR/take), tests/test_hv_evq.c, tools/evq-test.sh. 결과: plain / ASan+UBSan / TSan 모두 `HV_EVQ OK`(순서, 소유 복사, 포화 거부 무손실, 4 생산자×20,000 대 소비자 무손실·생산자별 순서, 비트 유실 없음). 어떤 장치도 아직 사용하지 않음.
- 정점/인덱스 경로 소스 점검(arm64_exec_run.c, pipeline_build.c; 변경 없음): indexed draw는 index_type>1, 버퍼 종류 불일치, offset%isz, 범위 초과를 `no_index_buf`로 거부하고 firstIndex/baseVertex/baseInstance/firstVertex를 그대로 전달, prim>4 거부. 정점 형식 표(lagfx_pso_vertex_format_to_vk)는 MTLVertexFormat 9종(3, 9, 27–31, 37, 52)만 처리하고 그 밖은 UNDEFINED → 파이프라인 거부(P06 hardening, 추측 안 함). 장치 덤프에서 관측된 형식은 27/29/31뿐이라 표 확장의 근거는 없으며 변경하지 않음. 기존 시험: arm64-vertex-index-unit, arm64-draw-decode-unit, arm64-vertex-desc-real-unit, vertex-input-unknown-fmt-unit 등. 이 점검에서 코드 오류는 발견하지 못함(= 오류 없음의 증명이 아님: 실제 draw 캡처와의 stride/offset 대조는 S23 원본이 필요).

301. **hv_evq 보완 + Legacy Render Pass 소스 점검 + 정점 형식 9종 호스트 출력 시험 + 게스트 네트워크 P0 착수(검토: GPT, bd3670a 검토와 S23 Recovery 사진)** — 종류: 호스트 시험 코드 + 이식용 DNS 백엔드 + 점검. 기기 영향 없음(새 APK 없음).
- hv_evq 보완: 큐 포화 시 생산자가 직접 drain하는 경우를 위해 소비자 뮤텍스(`cmu`)로 핸들러를 직렬화(겹침 없음, 순서 유지, 시험으로 확인), `hv_evq_drain_n`(처리 수 상한, 나머지는 순서대로 남음), 한 명령이 바이트 상한보다 크면 malloc 전에 거부(손상된 길이로 거대 malloc 방지), 종료 시 잔여 명령은 폐기하고 개수를 반환한다는 정책을 헤더에 명시. 시험에서 GCC 중첩 함수 제거, `-std=c11`로 gcc plain/ASan+UBSan/TSan 통과, clang plain 통과(이 서버에는 clang 새니타이저 런타임이 없어 clang ASan/TSan은 못 돌림).
- Pending bits 의미: 같은 비트의 반복은 병합됨. Display cause 용도(상태 플래그)에만 적합하고, Swap/프레임 완료 횟수나 개별 명령 완료에는 부적합하므로 VBL/Swap에는 FIFO 또는 카운터를 쓸 것(미연결).
- surface hook 포인터 수명 확정(`devices/pvg_lite.c`, `core/machine.c`): `hv_pvg_lite_surface`는 `io_regs[0x10/8]`(MMIO 쓰기로 갱신) 읽기 + `hv_phys_ptr`(게스트 RAM 호스트 매핑 안의 주소, 순수 조회)이다. 반환 포인터는 RAM 매핑 수명(VM 수명) 동안 유효하고 문제는 수명이 아니라 `io_regs` 평문 읽기와 MMIO 쓰기의 경쟁이다. 따라서 hook이 dev_mu를 잡을 필요가 없고 해당 필드를 원자 접근으로 바꾸면 되며, 이러면 "dev_mu → 새 락" 역방향 경로가 tick 하나로 줄어든다. 단 pvg_lite.c는 이 서버에서 빌드할 수 없어 코드는 바꾸지 않았고, RAM 영역 목록이 부팅 후 불변인지는 확인하지 못한 가정이다.
- Legacy Render Pass 소스 점검(`render_pass.c`, `render_encoder.c begin_legacy`, `pipeline.c`, `composite.c`): 직접 `vkCmdBeginRendering` 호출은 `render_encoder.c`의 dynamic 분기뿐이고 legacy 분기가 앞에 있음, pipeline.c/composite.c의 별도 파이프라인은 모두 legacy에서 render pass를 쓰도록 변환되어 있음. attachment/load/store/clear 인덱스/resolve/입력 attachment/외부 의존성 매핑에서 결함을 찾지 못함. 기존 시험은 legacy 강제, 동적 렌더링 비활성, 깊이/스텐실, MSAA, fetch에서 lavapipe+검증 계층으로 통과(273 OK). 한계: 실제 Adreno 기기에서 legacy 경로의 화면 정확성은 검증되지 않았다. 알려진 차이: legacy 분기는 attachment가 없는 호출에 dynamic의 fallback 첨부를 쓰지 않고 오류를 돌려줌.
- 정점 형식 호스트 출력 시험(lagfx 새 시험 `vertex-format-output-unit`): 9종 형식(3, 9, 27, 28, 29, 30, 31, 37, 52)을 stride 20/offset 4/firstVertex 1에서 실제 값으로 그려 lavapipe에서 기대값과 비교, 모두 통과. 표 밖(80 미만) 형식은 거부됨을 확인. **형식 9(UChar4Normalized)는 B8G8R8A8_UNORM에 매핑되어 셰이더가 (byte2, byte1, byte0, byte3)로 읽음, 즉 공개 Metal 정의(RGBA 순서, BGRA는 42)와 R/B가 바뀌어 있다.** 시험은 현재 동작을 고정(특성 시험)하고 이를 주석에 명시했다. 근거는 이전 기기 관측("R8G8B8A8이면 파란 UI가 빨갛게")이며, 맞는 보정인지 다른 원인(렌더 타깃 채널 순서 등)의 보정인지는 캡처 없이 판정 못 함. 42(BGRA)와 36(UInt)은 이전 census에서 의도적으로 미지원 유지, 건드리지 않음. 형식 3(UChar4)은 정수 입력(uvec4)으로만 맞고, 셰이더가 float4로 선언하면 클래스 불일치 가능성이 있으나 확인 안 됨.
- 게스트 네트워크(P0 등록): S23 Recovery 설치 프로그램이 인터넷 연결을 요구함. GPT 지적 확인: clone 러너가 `no_net`을 강제(`ui_runner_vm_clone.c` 138행 등). 추가 확인: 단일 줄이 아니라 러너 바이너리에 네트워크 코드가 없고 정적 안전 검사가 이를 금지함, libslirp/glib의 Android 빌드가 없음, **DNS 프록시가 Apple 전용(dns_sd.h)이라 Android에서 libslirp의 /etc/resolv.conf 경로로는 DNS가 안 됨**. 구현한 것: `host/dns_proxy.c`의 `HV_DNS_GAI` getaddrinfo 백엔드 + 호스트 시험(`tests/test_dns_gai.c`, `tools/dns-gai-test.sh`; gcc plain/ASan+UBSan, clang plain 통과; A/AAAA/NXDOMAIN/빈 NOERROR와 응답 프레임의 주소·체크섬·포트 검증). 구현하지 않은 것과 계획은 `docs/research/g7-guest-network-design.md`: libslirp+glib NDK 빌드, 네트워크 허용 별도 러너, 안전 검사의 네트워크 변형, 런처 ON/OFF, 기기 검증. no_net 검사와 안전 스크립트는 바꾸지 않았다(바이너리에 slirp가 없어 풀어도 동작하지 않고, 보안 계약 완화는 별도 바이너리로 해야 함).


302. **게스트 네트워크 러너 변형 완성(링크·정적 검사 통과) + 시작 대화상자 토글 + HyperWin 소스 대조(검토: GPT 2건, HyperWin 분석)** — 종류: 기능 코드 + 빌드/CI + 외부 소스 검증. 기기 영상 시험: 없음.
- libslirp+glib NDK 크로스 빌드 성공(CI android-slirp-deps, run 47592607371: libslirp.a 1.3 MB, libglib-2.0.a 7.4 MB). libslirp는 4.8.0에서 4.9.1로 변경: `host/net_slirp.c`가 쓰는 `slirp_os_socket`/`slirp_pollfds_fill_socket`이 4.8.0에 없음(CI 컴파일 오류로 확인). 소스 해시는 첫 CI 확인값 고정(TOFU).
- 같은 소스에서 네트워크 변형 러너 빌드: `NET_PREFIX`가 있을 때만 `-DHV_GUEST_NET`, `net_slirp.c(-DHV_NET_NO_FWD)`, `dns_proxy.c(-DHV_DNS_GAI)`, 실제 net 스텁을 컴파일하고 libslirp를 링크. 기본 빌드는 변경 없음(`clone_boot_config_ok`는 기본 빌드에서 네트워크 OFF를, 네트워크 빌드에서 ON을 요구). 호스트 포워딩(HV_NET_FWD)과 공유 소켓 경로는 컴파일에서 제외.
- 전용 정적 안전검사 `tools/check-runner-vm-clone-lagfx-net-safe.sh`: dlopen/system/popen 금지 유지, TSS/restore/libusb/curl/TLS 금지 유지, `--net` 옵션 금지 유지, 라이브러리 허용 목록 동일. 소스에서 slirp exec/guestfwd/smb/tftp, listen/accept/bind, process 시작 함수가 없음을 확인. 바이너리에는 glib 내부 import(fork/exec*/posix_spawn/accept/bind/listen)가 남음: 우리 소스는 호출하지 않지만 정적 링크로 존재함. 이 한계를 보고에 명시. glib 테스트 도구의 "--seed" 문구는 glib 자체 문자열로만 허용.
- CI(android-g7lagfx run 47595876398): 네트워크 러너 링크 + 정적 검사 통과, NEEDED는 liblog/libvulkan/libm/libdl/libc만. 실행 없음.
- 시작 대화상자에 "게스트 인터넷" 체크(기본 꺼짐, 기억 안 함). 켜면 `libg7cloneboot_net.so`로 시작, 기본 Qualcomm 드라이버에서만(Turnip과 함께면 거부), 파일이 없으면 인터넷 없이 시작하지 않고 거부. 진단 줄에 `guest_net=`. INTERNET 권한은 main 매니페스트에 이미 있음.
- HyperWin 원본 대조(e81c5a9, 읽기 전용 클론): wait_fence의 poll 결과 미확인 후 close(563-568행), GuestNet.kt의 `link.dnsServers` + 8.8.8.8 대체(51행), DisplayWatchdog WAIT_MS 45_000, bcn.cpp의 pNext 검사 모두 GPT 설명과 일치. 저장소 루트에 LICENSE 파일이 없어 코드 재사용은 하지 않고 설계 아이디어만 참고(라이선스 불명).
- DNS 판단: HyperWin처럼 DNS 서버에 직접 UDP를 보내는 방식보다 현재 getaddrinfo 백엔드가 Android Private DNS/VPN 정책에는 안전함. 대신 TXT/SRV/HTTPS 레코드는 비어 있음 → 후속: android_res_nquery(API 29+) 검토.

303. **Turnip+게스트 인터넷 변형 추가, 임포트 호출 경로 증거 시도, 화면 정책 기존 구현 확인(검토: GPT, 14775a2 수용 후 후속 지시)** — 종류: 기능 코드 + 빌드/CI + 소스 확인. 기기 영상 시험: 없음.
- GPT 지적 수용: Turnip과 인터넷을 동시에 쓸 수 없는 제한을 제거. `libg7cloneboot_net_tu.so`(같은 소스, `TURNIP=1 NET_PREFIX=...`)와 전용 정적 검사(`check-runner-vm-clone-turnip-net-safe.sh`: 네트워크 검사와 같고 허용 라이브러리만 libadrenotools). 런처는 인터넷 체크 + Turnip 선택 시 이 파일로 시작, 파일이 없으면 거부(조용히 끄지 않음). CI 링크와 정적 검사 통과(run 47600798113), 실행 없음.
- fork/exec/posix_spawn/listen/accept/bind import의 호출 함수 증거: CI에서 objdump 역어셈블로 "호출자 목록"을 만들려 했으나 두 번 모두 빈 결과(PLT 호출이 심볼 이름으로 안 보이는 것으로 추정, 원인 미확인). **증거 미확보.** 현재 근거는 소스 검사(우리 소스가 slirp exec/guestfwd/hostfwd/unix/smb/tftp, listen/accept/bind, process 시작 함수를 호출하지 않음)뿐이며, 정적 링크된 libslirp/glib 코드의 import라는 설명은 추정. 후속: `readelf -r`의 JUMP_SLOT과 PLT 주소로 호출자를 푸는 방식, 또는 strace 실행.
- 기존 구현 확인(GPT 지적 대로): `host/display_policy.h`(59줄)가 이미 "유효한 PVG 화면을 본 뒤에는 검은 화면을 부트 프레임버퍼로 바꾸지 않음, 표면 읽기 실패 구분, gpu_lost 구분, 표시 상태 카운터"를 가지고, `host/surface_hold.h`(29줄)가 마지막 비검정 표면 유지(기본 OFF)를 가짐. HyperWin 방식의 "출력 실패 자동 감지"는 새로 만들지 않고 이 둘을 확장(프레임 ID/Swap 수/부팅 단계 결합 판정)하는 방향으로 정정.
- APK: Henge 3bfa271, lagfx 7ba23b1, versionCode 29300240, APK SHA-256 4fba5ff486153aa8f103a91ed1b805b4fcc3a4c42900e081e77b5c55fcaee5b3, 아티팩트 henge-g7-lagfx-test-apk 21.3 MB, 서명 인증서는 이전과 동일 설정(이번 run에서 재확인한 값은 출력하지 않음).

304. **호출 경로 증거(링커 교차참조) 확보 + 그래픽 통합 브랜치 분리 + 정점 형식 9 실험 스위치(검토: GPT, 3bfa271 수용 후 병행 개발 지시)** — 종류: 증거 수집 + 기능 코드(실험 스위치) + 브랜치 관리. 기기 영상 시험: 없음.
- 링커 교차참조(`-Wl,-Map -Wl,--cref`, 네트워크 러너, run 47603982283, 정적 증거이며 실행 증거 아님): fork는 glib `gspawn.c.o`와 `gtestutils.c.o`만, posix_spawn/posix_spawnp/execv/execve는 glib `gspawn.c.o`만 참조. listen/accept는 libslirp `misc.c.o`, `socket.c.o`, `tcp_subr.c.o`, bind는 libslirp `misc.c.o`/`socket.c.o`/`udp.c.o`, getaddrinfo는 우리 `net_dns_proxy.o`와 libslirp `bootp.c.o`. 우리 소스는 slirp exec/guestfwd/hostfwd/unix를 부르지 않음(정적 검사 8번)이므로 이 참조들은 사용되지 않는 slirp/glib 기능(포워딩, exec 포워딩, glib 프로세스 생성, glib 테스트 도구)에서 온 것으로 보임. 실제 실행에서 호출되지 않는다는 증거는 아직 없음(strace 등).
- 이전 시도(objdump 호출자 목록)는 PLT 호출이 이름으로 안 잡혀 빈 결과였음: 방법을 링커 맵으로 교체.
- 형식 9 이력 확인(lagfx): 보정(`VK_FORMAT_B8G8R8A8_UNORM`, "CA pool colors are BGRA-ordered; R8G8B8A8 rendered blue UI as red")은 이 포크의 가져오기(import) 커밋 ba64016에 이미 들어 있었고, 관찰 근거(로그, 이미지)는 이 저장소에 없음. 공개 Metal 정의로 형식 9(UChar4Normalized)는 RGBA 순서이므로 현재 기본은 Metal과 다름. 근거 없이 바꾸지 않고 `LAGFX_VERTEX_FMT9=rgba` 실험 스위치(기본 동작 불변)를 추가, 호스트 시험으로 두 설정의 출력값을 고정(lavapipe: 기본 (30,20,10,40), rgba (10,20,30,40)). 형식 3(UChar4)은 UINT로 매핑되어 시험에서 정수 값이 그대로 나옴을 확인; float 선언과의 불일치 여부는 별도 확인 필요(미완).
- 브랜치 분리: `research/g7-graphics`(lagfx 59d416f 고정, 형식 9 실험 체크박스), 네트워크 기준은 `research/g7-integ-apk`(lagfx 7ba23b1, 3bfa271 계열). 그래픽 브랜치 APK: Henge 2fedbbe, versionCode 29303525, APK SHA-256 3ebdc337780817aeb11a04bb5cfafb3da92a6c351a7ec5aa903b598ba6d7a26a, 아티팩트 21.3 MB, run 47605395575.

305. **형식 3(UChar4) 셰이더 입력 형 불일치 수정 + 반영에 스칼라 종류 추가(검토: GPT, 2fedbbe 수용 후 지시)** — 종류: 기능 코드(lagfx) + 호스트 시험. 기기 영상 시험: 없음.
- 원인 가설(코드로 확인): Metal은 가져온 속성을 셰이더가 선언한 형으로 변환(UChar4를 float4로 읽으면 1.0,2.0,.. 값). 기존 표는 형식 3을 항상 R8G8B8A8_UINT로 매핑하고, 반영(`lagfx_spv_reflect_vertex_inputs`)은 컴포넌트 수만 알려서 float 입력에 정수 클래스 형식이 붙을 수 있었음(Vulkan에서 정의되지 않은 조합). 실제 AIR 셰이더가 float로 선언하는 사례가 기기 덤프에 있는지는 아직 확인하지 못함.
- 수정(lagfx 8633456): 반영이 입력의 선언 스칼라 종류(float/uint/sint)를 보고, float 입력이 R8G8B8A8_UINT를 받으면 R8G8B8A8_USCALED로 바꿈. 종류를 모르면(0) 변경 없음(기존 번들·캡처와 동일 동작). 부수 수정: 정수 스칼라 입력이 4 컴포넌트로 기본 처리되던 것을 1 컴포넌트로.
- 시험: `vertex-input-unknown-fmt-unit`에 매핑 4건 + 반영 4건 추가, 전체 276개 중 273 통과/3 건너뜀/실패 0(호스트 lavapipe 환경, 이번 변경 전후 동일 항목).
- 한계: 캡처 번들 직렬화 형식(`pipeline_bundle`)에는 새 필드를 넣지 않음(리플레이에서 종류는 모름 = 변경 없음). USCALED 정점 형식은 Vulkan에서 선택 사항이므로 기기별 지원은 Adreno/Tab S8/Y700에서 확인 필요.
- 그래픽 브랜치 APK(research/g7-graphics): Henge fd256e5, lagfx 8633456, versionCode 29311531, APK SHA-256 88a434aedbe292d40e9da89698eab786d888dc73b117041fa4885e3e90493ee6, run 47616185580.
- 검토 대응 기록: 하위 에이전트 실행 도구(Agent)는 이 세션에 있으나 사용자가 요청하지 않은 위임은 하지 않는 방침이라 순차 진행. 병행을 원하면 사용자가 명시해야 함. 두 APK의 versionCode 역전은 네트워크 브랜치를 새로 빌드하면 더 큰 값이 나오는 구조이고(빌드 번호 기반), 기존 설치를 지우지 않고 높은 쪽으로 덮어쓰기만 하면 데이터가 유지됨: 시험은 그래픽 APK 하나로 통합해 진행 가능(이 APK도 같은 네트워크 코드).

306. **Compute/Blit 기본 기능 재분류(P2→P0)에 대한 소스 확인 + 우선순위 조정. 코드 변경 없음(조사·문서)**. 확인한 사실(lagfx 8633456 소스): (1) Compute 실행은 `LAGFX_ARM64_EXEC=1`과 `LAGFX_ARM64_COMPUTE=1`이 모두 있어야 켜지고(arm64_compute.h), 하나라도 없으면 type 1 세그먼트는 센서스만 하고 실행하지 않는다. 텍스처·샘플러·storage image 커널은 `LAGFX_ARM64_COMPUTE_TEX=1`이 추가로 필요하다. Henge UI의 Compute 체크박스(G7ExecActivity.java:1076)는 기본 해제. (2) 디코더·실행기·건너뜀 사유별 카운터(skip_no_pipe/unbound/unaligned/local/nonuniform/tgmem/pipe_build/desc/bad_rec/tex, rec_bad, 미지원·taint 태그 히스토그램 CLS)는 **이미 있다**. 즉 "건너뛴 dispatch 원인"을 보는 계측은 있고, 부족한 것은 기기에서 COMPUTE=1로 돌린 로그다. (3) 레이아웃 근거: dispatch 200/202(48B, u64 6개), set buffers 203, pipeline 208, 204/206 테이블 모양은 **ASSUMED**(기기 샘플 1~2개와 Render 유추). 211·219만 문서화된 근거. 205/207/209/210/217/218은 레이아웃 미상이라 taint(이후 dispatch 전부 skip_bad_rec). indirect dispatch(201/230)는 미구현. (4) 호스트 시험: compute 관련 11개(디코더, lavapipe dispatch, 텍스처·샘플러, 실제 S23 커널 번역·실행 CPU 기준 비교 포함) 포함 전체 273 OK / 3 skipped, 실패 0. 이것은 가정한 레이아웃과 합성 입력에 대한 결과이며 기기 동작 증거가 아니다. (5) "S26에서 Compute 요청 204건, dispatch 0건"의 출처는 원장 111의 004(Qualcomm) 로그(`by_type[1(compute)=204]`, COMPUTE 옵션 없이 실행한 센서스)이며 S26로 특정된 기록은 찾지 못했다. 이 경우 dispatch 0건의 1차 원인은 옵션 OFF이고, 해석 실패 여부는 아직 판정할 수 없다. (6) Blit: 300~303 복사, 306 fillBuffer, 319 pattern fill 구현; 304·307(generateMipmaps)·318·320·321·305·312·313은 missing-known(문서 docs/arm64-opcode-comparison.md). 같은 문서의 Compute 절은 "세그먼트 미실행" 상태로 낡아 있어 실제 코드(옵션 뒤 실행기 존재)와 불일치 — 정리 필요.
   - **우선순위 조정(관리 판단)**: Compute 레코드 해석·AIR 변환·파이프라인·dispatch·버퍼/텍스처/샘플러 연결·Compute→Render 동기화·건너뜀 원인 해결·기기별 기본 활성화 검증·Blit 누락 보완을 P0로 올림. 성능 최적화 P1, 고급 기능 P2.
   - **기본 활성화 조건(아직 충족 못 함)**: 기기에서 COMPUTE=1(+TEX)로 시험해 `g7-cmp` 카운터로 dispatch 수·skip 사유 확인 → ASSUMED 레이아웃을 실제 캡처로 확정 → CPU 기준값 비교 → 기본 드라이버/Turnip에서 켜기 전후 화면 비교. 이 전에는 기본값을 바꾸지 않는다(검증 없는 기본 ON은 화면·guest 메모리 오염 위험).
   - **화면 깨짐과의 관계**: Compute OFF가 S23 화면 깨짐 원인인지는 **모른다**. 현재 증거로는 연결도 반증도 없다. 가장 값싼 판별 시험: 같은 APK에서 Compute 체크박스만 켜고 `g7-cmp` 줄과 화면을 비교.
   - 하위 에이전트: 이번에도 위임하지 않고 순차 진행(사용자 요청 없이 위임하지 않는 방침). 병행 개발을 명시적으로 원하면 알려주면 됨.
   - 시험 APK는 변경 없음: fd256e5 / lagfx 8633456 / versionCode 29311531(Compute는 실험 옵션 그대로).

307. **원장 306 정정: S26 Compute 기록은 있었다(원장 284)**. 306의 "S26로 특정된 기록은 찾지 못했다"는 원장 111만 확인한 데서 나온 **잘못된 결론**이다. 원장 284: 2026-12-05 21:27 실행(APK 230df62, lagfx b2fb80d, clone-005, S26 SM-S948N, 시스템 드라이버, Compute 체크 ON)에서 VTMTSComputeFunction 세그먼트 204건이 `pipes=0 pipe_failed=204 dispatches=0`. 원인은 당시 체크박스가 `LAGFX_ARM64_COMPUTE=1`만 설정하고 텍스처/샘플러 커널에 필요한 `LAGFX_ARM64_COMPUTE_TEX=1`이 빠진 것이었고, 이는 이미 수정됨(G7CloneBoot.java 242~245행: 체크 하나로 두 변수 설정, 원장 284·lagfx 8454431의 거절 사유 로그). 따라서 정리: (a) 원장 111의 204건(Qualcomm 004, 옵션 없이 센서스)과 원장 284의 204건(S26 21:27, Compute ON이었으나 TEX 누락으로 파이프라인 거절)은 **서로 다른 시험**이다. (b) 284 시점의 "Compute 켬인데 dispatch 0"은 구현 미완이 아니라 연결 누락이 원인이었고, 그 수정 이후 **Compute+TEX를 켠 S26 실기기 실행 로그는 아직 없다**(Y700 22:08은 Compute 세그먼트 0건). (c) 원장 284는 "찢어진 글자가 Compute 미실행 때문인지 미확인"이라고 적었고, 그 상태는 지금도 같다: 화면 깨짐과의 인과는 증거 없음(가설로만 유효, 시험 가능). 분류: 이 항목은 문서 정정이며 코드 변경 아님. 이전 306의 "화면 깨짐과의 관계는 모른다" 판단은 유지되나 근거 서술을 이 항목으로 대체한다.
   - 사용자 승인 반영: 사용자가 하위 에이전트 사용을 명시적으로 승인했으므로(검토 지시문 근거) 이번부터 위임 시작. Worktree 격리는 이 세션 정책상 쓰지 않고 파일이 겹치지 않는 작업만 배정(디스크 여유 약 700MB로 별도 빌드 디렉터리도 불가).

308. **vtx_in_class를 x86 draw 경로와 파이프라인 번들에 반영(구현·호스트 시험) + Compute/Render 순서 시험 추가(시험) + Blit 조사(조사)**. 하위 에이전트 3개를 실제로 사용(사용자 승인 후): 동기화 시험 작성, Blit 레이아웃 근거 조사, 정점 입력 Replay 경로 조사. 역할이 겹치지 않도록 조사 2개는 읽기 전용, 코드 변경은 시험 파일만 허용했고 결과는 소스로 재확인한 뒤에만 반영.
   - **구현(lagfx d25233a)**: 8633456의 `vtx_in_class`가 x86 draw 경로(`draw_emit.c`)에서는 복사되지 않아 항상 0(미확인=이전 동작)이었고, 번들 필드 목록(`pipeline_bundle.c` k_fields)에도 없어 번들 기록·재생과 desc 해시에서 빠져 있었다. 둘 다 추가. 시험: `pipeline-bundle-unit`에 왕복 보존과 "클래스만 다른 desc는 해시가 다르다" 검사 추가; **수정 되돌리면 이 시험이 실패함을 확인**(수정 전 Fail 1 / 수정 후 Ok). 부작용: 모든 desc 해시 값이 바뀌므로 이전에 기록한 quarantine 파일은 다시 학습해야 한다. 옛 번들은 클래스를 0으로 읽어 그대로 열린다.
   - **시험 추가(구현 아님, 호스트)**: `arm64-compute-sync-lavapipe.c`(+shaders.h): Compute→Render(정점 버퍼, 텍스처), Render→Compute(저장 버퍼, 컬러 타깃), Compute→Compute(같은 세그먼트, 두 세그먼트, ping-pong WAR) 7건, 각각 생산자를 뺀 음성 대조 포함. 동기화 검증 레이어를 켠 상태에서 통과. 에이전트가 dispatch 후 barrier를 임시로 지우면 일반 실행은 통과하지만 동기화 검증에서 RAW 위험이 보고되고 시험이 실패함을 확인했다(시험이 실제로 barrier를 감시함). **한계**: lavapipe는 CPU라 Adreno/Turnip의 실제 쓰기 가시성은 증명하지 못한다. 미포함: vertex 단계 쓰기/atomic, Render→Compute→Render, 렌더 패스 내부 compute(타일 suspend), Blit이 낀 방향(Compute↔Blit, Render↔Blit).
   - **전체 호스트 시험**: 274 OK / 0 fail / 3 skip(skip은 기존 pipefail 번들 등 환경 의존 시험).
   - **조사 결과(코드 변경 없음)**: Blit 304/307/318/320/321은 ARM64 레이아웃을 확정할 캡처가 없고 기기 로그 발생 0회(300만 102회). 추측 구현 금지, 캡처 대기로 분류. 307은 `lagfx_mipgen_record`, 321은 `lagfx_translate_blit_fill_texture_color`가 호스트 검증까지 있으나 ARM64 미연결. 미지원 태그 계측(blit_unsup_tag/blit_rej_tag, g7-gpu-blit 줄, 태그별 최초 4개 payload)은 이미 있음. 314/315 동기화는 "후속 barrier + exec 직렬화 + write-back 플래그"로 대체되며 **managed 리소스에서 Synchronize에만 의존하는 게스트의 CPU 가시성은 미확립**(lagfx docs/blit-coverage.md 자체 기재). 정점 형식 지원 검사: `VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT` 확인 코드 없음, USCALED 거절 시 파이프라인 생성 실패(대체 경로 없음) — 미해결 P0. 캡처 기록 형식(arm64_capture_rec.h)과 로더는 `vtx_in_class` 미보유(로더가 SPIR-V를 다시 반영하는지 미확인).
   - **저장공간(원장 외 검토 요청)**: GPT의 "macos_disk.img 128GiB 희소"는 docs/restore-architecture.md 7절의 **설계 기준값이며 해당 문서에 "디스크 생성은 아직 승인되지 않음"으로 적혀 있다**. 기기에 실제로 그 크기로 만들어졌다는 근거는 확인하지 못함(미검증). 앱 코드 기준 IPSW는 약 15.7 GiB(재다운로드 시 여유 공간 필요 약 17.4 GiB 표시). 현재 앱은 "이 앱 저장소의 여유 공간"을 표시하고(G7ExecActivity), 설치 쌍 실사용량 표시와 실패 쌍 삭제(G7Storage, 확인 후에만)는 있으나, IPSW 삭제 기능은 없다(G7Storage는 IPSW를 지우지 않음). 복원 완료 후 IPSW 없이 부팅·설치가 되는지는 의존 관계 확인 전이라 **삭제 기능은 만들지 않았고** 임의 삭제도 권하지 않는다. GPT가 제안한 50 GB 여유는 보수적 권장치이고 Henge 실측이 아니다. 설치 중 디스크 증가량 실시간 표시는 미구현.
   - CI: Henge 302124d(graphics, lagfx d25233a 핀) Android G7 lagfx APK run 47621030086 시작 확인. 결과·SHA-256은 확인 후 별도 기록.

309. **APK 302124d 빌드 결과(CI 사실만, 기기 검증 없음)**. graphics 브랜치 Henge 302124d / lagfx d25233a: Android G7 lagfx APK run 47621030086 success(apk, turnip, turnip-a8xx 잡 모두 success). app-g7start.apk sha256 2803ccd362ba41edfd1343a0e6c40b62a956a6d0184a78247f764fe1dcfae98d, versionCode 29315067(이전 fd256e5의 29311531보다 큼 = 덮어쓰기 설치 가능), 서명 인증서 SHA-256 eb9cad5ef0acd5789690b84a31ed8320623a655b9590cda143642901f0141fec(원장 285의 이전 빌드와 동일), artifact henge-g7-lagfx-test-apk id 15974944561(zip sha256 41df5d0ebb5a739d5b6864556a333532008b186d1c09a2f54edb27cbac37a08c). 포함: 형식 3/9 수정(이전), x86 draw 경로·번들의 vtx_in_class(신규), 인터넷(이전), Turnip(이전). Compute는 여전히 실험 옵션(체크 하나로 COMPUTE+COMPUTE_TEX). 이 APK에서 새로 달라지는 기기 동작은 x86 draw 경로에서 정점 입력 클래스가 적용되는 것뿐이며, 그 효과는 기기에서 확인되지 않았다. 같은 Henge 커밋의 IPA 빌드 결과는 확인하지 않았다.

310. **시험 코드 스택 초과 쓰기 수정(lagfx 3386999, 시험만 변경)**. 외부 검토가 지적한 `tests/vertex-input-unknown-fmt-unit.c`의 합성 SPIR-V 버퍼 `uint32_t m[64]`에 실제로 76 word를 기록하고 있었다(헤더 5 + 타입 23 + 입력 변수 4개 × 12 = 76). 원인은 내가 8633456에서 추가한 시험 코드이며 제품 코드가 아니다. **ASan으로 재현**: 수정 전 시험을 `-fsanitize=address,undefined`로 빌드하면 `stack-buffer-overflow ... vertex-input-unknown-fmt-unit.c:96`. 수정: 버퍼 128 word, 경계 검사된 쓰기 매크로(넘치면 쓰지 않고 개수만 센다) + "합성 SPIR-V가 버퍼에 들어간다" 검사, 넘치면 리플렉션을 부르지 않음. 수정 후 같은 ASan/UBSan 빌드에서 PASS(오류 없음). 같은 패턴을 찾아 `spv-msfetch-unit`도 ASan으로 돌렸고 이상 없음. 전체 호스트 시험 274 OK / 0 fail / 3 skip. 의미: 이 초과 쓰기는 시험 프로세스의 스택에서만 일어났고 APK에는 들어가지 않는다(시험 코드). 다만 그 시험이 이전에 통과로 보고된 결과(원장 305의 형식 3 검증)는 정의되지 않은 동작 위에서 얻은 것이었으므로, 지금의 ASan-clean PASS가 그 검증을 유효하게 다시 확인한 것이다. 이번 수정은 기기 동작을 바꾸지 않아 새 APK는 만들지 않았다(APK는 여전히 302124d).
   - **외부 검토 평가 정정(관리)**: 검토는 "x86 draw 경로 수정은 ARM64 실행 경로의 개선이 아니다"라고 평가했다. 맞다: 302124d의 제품 코드 변경은 x86 draw 경로와 번들 직렬화이며, 기기(ARM64)에서 달라지는 것은 없을 수 있다. 화면 깨짐을 고친 버전으로 분류하지 않는다.
   - **USCALED 정점 형식 지원 검사: 착수 전 확인한 사실**: 형식 선택 지점(pipeline_build.c, `vin_adapt_class` 호출부)에는 VkPhysicalDevice 핸들이 없어 `vkGetPhysicalDeviceFormatProperties`를 부르려면 `lagfx_pipeline_vertex_input_ex`까지 장치 정보 전달이 필요하다. 대체 경로(UINT 입력 + 셰이더 float 변환 등)는 SPIR-V 재작성이 필요한 별도 작업이다. 이번에는 구현하지 않았다.
   - **저장공간(GPT 정정 수용)**: 설치 디스크의 실제 논리 크기와 점유량 표시, COW 복제·저장공간 개선의 우선순위를 P3→P1로 올린다(Tab S8 저장공간). IPSW 삭제는 의존 관계 확인 전까지 구현하지 않는다.

311. **정점 형식 지원 검사 구현(lagfx b7db00a, 호스트 시험) + Dynamic/Legacy·GEP·-13 현황 조사(코드 변경 없음)**.
   - **구현**: 새 모듈 `src/vulkan/vtx_caps.[ch]`. 장치 생성 시(instance.c) Metal→Vulkan 표와 클래스 보정이 만들 수 있는 11개 정점 형식(R32/R32G32/R32G32B32/R32G32B32A32 SFLOAT, R32G32 UINT, R16G16B16A16 SFLOAT, R16 SNORM, R8G8B8A8/B8G8R8A8 UNORM, R8G8B8A8 UINT/USCALED)의 `VERTEX_BUFFER_BIT` 지원을 한 번 조사해 저장(원자 변수, 파이프라인 빌드마다 Vulkan을 부르지 않음)하고 기기 로그에 `vtxfmt: unsupported=[...]` 한 줄(미지원이 있으면 WARN)을 남긴다. `lagfx_pipeline_vertex_input_ex`는 선택된 VkFormat을 장치가 못 읽으면 `LAGFX_VIN_FMT_UNSUPPORTED`로 **그 파이프라인만 명시적으로 거부**한다(이전에는 드라이버에 그대로 넘겨 -13이나 정의되지 않은 동작이 될 수 있었음). 조사가 안 된 상태(장치 없는 시험)는 이전과 같이 전부 허용. 시험 6건 추가(미조사/지원/미지원 거부/uint 입력은 UINT 유지/로그 줄/초기화), 전체 274 OK / 0 fail / 3 skip, 해당 시험 ASan/UBSan 통과.
   - **이것은 검출이다, 대체 경로가 아니다**: USCALED 미지원 기기에서는 float 입력에 UChar4를 쓰는 파이프라인이 이제 명시적 거부(draw 생략)가 될 뿐 화면이 맞아지는 것은 아니다. 의미를 보존하는 대체(UINT 유지 + 셰이더 입력을 uvec4로 선언하고 OpConvertUToF 삽입, 또는 정점 버퍼 float 변환)는 **미구현**이며 P0로 남는다. 어느 기기가 USCALED를 거부하는지는 기기 로그의 `vtxfmt:` 줄이 나와야 안다(미검증). 지원 캐시 구조는 다른 정점 형식 호환에도 쓸 수 있게 11개 목록 방식으로 둠.
   - **조사: Dynamic/Legacy**: 선택은 장치당 한 번(render_pass.c 44~56행: FORCE_LEGACY, 로컬 리드 없으면 자동 Legacy, 그 외 Dynamic). **이미 있는 시험**: `vulkan-render-desc-unit`이 삼각형을 dynamic / 강제 legacy / dynamicRendering 마스킹 장치로 그려 픽셀 해시가 같음을 검사, `arm64-exec-run-unit` 렌더 시험 전체를 FORCE_LEGACY+검증으로 재실행, 폴백 파이프라인 픽셀 동일 시험. 즉 평범한 draw는 새 시험이 필요 없다. **공백(추정)**: framebuffer-fetch(입력 어태치먼트) 경로의 두 방식 픽셀 비교는 없다. 이 실행 환경은 lavapipe라 Adreno의 두 방식 출력 차이(실제 쟁점)를 재현하지 못한다. Adreno 740 legacy 경로는 코드 주석상 기기 미검증.
   - **조사: GEP/opaque-pointer**: GEP 변환은 `emit_inst_gep`(translate_function.c:6826). 기본 포인터 불명이면 결과를 미바인딩으로 두고, i64 인덱스 좁힘 거부, threadgroup 접근 타입 불일치 거부가 있다. 그러나 "opaque `ptr` + 구조체 버퍼 인자"를 감지해 오류를 내는 가드는 없다(원장 2373행이 직접 "조용히 잘못된 코드를 만들 수 있음(미수정)"으로 기록). 가드 위치는 `emit_inst_gep`일 가능성이 크나(추정) arg_arrayed/is_struct_buf 분류는 정밀하게 확인하지 못했다. 미구현 P0.
   - **조사: 거대 셰이더 -13**: 진단 도구는 이미 있다(LAGFX_PIPEFAIL_BUNDLE_DIR 번들, tools/replay-pipefail-validate.sh로 lavapipe 검증 재생, LAGFX_PIPELINE_MATRIX 변형 M0~M21). 문서상 기기 번들 8개는 lavapipe에서는 깨끗했고 기기에서는 -13이었으므로 lavapipe 재생은 Adreno 원인을 말해주지 않는다. 거대 fs 번들이 로컬에 없다(기기에서 받아야 함). 가장 싼 호스트 실험: 번들의 fs.spv에 spirv-val(vulkan1.1)과 capability/확장 목록 대조, id bound·크기 한계 확인. Y700의 작은 fs도 -13이고 Float16/Int8/StorageBuffer8·16BitAccess를 선언한다는 점이 capability 불일치를 시사하나 **원인 미확정**.
   - 하위 에이전트: 이번 호출에서 읽기 전용 조사 1개(위 3건)와 저장공간 구현 1개를 사용. 저장공간 구현의 결과는 완료 후 별도 기록.

312. **저장공간 실측 표시 구현(Henge 7e0a49e / graphics 4feb6cc, JVM 시험) + APK 9b96b4b CI 사실**. 하위 에이전트가 구현하고 내가 diff를 검토한 뒤 통합. `G7Storage`에 순수 함수 추가: `diskUsage`(IPSW, macos_disk.img, macos_aux.img, 복제본 clone-NNN별 disk/aux/COW의 **논리 크기(File.length)와 실제 할당(앱의 기존 SIZER = Os.stat st_blocks*512)**을 행별로 반환, 없는 파일은 exists=false, 심볼릭 링크는 따라가지 않고 0, 측정 실패는 -1로 "측정 불가"(0으로 표시하지 않음), 할당<논리면 희소 파일 표시), `usageSummary`(한국어 요약+기기 여유 공간), `lowSpaceWarning(필요, 여유)`. 연결: 저장공간 정보 화면에 요약 한 덩어리 추가(읽기 전용), IPSW 다시 받기의 여유 공간 비교에 경고 함수 사용. **삭제·이동 코드는 추가하지 않았고** `check-g7exec-launcher-source.sh`(삭제/이동 금지 규칙)가 통과. JVM 시험 `G7DiskUsageTest` 15건 통과(희소 256 MiB 논리/4 KiB 할당, 일반, 없음, 링크, 복제본·COW, 측정 실패, 요약, 경고); 기존 launcher 시험 스크립트 전체 PASS 1295 / FAIL 0(에이전트 보고, 종료 코드는 파이프로 잃었고 로그로 판단). **미검증**: 실제 앱 저장소(F2FS 등)에서 st_blocks 동작, 화면 모양, 수 GB 이미지. 설치 중 증가량 실시간 표시와 복제본·COW 개선 자체는 **미구현**이며 IPSW 삭제는 만들지 않았다.
   - **APK(그래픽 브랜치 9b96b4b, lagfx b7db00a)**: Android G7 lagfx APK run 47624263209 success(apk, turnip, turnip-a8xx 모두 success; 로그의 FAIL 문구는 명령문/PASS 항목 이름으로 확인, 실제 실패 없음). app-g7start.apk sha256 cf7a69f0ef4704e8c5655bc2a9f4236377f66334b9fedfefb42f22c11f6b961e, versionCode 29317408(이전 29315067보다 큼), 서명 인증서 SHA-256 eb9cad5e…1fec(이전과 동일), artifact henge-g7-lagfx-test-apk id 15976874849(zip sha256 354d221150b7754911a21c3fdd0bb2f0b2658ce298a52068bfae2718bded5fd8). 302124d 대비 새로 들어간 것: (1) 정점 형식 지원 검사(원장 311, 기기 로그에 `vtxfmt:` 줄) (2) 저장공간 실측 요약. 둘 다 기기 검증 없음. Compute는 여전히 실험 옵션.
   - 브랜치: 저장공간 변경은 integ-apk(7e0a49e)에서 graphics(4feb6cc)로 cherry-pick했다. 두 브랜치의 통합 정책은 여전히 미결정.

313. **정점 형식 대체 경로(USCALED) 구현 + 기기별 지원 + opaque 포인터 GEP 수정 (lagfx 96d64da, 0090563)**
   - **구현(호스트 시험 포함)**: (1) 정점 형식 지원 검사를 전역이 아닌 **기기별**(`vtx_fmt_mask/valid`, `lagfx_vk_state`와 파이프라인 desc, 번들 필드·해시·pr_key 포함)로 바꿨고, 목록에 없는 형식은 자동 허용하지 않고 거부한다. 로그 `vtxfmt[기기명]: …`. (2) UChar4를 float 입력이 읽을 때 R8G8B8A8_USCALED가 없으면 UINT를 유지하고 정점 SPIR-V를 다시 써서 `OpLoad uvec4 + OpConvertUToF`로 바꾸는 **실제 대체 경로**(`lagfx_spv_variant_float_inputs_as_uint`, 안전하지 않은 사용은 포기하고 PROTOCOL 오류). 호스트(lavapipe)에서 native = fallback = CPU 기준값 일치, spirv-val 통과. x86 draw 경로는 정점 SPIR-V가 없어 대체 불가라 명시적으로 거부. 기존 quarantine 파일은 desc 해시가 바뀌어 다시 학습해야 한다. (3) **GEP/opaque 포인터**: 구조체 버퍼 인자가 opaque 포인터(LLVM≥15)면 Block이 선언되지 않고 조용히 사라지던 미스컴파일을 재현(`air_gep_int_nest_opaque` 신규 고정물)하고, 본문 접근(GEP source type)에서 구조체 pointee를 추론하도록 수정(0090563). 호스트 시험: 전체 275 OK / 0 FAIL / 3 SKIP, `air-gep-int-lavapipe-unit` 7건 통과(opaque 포함).
   - **미검증/미구현**: USCALED 대체 경로의 Adreno 실기기 동작, capture/Replay의 `vtx_in_class` 보존, 프레임버퍼 fetch의 Dynamic/Legacy 픽셀 비교, GPU 기능 조사표 도구, Turnip(Tab S8/Y700 일반, S26 A8xx DEVICE_LOST), 거대 셰이더 -13 원인은 그대로다.
   - **APK(그래픽 브랜치)**: 4827de3(lagfx 96d64da)의 Android G7 lagfx APK run 47629070263은 확인 시점에 진행 중(성공 아님·미확인); 같은 커밋의 Build Henge IPA run 47629070296만 success이며 이는 APK가 아니다. 11663ed(lagfx 0090563) CI는 run 47629461655/47629461649 진행 중이며 완료 후 SHA-256·versionCode는 다음 원장에서 확인한다. 기기 검증 없음.

314. **정점 형식 전체 표 + 부호 있는 대체 변환 + capture/Replay 마스크 (lagfx 9c0323d, 444bba7, 31082b9) / APK 7d79b90**
   - **APK 11663ed 확인(원장 313의 미확인 항목)**: Android G7 lagfx APK run 47629461649 success. app-g7start.apk sha256 7d0b0423edbb4df61aed2af52b766450bd071b374fd6b9eab3c183a2ff567253, versionCode 29321087, 서명 인증서 SHA-256 eb9cad5e…1fec(이전과 동일), artifact id 15978668835, lagfx 0090563. 4827de3의 APK run 47629070263도 success. 기기 검증 없음.
   - **구현(제품 코드)**: (1) Metal 정점 형식 표를 개별 오류 대응에서 **전체 공개 형식**으로 확장: 1–42, 45–53 = 51종(무효 0/43/44, 공유 지수형 54 FloatRG11B10·55 FloatRGB9E5는 명시적 거부). (2) 기기 지원 검사 목록을 11종 → 63개 Vulkan 형식(SCALED 변형 포함)으로 확대, 마스크를 64비트로(`lagfx_vk_state`, 파이프라인 desc 2워드, 번들 `vtx_fmt_mask_hi` 필드, pr_key). (3) float 입력이 정수 속성을 읽을 때: 기기에 SCALED 형식이 있으면 사용, 없거나 존재하지 않으면(32비트·3성분) 정수 형식 유지 + 정점 SPIR-V에서 부호 없음 OpConvertUToF / 부호 있음 OpConvertSToF 변환(`lagfx_spv_variant_float_inputs_as_int`), 셰이더가 없는 x86 경로는 명시적으로 거부. (4) capture: draw 줄에 `vtx_cls=`, `vtx_fmt=<마스크>,<valid>` 기록, 로더는 없는 키를 class 0/미탐지로 처리(구 캡처 호환). (5) Replay: 기본은 **재생 기기의 마스크 채택**(`lagfx_vk_adopt_vtxcaps`), `LAGFX_REPLAY_VTXFMT=original`이면 캡처 당시 마스크 유지.
   - **호스트 시험**: 전체 276 OK / 0 FAIL / 3 SKIP. 신규 `vertex-format-table-unit`(51종 대응·거부·중복 없음·SCALED 대응·정수 입력 분기), 부호 있음/없음 혼합 재작성 + spirv-val, UShort2Normalized lavapipe 출력 케이스 추가, capture 왕복(class·마스크), Replay 마스크 채택/original. 구 시험 3개(metal-format-map, vertex-format-output, unknown-fmt)의 "미등록 형식" 기대값은 **의도적으로 갱신**했다(이제 처리하는 형식). ASan/UBSan 새 단위 시험 통과. lavapipe는 의미 검증이지 Adreno/Turnip 동작 증명이 아니다.
   - **문서**: `docs/gpu-feature-matrix.md`(lagfx 31082b9) — 영역별 구현/호스트/기기 열을 분리한 표. 정점 영역만 수치가 있고 Shader/Render/Texture 등은 "미조사"로 명시(실제 전수 조사는 아직 시작하지 않았다).
   - **APK(그래픽 브랜치 7d79b90, lagfx 31082b9)**: Android G7 lagfx APK run 47633793187. 첫 시도는 turnip 작업의 Mesa git clone 연결 끊김(RPC failed, curl 56)으로 실패, 코드 문제 아님 → 실패 작업만 재실행해 success. app-g7start.apk sha256 f72cf9bca3fe1cfd5e6fb4966f1880d083d0ea0e6422acd506b76a61f128dafc, versionCode 29324035, 서명 인증서 SHA-256 eb9cad5e…1fec(동일), artifact id 15981885645. **기기 검증 없음.**
   - **미실행**: GEP 수정 전후 실제 AIR 캡처 번역 비교(이 호스트에 캡처 AIR가 없음 — 기기 번들 필요), 프레임버퍼 fetch Dynamic/Legacy 픽셀 비교, GPU 기능 조사 도구, Turnip, 거대 셰이더 -13, Compute/Blit 동기화 확장, 저장공간 후속.

315. **긴급 UI 수정: 게스트 인터넷·정점 형식 9 표시 누락 + Compute 기본 ON (Henge 8aa5ff4, d3b4f8f; lagfx 31082b9 그대로)**
   - **원인(소스 확인)**: `G7ExecActivity.java`의 `gnc`(게스트 인터넷)·`f9c`(정점 형식 9)는 생성되고 `regroupBootDialog`의 그룹 배열에 넘겨졌지만 `box.addView()`가 없었다. 이 함수는 `box`의 자식만 재배치하므로 두 옵션은 화면에 나오지 않았다(7d79b90, S23 사진으로 확인). 이는 사용자 설정 문제가 아니었다. 생성된 체크박스 47개 전수 검사 결과 누락은 이 2개뿐.
   - **수정**: 게스트 인터넷을 기본 보이는 "화면·입력" 그룹에, 정점 형식 9를 "GPU 고급"에 표시. 게스트 인터넷은 마지막 선택을 기억(키 guest_net_v1, 기본 꺼짐). "시작 시 적용" 요약에 `게스트 인터넷 켜짐(NAT)/꺼짐`과 `Compute 켜짐/꺼짐`을 명시. 재발 방지: `tools/check-g7exec-launcher-source.sh`에 "shortBox로 만든 모든 체크박스는 box.addView 되어야 한다" 규칙 추가(수정 전 소스에서는 gnc·f9c로 FAIL, 수정 후 OK 확인). 초기화 버튼은 인터넷 꺼짐으로 돌아간다(기본값).
   - **Compute 기본 ON**: "GPU 실제 실행"이 켜져 있으면 Compute와 Compute Texture(LAGFX_ARM64_COMPUTE=1 + _TEX=1)를 기본 켬. 마지막 선택 기억(키 compute_v2, 기본 켜짐), 끄기는 진단용으로 유지, 초기화는 켬으로 복귀. Compute가 기본값이라는 이유로 "개발자 고급 모드"가 저절로 열리거나 숨은 항목 수에 잡히지 않게 처리. **한계(사실 그대로)**: Compute는 기기에서 Texture 포함으로 한 번도 실행·검증된 적이 없고 일부 레코드 배치는 가정값이다. 해석하지 못하는 레코드는 그 dispatch만 건너뛰는 기존 동작(skip 카운터·로그)을 쓴다. 기기 안정성과 화면 정확성은 미확인이므로, 이 기본값이 문제를 일으키면 개발자 고급 → GPU 고급에서 끌 수 있다.
   - **Render·Compute·Blit 통합 동기화 검증**: 이번에 새로 추가하지 않았다(기존 lavapipe 7개 순서 시험만 있음, Compute↔Blit·Render↔Blit·Exec 간·GPU↔게스트 CPU 가시성은 미구현).
   - **CI/APK**: 8aa5ff4(UI 수정만) run 47637852846 success. d3b4f8f(UI + Compute 기본 ON) run 47638540402 success(turnip, turnip-a8xx, apk 모두 success). app-g7start.apk sha256 ab1cc7764029a15f3c78003c6fc43db54902f34eb6ebeabb8548147f5d03dc40, versionCode 29327246, 서명 인증서 SHA-256 eb9cad5e…1fec(동일), artifact id 15983022069, lagfx 31082b9. 기기 검증 없음.
   - **integ-apk 브랜치**: 같은 누락(gnc)이 이 브랜치에도 있으나 f9c가 없어 cherry-pick이 충돌했고, 브랜치 통합 정책이 미결정이라 이번에는 그래픽 브랜치에서만 수정했다.
   - **정정**: 원장 314의 "기기 검증 없음"은 호스트가 기기 로그에 접근하지 못한다는 뜻이었다. GPT 검토는 S23에서 7d79b90 로그·화면(`vtxfmt` 로그 포함)을 확보했다고 하나, 그 자료는 이 호스트에 전달되지 않았다. 전달되면 분석해 갱신한다.

316. **프리셋이 인터넷 선택을 지우던 문제 수정 + 러너 선택 시험 + integ-apk 인터넷 UI 수정 (Henge 865a679, 9bb4be7)**
   - **발견(검토에서 지적, 소스 확인)**: 프리셋(일반 실행용·경량·화면·입력 시험용·GPU 진단용)이 `reset`을 호출해 모든 체크박스를 끄므로 사용자가 켠 게스트 인터넷도 꺼졌다. 수정: 프리셋은 인터넷 선택을 보존(`presetReset`), "기본값으로 되돌리기" 버튼만 끔. Compute는 reset으로 켬 복귀(기본 ON).
   - **러너 선택 검증**: 체크박스→환경변수·러너까지 검증하라는 요청에 따라 `G7CloneBoot.runnerName(tu, net)`을 추출하고 JVM 시험 5건 추가(기본/Turnip × 인터넷 4조합이 각각 libg7cloneboot[_tu|_net|_net_tu].so, 4개 이름이 서로 다름). 호스트 JVM 시험 전체 통과(종료 코드 0, FAIL 0). 체크박스가 실제 화면에서 눌려 `guestNet`에 닿는 경로와 기기에서의 NAT 동작은 호스트에서 검증할 수 없다(미검증).
   - **integ-apk(9bb4be7)**: gnc 누락 동일하여 표시·기억·요약·프리셋 보존·CI 규칙을 같은 방식으로 수정(f9c·Compute 변경은 이 브랜치에 없음). 브랜치 통합 자체는 아직 하지 않았다. 이 브랜치의 "Android engine build" 워크플로는 이번 변경 이전 커밋들(be05dd8, 58aee94, 34b0cd0, 7e0a49e)에서도 이미 실패하던 것(로그: runner_vm_core.c·"G7 execution launcher … named outside the g7exec source set" 소스 규칙)으로, 이번 수정이 만든 실패가 아니다. 원인 조사·수정은 하지 않았다. 같은 커밋의 APK(47640779516)와 IPA는 success.
   - **APK(그래픽 브랜치 865a679, lagfx 31082b9)**: run 47640760219 success. app-g7start.apk sha256 681967a1d123a371caa3fcd26a46ef50c60be07f04e1c0d6d2a5e283b3f1641b, versionCode 29328743, 서명 인증서 SHA-256 eb9cad5e…1fec(동일), artifact id 15984251318. d3b4f8f 대비 변경은 프리셋의 인터넷 보존뿐(제품 로직은 같음). 기기 검증 없음.
317. **S23 macOS 설치 화면 진입 기록 + 설치용 프리셋 + 엔진 빌드 실패 원인 수정 + 브랜치 통합 후보 + 하위 에이전트 병행 착수 (Henge 3acc196, fa36359, 2c01819)**
   - **S23 기록(사용자 보고, 사진을 GPT가 판독한 내용을 전달받음; 사진 원본·로그는 내가 받지 못함)**: Recovery 부팅, 인터넷 단계 통과, Macintosh HD 인식, 설치 진행 막대(2시간 이상 남음 표시). 따라서 기본 인터넷 시험은 다시 요청하지 않는다. DHCP/DNS/HTTPS 개별 결과와 실제 트래픽은 확인되지 않았다(미검증).
   - **설치용 프리셋(3acc196, graphics)**: 게스트 인터넷 ON, GPU 실제 실행 ON, Compute ON(+Compute Texture), 실행 시간 제한 없음, 10 fps, 진단/캡처 OFF. Vulkan 드라이버·RAM·JIT·복제본·사용자 선택은 건드리지 않음. 설치 중인 사용자에게 APK 갱신이나 복제본 재생성을 요청하지 않는다. APK 빌드 run 47642753433 success(기기 검증 없음).
   - **엔진 빌드 실패 원인 두 가지(수정 fa36359, 규칙은 삭제·완화하지 않음)**:
     1. `check-no-test-flags.sh`: 저장소 크기 시험 `tests/java/G7DiskUsageTest.java`(7e0a49e)가 g7exec 이름을 쓰는데 허용 목록에 없었음 → 파일 1개를 허용 목록에 등록.
     2. `check-runner-vm-safe.sh`: 네트워크 변형의 `hv_runner_allow_guest_net`(`#ifdef HV_GUEST_NET`, be05dd8)의 `no_net = 0` 줄을 "다른 곳의 안전 필드 대입"으로 판정 → 그 한 줄을 정확한 문자열·정확히 1회·`#ifdef HV_GUEST_NET` 바로 안·기본 러너 소스와 바이너리에 부재, 네 조건으로 고정. 동시에 기존의 부분 문자열 허용(허용 줄 뒤에 `c->no_net = 0;`을 덧붙여도 통과)을 줄 전체 일치로 강화. 음성 시험 4건(같은 줄 덧붙임, 별도 대입, #ifdef 제거, 기본 러너가 함수 언급)은 모두 FAIL로 잡히고 정상 소스는 통과.
     - CI(run 47642910147): android-ndk(이전 실패 지점) success, lagfx-host-tests success, linux-arm64 작성 시점에 진행 중.
   - **브랜치 비교**: 병합 기준 83ec5a1 이후 integ-apk 19커밋, graphics 13커밋. 양쪽이 건드린 파일은 6개이고 충돌은 `G7ExecActivity.java`, `check-g7exec-launcher-source.sh` 2개(integ-apk는 인터넷 체크박스만, graphics는 인터넷+형식9+Compute 기본+프리셋). 통합 후보 `research/g7-unified`(2c01819)에서 graphics 쪽으로 해결, integ-apk에만 있던 줄은 모두 상위 판으로 대체된 것임을 줄 비교로 확인. 원본 두 브랜치는 그대로 둠. 호스트 소스 검사 2건과 JVM 시험 통과. 통합 정책 결정은 아직 사용자 몫.
   - **병행 개발 착수**: 하위 에이전트 4개(A2 Shader, A4 Texture, A5 Sampler, A7 Blit/동기화)를 독립 워크트리(/home/claude/wt/*)와 로컬 브랜치 agent/*에서 실행. 디스크 여유 약 500MB라 에이전트별 빌드 디렉터리는 만들 수 없어 공유 정적 라이브러리에 변경 파일만 먼저 링크하는 단일 시험 방식 사용. 푸시 권한 없음(총괄이 검토 후 통합). 결과는 도착 후 별도 항목에 기록.
   - **Texture 현황(코드 확인)**: 색상 형식 대부분 매핑됨. Stencil8(253), Depth24Unorm_Stencil8(255), Depth32Float_Stencil8(260), 16비트 패킹(40~43), 압축 형식은 BGRA8로 조용히 대체되는 결함 → A4 담당.
318. **하위 에이전트 4개 병행 개발 결과와 통합 (lagfx 51530ab → 7ee5391, Henge f7769ab)**
   - **운영**: A2 Shader, A4 Texture, A5 Sampler, A7 Blit/동기화를 독립 워크트리·로컬 브랜치(agent/*)에서 병행 실행. 디스크 여유 약 500MB로 에이전트별 builddir은 불가해 공유 정적 라이브러리에 변경 파일만 먼저 링크하는 단일 시험 방식. 푸시는 총괄(나)만. 에이전트 보고에는 총괄이 검증하지 않은 주장이 있어 전체 meson 시험으로 다시 확인함.
   - **A4 Texture (d700e07, 94b5cca)**: Metal 픽셀 형식 표 138값 중 126개를 Vulkan 형식에 매핑(색상, 16비트 패킹, BC, ETC2/EAC, ASTC 전 블록, 4:2:2, 깊이/스텐실 7종), 기기별 지원 탐지, 대체 규칙(D24S8→D32S8 등), 블록/aspect/크기 도우미. BGRA8 조용한 대체 제거(알 수 없는 값은 UNDEFINED+로그, iosurface 생성은 거부). 미지원 12값(PVRTC 160~167, XR 552~555: iOS 전용). 소프트웨어 BC/ETC2/ASTC 해독, 16비트 패킹 재배열, 4:2:2 샘플링 변환은 미구현. 시험 pixel-format-table-unit 2616건(lavapipe), 표의 값은 에이전트가 기억한 Metal enum과 Vulkan 헤더 기준이라 Apple 공식 자료와 대조되지 않음. 주의: arm64_resources.c의 자체 표(k_fmt/k_dfmt)는 아직 새 표를 쓰지 않음.
   - **A5 Sampler (0f7bbba)**: 설명자 필드 35행 중 33개 구현(20 정확, 13 열화/표시), 2개는 해당 없음. 열화는 12가지 사유로 계수·로그(MirrorClamp 확장 없음→MirroredRepeat, ClampToZero→투명 검정 border 등). 시험 1013건. 한계: 실행 중 샘플러 디코드(arm64_sampler.c)와 constexpr 경로는 아직 새 매핑을 쓰지 않음(상태 워드 배치가 INFER).
   - **A7 Blit (24c771f, 0e5fb38)**: 태그 300~323 24개 조사: 기존 연결 6, 힌트/동기 계수 10, 캡처 필요 5(304,307,318,320,321: 배치 지어내지 않음), 간접 명령 버퍼 3. 새 Vulkan 기록기(버퍼↔이미지, 이미지 복사, 채우기, resolve, 밉 3D, synchronize)와 Render/Compute/Blit/Host 동기화 계획기·문서를 추가했으나 **실행 경로(디스패처)에는 연결하지 않았다. 런타임 동작은 변하지 않음**. 시험 108+162건(검증 레이어 오류 0).
   - **A2 Shader (5d11b1a…0c26f22)**: 탐침 939개(22개 계열) 중 889 구현(473은 호스트 LLVM 결과와 픽셀 비교, 416은 spirv-val과 실행만), 누락 34, 차단 16(simd_ballot 계열, float atomic 등: 캡처/장치 기능 필요). 실제 번역기 결함 수정: i1 확장/절단, fcmp ord/uno, sitofp i1, insertvalue 일반화, 정수 벡터 셔플, LLVM atomic 명령이 조용히 버려지던 문제, 다수 llvm.* intrinsic 누락. 문서 docs/air-translation-matrix.md.
   - **통합 중 발견·수정(에이전트가 놓친 것)**: 병합 후 전체 시험에서 5건 실패(에이전트는 "기준선에서도 실패"라고 보고했으나 병합 전 전체 시험은 0 실패였음). 원인 분류: (1) **A2의 실제 회귀**: 64비트 insert_bits에서 bits==64일 때 `1<<64`(정의되지 않은 시프트)로 마스크가 0이 되어 4225픽셀 중 1픽셀이 CPU 기준과 다름 → 변환을 수정(bits==64면 전체 1 마스크 선택), 시험은 바꾸지 않고 통과. (2) 옛 단언이 "미지원이라 거부"를 확인하던 것이 A2의 구현으로 바뀐 3건: llvm.sin(이제 구현) → 아직 미구현인 llvm.is.fpclass 입력으로 교체하고 sin은 "번역됨" 단언 추가, air.simd_sum(이제 구현) → 아직 거부되는 simd_ballot 입력으로 교체, 64비트 bitfield의 BitField opcode 개수(시프트 방식이라 0개) 기대 갱신. 거부 시험의 취지는 유지.
   - **결과**: lagfx 전체 시험 282 OK / 0 FAIL / 3 SKIP(이전 276). Henge는 research/g7-unified에서 lagfx 7ee5391 고정, APK 빌드 f7769ab. 이전 통합 APK(lagfx ac74735): run 47645822376 success, apk_sha256 210a3d53487565b8f879e142febd4cd558e3a653ae828ce91f42afef32f5d268, versionCode 29332142, 서명 인증서 SHA-256 eb9cad5e…1fec(동일), artifact id 15986840479(이 APK는 A2 반영 전).
   - **미검증**: 모든 결과는 호스트(lavapipe)이며 실제 Adreno/Turnip 검증 없음. 새 형식·Sampler·Blit·Shader 기능이 실제 게스트 명령 경로에서 쓰이는지는 연결되지 않은 부분이 있어(Blit 기록기, arm64 sampler/texture 표) 기기 효과가 아직 없다.
319. **Tab S8 붉은 창 테두리: Turnip 한정 아님(기본 Qualcomm 드라이버에서도 발생) — 조사 등록 (사진 원본은 받지 못함, GPT 판독 전달)**
   - **현상(사용자 보고)**: macOS 언어 선택 화면에서 글자(한글/영문/한자/일본어)·마우스 커서·파란 선택 영역은 정상, 창 외곽 테두리만 붉음. 게시 약 63 FPS. 전체 화면 RGB/BGR 반전이 아니라 특정 영역만의 문제.
   - **코드로 확인한 것**: (1) 단일 채널 A8(pixel 1)은 샘플링 뷰가 (0,0,0,R)로 구성되어 Metal 의미와 일치(arm64_resources.c 2160/2243행). R8/RG8은 기본 뷰로 (r,0,0,1)/(r,g,0,1)이며 Metal과 같음. 따라서 단일 채널 마스크가 붉게 샘플링되는 경로는 이 뷰 구성에서는 발견되지 않음. (2) 정점 형식 9(UChar4Normalized)는 B8G8R8A8로 보정되어 R↔B가 바뀜(환경변수 LAGFX_VERTEX_FMT9=rgba로 해제, 앱 옵션 "정점 형식 9를 Metal 순서(RGBA)로"). 파란색→붉은색 R↔B 교환과 증상이 일치하는 후보이지만 확정 근거는 없음. (3) 이 증상에 대한 이전 조사 기록은 원장에 없음(새 결함).
   - **미확정**: 오류 발생 단계(정점 색, 블렌드/알파, Framebuffer Fetch, Legacy Render Pass, 텍스처 형식·스위즐, Compute 출력, write-back/PVG/표시) 어느 것인지. 단계별 동일 프레임 비교 자료(캡처 또는 로그)가 없다.
   - **구별 시험(사용자 몫, 같은 APK로 4회, 다른 설정 고정)**: 현재 / 정점 형식 9 RGBA / Compute OFF / RGBA+Compute OFF. 결과별 해석: 시험 1에서 사라지면 정점 형식 9 보정이 원인 후보 확정 단계로 진행, 시험 2에서만 사라지면 Compute 출력, 모두 그대로면 정점 색이 아닌 블렌드·텍스처·표시 단계. 임시로 붉은색을 다른 색으로 바꾸는 보정은 넣지 않는다.
   - **주의**: 최신 통합 APK(f7769ab)에는 아직 기기에서 확인되지 않은 lagfx 변경(Texture 형식 표, Sampler 매핑, Shader 변환 대량 추가)이 들어 있어, 붉은 테두리 비교는 사용자가 이미 시험한 APK로 먼저 하고 새 APK는 별도 비교로 한다.
320. **ledger 317~319 외부 검토 수용: 기준 브랜치 결정, 보고 기준 정정, 2라운드 에이전트 착수**
   - **수용한 정책**: `research/g7-unified`를 통합 개발·APK 배포 기준으로 쓴다. graphics, integ-apk는 이력 보존용으로 두고 같은 기능을 양쪽에 반복 적용하지 않는다(삭제하지 않음). 푸시는 총괄만, 하위 에이전트는 로컬 커밋.
   - **보고 기준 정정(검토 지적 수용)**: 구현 수량(Texture 126/138, Sampler 33/35, Shader 889/939, Vertex 51/53)은 "조사 대상 대비 매핑·구현"이며 **ARM64 실행 경로 연결률도 기기 정상 출력률도 아니다**. 이번 라운드까지의 실행 경로 연결 상태: Texture 표=미연결(arm64_resources.c는 자체 표 사용), Sampler=미연결(arm64_sampler.c, constexpr), Blit 기록기·동기화 계획기=미연결. Shader 939는 기준값 대조 473 / 실행·검증만 416 / 미구현 34 / 차단 16이며, 889는 이번 신규가 아니라 기존 구현을 포함한 전체 수치다(이번 라운드 신규 분리 집계는 A2 보고에서 받는다). Sampler 33개 중 정확 20 / 근사(열화) 13.
   - **사진에 대한 정정**: 검토문은 사용자가 Tab S8 사진을 이미 제공했다고 했으나, 나는 그 사진 파일을 받지 못했다(GPT 판독문만 전달됨). 에이전트에게는 판독문 기반 증상 설명을 줬다. 사진 원본 전달이 필요하면 사용자 첨부로 받아야 한다.
   - **사용자 시험 절차 조정(수용)**: 4회 동시 요구 대신 "정점 형식 9 RGBA" 1회를 먼저, 결과에 따라 Compute 비교. 사용자 시험을 기다리는 동안 코드 조사는 병행.
   - **저장공간**: 제가 만든 임시 파일(`/tmp/auxt*` 시험용 복제본 모형 11개, 약 1.4GB, 오늘 제 Java 시험이 생성, 열린 프로세스 없음)과 병합 완료된 에이전트 워크트리 4개(커밋은 agent/* 브랜치에 보존)를 정리해 여유 약 460MB→1.9GB. 사용자 캡처·원본 소스·이전 세션의 /home/claude/lagfx-w* 워크트리는 건드리지 않음(소유 불명이라 삭제하지 않음, 정리 여부는 사용자 확인 필요).
   - **2라운드 착수(에이전트 5)**: A4 Texture 표를 arm64_resources.c에 연결(+이전 형식 동일성 시험), A5 Sampler 확정 필드만 arm64_sampler.c에 연결(INFER 필드는 추정하지 않음), A7 Blit 기록기를 디스패처 300/301/302/303/306/319에 연결(+동기화 계획기는 `LAGFX_SYNC_PLANNER=1`일 때만, 기본은 기존 보수적 배리어), A2 미구현 34개와 기준값 없는 416개의 대조 보강+거대 셰이더 -13 코드 분석, 감사 에이전트(A1/A3/A9)가 붉은 테두리 후보 경로 7개 추적. 결과는 도착 후 전체 meson 시험으로 독립 검증한 뒤 별도 항목에 기록.
321. **2라운드 통합(lagfx 810bbea)·Tab S8 기기 로그 분석·성능 조사 접수**
   - **2라운드 병합(호스트 시험만)**: A4 Texture 표를 ARM64 실행 경로(`lagfx_a64_res_texfmt`)에 연결, A5 Sampler 확정 필드를 `arm64_sampler.c`에 연결(+장치 한계 반영 `lagfx_sampler_cache_init_caps`, 호출부 3곳), 감사 에이전트의 `g7-pipe-color` 로그, A7 Blit 기록기(태그 300·301·302·303·306·319)를 디스패처에 연결하고 `LAGFX_SYNC_PLANNER`(기본 꺼짐) 추가. 병합 후 전체 시험 286 OK / 0 FAIL / 3 SKIP.
   - **통합 중 직접 수정**: (1) BC1이 생성 가능해져 `arm64-pipe-unit`의 "미지원 형식" 사례가 어긋남 → 영구 미지원 형식(160)으로 교체하고 기대값 갱신(의도 유지). (2) A4의 `box_ok`와 A7의 제거가 충돌 → 호출처가 모두 기록기로 이동했으므로 제거. (3) 병합 시험이 잡은 불일치: Blit 기록기가 ASTC HDR(1000066000~13)을 몰라 거부 → 형식 표에 추가.
   - **A7 결과 구분**: 연결됨(호스트 동등성 시험 8573건 통과, 기존 코드와 바이트 비교) = 300/302/303/301/306/319. 동작 변경(기존에는 거부) = 단일 면 깊이/스텐실 300, 복사 호환 형식 303(호스트 전용). 미연결 = 304·307·318·320·321·305·312·313(캡처 필요). 플래너는 **기기 검증 전 기본값 변경 금지**(lavapipe는 타일/비순차 GPU 위험을 재현 못 함). 에이전트가 공통 버그 발견: 행/이미지 피치 2^31 이상이 잘못된 Vulkan으로 기록됨 → 거부로 수정.
   - **Tab S8 기기 로그(Henge 3acc196/lagfx 31082b9)**: 큰 조각 셰이더(304,584바이트, A2Xghfc)가 Adreno 730에서 VK_ERROR_UNKNOWN(-13)으로 생성 실패 → 해당 그리기 189건이 건너뛰어짐(전체 45,396 중). 작은 정점 셰이더 6개는 변형 4(미사용 입력 제거)로 구제됨. 붉은 테두리의 원인으로 가장 유력하나 **미확정**(Turnip 비교 로그 필요). 정점 형식 9 RGBA 시험은 그대로 1회 먼저 요청.
   - **성능 조사(A10, docs/research/perf-survey.md)**: 소스 목록(블록 체이닝·TLB·AES/SHA/CRC 직통·2 vCPU 고정·`dev_mu` 단일 잠금·virtio-blk 4 작업자)과 로그 실측. 주의: 해당 로그는 **설치가 아니라 복구 환경 부팅**이며 680초에서 끊김, 디스크·네트워크·암호 수치는 설치 시간을 대표하지 않음. 실측: JIT 256MiB 전체 비우기 8회(비우기 비용 합 8ms, 재번역 3.67s/1360 vCPU-s) → JIT는 이 구간 병목 아님; 장치 잠금 대기 10초당 34ms → 8.7~8.9s로 증가(t≥210s); GPU 보류 중 drain 52%, 그 안의 게스트 메모리 write-back(`f_wb`) 2.9s/10s, 창당 3.6GB(1.23GB/s); 게시 fps 60 사용(프리셋은 fps 미설정); RSS 최대 2,496MiB, swap 869MiB. 게시 fps 제한은 펌프만 제한하며 게스트 CPU/GPU 실행·write-back은 제한하지 않음. 후보 순위: dev_mu 내부 작업 축소, write-back 비용 절감(지연 모드 A/B 즉시 가능), 설치용 10~15fps, 라이브러리 로그 info, 메모리 압력. 추정치는 측정으로 보고하지 않음. 설치 중인 S23에는 APK 변경·중단 없음.
   - **미검증/미완료**: 위 모두 호스트 시험. A2 2라운드(누락 34개, 416개 오라클, 거대 셰이더) 진행 중.
322. **외부 검토(Tab S8 성능 분석, S23 교차 분석) 대조·수용, 3라운드 착수, 통합 APK(lagfx 810bbea)**
   - **APK**: Henge 1d4b667 / lagfx 810bbea, Actions run 47651413062 success. apk_sha256 fb8955b2b5c7587674d06d8326e870f5a7526fdc2a5a71d6d188597288d577a3, versionCode 29335756, 서명 인증서 eb9cad5e…1fec. 설치 중인 S23에는 배포·갱신하지 않음. 이 APK의 새 형식·Sampler·Blit 변경은 기기 미검증.
   - **대조 결과(Tab S8 로그, 직접 확인)**: g7-gpu-hold 79줄, 한 창(win=76.1s)의 drain 6174.3ms·x_wait 519.8ms 등 검토문 수치 일치. write-back은 전체 표면 복사(`mapped_pages_skipped=0`, 평균 16.5MB ≈ 1080p RGBA16F 한 장)로 코드상 확인: 변경 영역 한정 없음. 정정: 이 한 창에서 drain은 창 시간의 약 8%이며, 앞선 A10 조사의 "10초 창 평균 52%"는 t=210초 이후 정상 창 기준이라 구간에 따라 다름 — 한 줄로 일반화하지 않음. 해당 로그는 설치가 아니라 BaseSystem 부팅이므로 디스크·네트워크 결론에 쓰지 않음.
   - **S23 수치는 미검증**: S23 ZIP(210855-891)은 내게 전달되지 않았고 검토문 텍스트만 받음. 따라서 261.5GB, 11.31GB 쓰기, 190초 나머지 drain, Dynamic Rendering 지원 등은 "검토문 보고"로만 기록하며 직접 확인하지 않음.
   - **수용한 지시**: write-back 변경 영역 한정(보수적, 기본 꺼짐), drain 내부 비중첩 세분화, Framebuffer 재사용 원인 조사(S8 hits 219/15421 ≈1.4%), vCPU 3~8 지원 여부·dev_mu 보유자·디스크 요청 병합 가능성·계측 중단(S23 390초, S8 680초) 원인을 소스에서 조사. 무결성·flush 순서·암호 검증은 약화하지 않음, 추정 이득은 측정치로 보고하지 않음.
   - **하위 에이전트(독립 워크트리, 로컬 커밋만)**: r3-wb(write-back 변경 영역), r3-fbdrain(Framebuffer·drain 세분화), 읽기 전용 vCPU/잠금/디스크 조사. A2 2라운드(셰이더)는 계속 진행 중.
323. **3라운드 통합(lagfx cbcee8d), 계측 중단 수정, S5e 서비스 단계 로그, 개발 환경 정리, 외부 검토(원장 321·322) 반영**
   - **lagfx 병합(호스트 시험 289 OK / 0 FAIL / 3 SKIP)**: A2 2라운드(누락 34개 전부 구현, 16개 차단은 유지, CPU 기준 오라클로 415/416 비교, 상수 캐시 64→2048), r3-fbdrain(drain 비중첩 세부 카운터), r3-wb(`LAGFX_WB_DIRTY` 변경 행 구간 write-back, 기본 꺼짐, 1=적용 2=검증 전용). 통합 중 직접 처리: tests/meson.build 충돌 2곳(어느 쪽도 버리지 않고 병합, 한 곳은 endif 누락을 시험 설정 단계에서 발견해 복구), arm64_exec_run.c target_begin 후크 충돌(두 변경 유지), `arm64-tile-unit` 고정 해시: 4100→3940바이트 — 에이전트가 DCE 켠/끈 두 조건에서 구/신 번역을 spirv-dis로 비교해 "중복 OpConstant %uint 10개 제거(10×16B), 함수 본문 동일, 명령 다중집합 동일, spirv-val vulkan1.2 통과"를 확인한 뒤 기준값 갱신(원인 주석 포함). 기준선 비교에서 에이전트의 첫 측정은 DCE 켠 조건이라 잘못이었음을 지적해 재측정시킴.
   - **A2**: 거대 셰이더(A2Xghfc) 304,584→276,844바이트(-7.8%, lavapipe 측정). Adreno 한계를 넘는지는 **미검증**(-13 지속 예상). 구조적 축소 제안(블록 분기 구조화, 분할 상수 중복 제거)은 기기 없이 의미 보존 증명이 어려워 미구현. 오라클의 5건 차이는 lavapipe 동작(half 왕복 접기 등)으로 번역 오류 아님.
   - **r3-wb(변경 행 구간)**: 호스트 무작위 72개 열×36단계에서 모드 0/1/2의 게스트 바이트 동일, 구간을 한 행 줄이는 변이는 시험이 검출. lavapipe 1080p 계수 측정: 32행 scissor면 3%, 위쪽 절반이면 50%, 매 exec 전체 Clear면 100%(절감 없음). **기기에서 절감 비율은 미지**(로그만으로 10%인지 90%인지 알 수 없음). 첫 기기 시험은 `LAGFX_WB_DIRTY=2`(복사량은 현재와 같고 비율·위반만 기록). 알려진 차이: 모드 0은 게스트가 알리지 않고 바꾼 행도 덮어쓰며, 모드 1은 구간 밖을 보존.
   - **r3-fbdrain**: Framebuffer 적중 1.4%의 원인은 캐시 키 불안정이 아니라 exec마다 거울 객체(뷰)가 새로 만들어졌다 없어지는 구조(렌더패스 13개뿐, obj_table 생성 15,992). 비용 실측: forget 대기 15,416회 438ms, f_free 합 4.0초 — 절감 상한이 수 초 수준이라 **수정하지 않음**(객체 풀링은 수명 기계 전반을 건드려 위험). 새 카운터(obj_rel/obj_made)로 다음 로그에서 누가 재생성하는지 확인. Imageless framebuffer: Tab S8 확장 목록에 VK_KHR_imageless_framebuffer 있음, 코드에는 미사용 — 기대 절감이 위 상한 안이므로 후순위.
   - **drain 계측(Tab S8 79개 창, 합 928초, 로그 레벨 trace)**: drain 357.0s, exec_end 236.0s(그중 write-back f_wb 199.1s, x_wait 27.7s), 설명 안 되는 나머지 약 119.6s(drain의 33%, exec당 7.6ms). 이 로그는 **trace 레벨이며 줄마다 flush+write 1회**(약 1.0M줄, drain당 약 22줄): 로그 비용이 나머지의 상당부분일 가설(가설, 기기 미측정; 호스트 통합시험에서 trace 시 300ms 중 119ms가 로그). 외부 검토가 정정한 대로 창 대비 drain 비율은 S8 38.46%, S23 11.32%이며 기기별로 병목이 다름(S23 원본 ZIP은 아직 내게 미전달, 검토문의 재검증 수치는 "외부 검증"으로 구분).
   - **계측 중단 원인(소스 확인, 수정 완료)**: 앱의 복제본 부팅 로그 상한 `MAX_LOG_BYTES = 2 MiB`에서 일반 줄을 조용히 버려 wd-cpu/g7-jit/g7-mem/stats가 끊김(S8 680초, 다른 두 로그 420초·866초도 상한 2.0997MB에서 정지; S23 2347초 로그는 미보유). 수정: 상한 이후에도 주기 통계와 VERDICT/RESULT만 +6 MiB 더 기록, 첫 차단 때 `g7-log-capped` 표지 한 줄. Java 시험 추가(주기 줄 판정). 호스트 시험만, 기기 미검증.
   - **S5e(Android 11) 보고 대조**: 검토문의 "BOOT-STEP-05에서 서비스가 멈춤" 결론은 소스로 지지되지 않음. `BOOT-STEP-05`는 **복원(restore) 실행**의 `startRestoreService()`에서만 기록되고, 복제본 부팅은 BOOT-STEP-03/04/06과 g7_cboot 로그를 남김. 로그에 VM 로그 0건·단계 05만 있다는 것은 "복원 실행이 시작되어 서비스 시작이 요청됨"과 일치하며 서비스 정지의 증거가 아님. 따라서 어느 실행 경로를 눌렀는지 확인 필요(S5e 로그 ZIP은 내게 미전달; 이전 ZIP은 다른 기기). 요청된 계측은 구현: 서비스 시작 요청 전후, onCreate, onStartCommand, startForeground 전후, 준비 완료, onTaskRemoved, onDestroy를 영구 단계 로그(SVC-*)로 기록하고, 3초 내 미활성이면 TIMEOUT 표시. BOOT-STEP-05 문구에 "복원 실행"을 명시. API 30 독립 시험은 호스트에서 안드로이드 서비스를 실행할 수 없어 **미구현**(기기 필요).
   - **환경 정리**: 워크트리 66개 조사(용량·브랜치·미커밋·병합 여부) — 64개가 깨끗하고 research/g7-integration에 병합 완료. 대형 9개의 무시된 파일은 builddir/__pycache__뿐이어서 builddir만 삭제(워크트리·브랜치·원본은 보존). 여유 1.4GB→9.2GB. 조사표 /tmp/wt-survey.txt.
   - **사용자 시험 계획 수정(검토 수용)**: 600초×3조건×2회를 당장 요구하지 않음. 독립 변수(FPS 제한, 지연 write-back, 변경 구간)는 호스트 검증 후 Tab S8 짧은 시험부터.
324. **ledger 323 외부 검토 반영: 시작 대화상자 옵션, virtio-blk 벡터 I/O, dev_mu 계측·1단계 축소 병합 (호스트 시험만)**
   - **검토 정정 수용**: write-back 절감률 = 1 − 실제/전체(비율 자체가 절감이 아님). `LAGFX_WB_DIRTY=2`는 예측치만 내며 실제 절감이 아님. 119.6s 미설명 drain을 전부 로그 비용으로 가정하지 않음(호스트 로그 줄당 0.84µs(flush 포함)/0.64µs/레벨 검사로 건너뛰면 0.5ns, 기기 비용은 미측정).
   - **시작 대화상자(G7ExecActivity/G7CloneBoot)**: vCPU 2/4(기본 2), 라이브러리 로그 레벨 info 기본(trace·warn 선택), LAGFX_WB_DIRTY 0/1/2(기본 0, 설치용 프리셋에서 강제하지 않음). 설치용 프리셋은 2 vCPU/info/0/게시 10fps. Java 시험 갱신(기존 trace 고정 단언을 의도적으로 info로 변경).
   - **virtio-blk 벡터 I/O(261be43)**: 요청당 호스트 syscall 호스트 측정(x86_64, tmp 파일, 기기 아님) 기존 COW 8.82 → 1.00, raw 7.11 → 1.00. seg_max=8·4 작업자·flush/barrier/COW 순서·hv_dma_written 의미 유지. `write_calls` 의미 변경. 직접 재실행: disk-vec/cow(TSAN 91)/stats/policy 통과. **위험**: 컴파일 기본 ON, 러너가 HV_* 를 지워 런타임 끄기 불가, arm64·기기 미검증.
   - **dev_mu(r4-lock, ebeca62)**: 구성원별 보유/대기 계측(`g7-lock:` 줄, 항상 켜짐, 호스트 +약 75ns/쌍; 주기 로그 접두어에 추가)과 프레임 펌프 복사의 잠금 밖 이동(`G7_LOCK_NARROW=1`, 기본 OFF, 앱이 아직 설정하지 않음). 켜면 프레임이 찢길 수 있음. 호스트 7스레드 시험(plain/ASan/TSan) 통과. 호스트 펌프 보유 평균 수십 ms → 0.01ms 수준(BGRA 8.3MB, 5회; 기기 아님). vCPU 최대 대기는 OS 선점 영향으로 신뢰 불가. **(c) write-back을 dev_mu 밖으로: 미구현**(라이브러리 자체 잠금(lagfx_mu)과 tick trylock이 선행).
   - **미완료**: 독립 perf CSV/JSON, 지연 write-back, WB_DIRTY 8개 경로 호스트 검증 완료분 외 확대, vCPU 4 전후 비교, 디스크 요청 간 병합, 기기 검증 전부.
325. **ledger 324 외부 검토 반영: 벡터 I/O 전환 옵션, 독립 성능 통계 병합, 잠금 2단계 착수 (호스트 시험만)**
   - **검토 수용**: 벡터 I/O를 기본 ON·되돌리기 불가로 둔 것은 잘못이었음. 앱 시작 대화상자에 "디스크 I/O 방식"(0 세그먼트마다=기본, 1 요청당 벡터=실험)을 추가하고 러너 `--disk-vectored 0|1`로 VM 생성 전에 적용(`hv_virtio_blk_set_default_vectored`, HV_* 스크럽 정책은 그대로). **기본은 0(기존 방식)** — 기기 검증 전까지. 컴파일 기본값 1은 호스트 시험용으로만 남김. 실행 중 변경 없음. 러너 옵션 허용 목록 5개 검사 스크립트와 Java 명령줄 기대값 갱신.
   - **독립 성능 통계(r5-perf 035491a 병합)**: 러너 `--perf-dir`, `g7_perf.csv`(10초마다 1행+종료 1행, 헤더 고정 137필드)와 `g7_perf_summary.json`(tmp+rename 원자 갱신). 구분 카운터 guest_requests/guest_segments/host_syscalls/disk_write_calls 분리, 장치 잠금 11개 클래스, RSS/swap, 프레임 복사 횟수. 값은 counter/measured/predicted 표기, 없는 값은 빈칸·null. G7CrashExport가 최근 3개 폴더를 포함(삭제 없음). 호스트: g7-perf-test 45건 PASS(plain·ASan/UBSan, 12회 SIGKILL 시험 포함), 런처 시험 1313 PASS/0 FAIL.
   - **한계**: GPU drain 세부·fence 대기·write-back 필드는 **항상 null**(lagfx가 러너가 읽을 카운터를 내보내지 않음; 라이브러리 쪽 변경 필요). vCPU별 실행시간·네트워크 바이트는 null. 러너는 arm64 전용이라 x86에서 문법 검사만 함. check-runner-vm-clone*-safe.sh는 빌드된 바이너리가 필요해 이 서버에서 실행 못 함(CI/arm64 빌드에서만 가능). 워커 스레드 지연 계측은 호스트 시험이 구동하지 않음.
   - **진행 중**: r5-lock(lagfx_mu, tick trylock, fence·write-back을 dev_mu 밖으로, 프레임 찢김 방지 버퍼 소유권).
   - **정정**: 이전 원장 324의 "기본 ON·끌 수 없음" 위험은 이번에 해소(기본 OFF·선택 가능). 단 벡터 I/O의 기기 검증은 여전히 없음.
326. **r5-lock 병합(장치 잠금 2단계), 장치 잠금 축소 시작 옵션 (호스트 시험만, 기기 검증 없음)**
   - **r5-lock(e14da76) 병합**: 라이브러리 호출 앞 `lagfx_mu`(Henge glue 안, 라이브러리 변경 없음, lagfx는 cbcee8d 유지), 잠금 순서 lagfx_mu→dev_mu 허용·dev_mu→lagfx_mu는 tick trylock만, tick trylock 실패 시 `poll_owed`로 다음 보유자/틱이 처리(스탬프·인터럽트는 라이브러리 큐에 남아 유실 없음, 단조성·MSI 0 유지). 스위치 `G7_LOCK_NARROW` 비트 2(기본 꺼짐)에서 fence 대기+write-back+스탬프 기록이 dev_mu 밖(lagfx_mu 안). VM 정지 시 `hv_pvg_lite_stop`으로 정리(최악 약 5초 추가), DEVICE_LOST 훅 1회. 프레임 찢김: 비공개 스냅샷 + seqlock 가드(write-back 그룹 중 거절/폐기, 거절 시 호출자 버퍼 불변). 게스트 CPU 자신의 쓰기로 인한 찢김은 해결 못 함.
   - **항상 켜진 변경(스위치 없음)**: 글루 뮤텍스, 정렬된 4바이트 쓰기(스탬프)의 release 저장, tick의 trylock(기본 모드에서는 실패 불가). arm64 약한 메모리 순서는 호스트(x86 TSO)로 증명되지 않음.
   - **독립 재실행**: lagfx-lock-test(실제 라이브러리 .a + 모의 GPU) PASS, pvg 255건 plain/asan, lock-narrow plain/asan/tsan PASS, 정적 검사 통과. 변이 시험(tick 블로킹 락→교착 검출, release→relaxed→TSan 레이스 검출) 에이전트 보고.
   - **호스트 측정(모의 GPU, 기기 아님)**: 비트 2 켬 시 다른 장치의 dev_mu 평균 대기 약 280→0.3µs, gpu_doorbell dev_mu 보유 합 약 480→0.1~0.2ms(300회). tick 폴링은 보유 1.5ms 부하에서 1321회 중 826회 건너뜀(최대 간격 3.25ms), 스탬프·IRQ는 모두 처리.
   - **한계**: 실제 라이브러리 drain(Vulkan, 2초 fence)을 lagfx_mu 아래서 돌린 시험 없음. GPU 상태 레지스터(0x1018, 0x100c) 읽기는 drain 동안 여전히 막힘(최대 2초). 프레임 펌프는 쓰기가 끊기지 않으면 굶을 수 있음(카운트로 노출 `g7-pump-snap:`).
   - **앱 옵션**: 시작 대화상자 "장치 잠금 축소" 0 끔(기본)/1 펌프/2 GPU/3 둘 다 → 러너 환경변수 `G7_LOCK_NARROW`(0이면 설정 안 함). 로그 `g7-perf-config:`에 lock_narrow 기록. 한 번에 하나만 바꿔 비교.
327. **원장 325·326 외부 검토 반영: 실제 lavapipe drain 시험, GPU 카운터 공개, vCPU·네트워크 계측, ARM64 순서 정적 검사 (호스트 시험만, 기기 검증 없음)**
   - **검토 수용·정정**: 장치 잠금 축소 0에서도 글루 뮤텍스, release 저장, tick trylock은 항상 켜져 있어 "기존 APK와 동일한 실행 경로"가 아님. 이후 보고에서 "기본값 0 = 기존 경로"라고 쓰지 않음.
   - **실제 Vulkan drain 시험(r6-drain abb12f9)**: 실제 lavapipe(llvmpipe, LLVM 20.1.2) + 실제 라이브러리로 Blit 채우기+write-back을 own_lock 0/1 양쪽에서 구동. GPU 완료 지연은 시험 실행 파일에서만 `vkQueueSubmit/vkWaitForFences` 등을 interpose(production 변경 없음), DEVICE_LOST는 라이브러리의 기존 주입 seam 사용. 검사: 교착 감시, 잠금 순서 역전, 스탬프 0 없음·단조·lagfx_mu 보유 중 기록, write-back이 스탬프보다 먼저(프로그램 순서 + 게스트 acquire 관점), 마지막 IRQ가 마지막 스탬프 이후, 완료 전 스탬프 없음, 정지 후 스탬프 없음. plain/ASan/TSan PASS(병합 후 재실행도 PASS). 음성 대조 2건(write-back 플래그 제거 → 실패, tick 블로킹 락 → 교착 검출). 60ms drain 중 다른 장치 dev_mu 대기: own_lock=0 평균 5.96ms/최대 182ms, own_lock=1 평균 0.2µs/최대 0.02ms(호스트 lavapipe, 기기 아님).
   - **새로 확인된 문제(미해결)**: tick의 poll이 보류된 exec 명령을 다시 구동하면 fence 대기·write-back·스탬프를 **tick이 dev_mu를 쥔 채** 수행(호스트에서 최대 8.4~9.1ms, 시험 상한). 기기에서는 `LAGFX_VK_WAIT_MS` 기본 2초까지 가능(미측정). mutex는 공정하지 않음(0x100c 읽기가 연속 60ms drain 두 개 뒤에서 120.7ms 대기).
   - **0x1018/0x100c 분석(미구현 판단)**: 0x1018은 먼저 완료분을 정리(write-back, 스탬프, pending bit, IRQ, 보류 명령 재구동)한 뒤 `atomic_exchange(pending_stamps_bitmask,0)`으로 이벤트 래치를 읽고 지움 → 순수 상태 읽기가 아님. 0x100c(ARM64 모드)는 같은 poll + `channel_0_dispatcher_drain()`(root ring 실행) 후 read_ptr 반환 → 비차단화 불가. 따라서 비차단 읽기와 G7_LOCK_NARROW 비트 4는 **만들지 않음**(캐시·가짜 상태 반환 금지). 대신 레지스터별 읽기 수/대기 횟수/대기 합·최대를 `g7-lagfx-mu:` 줄에 추가(`r1018_*`, `r100c_*`). 기기 trace가 있어야 다음 판단 가능. 호스트(lavapipe, 60ms fence): 0x1018 3091회 중 22회 대기, 최대 120.7ms.
   - **GPU 성능 스냅샷 API(r6-cnt, lagfx 8cff75a/227959c, Henge d1c1931)**: `lagfx_device_perf_snapshot`(버전 1, struct_size, valid 비트마스크, 잠금 없음, 필드별 relaxed load). drain/하위 단계/제출/fence 대기/write-back 횟수·용량·시간/WB 행 수(예측 vs 실제 분리, mode 2는 예측만)/파이프라인 생성·실패/framebuffer. lagfx 시험 290 OK/0 FAIL/3 SKIP(병합 후 직접 재실행), 보류된 drain 동안에도 스냅샷 호출이 즉시 반환(실측 0ms/104회)하는 시험 포함. 한계: dynamic rendering 백엔드에서는 framebuffer 캐시가 없어 null, lagfx 없는 러너는 전부 null, 최종 행은 destroy 직전 값.
   - **vCPU·네트워크 계측(r6-vnet 8b32a33)**: vCPU 스레드 이름 `hv-vcpuN`, vCPU별 CPU ns(/proc schedstat, 없으면 stat 틱 해상도), blocks, WFI, dev_mu 대기, TLBI 동기화(각 vCPU 스레드가 기록하는 exact 카운터). 네트워크 tx/rx 바이트(slirp 경계, 실제 전달분), 네트워크 없는 빌드는 null. 호스트 핫패스 비용 카운터 갱신 약 3~5ns, contended 경로에 clock 읽기 추가(약 44ns). **미검증**: libslirp 실제 컴파일(헤더 없음), 실제 VM 실행.
   - **perf 스키마 2**: 137(스키마 1, 순서 불변) + GPU/WB 22 + vCPU 32 = 191열, 헤더 해시 5f8fe6a4feb0838e 재고정. 예전 스키마 헤더는 기존 로직대로 옆으로 이동.
   - **ARM64 메모리 순서(정적)**: `tools/arm64-order-check.sh`가 `devices/pvg_lagfx.c`를 AArch64로 크로스 컴파일해 스탬프 4바이트 쓰기가 `stlr w`이고 `hv_dma_written` 앞이며 대량 데이터는 일반 memcpy임을 확인(글루 전체 store-release 10, load-acquire 38). 엔진은 게스트 `ldar/ldaxr`을 호스트 `ldar`로 번역하고 DMB를 그대로 통과시킴(core/translate.c:917, 1712). **컴파일러 출력 확인일 뿐 arm64 실행·litmus 시험은 아님**(실행 환경 없음).
   - **라이브러리·CI**: lagfx 227959c 푸시, Henge LAGFX_SHA 2곳 재고정.
   - **미해결**: 위 tick 보유 문제, GPU 상태 레지스터 대기, ARM64 실행 시험, 기기 검증 전부.
328. **HyperWin Issue #1 외부 검토 반영 (원문 대조, 코드 이식 없음)**
   - **원문 대조 결과**: 이슈 #1은 2026-12-05 등록, 관리자 답변 2026-12-06. 관리자 답변에 GPU fence 대기·비동기 제출/배치에 대한 직접 언급은 **없음**(검토문의 "중복/즉시 검토" 분류는 검토자의 대응 매핑이지 HyperWin 쪽 선언이 아님). 표면은 복사 없이 공유("드라이버가 허용하는 곳에서"), vCPU 고정은 구현됐으나 앱이 화면을 떠나면 안드로이드가 풀어 지속 불가, ballooning은 루트/플랫폼 변경 없이는 불가(virtmgr이 끔), NPU 개발 중, H.264 하드웨어 디코드 구현·HEVC 개발 중.
   - **gpu/README.md 대조**: external host memory import(VK_EXT_external_memory_host)는 **폐기된 SGPU/Gfxstream 경로(Phase 0)** 설명이며, 가져올 수 없는 메모리(dedicated image)는 복사·동기화한다고 명시. AHardwareBuffer는 전체화면 scanout용(`ASurfaceTransaction_setBuffer`, RGBA ColorBuffer). 현행 직접 채널(libhwvk.so, 프로세스별 채널, 이후 Vulkan 호출은 syscall 없는 메모리 쓰기)에서 external memory/AHB를 쓰는지는 문서에 없음. **`game_frame_sent`/`game_frame_done`/`hwgpu_host_wait_game_frames` 이름은 이 페이지에서 확인되지 않음**(CPU-CORES.md는 요청 제한으로 두 번 읽지 못해 그 페이지의 58ms 분해·고정 시험 수치와 위 이름은 **미확인**). 검토문 수치 중 58ms 분해, 1,421 명령 0.3ms는 이 세션에서 검증하지 못함.
   - **라이선스**: 저장소에 LICENSE 파일·라이선스 배지가 보이지 않음(공개 저장소라는 사실만으로는 재사용 권리 없음). 번들 구성요소(DXVK, vkd3d-proton, Mesa 등)는 각자 라이선스. **HyperWin 코드는 이식하지 않으며 설계 아이디어 참고만**.
   - **작업 반영**: (1) write-back 4~5GB/10s의 원인 계측(리소스별 복사 횟수·바이트·동일 내용 연속 복사 여부, `LAGFX_WB_AUDIT`)과 WB_DIRTY 8개 경로 검증 확대, (2) external memory host / AHardwareBuffer 지원·정렬·수명·일관성 가능성 조사(`docs/zero-copy-feasibility.md`, 구현 없음), (3) 직전 발견된 tick의 `dev_mu` 보유 fence 대기 해결 — 3개를 에이전트 2개(r7-wb, r7-tick)로 착수. 범위 밖: ballooning, NPU, 비디오 인코딩. 동기화 제거·단축 금지 유지.
   - **정리**: 병합 완료된 에이전트 워크트리 r2-*, r3-*, r4-*, r5-*, r6-* 제거(브랜치·커밋은 보존, 디스크 6.0GB 여유).
329. **원장 328 외부 검토 반영: CPU-CORES.md 보완, JIT 무효화 순서 분석, 디스크 점유 확인 (코드 변경 없음, 지시만 전달)**
   - **CPU-CORES.md 보완(외부 검토자가 직접 확인한 내용, 이 세션은 요청 제한으로 읽지 못함 → "문서 확인(외부 검토자)"이지 소스 검증이 아님)**: 2026-11-30 Pixel 6 Pro 코어 고정 시험(발열 상태에서는 오히려 불리), 프레임 약 58ms = 게스트·드라이버 35 + GPU 완료 대기 20 + 기타 3 + 명령 1,421개 전송 0.3, 2026-12-01 프레임 완료 인계 구조(`game_frame_sent`/`game_frame_done`/`hwgpu_host_wait_game_frames`, 헤더 `gpu/include/hwgpu_ring.h`, 옵션 `debug.hyperwin.handoff`), 합성 전 대기 한도 100ms(초과 시 로그). 이전 원장 328의 "미확인"은 이 범위에서 "외부 검토자 확인"으로 바꾼다. 이름들의 출처는 gpu/README가 아니라 CPU-CORES.md. 이슈 #1 관리자 답변과 기술 문서는 구분, external_memory_host는 폐기된 Gfxstream 경로라는 정정 유지. HyperWin 코드는 이식하지 않는다.
   - **`hv_dma_written` ↔ 스탬프 순서 (소스 분석, core/machine.c 475·548, pvg_lagfx.c cb_write_memory)**: `hv_dma_written`은 `code_pages`가 표시된 페이지만 `hv_invalidate_code`로 무효화(세대 번호 SEQ_CST 증가, 다른 vCPU는 다음 조회에서 재번역, 실행 중이던 블록은 옛 코드로 끝날 수 있음 — 실제 CPU 파이프라인과 같은 의미). 데이터 배리어·가시성 기능이 아님. 순서: 대량 write-back 콜백은 **복사 직후 자기 데이터 페이지에 대해 hv_dma_written을 호출하고 반환한 뒤**에야 별도 콜백으로 스탬프가 기록된다 → 데이터 페이지의 무효화는 스탬프 release 저장보다 **앞선다**. 스탬프 셀 자신에 대한 hv_dma_written은 스탬프 뒤에 호출되지만 스탬프 셀 페이지가 코드 페이지일 가능성은 사실상 없다. 남는 가정(미증명): GPU write-back 대상에 실행 코드 페이지가 포함되지 않는다(macOS가 GPU 버퍼를 실행하지 않음). 실제 문제가 확인되지 않았으므로 기존 순서는 바꾸지 않는다.
   - **GPU→호스트 가시성(소스 확인)**: staging은 HOST_VISIBLE|HOST_COHERENT 유형만 선택(devinfo.c의 note는 로그 전용), write-back 경로에 TRANSFER_WRITE→HOST_READ 배리어(arm64_resources.c:355, gpu_readback.c:287). invalidate나 추가 동기화는 도입하지 않는다. 미확인: 실제 Adreno에서 선택되는 유형, Compute/Resolve 쓰기가 transfer 이전에 가시화되는지(r7-wb 시험 범위에 포함).
   - **검증 수준 정의(L1~L5)**: L1 AArch64 정적 명령어(완료), L2 ARM64 네이티브 CPU litmus(r7-litmus 구현 중, 기기 실행 필요), L3 실제 Android Vulkan write-back 가시성(진단 프로그램에 포함, 기기 실행 필요), L4 Henge JIT 경로(미검증), L5 macOS 게스트 통합(미검증).
   - **에이전트 추가 지시 전달**: r7-wb(감사 필드: 리소스 id+세대, 종류, 전체 크기 대 실제 복사량, dirty 범위, 원인, 전체 복사 fallback 횟수, 해시 시간; 동일 내용만으로 복사 생략 금지; WB_DIRTY 비교에서 정의되지 않은 영역 제외; Compute/alias는 안전한 전체 복사 유지; 감사 데이터는 191열 CSV와 분리; Android 외부 메모리 소형 진단 프로브 준비), r7-tick(실행 소유권 상태 모델, 필수 시험 8종, dev_mu 대기·tick 보유·0x1018/0x100c 대기 분리 측정, 비차단화·가짜 상태 금지), r7-litmus(실제 Henge 코드 재사용, 검증 수준 분리, 의도적 오류 주입 유지).
   - **perf 계약 회귀 시험 점검**: 현재 70건 시험은 헤더 해시·스키마 1 접두 일치·null/0 규칙·구간 열·actual/predicted 규칙·JSON 원자 갱신·SIGKILL을 다룬다. **미포함**: 카운터 wraparound(64비트라 사실상 불필요, 문서에 이유 기재 필요), 옵션별 유효 필드 표(WB 모드별)는 mapping 시험 12건이 일부만. 다음에 보강.
   - **디스크(원장 327 약 7GB → 328 6.0GB → 지금)**: 점유 /tmp 약 17GB(메이슨 빌드 디렉터리 6개 1.3~1.6GB씩, 시험 로그 `/tmp/lagfx.log` 539MB 등), /home 저장소 henge 1.0GB·libapplegfx-vulkan 2.1GB·`wt6-F-lagfx` 1.2GB·`wt` 261MB. 이번에 **재생성 가능한 meson 빌드 디렉터리 3개(mb-n, w6build, r5lagfx-build, 합 4.2GB)만 삭제**, 여유 4.1GB→8.2GB. 미병합 가능성이 있는 `/tmp/wtB`(스크래치, a.txt·dce_cli.c 등), 오래된 `wt-*`/`wt6-*`/`wt9-*`/`wt10-*` 워크트리와 `lagfx.log`는 **확인 전이라 삭제하지 않음**. 진행 중 에이전트(r7-*)의 `/tmp/x7` 등은 건드리지 않음.
330. **통합: r7-tick + r7-wb + r7-litmus 병합, g7_wb_audit.json 러너 출력, perf 감소값 정책 (호스트 검증; 기기 검증 없음)**
   - **perf 감소값(5fefe18)**: 같은 프로세스 안의 감소는 초기화가 아니라 불연속. 구간 셀은 빈 값(unsigned 언더플로 없음), `G7Perf.discont` 증가 + 로그, 새 읽기가 기준값. 시험 벡터 8건 + 연속열 100,150,20,35,50 → 50,빈 값,15,15 1건(총 79건, 일반·ASan/UBSan). 191열·헤더 해시 `5f8fe6a4feb0838e` 유지. 아직 시험 못 한 것: Dynamic Rendering(FB 캐시 필드 null)은 해당 백엔드의 라이브러리가 필요해 미검증.
   - **lagfx 병합 a141679 (푸시됨)**: r7-tick(6c7809d: `lagfx_device_poll_completions_ex` + `LAGFX_POLL_NO_REDRIVE`) + r7-wb(7c6e246: 감사 카운터, perf snapshot v2, `lagfx_device_wb_audit_json`, extmem probe). 충돌 없음. 병합본 독립 전체 시험 292 OK / 0 FAIL / 3 SKIP(호스트, lavapipe).
   - **Henge 병합**: r7-tick(b7e33a6; G7_LOCK_NARROW bit 2에서 tick은 retire만 하고 재구동은 별도 worker가 lagfx_mu로만 수행, dev_mu 안에서 fence를 기다리지 않음), r7-wb 문서, r7-litmus(16641ba). 충돌은 devices/pvg_lagfx.c 두 곳(감사 weak 선언 + poll_ex weak 선언, destroy의 rd_stop + 감사 캡처)뿐이었고 양쪽 모두 유지, rd_stop을 먼저.
   - **r7-tick 측정(에이전트 보고, 호스트 lavapipe)**: 다른 장치의 dev_mu 대기 최대 150.77 → 0.17 ms, tick 자체 보유 최대 150.5 → 0.26 ms(변이 대조: 옛 tick 복원 시 시험이 실패). **0x1018/0x100c 읽기 대기는 개선되지 않았음**(GPU 완료 대기, lagfx_mu 비공정 그대로, 공정화는 안전 증명 못 해 미적용). TSan이 dev_mu↔cq lock 순서 반전을 보고(기준선에서도 3회 중 1회 재현, 그래프상 문제이며 모든 cq lock 사용자가 lagfx_mu를 쥐고 tick은 trylock), tools/lagfx-real-tsan.supp로 억제하고 문서화. 기본(모드 0)은 `if (g->rd_on)` 한 줄 외 불변.
   - **g7_wb_audit.json (러너 출력, 신규)**: `LAGFX_WB_AUDIT=1`일 때만 perf 폴더에 매 10초와 종료 시 임시파일 + 교체 방식으로 기록. 라이브러리의 lock-free 요약만 읽음(dev_mu·lagfx_mu 없음). 장치 파괴 시점의 마지막 요약을 정적 버퍼에 보관해 종료 행에도 남김. 시작 대화상자에 "되쓰기 감사"(기본 끔, 진단 전용, FPS·설치 시간을 성능 비교에 쓰지 않음), 충돌 로그·ZIP 내보내기 목록에 g7_wb_audit.json 포함(없으면 "만들어지지 않음 + 이유"). 실제 lavapipe 시험: 생성 중 요약과 파괴 후 요약이 모두 반환됨(plain/ASan/TSan). 아직 아닌 것: 안드로이드 기기에서 파일이 실제로 만들어지고 ZIP에 들어가는지.
   - **r7-wb 검증 범위 명시**: wb-audit-unit은 lavapipe에서 실제 Vulkan 명령을 실행하고 WB_DIRTY 모드 1의 게스트 메모리를 모드 0(전체 복사)과 바이트 비교(Vulkan 명세상 정의되지 않은 영역 제외: DontCare 삼각형 밖, 다중 첨부 출력 1이 쓰이지 않은 행), 모드 2는 위반 0, Compute/alias/Resolve는 전체 복사 fallback과 그 사유 계수. 즉 dirty 계산의 논리, 실제 실행 결과, 전체 복사 대비 최종 게스트 메모리, 패딩/비대상 보존을 모두 포함하나 전부 호스트(lavapipe)이며 Adreno·macOS 실제 렌더링은 미검증. 합성 부하의 변경 행 2.9%를 실제 절감률로 해석하지 않음. `no_swap_between`은 게스트 미접근의 증거도 복사 생략의 안전 조건도 아님(중복 복사 후보를 찾는 보조 지표). 감사 ON은 복사의 약 3배 비용: 진단 실행의 FPS·설치 시간은 성능 값으로 쓰지 않음.
   - **r7-litmus 결과 해석**: x86 20건 PASS와 정적 AArch64 확인은 L2/L3 증거가 아님. detects_reordering은 `not-applicable-x86`. 기기에서도 완화 대조군이 위반을 못 보일 수 있고 그것은 “검출 능력 불충분”이지 PASS가 아님. `--quick`은 초기 진단이며 장시간 안정성 증명이 아님.
   - **HyperWin dedicated image 정정**: 해당 설명은 gpu/README.md의 “Retired SGPU/Gfxstream ring (Phase 0)” 절의 폐기된 경로 이야기다. 현행 직접 채널이나 모든 Vulkan 드라이버로 일반화하지 않음. 코드는 이식하지 않음.
   - **디스크/로그**: /tmp/lagfx.log(587MB)는 03:11:46 이후 증가하지 않고 lsof/fuser에 연 프로세스가 없음(이전의 증가는 에이전트 시험이 쓴 것으로 추정되나 확인한 것은 아님). 증거 보존 여부를 모르므로 삭제하지 않음. 워크트리 41개는 변경 파일 0만 확인했고 원격 대비 병합 여부는 미확인이라 삭제하지 않음. 재생성 가능한 /tmp/vwb는 삭제.
   - **미해결/미검증**: NDK 컴파일은 이 서버에 NDK가 없어 CI 결과에 의존(아래 APK 항목), litmus·extmem 프로브의 Android 블록은 소스 수준 확인뿐. 장치 잠금 모드 2는 기본 OFF 유지, ARM64 L2/L3 완료 전에는 기본 활성화 금지.
331. **통합 APK 빌드 (Actions 47687241817, 성공)**: 첫 시도(47686702895)는 CI의 Android 교차 빌드에서 실패했다. lagfx a141679의 extmem probe가 `AHardwareBuffer_release`를 링크하지 못함(libandroid 누락, 호스트에서는 해당 블록이 컴파일되지 않아 드러나지 않음). lagfx 8ae04dd에서 `find_library('android', required: false)`로 수정, 이 변경은 meson 한 줄이라 292/0/3 전체 시험은 a141679에서 실행했고 8ae04dd에서는 probe 대상만 호스트에서 다시 빌드·실행함. 성공한 빌드: Henge ee4faec, lagfx 8ae04dd, apk_sha256 `eeefe373514a64be5d0fb60cc2b1faacf5e56cc27b2821855509156c02d0b31d`, versionCode 29357145, 서명 인증서 `eb9cad5e…1fec`(기존과 같음). CI가 NDK r27c로 `libg7arm64litmus.so`를 컴파일·링크했고(링크만, 실행 안 함) 정적 검사를 통과. 아직 확인 못 한 것: litmus와 extmem probe가 APK에서 실제로 실행되는지(기기 실행 필요), g7_wb_audit.json이 기기에서 만들어지는지. 병합 완료·변경 없음인 r7-* 워크트리 5개 제거(브랜치는 유지), /tmp/vint 삭제.
332. **하드웨어 진단 버튼·TSan·성능 표현 정정 (커밋 5bc3e1af 주변)**: ① 앱 안 "하드웨어 진단 한 번에" 버튼(litmus CPU quick, litmus Vulkan, extmem; VM 부팅 없음, ZIP 저장) 추가. ② TSan dev_mu↔cq lock 순서 보고는 3/3회 같은 한 쌍, 다른 경고 없음; 그래프 보고일 뿐 실제 교착 경로는 못 찾았으나 억제(`deadlock:lagfx_arm64_cq_pending`)가 쌍보다 넓음 → "알려진 억제와 함께 PASS"로만 표기, 게이트키퍼 주석·디버그 단언은 미구현. ③ "성능 개선 없음" 표현 정정: tick/dev_mu 대기 감소(150.77→0.17 ms)는 호스트 시험에서 실제이나 기기·macOS 전체 성능은 미검증, 0x1018/0x100c 대기는 개선되지 않음.
333. **macOS 설치 중 검은 화면 — 기존 로그만으로 한 분석(신규 계측·재설치 요청 없음, S23 무변경)**: 대상 cboot 로그 64개 중 display-policy 전이가 있는 18개를 비교.
  - **확인된 것**: (a) 설치 단계 검은 화면 재현 서명은 55d2edae(=093546-352)와 87738e61 두 실행이 동일: swap ≈31~34에서 약 30 s 무명령 공백(마지막 swap mapping 10) → 키 입력 직후 guest가 새 mapping(1, 3, 1; "first for this mapping")으로 swap → 표면 `nonzero_pixels=0` → 이후 guest 유휴(마지막 명령 후 10~124 s). (b) 검정은 호스트 프레임 파일 자체: +104.9 s의 FRAME-STAMP 해시 9b83c7da가 부팅 초기 all-black 프레임(+55.5 s)과 동일, g7-frame class=all-black. 즉 Android 표면 게시 단계 이전의 PVG 표면 읽기가 이미 0이다(단, Android 쪽 화면 캡처는 이 자료에 없어 '게시 단계가 추가로 검게 만들지는 않는다'는 확인 불가). (c) GPU 수명: DEVICE_LOST·gpu_lost·vk_wait_timeouts·submit_failed 모두 0, cq_pending=0, written_back=gpu_content=34로 일치. (d) 공백 이후 draw는 no_pipeline 목록 시간대(≤39.8 s) 밖 = 파이프라인은 해석됨; "viewport 0x0" 로그는 미설정 표시이며 소스(draw_record.c lagfx_vk_cmd_set_region)가 미설정을 렌더 타깃 전체로 처리하므로 결함 아님. (e) 공백 이후 pass k=1은 clear (0,0,0,0)이라 검정이 '클리어만 남은 결과'와도 일치. (f) VBL 틱 0·swap_events 0·db_nonzero 0은 정상 표시된 11303-swap 실행(546cd4f8)에서도 동일 → VBL 부재는 검정의 판별 요인이 아님(요인이 아니라는 것이지 정상이라는 뜻은 아님). (g) vCPU: 검정 후 blocks 계속 증가, cpu0 WFI(exit=4)·cpu1 EL1 실행 샘플; 디스크 쓰기는 6998→7139건으로 느리게 증가하다 거의 정지, 거부 0.
  - **확인 불가**: mapping 1·3의 생성 경로와 guest가 의도한 픽셀(해당 실행은 GPU 덤프 OFF, render_replay=OFF); guest 유휴가 정상 대기인지 멈춤인지(cpu1 pc가 kernel ...400/...b400 주소를 반복 샘플한 의미 미해석); 같은 시점 Android 화면; 5a0c1488(5373 swap 후 검정, 다른 유형)은 이 서명과 별개로 보류. Render Replay ON 실행 2b24d47e·df7b5b72의 검정은 부팅 초기(swap 4) 일시 검정이며 설치 시점이 아니라 재현 자료로 쓸 수 없음. export ZIP 어디에도 swap 32~34 캡처 없음 → 호스트 Replay 재현 불가(자료 부족).
  - **판정**: 원인은 '프레임버퍼 자체가 검정(guest가 그린/그리지 못한 결과 또는 우리 렌더 경로 손실)'까지 좁혀졌고, 호스트 표면 게시·VBL·GPU 소실·vCPU/디스크 정지는 이 자료로는 원인에서 제외됨(정지는 검정 이후의 결과). 신구 APK 비교는 두 APK 모두 같은 서명을 보이는지 자료가 없어 보류. 다음은 신규 자료가 필요한 단계: swap 직전·직후 프레임 자동 저장과 검정 시점 기록(마지막 정상 프레임, 프레임버퍼 주소·해상도·포맷 변화, GPU submit/complete/write-back 카운터, vCPU 생존, 디스크 진행)을 기본 켬으로 두는 설계(호스트 시험 우선).
334. **Tab S8(211313-567)·S23(210855-891) 검은 화면 교차 검토와 로그 보존 보강**: 
  - **원인 확인(소스+로그)**: Tab S8 cboot 2,099,473 B는 2 MiB 상한(G7CloneBoot.MAX_LOG_BYTES)에서 끊김(681.976 s/1262 s). 이 빌드 3acc196에는 상한 연장(a74c7205, 일반 줄 중단 후 주기 통계 +6 MiB)이 없었음(a74c7205는 3acc196의 후손이 아님). S23 빌드 d3b4f8f도 동일(연장 미포함, 상한 도달로 보이는 2,102,569 B는 GPT 보고 수치이며 S23 원본 로그는 이 서버에 없어 미검증). 
  - **보강**: 상한 이후에도 FRAME-STAMP, display-policy 전이/요약, g7-gpu-display, g7-gap(-final) 줄을 연장분(+6 MiB)으로 계속 기록(약 0.3 KB/s). 호스트 Java 시험 통과(일반 trace 줄은 여전히 상한 아래). 아직 기기 미검증.
  - **Tab S8 직접 확인(lagfx 로그)**: swap 14475, 마지막 명령 +931050 ms, 이후 329.0 s 무명령, gaps=3(31.0/25.3/67.0 s), cq_pending·held·stamp 0, -13 8줄(최종 실패 2), write-back 257,804,526,440 B. **GPT가 놓친 것: Tab S8에도 ch4 op 0x0009가 있음** — +811786 ms payload (0,1), +815987 ms payload (0,0)(4.2 s 간격), 직후 +816367 ms부터 25.3 s 첫 공백. 이전 실행(원장 87~95행)의 payload 1→0 쌍+teardown(unmap/remove-object) 패턴과 같은 서명. 이번엔 첫 swap 후 752 s(이전 601~605 s와 다름) — 고정 타이머 가설은 약해짐[I].
  - **op 0x0009 의미**: 루트 채널 0x09는 REPLACE_PHYSICAL이지만 ch4(display vchan)는 별도 이름공간이라 의미 미확인[N]. RE 노트(../mos)는 이 서버에 없음. 화면 전원 명령이라 단정하지 않음.
  - **cboot 대조 불가**: Tab S8 681.976 s 이후(공백·op09·마지막 명령 구간)는 cboot에 없어 vCPU/디스크/표면 상태를 대조할 수 없음. perf CSV·프레임 파일·PNG도 이 실행 export에 없음(export-members 확인).
  - **미해결**: 최종 swap 이후 화면 픽셀(g7-gpu-image 마지막 계측 swap 8192), 설치 진행 여부(Tab S8 root 쓰기 6.4 MB vs S23 11.3 GB는 GPT 보고치), 공통 셰이더 b3ff20df/a08c83bf -13(호스트 재현 미착수).
335. **S23 원본 로그 검증·Display ch4 op 0x0009 소스 추적·블랙스크린 유형 분리** (검토 응답; 새 기기 시험 없음, S23 무변경)
  - **유형 분리(별도 항목으로 관리)**: A=설치 화면 전환형(55d2edae, 87738e61: 입력 후 mapping 10→1·3·1, swap ~34 검정, 표면 읽기 0 확인), B=장시간 후 명령 공백형(S23 210855-891, Tab S8 211313-567: 수만 swap 후 공백·op 0x0009), C=렌더링 진행 중 검정형(5a0c1488: swap 5373 후 검정, 미분석). A의 "프레임버퍼 자체 검정"은 B·C로 일반화하지 않음.
  - **판정 수정**: DEVICE_LOST·fence timeout·viewport 0x0는 "해당 실행에서 발생/해당 없음"으로만 기록. VBL은 단독 구분 지표가 아님(정상 실행도 0)이지 원인 제외가 아님. pipeline 누락은 시간 관련성만 낮음(입력 텍스처 의존성 미확인). "검정 이후 게스트 정지는 검정의 결과"는 인과 미확정(시간 순서만 확인).
  - **S23 원본 확인(lagfx 85.9 MB, cboot 2,102,569 B)**: root writes 691,768 / 11,311,824,896 B(쓰기 거부·실패 0), 가동 2347 s, gaps=21(최장 145.247 s), swaps 13605, last_swap_mapping=2, 마지막 명령 +2303570 ms(이후 42.9 s), cboot에 g7-log-capped 표시 없음(연장 이전 빌드 d3b4f8f). 마지막 FRAME-STAMP 396.954 s. op 0x0009: +2060438 ms (0,1), +2065840 ms (0,0)(5.402 s 간격), 직전 명령 이후 42.9 s 유휴였음(Tab S8은 195 ms로 활동 중이었음 → "유휴 타이머" 단일 설명도 불충분).
  - **두 기기·Adreno 840의 공통 서명**: op09 (0,1)→(0,0) 쌍 사이/직전에 unmap·remove-object 대량(S23 596/15877 누적 후 148/199, Tab S8 187/15574 후 118/177)과 drop-task-cache. 두 로그에서 `unknown opcode` 경고는 이 op 0x0009 두 건뿐(다른 미지 opcode 없음).
  - **소스 처리 경로(확인)**: ARM64에서 ch4 명령은 channel_compute_dispatcher.c가 받음. 0x01/0x02/0x08만 shell display_command로 전달(115~135행), 0x0a/0x0c는 ignored_known로 조용히 계수, **0x09는 case가 없어 default → LAGFX_WARN "unknown opcode" + unknown_opcode_count++만 하고 전달·상태 변경 없음**. 스탬프는 drain이 모든 명령에 대해 일반 경로(721행)로 완료. Henge devices/pvg_lite.c도 display는 op 1·2·8만 처리(1243, 1318행). 코드 주석은 참조 구현(pvg_lite.c)도 1·2·8만 처리하고 나머지는 무시한다고 적음(참조 구현 자체는 이 서버에서 미확인). 따라서 "0x09 미처리"는 사실이나 참조와 동일한 동작일 수 있어 그것만으로 원인이라 할 수 없음.
  - **가설(미확정)**: 기존 PCI PVG의 0x18 CmdDisplaySleepState(로그만 남김)와 ARM64 0x09가 대응하는지는 대응표 없음 → 동일 기능으로 구현하지 않음. payload 1=sleep/0=wake로 단정하지 않음. VBL/IRQ 강제 주입, 마지막 프레임 고정 등 우회는 기본 적용하지 않음.
  - **로그 상한 시험**: 문자열 분류 시험과 별도로 실제 Run.put() 경로에 합성 로그를 2 MiB 넘게 넣는 호스트 시험 추가(일반 줄 중단, FRAME-STAMP·display-policy·g7-gpu-display·wd-cpu·g7-jit·VERDICT 계속 기록, 상한 알림 1회, +6 MiB 예산 소진 후 거부, always 줄은 통과) — 통과. 실제 기기 파일 기록·ZIP 포함은 아직 미검증, perf CSV 독립성은 이번에 확인하지 않음.
336. **AnyOS 참조 검토(medfa12/apple-silicon-anyos-project, 고정 commit 59fd73a)와 A형 GPU 이미지 확인** — 검토 응답, 코드 이식 없음
  - **라이선스**: 저장소 루트 GPL-2.0, README는 구성요소별 라이선스(PVG 장치 LGPL-3.0-or-later, 변환기는 vendor/metal2vulkan/LICENSE)라 하고 vendor/pvg-vulkan 안에는 LICENSE 파일이 목록에 안 보임. lagfx/Henge 쪽은 MIT → **코드 복사·이식 금지, 개념과 실패 사례만 참고**(HyperWin과 같은 규칙). 가져온 페이지는 조회 서비스의 저장 사본(2026-11-26)일 수 있어 commit 일치는 미확인.
  - **원문 확인된 것**: writeback_debt.rs — 초기 지연 write-back이 '해석된 계획(host pointer)'을 저장했다가 4번의 구동에서 게스트 커널 패닉(페이지 테이블 손상), 개선안은 mapping 크기·map_generation·순서번호만 저장하고 실행 시점에 신원 재도출·페이지 테이블 재순회·세대 일치·arm 이후 게스트 쓰기 시 폐기. render_writeback.rs — 12회 macOS 13 애니메이션 구동(arm 호스트 6회)에서 type-11 Store의 90%가 읽히기 전에 대체, store 9.56→0.89 µs, draw 26.52→14.62 µs, 표시율 77.2~78.6→105.8~109.2 Hz(6회 중 5회); 같은 파일이 자기 이전 추정을 정정(복사 감소 실측 27~66%, 최대 약 2.9배, 이전 43배 추정은 오류). present_identity.rs — 같은 크기·포맷이라도 mapping이 다르면 별도 이미지, type-11 직접 import 3경로(packed-contig DMA, scatter DMA, deferred rung)는 VK_EXT_external_memory_host 필요로 제거되고 CPU write-back으로 대체.
  - **한계(원문 기준)**: AnyOS는 Mesa lavapipe(CPU) 렌더, Google Axion에서만 시험, macOS 13 애니메이션 워크로드 — Android·Adreno·설치 화면 수치 아님. 이 수치를 Henge 예상 개선율로 쓰지 않음.
  - **미확인**: GPT가 적은 "AnyOS가 0x09를 CmdDisplaySleepState로 정의"는 present_identity.rs에 없고 다른 파일에서 확인하지 못함 → 미확인 주장으로만 기록, 우리 쪽 0x09 동작은 바꾸지 않음. stamp_completion(1초 대기·IRQ 지연), host_pointer, device_lost, driver_breadcrumb, guest_scatter, buffer_gather_freshness 원문은 이번에 직접 열지 않음.
  - **우리 쪽 대조(소스 확인)**: msurf가 mapping id를 키로 하고 display_note가 mapping으로 찾음(별도 이미지 원칙과 일치). down_gen·up_epoch·gw_epoch·refused_gen, host_valid·guest_stale·gpu_dirty·owed·down_pending 필드 존재. write-back 완료 시 ms_desc로 descriptor를 그때 다시 읽고 못 읽으면 owed로 되돌림(해석된 계획 저장 방식 아님 — 실패한 AnyOS 초기 방식과 다름). 아직 확인 안 됨: mapping id 재사용 시 이전 msurf 폐기 시험, 게스트 해제 페이지 감시 범위, 쓰기 직전 재확인과 실제 쓰기 사이 경쟁, validity 4필드와 우리 리소스 플래그 wire 대조.
  - **A형 새 사실(기존 로그 55d2edae/093546-352)**: swap #32(공백 후 첫 swap) mapping=1의 **GPU 이미지(g7-gpu-image) 자체가 비검정 76픽셀(0.0037%), bbox (128,79)-(138,95)** = 검정 배경+커서. 즉 PVG 표면만이 아니라 우리 Vulkan 이미지도 검정+커서이고, 20261127-152759-034(Adreno 840)의 "SimpleColor 검정 채움+커서 76픽셀"과 같은 모양. 이 A형 실행에는 op 0x0009가 없음(g7-gap-final op09_events=0) → A와 B의 시작 경로는 다름. 해석: 공백 후 guest가 검정 채움+커서만 그렸음(guest 의도인지 리소스 소실인지는 미확정). 
