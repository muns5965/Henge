# Host regression tests for the backend-lifecycle GAPs

Branch `agentBA` (Henge, from cw c0200c5e); lagfx = `agentBA-lagfx` (= fix-strip-restart 571058c, **no library change was needed**). Follow-up of `docs/research/backend-lifecycle-correspondence.md` (GAP-1..4) and `docs/research/mapped-release-switch.md`.
Everything below ran on the host only: the library's own harness `tests/arm64-mapped-unit.c` (fake guest RAM, fake mapper table, real command dispatcher `channel_compute_dispatcher_drain`, lavapipe), ASAN+UBSAN, LAGFX_VK_VALIDATION=1 (no validation messages), each binary under 2 s. **Nothing was run on a device**; whether the real guest sends 0x28, or what it does to the descriptor after op 2, is not touched by these tests.

## Files (all new)

| File | Role | In default lists? |
|---|---|---|
| `tests/lagfx_gap_common.h` | shared drivers (start / stop / 0x25 / 0x28 / exec with REF_VB flags / canary) over the lagfx harness | no |
| `tests/test_lagfx_gap_checks.c` | hypotheses expected to PASS (P0-P4, V0-V3); exit 1 on a defect | no (own script) |
| `tests/test_lagfx_gap_known.c` | DEMONSTRATED gaps X1, X2a, X2b, X3, X4; exit 0 = behaviour as recorded, `GAP_STRICT=1` exit 1 while a gap exists | **no, known-gap file** |
| `tests/test_lagfx_gap_known_compute.c` | DEMONSTRATED gap X2c (compute kernel cache), harness `arm64-compute-vtmts-541-e2e-unit.c` + fixture | **no, known-gap file** |
| `tests/test_pvg_gap_pump.c` | Henge side GAP-4 (includes `tests/test_pvg.c` with `PVG_TEST_NO_MAIN`, flat RAM, no Metal = `p->metal` NULL as on lagfx) | no |
| `tools/lagfx-gap-tests.sh` | builds and runs all of the above | no |

Convention: every case prints `RESULT <name>: DEMONSTRATED GAP | PASS ...`; a "known" file returns 0 while the recorded gap exists and reports it; a controls (`P0`, `V0`, `X1 control`, `X2 control`) prove the detector can see the write / the forget / the rebuild.

## Commands

```
# lagfx library, host, sanitized (about 60 s)
cd <lagfx worktree>   # agentBA-lagfx
meson setup /dev/shm/ba/b -Dtests=false -Db_sanitize=address,undefined -Db_lundef=false
ninja -C /dev/shm/ba/b libapplegfx-vulkan.a
# tests (about 13 s for all, three lagfx binaries + the Henge one)
cd <Henge worktree>   # agentBA
LAGFX_SRC=<lagfx worktree> LAGFX_BUILD=/dev/shm/ba/b tools/lagfx-gap-tests.sh /dev/shm/ba/out
GAP_STRICT=1 ...same...   # exit 1 while any known gap exists
```
Without `LAGFX_SRC` / `LAGFX_BUILD` only the Henge pump test runs ("SKIPPED lagfx part ... NOT RUN" is printed).

## Results

