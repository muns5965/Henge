# Guest RAM backing and the original Metal memory sharing: can the Android write-back reach guest RAM through shared memory?

Status: SOURCE-ONLY study (2026-12-13). No product code, no diagnostic, no build setting, no APK change, no device run. Nothing here repeats `docs/zero-copy-plan-2026-12.md` or
`docs/zero-copy-feasibility.md` of libapplegfx-vulkan ("the plan doc"); it answers the one question that document left open (section 1.0 item 4 and 1.5 of the plan doc: "how guest RAM is
mapped, and whether the shell can offer a stable pointer") and records what the ORIGINAL Metal device does.

Labels: **[source-says]** = stated or directly implied by code or a comment I read in this repository or in libapplegfx-vulkan (file:line). **[unknown]** = not decidable from the
sources read (needs a device, a kernel or a vendor document). Paths are relative to the Henge repository unless prefixed `lagfx:` (libapplegfx-vulkan, read-only,
`/home/claude/muns5965/libapplegfx-vulkan`).

Sources read: `devices/vmapple.{c,h}`, `devices/pvg_lagfx.c`, `devices/pvg_lite.c` (surface/complete/unmap parts), `devices/pvg_metal.m`, `devices/pvg_mac.m` (header and memory map only),
`devices/virtio_balloon.c`, `devices/virtio_blk.c`, `core/machine.{c,h}`, `core/mmu.c`, `core/memop.c`, `core/translate.c` (cache-maintenance parts), `core/sysreg.c`, `core/hv_wbguard.h`,
`host/vm.c`, `host/jit_region.c`, `host/hvf_ref.c` and `host/kvm_ref.c` (headers), `host/pvg_metal_stub.c`, `android/app/src/main/cpp/mem_jni.c`, `tools/arm64-litmus` and
`docs/arm64-litmus.md`, `docs/research/{guest-ram-setting,s8-y700-compat,perf-survey,device-lock-narrowing-design,extmem-probe-packaging}.md`; `lagfx:` `src/memory/task.c`,
`src/vulkan/surface_writeback.c`, `src/protocol/arm64_resources.c` (comments and the write-back finish), `src/vulkan/devinfo.c` (one line), `include/libapplegfx-vulkan.h`,
`tools/caps-profiles/*.json`, the plan doc.
NOT read, on purpose (licence rule of this task): the sources of Reims-vGPU, iDroid, Hamachi, apple-silicon-anyos, Simbox, and the parts of `docs/gpu-research/` and of the follow-up ledger
that describe them. Nothing below is taken from them.

## 0. Answer in one paragraph

[source-says] Guest RAM is ONE flat host mapping: `hv_phys_ptr(gpa) = region.host + (gpa - region.pa)` (`core/machine.c:565-569`), created in exactly one place (`devices/vmapple.c:312` on Android:
a private anonymous mapping). The guest CPU is Henge's own JIT on both macOS and Android (`host/hvf_ref.c:3-4`: "HengeVM itself never uses a hypervisor"); translated code and the TLB hold raw host
addresses of that mapping. The original Metal device does NOT copy guest-visible pixels on the write side: for an ordinary mapped display surface it builds a host-contiguous window of the
guest's 16 KiB pages with `vm_remap`, wraps the window in a no-copy shared-storage buffer, makes the texture a view of that buffer, and the GPU draws into guest RAM in place
(`devices/pvg_metal.m:214-255, 865-880, 953-957`). Android cannot do the equivalent today because (a) the RAM mapping is private anonymous, so `mremap(old_size=0)` aliasing is refused by the
kernel for it (`lagfx:src/memory/task.c:232-240`), and (b) even with an alias window, no recorded Android driver lists the extension that lets a GPU write into a host window
(plan doc 1.0). **Conclusion: structurally possible only as a large shell-architecture change (shareable RAM allocation plus an import-capable driver); on the recorded drivers it is blocked,
and the cost is too high for the expected gain.** Details and reasons in section 8.

## 1. Guest RAM allocation, backing, layout, GPA to host translation

1.1 [source-says] Size and entry. `hv_vmapple_create(..., ram_size, ...)` is the only caller that makes the main RAM (`devices/vmapple.c:272-318`; callers `host/vm.c:935` with `ram_mb ? ram_mb : 2048`,
`host/hvf_ref.c:154`, `host/kvm_ref.c:225`, `tests/test_devices.c:571`). The Android app value is 2048 / 3072 / 4096 MiB (`docs/research/guest-ram-setting.md:6,21-25`).

1.2 [source-says] Backing type, in the order the function tries them (`devices/vmapple.c:285-312`):
1. macOS/iOS only: `alloc_no_footprint()` = `vm_allocate` plus 128 MiB named memory entries tagged with the "no footprint" ledger, mapped over the range with `vm_map` (`vmapple.c:175-201`);
   skipped when `HV_RAM_NO_LEDGER` is set. Off Apple the function returns NULL (`vmapple.c:202-208`).
2. `HV_RAM_FILE`: `open` + `unlink` + `ftruncate` + `mmap(MAP_SHARED)` of the file, `ram_fd` kept (`vmapple.c:291-310`), a prefault thread (`vmapple.c:210-230`).
3. fallback: `mmap(NULL, ram_size, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANON, -1, 0)` (`vmapple.c:312`).
No `memfd_create`, `ashmem` or `AHardwareBuffer` call exists in `devices/` or in the runner sources `host/` (grep of `mmap(|MAP_SHARED|memfd|ashmem|AHardwareBuffer`; the only
memfd users are the JIT region `host/jit_region.c:63-100`, the frame file `host/frame_shm.c:49` and the probe code `android/app/src/main/cpp/mem_jni.c` and `tools/arm64-litmus`).

1.3 [source-says] Android build = case 3, by elimination: step 1 is Apple-only (`vmapple.c:202-208`), step 2 needs `HV_RAM_FILE` which the runner may never set
(`host/runner_vm_core.h:13`: "a RAM file (HV_RAM_FILE) ... none of which this runner may ever do"; the Android runner also scrubs `HV_*` names, `docs/research/device-lock-narrowing-design.md:51`).
`docs/research/guest-ram-setting.md:25` agrees ("one anonymous mapping ... the no-footprint path is Apple-only"). `docs/research/perf-survey.md:50` records swap on "the guest RAM mapping 2049 MiB".
Discrepancy: `docs/research/followup-ledger.md:247` says "memfd MAP_SHARED (anonymous on failure)"; the code read above does not do that (memfd is used only for the JIT region). Treat the ledger line as wrong
for guest RAM.
[unknown] The run-time mapping type of a real device run (no log line printed `perm=`/name for guest RAM was found in the docs; the g7-mem-map format that would show `rw-p [anon]` vs `rw-s` is `host/g7_mem.h:115,169`).

1.4 [source-says] Alignment. Whatever `mmap` returns: host page aligned, no extra alignment (`vmapple.c:312`); `host/jit_region.c:71` says the Android host page is "4 KB or 16 KB". The code assumes
guest and host pages are both 16 KiB (`docs/architecture.md:44`) but I found no assertion or check of it in `vmapple.c`. [unknown] the page size of the Y700 / S26 kernels.

1.5 [source-says] Regions. The main RAM is one `HvRam` at guest-physical `VMAPPLE_MEM = 0x70000000` (`devices/vmapple.h:42`; `vmapple.c:318`). Other RAM-type regions: the 1 MiB boot ROM, private anonymous, at
`0x00100000` (`vmapple.c:25,314,317`, `vmapple.h:23`) and the cfg window (`devices/cfg.c:125`). Maximum 8 (`core/machine.h:62`); `main_ram` is the largest region (`core/machine.c:442`).
Guest RAM is flat from its base: GPA to host = `host + (gpa - pa)`, no hole, one VMA.

1.6 [source-says] GPA to host translation used by the shell callbacks passed to lagfx: `cb_read_memory` / `cb_write_memory` call `lagfx_ptr()` (`devices/pvg_lagfx.c:174-192, 194-205, 236-253`) which calls
`hv_phys_ptr(g->m, gpa, length)` (`core/machine.c:565-569`: region lookup by `pa - r->pa < r->size`, NULL if the range crosses the region end). The address is used unchanged (`pvg_lagfx.c:169-173`).
Both callbacks are plain `memcpy` (stamp cell: one release store, `pvg_lagfx.c:241-247`) followed by `hv_dma_written()`. The library's own write-back copies one 16 KiB chunk per `write_memory` call
(`lagfx:src/vulkan/surface_writeback.c:60-70, 100-110`; the page list entry gives `((ent & ~1) << 12) + o`).

1.7 [source-says] `map_memory` is implemented as a COPY on purpose: `cb_map_memory` calls `lagfx_task_map_host_memory(task, at, host, len, read_only)` (`devices/pvg_lagfx.c:268-282`; comment 262-266:
"COPY, NOT ALIAS ... Aliasing needs guest RAM to be a shared (memfd) mapping; whether the Android runner has one is a question the design document lists first"). In the library the alias form is
`mremap(host, 0, len, MREMAP_MAYMOVE|MREMAP_FIXED, target)` and needs a `MAP_SHARED` source "otherwise EINVAL" (`lagfx:src/memory/task.c:228-290`), else it falls back to a copy (task.c:288-291).
[unknown] whether the kernel on the target devices refuses it for private anonymous memory as the comment says (the comment is the library author's statement, not a result on a device). The ARM64 path does not call
`map_memory` for the write-back at all (plan doc 1.0, repeated here only as the reason the finding matters for task-VA reads, not for write-back).

## 2. JIT / CPU-emulation direct access and cached addresses (what breaks if the backing changes)

2.1 [source-says] The guest CPU is the JIT on every Henge host (`host/hvf_ref.c:1-4`; `host/kvm_ref.c:1-8` is "written, never run" and is a reference tool). Guest loads/stores are host loads/stores through a
software TLB whose entries hold `addend = host_address - guest_va` (`core/cpu.h:23-28`, `core/mmu.c:648`), reused for execute tags (`hv_exec_key`, `core/cpu.h:32-34`, `core/mmu.c:656, 934-935, 1024-1029`).

2.2 [source-says] Raw host addresses of RAM live in:
- every TLB entry (`core/mmu.c:648`) and the write-hint / code-protect logic that compares host pages (`core/mmu.c:379, 386, 404, 576, 1179-1181, 1274-1285`);
- translated machine code as 64-bit literals: `ram->host` and `ram->code_pages` of the MAIN RAM are loaded as constants by the IC IVAU fast path (`core/translate.c:1226-1257`, literals at 1250 and 1257);
- `HvBlock.ram` back pointers (`core/machine.h:50-61`), the per-region arrays `code_pages`, `page_gen`, `whint`, `ijc_va`, `xhead` sized from the region (`core/machine.c:430-449`);
- `ram_of_host()` reverse lookups (`core/mmu.c:1129-1132`).
Consequence: the primary host address of the main RAM must be fixed before the first translation and for the life of the VM. Remapping, moving or re-importing the PRIMARY mapping would need a full
code-cache and TLB flush plus rewriting of literals already emitted; a SECOND mapping of the same pages (an alias) changes none of this.

2.3 [source-says] Other holders of the pointer, all reaching RAM through `hv_phys_ptr()`/`board.ram` (counts of `hv_phys_ptr`-family calls per file: `devices/pvg_lite.c` 42, `devices/pvg_mac.m` 11, `devices/virtio.c` 4, `devices/pvg_lagfx.c` 3,
`devices/pvg_metal.m` 3, `devices/bdif.c`, `devices/virtio_blk.c`, `devices/aes.c`, `devices/xhci.c`, `core/memop.c`, `core/mmu.c`, `core/exception.c` 1-2 each): disk I/O is `pread`/`pwrite` straight into
guest RAM (`devices/virtio_blk.c:25-57`), the balloon (`devices/virtio_balloon.c:23-60`, `madvise` for anonymous memory, hole punching for a file; not wired on Android, `docs/research/followup-ledger.md:247`),
the display pump and boot display scans (`host/vm.c:145, 481, 566`), the device-lock-narrowing frame copy (`docs/research/device-lock-narrowing-design.md:51`).

2.4 [source-says] What a change of backing would break, by kind:
| change | JIT/TLB | other users | verdict from source |
|---|---|---|---|
| anonymous to memfd or file MAP_SHARED, same single mapping | nothing (same VA semantics) | balloon: `ram_fd` path already exists (`vmapple.c:297, 349`); memory accounting changes | host-only change in one function |
| second alias mapping of selected pages | nothing | the alias owner must follow remap/unmap (section 4) | no JIT impact |
| RAM = `AHardwareBuffer` mapping (lock address) | host address is whatever gralloc returns; fixed for a locked buffer | everything above uses it unchanged if the pointer is stable | works only if one lock for the VM lifetime; [unknown] max size, 2-4 GiB |
| RAM = dma-buf / imported FD mapping | same as memfd once mapped | same | [unknown] allocator availability to an app |
| change of the primary mapping after boot | full flush, literals stale | all of the above | not viable |

## 3. DMA / device writes: notification, cache maintenance, TLB assumptions

3.1 [source-says] `hv_dma_written(m, pa, len)` only invalidates translated code if a written page is marked as code (`core/machine.c:549-555`; the CPU-store equivalent `hv_phys_write` `machine.c:590-597`,
`core/memop.c:418`). It is called by the disk, AES, bdif and by `cb_write_memory` (`devices/pvg_lagfx.c:230, 252`, `devices/virtio_blk.c:54, 91`, `devices/aes.c:104, 108`, `devices/bdif.c:112, 300`).
There is NO dirty bitmap, no write protection and no generation counter for guest data pages: `lagfx:src/protocol/arm64_resources.c:1275` states "NOT present anywhere: a page generation counter of the
guest, a dirty / write log, write protection of guest pages, a 'pages written since' query."
`devices/pvg_metal.m` contains no call to `hv_dma_written` (grep), i.e. the original GPU writes into guest pages never notified the code-cache invalidation either.

3.2 [source-says] Write-back seqlock. `cb_write_memory` opens a write-back group with `hv_wbg_write(len)` for writes of 4096 bytes or more (`devices/pvg_lagfx.c:241`, `core/hv_wbguard.h:8-23`), which the frame pump
uses to detect a torn copy of a surface. A GPU or alias write that bypasses `write_memory` would not open the group: this consumer would lose its tear detection (and so would the WB_DIFF path at
`pvg_lagfx.c:195-232`, which exists only inside the callback).

3.3 [source-says] Stamp ordering. The library's stamp is a 4-byte `write_memory` (`lagfx:src/protocol/stamp.c:58-59`); the shell turns it into one `__ATOMIC_RELEASE` store "so every byte this thread wrote into guest memory before it
(a surface write-back) is visible to a guest vCPU on another core before the stamp is" (`devices/pvg_lagfx.c:241-247`). The litmus probe reuses these exact stores (`docs/arm64-litmus.md:23`). [unknown] any device result of it (the probe is built in CI,
not run: `docs/arm64-litmus.md:12`).

3.4 [source-says] Guest caches and TLB assumptions. The emulator treats all data-cache maintenance as no-ops because "memory here is coherent" (`core/translate.c:1690-1691`; `core/sysreg.c:546`), reports `CTR_EL0` with IDC and PIPT I-cache
(`core/sysreg.c:25`), and handles IC IVAU by page-code flags only (`core/translate.c:1226-1232`, `core/sysreg.c:439-460`). Guest stage-1 TLB entries are software entries keyed by guest VA; device writes into RAM never touch them.
So on the host side the only cache/visibility concern for a GPU write is host-CPU visibility of the GPU's writes at the point the stamp is released (section 6), not guest cache maintenance.

## 4. Page lists, surface mapping, windows, lifetime

4.1 [source-says] A mapped surface's descriptor holds a page list pointer at +0 (`list & 1` = present), `alloc` +0x18, `row` +0x30, first-page offset +0x60; entries are `(gpa >> 12) | present`, one per 16 KiB page
(`devices/pvg_metal.m:857-866`; `lagfx:src/vulkan/surface_writeback.c:40, 65, 106`; `lagfx:include/libapplegfx-vulkan.h:576-577`). Page addresses are guest-physical and each is resolved with `hv_phys_ptr` (flat, section 1.6). Whether the guest's pages are
physically contiguous: [unknown] (the counter that would answer it, `list_runs` of the write-back audit, has no recorded value; plan doc 2).

4.2 [source-says] Original Metal builds a host-contiguous window exactly like this: `vm_allocate` n pages, then per 16 KiB page `vm_remap(copy=FALSE, VM_FLAGS_OVERWRITE)` of the guest page's host address into the window
(`devices/pvg_metal.m:224-243` for buffers, `865-874` for surfaces); absent entries are skipped, so the hole stays an anonymous zero page (`pvg_metal.m:228-231, 868-870`).

4.3 Android equivalent of that window: [source-says] the library already contains the mechanism (reserve `PROT_NONE`, `munmap` a hole, `mremap(old_size=0, MREMAP_FIXED)`, `lagfx:src/memory/task.c:228-290`), tested only as a litmus build (`tools/arm64-litmus/arm64_litmus.c:289-321`, `docs/arm64-litmus.md:24`).
It requires a `MAP_SHARED` source (task.c:233-240), so it cannot be made over the current private anonymous RAM. Per-page calls give up to one VMA per non-adjacent 16 KiB page (a 1080p RGhA surface is about 1000 pages); the Metal path does the same one `vm_remap` per page.
[unknown] `vm.max_map_count` and the cost of such a window on the target kernels; whether adjacent file offsets merge into one VMA there.

4.4 [source-says] Lifetime and remap in the ORIGINAL: "Metal pins a buffer's pages when the buffer is made, so a mapping never changes under a buffer: when the guest's pages change there is a new mapping and a new buffer. (A GPU still writing to
pages the guest has freed and used again would corrupt its memory.)" (`pvg_metal.m:214-217`). `refresh_pages()` compares the guest's table with the mapped list on every exec (`pvg_metal.m:257-278, 1868`) and rebuilds; `hv_pvg_metal_unmap` drops the surface entry
(`pvg_metal.m:2541-2561`) and the window's deallocator releases the alias (`pvg_metal.m:250-251`). The original therefore ACCEPTS a residual write-after-remap hazard (the comment says so).

