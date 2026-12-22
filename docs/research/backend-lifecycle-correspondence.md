# Backend lifecycle correspondence: original Metal path vs Android lagfx path

Auditor: agentAY (read-only). Branch agentAY from cw HEAD b9eb48db.
Method: **static source read and grep only. No runtime tracing was done.** "Called on Android" means a call chain was traced in source; it is not a runtime observation.
"Original" = this repo's devices/pvg_metal.m, devices/pvg_mac.m and the legacy parts of devices/pvg_lite.c (backend table `p->be`, `HvPvgBackend`). "Android" = devices/pvg_lagfx.c glue plus the library at libapplegfx-vulkan (src/...). Library paths below are relative to that repo. No external project was read.

## 1. Why the Android path differs structurally

* `p->metal` is set only in `do_channel` (pvg_lite.c:1508-1514). On the lagfx path `do_channel` is never reached: callers are 1529 (itself), 1777 (poll, gated by `chan_pending`, set only inside `do_channel`) and 1817 (`gfx_write`, registered only when `!p->lagfx`, see 1920-1953). So `p->metal == NULL` on Android and every `p->be->*` call is dead there.
* There is no lagfx `HvPvgBackend`; the library API (include/libapplegfx-vulkan.h, devices/pvg_lagfx.h) has no unmap/release notification. Extensions: only `display_command` and `get_surface_desc`.
* The iosurface (mapper) window still goes to pvg_lite.c `iosfc_write` (1833) -> `do_mapper` (1566).
* Metal: GPU renders into `vm_remap` aliases of guest pages. lagfx: Vulkan images, host copies guest-visible bytes back ("write-back") through the live mapper descriptor. This is why lagfx has host writes to guest pages that Metal has no counterpart for.
* Shell callbacks (pvg_lagfx.c): read_memory 194, write_memory 236 (bounds-checked memcpy, no ownership/generation check), create_task 254, destroy_task 260, map_memory 270 (copies bytes, no alias), unmap_memory 283, raise_interrupt 289, display_command 299, get_surface_desc 310.

Verdict key: EQ = EQUIVALENT (call path traced both sides), DBD = DIFFERENT-BY-DESIGN, GAP, UNK = UNKNOWN.
"Phases": C create, M map, U use, R release, D destroy, RR reuse-after-release, IF in-flight work at release. Only phases actually traced are listed.

## 2. Table

Original line numbers: pvg_lite.c = L, pvg_metal.m = M. Library = lib.

### 2.1 Backend table `p->be` and hv_pvg_metal_*