| Test | Case | Result |
|---|---|---|
| `lagfx_0x28_arm64_forget` | X1 | **DEMONSTRATED GAP** |
| `lagfx_0x25_forgets_render_objects` | X2a render object table, X2b state_ids, X2c compute kernel cache | **DEMONSTRATED GAP** (all three) |
| `lagfx_pay_last_after_unmap` | P1-P4 (release switch ON) | **PASS** (hypothesis refuted with the switch on) |
|  | X3, X4 (switch OFF, today's default) | **DEMONSTRATED GAP** (consequence of GAP-1) |
| `lagfx_live_pump_after_unmap` | U2 | **DEMONSTRATED GAP** (read hazard) |
|  | U3 (present bit cleared) | PASS |
| task-VA write-back claim | V1, V2, V3 | **PASS** (claim confirmed, no defect) |

### X1 lagfx_0x28_arm64_forget (GAP-2)
Drive: ARM64 mode; exec over REF_M1 creates the mirror object; `submit(0x28, {task=1, tag, size, ref=REF_M1})` through the real dispatcher (`channel_compute_dispatcher.c:296-301` -> x86 `lagfx_iosurface_lookup`; no extra hook needed, the harness `submit()` is enough). Control: `0x25 {1, REF_MB}` forgets its mirror object (lookup NULL).
Observed: the mirror object of REF_M1 is **not** forgotten; the x86 handler read payload+0 (the task id 1) as a surface id and registered a tracker in `p->resources` (`lagfx_resource_lookup(&p->resources, 1, 0)` non-NULL); relisting the ref with an unchanged entry reused the very same object (`mapped_created` unchanged). So the original's "remove args[3]" has no counterpart. Reachability is still unknown (census K08: 0 seen); if the guest never sends 0x28 in ARM64 mode this is latent.

### X2 lagfx_0x25_forgets_render_objects (GAP-3)
Drive: pipeline ref REF_PIPE (type 7) used by an exec; `0x25 {1, REF_PIPE}` through the dispatcher.
- X2a: `lagfx_a64_exec_task_census(...).render` stays 1; the next exec naming the ref does not call the pipeline resolver again (calls 1 -> 1). Control in the same test: a changed table entry (payload at another address) does call it, so the counter sees rebuilds. The mirror objects of the task are forgotten as designed (X2 control).
- X2b: a `lagfx_state_ids_issue` handle (kind 1, task 1, ref REF_PIPE) still resolves `LAGFX_SID_OK` after the 0x25 (resolve only compares the entry words, which did not change).
- X2c (`test_lagfx_gap_known_compute.c`, real VTMTS compute kernel fixture): after `0x25 {task, REF_PIPE}` the compute census stays 1 and the next dispatch does not re-resolve. Control: `0x20` drop-task does drop the kernel.
Consequence: GPU-side stale state only (a pipeline/sampler/kernel built from an old payload is reused when the guest recycles the ref with unchanged 12-byte entry but new payload bytes). No guest write.

### lagfx_pay_last_after_unmap (ARM64 mapped surfaces, `LAGFX_ARM64_MAPPED_WRITEBACK=swap`)
Shape: exec flag 2 over REF_M1 (frame owed, nothing written), the guest unmaps and reuses the pages (canary, descriptor and page list untouched), the last object is released by `0x25`, then a display command / idle present.
- P0 control (no unmap): 0x25 of the last object pays the owed frame (`ms_pay_last` writes). So the later cases would see a write if one happened.
- X3 (switch OFF, nothing reaches the library): **the owed frame is written over the reused pages at 0x25**. Same for X4 (object released while an exec is in flight: deferred to the dead list, paid at `dead_flush`). This is the GAP-1 consequence for swap mode: with no unmap knowledge `ms_pay_last` cannot refuse.
- P1 (`LAGFX_ARM64_MAPPED_RELEASE=1`, event queued, **no exec in between**, 0x25 immediately): canary intact. The queue is applied inside `ms_record_down` (`ms_rel_drain` at arm64_resources.c:1339) which `ms_pay_last` calls, so the release is seen even if no exec drained it. P2 (event applied by an exec first), P3 (two refs, last released), P4 (release while an exec is in flight, test hook 7 holds the fence): canary intact, including the later display command.
Residual (not tested): an op 2 that arrives after the 0x25 (order unknown, doc mapped-release-switch.md section 4), and the 64-entry queue overflow.

### lagfx_live_pump_after_unmap (Henge, GAP-4)
`tests/test_pvg_gap_pump.c`, test_pvg.c conventions: a BGRA surface mapped and swapped (`p->last_mapping`), mapper ring op 2 for that id (consumed: completed index 1; no backend, as on lagfx), the guest fills the pages with a canary, descriptor untouched. U2: `hv_pvg_lite_live_surface_bgra` rc 0 and **the frame contains the canary**: the pump still reads freed pages (read only, nothing written). U3: after the guest also clears the descriptor table entry's present bit the frame is discarded (rc -1, buffer untouched). What a real guest does to the descriptor after op 2 stays unknown. A fix would be a `last_mapping` reset on op 2 in `do_mapper`; the test then turns the U2 line into PASS and `GAP_STRICT=1` can gate on it.

### Task-VA write-back (guest_download / `lagfx_arm64_task_write`)
Claim "writes to pages translated at WRITE time": **confirmed**. `lagfx_arm64_task_translate` walks the guest page table on every call (`guest_download`, arm64_resources.c:721, 16 KiB steps). Drive: buffer REF_VB (type 1, mirror holds the uploaded bytes). V0 control: guest modifies the page without telling, `0x35` synchronize writes the mirror back to the VA's current page. V1: the guest changes the leaf entry (same root pfn) to another physical page and fills the freed old page with a canary: after `0x35` the canary is intact; the new page received the mirror bytes. V2: leaf entry cleared (VA unmapped): nothing written (`unmapped_pages` +1). V3: same remap through an exec with flag 4 on REF_VB (`guest_download` counter +1): canary intact. Side finding (INFO, not a freed-page hazard): a remap to another page makes the host's last copy replace whatever the guest now has at that VA.
Not covered: object built under another root_pfn (already refused by `root_wb_refused`, existing tests), compute buffers with `LAGFX_ARM64_COMPUTE=1` (same `guest_download`), `ms` surfaces (covered by the mapped release tests).

## Not verified
- Real guest behaviour (0x28, op 2 ordering, descriptor after unmap); Android build; any device run. Library built only on x86 lavapipe with sanitizers.
- X2: "stale" means the host keeps an object the original removes; whether the real guest recycles a ref with an unchanged entry but different payload is not shown here.
- The pump test models the descriptor as the test_pvg.c convention; the real `lagfx_mapper_events` / glue are not in that binary.