4.5 [source-says] Lifetime on the Android shell today: `cb_unmap_memory` = `lagfx_task_unmap` (replace by a fresh `PROT_NONE` anonymous mapping, `lagfx:src/memory/task.c:306-322`), `cb_destroy_task` = `lagfx_task_destroy`; surface page lists are re-read by the library at every finish and a changed
page list drops the write (`lagfx:src/protocol/arm64_resources.c:1385-1415`). The shell sees ops 1/2/8 through `display_command` (`lagfx:src/protocol/arm64_resources.c:1273`; `devices/pvg_lagfx.c:299, 375`). Stop: `hv_pvg_lagfx_destroy` sets `closing`, waits bounded for threads
inside the library, leaks the glue instead of freeing under a thread, then `lagfx_device_free` (waits up to 2 s for GPU work, writes no stamps) (`devices/pvg_lagfx.c:454-478`; `host/vm.c:1120`; created at `devices/pvg_lite.c:1889`, destroyed at 695).
No code unmaps or frees guest RAM at VM stop: `devices/vmapple.c` has no `munmap`, no destroy function for RAM; RAM lives as long as the runner process (separate process from the app: `host/frame_shm.h:3`). Any alias or import created from guest RAM would
have to be torn down by the shell before `lagfx_device_free`, which is outside the current stop sequence.

