# Native ARM64 guest execution (KVM / AVF / Gunyah): what is known, what is not

Status: research notes plus a first user-space half (`host/kvm_ref.c`). Nothing here has run on a device. Clean-room: only public documentation and public headers were read.

## Backends and their access conditions (from public sources)

| Backend | What an app needs | Source |
|---|---|---|
| KVM (`/dev/kvm`) | Linux/arm64 kernel with KVM and a process that may open `/dev/kvm`. A stock Android app cannot; a rooted device, a custom kernel or adb-shell tooling might. Not checked on any target device. | Linux KVM API (`Documentation/virt/kvm/api.rst`) |
| AVF (Android Virtualization Framework) | `VirtualMachineManager` is a `@SystemApi` behind `MANAGE_VIRTUAL_MACHINE` (signature, privileged/preinstalled, development). Custom (non-Microdroid) kernels need `USE_CUSTOM_VIRTUAL_MACHINE` (signature, development). A normally installed APK is not granted either automatically; for development both can be granted to another app with `adb shell pm grant` (AVF README, Android 14 and 15). Whether the device offers non-protected VMs (`CAPABILITY_NON_PROTECTED_VM`) and whether AVF can express Henge's board (arbitrary MMIO, VMApple devices, the vGIC layout) are separate, unanswered questions. | android.googlesource.com platform/packages/modules/Virtualization (README, AndroidManifest) |
| Gunyah | Qualcomm's type-1 hypervisor; the Linux driver exposes `/dev/gunyah` (Android common kernel); upstream work to run Gunyah guests through KVM is at RFC stage. Whether a given Snapdragon phone boots Gunyah and lets user space use it is a device/firmware question not answered here. | Qualcomm developer blog, LPC 2023 slides, LKML RFC (Apr 2025) |

Consequence for the product: neither KVM nor AVF is available to a plain APK by default. KVM needs `/dev/kvm` access; AVF needs the permissions above (a development `pm grant` path exists) plus device support. AVF is NOT ruled out; it stays a research target next to KVM. The JIT path stays the default.

## What `host/kvm_ref.c` is

The KVM counterpart of `host/hvf_ref.c`: same machine (RAM map, devices, cfg, disks), guest CPU on KVM. Written from the public KVM API only.
Implemented: VM/vCPU creation, RAM slots at the board's physical addresses, in-kernel vGICv3 at `VMAPPLE_GIC_DIST/REDIST`, PSCI 0.2 in kernel, entry state as in hvf_ref, MMIO exits into `hv_phys_read/write`, shutdown via `KVM_EXIT_SYSTEM_EVENT`.
Not implemented: interrupt delivery from HengeVM's devices (needs `KVM_IRQ_LINE`/irqfd from the device model), guest debug/breakpoints, SMP, dirty tracking, AVF/Gunyah backends.
Verified: compiles for aarch64 (cross compiler, no warnings); on x86 it builds to a stub that says it needs Linux/arm64 with `/dev/kvm`. Never executed — this build host has no `/dev/kvm`.

## Open questions (need a real arm64 Linux host)
1. Does the macOS/VMApple firmware boot far enough on KVM with the board's GIC addresses, and where does it first need a device interrupt?
2. Which SoC features the guest expects (system registers HVF exposes but KVM filters) trap as "unhandled exit"?
3. Page size/IPA size limits on the target kernel versus the RAM layout (`VMAPPLE_MEM` at 0x70000000).
