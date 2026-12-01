/* host/cow_clone.h + the fd-based copy-on-write disk (host/disk_cow.c) on this machine: what makes a folder a finished COPY-ON-WRITE clone of a verified base clone, the lock ownership that keeps the base unbootable
   while it runs, and a write/reset round trip that leaves the base clone's files byte-identical. Plain Linux, temporary directories only. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <sys/types.h>
#include "cow_clone.h"
#include "disk.h"
#include "disk_cow.h"

int hv_knob[8];
static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } else { printf("PASS "); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define ECID 0x12345678901ull

static void wr(const char *dir, const char *name, const char *text, size_t pad) {
    char p[PATH_MAX]; snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "w"); fputs(text, f); if (pad) { fseek(f, (long)pad - 1, SEEK_SET); fputc(0, f); } fclose(f);
}
static uint32_t fhash(const char *dir, const char *name) {
    char p[PATH_MAX]; snprintf(p, sizeof p, "%s/%s", dir, name); FILE *f = fopen(p, "rb"); if (!f) return 0; uint32_t h = 2166136261u; int ch;
    while ((ch = fgetc(f)) != EOF) { h ^= (uint8_t)ch; h *= 16777619u; } fclose(f); return h;
}
static void base_clone(const char *dir) {   /* a normal finished clone, as tests/test_clone_dir.c builds one */
    char t[400], tag[17]; hv_clone_ecid_tag(ECID, tag);
    wr(dir, "macos_disk.img", "BASEDATA-0123456789", 1 << 20); wr(dir, "macos_aux.img", "x", 0);
    snprintf(t, sizeof t, "state=in_progress\necid_tag=%s\n", tag); wr(dir, "g7_state.txt", t, 0);
    snprintf(t, sizeof t, "state=clone_complete\nsource_state=in_progress\nlogical_disk_bytes=1048576\nallocated_bytes=1\nmembers=2\necid_tag=%s\n", tag); wr(dir, "clone_state.txt", t, 0);
}
static void cow_state(const char *dir, const char *base, unsigned long long bytes, unsigned long long aux, const char *tag, const char *state) {
    char t[400]; snprintf(t, sizeof t, "state=%s\nbase=%s\nbase_disk_bytes=%llu\naux_bytes=%llu\necid_tag=%s\n", state, base, bytes, aux, tag); wr(dir, "cow_state.txt", t, 0);
}

