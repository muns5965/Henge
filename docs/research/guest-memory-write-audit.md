# 게스트 메모리 쓰기 감사 (Guest memory write audit)

Read-only source audit. Repos: Henge branch `cw` (audited at f8e81612 -> 9f462b0f; only docs changed in between), libapplegfx-vulkan ("lagfx") branch `fix-strip-restart` at 7afb67c.
Question: can the host write into guest RAM that the guest no longer owns (or with wrong length/offset/stride), which would corrupt a freed libmalloc chunk header and produce `free_list_checksum_botch` in WindowServer about 57 s after boot?

Status: **no defect is demonstrated.** Everything below is "plausible" or "not reached"; nothing is "demonstrated". No device logs were available to this audit, so I cannot say which counters were nonzero. No test was added because no concrete defect was found.

Classes: (a) active in the failing run config, (b) default off, (c) unreachable on Android / ARM64 path.
Failing-run config: Compute ON, render replay ON, fmt53 uint view ON, 541 RAW, render_cache_fix A/B ON, VBL OFF, RAM 2048 MB, 2 vCPU, ARM64 JIT, `LAGFX_ARM64_MAPPED_WRITEBACK` not set.

## 1. 전제 (Facts that shape everything)

- Guest RAM on Android is one flat `MAP_PRIVATE|MAP_ANON` mapping at PA 0x70000000 (`devices/vmapple.c:312`). `hv_phys_ptr(pa,len)` (`core/machine.c:565`) returns NULL when out of range. No `HV_RAM_FILE` (MAP_SHARED) on Android.
- lagfx `map_memory` is a copy (the `mremap(old_size=0)` alias needs MAP_SHARED and falls back to copy, `src/memory/task.c:203-300`). So the GPU side cannot write guest RAM except through the `write_memory` shell callback.
- Every lagfx guest write goes through `cb_write_memory` (`devices/pvg_lagfx.c:236-251`: release store for 4-byte-aligned cells, else memcpy, then `hv_dma_written()`). `hv_dma_written` (`core/machine.c:549`) only invalidates JIT code pages. It is the natural single choke point for a ledger (section 5).
- ARM64 completion stamps are deferred until GPU work finishes (`src/protocol/arm64_completion.h`); none is written on timeout. Write-back runs in `exec_finish` before the stamp.

## 2. 호스트 쓰기 전체 목록 (Inventory)

Columns: # | file:line | what | address source / when | checks | after guest free/unmap/remap | async? | class and default.
"Guest-owned" = page the guest allocator may recycle. "Kernel page" = page the guest kernel keeps for the device's lifetime (assumed, not verified).

### 2.1 lagfx (via cb_write_memory)

