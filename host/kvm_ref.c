/* hengevm-kvm: Linux/arm64 reference executor, the KVM counterpart of host/hvf_ref.c. It runs the same machine (HengeVM's RAM, devices, cfg region and disks) with the guest
   CPU on KVM (/dev/kvm) instead of the JIT, so a JIT run can be compared with real hardware and so the native-execution path for Android (KVM today; pKVM/AVF/Gunyah
   are separate backends, see docs/native-exec-research.md) has a first, minimal user-space half.

   STATUS: written and compile-checked for aarch64 (cross compiler, -fsyntax-only + object file); NEVER RUN. The build host has no /dev/kvm and is x86_64; nothing here is
   verified against a kernel. A run needs an arm64 Linux host with /dev/kvm (and, for the real VMApple guest, an in-kernel vGICv3 that accepts the board's addresses).
   Clean-room: written from the public KVM API (Documentation/virt/kvm/api.rst, <linux/kvm.h>, <asm/kvm.h>) and from host/hvf_ref.c of this repository; no code from
   QEMU, Android's crosvm/AVF or any other VMM was read or copied.

   What differs from the HVF version, by design:
     - MMIO: KVM decodes the access (kvm_run.mmio: address, data, length, direction) so there is no ESR/ISV handling here.
     - Timer and GIC CPU interface: in-kernel (vGICv3 + arch timer). hvf_ref.c answers ICC_* traps and the virtual timer from HengeVM's own GIC; here the board's GIC
       and timer models are NOT used. Consequence: interrupts raised by HengeVM's devices (UART, virtio, PCIe MSI) are NOT delivered yet (needs KVM_IRQ_LINE / an irqfd
       from the device model's irq_line callback); the first boot stage (firmware to the point where it needs an interrupt) is what this can show today.
     - PSCI: in-kernel (KVM_ARM_VCPU_PSCI_0_2); a guest power-off arrives as KVM_EXIT_SYSTEM_EVENT.
     - Vendor HVCs: forwarded to the device model's HVC hook through KVM_ARM_VM_SMCCC_FILTER when the kernel has it (default range = the vmapple PAC ids core/exception.c answers; --hvc-count 0 = off).
     - Breakpoints: not implemented (KVM_SET_GUEST_DEBUG is the equivalent; left out of the minimal path).

   hengevm-kvm --rom FILE --disk FILE --aux FILE --ecid N [--seed N] [--ram MB] [--log N] */
#if !defined(__linux__) || !defined(__aarch64__)
#include <stdio.h>
int main(void) {
    fprintf(stderr, "hengevm-kvm: needs Linux on arm64 with /dev/kvm\n");
    return 2;
}
#else
#include <errno.h>
#include <fcntl.h>
#include <linux/kvm.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "exception.h"
#include "machine.h"
#include "vmapple.h"

static HvMachine m;
static HvCpu cpu; /* the device model's view of the CPU; its timer/GIC parts are unused here (see above) */
static HvVmapple board;
static int kvm_fd = -1, vm_fd = -1, vcpu_fd = -1, gic_fd = -1;
static struct kvm_run *run;