## 5. The ORIGINAL Metal path: how memory is connected, how many copies

Scope: `devices/pvg_metal.m` (the replay device) and what it calls in `devices/pvg_lite.c`. `devices/pvg_mac.m` is a different macOS path that hands the whole RAM table to the vendor framework as `{pa, size, host}` per `HvRam`
(`devices/pvg_mac.m:63-70`); its internal copy behaviour is [unknown] (framework not in the repository). On Android `host/pvg_metal_stub.c` returns NULL (`pvg_metal_stub.c:8-10`), so none of this runs there.

5.1 [source-says] Ordinary mapped display surface (non-planar, descriptor plane count < 2, `pvg_metal.m:880`):
1. window of the guest pages by `vm_remap` (`pvg_metal.m:865-874`);
2. `newBufferWithBytesNoCopy` shared-storage buffer over the window, deallocator `vm_deallocate` (`pvg_metal.m:875-877`);
3. the texture is `[buffer newTextureWithDescriptor:offset:bytesPerRow:]` with the guest's first-page offset and row bytes, shared storage (`pvg_metal.m:915, 957`);
4. draws go straight into the guest pages. No staging buffer, no CPU copy, no GPU copy: **0 copies**.
`lagfx:src/protocol/arm64_resources.c:1267` says the same from the library side ("Apple maps display surfaces zero-copy, a CPU write needs none").