int main(void) {
    char root[PATH_MAX], clones[PATH_MAX], b1[PATH_MAX], c2[PATH_MAX], why[300], tag[17]; HvCowClone cc; HvClone plain;
    snprintf(root, sizeof root, "/tmp/cowclone-test-%d", (int)getpid()); mkdir(root, 0700);
    snprintf(clones, sizeof clones, "%s/clones", root); mkdir(clones, 0700);
    wr(root, "macos_disk.img", "orig", 0); wr(root, "macos_aux.img", "orig", 0);
    hv_clone_ecid_tag(ECID, tag);
    snprintf(b1, sizeof b1, "%s/clone-001", clones); mkdir(b1, 0700); base_clone(b1);
    snprintf(c2, sizeof c2, "%s/clone-002", clones); mkdir(c2, 0700);
    wr(c2, "macos_aux.img", "auxcopy-of-the-base", 0);
    char bdisk[PATH_MAX], ovl[PATH_MAX]; snprintf(bdisk, sizeof bdisk, "%s/macos_disk.img", b1); snprintf(ovl, sizeof ovl, "%s/macos_disk.cow", c2);
    CHECK(hv_cow_create(bdisk, ovl, 0, 0) == 0, "overlay made for the base's disk (no 1 MiB copy: sparse)");
    struct stat ost; stat(ovl, &ost); CHECK((uint64_t)ost.st_blocks * 512 < 64 * 1024, "the new overlay allocates %llu bytes", (unsigned long long)ost.st_blocks * 512);
    struct stat as; char ap[PATH_MAX]; snprintf(ap, sizeof ap, "%s/macos_aux.img", c2); stat(ap, &as);
    cow_state(c2, "clone-001", 1048576, (unsigned long long)as.st_size, tag, "cow_clone_complete");
    uint32_t base_h0 = fhash(b1, "macos_disk.img"), aux_h0 = fhash(b1, "macos_aux.img");

    CHECK(hv_cowclone_open(c2, root, ECID, &cc, why, sizeof why) == 0 && !strncmp(cc.aux, "/proc/self/fd/", 14) && !strcmp(cc.base_name, "clone-001"), "a finished copy-on-write clone of a verified base is accepted: %s", why);
    HvCowClone cc2; CHECK(hv_cowclone_open(c2, root, ECID, &cc2, why, sizeof why) != 0 && strstr(why, "in use"), "a second runner on the same cow clone is refused: %s", why);
    CHECK(hv_clone_open(b1, root, ECID, &plain, why, sizeof why) != 0 && strstr(why, "in use"), "while the cow clone runs, the BASE cannot be booted as a normal clone: %s", why);
    char c3[PATH_MAX]; snprintf(c3, sizeof c3, "%s/clone-003", clones); mkdir(c3, 0700); wr(c3, "macos_aux.img", "auxcopy-of-the-base", 0);
    { char o3[PATH_MAX]; snprintf(o3, sizeof o3, "%s/macos_disk.cow", c3); hv_cow_create(bdisk, o3, 0, 0); }
    cow_state(c3, "clone-001", 1048576, as.st_size, tag, "cow_clone_complete");
    CHECK(hv_cowclone_open(c3, root, ECID, &cc2, why, sizeof why) != 0 && strstr(why, "base"), "a second cow clone on the same base waits (the base is locked, one runner per base): %s", why);

    /* what vm.c does: dup the three descriptors and open the disk from them */
    HvDisk d; int bf = dup(cc.base.disk_fd), of = dup(cc.ovl_fd), lf = dup(cc.lock_fd);
    CHECK(hv_disk_open_cow_fds(&d, bf, of, lf, 0) == 0 && d.size == 1048576, "the disk opens from the verified descriptors (size %llu)", (unsigned long long)d.size);
    uint8_t buf[32]; CHECK(hv_disk_read(&d, 0, buf, 18) == 0 && !memcmp(buf, "BASEDATA-0123456789", 18), "it reads the base's content");
    uint8_t w[8] = {'W','R','I','T','T','E','N','!'};
    CHECK(hv_disk_write(&d, 4, w, 8) == 0 && hv_disk_flush(&d) == 0 && hv_disk_read(&d, 0, buf, 18) == 0 && !memcmp(buf, "BASEWRITTEN!345678", 18), "a guest write lands in the overlay and reads back merged with the base");
    CHECK(fhash(b1, "macos_disk.img") == base_h0 && fhash(b1, "macos_aux.img") == aux_h0, "the base clone's disk and AUX are byte-identical after the write");
    HvDisk wr2; CHECK(hv_disk_open(&wr2, bdisk, 0, 0) == -1 && errno == EWOULDBLOCK, "a writable raw open of the base file is refused while the cow disk is open");
    hv_disk_close(&d);
    hv_cowclone_close(&cc);
    CHECK(hv_clone_open(b1, root, ECID, &plain, why, sizeof why) == 0, "after the cow clone stops, the base can be booted again: %s", why); hv_clone_close(&plain);

    /* reset: the overlay is rebuilt while nothing runs, the base is untouched, the AUX is the caller's business (copied separately) */
    CHECK(hv_cow_create(bdisk, ovl, 0, 1) == 0, "reset: a new empty overlay replaces the old one");
    CHECK(hv_cowclone_open(c2, root, ECID, &cc, why, sizeof why) == 0, "the reset clone opens: %s", why);
    bf = dup(cc.base.disk_fd); of = dup(cc.ovl_fd); lf = dup(cc.lock_fd);
    CHECK(hv_disk_open_cow_fds(&d, bf, of, lf, 0) == 0 && hv_disk_read(&d, 0, buf, 18) == 0 && !memcmp(buf, "BASEDATA-0123456789", 18), "after the reset the disk is the base again");
    CHECK(hv_cow_create(bdisk, ovl, 0, 1) == -1 && errno == EWOULDBLOCK, "a reset of the RUNNING overlay is refused");
    hv_disk_close(&d); hv_cowclone_close(&cc);

    /* refusals */
    char bad[PATH_MAX]; int k = 4;
#define MK() snprintf(bad, sizeof bad, "%s/clone-%03d", clones, k++); mkdir(bad, 0700); wr(bad, "macos_aux.img", "auxcopy-of-the-base", 0); { char o[PATH_MAX]; snprintf(o, sizeof o, "%s/macos_disk.cow", bad); hv_cow_create(bdisk, o, 0, 0); } cow_state(bad, "clone-001", 1048576, as.st_size, tag, "cow_clone_complete")
    MK(); cow_state(bad, "clone-001", 1048576, as.st_size, "0000000000000000", "cow_clone_complete");
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "identity"), "another machine identity: %s", why);
    MK(); cow_state(bad, "clone-001", 1048577, as.st_size, tag, "cow_clone_complete");
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "size"), "a base whose size differs from cow_state.txt: %s", why);
    MK(); cow_state(bad, "clone-001", 1048576, as.st_size + 1, tag, "cow_clone_complete");
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "aux_bytes"), "an AUX whose size differs: %s", why);
    MK(); cow_state(bad, "clone-009", 1048576, as.st_size, tag, "cow_clone_complete");
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "base"), "a base that does not exist: %s", why);
    MK(); { char nm[16]; snprintf(nm, sizeof nm, "%s", bad + strlen(bad) - 9); cow_state(bad, nm, 1048576, as.st_size, tag, "cow_clone_complete"); }
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "own base"), "a clone that names itself as base: %s", why);
    MK(); cow_state(bad, "../clones/clone-001", 1048576, as.st_size, tag, "cow_clone_complete");
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "clone-NNN"), "a base name with a path in it: %s", why);
    MK(); wr(bad, "stray.txt", "x", 0);
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "does not belong"), "a stray file in the folder: %s", why);
    MK(); { char p[PATH_MAX]; snprintf(p, sizeof p, "%s/macos_disk.cow", bad); remove(p); }
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "missing"), "no overlay: %s", why);
    MK(); cow_state(bad, "clone-001", 1048576, as.st_size, tag, "not_complete");
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "cow_clone_complete"), "a state that is not complete: %s", why);
    MK(); { char p[PATH_MAX]; snprintf(p, sizeof p, "%s/macos_disk.cow", bad); remove(p); symlink(ovl, p); }
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0, "an overlay that is a symlink: %s", why);
    MK(); { char p[PATH_MAX]; snprintf(p, sizeof p, "%s/macos_aux.img", bad); remove(p); char q[PATH_MAX]; snprintf(q, sizeof q, "%s/macos_aux.img", root); link(q, p); }
    CHECK(hv_cowclone_open(bad, root, ECID, &cc, why, sizeof why) != 0 && (strstr(why, "another link") || strstr(why, "original AUX")), "an AUX that is the original pair's file: %s", why);
    CHECK(hv_cowclone_open("clones/clone-002", root, ECID, &cc, why, sizeof why) != 0, "a relative path");
    CHECK(hv_cowclone_open(c2, root, 0, &cc, why, sizeof why) != 0, "no ECID");
    CHECK(hv_cowclone_open(b1, root, ECID, &cc, why, sizeof why) != 0, "a plain clone (no cow files) is not a cow clone: %s", why);

    char cmd[PATH_MAX + 20]; snprintf(cmd, sizeof cmd, "rm -rf %s", root); if (system(cmd)) {}
    printf(g_fail ? "COW-CLONE FAILED\n" : "COW-CLONE OK\n");
    return g_fail != 0;
}