| # | ORIGINAL (file:line) | Effect on guest memory / GPU state | ANDROID counterpart | Called on Android (how verified) | Phases | Verdict | Existing test |
|---|---|---|---|---|---|---|---|
| A1 | be->create / hv_pvg_metal_create (M:2402; call L:1511) | Creates device/queue/worker, `tasks`, `surfaces` dicts | pvg_lagfx.c `hv_pvg_lagfx_create` 341 (library device create) | glue: yes (L:1920-1953); `be->create` itself: no (grep: only call L:1511 in `do_channel`) | C | DBD | test_pvg_lagfx_vbl.c (create only) |
| A2 | be->submit / hv_pvg_metal_submit (M:2446; call L:1550) | Decodes every channel command, executes on GPU, stamps via `finishChannel` | lib `channel_compute_dispatcher.c:103` dispatch_command, `lagfx_a64_resource_cmd` (arm64_resources.c:3592) | lib dispatch: yes, driven by `hv_pvg_lagfx_write` (pvg_lagfx.c:555); be->submit: no | C M U R D RR IF (per op, see 2.2) | DBD (see per-op rows) | none direct |
| A3 | be->snapshot (M:2557; L:1168) | Reads GPU surface to host buffer for snapshot | none; `hv_pvg_lite_live_surface_bgra` instead | NONE, snapshot -> -1 | U | DBD | none |
| A4 | be->frame (M:2594; L:1172) | Returns frame pixels | live pump L:576-870 reads guest pages via live mapper descriptor of `p->last_mapping` | pump: yes. Read-only hazard, see GAP-4 | U | DBD (+GAP-4) | test_pvg.c `s_live`, `s_swap` |
| A5 | be->unmap / hv_pvg_metal_unmap (M:2531; L:1588) | Worker queue: dec `planar_uses`/remove `planar`, `removeObjectForKey` in `surfaces` and `mapped_textures` | **NONE** | **NO**: L:1583-1590 guarded by `p->metal` (NULL); lib has no entry | R D RR IF | **GAP-1** | s_mapper (test_pvg.c:634) pins only the non-lagfx test backend |
| A6 | be->cursor_moved (M:2516; L:1823) | Sets cursor position | none; pointer from display page +0xe00/+0xe04 via `cursor_doorbell` (L:1432) | be call: no | U | DBD | s_cursor |
| A7 | be->set_layer (M:2494; L:1154, 1513) | Layer enable | none | no | U | DBD | none |
| A8 | be->gpu_frames (M:2512; L:1164) | Counter | `hv_pvg_lite_gpu_frames` returns 0 | n/a | - | DBD | none |
| A9 | (no destroy in original; CFBridgingRetain never released) | - | `hv_pvg_lite_stop` (L:692) -> `hv_pvg_lagfx_destroy` (pvg_lagfx.c:454) | yes (source) | D | DBD | test_lagfx_lock.c |

### 2.2 Root ring and command ops

