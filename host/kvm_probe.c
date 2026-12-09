/* kvm_probe: the smallest possible KVM executor test. It runs a hand-written AArch64 guest (tests/kvm-probe/guest.S, no Apple firmware / XNU) so that "KVM itself works on this
   device" can be told apart from "the Apple machine model works". Checks: capability list, ID_AA64PFR0 FP/AdvSIMD fields, vCPU init, integer + memory + MMIO exit, FP and
   Advanced SIMD execution, vector register contents read back after the exits, PSCI SYSTEM_OFF. Not covered yet: vGICv3 / virtual timer / WFI wake-up, SMP (PSCI CPU_ON).
   STATUS: cross-compile checked only; NEVER RUN (build host is x86_64 without /dev/kvm). Clean-room: written from the public KVM API and the Arm manual.
   usage: kvm_probe guest.bin   (exit 0 = every check passed, 1 = a check failed, 2 = no KVM / not arm64, 3 = setup error) */
#if !defined(__linux__) || !defined(__aarch64__)
#include <stdio.h>
int main(void) { fprintf(stderr, "kvm_probe: needs Linux on arm64 with /dev/kvm\n"); return 2; }
#else
#include <errno.h>
#include <fcntl.h>
#include <linux/kvm.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define GUEST_BASE 0x80000000ull
#define GUEST_SIZE (2u << 20)
#define MMIO_BASE 0x10000000ull
#define SETUP(x) do { if ((x) < 0) { fprintf(stderr, "kvm_probe: %s failed: %s\n", #x, strerror(errno)); return 3; } } while (0)

