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

At the top of `cb_write_memory` (both exits) one store = one call. Library context from `lagfx_arm64_write_context()` (thread-local, set around the stores of `ms_finish_down`): mapping, per-mapping generation, mirror creation generation, task / ref of the exec's object, write-back generation (`gen`), exec counter, `ev` bits (1 object removed by 0x25, 2 task dropped, 4 rebuilt after REDEFINE; informational, counted only). Ring: 4096 entries; stores of one write-back are ONE entry (span, bytes, store count), stores with no context only if they touch a released page. Released set: hash on 16 KiB page numbers from op 2 (`pages` read from the descriptor's page list at that moment), 256 release records (8 page runs each), reset (counted) when half full. Op 1 marks pages of a new registration RE-REGISTERED. A store on a released page that is not re-registered = `write_after_release`; split by `after_release_inflight` (context `gen` <= the library's last write-back generation read at the release = submitted before the unmap, completed after) and `after_release_late` (a later exec). `after_reregistration` counts the normal case. First 32 groups keep details.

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