#define CHECK(x)                                                                         \
    do {                                                                                 \
        if ((x) < 0) {                                                                   \
            fprintf(stderr, "hengevm-kvm: %s failed: %s\n", #x, strerror(errno));        \
            exit(1);                                                                     \
        }                                                                                \
    } while (0)

/* core registers: struct kvm_regs.regs.{regs[n], sp, pc, pstate} addressed through KVM_{GET,SET}_ONE_REG */
#define CORE_REG(f) (KVM_REG_ARM64 | KVM_REG_SIZE_U64 | KVM_REG_ARM_CORE | (uint64_t)(offsetof(struct kvm_regs, f) / sizeof(uint32_t)))

static uint64_t get_reg(uint64_t id) {
    uint64_t v = 0;
    struct kvm_one_reg r = {.id = id, .addr = (uint64_t)(uintptr_t)&v};
    CHECK(ioctl(vcpu_fd, KVM_GET_ONE_REG, &r));
    return v;
}

static void set_reg(uint64_t id, uint64_t v) {
    struct kvm_one_reg r = {.id = id, .addr = (uint64_t)(uintptr_t)&v};
    CHECK(ioctl(vcpu_fd, KVM_SET_ONE_REG, &r));
}

static void dump(const char *why) {
    fprintf(stderr, "\nhengevm-kvm: %s\n", why);
    fprintf(stderr, "  pc %016llx pstate %08llx sp %016llx\n", (unsigned long long)get_reg(CORE_REG(regs.pc)),
            (unsigned long long)get_reg(CORE_REG(regs.pstate)), (unsigned long long)get_reg(CORE_REG(regs.sp)));
    for (int i = 0; i < 31; i += 4) {
        fprintf(stderr, "  x%-2d", i);
        for (int k = 0; k < 4 && i + k < 31; k++) fprintf(stderr, " %016llx", (unsigned long long)get_reg(CORE_REG(regs.regs[i + k])));
        fprintf(stderr, "\n");
    }
}

/* Guest RAM of the machine goes into the VM as memory slots at the same guest-physical addresses the JIT path uses. */
static void map_ram(void) {
    for (int i = 0; i < m.nram; i++) {
        HvRam *r = &m.ram[i];
        struct kvm_userspace_memory_region reg = {
            .slot = (uint32_t)i, .flags = 0, .guest_phys_addr = r->pa, .memory_size = r->size, .userspace_addr = (uint64_t)(uintptr_t)r->host};
        CHECK(ioctl(vm_fd, KVM_SET_USER_MEMORY_REGION, &reg));
    }
}

/* In-kernel vGICv3 at the board's distributor / redistributor addresses (VMAPPLE_GIC_DIST / VMAPPLE_GIC_REDIST). */
static void create_gic(void) {
    struct kvm_create_device cd = {.type = KVM_DEV_TYPE_ARM_VGIC_V3};
    CHECK(ioctl(vm_fd, KVM_CREATE_DEVICE, &cd));
    gic_fd = (int)cd.fd;
    uint64_t dist = VMAPPLE_GIC_DIST, redist = VMAPPLE_GIC_REDIST;
    struct kvm_device_attr a = {.group = KVM_DEV_ARM_VGIC_GRP_ADDR, .attr = KVM_VGIC_V3_ADDR_TYPE_DIST, .addr = (uint64_t)(uintptr_t)&dist};
    CHECK(ioctl(gic_fd, KVM_SET_DEVICE_ATTR, &a));
    a.attr = KVM_VGIC_V3_ADDR_TYPE_REDIST;
    a.addr = (uint64_t)(uintptr_t)&redist;
    CHECK(ioctl(gic_fd, KVM_SET_DEVICE_ATTR, &a));
}

static void finish_gic(void) { /* after the vCPU exists: INIT, which freezes the layout */
    struct kvm_device_attr a = {.group = KVM_DEV_ARM_VGIC_GRP_CTRL, .attr = KVM_DEV_ARM_VGIC_CTRL_INIT};
    CHECK(ioctl(gic_fd, KVM_SET_DEVICE_ATTR, &a));
}

static void mmio(void) {
    uint64_t pa = run->mmio.phys_addr;
    unsigned len = run->mmio.len;
    if (len == 0 || len > 8) {
        dump("MMIO exit with an unsupported length");
        exit(1);
    }
    if (run->mmio.is_write) {
        uint64_t v = 0;
        memcpy(&v, run->mmio.data, len);
        if (hv_phys_write(&m, pa, &v, len) != 0 && m.log) fprintf(stderr, "kvm: unmapped write pa %llx\n", (unsigned long long)pa);
    } else {
        uint64_t v = 0;
        if (hv_phys_read(&m, pa, &v, len) != 0 && m.log) fprintf(stderr, "kvm: unmapped read pa %llx\n", (unsigned long long)pa);
        memcpy(run->mmio.data, &v, len);
    }
}


/* Capabilities this executor relies on; printed (and fatal when a hard requirement is missing) so a failed run on a new kernel says why. */
static void check_caps(void) {
    struct { int cap; const char *name; int need; } c[] = {
        {KVM_CAP_USER_MEMORY, "KVM_CAP_USER_MEMORY", 1},       {KVM_CAP_ARM_PSCI_0_2, "KVM_CAP_ARM_PSCI_0_2", 1},
        {KVM_CAP_ONE_REG, "KVM_CAP_ONE_REG", 1},               {KVM_CAP_ARM_VM_IPA_SIZE, "KVM_CAP_ARM_VM_IPA_SIZE", 0},
        {KVM_CAP_MAX_VCPUS, "KVM_CAP_MAX_VCPUS", 0},           {KVM_CAP_IRQFD, "KVM_CAP_IRQFD", 0},
    };
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        int v = ioctl(kvm_fd, KVM_CHECK_EXTENSION, c[i].cap);
        if (m.log) fprintf(stderr, "hengevm-kvm: %s = %d\n", c[i].name, v);
        if (c[i].need && v <= 0) {
            fprintf(stderr, "hengevm-kvm: required capability %s missing\n", c[i].name);
            exit(1);
        }
    }
}

