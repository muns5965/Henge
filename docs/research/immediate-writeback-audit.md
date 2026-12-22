# 즉시 쓰기(IMMEDIATE write-back) 감사 (LAGFX_ARM64_MAPPED_WRITEBACK=1)

Source audit plus one host reproduction test. Repos: Henge branch `agentAU` (base 2d311437), libapplegfx-vulkan ("lagfx") pinned SHA 1773a7d (`git archive`, read only; the working tree of the repo at branch `fix-strip-restart` differs only by a test file). Line numbers below are for that SHA.
This document replaces one claim of `docs/research/guest-memory-write-audit.md`: that audit lists `LAGFX_ARM64_MAPPED_WRITEBACK=1` as "default off, not set in the failing run" (its table row 18). In the real failing runs (clone-006 run 672 and run 895) it WAS active. Nothing here uses probability numbers; every statement carries one of three labels.

Facts taken from the task (device counters, not re-verified here): run 672 `mapped_written_back=620`, `mapped_bytes_down=11,864,690,688`, `mapped_created=432`, `mapped_shared=7`, `mapped_remapped=0`, `wb_dirty=0`, `swap_idle_flushes=0`, `swap_deferred=0`, `swap_flushed=0`, `wb_retry_owed=0`, cumulative write-backs 8 / 111 / 264 / 500 / 615 at 20 / 30 / 40 / 50 / 60 s; WindowServer crashed at about 57 s with a malloc free-list checksum failure.

## 1. 결론 요약 (Findings by label)

### DEMONSTRATED (by the host test `tests/test_lagfx_immediate_wb_reuse.c`, ASAN+UBSAN, lavapipe, or directly by source with line references)

- D1. Immediate mode writes the WHOLE visible surface (`w*h*bpp` bytes, every row) after EVERY exec that lists the surface with flag 2, even when that exec drew nothing (test C1: a Load-only exec wrote 20480 of 20480 bytes). No dirty-row logic runs by default (`wbd_mode()` is 0 unless `LAGFX_WB_DIRTY=1/2`, `arm64_resources.c:220-223`; `ms_record_down` then takes the `!real_band` branch, whole image, `1292-1295`; `ms_finish_down` calls `lagfx_guest_surface_xfer` with `down_all`, `1529-1530`).
- D2. The host content of the surface can be OLDER than what the guest CPU wrote since the last pull. The guest tells the host only through resource flag 0x01. Test C1: a guest-CPU pixel written without flag 1 was overwritten by the GPU image by a flag-2 no-draw exec. By design under the flag rules (`arm64_resources.h` "Flag rules"), but in immediate mode the exposure is every flag-2 exec instead of only flag-4 / synchronize.
- D3. There is NO ownership or generation check between the write and the guest allocator. `cb_write_memory` (`devices/pvg_lagfx.c:236-251`) checks only that `hv_phys_ptr` finds RAM (`lagfx_ptr`, `174-192`), then `memcpy` (or one release store for an aligned 4-byte cell) and `hv_dma_written` (`core/machine.c:549`, invalidates JIT pages only). The library side checks only descriptor and page-list identity (`ms_finish_down`, `arm64_resources.c:1470-1478`). Test C2b: after the guest "freed" the surface and filled the four surface pages with a canary, with the descriptor and the page list left unchanged, an exec that listed the object overwrote 20400 canary bytes. `mapped_remapped` did not move, i.e. the identity check passed.
- D4. The release (0x25 -> `lagfx_a64_res_forget`, `channel_compute_dispatcher.c:225`) is not a tombstone. Test C3b: after the release, an exec naming the same ref re-created the object from the guest object-table entry (still readable) and overwrote the canary again. Protection after 0x25 therefore rests on the guest never naming the ref again (or clearing the entry).
- D5. lagfx never learns about the guest's mapper unmap. The iosurface mapper ring op 2 is handled in `devices/pvg_lite.c:1566-1592` (`do_mapper`) and forwarded only to the Metal backend (`1588`: `if (e && e[0] == 2 && p->be->unmap) p->be->unmap(p->metal, e[1])`); with lagfx (Android) there is no `p->metal`, so nothing reaches the library, and the table entry's present bit is read live by `hv_pvg_lite_surface` (`1351-1356`) but nothing here clears it. No lagfx shell callback carries "mapping released" (`device.h:47-52`: only `display_command`, `get_surface_desc`).

