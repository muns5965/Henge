# RefTest stage 3: priority batch P1 to P6

Status: IMPLEMENTED IN SOURCE, NOT COMPILED, NOT RUN.

- **Not run on any device.** No iPad, iPhone or Mac has executed this batch. No Apple GPU result is claimed here.
- **Swift and MSL not compiled here.** This Linux host has no Apple SDK, no `swiftc` and no Metal compiler. Only the plain-C part (`Core/rt_s3.c`) and its host test were built and run.
- **CI compile needed** (the `build-reftest-ipa` workflow on a macOS runner) before the batch can be called compiled.
- **The iPadOS version must be recorded from the device at run time.** `stage3/capability.json` takes `os_version` and `machine_identifier` from `UIDevice` and `uname` at run time; this document does not state any version.

Synthetic reproduction, not guest command replay. The tests use our own MSL on our own synthetic inputs. They say nothing about what the guest sends to the host.

## Where the code lives

The RefTest harness is in the Henge repository (`ios/RefTest/`), not in lagfx. This branch is `m1-ipad-priority` in Henge, and this document is `docs/metal-stage3-priority.md` in that repository. lagfx `src/` is unchanged and `LAGFX_422F_RGB541` is not touched.

| file | lines | role |
|---|---|---|
| `ios/RefTest/App/Stage3/S3Priority.swift` | 271 | P1 to P6 Swift (Metal calls, not compiled here) |
| `ios/RefTest/App/Shaders/s3_priority.metal.txt` | 54 | six compute kernels plus a full-target render pair (MSL, not compiled here) |
| `ios/RefTest/App/Stage3/S3Harness.swift` | +1 | one call, `S3Priority.run(e)`, after the T5 group |
| `ios/RefTest/Core/rt_s3.c` | +58 | expected values P1 to P6, plan count |
| `ios/RefTest/Core/rt_s3.h` | +14 | declarations for the above |
| `ios/RefTest/tests/test_s3.c` | +31 | host checks of the expected values (hand-checked numbers) |

Results go to `stage3/<test>/<id>.bin` in the existing results ZIP, and into the existing `manifest.json`, `capability.json`, `hashes.txt` and `summary.txt`. The test folders are `p1half`, `p2view`, `p3ycc`, `p4bound`, `p5addr` and `p6premul`. Every case records the observed bytes, not only PASS or FAIL. Every case runs twice and records `det` (1 identical, 0 differ).

## What each test answers, and what it cannot

Class meanings follow `rt_s3.h`: `documented` (a stated rule; a mismatch is informative), `observed-hardware` (report only), `undefined` (never compared).

**P1, r32Uint sampled as half** (`p1half`). Answers: what this device does when a `texture2d<half>` is bound to an r32Uint texture. The control `r32uint-read-control` records the same texels read as `uint`, so a zero output can be told apart from a failed read. Recorded as `observed-hardware`, no expected value. A pipeline-creation failure or a command-buffer error is recorded as the observation. Cannot answer: whether Metal validation or the OS would reject this in a shipping app, or what the guest's shaders do with integer textures.