/* Apple vendor hypercalls: the guest's HVC with a vendor function id would be answered in kernel (SMCCC "not supported") unless forwarded. KVM_ARM_VM_SMCCC_FILTER
   (Linux 6.3+) forwards a range of function ids to user space as KVM_EXIT_HYPERCALL. The constants are the uapi values, defined here only when the build headers predate
   them. UNVERIFIED on a real kernel: the range below (SMCCC vendor-specific hypervisor service, 0xC6000000 base) is a placeholder for the ids the VMApple guest uses,
   the default range is NOT assumed: it is exactly the vendor ids Henge's own HVC handler (core/exception.c, psci()) answers, 0xc1000000..0xc10000f0 (vmapple paravirtualized PAC). PSCI ids (0x84../0xc4..) are outside it and stay in the kernel. A kernel without the filter makes this a logged no-op. */
#ifndef KVM_ARM_VM_SMCCC_CTRL
#define KVM_ARM_VM_SMCCC_CTRL 0
#define KVM_ARM_VM_SMCCC_FILTER 0
struct kvm_smccc_filter {
    uint32_t base;
    uint32_t nr_functions;
    uint8_t action;
    uint8_t pad[15];
};
#define KVM_SMCCC_FILTER_FWD_TO_USER 2
#endif
static int g_fwd_hvc;
static void forward_vendor_hvc(uint32_t base, uint32_t count) {
    struct kvm_smccc_filter f;
    memset(&f, 0, sizeof f);
    f.base = base;
    f.nr_functions = count;
    f.action = KVM_SMCCC_FILTER_FWD_TO_USER;
    struct kvm_device_attr a = {.group = KVM_ARM_VM_SMCCC_CTRL, .attr = KVM_ARM_VM_SMCCC_FILTER, .addr = (uint64_t)(uintptr_t)&f};
    if (ioctl(vm_fd, KVM_SET_DEVICE_ATTR, &a) < 0) {
        fprintf(stderr, "hengevm-kvm: SMCCC filter not available (%s): vendor HVCs will be answered by the kernel\n", strerror(errno));
        return;
    }
    g_fwd_hvc = 1;
}

/* A forwarded HVC: function id and arguments are x0..x6 (SMCCC); answer through the same device-model hook hvf_ref.c uses, results go back in x0..x3. */
static void hypercall(void) {
    for (int i = 0; i < 7; i++) cpu.x[i] = get_reg(CORE_REG(regs.regs[i]));
    hv_exception_insn(&cpu, 0xd4000002, 0); /* HVC #0 */
    for (int i = 0; i < 4; i++) set_reg(CORE_REG(regs.regs[i]), cpu.x[i]);
}

static void usage(void) {
    fprintf(stderr, "usage: hengevm-kvm --rom FILE --disk FILE --aux FILE --ecid N [--seed N] [--ram MB] [--hvc-base ID --hvc-count N] [--log N]\n");
    exit(2);
}