| # | file:line | what | address source | checks | after free/remap | async | class |
|---|---|---|---|---|---|---|---|
| 1 | `arm64_resources.c:707` `guest_download`, called from `exec_finish` 2602-2603 (resource flag 4) | whole 16 KiB pages of a compute/texture resource back to a task VA | guest GPU page tables walked at WRITE time (`arm64_exec_decode.c:31`, `pfn_gpa` checks only pfn>>50) | `o->root_pfn != t->root_page_pfn` -> refused (`root_wb_refused`); length rounded UP to 16 KiB from guest-declared length | re-walks, so follows a remap; a REDEFINE to the SAME root pfn is not noticed (comment ~line 94 of `arm64_resources.h`); no check that the target page is still owned | at GPU completion, after guest cmd returned | a if any flag-4 object exists; unconfirmed |
| 2 | `arm64_resources.c:2758,2790` `lagfx_a64_res_sync_to_guest` (guest synchronize cmd at 3625) | same as 1 | same as 1 | same as 1 | same as 1 | synchronous with the guest command | a if the guest issues sync |
| 3 | `arm64_resources.c:1463` `ms_finish_down` -> `surface_writeback.c:76-115` (write ~107), trigger: exec_finish flag 4 | visible `w*bpp` bytes per row of a mapped IOSurface | descriptor + page list re-read at write time via `get_surface_desc` -> `hv_pvg_lite_surface` (mapper table present bit) | identity = page_list_gpa/alloc/first/npages/row + FNV hash of page-list contents (`ms_list_hash`, 1096); bounded by npages | hash detects a changed LIST, not that the pages were freed; windows 1 (guest writes before first sighting) and 2 (check-then-write over whole surface) are documented in the code | at completion | a (default triggers) |
| 4 | `arm64_resources.c:1210` `ms_owe` retries (WB_RETRY_MAX=8) | same as 3 | same | same | retried later, at display commands or idle present, so the write time is decoupled from the guest command | async to guest, timer or command driven | a |
| 5 | `arm64_resources.c:2803` `ms_remap_scan` + `ms_pend_untouched` 1422 | same as 3, to a NEW mapping adopted after being seen twice | page list re-read; hash check | hash check only | writes to a mapping the guest may have since replaced | at display cmds | a |
| 6 | `arm64_resources.c:2743` `ms_pay_last` | same as 3 | same | same | same | at display cmds | a |
| 7 | `arm64_resources.c:2868` `display_swap_impl` | same as 3 | same | same | same | at swap command | a |
| 8 | `arm64_resources.c:2912` `lagfx_a64_res_present_idle`, from the completion timer `arm64_completion.c:350` (at most every 16 ms) | same as 3 | same | same | fully asynchronous to the guest; the only host-initiated guest write in steady state besides ring/stamp | timer thread | **a (default ON)** |
| 9 | `src/protocol/stamp.c:58` | 4-byte completion stamp | `ring_base_pfn<<14 + slot*4`, set by doorbell 0x1030 (`doorbell.c:232`) | none beyond range | device-wide kext page; assumed never freed | deferred to GPU completion | a (kernel page) |
| 10 | `src/dispatchers/ring_common.c:128` (callers `channel_display_dispatcher.c:307`, `channel_compute_dispatcher.c:803`) | ring read pointer (desc_gpa+4) | descriptor read from the channel table each drain | none beyond range | kernel ring page | on drain | a (kernel page) |
| 11 | `src/protocol/ops_misc.c:233-380` | device-info reply | fixed guest object | bounded by reply size | startup only | sync | a, boot only |
| 12 | `src/handlers/compute/info_replies.c:467` via `lagfx_arm64_task_write` (`arm64_exec_decode.c` ~58-76) | ARM64 info reply | guest task VA at command parse time | bounded by guest object header's len | VA walked at write time, immediate | sync at parse | a, low volume |
| 13 | `info_replies.c:418` | identity-path reply | guest address in cmd | n/a | x86 legacy | | c (`lagfx_xg_legacy_entered` guard) |
| 14 | `handlers/display/display.c:437`; `src/display.c:830,1501`; `display_blit.c:328`; `draw_emit.c:1448` | x86-style display/draw blits | x86 command addresses | | | | c |
| 15 | `surface_writeback.c:66` `write_bgra` (only via `lagfx_vk_render_target_to_guest_surface`) | BGRA whole-surface write | x86-style | | | | c |
| 16 | `src/timer.c:112` | no callers outside timer.c | | | | | c |
| 17 | `pvg_lagfx.c:215` `wb_diff_copy` | diff-only variant of write | `G7_LAGFX_WB_DIFF` | | | | b (default off) |
| 18 | `arm64_resources.c` mapped write-back on render / on swap (`LAGFX_ARM64_MAPPED_WRITEBACK=1/swap`, 36-75) | extra triggers for 3 | | | | | b (off, not set in failing run) |
| 19 | `LAGFX_WB_DIRTY`, `WB_G1` (220-228) | dirty-tracking variants | | | | | b (off) |

### 2.2 Henge pvg_lite.c