**P2, texture view reinterpretation** (`p2view`). Writes through the native `rgba32Uint` (or `r32Uint`) texture, reads the same memory through a view of another format, and records the raw bytes. `rgba32Uint` to `rgba32Float` (same 16 bytes per pixel) and `r32Uint` to `bgra8Unorm` (4 bytes) produce byte records. `rgba32Uint` to `rgba16Float` and to `bgra8Unorm` differ in size. Each either returns a nil view, recorded as a skip with the observed refusal, or produces a readback with no expected value. Expected values for the same-size pairs are the bytes written. Cannot answer: view legality for other pairs, or what a real guest texture view does (the guest's view tags are not seen here).

**P3, YCbCr BT.601 full range** (`p3ycc`). Two records: one conversion, and the first output converted again. Inputs are 45 grid points, including (0,0,0) and (0,128,128). Expected values come from the equations in `rt_s3.c` (not from lagfx): (0,0,0) gives (0,135,0) and (0,128,128) gives (0,0,0); the double conversion of (0,135,0) is (0,89,12), which the host test checks. Tolerance `lsb:1`; `observed-hardware`, report only. The maximum absolute difference is written in the manifest `cmp` text ("max diff"). Cannot answer: which YCbCr matrix or range the guest's video path uses, or whether the guest's conversion happens in a shader at all.

**P4, rgba32Uint view write with a smaller dispatch** (`p4bound`). Starts the 8x8 texture at a sentinel (CPU `replace`), dispatches 5x5 threads through an identity view, and records all 1024 bytes. Texels outside the dispatch must keep the sentinel. Class `documented` (threads outside the grid are not executed). Cannot answer: out-of-range behaviour for a dispatch larger than the texture, or what a guest draw with a different thread count does.

**P5, sampler address modes on a uniform source** (`p5addr`). Four nearest-filter records on a 4x4 rgba8 uniform source: clamp-to-edge (`documented`), clamp-to-zero, border transparent and border opaque white (`observed-hardware`). Point 0 is inside; points 1 to 7 are outside. Overlap: the existing T3 sampling already covers clampToZero and the border colours on five formats; the only new case here is clamp-to-edge and a uniform source. Cannot answer: linear filtering at the edge, or any format other than rgba8.

**P6, alpha versus premultiplied alpha** (`p6premul`). A text-mask-like coverage (0, 32, ..., 255 across x) over a known background (20,40,220,255), in three configurations: straight colour with SOURCE_ALPHA; premultiplied colour with ONE; straight colour with ONE (a deliberately wrong pairing). Expected values from `rt_s3p_blend_expect`, tolerance `lsb:1`. The straight SOURCE_ALPHA case has alpha `a*a + (1-a)`, not 1; the host test checks this. Overlap: T1 already covers the blend-factor matrix; this adds the text-mask-like source and the wrong-pairing case. Cannot answer: how a guest's text rendering arrives at the host, or the colour space of its glyph masks.

## Four-state classification

The four states are 정상 구현 (normal implementation), 임시 안전조치 (temporary safety measure), 진단 완료 (diagnosis complete) and 미구현 (not implemented).

| item | state | basis |
|---|---|---|
| C expected values P1 to P6 (`rt_s3.c`, `rt_s3.h`) | 정상 구현 | host-tested on Linux with gcc under ASan/UBSan (`run_s3.sh`, 122 checks pass) |
| Swift and MSL for P1 to P6 | none of the four fits an unverified item; not counted as 정상 구현 | written, not compiled, not run; needs CI compile and a device run |
| device behaviour P1 to P6 | 미구현 (not run) | no device run; recorded only when the user runs it |
| 임시 안전조치 | none added | errors are recorded as observations, not worked around |
| 진단 완료 | none claimed | no device result exists for this batch |
| FBF (framebuffer fetch order beyond T5), A2Xghfc, fmt 541 direct access | 미구현 | out of scope for this round, as instructed |
| `LAGFX_422F_RGB541` | not enabled, untouched | forbidden for this round |

## Verification on this host

- `bash ios/RefTest/tests/run_s3.sh <dir>`: "ALL PASS: 122 checks, 0 failed" and the independent Python readers (sha256, half floats, coverage rectangle rule, fb-fetch recurrence, manifest/ZIP consistency) pass. The baseline before this change also passed.
- No Swift, Metal or MSL was compiled. No device was used.

## Open items

1. CI compile of `S3Priority.swift` and `s3_priority.metal.txt` on the macOS runner.
2. Device run on the iPad (the user). Record `os_version`, `machine_identifier` and `device_name` from `capability.json` with the results.
3. The existing stage 3 fixture (`tests/fixtures/metal-ref/a17pro-ipados27.3/stage3/`, run 2026-12-13) has no P1 to P6 folders. A new run must go in its own directory beside it (the fixture README's rule 4).
4. The expected values are claims from the stated equations, not Apple data. The P3 and P5 border results are report-only until the user decides otherwise.
5. P2 view pairs beyond the four listed, and linear-filter P5 cases, are not covered.
6. FBF, A2Xghfc and fmt 541 direct access are not done.