| # | ORIGINAL | Effect | ANDROID counterpart | Called on Android | Phases | Verdict | Test |
|---|---|---|---|---|---|---|---|
| B1 | root 0x38 (`do_root` L:222-267) | Defines task root | lib channel_0_dispatcher.c:67 `lagfx_define_host_task` | lib root switch (source) | C | EQ-in-intent, DBD (in-order) | arm64-root-redefine-* (lib) |
| B2 | root 0x3a device info | Writes whole table to guest | lib ops_misc.c ~340-390, clamped to guest `resp_qwords` | yes | U | DBD; table contents not compared (UNK) | none |
| B3 | root other opcodes | Original ignores | lib applies x86-numbered switch (channel_0_dispatcher.c:142-400: 0x00,0x01,0x02,0x03 map/unmap via shell copy callbacks...) | reachable only if guest sends; docs/research/census.md R06/R08: 0 seen | M R | UNK | none |
| B4 | ch 0x38 define task (L:1276-1303 sync on vCPU, before worker) | task_root update | lib channel_compute_dispatcher.c -> `lagfx_define_host_task`; objects keyed with root_pfn, `lagfx_a64_res_lookup` refuses old-root objects | source | C RR | DBD (lagfx in-order, stricter) | arm64-render-redefine-stale-unit (lib) |
| B5 | ch 0x44 REDEFINE (L:1276-1303) | objects/placement lists | lib `lagfx_define_task_lists` (channel_0_dispatcher.c:108) | source | C RR | DBD | arm64-root-redefine-* (lib) |
| B6 | 0x20 drop task (M submit n>=4: `tasks[args[0]>>1]`) | Drop object dict | lib channel_compute_dispatcher.c:116-142 -> `lagfx_a64_exec_drop_task` (arm64_exec_run.c:647-655) -> objects_drop_task + `res_drop_task` | source chain traced | R D RR | EQ | arm64-task-drop-unit (lib) |
| B7 | 0x25 release {task,ref} | Remove ref from `tasks[task]` (any object type) | channel_compute_dispatcher.c:215-241 -> `lagfx_a64_res_forget` (arm64_resources.c:3466) | mirror objects: yes. Render object table `r->objs` (arm64_objects.c), compute kernel cache, state_ids: **not invalidated** | R RR IF | **GAP-3** (mirror part EQ) | arm64-robs-census-unit, arm64-mapped-pay-last-unit |
| B8 | 0x28 {task,tag,size,ref} (M: removes `args[3]` if n>=16) | Remove ref | channel_compute_dispatcher.c:296-301 -> x86 `lagfx_iosurface_lookup` (handlers/iosurface/iosurface.c:210-280), no arm64 branch | called if guest sends (census K08: 0 seen) | R RR | **GAP-2** (reachability UNK) | none |
| B9 | 0x34 invalidate | Invalidate cached | `lagfx_a64_resource_cmd` (arm64_resources.c:3592) | only with LAGFX_ARM64_EXEC (default on in app) | U | EQ (intent) | arm64-exec-integ-unit |
| B10 | 0x35/0x3e synchronize (M:1053) | Write GPU contents back to guest | `lagfx_a64_res_sync_to_guest` | same gating; **host write to guest** via descriptor, no ownership check | U IF | DBD (+GAP-1 hazard) | arm64-surface-writeback-unit |
| B11 | 0x3f noop | - | `lagfx_a64_resource_cmd` | same gating; otherwise unknown opcode | - | EQ | none |
| B12 | 0x43/0x45 exec flags 1/2/4 (M:1838-1976) | refresh pages, render, write alias | `lagfx_arm64_exec_decode` (arm64_exec_decode.c ~170-310) -> `lagfx_a64_exec_begin/segment/end` -> `res_begin_impl` (arm64_resources.c:2013) / `res_end` | source chain | C M U IF | DBD (write-back vs alias) | arm64-mapped-unit, test_lagfx_immediate_wb_reuse.c (C1 C2b C3b) |
| B13 | 0x37 | not handled in original | lib repacks as 0x43 | - | - | DBD | none |
| B14 | display 1/2/8 -> `hv_pvg_lite_command` (L:1452) -> display_set_page 307 / ack 345 / swap 911 (+ Metal `present` M:2324, `cp_note_swap`) | updates cached `display_pa`, may present | lib forwards via `cb_display_command` (pvg_lagfx.c:299) into the same pvg_lite.c code; lib first pays owed surfaces (`lagfx_a64_res_display_swap`) | yes | U IF | EQ for shared decoder; DBD for present/owed debt | s_swap, s_display, test_pvg_lagfx_vbl.c |
| B15 | cursor 4 (glyph, M:1978), 5 (show) | Copies glyph / shows | lib counts as known-ignored | yes | - | DBD | s_cursor |
| B16 | other ops -> `hv_pvg_lite_command` | log | lib default WARN | - | - | DBD | none |
| B17 | barriers (L:1517-1540) | gate on {channel,stamp} | lib `lagfx_arm64_barrier_*` (channel_compute_dispatcher.c ~650-670) | source | U | DBD | arm64-hold-unit, s_barrier |
| B18 | stamp/IRQ `hv_pvg_lite_complete` (L:1097-1121) | monotonic stamp cell write at reg(0x1030)<<14, status bit, GIC pend | lib stamp.c:36-76 `lagfx_advance_stamp_cell` max(target,cur+1) with cached `ring_base_pfn` (doorbell.c:232); `raise_interrupt` (pvg_lagfx.c:289) | yes | U | DBD | arm64-completion-unit, s_complete |
| B19 | mapper op 1 map (`do_mapper` L:1566) | no host action | same function (shared) | yes | M | EQ | s_mapper |
| B20 | mapper op 2 unmap | `be->unmap` | **dead on Android** | NO | R | **GAP-1** | s_mapper (test backend only) |
| B21 | info replies tags 450-468 (M:1731) | writes into buffer alias | `lagfx_info_dispatch_a64` (info_replies.c:442-477), live-resolved, synchronous | yes | U | EQ in kind (original also checks target exists) | arm64-info-unit |
| B22 | task page table translation (`refresh_pages` M:258; `task_ptr` L:991) | re-read each use | `lagfx_arm64_task_translate/read/write` (arm64_exec_decode.c ~30-80), live walk | yes | M U | EQ in kind | none |
| B23 | surface descriptor lookup (`hv_pvg_lite_surface` L:1350, `decode_surface` 389) | read mapper table with present bit | `lagfx_surface_hook` (L:1870) via `cb_get_surface_desc` (pvg_lagfx.c:310), `ms_desc` | yes | M U | EQ in kind (both live; neither checks generation) | test_lagfx_real.c |