int main(int argc, char **argv) {
    const char *rom = NULL, *disk_path = NULL, *aux_path = NULL;
    uint64_t seed = 0, ecid = 0, ram_mb = 2048;
    uint32_t hvc_base = 0xC1000000u, hvc_count = 0xF1u; /* VMAPPLE_PAC_* ids 0xc1000000..0xc10000f0, the ones core/exception.c psci() answers; --hvc-count 0 turns forwarding off */
    int log = 1;
    for (int i = 1; i < argc; i++) {
        if (i + 1 >= argc) usage();
        if (!strcmp(argv[i], "--rom")) rom = argv[++i];
        else if (!strcmp(argv[i], "--disk")) disk_path = argv[++i];
        else if (!strcmp(argv[i], "--aux")) aux_path = argv[++i];
        else if (!strcmp(argv[i], "--ecid")) ecid = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--ram")) ram_mb = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--seed")) seed = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--hvc-base")) hvc_base = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--hvc-count")) hvc_count = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--log")) log = atoi(argv[++i]);
        else usage();
    }
    if (!rom || !disk_path || !aux_path) usage();
    setvbuf(stderr, NULL, _IONBF, 0);

    kvm_fd = open("/dev/kvm", O_RDWR | O_CLOEXEC);
    if (kvm_fd < 0) {
        fprintf(stderr, "hengevm-kvm: cannot open /dev/kvm: %s (an arm64 Linux host with KVM is required)\n", strerror(errno));
        return 1;
    }
    if (ioctl(kvm_fd, KVM_GET_API_VERSION, 0) != KVM_API_VERSION) {
        fprintf(stderr, "hengevm-kvm: KVM API version mismatch\n");
        return 1;
    }

    static HvDisk disk, aux;
    if (hv_disk_open(&disk, disk_path, 0, 0) != 0 || hv_disk_open(&aux, aux_path, 16384, 0) != 0) return 1;
    if (hv_machine_init(&m, 1 << 20) != 0) return 1;
    m.log = log;
    HvCfgParams cfg = {.nr_cpus = 1, .ecid = ecid, .seed = seed, .mac_en0 = {0x02, 0x48, 0x56, 0x4d, 0x00, 0x01}};
    static const uint8_t mac[6] = {0x02, 0x48, 0x56, 0x4d, 0x00, 0x01};
    if (hv_vmapple_create(&board, &m, &cpu, ram_mb << 20, &disk, &aux, &cfg, mac) != 0 || hv_vmapple_load_rom(&board, rom) != 0) return 1;
    hv_vmapple_reset_cpu(&board);

    check_caps();
    CHECK(vm_fd = ioctl(kvm_fd, KVM_CREATE_VM, 0));
    if (hvc_count) forward_vendor_hvc(hvc_base, hvc_count);
    map_ram();
    create_gic();
    CHECK(vcpu_fd = ioctl(vm_fd, KVM_CREATE_VCPU, 0));
    long sz = ioctl(kvm_fd, KVM_GET_VCPU_MMAP_SIZE, 0);
    CHECK(sz);
    run = mmap(NULL, (size_t)sz, PROT_READ | PROT_WRITE, MAP_SHARED, vcpu_fd, 0);
    if (run == MAP_FAILED) {
        perror("hengevm-kvm: mmap kvm_run");
        return 1;
    }
    struct kvm_vcpu_init init;
    memset(&init, 0, sizeof init);
    CHECK(ioctl(vm_fd, KVM_ARM_PREFERRED_TARGET, &init));
    init.features[0] |= 1u << KVM_ARM_VCPU_PSCI_0_2;
    CHECK(ioctl(vcpu_fd, KVM_ARM_VCPU_INIT, &init));
    finish_gic();
    set_reg(CORE_REG(regs.pc), VMAPPLE_FIRMWARE);
    set_reg(CORE_REG(regs.pstate), 0x3c5); /* EL1h, DAIF masked: the same entry state as hvf_ref.c */

    for (;;) {
        if (ioctl(vcpu_fd, KVM_RUN, 0) < 0) {
            if (errno == EINTR) continue;
            dump("KVM_RUN failed");
            fprintf(stderr, "hengevm-kvm: KVM_RUN: %s\n", strerror(errno));
            return 1;
        }
        switch (run->exit_reason) {
        case KVM_EXIT_MMIO:
            mmio();
            break;
        case KVM_EXIT_SYSTEM_EVENT:
            dump(run->system_event.type == KVM_SYSTEM_EVENT_SHUTDOWN ? "guest powered off (PSCI)" : "guest system event");
            return 0;
        case KVM_EXIT_HYPERCALL:
            hypercall();
            break;
        case KVM_EXIT_INTR:
            break;
        default: {
            char why[64];
            snprintf(why, sizeof why, "unhandled KVM exit %u", run->exit_reason);
            dump(why);
            return 1;
        }
        }
        if (board.panic_events & 1) {
            dump("guest reported a panic");
            break;
        }
    }
    return 0;
}
#endif