### PLAUSIBLE (consistent with the sources and counters, not shown on a device)

- P1. The immediate path is the only guest-RAM writer that was busy in the failing window: 620 write-backs, 11.9 GB, 500 of them between 40 s and 50 s, with the other triggers at zero (`swap_*`, `wb_retry_owed`, `wb_dirty`). `mapped_remapped=0` means the identity check passed on every one of the 620 writes (descriptor fields and page-list contents never changed between pull and finish).
- P2. A write-back to pages the guest no longer owns needs three things: (a) a flag-2 listing of a surface whose IOSurface the guest already released, (b) a descriptor slot and page list that still read as before, (c) the guest allocator having handed those physical pages to the heap. (b) is what D5 permits. Whether the real guest ever lists a released surface (stale resource list, ref reuse across tasks sharing a mapping id: `mapped_shared=7`) or leaves the slot / list intact is NOT known. Candidate shapes: an exec still recorded or in flight while the guest drops the IOSurface; a mapping id reused for a new IOSurface of the same size and format whose old object still lives (the registry matches on mapping, w, h, fourcc, plane only: `1605`), with the new page list hashing the same.
- P3. Volume itself is a hazard: 19 MB average per write is a full-surface memcpy at DRAM speed on a thread holding `lagfx_mu`; a guest CPU thread working in the same surface sees torn frames, and the guest CPU's own writes into live surface pages (D2) are lost. This can damage pixels; by itself it cannot produce a malloc header change unless the surface pages overlap heap (not shown).
- P4. Guest-declared geometry is trusted: `alloc` and the page list come from the guest's own descriptor. If the guest declares a larger allocation than it owns, the host writes there (not refutable from the host side).

### REFUTED (test or source)

- R1. Blind or asynchronous writes to reused pages by other activity. Test C2a: with the canary in place, execs on another surface, display swaps (`lagfx_a64_res_display_swap`), the idle present (`lagfx_a64_res_present_idle`) and a poll did not touch it. In immediate mode `owed` stays false unless a write-back FAILED (`2872`: "immediate mode owes nothing unless a write-back failed"; device counters `wb_retry_owed=0`, `swap_idle_flushes=0`).
- R2. Writes after a proper release unless the ref is named again. Test C3a: after 0x25 on the last object the registry is empty (`lagfx_a64_res_display_note == 0`) and swaps / idle / other execs write nothing.
- R3. Writes to old pages after the descriptor or page list changed. Test C4: the finish compares `page_list_gpa, alloc, first_offset, npages, row_bytes` and an FNV hash of the page-list contents (`ms_list_hash`, `1096-1108`; check at `1469-1471`); the write is dropped (`mapped_remapped` +1) and the new pages are not written at the first sighting either (`id_pend`, `1475-1478`). Residual: the second sighting adopts the new mapping if the new pages hash the same as at the first (`ms_pend_untouched`, `1422`); a canary placed BEFORE the first sighting is overwritten at the second (documented "window 1", `1334-1348`). Not in the failing run: `mapped_remapped=0`.
- R4. Writes past the visible row width or past the last row. Test C1: row padding (bytes `w*bpp .. row_bytes`) and pages beyond `first + row*(h-1) + w*bpp` kept their content. Source: only `w*bpp` bytes per row are copied (`surface_writeback.c:99-107`), the decode requires `first + row*(h-1) + w*bpp <= npages<<14` (`surface_writeback.c:38`), `npages` from `alloc` rounded to 16 KiB (`36`), and the copy loop re-checks `off + c <= total` and `pg < npages` per chunk (`102`).
- R5. Page-size confusion. The library uses 16 KiB pages throughout (`LAGFX_SURF_PAGE_SHIFT 14`, `surface_writeback.h:28`; chunk = `0x4000 - (off & 0x3fff)`, `surface_writeback.c:98-100`); the first and last partial page are handled by the chunk clamp; a cross-page row is split per page. Page-list entry `(ent & ~1) << 12` is a guest-physical address of a 16 KiB page, which is correct for the guest's 16 KiB pages. The only 4 KiB logic is `wb_diff_copy` (`pvg_lagfx.c:215`, `G7_LAGFX_WB_DIFF`, default off), which compares chunks inside one write and never widens it.
- R6. The write racing the guest's completion. The stamp of an exec is held until `exec_finish` (including write-back) reports DONE; on PENDING the stamp waits for `lagfx_a64_res_poll` (`arm64_exec_run.c:3352-3366`). So a write-back happens before the guest is told the exec is done.

