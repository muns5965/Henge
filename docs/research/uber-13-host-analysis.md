# Uber pair vkCreateGraphicsPipelines -13 (stock Qualcomm A840): host-side structure analysis and device row priority

Scope: vs 832025a0a2babf46 (7,628 B) + fs 42efc320b0621ead (255,588 B; the same bytes also ship as 09fbb7b8 in an earlier translator, see section 5). Host only; NO device result was produced here. Tags: [V] verified by a command run on this host, [D] device fact taken from saved logs/ledger text, [H] hypothesis (never a cause statement), [N] not checked.
A cause of the -13 is NOT established by anything in this file.

## 1. What the device already answered (do not repeat)

Source: ledger "-13 on-device results 2026-11-27" and reduce-ch10-ch11-analysis.md, all on the OLD module (fs ce5c70c189b74076, 346,780 B, translator 779802ad, 3135 locals). The raw ladder log with the row lines is NOT in /mnt/user-data/uploads (grep for `row=`/CH10 finds only chat attachments) so the per-row list below is as far as the saved text goes [D].

| rows | device result (old module, stock driver) |
|---|---|
| CH11 (all reductions, 5 Input loads nulled), RI0..RI7, RI9 (inputs nulled, 6435 inst each), IFC/IFD/IFE (3043 inst, no body, inputs declared not loaded), variant-matrix d0 (both stubbed), d1 (real VS + stub FS) | BUILT. 15 BUILT in total; 13 are named in the saved text, 2 are not named [N] |
| CH10 (same as CH11 but the 5 Input loads live), CUT7..CUT354 (live inputs, 6049..17288 inst), RI8 (inputs nulled, no entry cut, 13398 inst), FI-ALL, original, d2, M0..M9k (17 state/layout rows), formats 44/97/37, no ROAA flag, 32-bit index, undef variants, R0 | FAIL (-13) |
| v group (HF/HT/HO/SW*/LK*), w group (FBK*, FBS*), x group (XN/XG/PB../IW..), y group | never run on a device. v/w exist since lagfx 3cba2b8, x since the round-2 branch |

Reading the device facts (no more than they say): (1) the state/layout/flag/format are not what separates FAIL from BUILT; (2) the only single-edit flip is CH10 -> CH11 = five OpLoads of the FS Location inputs; (3) with inputs nulled something between 6435 and 13398 instructions still fails (RI8); (4) OpImageRead / input attachments are neither necessary nor sufficient. Everything that flips is therefore "live Location-input loads x body size", not framebuffer fetch by itself [D inference from the ledger].

## 2. Transfer to the CURRENT pair (translator bea9e5ca / d8033273): [V] host checks

Tool added: `tools/spv_struct_audit.py` (stdlib, `--json`, `--compare`), test `tools/test_spv_struct_audit.py` (fixture assembled in-process; `LAGFX_TEST_UBER_FS=<fs.spv>` adds the real-module facts). Bundles used: export zips 8368b768 (dump/pipefail_df70989c9132c62e, _8617ffe5bb7d9c1c; -13 on stock driver, fs bytes identical to ca849783219d06f3 in all 12 Uber bundles of the zips, 4 of them from Turnip runs where it BUILT slowly).

fs (255,588 B, 13,814 instructions, spirv-val vulkan1.3 OK) [V]:
- 56 functions, call depth 1 (entry calls helpers; helpers do not call helpers), no recursion; most called: id243 x16 (90 inst), id223 x12 (1,548 inst), id206 x10.
- Entry function 6,188 instructions, 473 blocks, 178 Function locals; module total 367 locals, 723 blocks, 0 OpPhi (all values through memory). The old module had 3,135 locals and 1,944 in the entry, so the translator changed the shape a lot while the -13 stayed.
- 21 functions have pointer parameters (32 pointer parameters, VariablePointersStorageBuffer capability); OpPtrAccessChain 61.
- Capabilities: Int64, Float16, VariablePointersStorageBuffer, Int8, Int16, ImageQuery, InputAttachment, StorageBuffer16/8BitAccess; ext SPV_KHR_8bit_storage. No Int64 ALU op, 21 Int64 converts, 761 dynamic vector indices with a 64-bit index (same count as the old module).
- Descriptors 27 (8 SSBO, 12 sampled image, 5 sampler, 2 input attachment), max binding 42. Input attachments: set 0 binding 41 / 42, InputAttachmentIndex 0 / 1; no binding collision. (The sampler-vs-attachment collision at binding 40 seen in the round-2 NEW module is gone; layout lists 40 = sampler, 41/42 = INPUT_ATTACHMENT, stage FRAGMENT.)
- 2 OpImageRead (fetch of colour 0/1), both in the entry.
- Entry Input loads (all in block 0, instruction index in the entry): Location 2 load@179 first use 421 (span 242), Location 3 @180 -> 1757 (span 1,577), Location 4 @181 -> 423, Location 5 @182 -> 1759 (span 1,577), Location 6 @183 -> 184 (span 1), FragCoord @185 -> 258, PointCoord @186 -> uses at 421..1759 (4 uses, span 1,573). Four varying/builtin values stay live across 240..1,580 instructions of a 473-block function.

