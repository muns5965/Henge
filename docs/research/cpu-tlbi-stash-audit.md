# CPU 측 TLBI / TLB stash 감사 (cpu-tlbi-stash-audit)

Scope: focused audit of the remote-TLBI fast path, the TLB stash, and (cheaply) LDXR/STXR, as suspects for a freed malloc chunk header being modified (WindowServer `free_list_checksum_botch`, about 57 s after boot). Read of product code plus host tests. **No product code was changed.** No probabilities are assigned; "DEMONSTRATED" means a test reproduces it against the real emulator functions, nothing more.
Base: branch `agentAV` on `2d311437`. Companion: `docs/research/guest-memory-write-audit.md` (host/device side).

Tests (all under `tests/`, built with `tests/test_tlbi_host.sh`, scratch in `/dev/shm`, x86-64 host with the existing `tests/test_jit_x86shim.h`, the arm64 JIT code is not executed):

| file | status | what |
|---|---|---|
| `tests/test_tlbi_stash.c` | PASSES (default-list eligible) | single-threaded TLBI x stash semantics, 97 checks |
| `tests/known_fail_tlbi_inflight_store.c` | FAILS = defect demonstrated, keep out of default lists | in-flight store racing TLBI+DSB (deterministic part and two-thread stress) |
| `tests/known_fail_excl_aba.c` | FAILS = divergence demonstrated, keep out of default lists | LDXR/STXR A-B-A |
| `tests/tlbi_host_common.h`, `tests/test_tlbi_host.sh` | scaffolding | |

What is real and what is re-implemented in the tests: `hv_sysreg_sys` (the TLBI handler), `hv_tlbi_apply`, `hv_tlbi_drop_remote_va/range`, `hv_cpu_post_tlbi`, `hv_cpu_sync`, `hv_cpu_process_requests`, `hv_tlb_switch_user`, the stash functions, `hv_tlb_refill`, `hv_mmu_walk`, `hv_mem_emulate` are the product functions (linked from `core/*.c`). The only re-implemented piece is the emitted store sequence `load write_tag; sub; mask; cbnz; load addend; strb` (`tests/tlbi_host_common.h` `fast_store`, mirroring `core/translate.c:1082-1107`), because translated code is arm64 and the host is x86-64. The DSB after the TLBI is a seq_cst fence in the test (the emitter passes the guest DSB through, `core/translate.c:1731`). x86 TSO is stronger than arm64, so reordering effects specific to arm64 cannot show up here, only the missing wait.

## 1. Answers to the concrete questions

**Q1. Can vCPU B perform a store through a stale translation after A has completed TLBI + DSB and continued?**
Yes, by construction, for a one-page or small-range inner-shareable TLBI. Call chain:

1. `core/sysreg.c:488-499` (comment says it): for IS/OS forms, "the others' TLB entries, stashed entries and cached branch targets for it go from here (hv_tlbi_drop_remote_va), with nobody waited for unless a page walk or cache fill of theirs raced".
2. `core/sysreg.c:517-537`: for `npages > 0` (VA forms, and 16 KB-granule range forms up to 32 pages or `HV_RANGE_DROP`), A calls `hv_tlbi_drop_remote_va` (or `_range`) on each other CPU. If it returns 1 then `done` is true and `if (done) continue;` (`:537`) skips `hv_cpu_post_tlbi` (`:539`) and `hv_cpu_sync` (`:542`). A returns and the guest's DSB falls through with B not asked to do anything and not waited for.
3. `core/mmu.c:733-765` `hv_tlbi_drop_remote_va`: A stores `HV_TLB_INVALID` into B's `read_tag/write_tag/exec_tag` with relaxed atomic stores (`:746-749`), a seq_cst fence, `ijc_drop_va`, and a re-check of B's `walk_seq`/`ijc_seq` (`:757`). That re-check only detects a page **walk or branch-cache fill** of B that overlapped. It does not detect a load/store of B that already passed its tag check. The same for `hv_tlbi_drop_remote_range` (`:772-806`, tag stores at `:789-792`).
4. B's store fast path (`core/translate.c:1082-1107`): `LDR tag; SUB; UBFM; CBNZ` then `LDR addend` (`:1107`) then the store. Nothing after the check re-validates the tag, nothing publishes "access in progress" (neither `walk_seq` nor `ijc_seq` is touched), and B only reads `exit_req` / posted requests at block exits. Grouped accesses (`core/translate.c:1020-1031`, `role == 1/2`) check the TLB once and keep the host addend in `cpu->gaddend[slot]` for the following loads/stores of the block, so for those the window is the rest of the block, not 3 instructions.
5. Therefore a B store that passed its check before step 3 and executes after A's DSB (host preemption of the vCPU thread between the check and the store, or a store later in a group) writes the **old physical page** after A has seen the TLBI complete. Only the posted path (`hv_cpu_post_tlbi` + `hv_cpu_sync`, `core/machine.c:185-199`, `:285-320`) waits for B's block boundary, and that is used only when the drop raced a walk/fill (`race_kind`), the VA is kernel/unsupported by the drop (`-1`), or the TLBI is not VA/small-range (`why` 1, 2, 3 at `sysreg.c:521-535`).