static int g_fail;
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) g_fail = 1; }

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: kvm_probe guest.bin\n"); return 3; }
    int kvm = open("/dev/kvm", O_RDWR | O_CLOEXEC);
    if (kvm < 0) { fprintf(stderr, "kvm_probe: /dev/kvm: %s\n", strerror(errno)); return 2; }
    int api = ioctl(kvm, KVM_GET_API_VERSION, 0);
    printf("INFO KVM api version %d (expected %d)\n", api, KVM_API_VERSION);
    if (api != KVM_API_VERSION) return 3;
    printf("INFO KVM_CAP_ONE_REG=%d PSCI_0_2=%d IPA_SIZE=%d MAX_VCPUS=%d\n", ioctl(kvm, KVM_CHECK_EXTENSION, KVM_CAP_ONE_REG), ioctl(kvm, KVM_CHECK_EXTENSION, KVM_CAP_ARM_PSCI_0_2),
           ioctl(kvm, KVM_CHECK_EXTENSION, KVM_CAP_ARM_VM_IPA_SIZE), ioctl(kvm, KVM_CHECK_EXTENSION, KVM_CAP_MAX_VCPUS));
    int vm; SETUP(vm = ioctl(kvm, KVM_CREATE_VM, 0));

    uint8_t *ram = mmap(NULL, GUEST_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (ram == MAP_FAILED) { perror("mmap"); return 3; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 3; }
    size_t n = fread(ram, 1, GUEST_SIZE, f); fclose(f);
    if (n == 0) { fprintf(stderr, "kvm_probe: empty guest image\n"); return 3; }
    struct kvm_userspace_memory_region reg = {.slot = 0, .guest_phys_addr = GUEST_BASE, .memory_size = GUEST_SIZE, .userspace_addr = (uint64_t)(uintptr_t)ram};
    SETUP(ioctl(vm, KVM_SET_USER_MEMORY_REGION, &reg));

    int vcpu; SETUP(vcpu = ioctl(vm, KVM_CREATE_VCPU, 0));
    long sz = ioctl(kvm, KVM_GET_VCPU_MMAP_SIZE, 0); SETUP(sz);
    struct kvm_run *run = mmap(NULL, (size_t)sz, PROT_READ | PROT_WRITE, MAP_SHARED, vcpu, 0);
    if (run == MAP_FAILED) { perror("mmap kvm_run"); return 3; }
    struct kvm_vcpu_init init; memset(&init, 0, sizeof init);
    SETUP(ioctl(vm, KVM_ARM_PREFERRED_TARGET, &init));
    init.features[0] |= 1u << KVM_ARM_VCPU_PSCI_0_2;
    SETUP(ioctl(vcpu, KVM_ARM_VCPU_INIT, &init));

    /* register list (the kernel's own list of what can be read/written) and the CPU feature register the guest can see */
    struct kvm_reg_list probe = {.n = 0};
    ioctl(vcpu, KVM_GET_REG_LIST, &probe);   /* E2BIG with the needed count in .n is the documented answer */
    printf("INFO KVM_GET_REG_LIST: %llu registers\n", (unsigned long long)probe.n);
    check("register list is not empty", probe.n > 0);
    uint64_t pfr0 = 0;
    struct kvm_one_reg r = {.id = ARM64_SYS_REG(3, 0, 0, 4, 0), .addr = (uint64_t)(uintptr_t)&pfr0};
    if (ioctl(vcpu, KVM_GET_ONE_REG, &r) == 0) {
        unsigned fp = (pfr0 >> 16) & 0xf, simd = (pfr0 >> 20) & 0xf;   /* 0xf = not implemented */
        printf("INFO ID_AA64PFR0_EL1 = 0x%016llx  FP=%u AdvSIMD=%u\n", (unsigned long long)pfr0, fp, simd);
        check("guest sees FP and Advanced SIMD (fields != 0xf)", fp != 0xf && simd != 0xf);
    } else printf("INFO ID_AA64PFR0_EL1 not readable: %s\n", strerror(errno));

    uint64_t v;
    struct kvm_one_reg pc = {.id = KVM_REG_ARM64 | KVM_REG_SIZE_U64 | KVM_REG_ARM_CORE | (offsetof(struct kvm_regs, regs.pc) / 4), .addr = (uint64_t)(uintptr_t)&v};
    v = GUEST_BASE; SETUP(ioctl(vcpu, KVM_SET_ONE_REG, &pc));
    struct kvm_one_reg ps = {.id = KVM_REG_ARM64 | KVM_REG_SIZE_U64 | KVM_REG_ARM_CORE | (offsetof(struct kvm_regs, regs.pstate) / 4), .addr = (uint64_t)(uintptr_t)&v};
    v = 0x3c5; SETUP(ioctl(vcpu, KVM_SET_ONE_REG, &ps));   /* EL1h, DAIF masked */

    uint64_t res[8] = {0};
    int off = 0, powered_off = 0, mmio_exits = 0;
    for (int i = 0; i < 1000 && !powered_off; i++) {
        if (ioctl(vcpu, KVM_RUN, 0) < 0) { if (errno == EINTR) continue; fprintf(stderr, "kvm_probe: KVM_RUN: %s\n", strerror(errno)); g_fail = 1; break; }
        switch (run->exit_reason) {
        case KVM_EXIT_MMIO:
            mmio_exits++;
            if (run->mmio.is_write && run->mmio.len == 8 && run->mmio.phys_addr >= MMIO_BASE && run->mmio.phys_addr < MMIO_BASE + 64) { memcpy(&res[(run->mmio.phys_addr - MMIO_BASE) / 8], run->mmio.data, 8); off++; }
            else { printf("FAIL unexpected MMIO exit pa=0x%llx len=%u write=%u\n", (unsigned long long)run->mmio.phys_addr, run->mmio.len, run->mmio.is_write); g_fail = 1; i = 1000; }
            break;
        case KVM_EXIT_SYSTEM_EVENT: powered_off = run->system_event.type == KVM_SYSTEM_EVENT_SHUTDOWN; if (!powered_off) { printf("FAIL system event type %u\n", run->system_event.type); i = 1000; g_fail = 1; } break;
        case KVM_EXIT_INTR: break;
        default: printf("FAIL unhandled exit reason %u\n", run->exit_reason); g_fail = 1; i = 1000; break;
        }
    }
    printf("INFO %d MMIO exits\n", mmio_exits);
    check("integer: 7*6 = 42", res[0] == 42);
    check("integer: 42 + 0xffff", res[1] == 42 + 0xffff);
    check("memory: guest RAM load/add/store/load", res[2] == 0x1122334455667789ull);
    check("FP: 1.5 + 2.0 = 3.5", res[3] == 0x400c000000000000ull);
    check("Advanced SIMD: lane add 5 + 7 = 12", res[4] == 12);
    check("guest reached the end marker", res[5] == 0xd0e);
    check("PSCI SYSTEM_OFF arrives as KVM_EXIT_SYSTEM_EVENT(SHUTDOWN)", powered_off);
    uint8_t vreg[16] = {0};
    struct kvm_one_reg vr = {.id = KVM_REG_ARM64 | KVM_REG_SIZE_U128 | KVM_REG_ARM_CORE | (offsetof(struct kvm_regs, fp_regs.vregs[5]) / 4), .addr = (uint64_t)(uintptr_t)vreg};
    if (ioctl(vcpu, KVM_GET_ONE_REG, &vr) == 0) { uint32_t lane[4]; memcpy(lane, vreg, 16); check("V5 read back by the host after the exits: all four lanes = 12", lane[0] == 12 && lane[1] == 12 && lane[2] == 12 && lane[3] == 12); }
    else { printf("FAIL cannot read V5: %s\n", strerror(errno)); g_fail = 1; }
    return g_fail;
}
#endif