## 2. 즉시 쓰기 경로 추적 (Trace, end to end)

1. Switch: `mapped_wb_on_render()` is true iff `LAGFX_ARM64_MAPPED_WRITEBACK` is exactly "1" (`arm64_resources.c:46-49`, read from the environment at every call). `=swap` is the other mode (`52-55`); the two are exclusive.
2. Recording (`lagfx_a64_res_end`, `2653-2663`): for each resource of the exec list, `flags & 4` -> `ms_record_down`; else `flags & 2` and an `ms` (mapped surface) and immediate mode -> `ms_record_down(m, cb, ms, gen)`. A surface listed twice in one exec is recorded once (`down_gen == gen`, `1250`). `ms_record_down` returns false when the surface is not `host_valid` (`1250`).
3. `ms_record_down` (`1248-1318`): with no G1 / no dirty tracking it records ONE `vkCmdCopyImageToBuffer` of the whole image into the staging buffer (`ms->stage`, tight rows `w*bpp`, `1293-1296`). `down_all = true`.
4. GPU done -> `exec_finish` (`2590-2608`): `flags & 2` + immediate mode -> `ms_finish_down(p, ms, gen)` (`2598`); flag 4 and the rest go through the same function (`2600`). This is per listed resource, in the same exec, before the stamp.
5. `ms_finish_down` (`1463-1609`): `down_pending`/`down_gen` match; the descriptor is RE-READ now (`ms_desc` -> `ms_desc_m` -> shell `get_surface_desc`, `957-968`; Henge side `cb_get_surface_desc` `pvg_lagfx.c:310-320` -> `lagfx_surface_hook` `pvg_lite.c:1870-1884`, which re-reads the live mapper table slot, present bit checked in `hv_pvg_lite_surface`, `1351-1356`). The decoded `gs` must equal the mirror's `w, h, fourcc, plane` (`1469`), else the mapping is dropped (`ms_drop_mapping`). Identity (`id_pl, id_alloc, id_first, id_np, id_row, id_hash`) must equal what the last pull recorded (`1470-1471`); different = write dropped (first sighting) as in R3.
6. `lagfx_guest_surface_xfer(..., to_guest=true)` (`1529-1530`) -> `lagfx_guest_surface_xfer_rows` (`surface_writeback.c:81-115`): reads the page list from `gs.page_list_gpa` again (`94`: 4 bytes x npages, a fresh malloc each call), then for each row copies `w*bpp` bytes per 16 KiB chunk via `shell->write_memory` (`107`) = `cb_write_memory`. A missing page (present bit clear) is skipped and counted; nothing else is validated.
7. Counters: `mapped_written_back++`, `mapped_bytes_down += st.bytes` (`1532`), where `st.bytes` is the bytes actually stored. Afterwards `guest_stale=false`, `owed=false`, `ms_baseline`.