**Violated guest-visible guarantee.** Arm ARM semantics of `TLBI <op>IS; DSB ISH`: when the DSB completes, the TLB maintenance has completed on all PEs in the domain, no later access may use the invalidated translation, and every earlier access that used it has been observed. The emulator violates the "accesses that used the old translation are complete" half (the access is still in flight), which lets the page be freed/reused by the guest (xnu does exactly this after `pmap_remove` + TLBI + DSB) while a store to it is still pending.
Not violated: nothing was found where a *new* access that starts after the TLBI completes still hits the old entry in the single-address-space case (stress counter "began their TLB check after TLBI+DSB": 0 in all runs, see section 3).

**Q2. What does the stash hold, who consumes it, can it resurrect an invalidated translation?**
- Holds (`core/machine.h:165-173`, `core/mmu.c:1204-1293`): when TTBR0 changes (`core/sysreg.c:203-210` calls `hv_tlb_switch_user`), the outgoing process's **user** TLB entries (full `HvTlbEntry` copies incl. `addend` and the three tags, `s->ent[k] = *e`, `:1235`) are saved under the outgoing TTBR0 (ASID included), up to `HV_STASH_CAP` (1024) entries in one of 8 stashes. The live user entries are wiped.
- Consumed only by the same CPU in `hv_tlb_switch_user` (`:1244-1290`) when TTBR0 returns to that value and `gen == saved_gen`; entries whose three tags are all invalid are skipped (`:1260`); writable entries get `write_hint` + a code-page recheck (`:1268-1284`).
- Invalidation: `stash_drop` (ASID / all) bumps `gen` (`:1066`), so the whole stash is rejected at restore; `stash_drop_va` / `stash_drop_range` (`:1074-1117`) clear tags of matching entries without touching `addend`. Local TLBIs reach them through `hv_tlb_flush_va_page` (`:500-508`), `hv_tlb_flush_va_asid`, `hv_tlb_flush_user`; remote ones through `hv_tlbi_drop_remote_va/range` (`:740`, `:779`), and through the posted request path.
- Resurrection possibility: the remote drop of a stash runs while the owner may be inside `hv_tlb_switch_user` (which rewrites `s->ttbr0`, `s->n`, `s->ent[]`). That is covered by `walk_begin(cpu, HV_WALK_ANY)` (`:1214`, `walk_seq` odd) plus the s1/s2 re-check, which makes the remote side post instead (race_kind counters nonzero in the stress run: 19 200 `race_kind[0]` and 4 841 `race_kind[2]` in the stash mode of one run, so the protocol is exercised and holds in what was measured). By reading, the restore cannot bring back a translation that a completed (non-raced) drop cleared: tags are cleared and the restore skips all-invalid entries; the ASID/all case invalidates by `gen`. The **single-threaded semantic test finds no resurrection** for VAE1IS, VAAE1IS, VAE1OS, RVAE1IS (2 pages and 64 pages), ASIDE1IS, VMALLE1IS, local VAE1 and VMALLE1 (sections 2 and 3). Residual stash-specific risk is only the in-flight store above (a store through an entry that is live in B's TLB while B is in the stash-using process), which is the same defect, not a stash defect.
- Not stash-related but worth stating: the stash is keyed by full TTBR0 (BADDR + ASID). TLBIs by VA/ASID match on the ASID field (`(t >> 48) != asid`, `:1082`). A TLBI with the *wrong* ASID leaves the stashed entry (test "info: VAE1IS asid Y", expected architecturally).

## 2. DEMONSTRATED

**D1. TLBI VAE1IS + DSB on A returns while B has a store in flight through the old translation; the store then lands in the old page after A has reused it.**
- Test: `tests/known_fail_tlbi_inflight_store.c` part 1 (deterministic). B takes the tag check (real `hv_tlb_refill` filled it), is stopped between the check and the store, A changes the PTE, issues `TLBI VAE1IS` through `hv_sysreg_sys` (A returns in 2.5-8.9 us in all runs, B still stopped, A never waited, "B timed out waiting for A: no"), the fence, writes a 0xC5 canary over the old page, then B resumes.
- Result: `old page byte 0x123 = 0xb2` (B's store) instead of the canary, `VIOLATION` x2, exit 1. 
- Why a stop between check and store is realistic: it is exactly what the host scheduler does to a vCPU thread (2 fast cores, 2 vCPUs + display/UI/device threads); the stress test below produces the same event without any artificial stop.
- Code: `core/sysreg.c:517-537` (no post/sync when drop returns 1), `core/mmu.c:733-765` (drop only guards walks/ijc fills).
- Consequence class: the late store targets physical page P1, which the guest has already freed and handed to another owner; a freed malloc chunk's first words (header/free-list pointers) are written by a stale store. This matches the symptom class (a freed chunk header modified while free). It is **not** shown that this is what happens in WindowServer.

**D2. Stress corroboration (not deterministic, host-scheduling dependent).** Same file, part 2, A remaps VA between two pages ~30 us apart (`TLBI VAE1IS` + fence, then canary over the freed page, scan after 2 us and 25 us), B hammers 1-byte stores through the VA with the real refill path; 2 spinner threads on 2 cores for preemption.
Measured (one run each, `known_fail_tlbi_inflight_store 6 2`; other runs with 0..2 spinners in this document's development gave the same qualitative result):
- plain: 98 457 remaps, **339 freed-and-reused pages were hit by a B store after TLBI+DSB** (earlier runs: 1 012, 3 125, 8 626, 10 939 with 0..2 spinners; the rate varies with host load, it was never 0 in the plain mode).
- stash (B switches X -> Y -> X every iteration through `hv_tlb_switch_user`): 28 985 remaps, 13 hits (earlier runs: 6, 8, 26, 89, 198).
- Of the 274 894 138 / 20 706 077 stores, **0** began their TLB check after the TLBI+DSB of the remap that freed the page and still hit that page. So every late store was an in-flight one (check before, store after); no stale entry was found to be *used by a later access*, including in the stash mode.
- Product counters in the same run: of 77 499-98 457 TLBIs only 1 418 (plain) / 5 905 (stash, B is mostly in a walk-like state) had to wait for B (`posted_kind[0]`); the rest returned immediately, consistent with D1.

**D3. LDXR/STXR succeeds after another CPU stored the same value (A-B-A).** `tests/known_fail_excl_aba.c` (through the real `hv_mem_emulate`, helper path `core/memop.c:538-575`): control cases pass (no write -> status 0; different value -> status 1); "other CPU stored the same value" and "0x3333 then 0x1111" both give status 0 where the architecture requires 1 (global monitor cleared by the other observer's store). 2 failures of 12 checks.
The emitted fast form (`core/translate.c:907-960`, LDXR records value, STXR is CASAL against the recorded value) has the same value-compare semantic; its comment already says "only an ABA change goes unnoticed". The JIT form cannot run on this host, so the inline form is established by reading, the C helper form by test. Relevance to the malloc symptom is **not established**: it only matters for algorithms that depend on an unchanged-value-but-written case (lock-free pop/push with reuse, e.g. a freed element re-pushed).

## 3. PLAUSIBLE (reading only; no test, or test cannot reach)

- **P1. Grouped accesses widen D1's window to the rest of the block.** `core/translate.c:1020-1031` / `:1081-1107`: the group head checks the tag and stores the page addend in `cpu->gaddend[]`; following accesses (`role == 2`) use it unchecked. A remote fast drop during the block is not seen until the block exits. Not tested (needs translated code); by reading the window is up to the group's range rather than 3 instructions.
- **P2. arm64 memory ordering.** The remote drop uses relaxed tag stores + seq_cst fence on A, while B's check+store carries no acquire/barrier. On arm64 hardware B's store could additionally become visible later than program order suggests relative to A's canary write; D1 already needs no reordering, so this only widens it. x86 test host cannot show it.
- **P3. Remote drop of kernel VAs.** `hv_tlbi_drop_remote_va` handles kernel VAs too (`if (!((va >> 55) & 1)) stash_drop_va`, `:740`; tags are cleared for all three tables, `:744-749`) with the same no-wait semantic. xnu remaps/frees kernel pages continuously (the code's own comment, `core/mmu.c:445`). The same D1 mechanism applies; only user VAs were stress-tested.
- **P4. Slow-path accesses (`hv_vmem_xfer`, `core/memop.c:288-310`, `hv_mmu_access` `core/mmu.c:685-700`)** translate through the TLB and then copy without any in-flight marker; same class as D1. Not tested.
- **P5. Posted-path wait scope.** When the drop raced and is posted, A waits for B's ack at B's next block exit (`hv_cpu_process_requests`, `core/dispatch.c:1204`); that covers in-flight stores of the *translated block* but a CPU in a long-running helper (device MMIO, `hv_vmem_xfer` of many pages, `core/memop.c:288`) acks only after it. Not an ordering error (A waits), only a latency; listed so nobody reads it as a hole.
- **P6. Slow-path LDAR/STLR as plain memcpy (`core/memop.c:648-743` per the prior audit):** not examined in this pass (see NOT VERIFIED).

## 4. REFUTED (for the situations the tests cover)

- **R1. "The stash can bring back a translation that a TLBI already invalidated" (single-threaded, B parked, TLBI before the switch back).** `tests/test_tlbi_stash.c`, 97 checks, 0 failures, run in two modes each (B live in X; B put aside in the stash while running Y): VAE1IS, VAAE1IS, VAE1OS (page), RVAE1IS 2 pages and 64 pages (small drop path and posted path), ASIDE1IS, VMALLE1IS, local VAE1 and VMALLE1 issued by B. In every case a covered VA returns the **new** page after the switch back. Sensitivity controls in the same test: a local `TLBI VAE1` on A leaves B's entries (architecturally correct) and the test sees them as OLD; a wrong-ASID TLBI leaves the stashed entry OLD (informational); an uncovered VA (`va3`) returns live from the stash (so the stash path was really exercised). Also passes under `CC=gcc SAN=address`.
- **R2. "A single-page remote TLBI leaves a stale entry that a *later* access (check begun after TLBI+DSB) uses."** In both stress modes (6 s each, ~275 M and ~21 M stores, 0 spinners to 2 spinners) zero stores that began their check after the completed TLBI hit the freed page. Only in-flight stores were observed (D1/D2). This narrows the hypothesis: the missing piece is the in-flight access, not a surviving or resurrected entry. (Limit: single VA, one page, two CPUs, x86 host.)
- **R3. "The walk race (walk reads the old PTE, fills after the TLBI)".** Not reproduced: in the stress runs the product counters show thousands of drops that raced a walk (`race_kind[0]/[2]` 1 700-19 200 per run) and these were posted and waited; no store began after completion on a stale entry (R2). The walk_seq protocol held in what was measured.

## 5. NOT VERIFIED

- Nothing was run on arm64 or on the phone; translated code (including grouped accesses, `HV_HOIST_CHECK`, and the inline LDXR/STXR) was not executed; arm64 reordering (P2) is untested.
- Whether any guest thread actually stores to a page while another CPU unmaps it in the failing run. D1 shows the emulator would let it corrupt the new owner; it does not show xnu or WindowServer produces that pattern 57 s after boot. A discriminating device experiment is possible without product edits to the logic: force the posted/sync path for the VA and small-range case (the code already supports it: `npages = 0` makes `done` false, `core/sysreg.c:521`; the `hv_knob[HV_K_RANGEDROP]`/`HV_RANGE_DROP` knob only affects ranges, there is no knob for single pages, so this needs a one-line local patch and was not done here) and see whether the checksum failure disappears. Not performed.
- `core/memop.c:648-743` LDAR/STLR slow-path memcpy; `core/memop.c:288` `hv_vmem_xfer` in-flight behaviour; kernel-VA drops under stress (P3, P4).
- Stash behaviour with more than 2 CPUs, with real TTBR0/ASID reuse and nG/global entries (the stash ignores nG; xnu's shared region is global-looking), `HV_WALK_LOG` knob on (the stress ran with the knob off: `walks_elsewhere` then accepts only "no walk at all").
- Stress numbers depend on the load of this shared 2-core host; only the deterministic D1 and the "never zero" qualitative result of D2 are claims.

## 6. How to run

```
tests/test_tlbi_host.sh test_tlbi_stash                       # passes, ~0.1 s after build
tests/test_tlbi_host.sh known_fail_excl_aba                   # fails by design (2 of 12 checks)
tests/test_tlbi_host.sh known_fail_tlbi_inflight_store 6 2    # fails by design; args: seconds per mode, spinner threads; ~12 s
CC=gcc SAN=address tests/test_tlbi_host.sh test_tlbi_stash    # ASAN (clang's ASAN runtime is not installed on this host; gcc's is)
```
The known-fail files are not in `Makefile` `TESTS` and not in any default list; the Makefile was not touched.