### 2.3 Object types and inner tags (mechanical)

| # | ORIGINAL | ANDROID | Verdict |
|---|---|---|---|
| C1 | `HvObject` identity by 3-word entry compare (M:65-110); types 1,2,6,7,8/9,0xb mapped texture (M:822-950),13,14,19,0 | lib arm64_objects.c keyed (task,ref) with entry+root_pfn compare; mirror `m->objs` | DBD, stricter (root_pfn) but no content/generation for samplers/DSS |
| C2 | mapped texture / `surfaces[mapping]` | `msurf_t` keyed by mapping id, refcounted, freed with last object (`obj_release` arm64_resources.c:623, `ms_finish_down` 1463) | DBD; lifetime tied to objects, not to mapper unmap (GAP-1) |
| C3 | render tags 0-19,24,25,27-29,101,104,107-119,122-131,134,135,137,154,155,157,161,162,164-166 | lib leaves 12-15,18,19,122,123,154 as `tag_unsup` | DBD (functional, not lifecycle) |
| C4 | compute tags 200,202-204,206-209,211-216,219 | executed only with LAGFX_ARM64_COMPUTE=1, layouts partly ASSUMED | UNK for parity |
| C5 | blit 300-303,306-311,314-317 | lib 300-303,306,307,319,322,323; 308-311,314-317 hints no-op | DBD / UNK |
| C6 | info 450,457,460-464,466-468 | see B21 | EQ in kind |
| C7 | planar/IOSurface sharing (`planar`, `planar_uses`) | shared `msurf_t` by mapping id | DBD |
| C8 | in-flight release: Metal retains alias buffers | `obj_release` defers to `dead` list while BUSY; limbo for unprovable framebuffers | DBD |

## 3. Lifecycle asymmetries

1. Release events lagfx never learns of: mapper op 2 (GAP-1). 0x28 in arm64 mode is routed to the x86 handler (GAP-2).
2. lagfx objects outliving guest release: `msurf_t` and mirror objects live until the last (task,ref) is released, so after op 2 the write-back machinery can still hold a mapping id whose guest pages the guest may have reused. Guards are descriptor read each time, identity check (page_list_gpa, alloc, first, npages, row, list hash), id_pend double sighting plus `ms_pend_untouched` hash, `WB_RETRY_MAX` 8. **No ownership/generation check** (confirmed by tests/test_lagfx_immediate_wb_reuse.c C2b DEMONSTRATED, C3b INFO).
3. Id/generation reuse: render object table compares entry words plus root_pfn only; 0x25 does not invalidate it (GAP-3).
4. Guest-address caching: shared `display_pa` (written at swap and VBL tick) exists on both paths; lagfx adds cached `ring_base_pfn` (re-latched at the 0x1030 write) and cached `vpage`/`length` VA in buffer `guest_download` (root_pfn checked against REDEFINE). Task page lists are not cached (live walk).
5. Release-time host write that Metal lacks: `ms_pay_last` (arm64_resources.c:2743) writes an owed GPU frame to guest pages at 0x25/0x20 release of the last object over a surface.

Host writes to guest memory on Android (all through mapper descriptor/page list unless noted): exec flag 4 / flag 2 with `mapped_wb_on_render`; 0x35/0x3e sync; owed debt paid at any display command (swap mode, `display_swap_impl`); idle present `lagfx_a64_res_present_idle` from poll tick; `ms_remap_scan` adoption (~2803-2870); `ms_pay_last`; buffer `guest_download`; info replies; stamp cell; device info table.

## 4. Ranked GAPs (by directness to host access of guest memory after guest release)

