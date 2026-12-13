# Host CPU compatibility: an Armv8.2-A class tablet (Cortex-A78 / A55) and the restore SIGILL report

Date: 2026-12-13. Branch agent/r13-cpu (from the integration head ce62ad4d). Source analysis plus host builds only; no device, no tombstone.

Labels: [source-says] read in this repository at the file:line given | [host-built] measured by compiling or running something in the sandbox (clang 18 / aarch64 cross sysroot, x86-64 host) |
[arm-knowledge, unverified here] Arm architecture or core facts recalled from documentation, NOT checked against any document in this session | [unproven] a hypothesis the evidence does not decide |
[needs-device] only a file from the tablet can decide it.

## 0. What was reported, and what we do not have

Reported by the planner (not verified by us): on one tablet (ALLDOCUBE iPlay 70 mini Pro; MediaTek SoC with 2x Cortex-A78 + 6x Cortex-A55, Mali-G68, 8 GB, Android 15; the specs are the planner's quotation of the manufacturer, unverified),
the older build "Henge c35289a / lagfx 1d9888a" (c35289ac is a commit of this repository) ended in the macOS-restore path at "restore preparation 70 percent" after 1 min 46 s, process exit code 132,
Android exit reason CRASH_NATIVE, crashing library = the restore runner library, install disk kept in_progress, a tombstone of 83,568 bytes kept by the app. 132 = 128 + 4 is SIGILL by the usual
convention [unproven until the tombstone is read]. The IPSW download also fails on that tablet (no log). The same restore and Recovery boot run on a Lenovo Y700 (Snapdragon 8+ Gen 1, Cortex-X2/A710/A510),
a Galaxy S26 Ultra and a Galaxy S23.

NOT available: the photo, the tombstone, the run log, the crash export. Nothing below invents their content. Every statement about the tablet's CPU is a hypothesis.

Headline of the source reading: **the engine runs guest Armv8.x code by copying most guest instructions unchanged into host code, and it tells the guest a fixed Apple-like feature set. A host that lacks one
of those features raises SIGILL at the first use. Every device that works is an Armv9 core (all of Armv8.5 mandatory); the tablet would be the first Armv8.2-class host.** This is a mechanism proven by source;
that it is what happened on the tablet is [unproven] and decided by one number in the tombstone (the instruction word at pc, section 7).

## 1. Compile flags: what is built with what

[source-says] No `-march`, `-mcpu`, `-mtune` or `-moutline-atomics` appears in any build script, CMake file, Gradle file or workflow that builds shipped code
(grep over tools/*.sh, android/app/build.gradle, android/app/src/main/cpp/CMakeLists.txt, .github/workflows, compile_flags.txt). The only `-march` in the repository:

| Where | Flag | What it builds | Shipped? |
|---|---|---|---|
| tools/engine-build.sh:32 and :38 | `-march=armv8.5-a` | tests/harness.S and tests/*_programs.S (assembly test programs that use DIT, PAuth ...) | No: test objects (`harness.o`, `*_programs.o`), never in the runner link list |
| tools/devices-build.sh:26 | `-march=armv8.5-a` | tests/devices_programs.S | No: test object |
| tools/arm64-order-check.sh:15, tools/arm64-litmus-test.sh:50 | `-march=armv8-a` | compile-only checks | No |
| lagfx meson cross file (.github/workflows/android-g7lagfx.yml:107) | `cpu = 'armv8-a'` (meson label, no -march added) | libapplegfx-vulkan static library | Linked into the clone-boot runner library only, not into the restore runner |

So the shipped C code is compiled with the NDK clang default for aarch64 (target armv8-a, no extensions) [source-says + arm-knowledge: NDK default, unverified here]. The task text assumed
tools/engine-build.sh and tools/devices-build.sh use `-march=armv8.5-a` for the engine: that is only for the assembly test programs (the C files in the same scripts use CFLAGS with no -march).

**What the restore runner library is made of** [source-says] (.github/workflows/android-g7lagfx.yml:137-144, tools/g7-runner-build.sh:20-31, tools/restore-g7-build.sh):
the engine objects (core/classify, operands, translate, dispatch, mmu, memop, exception, sysreg, machine; host/jit_region.c, host/disk.c, host/enter.S), the device models (devices/*.c plus host/crypto_portable.c),
the VM layer (host/vm.c, vm_stubs_portable, usb_host), the runner (g7_runner, g7_runner_real, g7_ipsw_check, runner_g7_core, g7_preflight, g7_restore) and the restore stack archive
(vendored mbedtls 3.6.2, libplist, libimobiledevice(+glue), libusbmuxd, libtatsu, libirecovery, idevicerestore, libzip, host/libusb_shim.c, host/curl_mbedtls.c, host/net_guard.c, host/restore_session.c, host/install*.c),
linked with `-lz -lm -llog`. All compiled with the same default flags. libapplegfx-vulkan is NOT in this binary. (The guest network stack libslirp/glib is only in the clone-boot runner.)
The binary is placed in the APK as the restore runner library and started as a child process by the launcher activity (ProcessBuilder).

**Hand-written assembly** [source-says + host-built]: host/enter.S (all of it) and inline asm in core/dispatch.c, machine.c, sysreg.c, translate.c (`wfe`, `sevl`, `sev`, `yield`, `ldaxr*`, `clrex`, `msr/mrs fpcr/fpsr/nzcv`,
`mrs dczid_el0`, `isb`, `ldp/stp q`, `br/blr/ret`). All Armv8.0. [host-built] I cross-compiled 236 objects (all engine, device, VM, runner, mbedtls, libplist/imobiledevice/usbmuxd/tatsu/irecovery sources and enter.S;
3 idevicerestore files, libzip and zlib could not be built in the sandbox) with clang 18 `--target=aarch64-linux-gnu -march=armv8-a -O2` and disassembled each with
`llvm-objdump -d --mattr=+v8.2a,+fullfp16,+lse,+rdm,+crc,+aes,+sha2,+dotprod,+rcpc,+ras`: **0 undecodable (`<unknown>`) instructions in all 236 objects**, and no generic `msr/mrs S<n>_...` placeholder.
With `--mattr=+v8a` (no extensions at all) the only objects with undecodable words are mbedtls `aesce.o` (AES/PMULL, guarded at run time, section 4). This is the generic armv8-a code generation the NDK also uses
(same clang major, different C library headers); it is [host-built], not a disassembly of the shipped binary. Verdict for (a) flags and (b) hand asm: **not a SIGILL cause on a v8.2 core**.

## 2. The execution model: pass-through of guest instructions

[source-says] The engine is a translator: guest AArch64 instructions are decoded by core/classify.c (hv_classify) into kinds, and core/translate.c writes host code into the memfd JIT region (host/jit_region.c:74
`memfd_create("henge-jit")`, one RW and one RX mapping). The kinds:

* **Copied unchanged** (HV_INSN_COPY, core/translate.c:1592, `translate_copy` :588 renames at most the stolen registers x18/x28 and otherwise `put(e, insn)`): all data-processing (immediate) except PC-relative
  (classify.c:94-96), all data-processing (register) except the PAC forms (classify.c:83-87, 101 `x111: SIMD and FP` returns COPY), **every SIMD, FP, crypto, dot-product, FP16, FJCVTZS, FRINT32/64, BF16, I8MM, SHA3/SHA512
  and complex-number instruction**, plus the hints (NOP, BTI, YIELD ...). Barriers `DSB, DMB, SB` are also copied (translate.c:1731).
* **Memory instructions** are re-emitted on the host address; `CAS*`, `LD<op>` atomics, `LDAPR/LDAPUR/STLUR` and `CASP` are emitted as the same instruction (translate.c:1171 "ORDERED, CAS, ATOMIC: same instruction on the host address").
* **Emulated or emitted differently**: PAC instructions (translate_pac, translate.c:695: hint-space PAC* are NOPs, AUT*/XPAC* strip the PAC field, PACGA yields 0; RETAA/BRAA are plain branches), MSR/MRS and system
  instructions (helpers), exceptions, ERET, WFI/WFE, CLREX, ISB, LDXR/STXR (translated to a load plus a host `CASAL`, translate.c:901-935; this needs host LSE and has no run-time check, fine on any Armv8.1+ core).
* **Undecodable memory encodings and unallocated encodings** go to the guest as an UNDEF exception (translate.c:962-964, classify.c HV_INSN_UNDEFINED), not as a host fault.
* There is no host SIGILL handler on Android: the one in host/vm.c:781-900 is `#if defined(__APPLE__)` and its comment says a Linux/Android report "is separate work". So the only record of a SIGILL is the system tombstone.

Consequence [source-says, mechanism]: a guest instruction in the copied classes that the host CPU does not implement is executed by the host as it stands and raises SIGILL with `si_code = ILL_ILLOPC` (typically) and the pc inside the
JIT mapping (`/memfd:henge-jit (deleted)`). The engine contains no check of the host's capabilities before copying.

Two details that matter for the candidate list:

* FlagM: the guest is told FlagM exists (below). RMIF, SETF8, SETF16 are explicitly handled as copied instructions (core/operands.c:49), so they run on the host and need host FEAT_FlagM. CFINV, AXFLAG, XAFLAG are
  MSR-immediate forms with `field = 0` which core/sysreg.c:316-325 does not list (`default: return undefined(cpu, pc)`): the guest gets an UNDEF for them, on every host. (Not a host SIGILL; a guest-visible inconsistency with the advertised FlagM.)
* A guest `SB` (speculation barrier, FEAT_SB) is copied (translate.c:1731). [arm-knowledge, unverified here] SB without FEAT_SB is an unallocated encoding and raises SIGILL.

## 3. The ID registers shown to the guest

[source-says] core/sysreg.c:15-23 (the comment at :15-16 says: "ID registers: only features the translator handles. Host features are a superset (Apple M1 and later), so copied instructions always exist.").
The values are **hard-coded constants**, not derived from the host: no `getauxval`, no `/proc/cpuinfo`, no host `mrs` of an ID register anywhere in core/, host/, devices/ (grep `getauxval|HWCAP|cpuinfo` over core/, host/, devices/ before this change: no hit; mbedtls in third_party has its own). MRS of these registers is answered at core/sysreg.c:116-124; every other ID register (ID_AA64ISAR2, ID_AA64PFR1, ID_AA64MMFR2, ID_AA64ZFR0 ...) reads as zero ("The rest of the ID space reads as zero", core/sysreg.c:147-151), i.e. "feature not present".

Decoded (4-bit fields; I decoded them with a script, values from the constants):

| Register | Value | Fields set |
|---|---|---|
| ID_AA64PFR0_EL1 | 0x1100000001110011 | EL0/EL1 AArch64; FP=1 and AdvSIMD=1 (with FP16); GIC=1; CSV2=1; CSV3=1 |
| ID_AA64ISAR0_EL1 | 0x0011100110212120 | AES=2 (AES+PMULL), SHA1=1, SHA2=2 (SHA256+SHA512), CRC32=1, Atomic=2 (LSE), RDM=1, SHA3=1, DP=1 (DotProd), FHM=1, **TS=1 (FlagM)** |
| ID_AA64ISAR1_EL1 | 0x0000001110211011 | DPB=1, APA=1 (PAuth), **JSCVT=1**, **FCMA=1**, LRCPC=2 (LDAPUR/STLUR), GPI=1 (PACGA), **FRINTTS=1**, **SB=1** |
| ID_AA64MMFR0/1, DFR0 | 0x100025, 0x111000, 0x6 | address-space and debug fields only |
| MIDR_EL1 | 0x611f0220 | Apple implementer 0x61 (constant) |

Not advertised (so a correct guest does not use them): BF16, I8MM, SSBS/DIT in PFR0/PFR1, BTI, SVE, MTE, RNG, ECV.

Unmasked pass-through: the guest is told SHA512, SHA3, FHM, FlagM, JSCVT, FCMA, FRINTTS, SB, LRCPC2 and (for the PAC forms the engine emulates) PAuth exist, and the instructions of all of these except the PAC and CFINV/AXFLAG/XAFLAG
ones execute directly on the host. On an Armv9 phone every one of them exists, except possibly the optional SHA3/SHA512/FHM ones [arm-knowledge, unverified here: Cortex-X2/A710 may not implement SHA3/SHA512], which suggests
those are not what the guest paths exercised so far (they run on the Y700) [unproven].

What an Armv8.2-A class core (Cortex-A78 / A55) has and lacks [arm-knowledge, unverified here]: has Armv8.1 LSE, RDM, CRC32; Armv8.2 FP16, DCPOP; DotProd; LRCPC (LDAPR); the optional AES/PMULL/SHA1/SHA2 crypto extension when the SoC vendor licensed it.
Lacks FEAT_PAuth, BTI, FlagM/FlagM2, JSCVT (FJCVTZS), FRINTTS (FRINT32/64), SB, SSBS (may exist on A78/X1), BF16, I8MM, SVE, MTE, LRCPC2 (A78 may have it), FCMA (may or may not), FHM (may or may not), SHA3/SHA512.
The phone's own `hwcap` words settle every "may or may not": that is what the new log line records (section 8).

## 4. Crypto

[source-says] host/crypto_portable.c is plain C (table-driven AES, no intrinsics, no `vaese`, no `vsha`, no `vmull_p64`, no CRC32 instruction): usable on any core. grep for `vaes|vsha|vmull_p64|crc32` over core/host/devices finds only
portable CRC32 implementations in C (host/g7_nvram.h, g7_bootenv.h, disk_cow.c).

[source-says] The vendored mbedtls 3.6.2 has `MBEDTLS_AESCE_C` on (third_party/mbedtls/include/mbedtls/mbedtls_config.h:2296), `MBEDTLS_AES_USE_HARDWARE_ONLY` off (:614) and
`MBEDTLS_SHA256_USE_ARMV8_A_CRYPTO_IF_PRESENT` / SHA512 equivalents off. AES-CE and the GCM PMULL path are chosen at run time: `MBEDTLS_AESCE_HAS_SUPPORT()` (aes.c:607,719,1044,1869; gcm.c:74,1037) calls
`mbedtls_aesce_has_support_impl()` (aesce.c:123-152), which tests `getauxval(AT_HWCAP)` for ASIMD and AES and caches the result. The only (theoretical) gap: GCM's PMULL is chosen on the AES bit alone (no PMULL bit test);
a core with AES and without PMULL does not exist in Arm's crypto extension [arm-knowledge, unverified here]. Verdict: host-side crypto in the runner is safe on a core without the crypto extension.

**But the guest's own crypto instructions are copied** (section 2): the guest is told AES+PMULL, SHA1, SHA2, SHA512, SHA3 exist, and Apple code uses them. If the tablet's SoC does not report the crypto extension
(AES/SHA1/SHA2 hwcap bits absent), the first guest `aese`/`sha256h` raises SIGILL. [arm-knowledge, unverified here] A78/A55 SoCs usually have the extension, but a vendor can leave it out; the hwcap line decides.

## 5. Difference between c35289ac and the current head

`git diff c35289ac HEAD --stat -- core host devices tools/*build*.sh third_party android/app/build.gradle android/app/src/main/cpp .github` lists only: the lagfx pin (1d9888a -> f280fbc, workflow), a new slirp host-test workflow,
and tools/android-slirp-deps-build.sh (a libslirp source patch). **No file under core/, host/, devices/ or third_party/ changed in the 38 commits since c35289ac** [source-says, git]; no flag changed. So the head has the same CPU requirements
as the crashed build; a newer build would not change the outcome by itself (the lagfx library is not in the restore runner; I grepped libapplegfx-vulkan at 1d9888a and f280fbc, read-only, for `march|mcpu|__ARM_FEATURE|asm|arm_neon|vaes|getauxval`: no match in meson.build, src/, include/).
Since the head adds one startup line (host CPU line, section 8) a newer build also yields the missing evidence.

## 6. What runs at "restore preparation 70 percent"

[source-says] The runner (host/g7_runner_real.c) does, in order: hash the IPSW (mbedtls SHA-256 in C), create the install pair (128 GiB sparse disk), `hv_vm_create` + `hv_vm_start` (:93: the guest CPU threads start translating
the ROM at once), wait up to 60 s for the guest's virtual USB device (:104), then `hv_install_start` -> idevicerestore. **Guest code is therefore already executing in the same process, on translated host code, for the whole restore.**

PREPARE progress in third_party/idevicerestore/src/idevicerestore.c: 0.0 (:1129), 0.2, 0.25, 0.3, 0.5 (:1543, after the TSS request/response), **0.7 (:1584, after the nonce step) and then `recovery_enter_restore()` (:1594)**, 0.9 (:1602) only after it returns.
So "70 percent" is the last value reported before `recovery_enter_restore`: that call sends the Recovery components (iBEC/iBoot stage, ramdisk, device tree, kernelcache) over the virtual USB and the guest iBoot boots the RecoveryOS kernel and ramdisk.
Host-side restore code (TSS over HTTPS, libusb shim, zip/zlib, mbedtls) is idle or light at that moment; the guest is the heavy runner. A 106 s run time (start to crash) includes the IPSW hash and VM creation, so the guest had
been running for well under 106 s. The user's "70 percent" is the app's last progress line; it fits "the guest crashed while running iBoot or the Recovery kernel", which is also where an unsupported feature instruction would first show [unproven].

## 7. Ranked candidates

Order by what the source says; "SIGILL on a v8.2 core" = would the cause raise SIGILL on a Cortex-A78/A55 class core.

| # | Candidate | Source evidence | SIGILL on v8.2 core? | Status |
|---|---|---|---|---|
| 1 | (d)+(e) guest instruction pass-through of features the guest is told exist: FlagM (RMIF, SETF8/16), JSCVT (FJCVTZS), FRINTTS (FRINT32/64), SB, FCMA, LRCPC2 (LDAPUR/STLUR), FHM, SHA3/SHA512, and the barrier SB | classify.c:94-101, translate.c:588,1592,1731,1171; operands.c:49; sysreg.c:15-23 (hard-coded set, "host is a superset") | yes (each, if the core lacks it) | [source-says] mechanism; [unproven] that the guest executed one; every working device is Armv9 |
| 2 | (f) host without the crypto extension: guest AES/PMULL/SHA instructions | sysreg.c:19 (AES=2, SHA1, SHA2=2); copied (classify.c:101) | yes if hwcap AES/SHA bits are absent | [source-says] mechanism; [unproven]; a core with the extension runs them |
| 3 | (g) JIT publication/instruction-cache race exposed by heterogeneous cores (a stale or zero word executed: `UDF`/0x00000000 raises SIGILL) | jit_region.c:178-190 (`__builtin___clear_cache` on the RX view after writing the RW alias), enter.S `isb` before entering other CPUs' blocks | yes, whatever the ISA | [unproven]; word at pc = 0x00000000 or a half-written branch would show it |
| 4 | (c) host instructions the translator itself emits | the 8-digit hex literals of the emitter sources (76) were assembled as `.inst` and disassembled under the v8.2 set: every instruction word the translator emits (ldr/str/ldp/stp, mov/movz/movk, add/sub/orr/eor/and/bic, bfm forms, b/bl/br/blr/ret/cbz/tbz/b.cond, adr, ldar, casal, isb, dc zva, mrs cntvct) decodes; the 11 that do not are masks and compare constants (0x7e000000, 0xffffffff ...); counter reads (CNTVCTSS, impl-defined CNTPCT) are skipped on non-Apple hosts (translate.c:1468 `type = 0`); LDXR/STXR use host `CASAL` (LSE, Armv8.1) with no run-time check | no on A78/A55; yes on a pre-v8.1 core | [host-built] |
| 5 | (a) compile flags above v8.2 | none above armv8-a in shipped code; 236 objects have 0 undecodable words under a v8.2 set | no | [source-says] + [host-built] |
| 6 | (b) hand asm / inline asm | enter.S and the inline asm: Armv8.0 only | no | [source-says] + [host-built] |
| 7 | (g) executable-memory policy, SELinux, stack, alignment | memfd split mapping (jit_region.c:74-99): failures there give mmap errors, SIGSEGV or SIGBUS, not SIGILL; the same Android generation works on the S23/S26 | no (other signals) | [unproven] |
| 8 | PAuth instructions on a core without PAuth | PAC forms never reach the host: translate_pac strips/NOPs them; LDRAA/LDRAB are undecodable -> guest UNDEF | no | [source-says] |

Reading the ranking: rows 1 and 2 are the same kind of failure (the guest executes an instruction the host lacks) and are the only ones that need nothing but "a v8.2 host" to be true. They are hypotheses, not findings.

## 8. Decision data in the tombstone, and the exact commands

What the tombstone decides (tools/tombstone-triage.py prints these):

* signal number and name (4 = SIGILL), `si_code` (1 = ILL_ILLOPC is "illegal opcode"; 2 = ILL_ILLOPN; SEGV/BUS codes mean a different cause);
* fault address and **pc**; for SIGILL they should be equal;
* **which mapping contains pc**: `/memfd:henge-jit (deleted)` r-x means translated guest code (rows 1, 2, 3); the restore runner library itself means host code (rows 4-6);
* **the instruction word at pc** (the debuggerd memory dump near the registers; if present it is in `memory_dump` with the register name "pc"): decode it. A feature instruction names the feature (rows 1, 2); `0x00000000` means row 3;
* x28 (inside translated code it is the engine's per-CPU structure; the guest pc is at offset 0x100 of it, not in the tombstone unless that memory was dumped), lr, sp;
* backtrace frames in the runner library: `rel_pc`, function, **Build ID** and file offset.

The build id must equal the id of the library that runs: the APK's runner library is stripped by the Android Gradle plugin at packaging and CI uploads only the APK and build-info.txt
(.github/workflows/android-g7lagfx.yml:339-354: no unstripped runner, no link map for it). [source-says] There is no CI artifact with the unstripped runner of c35289ac. To decode host-side frames one has to rebuild that exact commit with NDK r27c
(`tools/g7-runner-build.sh real ...` as in the workflow; the sha1 build id must match the id in the tombstone; reproducibility of the link is [unproven]) and keep `build-g7exec/g7_runner_real` (compiled with -g). Proposed (not done here, a CI change): upload that file as an artifact.

Commands:

```
python3 -I tools/tombstone-triage.py <tombstone_NNNN_NNNN.pb>            # add --regs for x0-x30, --lib-name <part of the library file name> to pick the library
printf '0x1f 0x40 0x00 0xd5' | llvm-mc --disassemble --triple=aarch64 --mattr=+v8.5a,+all                     # the word at pc, bytes in memory order (little endian)
printf '0x1f 0x40 0x00 0xd5' | llvm-mc --disassemble --triple=aarch64 --mattr=+v8.2a,+fullfp16,+lse,+rdm,+crc,+aes,+sha2,+dotprod,+rcpc,+ras   # "invalid instruction encoding" = not an Armv8.2 instruction
llvm-objdump -d --start-address=<rel_pc-32> --stop-address=<rel_pc+32> <unstripped library>      # host-side pc; rel_pc = pc - load_bias
llvm-addr2line -f -e <unstripped library> <rel_pc>
```

Caution [host-built]: llvm prints a system instruction it does not know by name as `msr S0_0_C4_C0_0, xzr` (that is what CFINV 0xd500401f shows under a v8.2 set). That is a placeholder, not proof it runs; the triage
script marks it. Tested: the script on a SYNTHETIC protobuf tombstone (built by tools/tombstone-triage-test.sh with a separate small encoder, field numbers from the AOSP proto) and one synthetic text tombstone.
**It has NOT been tested on a real tombstone**, and the AOSP proto I read (a mirror of platform/system/core debuggerd/proto/tombstone.proto) may be older than Android 15's; the field numbers used there are never reused.
protoc is not installed in the sandbox, so the decoder is a plain-Python wire-format reader; unknown fields are skipped.

## 9. Runtime protection

Implemented (one small default-on line, with a host test): host/g7_hostcpu.h, called once at the start of the runner (host/g7_runner_real.c, first thing in the setup before the IPSW hash), written to stderr in one write:

```
g7-hostcpu: hwcap=0x<hex> hwcap2=0x<hex> cores=<implementer>:<part>x<count>,... have=<names> guest_ids_missing_on_host=<names | none>
```

* hwcap/hwcap2: `getauxval(AT_HWCAP/AT_HWCAP2)`; cores: "CPU implementer"/"CPU part" pairs of /proc/cpuinfo (counted); `have`: decoded names (fp asimd fphp asimdhp aes pmull sha1 sha2 sha512 crc32 atomics asimdrdm sha3 asimddp asimdfhm flagm dcpop paca jscvt fcma lrcpc ilrcpc pacg frint sb dit ssbs flagm2 bf16 i8mm bti mte sve sve2);
* `guest_ids_missing_on_host`: every feature that core/sysreg.c tells the guest it has but the kernel does not report for this host. This is the direct test of rows 1-2: a non-"none" list names exactly the instructions that would SIGILL if the guest used them.
* Nothing is refused or changed: the engine does not know which guest instruction will come, a feature the guest never uses is harmless, and refusing a start on an assumption would also block a host that works. The user-facing "a required feature is missing" failure cannot be designed
  on the data we have; it needs the tombstone's word (section 8) to say which feature is really needed. If it turns out that one is, the check belongs in the preflight with that feature named.
* Numbers and fixed words only (no path, no id). bit numbers are the Linux arm64 uapi (checked against the aarch64 sysroot's asm/hwcap.h in the sandbox).
* tools/g7-hostcpu-test.sh builds tests/test_g7_hostcpu.c against synthetic hwcap words and synthetic cpuinfo, and compares the guest ID values copied in the header with core/sysreg.c (a drift fails the test). The line was compiled for aarch64 in the sandbox
  but not run on an Armv8 phone ([needs-device]). The test passes on x86-64 (`getauxval` is not used there: the line reads `hwcap=?`).
* The log of the restore run (the newest g7_run_<stamp>.txt, not part of the crash export, see section 11) will contain the line from the next build on.

Proposed, not implemented: (1) a Linux/Android port of the SIGILL report of host/vm.c (pc, the instruction word, x28 and the guest pc from the per-CPU structure, with the previous handler chained) so that a SIGILL names the guest pc and word in the log even when the tombstone has no
memory dump; it touches the VM start, so it needs its own host test (raise SIGILL in a test harness, check the line) and a review; (2) uploading the unstripped runner as a CI artifact; (3) if row 1 is confirmed for one specific instruction, a guest-visible fix: stop advertising that
feature in core/sysreg.c (the guest then does not use it) **only** for that feature, and only after the instruction is identified; hiding features by guess would change guest behaviour on every device. I did not lower any -march (none is above armv8-a in shipped code).

## 10. The IPSW download failure

[source-says] The downloader is **not** part of the restore runner library: it is a separate program (host/ipsw_dl.c + host/curl_mbedtls.c + the vendored mbedtls, tools/ipswdl-build.sh, packaged as its own native program, tests/ipsw_dl_tool.c), started
as a separate process from Java (the downloader class IpswDownload.java: `run()` builds the command, `exec()` starts it with ProcessBuilder) and reporting `dl: PROGRESS` / `dl: RESULT <code> <text>` lines. A native defect of the restore runner cannot be its cause.
It shares only the vendored mbedtls and the host/curl_mbedtls.c HTTP client with the runner's TSS path. mbedtls's AES-CE path is run-time checked (section 4), and the plain-C fallback needs no extension, so a CPU-feature SIGILL there is not expected [unproven].
If it did crash, the Java side prints "프로그램이 결과 줄 없이 끝났습니다 (종료 코드 N)" (IpswDownload.java: no RESULT line, the exit code) and N would be 132 for SIGILL.

What a failure of the Java/native download could be, from the code, without claiming a cause: the result code from the program (0 done, 2 refused, 3 state, 4 server, 5 interrupted, 6 hash mismatch, 7 paused, 8 stopped; IpswDownload.java header); "refused" includes
**not enough free space** (host/ipsw_dl.c:642-651: remaining bytes plus a reserve against `statvfs` of the target folder; the IPSW is many GB); a TLS failure in mbedtls (certificate chain, device clock wrong, a captive portal or filter on a tablet that sells with preset
firmware); a server/Range/ETag problem on resume (state files in the folder, "3 state"); the app being stopped while downloading (a foreground-service question, the process is a child of the app); a metered/cellular warning dialog (MainActivity networkKind). The program's own `dl: ` lines and the RESULT line are in the app's download status text;
none of that was provided. **A different failure on the same tablet is a hint that the cause may be the device's network or storage rather than the CPU, but it does not exclude either.**

## 11. What the user should send (exact files)

From the app's crash export (the export button writes `g7_crash_export_<ms>.zip` in the app files folder; its members, from the crash-export class, are fixed): `crash-export-info.txt`, `exit-info.txt` (the system's exit records: reason, status, pid), **`g7exitinfo/tombstone_<pid>_<ms>.pb`**
(the 83,568-byte file, the main item), `g7_app_crash.txt` and `g7_boot_steps.txt` if present, `logs/g7_cboot_*` (VM clone-boot logs, not the restore run).

**The restore run's own log is NOT in that ZIP** [source-says]: the crash export takes `g7_cboot_*` logs; the restore runner's log is `g7_run_<13 digits>.txt` (the launcher's LOG_PREFIX, written to the app files folder) and it is shared by the app's "share log" action (newest `g7_run_*` file). So: send
(1) the crash-export ZIP, (2) the file `g7_run_1797124875121.txt` itself (it holds the runner's stdout/stderr: step lines, the `g7-process: runner_pid=` line to match the tombstone pid 7184, the watchdog counters, and, from a build that has this change, the `g7-hostcpu:` line),
(3) the exact model and SoC from the device's Settings or the app's build-info dialog (the VM logs also carry `device=` with model and SoC), (4) optionally `cat /proc/cpuinfo` output if the user can run it (the "Features" line of each core) and `getprop ro.soc.model`.

## 12. What stays unproven

That the crash is a SIGILL; that the pc is in the JIT region; which instruction; that the tablet's cores lack any feature (all A78/A55 statements are recalled, not read from a document); that its SoC has or lacks the crypto extension; that the guest executed any feature instruction at all
before 70 percent; that the unstripped runner of c35289ac can be rebuilt bit-identically; that the IPSW download failure is related. The tombstone (instruction word, mapping, build id) and the `g7-hostcpu:` line of the next run turn most of these into facts.