| # | file:line | what | address source | checks | after free | async | class |
|---|---|---|---|---|---|---|---|
| 20 | `pvg_lite.c:307-342` `display_set_page` (PUT32 up to 0xfc0, `+0x100` store at 339) | display page fields | `p->display_pa`, cached from the guest's set-page call | `hv_phys_ptr` range | cached until next set-page, never invalidated | on guest MMIO | a (kernel page, assumed) |
| 21 | `pvg_lite.c:345-352` `display_ack` | ack field | same cache | same | same | on MMIO | a |
| 22 | `pvg_lite.c:911-969` `display_swap` (memcpy 917/918, stores 967/968, OR into `+0x100` at 969) | per-swap page updates | same cache | same | same | per swap | a |
| 23 | `pvg_lite.c` ~1753 VBL tick OR | VBL flag | same | | | timer | b (VBL OFF) |
| 24 | `pvg_lite.c` ~866-906 `test_pattern_write` | test pattern into display | marker file `<ecid-dir>/pvg_test_pattern` (`host/ui_runner_vm_clone.c:736-745`) | | | | b |
| 25 | `pvg_lite.c:226,254,~1553-1600` | non-lagfx root/channel/device-info writes | | | | | c while lagfx owns the window |

### 2.3 Henge virtio, xhci, misc devices

