# Mapper op 2 (IOSurface unmap) to the library, and the write-shadow ledger

Follow-up of `docs/research/immediate-writeback-audit.md` (D3, D5). Henge branch `agentAW`, libapplegfx-vulkan ("lagfx") branch `agentAW-lagfx` (on top of `fix-strip-restart`; the APK still pins lagfx 1773a7d until a pin change). Nothing here was run on a device. Default behaviour is unchanged: with neither environment variable set no new code path runs (one pointer test per guest store in `cb_write_memory`, one call returning 0 in `do_mapper`).

## Environment variables (all default OFF, exactly "1")

| Variable | Read by | Effect |
|---|---|---|
| `LAGFX_ARM64_MAPPED_RELEASE=1` | Henge glue (once, at create) and the library (at each call of the API) | mapper ring op 2 is forwarded to the library, which stops writing that surface back (section 1) |
| `LAGFX_ARM64_WRITE_SHADOW=1` | Henge glue (once, at create) | read-only ledger of guest-memory stores and of mapper events (section 2); works with the release switch off |

Launcher: two checkboxes in the boot dialog's diagnostics group (default unchecked, not remembered, not in the saved profile, reset by the "normal boot profile" button), `G7CloneBoot.mappedRelease` / `writeShadow`; inherited values of both variables are removed first; both are named in the `g7-gpu-options` note as `mapped_release=ON|OFF (unset)` and `write_shadow=ON|OFF (unset)`. `tools/check-g7exec-launcher-source.sh` has two new (tightening-only) checks for this wiring. This is the only UI change.

## 1. Release switch

Henge `devices/pvg_lite.c` `lagfx_mapper_events()` (called from `do_mapper`, independent of `p->metal`, which is set only in `do_channel` and never on the lagfx path): for every mapper ring entry in the window the guest just published (`io_regs` 0x20 consumed .. 0x18 wanted), op 1 / op 2 of id N plus the descriptor slot as it reads at that moment (list GPA, alloc, first offset; macOS 14 compact layout converted like `lagfx_surface_hook`) go to `hv_pvg_lagfx_mapper_event`. With the switch on, op 2 calls `lagfx_arm64_mapping_released(device, id)`.

Library (`arm64_resources.c`): the call takes no lock (a spin flag around a 64-entry queue; no exec lock, no shell lock: `do_mapper` runs under dev_mu, so a blocking lagfx_mu acquisition there would break the lock order of `devices/pvg_lagfx.c`). The exec thread applies the queue at the start of every record / finish / pull of a mapped surface and when a mirror object is created over a mapping:

- every mirror surface of that mapping id (planes included) is marked `rel`, its owed write-back is discarded (`rel_owed_discarded`), a copy recorded but not finished is counted `rel_inflight`;
- a released surface is not copied down (`rel_recorded_skipped`) and a finish drops the write (`rel_wb_dropped`). All write sites go through `ms_finish_down`, including the flag-4 path, the swap payment and `ms_pay_last` (the last object released over an owed frame: the owed flag is cleared at release and `ms_record_down` refuses, so the frame is not paid; covered by test R1/R2 shape, not by a dedicated case);
- the registry entry stays (objects over it keep working, pulls = reads are unchanged). Per-mapping generation `mgen` (1 at creation, +1 on each re-registration; REDEFINE alone does not bump it, only a changed descriptor does);
- a tombstone ring (64) remembers released mappings, so a surface re-created from a still-readable object-table entry after 0x25 (C3b) is born released while its descriptor is unchanged;
- re-registration = the descriptor read at record / finish / pull / object creation differs from the identity the mirror held at the release (page list GPA, alloc, first offset, npages, row, page-list hash): `rel` cleared, `mgen`+1, mirror invalid, that write dropped (like the first sighting of a remap), the next exec pulls the NEW pages and writes there.

Counters in `g7-gpu-run`'s neighbour line (printed only if an event arrived): `g7-mapped-release: events= applied= no_surface= overflow= owed_discarded= in_flight= wb_dropped= recorded_skipped= reregistered= desc_unreadable=`; plus up to 32 lines each `g7-mapped-release: mapping N WxH plane P generation G released (...)` / `re-registered ...` in the library log.