vs (7,628 B) [V]: 1 function, 267 instructions, 18 blocks, 25 locals, VertexIndex only input (no vertex attributes), 8 SSBO variables of which FOUR different struct types alias set 0 binding 0 (legal only if compatible with one buffer; spirv-val does not flag it), outputs location 0..6 + Position (no PointSize). Pair: locations 2..6 match type for type (spv_iface_audit: no violation), locations 0 and 1 are written by the VS and not read by the FS.

Offline ladder on the current pair [V]: `examples/reduce-rows` on the Uber fs with the real VS writes 281 row files; spirv-val (vulkan1.2) accepts all 281. CH10 and CH11 differ by exactly the same 5 instructions as in the old module (OpLoad of the five Location inputs vs OpCopyObject of null constants), so the old CH10/CH11 flip is reproducible as a pair on the new module. Sizes: CH11 52,532 B (3,726 inst), IFC 36,280 B (2,190), IW1.all 36,836 B (2,216), PALL.CH10 36,808 B, XG354.null 122,144 B (7,311), RI8-equivalent XGnone.live 150,880 B (8,746), LKALL 99,896 B (5,349), HALL 154,924 B (8,756), FBKD 255,412 B.

## 3. Candidate causes narrowed on the host (all [H]; none excludes the others)

| candidate | host evidence | status |
|---|---|---|
| Framebuffer fetch declaration (input attachments / local read / ROAA flag) | old device rows: CH10/CH11 have no input attachment and still FAIL/BUILT by the load flip; IFC with attachments BUILT. New module carries the same property | not supported as the sole trigger [D+V]; FBKDL on the new pair would complete the check |
| Live Location-input loads x body size / structure (old-module CH10 vs CH11) | reproducible as an offline pair on the new module; four values live over 240..1,580 instructions | leading lead, mechanism unknown |
| Live range of the loaded varying (load at function start, use far away) | YSINK moves 4 loads next to their use (value-preserving, spirv-val OK on the real module). If the driver pays for the span, this row BUILDs; if it pays for the mere presence of a varying read, it does not | NEW, untested on a device |
| Pure size / instruction count | old: nulled inputs BUILT at 6,435, FAILed at 13,398; new module is smaller for the same shader (13,814 vs 20,189 inst) but still fails | threshold may exist; the XG/XU grid finds it |
| Interface linkage VS->FS | types/locations match; 4 different VS in the old data failed alike; d1 (real VS + stub FS) BUILT on the old pair | weak |
| VS-only issue (4 SSBO structs aliasing binding 0) | d1/IFB (real VS, no fragment stage) is the discriminator; the old VS did not alias; IFB for the NEW VS has no device result [N] | open, cheap to rule out: row IFB |
| Int64 / 64-bit dynamic index (761), pointer parameters (32), OpUndef (10), derivatives/sampling | same on old and on many BUILT controls; old matrix variants (index32, undef rows) all FAIL | low |

Things I looked for and did not find: no OpSpecConstantOp, OpForwardPointer, OpKill, barriers, atomics, recursion; no Workgroup/Private variables; no descriptor arrays; descriptor count 27 is not unusual; no binding collision in the fs.

## 4. Safe change added (default OFF) and its host validation