| # | file:line | what | notes | class |
|---|---|---|---|---|
| 26 | `devices/virtio.c:277-299` | used ring entries and idx | guest-posted ring; `copy_ex`/`hv_virtq_write` (304-312) do not call `hv_dma_written` | a |
| 27 | `virtio_blk.c:50-54,78-91` | disk read data into guest buffers | worker thread; `n<=len`; COW read paths bounded; async w.r.t. vCPU but bounded by the posted descriptor | a |
| 28 | `virtio_blk.c:166,183,298-299,389` | id / status bytes | one byte each in posted buffers | a |
| 29 | `virtio_input.c:246` | input events | posted buffers | a |
| 30 | `virtio_snd.c:172,245,295` | snd status / data | posted buffers | a if device present |
| 31 | `virtio_net.c:41-43` | rx data | whether created on Android unknown | unknown |
| 32 | `virtio_balloon.c:28-41` | `madvise(DONTNEED)` / hole punch | only with `HV_BALLOON` set | c |
| 33 | `virtio_usb` | installer only | | c |
| 34 | `devices/xhci.c:126` `wr`; event TRBs 169, contexts 238, 475-597, control replies 367 | xHCI structures | guest-posted rings | a |
| 35 | `xhci.c:403` | keyboard report | posted transfer buffer | a |
| 36 | `xhci.c:432` | tablet report, 6 bytes | posted transfer buffer, length not compared with TRB length in my read; unverified | a |
| 37 | `devices/bdif.c:112,300-312` | boot-disk DMA, retval byte | | a |
| 38 | `devices/aes.c:92-120` | AES output | synchronous in MMIO write; calls `hv_dma_written` | a |
| 39 | `devices/vmapple.c:223` | prefault `fetch_add(0)` | only with `HV_RAM_FILE` | c |
| 40 | `devices/cfg.c`, ROM load | boot-time only | | a, boot only |
| 41 | `core/machine.c:590` `hv_phys_write` | the CPU/device generic write; also used by interpreter stores | invalidates code pages | a (the guest's own stores) |
| 42 | `core/memop.c:288` `hv_vmem_xfer` | VA-based copy, splits at 4 KiB | conservative | a |

Count: **42 inventory rows**, of which 19 are lagfx rows (12 reachable in default config, rows 1-12), 6 pvg_lite rows (3 active), and 17 device/CPU rows. Rows that can write to guest-owned (allocator-recyclable) memory in the failing config: 1-8 (lagfx write-back families), 26-30/34-38 (all bounded by guest-posted descriptors).

## 3. 후보 순위 (Ranked candidates)

1. **Deferred mapped-surface write-back (rows 3-8).** Class a. Confidence low-medium (~10-20% that it is the cause). Evidence: the default config still has host-initiated triggers (retry `ms_owe`, remap catch-up, and `present_idle` on a 16 ms timer) whose write time is decoupled from guest commands. Target pages come from descriptor and page list re-read at write time. The only liveness check is the page-list content hash, which cannot show that the guest has already freed the pages. The crash occurs about 2 s after "Installer Progress: Quitting" and 39 ms after GPU op 0x44, which fits teardown of app-window IOSurfaces. Weakness: a stale write would corrupt the surface pages the guest gave the GPU kext, and a freed malloc chunk would need those pages to have been recycled into the malloc zone in the interval. Observable: counters `wb_finish_desc_unreadable_owed`, `wb_retry_owed`, `swap_idle_flushes`, `mapped_remapped`, `swap_dropped`, `mapped_written_back`, `remap_guard_*` in the `g7-res-mirror` / `g7-gpu-run` / `g7-wb-audit` lines: nonzero `swap_idle_flushes`/`wb_retry_owed` after the teardown commands (0x20/0x25/0x38) would support it; all zero would reject it.
2. **Task-VA write-back (rows 1-2).** Class a only if flag-4 objects exist. Confidence low (~10%). Evidence: write-time page-table walk, 16 KiB rounding beyond the guest-declared length, same-pfn REDEFINE not detected. Observable: `downloads`, `g_dl_bytes`, `unmapped_pages`, `root_wb_refused`. `downloads=0` rejects it. Note: the third crash report is a CPU path (`CA::ScanConverter::Path::add_curve` -> `x_heap_malloc_small_`), which does not by itself implicate the GPU driver, since any corrupted free chunk is found by whoever mallocs it next.
3. **Remote TLBI direct drop without quiescing in-flight accesses (CPU).** Class a. Confidence low (~5%), nondeterministic race, so poor fit for 3/3 reproduction. See section 4.
4. **Cached display page writes (rows 20-22).** Class a, confidence low (~3%). The page is presumably kernel-owned. Observable: `m->watch_pa` on `display_pa`; compare with guest free pattern.
5. **Slow-path ordered ops without host barriers; exclusives ABA (CPU).** Class a, confidence very low (~2%). Memory-ordering issues would not look like a deterministic freed-header corruption.

Not worth chasing: balloon, prefault, `HV_RAM_FILE`, lagfx mremap alias (private anon -> copy), x86-legacy display/draw, `MAPPED_WRITEBACK=1/swap`, `WB_DIFF/G1/DIRTY` (all b or c), hardware AF/DBM PTE writes (software AF faults only, class c).

Cheap no-code evidence: the three `.ips` reports state "Incorrect checksum for freed object 0x... Corrupt value: 0x...". The address (which page, 16 KiB offset) and value pattern (pixel-like 0x00RRGGBB / repeated bytes vs pointer-like / zero) already distinguish a surface write-back from a CPU store bug. Compare the three reports' addresses with a surface or task-VA range.

## 4. CPU 측 점검 (ARM64 JIT / interpreter)

| item | location | verdict | existing tests |
|---|---|---|---|
| Plain stores, TLB fast path (16 KiB entries, tag = pagebase-15, `op.bytes>16` adds `bytes-1-ADJ`, exact mask for aligned ops, last-15-bytes slow path with exact recheck) | `core/translate.c:1086-1104`, `:1793` | looks correct | `tests/test_jit*.c` |
| Cross-page / split accesses | `core/memop.c:288` `hv_vmem_xfer` (4 KiB splits) | looks correct | `tests/test_jit*.c` |
| DC ZVA inline | `translate.c:1266`; `core/sysreg.c` ~451 | looks correct (64-byte aligned, write tag checked, code pages have invalid write tag) | none specific found |
| Exclusives (LDXR/STXR) | `translate.c:907` `translate_excl`, `memop.c:538` `do_exclusive`; monitor cleared on exception entry/ERET `exception.c:70,122` | suspicious-low: QEMU-style value-compare, ABA not detected (documented) | `tools/arm64-litmus/arm64_litmus.c`; no ABA test |
| LSE atomics, CASP | `memop.c:461-500` (`cas_host`), `:500` | looks correct | `tests/test_jit*.c` |
| DMB / DSB | `translate.c:1717` emits verbatim | looks correct | litmus |
| Slow-path ordered ops (LDAR/STLR/LDAPUR/STLUR) | `memop.c:648-743` `hv_mem_emulate` | suspicious-low: plain memcpy, no host barrier; reached only for code pages / write-tag-invalid cases | none |
| DC CVAU/CIVAC etc. | `core/sysreg.c` | looks correct (no-op, coherent host) | none |
| IC IVAU / IALLU | `translate.c:1230` | looks correct: no-op by default (`hv_ic_ivau_drops`, `HV_IC_FLUSH`), because code-page writes and `hv_dma_written` invalidate code | `tests/test_jit*.c` |
| TLBI, other forms | `core/sysreg.c:486-543`, `hv_cpu_sync` `machine.c:285` | looks correct (post request and wait) | `tests/test_mmu.c` |
| TLBI single-VA / small range (<=32 pages) remote drop | `core/mmu.c:733` `hv_tlbi_drop_remote_va`, `:772` `hv_tlbi_drop_remote_range` | **suspicious**: remote TLB tags cleared with relaxed stores, nobody waits; a host thread preempted between tag check and store is not quiesced, while real TLBI+DSB would forbid it. Race, only matters for a recycled page, low probability | `tests/test_mmu.c` is single-threaded; no in-flight-store-vs-TLBI test |
| TLB stash | `mmu.c:1064-1100` | unknown (not examined in depth; dropped per ASID/VA on TLBI) | `tests/test_mmu.c` |
| Instruction grouping `plan_groups` | `translate.c` | class b (`HV_GROUPS` off) | |
| Page-table walker | `mmu.c:629,685` | software AF faults only; no hardware PTE writes | `tests/test_mmu.c` |

None of these is demonstrated to corrupt a freed chunk header. The TLBI remote drop is the only item that could, in principle, write through a stale translation after the guest freed and re-mapped a page.

## 5. 게스트 쓰기 섀도 장부 설계 (Guest write shadow ledger, text only)

Goal: read-only diagnostic, default OFF (env or setting flag, same style as existing debug switches), no behavioural effect.

- **What to hook.** (1) `hv_dma_written` (`core/machine.c:549`) and `cb_write_memory` / `wb_diff_copy` in `devices/pvg_lagfx.c`, covering all lagfx writes in one place; (2) the direct-pointer writers: pvg_lite display page, virtio used ring and `hv_virtq_write` (these skip `hv_dma_written`, so add an explicit record call); (3) optionally `hv_phys_write` for the CPU side only through the existing `m->watch_pa`.
- **Entry.** 32 bytes: PA, length, source id (row number from section 2), object/mapping/task id, exec or swap generation, monotonic ns. Lock-free ring of about 4096 entries, one atomic index.
- **lagfx side.** Counter "write_after_release": track pages released by the guest through declared teardown ops (0x20 / 0x25 / 0x38 / 0x44) and count any host write whose pages overlap a released range before a new definition. This turns "plausible" into "demonstrated" for the write-back families. Record also the page-list hash and identity fields used by the check.
- **Output.** A summary line every 5 s (counts per source id) plus a dump of the last N entries around the first `g7-gap` or REDEFINE, and one more dump when the guest teardown commands arrive (about 2 s before the crash window). Both go into the existing cboot export, so a normal device run yields it.
- **Targeted mode.** Combine with the `.ips` "Corrupt value" address: translate the corrupted VA to PA (read-only walk of the guest tables for the WindowServer process), then arm `m->watch_pa` on that PA to log `access_pc` for CPU writes and the ledger for host writes.
- **Overhead.** Under about 0.5%: one atomic increment and a 32-byte store per host write; host writes number in the thousands per second at most.

## 6. 확인하지 못한 것 / 가정

- No device run data: I do not know which of the counters named above were nonzero, so candidate ranks come from code reading only.
- Assumed kernel ownership (never freed) of the display page, mapper/descriptor pages, ring page and stamp page.
- Unknown: the guest's ordering of page free versus 0x20/0x25; the exact guest "task destroy" command; whether virtio_net exists on Android; host page size on target devices.
- TLB stash semantics were not examined in depth.
- xhci tablet report length (row 36) was not compared against the TRB length in detail.
- Henge HEAD moved while auditing (f8e81612 -> 9f462b0f); I checked that only docs changed in `core`, `devices`, `host/disk*.c`. lagfx tree was clean at 7afb67c.
- No test was added: no concrete defect.
