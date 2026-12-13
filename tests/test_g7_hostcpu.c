/* host/g7_hostcpu.h: the host CPU line, from synthetic hwcap words and synthetic /proc/cpuinfo text. Nothing is run on a device, nothing is connected.
   Compiled with -DT_PFR0=.. -DT_ISAR0=.. -DT_ISAR1=.. taken by tools/g7-hostcpu-test.sh from core/sysreg.c, so the header's copy is checked against the real one. */
#include <stdio.h>
#include <string.h>
#include "../host/g7_hostcpu.h"

static int g_fail;
#define CHECK(cond, ...) do { if (cond) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* a whole name in the comma list that follows "key=" up to the end of the line */
static int has_tok(const char *line, const char *key, const char *name) {
    const char *k = strstr(line, key); if (!k) return 0;
    k += strlen(key);
    size_t nl = strlen(name);
    while (*k && *k != '\n' && *k != ' ') {
        const char *e = k; while (*e && *e != ',' && *e != '\n' && *e != ' ') e++;
        if ((size_t)(e - k) == nl && !strncmp(k, name, nl)) return 1;
        k = *e == ',' ? e + 1 : e;
    }
    return 0;
}
#define B(n) (1ull << (n))
/* a Cortex-A78 / A55 class phone as the Linux uapi names it (a SYNTHETIC set for the test, NOT read from any device): fp asimd aes pmull sha1 sha2 crc32 atomics fphp asimdhp cpuid
   asimdrdm lrcpc dcpop asimddp ssbs; NOT jscvt fcma(?) sha3 sha512 asimdfhm flagm sb paca pacg frint bf16 i8mm bti. */
static const uint64_t HW_V82 = B(0) | B(1) | B(3) | B(4) | B(5) | B(6) | B(7) | B(8) | B(9) | B(10) | B(11) | B(12) | B(15) | B(16) | B(20) | B(28);
/* an Apple-like / Armv9 set: everything the guest IDs advertise */
static const uint64_t HW_ALL = B(0) | B(1) | B(3) | B(4) | B(5) | B(6) | B(7) | B(8) | B(9) | B(10) | B(12) | B(13) | B(14) | B(15) | B(16) | B(17) | B(20) | B(21) | B(23) | B(24) | B(26) | B(27) | B(28) | B(29) | B(30) | B(31);

