#ifndef HENGEVM_COW_CLONE_H
#define HENGEVM_COW_CLONE_H
/* A COPY-ON-WRITE CLONE: a folder <vm folder>/clones/clone-NNN that holds NO disk image of its own. It holds
     macos_aux.img        the clone's own AUX (an independent ~32 MiB copy, written by the guest)
     macos_disk.cow       the overlay (host/disk_cow.h): only the blocks the guest wrote
     macos_disk.cow.lock  the lifecycle lock of that overlay (host/disk_cow.h)
     cow_state.txt        exactly five lines: state=cow_clone_complete, base=clone-MMM, base_disk_bytes=N, aux_bytes=N, ecid_tag=<tag of THIS ECID>
   and its disk is the disk of ANOTHER, finished clone (the base clone-MMM of the same vm folder), which hv_clone_open verifies exactly as for a normal boot of that clone and opens READ-ONLY. Opening the base
   through hv_clone_open also locks the base's folder, so while this clone runs the base cannot be booted (or be the base of a second runner): one runner per base at a time. The files that passed are kept open and
   handed to the machine as descriptors (no path is opened twice). Header-only like clone_dir.h, so tests/test_cow_clone.c runs the same code on Linux. */
#include "clone_dir.h"

typedef struct {
    HvClone base;                                  /* the verified base clone (disk_fd O_RDONLY; its folder lock is held) */
    int dirfd, aux_fd, ovl_fd, lock_fd;
    char aux[48], real[PATH_MAX], base_name[16];
} HvCowClone;

static inline void hv_cowclone_close(HvCowClone *c) {
    hv_clone_close(&c->base);
    if (c->aux_fd >= 0) close(c->aux_fd);
    if (c->ovl_fd >= 0) close(c->ovl_fd);
    if (c->lock_fd >= 0) close(c->lock_fd);
    if (c->dirfd >= 0) close(c->dirfd);
    c->aux_fd = c->ovl_fd = c->lock_fd = c->dirfd = -1;
}

static inline int hv_cc_clone_name_ok(const char *n) {   /* "clone-NNN" */
    return strlen(n) == 9 && !strncmp(n, "clone-", 6) && isdigit((unsigned char)n[6]) && isdigit((unsigned char)n[7]) && isdigit((unsigned char)n[8]);
}

/* The base of a COW clone: another finished clone ("clone-NNN"), or the restored ORIGINAL install pair of the VM folder itself ("original": macos_disk.img / macos_aux.img, opened through
   hv_direct_open: g7_state.txt must say state=done with this ECID's tag, both files plain single-link files, both locked while the COW clone runs, the disk opened read-only). With the
   original as base no intermediate full copy exists; the cost is that the original must stay unchanged while any COW clone depends on it (the app refuses to boot or isolate it then). */
static inline int hv_cc_base_name_ok(const char *n) { return hv_cc_clone_name_ok(n) || !strcmp(n, "original"); }