5.2 [source-says] Planar (video) surfaces: a host surface object is made and guest pixels are copied into it by the CPU when a sampled hash changed (`sync_iosurface`, `pvg_metal.m:756-833`, called per exec at `1869`): **1 CPU copy, guest to host only**, and no copy back (the
code comment at `pvg_metal.m:781-784` wonders whether the GPU's drawing there is thrown away by this copy).

5.3 [source-says] Guest-backed objects that the GPU keeps in private storage (textures, heap buffers, `synchronize` requests, flag-4 "give it back now"): `page:toGuest:` records a GPU blit between the private object and a no-copy buffer over the guest pages
(`pvg_metal.m:1029-1062`, `1063-1084`, `1959-1967`): **1 GPU blit, 0 CPU copies**; direction down when the guest asked to see the result.

5.4 [source-says] Synchronisation. There is no managed storage, no `didModifyRange` and no `synchronizeResource` in the file (grep on both names: no match). Ordering is: `commit:` registers a completed handler that calls
`hv_pvg_lite_complete(channel, stamp)` after the command buffer finishes (`pvg_metal.m:1819-1836`), which writes the stamp with a monotonic compare-exchange release store and then pends the interrupt (`devices/pvg_lite.c:1096-1119`). The guest sees the surface bytes
because the GPU wrote them in place before the handler ran. The CPU readers that need the pixels wait for the last command buffer first (`pvg_metal.m:2357`); the display snapshot may catch a frame mid-draw by design (`pvg_metal.m:2564-2566`).
[unknown] why the shared-storage GPU-to-CPU visibility holds after the handler (that is a vendor documentation guarantee, not stated in this source).

5.5 State plainly: **the original does NOT also copy for the display-surface write-back.** It copies only for planar video input (CPU, guest to host) and uses a GPU blit for private guest-backed objects. The Android path copies twice per write-back: one GPU image-to-staging copy and one CPU
copy staging to guest (`lagfx:src/vulkan/surface_writeback.c:60-70, 100-110`, staging type chosen HOST_VISIBLE|HOST_COHERENT, `lagfx:src/vulkan/devinfo.c:509-511`), with optional extra readers of the staging bytes (plan doc 1.1 (f)).
The original gets the saving only because (a) the host GPU and CPU share unified memory, (b) `vm_remap` can alias ANY anonymous page of the process, and (c) the GPU can sample/render in a texture made over a no-copy buffer. None of the three has an Android counterpart in the recorded sources.

5.6 Risk and benefit of removing only the CPU copy on Android (evaluation, not a proposal):
- Benefit: the staging-to-guest CPU copy is the part measured as `f_wb` in the existing documents (plan doc section 5 quotes it; not re-measured here). It would also remove the copy-dependent wakeups of the library lock.
- Required: (1) guest RAM pages that a second mapping or an import can name (shared allocation, section 6); (2) a Vulkan import path (host pointer, dma-buf or AHardwareBuffer BLOB); (3) a contiguous window per surface or per page-run (section 4.3); (4) a pointer-lifetime contract in the shell;
  (5) every reader of the staging bytes disabled or kept on a copy (plan doc 1.1 (f)).
- Risks specific to Android: write-after-remap hazard that the original accepts but the current Android path does not (E2 below); loss of the seqlock group and the diff-copy (3.2); the memfd/shared backing changes the memory accounting and reclaim behaviour of 2-4 GiB (lmkd, zram/swap behaviour of shmem vs anon: [unknown]); the first gate
  is not code at all: no recorded driver lists the host-pointer extension.
- Verdict for "only on Android": possible to design, but the copy that would be removed is one CPU copy of a surface, while the price is a change of how the whole VM's RAM is allocated (item 6).

## 6. Switching to AHardwareBuffer or FD-based allocation: whole RAM vs a limited region

6.1 [source-says] What the guest must keep seeing: a fixed GPA range `0x70000000 + ram_size` that is flat, readable/writable, never moved; page numbers in page lists are guest-physical page numbers (`>>12`) that Henge converts with the flat table (1.6). Any scheme must therefore keep
`hv_phys_ptr` flat for the whole range for the life of the VM (2.2).

6.2 Whole RAM as one shareable allocation:
- memfd / FD-backed `MAP_SHARED`: changes one function (`devices/vmapple.c:312` region), JIT unaffected (2.4), alias windows become possible (4.3), an FD exists to import. [unknown] kernel/Android policy for GiB-size memfd (the in-app probe `android/app/src/main/cpp/mem_jni.c` exists to answer that; no recorded result was found), swap behaviour, whether Vulkan can import it:
  the FD import types are limited to opaque and dma-buf (plan doc 1.0, VUID `-00669`), and a plain memfd is neither. So the FD alone does not give the GPU a path.
- `AHardwareBuffer` BLOB as the RAM itself: the pointer from the lock call becomes `HvRam.host`; Vulkan can import BLOB buffers (plan doc 1.0, VUID `-02384`). [unknown] the largest BLOB gralloc will allocate (2-4 GiB), permission to hold it locked for hours, SELinux, and the process limit. Also all of 2.3 is touched by a different page-cache/accounting regime.
- Breakage list if RAM is replaced at start-up (not after boot): `devices/vmapple.c` (alloc), balloon (`give_back` assumes anon or file), `HV_RAM_FILE` semantics, memory probes and g7-mem-map naming (`host/g7_mem.h:115`), the frame pump and device-lock-narrowing frame copy (read through `hv_phys_ptr`, unchanged but now race with GPU writes without the seqlock group, 3.2),
  the write-back diff path (3.2), the litmus/alias probes. JIT and TLB: no change if the pointer is fixed before first translation.

6.3 Limited shareable region only (a carve-out for display / write-back destinations): [source-says] the guest chooses the physical pages of its surfaces; nothing in the sources lets Henge steer them: the page list in a surface descriptor is produced by the guest OS, and the only
carve-out in the tree is the boot framebuffer that the guest is TOLD about (`docs/research/oss-bootfb.md:15`: "carveout ... at the top of RAM", boot only). A second `HvRam` region (max 8, `core/machine.h:62`) would be a guest-visible memory range; whether the guest kernel would allocate IOSurface pages from it is
[unknown] and not controllable from the host side. A carve-out therefore helps only if the guest's display pages already lie inside it, which no source says.
The usable form of "limited" is therefore not a carve-out but a limited ALIAS: keep the primary RAM as is except for its backing type (shared), and alias only the page runs of the surfaces being written back.

6.4 Staged minimal prototype scope (NOT to be implemented now; each stage ends in a yes/no fact, and stops at the first no):
| stage | what | decides | needs |
|---|---|---|---|
| S0 | existing in-app guest-RAM shape probe (anonymous / memfd / file) and the existing extmem probe, on both devices | can a 2-4 GiB shared mapping exist; is any import extension offered by the driver Henge loads | no code change; device run of tools that already exist |
| S1 | host-only: guest RAM `MAP_SHARED` (single mapping), equivalence run: boot, display, no GPU change | does shared backing alone break reclaim, JIT or boot | shell change in `vmapple.c`, default off |
| S2 | host-only: a task-style alias of one 16 KiB-page run, read and write through both views, with the real stamp store | page-mapping stability, ordering, VMA cost | library task code, litmus build |
| S3 | the GPU side: import of one aliased run as destination buffer, one band, fence ordering | E1, E3 on a real driver | driver with an import extension, new optional shell callback (plan doc 3.1) |
S2 and S3 are meaningless unless S0 answers "extension offered" with yes.

## 7. Equivalence criteria E1-E7 of the plan doc (`lagfx:docs/zero-copy-plan-2026-12.md:196-207`)

Which are satisfiable from the sources read (structure only; none is tested):
| criterion | satisfiable? | from which source |
|---|---|---|
| E1 bytes at stamp time | partly. The bytes and padding rules can be kept if the copy stays an image-to-buffer copy of whole rows (plan doc 1.1). In-place rendering (the original) writes by draw coverage, not by row, so E1 as written is NOT the original's semantics | `pvg_metal.m:953-957`, `surface_writeback.c:100-110` |
| E2 only current pages are written | NOT satisfiable by an alias or import; the original does not satisfy it either (`pvg_metal.m:214-217` accepts the hazard). Only a shell contract (no remap of a range while it is imported) could, and no such contract exists | `pvg_metal.m:214-217`, `lagfx:arm64_resources.c:1385-1415` |
| E3 stamp after visibility | satisfiable in structure: the original's stamp is written from the command-buffer completion (`pvg_metal.m:1819-1836`, `pvg_lite.c:1096-1119`) and the Android shell already releases the stamp with a store that orders earlier stores (`pvg_lagfx.c:241-247`). Whether an imported GPU write is host-visible at fence time: [unknown] | as listed |
| E4 absent pages skipped, counted | satisfiable if holes are backed by anonymous filler pages (the original does exactly that, `pvg_metal.m:228-231, 868-870`); the counters (`pages_skipped`) would need a separate page-list walk | as listed |
| E5 failure leaves the surface owed | NOT satisfiable by an in-place write: the written part cannot be undone. The original does not retry either: it counts `failed` and completes the stamp (`pvg_metal.m:1822-1827`) | as listed |
| E6 guest CPU writes to rows | satisfiable if the GPU copy covers exactly the current row set (bufferRowLength/offset arithmetic of plan doc); differs from in-place rendering | plan doc 1.1 |
| E7 allowed differences (timing of appearance) | satisfied by definition for the original: GPU writes appear during execution, the stamp after completion; the frame pump may see a half-drawn frame | `pvg_metal.m:915, 957, 2564-2566` |
So the original Metal behaviour answers the open E7 question of the plan doc ("whether the original made rows visible during execution") with: yes, in place, during execution. It also shows that E2 and E5 as written in the plan doc are STRICTER than the original, and that no zero-copy design can meet them without a new contract.

## 8. Where the Y700 / S26 extension lists are recorded (no new device test requested)

- `lagfx:tools/caps-profiles/*.json`: four full lists, `attribution: NOT_RECORDED` per the plan doc. Counts I re-checked: `a840-stock.json` 186 entries, `adreno7030002-turnip-a8.json` 172, `s8-adreno730-stock.json` 90, `s8-adreno730-turnip.json` 144 (per `docs/research/s8-y700-compat.md:37-44`). In all four the host-pointer extension is absent (count 0); the fd-import and Android hardware-buffer
  extensions are listed in all four; the dma-buf extension in three (not the S8 stock 730). The "Y700" chip (id `0x7030002`) has only a Turnip list (the 172 entry file); there is no stock-driver list for it (`docs/research/s8-y700-compat.md:111`). The S26-class (Adreno 840) has a stock list (186); the 840 Turnip variant (188) is counted in `s8-y700-compat.md:44` but has no profile file in the library.
- `docs/research/s8-y700-compat.md:25-46`: per-chip/driver extension COUNTS and the statement that chip-to-model attribution (`0x7030001` = S8, `0x7030002` = Y700) is not recorded in any log; `docs/research/fbfetch-vs-minus13.md:34,93`: an earlier statement that the 840's full list was not in any saved log (superseded by the profile file).
- Run-time log line format: `g7-vkdev: exts n=<N> part=i/j <names>` is written by the library (`lagfx:src/vulkan/devinfo.c:72`) and parsed into `gpu_extensions=` by the Android identity helper (`android/app/src/g7exec/java/dev/muns/hengeprobe/*Identity*.java:118-122`).
- `docs/research/extmem-probe-packaging.md`: the ready-made host-pointer / alias / hardware-buffer probe is prepared and NOT wired; no result of it exists in the documents. `docs/research/device-driver-matrix.md:18-26`: per-device verification table, no external-memory column.

## 9. Not claimed

- That shared (memfd/file) guest RAM works, or is accepted by Android's memory policy, at 2-4 GiB on the Y700 or S26; no result of the in-app shape probe was found in the documents.
- That the Android kernel refuses `mremap(old_size=0)` on private anonymous memory (only the library author's comment says so, `task.c:233-240`).
- The host page size or kernel limits (`vm.max_map_count`) of any device.
- Any statement about Adreno / Turnip import behaviour, coherence, pinning or fence visibility; only that the host-pointer extension is not in four recorded lists.
- That an AHardwareBuffer of 2-4 GiB can be allocated or kept locked; that a memfd can be imported by Vulkan.
- That the guest physically places its display surfaces contiguously, or in any carve-out.
- The internals of the vendor framework path (`devices/pvg_mac.m`) or the shared-storage coherence guarantee behind the original's ordering (vendor documentation, not read).
- That the original path is free of the write-after-remap hazard (the source says it is not).
- Any performance gain from removing the CPU copy; no new measurement was made.
- Anything from Reims-vGPU, iDroid, Hamachi, apple-silicon-anyos or Simbox (not read).
- That the follow-up ledger line about "memfd MAP_SHARED" guest RAM is right; the code contradicts it.

## 10. Conclusion

**Cost too high, and blocked on the recorded drivers; structurally possible only with a shell-architecture change.**
1. [source-says] The original gets zero-copy by Mach `vm_remap` of arbitrary process pages plus unified-memory no-copy buffers and textures over them; each of these three has no Android counterpart in the sources (Linux `mremap` aliasing needs shared backing, which the guest RAM does not have; no import extension in four recorded driver lists).
2. [source-says] Changing the backing of guest RAM to a shared allocation is cheap for the JIT (one primary mapping stays valid) but is a VM-wide memory-accounting change and by itself gives the GPU nothing to import.
3. [source-says] A "limited carve-out" cannot be steered because the guest picks its surface pages; the workable shape is aliasing only the surfaces' page runs on top of a shared primary mapping.
4. [source-says] The original accepts a write-after-remap hazard and has no retry on failure; the plan doc's E2 and E5 are stricter, so a faithful port of the original would LOWER current safety, not keep it.
5. Next fact needed (not a code task): the existing probes' answers for S0 (section 6.4).