`lagfx_spv_variant_sink_input_loads` (src/vulkan/spv_variants.[ch]): an OpLoad of an Input variable whose uses all sit in ONE other block (no OpPhi use) is moved to just before its first use. Input is read-only, so the value is the same and the definition still dominates its use. On the real fs it moves 4 loads (Location 2 and 4 into block 19, Location 3 and 5 into block 134 - by the use-block list of the audit; FragCoord/Location 6 are used in block 0, PointCoord in two blocks, so they stay), size unchanged, spirv-val OK [V].
Wiring (all opt-in, normal path unchanged):
- variant-matrix row `o` (pipeline-repro --matrix);
- ladder group `y`, row YSINK (explicit group only: `groups=y`), real VS or stub VS;
- `lagfx_pipeline_build_fallback`: with `LAGFX_PIPE_FALLBACK_SINK_INPUT=1` the fragment module gets the rewrite in the existing single retry (only after a -13-class failure, as before). Default OFF; with the variable unset the code path is the old one.
Whether it helps an Adreno is NOT known. It is not a fix claim. A -13 -> BUILT result for YSINK would show the live-range mechanism; a FAIL excludes the span (not the load presence).
Not done: function splitting, constant folding, Int64 avoidance. None has host evidence pointing at it (Int64 ALU count is 0; the 64-bit part is the dynamic-index operand type, already covered by variant e which FAILed on the old module).

## 5. Device row priority (stock Qualcomm driver, current pair; at most 8; one row at a time reports in seconds, not the 30-60 s of a Turnip build)

Order = information per run. IDs exist in the offline manifest of the current pair; YSINK needs a library with this commit.

