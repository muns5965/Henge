/* host/cow_clone.h + the fd-based copy-on-write disk (host/disk_cow.c) on this machine: what makes a folder a finished COPY-ON-WRITE clone of a verified base clone, the lock ownership that keeps the base unbootable
   while it runs, and a write/reset round trip that leaves the base clone's files byte-identical. Plain Linux, temporary directories only. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <sys/types.h>
#include <sys/wait.h>
#include "cow_make.h"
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


    /* ---- hv_cowclone_make: create and reset from the base clone, without copying the disk ---- */
    {
        char n10[PATH_MAX], f[PATH_MAX]; snprintf(n10, sizeof n10, "%s/clone-020", clones);
        uint32_t bd = fhash(b1, "macos_disk.img"), ba = fhash(b1, "macos_aux.img");
        CHECK(hv_cowclone_make(root, ECID, "clone-020", "clone-001", 0, why, sizeof why) == 0, "create: a new cow clone from clone-001: %s", why);
        snprintf(f, sizeof f, "%s/macos_disk.img", n10); struct stat st; CHECK(stat(f, &st) != 0, "create: NO disk image was copied into the new folder");
        DIR *dd = opendir(n10); int cnt = 0; struct dirent *de; while ((de = readdir(dd))) if (de->d_name[0] != '.') cnt++; closedir(dd);
        CHECK(cnt == 4, "create: exactly four files (%d)", cnt);
        CHECK(hv_cowclone_open(n10, root, ECID, &cc, why, sizeof why) == 0 && !strcmp(cc.base_name, "clone-001"), "create: the new folder opens as a cow clone: %s", why);
        HvDisk d; int bf = dup(cc.base.disk_fd), of = dup(cc.ovl_fd), lf = dup(cc.lock_fd);
        uint8_t buf[32], w[4] = {'Z','Z','Z','Z'};
        CHECK(hv_disk_open_cow_fds(&d, bf, of, lf, 0) == 0 && hv_disk_write(&d, 0, w, 4) == 0 && hv_disk_flush(&d) == 0 && hv_disk_read(&d, 0, buf, 4) == 0 && !memcmp(buf, "ZZZZ", 4), "create: a write lands in the overlay");
        hv_disk_close(&d);
        CHECK(hv_cowclone_make(root, ECID, "clone-020", NULL, 1, why, sizeof why) != 0 && strstr(why, "in use"), "reset: refused while the clone is open (running): %s", why);
        hv_cowclone_close(&cc);
        CHECK(hv_cowclone_make(root, ECID, "clone-020", "clone-001", 0, why, sizeof why) != 0, "create: an existing name is refused: %s", why);
        CHECK(hv_cowclone_make(root, ECID, "clone-021", "clone-021", 0, why, sizeof why) != 0 && hv_cowclone_make(root, ECID, "clone-021", "clone-099", 0, why, sizeof why) != 0, "create: own base / missing base refused: %s", why);
        snprintf(f, sizeof f, "%s/clone-021", clones); CHECK(stat(f, &st) != 0, "create: a failed creation leaves no folder behind");
        wr(n10, "macos_aux.img", "dirtied-aux", 0);
        CHECK(hv_cowclone_make(root, ECID, "clone-020", NULL, 1, why, sizeof why) == 0, "reset: succeeds when stopped: %s", why);
        CHECK(hv_cowclone_open(n10, root, ECID, &cc, why, sizeof why) == 0, "reset: the clone opens again: %s", why);
        struct stat sa; fstat(cc.aux_fd, &sa); struct stat sb2; stat((snprintf(f, sizeof f, "%s/macos_aux.img", b1), f), &sb2);
        CHECK(sa.st_size == sb2.st_size, "reset: the AUX is restored from the base (size %lld)", (long long)sa.st_size);
        bf = dup(cc.base.disk_fd); of = dup(cc.ovl_fd); lf = dup(cc.lock_fd);
        CHECK(hv_disk_open_cow_fds(&d, bf, of, lf, 0) == 0 && hv_disk_read(&d, 0, buf, 4) == 0 && !memcmp(buf, "BASE", 4), "reset: the disk reads as the base again"); hv_disk_close(&d);
        hv_cowclone_close(&cc);
        /* an interrupted reset leaves an in-progress marker: the clone cannot run, and reset can be repeated */
        FILE *m = fopen((snprintf(f, sizeof f, "%s/cow_state.txt", n10), f), "w"); fputs("state=cow_reset_in_progress\nbase=clone-001\nbase_disk_bytes=1048576\naux_bytes=1\necid_tag=", m); fputs(tag, m); fputs("\n", m); fclose(m);
        CHECK(hv_cowclone_open(n10, root, ECID, &cc, why, sizeof why) != 0 && strstr(why, "cow_clone_complete"), "interrupted reset: running it is refused: %s", why);
        CHECK(hv_cowclone_make(root, ECID, "clone-020", NULL, 1, why, sizeof why) == 0 && hv_cowclone_open(n10, root, ECID, &cc, why, sizeof why) == 0, "interrupted reset: reset again repairs it: %s", why);
        hv_cowclone_close(&cc);
        CHECK(fhash(b1, "macos_disk.img") == bd && fhash(b1, "macos_aux.img") == ba, "create/reset never changed the base clone's disk or AUX");
        CHECK(hv_cowclone_make(root, ECID, "clone-001", NULL, 1, why, sizeof why) != 0, "reset: a plain clone is not a cow clone: %s", why);
    }


    /* ---- the ORIGINAL install pair as the base ("base=original"): no intermediate full copy ---- */
    {
        char r2[PATH_MAX], cl2[PATH_MAX], n1[PATH_MAX], f[PATH_MAX], t[400]; HvCowClone oc; char ow[300];
        snprintf(r2, sizeof r2, "/tmp/cowclone-orig-%d", (int)getpid()); mkdir(r2, 0700);
        snprintf(cl2, sizeof cl2, "%s/clones", r2); mkdir(cl2, 0700);
        wr(r2, "macos_disk.img", "ORIGINAL-0123456789", 1 << 20); wr(r2, "macos_aux.img", "orig-aux", 0); wr(r2, "vm_ecid.txt", "ecid=0x12345678901\n", 0);
        snprintf(n1, sizeof n1, "%s/clone-001", cl2);
        CHECK(hv_cowclone_make(r2, ECID, "clone-001", "original", 0, ow, sizeof ow) != 0 && strstr(ow, "original install pair"), "original base: an unfinished install pair (no g7_state.txt) is refused: %s", ow);
        snprintf(f, sizeof f, "%s/clone-001", cl2); struct stat st0; CHECK(stat(f, &st0) != 0, "original base: the refused creation leaves no folder");
        snprintf(t, sizeof t, "state=in_progress\necid_tag=%s\n", tag); wr(r2, "g7_state.txt", t, 0);
        CHECK(hv_cowclone_make(r2, ECID, "clone-001", "original", 0, ow, sizeof ow) != 0, "original base: state=in_progress is refused: %s", ow);
        snprintf(t, sizeof t, "state=done\necid_tag=0000000000000000\n"); wr(r2, "g7_state.txt", t, 0);
        CHECK(hv_cowclone_make(r2, ECID, "clone-001", "original", 0, ow, sizeof ow) != 0 && strstr(ow, "identity"), "original base: another machine identity is refused: %s", ow);
        snprintf(t, sizeof t, "state=done\necid_tag=%s\n", tag); wr(r2, "g7_state.txt", t, 0);
        uint32_t od = fhash(r2, "macos_disk.img"), oa = fhash(r2, "macos_aux.img");
        CHECK(hv_cowclone_make(r2, ECID, "clone-001", "original", 0, ow, sizeof ow) == 0, "original base: a done pair becomes the base of a new cow clone: %s", ow);
        snprintf(f, sizeof f, "%s/macos_disk.img", n1); struct stat st1; CHECK(stat(f, &st1) != 0, "original base: NO disk image was copied into the new folder");
        CHECK(hv_cowclone_open(n1, r2, ECID, &oc, ow, sizeof ow) == 0 && !strcmp(oc.base_name, "original"), "original base: the cow clone opens with base original: %s", ow);
        HvClone dd2; CHECK(hv_direct_open(r2, ECID, &dd2, ow, sizeof ow) != 0 && strstr(ow, "in use"), "original base: while it runs the original cannot be opened directly: %s", ow);
        HvCowClone oc2; CHECK(hv_cowclone_make(r2, ECID, "clone-002", "original", 0, ow, sizeof ow) != 0, "original base: a second cow clone cannot be made while the first runs (one runner per base): %s", ow);
        HvDisk d; int bf = dup(oc.base.disk_fd), of = dup(oc.ovl_fd), lf = dup(oc.lock_fd); uint8_t buf[32], w[4] = {'Z','Z','Z','Z'};
        CHECK(hv_disk_open_cow_fds(&d, bf, of, lf, 0) == 0 && hv_disk_read(&d, 0, buf, 8) == 0 && !memcmp(buf, "ORIGINAL", 8), "original base: the disk reads the original's content");
        CHECK(hv_disk_write(&d, 0, w, 4) == 0 && hv_disk_flush(&d) == 0 && hv_disk_read(&d, 0, buf, 8) == 0 && !memcmp(buf, "ZZZZINAL", 8), "original base: a guest write lands in the overlay");
        hv_disk_close(&d); hv_cowclone_close(&oc); (void)oc2;
        CHECK(fhash(r2, "macos_disk.img") == od && fhash(r2, "macos_aux.img") == oa, "original base: the original disk and AUX are byte-identical after the write");
        wr(n1, "macos_aux.img", "dirtied-aux", 0);
        CHECK(hv_cowclone_make(r2, ECID, "clone-001", NULL, 1, ow, sizeof ow) == 0 && hv_cowclone_open(n1, r2, ECID, &oc, ow, sizeof ow) == 0, "original base: reset restores AUX and overlay from the original: %s", ow);
        bf = dup(oc.base.disk_fd); of = dup(oc.ovl_fd); lf = dup(oc.lock_fd);
        CHECK(hv_disk_open_cow_fds(&d, bf, of, lf, 0) == 0 && hv_disk_read(&d, 0, buf, 8) == 0 && !memcmp(buf, "ORIGINAL", 8), "original base: after the reset the disk reads as the original again");
        hv_disk_close(&d); hv_cowclone_close(&oc);
        snprintf(t, sizeof t, "state=cow_clone_complete\nbase=original\nbase_disk_bytes=1\naux_bytes=1\necid_tag=%s\n", tag);
        char cx[PATH_MAX]; snprintf(cx, sizeof cx, "%s/clone-005", cl2); mkdir(cx, 0700); wr(cx, "macos_aux.img", "a", 0); wr(cx, "cow_state.txt", t, 0);
        CHECK(hv_cowclone_open(cx, r2, ECID, &oc, ow, sizeof ow) != 0, "original base: a marker with a wrong disk size / missing overlay is refused: %s", ow);
        snprintf(t, sizeof t, "state=done\necid_tag=%s\n", tag); wr(r2, "g7_state.txt", t, 0); wr(r2, "g7_state.txt", "state=done\necid_tag=bad\n", 0);
        CHECK(hv_cowclone_make(r2, ECID, "clone-006", "orig", 0, ow, sizeof ow) != 0 && hv_cowclone_make(r2, ECID, "clone-006", "../original", 0, ow, sizeof ow) != 0, "original base: only the exact word original is accepted as a non-clone base");
    }

    /* ---- the real cow_tool program (COW_TOOL): the same work through its command line, and its refusals ---- */
    {
        const char *tool = getenv("COW_TOOL");
        CHECK(tool != NULL, "COW_TOOL is set (the test runs the real program)");
        if (tool) {
            char c[PATH_MAX * 3], t30[PATH_MAX]; snprintf(t30, sizeof t30, "%s/clone-030", clones);
            wr(root, "vm_ecid.txt", "ecid=0x12345678901\n", 0);
            snprintf(c, sizeof c, "%s --make clone-030 --base clone-001 --ecid-dir %s > /dev/null", tool, root);
            int rc = system(c); CHECK(rc == 0 && hv_cowclone_open(t30, root, ECID, &cc, why, sizeof why) == 0, "cow_tool --make: exit 0 and the folder opens as a cow clone: %s", why); hv_cowclone_close(&cc);
            snprintf(c, sizeof c, "%s --make clone-030 --base clone-001 --ecid-dir %s > /dev/null 2>&1", tool, root); CHECK(system(c) != 0, "cow_tool --make: an existing name fails");
            snprintf(c, sizeof c, "%s --reset clone-030 --ecid-dir %s > /dev/null", tool, root); CHECK(system(c) == 0, "cow_tool --reset: exit 0");
            snprintf(c, sizeof c, "%s --reset clone-001 --ecid-dir %s > /dev/null 2>&1", tool, root); CHECK(system(c) != 0, "cow_tool --reset: a plain clone fails");
            snprintf(c, sizeof c, "%s --make clone-031 --ecid-dir %s > /dev/null 2>&1", tool, root); rc = system(c); CHECK(WIFEXITED(rc) && WEXITSTATUS(rc) == 2, "cow_tool: --make without --base is a usage error (exit 2)");
            snprintf(c, sizeof c, "%s --disk x --ecid-dir %s > /dev/null 2>&1", tool, root); rc = system(c); CHECK(WIFEXITED(rc) && WEXITSTATUS(rc) == 2, "cow_tool: an unknown option is refused (exit 2)");
            snprintf(c, sizeof c, "%s --make clone-031 --base clone-001 --ecid-dir %s/../x > /dev/null 2>&1", tool, root); CHECK(system(c) != 0, "cow_tool: an ecid-dir that is not the plain path fails");
            CHECK(fhash(b1, "macos_disk.img") == base_h0 && fhash(b1, "macos_aux.img") == aux_h0, "cow_tool never changed the base clone's disk or AUX");
        }
    }

    char cmd[PATH_MAX + 20]; snprintf(cmd, sizeof cmd, "rm -rf %s", root); if (system(cmd)) {}
    printf(g_fail ? "COW-CLONE FAILED\n" : "COW-CLONE OK\n");
    return g_fail != 0;
}