/* 0 and a filled HvCowClone (every descriptor open; hv_cowclone_close), or -1 with a reason (nothing left open). */
static inline int hv_cowclone_open(const char *dir, const char *ecid_dir, uint64_t ecid, HvCowClone *c, char *why, size_t wcap) {
#define BAD(...) do { snprintf(why, wcap, __VA_ARGS__); hv_cowclone_close(c); return -1; } while (0)
    memset(&c->base, 0, sizeof c->base); c->base.dirfd = c->base.disk_fd = c->base.aux_fd = -1;
    c->dirfd = c->aux_fd = c->ovl_fd = c->lock_fd = -1;
    char real[PATH_MAX], ereal[PATH_MAX], tag[17];
    if (ecid == 0) BAD("no machine identity (ECID) to tie the clone to");
    hv_clone_ecid_tag(ecid, tag);
    if (!dir || dir[0] != '/') BAD("--cow-clone-dir must be an absolute path");
    if (!ecid_dir || ecid_dir[0] != '/' || !realpath(ecid_dir, ereal) || strcmp(ereal, ecid_dir)) BAD("--ecid-dir is not a plain absolute path");
    if (!realpath(dir, real) || strcmp(real, dir)) BAD("--cow-clone-dir is not a plain path (a link or a relative part)");
    size_t el = strlen(ereal);
    if (strncmp(real, ereal, el) || strncmp(real + el, "/clones/", 8) || strlen(real) != el + 8 + 9 || !hv_cc_clone_name_ok(real + el + 8)) BAD("the folder is not <vm folder>/clones/clone-NNN of the folder that holds the machine identity");
    snprintf(c->real, sizeof c->real, "%s", real);
    c->dirfd = open(real, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (c->dirfd < 0) BAD("cannot open the clone folder: %s", strerror(errno));
    if (flock(c->dirfd, LOCK_EX | LOCK_NB) != 0) BAD("the clone is in use by another runner (or cannot be locked)");
    int d2 = dup(c->dirfd); DIR *dd = d2 >= 0 ? fdopendir(d2) : NULL;
    if (!dd) { if (d2 >= 0) close(d2); BAD("cannot list the clone folder"); }
    struct dirent *de;
    while ((de = readdir(dd))) {
        const char *n = de->d_name;
        if (!strcmp(n, ".") || !strcmp(n, "..") || !strcmp(n, "macos_aux.img") || !strcmp(n, "macos_disk.cow") || !strcmp(n, "macos_disk.cow.lock") || !strcmp(n, "cow_state.txt")) continue;
        closedir(dd); BAD("the folder holds a file that does not belong to a copy-on-write clone");
    }
    closedir(dd);
    struct stat sa, so, sv, sl, ss;
    c->aux_fd = openat(c->dirfd, "macos_aux.img", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    c->ovl_fd = openat(c->dirfd, "macos_disk.cow", O_RDWR | O_NOFOLLOW | O_CLOEXEC);
    if (c->aux_fd < 0 || c->ovl_fd < 0) BAD("macos_aux.img or macos_disk.cow is missing or is a link");
    c->lock_fd = openat(c->dirfd, "macos_disk.cow.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (c->lock_fd < 0) BAD("the overlay's lock file cannot be opened: %s", strerror(errno));
    if (fstat(c->aux_fd, &sa) || !S_ISREG(sa.st_mode) || sa.st_nlink != 1) BAD("macos_aux.img is not a plain file or has another link");
    if (fstat(c->ovl_fd, &so) || !S_ISREG(so.st_mode) || so.st_nlink != 1) BAD("macos_disk.cow is not a plain file or has another link");
    if (fstat(c->lock_fd, &sl) || !S_ISREG(sl.st_mode) || sl.st_nlink != 1) BAD("macos_disk.cow.lock is not a plain file or has another link");
    char op[PATH_MAX + 32]; struct stat sx;
    snprintf(op, sizeof op, "%s/macos_aux.img", ereal); if (stat(op, &sx) == 0 && sx.st_dev == sa.st_dev && sx.st_ino == sa.st_ino) BAD("the clone's AUX is the original AUX");
    snprintf(op, sizeof op, "%s/macos_disk.img", ereal); if (stat(op, &sx) == 0 && sx.st_dev == so.st_dev && sx.st_ino == so.st_ino) BAD("the overlay is the original disk");
    char st[1200], val[96]; unsigned long long num;
    int fs = openat(c->dirfd, "cow_state.txt", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fs < 0 || fstat(fs, &ss) || !S_ISREG(ss.st_mode) || hv_cd_read_all(fs, st, sizeof st) < 0) { if (fs >= 0) close(fs); BAD("cow_state.txt is missing, not a plain file or unreadable"); }
    close(fs);
    int nl = 0; for (const char *q = st; *q; q++) if (*q == '\n') nl++;
    if (nl != 5 || st[strlen(st) - 1] != '\n') BAD("cow_state.txt does not have the expected five lines");
    static const char *keys[5] = {"state", "base", "base_disk_bytes", "aux_bytes", "ecid_tag"};
    const char *p = st; unsigned long long base_bytes = 0;
    for (int i = 0; i < 5; i++) {
        size_t kl = strlen(keys[i]), ll = strcspn(p, "\n");
        if (strncmp(p, keys[i], kl) || p[kl] != '=' || ll - kl - 1 >= sizeof val) BAD("cow_state.txt line %d is not %s=", i + 1, keys[i]);
        memcpy(val, p + kl + 1, ll - kl - 1); val[ll - kl - 1] = 0;
        if (i == 0 && strcmp(val, "cow_clone_complete")) BAD("cow_state.txt does not say cow_clone_complete");
        if (i == 1) { if (!hv_cc_base_name_ok(val)) BAD("cow_state.txt names a base that is not clone-NNN or original"); snprintf(c->base_name, sizeof c->base_name, "%s", val); if (!strcmp(real + el + 8, val)) BAD("a clone cannot be its own base"); }
        if (i == 2) { if (!hv_cd_u64(val, &base_bytes)) BAD("cow_state.txt base_disk_bytes is not a number"); }
        if (i == 3 && (!hv_cd_u64(val, &num) || num != (unsigned long long)sa.st_size)) BAD("cow_state.txt aux_bytes does not match macos_aux.img");
        if (i == 4 && strcmp(val, tag)) BAD("the clone belongs to another machine identity (ECID tag differs)");
        p += ll + 1;
    }
    /* the base: a finished, verified clone of the same folder and ECID, opened and locked exactly like a normal clone boot */
    char bdir[PATH_MAX + 32], bwhy[200];
    snprintf(bdir, sizeof bdir, "%s/clones/%s", ereal, c->base_name);
    if (!strcmp(c->base_name, "original")) { if (hv_direct_open(ereal, ecid, &c->base, bwhy, sizeof bwhy) != 0) BAD("the original install pair was refused as base: %s", bwhy); }
    else if (hv_clone_open(bdir, ereal, ecid, &c->base, bwhy, sizeof bwhy) != 0) BAD("the base %s was refused: %s", c->base_name, bwhy);
    if (fstat(c->base.disk_fd, &sv) || (unsigned long long)sv.st_size != base_bytes) BAD("the base disk size does not match cow_state.txt (%llu vs %llu)", (unsigned long long)sv.st_size, base_bytes);
    snprintf(c->aux, sizeof c->aux, "/proc/self/fd/%d", c->aux_fd);
    return 0;
#undef BAD
}
#endif
