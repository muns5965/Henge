# Open-items register (미결 사항 관리대장)

Opened 2026-12-16 (ledger 566). Kept SEPARATE from followup-ledger.md: the ledger records work, this file records what is still open and why. One row per item; update the row, do not append a new entry for the same item.

Counting rule (planner, 2026-12-16): a document is not a result. Three numbers are kept apart: **omissions found** (an item recorded as investigated/decided that the product does not carry), **product-applied** (a commit exists AND the APK pin contains it), **device-resolved** (confirmed on the phone). Status words: 정상 반영 / 부분 반영 / 구현 후 미연결 / 근거 있는 보류 / 근거 없는 보류 / 결정 대기 / 원본 수정 누락.

Method of this first pass: keyword scan of every `##` section of the ledger (`ledger-marker-index.md`: 385 sections, 204 with at least one marker word - candidates only, resolved and open mixed) + source checks of the rows below + a comparison of the upstream Leviidev/Henge history after the fork point (173 commits). Each row says what was read THIS pass ("src") and what is only taken from the ledger ("ledger"). Entries not yet read in full are NOT classified.

## A. Rows (priority order)

| # | Item | First ledger ref | Original (upstream) | Current implementation | Status | Reason / release condition | Product (commit, APK pin) | Verification |
|---|---|---|---|---|---|---|---|---|
| 1 | 422f plane structure + per-plane change tracking | 28, 57, 605, 818 | 332f548 plane from record; 64727ea per-plane hash | module 403840f existed with 0 callers (818); per-plane path wired later; 541 raw + descriptor plane fields (lagfx db1cc31/0ad3018) | 부분 반영 | 541 whole-surface sampled path is device-unverified | lagfx 0ad3018 in APK c75b813c | host only; per-plane CPU-write test (lagfx 2e2e7d0) |
| 2 | Guest-named plane number vs plane actually used | 564 | 332f548: record +0x20 (v1) / +0x28 (v2) from the description start (= +0x24 / +0x2c from the record start) | src: plane picked from the Metal format only (`ms_plane_for`); the record's index was logged for 541 only | 구현 후 미연결 (selection) / log added | hold until the guest's index is seen non-zero on the device (new `g7-mapdesc ... record plane index`, next APK) or in an existing capture's serialized texture record | log in lagfx 2e2e7d0 (NOT in APK) | none |
| 3 | Barrier wait given up, consumer reads unfinished data | 58 | - | src arm64_completion.c: retry limit 20000, then LET_THROUGH, `barrier_timeouts++`; I did not find a test of what the consumer reads after the give-up (not exhaustively searched) | 근거 없는 보류 (policy decision never recorded) | Language-stage log had 0 timeouts, so not the cause there; decision needed: keep let-through, or hold the consumer; release: a host test of the consumer after a timeout | none | none |
| 4 | Render-target width / height / array length (+0x238/+0x240/+0x230) ignored | 537, 538 | - | src: no read of those offsets in arm64_*.c; target size comes from the attached texture (`rt_w/rt_h`) | 근거 있는 보류 (no Apple oracle, host test cannot show correctness) | release: a log-only comparison of the three fields with the attachment size on the device (NOT yet written; proposed for the next APK) | none | none |
| 5 | Tile render 0xa3 render-target array index | 534, 537 | - | src arm64_tile.c:461 counts `rt_index_ignored` when non-zero; all S26 log lines read 0 | 근거 있는 보류 | release: counter non-zero on a device | exists | counter only |
| 6 | Surface shared between mappings of the same guest memory | 564 | ce2b938 (Apple host: one host IOSurface + shared per-plane hashes per guest-memory key) | not compared in lagfx (msurf per mapping; `mapped_shared` counter exists); Apple `pvg_metal.m` of this branch lacks it | 결정 대기 / 원본 수정 누락 (Apple path) | needs a lagfx-side check: same guest pages under two mapping ids, does a GPU write through one show in the other | none | none |
| 7 | First visible pixel of a plane | 564 | ce2b938: compact plane record +0x08 | src devices/pvg_lite.c `hv_pvg_lite_desc_from_compact` (line 1343) ALREADY applies it for the macOS 14 compact layout (correction of ledger 564/lagfx doc round 1, which said unknown); macOS 15 0x400 layout: which field is the equivalent is unknown | 부분 반영 | release: plane-field dump from the device (`g7-422f-planes`) | in APK | none |
| 8 | 960x540 logical screen at the start | 558 | - | guest geometry confirmed (pass 50: 1920x1080 clear, quad 0..960x0..540); why the guest sees 960x540 unknown | 미해결 (진단 완료 일부) | candidate inputs to log: display size handed to the guest, logical vs physical, scale, rt fields (row 4), IOSurface size, final composite matrix; nothing forced | none | none |
| 9 | YCbCr sample zero (green) | 559 | 332f548 (green video = chroma plane never drawn) | raw 541 default in the diagnostic APK; direct path host-verified, via-intermediate unknown (C1) | 부분 반영 | device log + `g7-gpu-compute-kernel` hashes (next APK) | lagfx 0ad3018 in APK | host only |
| 10 | Apple host surface-change hash sampled 8 of 64 bytes | 565 | d3e365902d914135cefaf39bb7f16eb959ee7c78 (#244) | **ported** (Henge 7b944d13, Apple host path only; build of Apple code not possible here; `test_pvg_hash` builds and passes with gcc on Linux); Android lagfx path already hashes every byte (test guest-hash-coverage-unit) | 정상 반영 (Apple), Android n/a | - | Henge 7b944d13 (APK pin unaffected, Android does not build it) | host test only |
| 11 | Guest cursor image command | 487 | - | command meaning confirmed, no host overlay | 결정 대기 (adopt or not) | needs user decision | none | - |
| 12 | Depth/stencil mip / array / plane | 537, 538 | - | UNSUPPORTED by decision | 근거 있는 보류 | needs a guest that uses them | none | - |
| 13 | Depth bias slope non-zero | 538 | - | not verified | 근거 있는 보류 | no Apple oracle | none | - |
| 14 | Odd firstInstance / divisor combinations | 553 | - | partly implemented, partly refused | 부분 반영 | release: guest evidence | partial | host |
| 15 | Restore service not started -> warn and continue | (app launcher source) | - | policy open | 결정 대기 | user decision | none | - |
| 16 | FP16 rounding Metal vs Vulkan | (older) | - | stopped for technical limits | 근거 있는 보류 | no direction | none | - |
| 17 | Guest display-event mask vs delivered events (P0 data) | 337, 2727, 445-450 | upstream 0fa98dbb | S26 run 1797375777161 (cboot, read this pass): guest writes enable word 0xc (bit2|bit3) at +45.6 ms; display_events=OFF, ticks 0, +0x1014 read 6265 times, never non-zero; GPU channels idle (pend=0), execs 3021 -> 3022 over the last 10 s, tablet reports 185 delivered and consumed (xfer_events=185), keyboard 0 events (key_events=0). No cboot log I hold has display_events=ON: the OFF/ON comparison asked for in ledger 445/461 has never been run on a device. | 결정 불필요 / 기기 시험 대기 | one existing opt-in checkbox run (no code change, not forced): see report. Whether the Language-stage stop is a missing display event is NOT established | none | log read only |
| 18 | S23 test metallib = S26 real metallib | 564 | - | verified this pass: sha256 of `dump/lib_001f7eb4d1e963ee.bin` (S26 export 20261216-080257-161) and `tests/fixtures/real_vtmts_compute_s23.metallib` are both 9947f67d8b7fb8a91dc982d3dad4100b03630399a9a73089b9798012cf94c8b2 (14180 bytes); the 8 VTMTS function records of the dump index reference the same library hash | 정상 (확인 완료) | arguments, specialisation values, constant buffers, samplers and bindings per dispatch are still NOT shown identical | - | file hash |
| 19 | Guest plane number in the existing capture | 564 | 332f548 | verified this pass from `dump/index.txt` (50 mapped records, first128 = 20-byte record header + description; plane u16 at description +0x20 for v1): all 50 are plane 0 (BGRA/80 x30, 422f/541 x8, BGRA/123 x8, RGhA/115 x4). No R8/RG8 plane record exists in this capture. Row 2 stays open but is not a candidate cause of the S26 green L | 근거 있는 보류 (row 2) | - | - | capture read |
| 20 | tex_ref chain reading (C1) | 564 | - | RETRACTED: `res_history.txt` shows a ref slot is a recycled pool (the same ref is a 16 KiB buffer at one exec, a 3840x2160 texture at the next, recreated with new gen); only compute WRITES are recorded (12 `compute_w`), not compute reads. So "ref 12->10->7->6->13" does not show data flowing from stage to stage. The kernel identity (same library) stands; the chain does not | 진단 완료 (정정) | needs reads per dispatch with gen + mapping (new `g7-gpu-compute-kernel` / `pipe-local` carry hashes and spec values; per-dispatch read mappings still not logged) | lagfx 2e2e7d0 + later (NOT in APK) | - |
| 21 | VBL OFF/ON comparison on device | 445, 451, 461, 567 | pvg_lite.c `display_events_tick` | PLAN WAS RECORDED THREE TIMES (451: 'VBL ON changes the tick AND the swap cause signal', then 445/461) AND NEVER RUN: no step turned the plan into a device test, no owner/trigger was set. Approved now (review 11:15): existing checkbox only, no default change, no injection, no separate APK. Order: RAW + VBL OFF first (unless an equal-condition result exists), then the same APK/settings with VBL ON, detail value 0. An improvement under ON does not say whether tick or swap-cause did it. | not run on device |
| 22 | Barrier consumer data consistency | 567 | arm64_completion.c | Command order and stamp after a late producer: host-tested (phase 4a). Consumer pixel/buffer content (unfinished data read, previous-frame read, pixel equality, recovery) is NOT tested; the test only looks at stamps. Needs a Vulkan image/buffer consumer test. | order verified / data UNVERIFIED |
| 23 | g7-pass-rtfields identifiers | 567 | lagfx b2cccc7 | Now logs task, pass, swap_events, colour0 ref and mapping, and reports when its 24-entry table is full. Log only, not in any APK yet. | host verified / not in APK |
| 24 | Ledger scanner coverage | 567 | tools/ledger-items.py | Added `L<n>` item form and markers (not started / unresolved / unsupported / not evaluated / not compared / not verified / not tested). Marker hit counts rose (sections 281, items 111 of 386/198); hits are candidates, not open items. Splitting several tasks inside one number and linking follow-up resolutions is NOT done. | tool improved / classification pending |
| 25 | Green L geometry | 569 | lagfx docs/s26-green-l-tile-geometry.md | MEASURED on existing capture id=78: 231424 px = 1920x1080 - 1792x1024 - 128x56 (top 56 rows x 1792 + right 128 cols x 1024 rows; top-right corner not green); equals the 512-tile remainder (256x112 at half size). Built before any Android display step. | diagnosed (host) |
| 26 | Second stage (fmt 53 R32Uint read as half) | 569, P1 | docs/p1-r32uint-half.md | Already noted as 'not examined' in the margin doc (exec 31). Same strip colour in the old run (541 skipped) and, per reviewer, near-equal in the new run: candidate, UNVERIFIED. P1 stays default OFF; raised to a verification target (no module-wide force-enable). | open / not implemented |
| 27 | New-run export (114334-293) | 569 | - | Not held in this session; the new-run numbers (28/12/11 x4, ids 64/179) are the reviewer's. Needed only if existing data cannot answer; no new device run. | missing input |

Rows 11-16 come from the planner's list and ledger scan, not re-read this pass.

## B. Upstream (Leviidev/Henge) after the fork point 17e9ed9: 173 commits

Fork-point note: ancestry is NOT a reliable test (this branch carries upstream's content in rewritten form, e.g. the compact-driver path, SCTLR bits and CNTVOFF exist here without being ancestors). Presence below is by content.

Counts by files touched: iOS app 60, engine/GPU/boot/devices 46, other 46, docs/tools/CI only 21. Only the graphics/display/boot/sync-relevant ones are classified; the iOS-UI, Mac-app and touch-input commits are not relevant to this port and are not individually audited.

| Upstream commit | What | Here | Class |
|---|---|---|---|
| 332f548, 64727ea | plane from record; per-plane hash | present (ancestors); plane-from-record not in lagfx (row 2) | 부분 반영 |
| ce2b938 | first visible pixel; shared host surface | first visible pixel present in desc_from_compact; sharing absent (Apple) / unchecked (lagfx) | 부분 반영 / 결정 대기 |
| d3e3659 | full-byte hash | ported 7b944d13 | 정상 반영 |
| 1f0c0c60, 73a9315a (macOS 14 compact descriptors, x420/420f video surfaces) | compact descriptors present (`old_driver`); `x420`/`420f` fourcc handling: no match in lagfx src | 미구현 for 'x420'/'420f' in lagfx (macOS 15 guests use '422f'; whether this guest ever sends them is unknown) | 근거 없음/미확인 |
| 623d9f11 (macOS 13 driver: command 0x37 replay, texture type 3) | not present | macOS 13 only; target guest is macOS 15 | 근거 있는 보류 (not our guest) |
| 0fa98dbb (HV_PVG_VBLANK refresh events, off by default) | CORRECTED (round 2): present in equivalent form. devices/pvg_lite.c `display_events_tick` delivers bit0/bit3 (`en & 9u`), +0x100 atomic OR, IRQ, gated by `display_events_on()`, default OFF; host tests and a source comparison exist (ledger 337, 2727). Round 1 searched for the env name only. | 정상 구현 (opt-in, default OFF); forced/default-on injection stays forbidden |
| f512e8d9 SCTLR ITD/SED, 8bde8134 + cf0b231c CNTVOFF | present | - | 정상 반영 |
| fc586676 (xHCI slot id outside 1-8 -> Slot Not Enabled) | absent (no match) | safety fix; not yet read for whether an Android path hits it | 원본 수정 누락 (미평가) |
| ddef6e56 (switch-flush check 1 in 128) | absent (no match) | performance only | 미평가 |
| c7f42798 (JIT reads TCR_EL1/PAR_EL1/PAN inline) | PAN present (17 matches); not compared in detail | performance | 미평가 |
| 4b1d59c0, 54b18a87, 292b3d87, 6aefa035, 89aec21b, 9baaecad, e23c95c2 | iOS 17 triple, GPU trace, instant resume, restart | iOS/Apple host features | n/a for Android |

## C. Counts (this pass; planner rule: do not count documents)

Product reflection is split in four (an item can be in one and not the next):

| Measure | This pass |
|---|---|
| Apple host source applied | 1 (d3e3659, Henge 7b944d13) |
| Android product source applied (new) | 0 |
| Android APK containing it | 0 (lagfx logs added after APK c75b813c are source-only) |
| Independent host regression test | 1 (test_pvg_hash gcc/Linux; the same hash coverage on the lagfx side: guest-hash-coverage-unit) |
| Resolved on the device | 0 |

Omissions found (confirmed in source): **1** (d3e3659 in the Apple path). Relevant-but-unconfirmed (present upstream, absent here, need not apply): fc586676 (xHCI slot id), x420/420f, ddef6e56, guest plane number selection (row 2: no evidence in the capture it matters). Counted separately; not added to the confirmed number. Retracted: VBLANK (it existed), first-visible-pixel (applied for the compact layout), C1 ref chain (not valid).

Not done: item-level classification of the ledger (385 sections hold numbered items inside them: e.g. the section at line 2450 contains items 297-338; the next scan unit must be the numbered item / technical task, not the `##` heading); rows 11-16 source checks; upstream commits marked 미평가.