**GAP-1 (highest): mapper op 2 never reaches lagfx.**
Evidence: pvg_lite.c:1508-1514 (p->metal only set in `do_channel`), 1583-1590 (unmap guarded by `p->metal`), 1920-1953 (legacy window registered only when `!p->lagfx`); no release API in pvg_lagfx.h / include/libapplegfx-vulkan.h.
Consequence: triggers that need no guest naming (swap-mode owed debt at any display command, idle present, `ms_remap_scan` adoption) and triggers that need the guest to still list the ref (exec flag 2/4, 0x35/0x3e) can write via the descriptor while it stays readable and identical. What the guest does to the mapper table entry/descriptor after op 2 is UNKNOWN.
Proposed test `lagfx_mapper_op2_delivery`: drive iosurface MMIO 0x1018 with ring entry {2,id} on a lagfx device; assert a release notification reaches glue/library; assert no write-back (canary pages intact) for that mapping id afterwards, and a reused id with the same page list is not adopted.

**GAP-2: 0x28 in arm64 mode** (channel_compute_dispatcher.c:296-301; handlers/iosurface/iosurface.c:210-280). Handler reads payload+0 (the task id here) as surface_id, ignores barrier skip, registers a bogus tracker in the x86 `p->resources`, and never forgets the arm64 mirror object, so a released ref stays reusable with an unchanged entry. Whether the real guest sends 0x28 is UNKNOWN (census K08: 0).
Test `lagfx_0x28_arm64_forget`: send arm64 0x28; assert mirror object released, x86 registry untouched, subsequent exec listing the ref re-creates it.

**GAP-3: 0x25 does not invalidate render object table / compute kcache / state_ids** (channel_compute_dispatcher.c:215-241; `lagfx_a64_objects_invalidate` called only from arm64_exec_run.c:877,893,907 pipeline verification; state_ids dropped only at root DELETE_TASK, handlers/task/task.c:113). Staleness of GPU state, no guest write by itself.
Test `lagfx_0x25_forgets_render_objects`: after 0x25 of a sampler/DSS/pipeline ref with unchanged entry, assert next use rebuilds the object.

**GAP-4 (read hazard): frame pump after unmap.** pvg_lite.c:576-870 reads guest pages through the live descriptor of cached `p->last_mapping`; Metal drops `surfaces[id]`. Existing test_pvg.c:1213 covers only a never-mapped id. Test `lagfx_live_pump_after_unmap`: map, swap, op 2, assert no guest read after the entry's present bit clears or after op 2.

Other proposed tests: `lagfx_pay_last_after_unmap` (swap mode, 0x25 after op 2 with descriptor cleared or reused; assert no write); `root_non_38_3a_ignored_in_arm64` (document observed behavior of x86-numbered root ops).

No failing test was added: a meaningful lagfx-path test needs the real library built (none prebuilt here), and agentAW is implementing release delivery plus its regression test.

## 5. Not traced / UNKNOWN

* Whether the ARM64 guest sends x86-numbered root ops (0x00-0x03 etc.) or 0x28; hence whether shell create_task/destroy_task/map_memory/unmap_memory callbacks are reachable.
* What the guest does to the mapper table entry or descriptor after op 2.
* Contents of the 0x3a device-info table (lagfx vs original).
* Tag-by-tag parity of compute and blit tags; compute layouts "ASSUMED".
* Runtime behavior of everything: this audit is source-only.

## 6. Tally

Rows in 2.1/2.2/2.3 = 9 + 23 + 8 = 40 (some rows carry a primary and a secondary verdict; primary counted):
EQUIVALENT 8 (B6, B9, B11, B14 shared decoder, B19, B21, B22, B23; C6 counted with B21), DIFFERENT-BY-DESIGN 22, GAP 4 rows (A5, B7, B8, B20; distinct GAPs: 4), UNKNOWN 3 (B3, C4, C5-partial); B1/B2 counted DBD.