| # | row | what it is | read |
|---|---|---|---|
| 1 | R0V | original pair, real VS | FAIL = harness reproduces the app failure; BUILT = harness/app state difference, stop shader work |
| 2 | CH10 | all reductions, 5 Location loads live (52,532 B) | expected FAIL (old module) |
| 3 | CH11 | CH10 with the 5 loads nulled | BUILT confirms the old flip transfers to the new translator output; FAIL = it does not, the old ladder cannot be applied |
| 4 | IW1.all | minimal FS (36,836 B): the 5 inputs loaded and wired to the outputs, no body | FAIL = inputs/interface alone, body irrelevant (strongest); BUILT = body x inputs |
| 5 | XG354.null | CH10 reductions cut at block 354, inputs nulled (122,144 B, 7,311 inst) | old nulled threshold was 6.4k..13.4k inst: BUILT = size limit above 7.3k; FAIL = a size limit exists between CH11 and this |
| 6 | YSINK | original fs, 4 Input loads sunk to their use (value-preserving) | BUILT = live range of the loaded varyings; FAIL = not the span |
| 7 | FBKDL | all fbfetch removed (reads -> constants, attachments, layout entries and ROAA flag gone) on the full body | FAIL (expected from old rows) closes the reviewer's fbfetch hypothesis for the full module; BUILT would overturn the old reading |
| 8 | LKALL | all 14 loops skipped, dead code pruned (99,896 B, 5,349 inst), inputs live | BUILT = loop bodies are what the live inputs need; FAIL at 5.3k inst agrees with old CUT7 (6k) |
Also cheap and worth one run if row 1 or 3 surprises: IFB (real VS, no fragment stage) for the aliasing VS.
Run order: 1,3,2 (same module family), 4, 5, 6, 8, 7. Row 6 needs the new APK (group y); the others need only the ladder groups x/v/w already shipped (check that the shipped APK's ladder knows IW1.all and XG*: they are in group x since round 2).

## 6. Not checked
- Any device result for the current pair's ladder (none exists); any row of v/w/x/y on a device.
- Whether Adreno's driver limit concerns instructions, blocks, registers or varying live ranges: no Qualcomm documentation or driver source was used.
- The two unnamed BUILT rows of the old 119-row ladder; the raw ladder log.
- The shipped APK's ladder asset list (F: rows) for the current build.
- android/JNI code (not touched; no NDK).

## Ledger draft (item text for the integrator)
- Uber -13: host structure audit of the 255,588 B fs (56 functions, call depth 1, 473-block entry, 4 Input values live over 240..1,580 instructions, 761 64-bit dynamic indices, no binding collision) + `tools/spv_struct_audit.py`; CH10/CH11 flip reproduces offline on the current module (5 loads); added default-OFF `lagfx_spv_variant_sink_input_loads` (matrix row o, ladder row YSINK, LAGFX_PIPE_FALLBACK_SINK_INPUT=1). Cause NOT established; device priority list of 8 rows in docs/research/uber-13-host-analysis.md. Host-only.

## 7. Other shader-translation / pre-build refusals (coordinator request: list them, one frequent reason with fix candidate + host test)

Evidence read: `evidence/2026-11-28/shader-translate-failure.txt` (4 lines) is NOT a shader refusal: it is the host `llc` (LLVM 18, no `spirv64` target, bitcode "Malformed block") failing `translate vertex` in a unit test = environmental, same as the already recorded llc-version.txt [V]. The real refusal reasons come from the device logs in /mnt/user-data/uploads (`*g7_lagfx_*.txt`, 29 files; `grep` of WARN/ERROR lines, numbers normalised) [V]:

| # | reason (log text, normalised) | where / how often | status on the current code |
|---|---|---|---|
| 1 | `air2spv: module not translated: 64-bit data (i64 constant beyond 32 bits (0x807bff0000080092 / ...a49)) cannot be narrowed to 32 bits on a device without shaderInt64` + `arm64 translate: '<fn>' ... not translated (status -4, Int64 narrowing refusal)` + `translate_function refused ... no stub fallback` + `int64 lowering refused after narrowing refusal ...: unsupported 64-bit integer operation (SPIR-V opcode 251 / 77)` | 11 logs, ALL Adreno 730 (no shaderInt64), all older builds; ~31 module-level + 12 `arm64 translate` (ANXghfc/A2Xghfc, UberCompositeFragment, TimgA2Xhfcn_IsrcCcl) + 10 lowering-refused lines. The constants are constexpr-sampler state words (ledger: same family as the captured 0x807bff... words) | RESOLVED in the current library, host-verified here: the real Uber fs.bc (aircapture bundle pipefail_03e2450c8e2ad49e, 75,600 B) translates with narrowing ON: r=0, 412,424 B (wide 255,496 B), no Int64 capability, spirv-val OK for vulkan1.2 and vulkan1.1spv1.4 [V, new test below]. The two lowering opcodes in the old lines (251 OpSwitch literals, 77 dynamic vector index) were fixed by d2ec3ad / 1bc4416 [commit subjects]. Device result for A730 with the new build: NOT available |
| 2 | `pipeline-build: vertex input location 0 ... source buffer -1 offset 0: source offset unknown while other inputs have one ...; pipeline not built` | 10 logs, 38 lines (pso with AIR vs 43d3b13b + fs 4cd952bb etc.), the newest at 1795955018767 | fixed by `vin_pair_by_elimination()` (ledger item 105, 6 host unit tests); device effect not verified; zero occurrences in the 4 newest logs (1795969353072, 1795969796135, 1795970112184, 1795975331621) [V grep] |
| 3 | `translate_render_draw_indexed: using dummy_vb placeholder (Stage N vertex buffers not wired)` | 12 lines, 4 logs | not a refusal (placeholder, draws continue) |
| 4 | `mapped_unsupported by_site[8=N]` (create_image failure) | 118..9,714 per log | not shader related; ledger 1145/1200: follows DEVICE_LOST, cause of individual failures unknown |
| 5 | `guest surface: fourcc N refused (only BGRA / RGhA)` | 872 lines, all in logs before 1795950000000 | display surface, not shader |
| 6 | `airNspv: undef_used=K of M OpUndef ... no control flow affected` (trace) | 2,341 lines; values like 2/4, 2/2, 6/7 | translator coverage signal (X03), existing census tool tools/undef-census.py; not a refusal |
| 7 | other: `vk_init: shaderIntN not advertised by ICD` (1 line), `vkCreateGraphicsPipelines failed (-13)` (Qualcomm Uber, Sections 1-6 above) | | |

In the 4 newest logs the list of WARN/ERROR translation refusals is EMPTY; the only pipeline-level failure left is the -13 (3 lines in 1795969796135).
Host test for item 1: `tests/air-narrow-bc-unit.c` (meson test "air2spv Int64 narrowing of one given module"): `LAGFX_TEST_NARROW_BC=<fs.bc> LAGFX_TEST_NARROW_EXPECT=ok` fails when the module is refused under narrowing; passes (does nothing) when the variable is unset, because Apple modules are not shipped in the repo. The shipped fixtures `cxs_807bff*.air.bc` (19 constexpr-sampler words) are covered by the existing sweep (`air-int64-narrow-unit`: 211 fixtures, 198 narrowed, 13 refused for genuine 64-bit data; `LAGFX_TEST_LIST_REFUSALS=1` now prints each refusal with its reason; the 13 are shifts by >= 32, 64-bit atomics, i64 min/max/bitfield/saturate constants, i64 -> float convert beyond 32 bit). No translator code change was needed for item 1, so none was made.