## 2. Write-shadow ledger (`devices/pvg_wshadow.h`, glue `devices/pvg_lagfx.c`)

At the top of `cb_write_memory` (both exits) one store = one call. Library context from `lagfx_arm64_write_context()` (thread-local, set around the stores of `ms_finish_down`): mapping, per-mapping generation, mirror creation generation, task / ref of the exec's object, write-back generation (`gen`), exec counter, `ev` bits (1 object removed by 0x25, 2 task dropped, 4 rebuilt after REDEFINE; informational, counted only). Ring: 4096 entries; stores of one write-back are ONE entry (span, bytes, store count), stores with no context only if they touch a released page. Released set: hash on 16 KiB page numbers from op 2 (`pages` read from the descriptor's page list at that moment), 256 release records (8 page runs each); since section 5 up to 65,536 live pages with oldest-first eviction (counted), no longer a reset when half full. Op 1 marks pages of a new registration RE-REGISTERED. A store on a released page that is not re-registered = `write_after_release`; split by `after_release_inflight` (context `gen` <= the library's last write-back generation read at the release = submitted before the unmap, completed after) and `after_release_late` (a later exec). `after_reregistration` counts the normal case. First 32 groups keep details.

Output (stdout of the runner = cboot log; every 10 s from `hv_pvg_lite_chan_diag`, final at `hv_pvg_lagfx_destroy`), at most 190 lines per run, a summary line only when a counter changed (<= 100): `g7-wshadow: t= final= writes= bytes= ctx_writes= ring=n/4096 wraps= releases= release_nodesc= release_pages= maps= write_after_release= write_after_release_bytes= write_after_release_groups= after_release_inflight= after_release_late= after_release_noctx= after_reregistration= ... sent_release= sent_queued= sent_ignored= sent_full=`, `g7-wshadow-release: rec= t= map= gen= down_gen= pages= runs= ranges_16k=0xGPA+n,..`, `g7-wshadow-violation: n= kind=write_after_release_no_reregistration t= after_release_ms= gpa= len= map= gen= task= ref= exec= wb_gen= gen_at_release= in_flight= ctx= rec=`, `g7-wshadow-ring: i= t= gpa=lo-hi bytes= stores= map= gen= task= ref= exec= wb_gen= ev= released= rereg= inflight= rel_chunks= rec=` (last 24 entries at the first violation and at the end). Overhead: off = one pointer test; on = one thread-local read, one clock read, a spin flag and a hash probe per store.

## 3. Tests

`tools/lagfx-mapped-release-test.sh <out>` (ASAN+UBSAN, about 11 s here; needs `LAGFX_SRC`, `LAGFX_BUILD` as `tools/lagfx-immediate-wb-test.sh`): `tests/test_wshadow.c` (ring / hash / report unit tests, no library), `tests/test_lagfx_mapped_release.c` (cases O, R1..R6, D1..D4 on the library's harness), and the unchanged `tests/test_lagfx_immediate_wb_reuse.c` (switch off: C2b / C3b still overwrite). Library hook `lagfx_a64_test_hook = 20` (tests only) delivers the unmap between exec submit and completion.

## 4. Not verified / residual

- Whether the real guest sends op 2 at all in the failing runs, in what order relative to 0x25 and to reusing the pages, and whether the descriptor slot and page list are still readable at the doorbell. The glue reads them at the doorbell; nothing earlier is possible without a hook on the guest's table writes. If they are already cleared at op 2: ledger `release_nodesc` counts it, and the release still reaches the library (it needs only the id), but the ledger has no pages for that release.
- Same pages, same page list re-used for a new surface under the same id cannot be told from the old one (ABA): that surface stays released (no write-back) until its descriptor changes.
- A release for an id that has no mirror surface and no later creation is not remembered (`no_surface`); a surface created later over a still-readable stale descriptor is not blocked (the tombstone exists only for a surface that was registered at the release).
- Queue overflow (64 events between two applications) loses events (`overflow`); events are applied only when the exec thread next touches a mapped surface, so a store racing the unmap on another thread is not prevented (the in-flight case is covered only where the finish runs after the apply).
- The live frame pump keeps reading through the cached `p->last_mapping` descriptor after an unmap: read-only hazard (a read of reused pages shows garbage, nothing is written); not changed.
- Reads (pull) of a released surface are unchanged; the first exec after a re-registration writes nothing (dropped) and the second one writes.
- Android build (CI) and device behaviour not run. The APK still uses the pinned lagfx without the API: the glue's weak references then forward nothing and the ledger has no context (all stores are "no context").

## 5. Writer tag and ledger v2 (agentAZ; lagfx `agentAZ-lagfx` on top of 571058c, Henge `agentAZ`; read-only, nothing here changes what the library writes)

Why: in run 20261222-102106-616 (APK = Henge 78599d6b + lagfx 571058c, `LAGFX_ARM64_WRITE_SHADOW=1`, release switch off, immediate write-back) the ledger flagged 9 stores of exactly 16 KiB with no library context (`ctx=0 map=0 task=0 ref=0`) on pages of the four initial 960x24 surfaces released at 20.473 s, and could not say which code wrote them; and the page set was reset once (`hash_resets=1`, 216 -> 12,740 released pages) so later violations could have been missed.

### 5.1 Writer tag (library: `src/common/write_tag.[ch]`, public `lagfx_arm64_write_tag()` / `lagfx_arm64_write_tag_enable()`, `LAGFX_HAVE_WRITE_TAG`)

A thread-local label, set around every `shell.write_memory` site of the library and read by the glue (weak symbols: an older library = `writer=untagged`, mapped write-backs still `mapped_wb` through their context). Off until the glue calls `lagfx_arm64_write_tag_enable(1)` (only when `LAGFX_ARM64_WRITE_SHADOW=1`); off = one load of an int per site. No library decision reads it.

| writer | sites |
|---|---|
| `task_write` | `guest_download` from `exec_finish` (a GPU-written task buffer / texture back into its pages through `lagfx_arm64_task_write`; the page table is walked at WRITE time) |
| `sync_to_guest` | `guest_download` from the synchronize commands 0x35 / 0x3e (`lagfx_a64_res_sync_to_guest`) |
| `info_reply` | information-segment replies (arm64 `lagfx_info_dispatch_a64`, x86 `lagfx_info_reply`), 4..32 bytes |
| `stamp` | stamp cell advance (`stamp.c`), 4 bytes |
| `display` | scanout write-back (`display.c` clear / rendered frame, `display_blit.c`, legacy `lagfx_vk_render_target_to_guest_surface`), shared-state blob (`handlers/display`), vblank mailbox (`timer.c`) |
| `mapped_wb` | `ms_finish_down` (the library's write context is set too) |
| `ring` | read-pointer publish (`ring_common.c`) |
| `other` | CmdGetDeviceInfo / CmdGetDeviceInfo2 |
| `untagged` | no tag and no context |

Tag fields: `task`, `ref`, `kind` (buffer / texture / mapped), `obj` (16 KiB page number of a task object = task address >> 14, mapping id of a mapped surface, gpa >> 14 for display / other), `length` (bytes of the object), `off` (byte offset of this store inside the object; the loop of `guest_download` updates it per page).

### 5.2 New line fields

`g7-wshadow-violation:` keeps every old field and appends: `writer=<name> w_task= w_ref= w_kind=<buffer|texture|mapped|none> w_obj=0x.. w_len= w_off= page=0x<gpa of the hit page> page_hits=<violating stores on that page so far> maps_since_release=<mapper op 1 events between the release and the store; -1 unknown> page_reregistered_later=<1 the page was registered again (op 1) before this line was printed, 0 not, -1 evicted> rec_lost=<1 the 256-record ring no longer holds the release>` (`after_release_ms=-1.000` when `rec_lost=1`). `g7-wshadow-ring:` appends `writer= w_task= w_ref= w_kind= w_obj= w_len= w_off=`.

`g7-wshadow:` appends `hash_live= hash_cap=65536 hash_evictions= evicted_unflagged= evicted_reregistered= evicted_up_to_rec= page_out_of_range= hits_rec_lost= writes_by_writer=untagged:N,task_write:N,sync_to_guest:N,info_reply:N,stamp:N,display:N,mapped_wb:N,ring:N,other:N war_by_writer=<same names: violations>`. `hash_resets` stays in the line and is always 0.

### 5.3 Released-page set without a reset

Open-addressed table of 131,072 slots (8 B: page + 1, newest record) + 1 B flags (re-registered, violation count) + a FIFO of 65,536 insertions (8 B) = 1.70 MB (`RESULT` line of tests/test_wshadow.c); whole ledger 2.35 MB (ring and records included). More than 65,536 live pages: the OLDEST insertion is evicted (backward-shift delete, no tombstones), `hash_evictions` counts it, `evicted_unflagged` counts the evicted pages that never took a violation and were never re-registered (those are the ones a later store could have hit unseen), `evicted_up_to_rec` is the highest release record that lost a page. A page released again is younger (its older queue entry is stale and evicts nothing). Residual risk, now measured instead of hidden: a store on an evicted page is not flagged (`evicted_unflagged` > 0 and a store count to those pages unknown); pages above 2^32 - 2 are not tracked (`page_out_of_range`). A hit whose release record was overwritten (256 kept) is no longer ignored: it is a violation with `rec_lost=1`.

### 5.4 Tests

`tests/test_wshadow.c` cases 7..11 (writer tags per writer, report fields, 73,728 pages = exactly 8,192 evictions with chains intact, stale queue entry, rec_lost / page_hits / maps_since_release / page_reregistered_later, memory < 2 MB) and `tests/test_lagfx_mapped_release.c` cases W1..W4 on the real library (mapped write-back after the unmap = `mapped_wb`; a task buffer on a released page written by exec finish = `task_write`; by a synchronize = `sync_to_guest`, with task / ref / kind / page / length; tag switch off = `untagged`). `tools/lagfx-mapped-release-test.sh` runs them with the unchanged O / R / D cases and `test_lagfx_immediate_wb_reuse`.

### 5.5 Reading of run 20261222-102106-616 (what the logs show; DEMONSTRATED / CONSISTENT / UNKNOWN)

- The only library code that stores exactly 16,384 bytes at a 16 KiB-aligned address without the mapped write-back context is `guest_download` through `lagfx_arm64_task_write` (DEMONSTRATED by reading every `write_memory` site: stamps 4 B, ring 4 B, info replies <= 32 B, device info <= 4 KB, shared state 0x220 B, scanout frames are the whole frame, and every `to_guest` surface transfer is inside `ms_finish_down` which sets the context). Which of its two callers (exec finish, synchronize) is UNKNOWN from the ledger alone; the lagfx log times point to the synchronize commands (below).
- Clock: the ledger's `t=` is the glue's; the lagfx log's `t=+ms` (diag cmd lines, `g7-cmdring`) is the library's. Ledger ring entries carry the library's exec number, and the diag lines carry op 0x43's counter n, so exec 1024 / 1049 / 1051 / 1052 / 1053 / 1054 give ledger - library = 1.355 .. 1.43 s (1.36 s typical, the rest completion lag). CONSISTENT, not exact: +-0.07 s.
- The 9 violations fall into 5 clusters at library time 35.67 / 41.34 / 48.35 / 49.64 / 49.89 s; each lies inside a burst of synchronize commands (op 0x3e: n15-17 at 35.676-35.689, n21-23 at 41.342-41.350, n27 at 48.345 (n28-36 follow at 48.353-48.359), n37-43 at 49.631-49.660, n44-48 at 49.890-49.900), of 52 synchronize commands in the whole run (CONSISTENT: five of five clusters, no violation at the other bursts at 47.8 s and 54.3-55.1 s, 15 execs per second do not explain the pairing).