What is cached and for how long: the DESCRIPTOR and PAGE LIST are NOT cached for the write; both are re-read from guest memory at each finish (D5 consequence: whatever the guest memory at the slot and at `page_list_gpa` still holds is what is written to). Cached: the identity snapshot taken at the last pull (`id_*`, `1183`), the mirror image, the staging buffer, the registry entry (by mapping id).
Invalidation: 0x25 -> `lagfx_a64_res_forget` -> object freed; the `ms` (surface mirror) leaves the registry only when its last object is freed (`msurf_unref`, `489-491`; `refs` incremented per object, `1651`). Task destroy -> `lagfx_a64_res_drop_task` (`arm64_exec_run.c:654`). 0x38 / 0x44 (REDEFINE of the task root): objects are rebuilt at the next lookup (`root_changed`, `1864`) but the `ms` stays registered and is adopted by the rebuilt object (see the comment of `arm64-mapped-pay-last-unit.c` case (b)); a changed root does not by itself drop a write to the surface. 0x20: the object table is re-read at lookup and `o->entry` compared; it does not touch the `ms`. Mapper unmap (op 2): nothing (D5). Descriptor / list change: only the finish-time identity check (R3).

### 평균 쓰기 크기가 약 19 MB인 이유 (Why 19 MB per write)

- Every write-back is a full surface (D1). Run 672: 11,864,690,688 B / 620 = about 19.1 MB each. A 3840x2160 BGRA surface is 33,177,600 B and 1920x1080 is 8,294,400 B, so the average is what a mix of full-surface writes of display-size surfaces gives. The counters alone do not tell which surface sizes were written; no per-surface log exists in the counters given. [UNVERIFIED which sizes]
- Whole-surface regardless of what the GPU touched: dirty tracking is off (`wb_dirty=0`), G1 (skip-if-unchanged) is off by default (`227`), `LAGFX_WB_DIRTY_DIFF` is off.
- Rate: 500 write-backs between 40 s and 50 s = about 1.1 GB/s of guest-RAM stores from one host thread while two vCPUs run.
- The write is not beyond the guest-declared surface length (R4): it is the declared surface, many times.

## 3. 원본(Metal/Henge x86) 동작과의 차이 (Comparison with the original)

Sources used: `devices/pvg_metal.m`, `devices/pvg_lite.c`, `docs/research/guest-ram-and-metal-memory-sharing.md` (sections 4 and 5). No external source was read.

| Aspect | Original Metal path (macOS) | lagfx immediate mode (Android) |
|---|---|---|
| What is rendered into | a texture over a no-copy buffer over a `vm_remap` alias of the guest pages (`pvg_metal.m:822-880`, `915`, `957`); draws land in guest pages in place | a device image + a host staging buffer; the guest pages are written by a CPU memcpy of the staging buffer |
| Range written | only pixels the draw covers (coverage), nothing else | the whole surface, every row (D1) |
| When | at the moment of the draw; the guest is told by the stamp after the command buffer completes (`pvg_metal.m:1819-1836`) | after EVERY exec that lists the surface with flag 2, before the stamp |
| Frequency | per draw, no extra copies | per exec x per listed surface |
| Page list | read ONCE at surface creation (`pvg_metal.m:851-866`); `refresh_pages()` compares with the guest's table on every exec and rebuilds (`doc 4.4`) | re-read from guest memory at every write (`surface_writeback.c:94`) and compared by identity |
| Unmap | `hv_pvg_metal_unmap` drops the surface entry (`pvg_metal.m:2530-2552`), driven by mapper op 2 (`pvg_lite.c:1588`) | no signal at all (D5) |
| Display swap | does not write the surface; `display_swap` reads the surface for the frame snapshot (read only) | in `=swap` mode the swap pays an owed surface; in immediate mode the swap writes nothing but retries failed write-backs |
| Guest-CPU writes into the surface | seen directly by the GPU (same memory) | only after flag 0x01; otherwise overwritten by a flag-2 write-back (D2) |
| Residual hazard acknowledged by the original | its own comment: a GPU still writing pages the guest freed and reused would corrupt guest memory (`pvg_metal.m:214-217`); accepted | same class of hazard, plus a much larger write volume |

The original also writes planar (video) surfaces only guest -> host. The x86 / legacy display code in `pvg_lite.c` reads the surface (`decode_surface`, `live_surface_in_lock`, `375-420`, `540-620`) under the device lock and never writes it. Differences in timing, range and frequency are therefore: original = coverage-sized, in place, at draw time, unmap-aware; immediate = full-surface, per exec, unmap-blind.