int main(void) {
    HvG7Cpu c; char l[800];
    CHECK(HV_G7C_GUEST_PFR0 == T_PFR0 && HV_G7C_GUEST_ISAR0 == T_ISAR0 && HV_G7C_GUEST_ISAR1 == T_ISAR1, "the header's guest ID values equal core/sysreg.c (pfr0 %llx isar0 %llx isar1 %llx)", (unsigned long long)T_PFR0, (unsigned long long)T_ISAR0, (unsigned long long)T_ISAR1);

    /* v8.2 host: the guest-advertised features beyond it are named, the ones it has are not */
    memset(&c, 0, sizeof c); c.hwcap = HW_V82; c.hwcap2 = 0; c.have = 1;
    hv_g7c_line(l, sizeof l, &c, NULL, T_PFR0, T_ISAR0, T_ISAR1);
    CHECK(strstr(l, "guest_ids_missing_on_host=") && strstr(l, "flagm") && strstr(l, "jscvt") && strstr(l, "frint") && strstr(l, ",sb") && strstr(l, "sha3") && strstr(l, "sha512") && strstr(l, "asimdfhm") && strstr(l, "paca") && strstr(l, "pacg") && strstr(l, "fcma") && strstr(l, "ilrcpc"), "v8.2 host: missing list names flagm jscvt frint sb sha3 sha512 asimdfhm paca pacg fcma ilrcpc: %s", l);
    { const char *K = "guest_ids_missing_on_host="; CHECK(!has_tok(l, K, "atomics") && !has_tok(l, K, "crc32") && !has_tok(l, K, "aes") && !has_tok(l, K, "asimddp") && !has_tok(l, K, "lrcpc") && !has_tok(l, K, "fphp") && has_tok(l, K, "ilrcpc"), "v8.2 host: features it has are NOT in the missing list (lrcpc is present, ilrcpc is not)"); }
    CHECK(strstr(l, "hwcap=0x") && strstr(l, " have=fp,asimd,fphp,asimdhp,aes,pmull,sha1,sha2,crc32,atomics,") && strstr(l, ",ssbs"), "have list is in table order and decoded: %s", l);
    CHECK(l[strlen(l) - 1] == '\n' && strchr(l, '\n') == l + strlen(l) - 1 && strlen(l) < 700, "one line, one trailing newline, under 700 bytes");

    /* a host with every advertised feature: none missing */
    memset(&c, 0, sizeof c); c.hwcap = HW_ALL; c.hwcap2 = B(8) | B(14); c.have = 1;
    hv_g7c_line(l, sizeof l, &c, NULL, T_PFR0, T_ISAR0, T_ISAR1);
    CHECK(strstr(l, "guest_ids_missing_on_host=none") && strstr(l, "bf16") && strstr(l, "frint"), "complete host: guest_ids_missing_on_host=none: %s", l);

    /* HWCAP2 vs HWCAP: frint is a HWCAP2 bit; bit 8 in HWCAP is atomics and must not satisfy it */
    memset(&c, 0, sizeof c); c.hwcap = HW_ALL; c.hwcap2 = 0; c.have = 1;
    hv_g7c_line(l, sizeof l, &c, NULL, T_PFR0, T_ISAR0, T_ISAR1);
    { const char *m = strstr(l, "guest_ids_missing_on_host="); CHECK(m && !strncmp(m, "guest_ids_missing_on_host=frint\n", 32), "only frint (HWCAP2 bit 8) is missing when hwcap2 is 0: %s", l); }

    /* the kernel words could not be read: ?, never a guess */
    memset(&c, 0, sizeof c);
    hv_g7c_line(l, sizeof l, &c, NULL, T_PFR0, T_ISAR0, T_ISAR1);
    CHECK(!strcmp(l, "g7-hostcpu: hwcap=? hwcap2=? cores=? have=? guest_ids_missing_on_host=?\n"), "unreadable: all ?: %s", l);

    /* cores from cpuinfo text: per-core implementer/part pairs, counted */
    const char *ci = "processor\t: 0\nCPU implementer\t: 0x41\nCPU part\t: 0xd05\nprocessor\t: 1\nCPU implementer\t: 0x41\nCPU part\t: 0xd05\n"
                     "processor\t: 2\nCPU implementer\t: 0x41\nCPU part\t: 0xd41\nprocessor\t: 3\nCPU implementer\t: 0x41\nCPU part\t: 0xd05\nHardware\t: X\n";
    char co[160]; hv_g7c_cores(ci, co, sizeof co);
    CHECK(!strcmp(co, "0x41:0xd05x3,0x41:0xd41x1"), "cores are counted per pair, first appearance order: %s", co);
    hv_g7c_cores("vendor_id\t: GenuineIntel\n", co, sizeof co); CHECK(!strcmp(co, "?"), "no ARM lines: ?");
    hv_g7c_cores(NULL, co, sizeof co); CHECK(!strcmp(co, "?"), "NULL text: ?");
    hv_g7c_cores("CPU part\t: 0xd05\nCPU implementer\t: 0x41\n", co, sizeof co); CHECK(!strcmp(co, "?"), "a part before any implementer is not paired");
    hv_g7c_cores("CPU implementer\t: zz\nCPU part\t: 0xd05\n", co, sizeof co); CHECK(!strcmp(co, "?"), "a non-number is ignored");
    memset(&c, 0, sizeof c); c.hwcap = HW_V82; c.have = 1;
    hv_g7c_line(l, sizeof l, &c, ci, T_PFR0, T_ISAR0, T_ISAR1);
    CHECK(strstr(l, " cores=0x41:0xd05x3,0x41:0xd41x1 have="), "cores are in the line: %s", l);

    /* a too-small buffer never overruns and still ends in a newline */
    char small[40]; memset(small, 'z', sizeof small);
    hv_g7c_line(small, sizeof small, &c, ci, T_PFR0, T_ISAR0, T_ISAR1);
    CHECK(memchr(small, 0, sizeof small) != NULL && strlen(small) < sizeof small && small[strlen(small) - 1] == '\n', "a small buffer is cut, terminated, and keeps its newline");

    /* no private data: the line has no path, no digit run that looks like an id beyond the hex words and counts */
    CHECK(!strstr(l, "/") && !strstr(l, "ecid") && !strstr(l, "serial"), "no path or identifier words in the line");

    /* the real host (informational: the sandbox machine, NOT a phone) */
    hv_g7c_sample(&c); hv_g7c_line(l, sizeof l, &c, NULL, T_PFR0, T_ISAR0, T_ISAR1); printf("INFO this machine: %s", l);
    printf(g_fail ? "G7HOSTCPU FAIL %d\n" : "G7HOSTCPU OK\n", g_fail);
    return g_fail != 0;
}