## 4. 게스트가 페이지를 해제·재사용할 수 있는가 (Lifetime and protocol)

Commands that carry release information:
- 0x25 remove ref (`channel_compute_dispatcher.c:210-248`): frees the mirror object; the `ms` goes with its last object.
- Task destroy (`arm64_exec_run.c:654`), 0x38 / 0x44 redefine: object rebuild (see section 2).
- Mapper ring op 2 (iosurface MMIO window, `pvg_lite.c:1566-1592`, doorbell `+0x1018` at `1837`): the only protocol message that says an IOSurface mapping is gone. Not forwarded to lagfx. Whether the guest also clears the table entry is NOT known from the repo.
- Display ops 1 / 2 / 8 reach `cb_display_command` -> `hv_pvg_lite_command`; none is a release.

So lagfx can keep a mirror of a mapping the guest released (as long as an object over it lives) and, with a still-readable slot and list, write to it (D3/D5), if and only if an exec names it (R1/R2). The host will not write a surface nobody names (R1).

Page-size and geometry (R4/R5): the guest page is 16 KiB, the host RAM lookup is flat (`hv_phys_ptr`), one `write_memory` never spans a 16 KiB page. `stride*height` versus `alloc`: the decode requires the last pixel to lie inside `npages<<14`; `ms->w/h` are the mirror's own (checked equal at finish). Tail of the last partial page and row padding are never written.

## 5. 호스트 재현 테스트 (Host reproduction test)

Files: `tests/test_lagfx_immediate_wb_reuse.c`, `tools/lagfx-immediate-wb-test.sh`. The test includes the library's own harness `tests/arm64-mapped-unit.c` (fake guest RAM as flat memory, a fake mapper table / `get_surface_desc`, lavapipe) and runs the real library code (`ms_record_down`, `exec_finish`, `ms_finish_down`, `lagfx_guest_surface_xfer_rows`). The shell `write_memory` is the harness's bounds-checked memcpy; Henge's `cb_write_memory` has the same property (bounds only) but is not part of this binary. The ARM64 vCPU/guest is not involved: the "guest" is the test.
Build: the library at 1773a7d, `meson setup <dir> -Dtests=false -Db_sanitize=address,undefined -Db_lundef=false` and `ninja libapplegfx-vulkan.a` (about 40 s on 2 cores, in `/dev/shm`), then `LAGFX_SRC=<src> LAGFX_BUILD=<dir> tools/lagfx-immediate-wb-test.sh <out>`. The test itself compiles in about 4 s and runs in about 1 s under ASAN+UBSAN (no sanitizer report; no validation-layer message).
Result of this run (all cases as expected; the test fails if behaviour changes, e.g. if an ownership check is added):

| Case | Setup | Observed | Label |
|---|---|---|---|
| C1 | immediate mode; exec with flag 2 clear, then guest CPU pixel without flag 1, then a Load-only flag-2 exec | whole surface written (20480 B of 20480 B) even for a no-draw exec; row padding and pages beyond the surface untouched; CPU pixel overwritten | DEMONSTRATED (D1, D2), REFUTED (R4) |
| C2a | pages filled with a canary, descriptor and list unchanged; no release; execs on ANOTHER surface, display swaps, idle present, poll | canary intact | REFUTED (R1) |
| C2b | same, then an exec that lists the surface again | 20400 canary bytes overwritten; `mapped_remapped` unchanged | DEMONSTRATED: missing release / ownership check (D3, D5) |
| C3a | 0x25 release first, then canary, then other activity | canary intact; registry empty | REFUTED (R2) |
| C3b | after the release, an exec names the ref again (object-table entry still readable) | object re-created, canary overwritten | DEMONSTRATED as property (D4); depends on the guest |
| C4 | descriptor re-pointed to another page list, old pages filled with a canary | old pages intact, new pages not written at the first sighting, `mapped_remapped` +1 | REFUTED (R3) |

What the test does NOT show: that the real guest lists a released surface, or leaves the slot and list intact after release. Those are the open links of P2. C2b and C3b are what the library does if the guest does that; they are not evidence that it does.
The missing check, named: no "mapping released" signal reaches lagfx (D5), and neither `ms_finish_down` nor `cb_write_memory` has a generation or ownership test for the destination pages.

## 6. 읽기 전용 진단 설계: 쓰기 섀도 장부 (Write-shadow ledger, design only, not implemented)

Scope: only the `cb_write_memory` choke point (`devices/pvg_lagfx.c:236-251`), default OFF (`HV_LAGFX_WLEDGER=1`, same style as `HV_LAGFX_WB_DIFF`, `pvg_lagfx.c:203-211`), no behavioural effect. `wb_diff_copy` calls `hv_dma_written` itself and is a second exit of the same function; the ledger records at the single top of `cb_write_memory` before either branch.

- Entry (32 bytes): `gpa`, `len`, `src` (object id: see below), `exec_idx` (a counter incremented at each exec begin), `t_ns` (CLOCK_MONOTONIC), `flags` (bit0 = overlaps a released range at write time). Ring of 4096 entries, one atomic index, no lock, no allocation on the write path.
- Source object id without changing the library: `cb_write_memory` cannot tell which mapped surface it serves. Two read-only options, neither changes behaviour: (a) a per-thread context set around the library call. Not available today (no callback). (b) Attribute at dump time: for each entry the dump looks up which mapper-table slot (ids 0..N from `hv_pvg_lite_surface`) has a page list containing `gpa`; stored as `mapping` in the dump, not at write time. Option (b) needs no library change and is enough here because the question is "which surface's pages".
- Released? The Henge side sees the one message lagfx does not: `do_mapper` op 2 (`pvg_lite.c:1566-1592`). At that moment the descriptor and page list of the released id are still readable; the device records `(mapping id, [page gpa ranges], t_release_ns)` in a small table (also default OFF, same switch). `cb_write_memory` then sets `flags.bit0` when `[gpa, gpa+len)` overlaps a recorded range with `t_release_ns < now` and the range was not re-registered by a later op 1 for the same pages. That turns D5 / P2 into a counted fact: `write_after_release` (count, first entry, bytes).
- Also record, per entry, whether the range lies in a row padding or a tail page of its surface (should be never).
- Dump: a `g7-wledger:` summary line every 5 s (entries, bytes, `write_after_release` count, distinct mapping ids, bytes per mapping id) and, when `write_after_release` first becomes nonzero or the guest reports the crash (existing teardown / abort latch), the last 64 entries as `g7-wledger-entry: t=+S.SSSs gpa=0x.. len=.. exec=.. map=.. rel=0|1`, printed through the same path as the existing cboot export lines (the `data-diag-text` / `data-diag-textsum` mechanism of `docs/research/boot-env-export.md`, reassembled by `tools/g7-diag-reassemble.py`), so a normal device run returns it with no new transport.
- Overhead: one atomic increment and one 32-byte store per write; at hundreds of writes per second negligible; the overlap test touches a table of at most a few hundred ranges and only when the switch is on.
- Complements the earlier section 5 of `guest-memory-write-audit.md`; this one is limited to the lagfx write choke point and adds the release signal from `do_mapper`.

## 7. 확인하지 못한 것 (Not verified)

- Whether the real guest lists a released surface in an exec, clears the mapper slot or page list on release, or reuses a mapping id of the same size and format while an old object still lives. Needs the ledger of section 6 or a device run with logging.
- Which surface sizes produced the 11.9 GB (counters have totals only).
- Whether any IOSurface in WindowServer shares pages with a malloc region (externally supplied backing memory). Nothing in the repo says.
- The behaviour of Henge's real `cb_write_memory` inside this test (the harness's `wr` was used; both are bounds-only copies by inspection).
- The 57 s crash itself: no test result links an immediate write to a heap header; D3 only shows the absence of the guard.
