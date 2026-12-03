#ifndef HENGEVM_COW_MAKE_H
#define HENGEVM_COW_MAKE_H
/* Creating and resetting a COW clone folder (host/cow_clone.h describes the folder). This header is used ONLY by host/cow_tool.c (its own small program, libg7cowtool.so) and by tests: the clone-boot runner
   (host/ui_runner_vm_clone.c) never includes it, because its static safety check promises that binary creates, renames and removes no file. */
#include "cow_clone.h"
#include "disk_cow.h"

/* ---- creating and resetting a COW clone (the runner's --cow-create-dir / --cow-reset-dir modes; Java only starts the runner and shows the result, it never writes this format) ----
   create: clones/<name> must not exist. The base is opened by hv_clone_open (verified, folder locked: a running base is refused). Order: mkdir, lock, AUX copy to macos_aux.img.new -> fsync -> rename,
           hv_cow_create (empty overlay), cow_state.txt LAST (written .new, fsync, rename, fsync folder). Any failure removes everything this call made (and the folder): nothing half-made stays.
   reset:  the folder is locked first (a running clone is refused). cow_state.txt is replaced by state=cow_reset_in_progress (the clone cannot be opened from now on), the AUX is restored from the base's
           AUX, the overlay is recreated empty (force), and only then the marker says cow_clone_complete again. An interruption leaves the in-progress marker: run is refused, reset can simply be run again.
   Both reads the base's AUX, which is the base clone's own file; the base is never written. */
static inline int hv_cc_fsync_dir(int dfd) { return fsync(dfd); }
static inline int hv_cc_write_marker(int dfd, const char *state, const char *base, uint64_t base_bytes, uint64_t aux_bytes, const char *tag) {
    char t[400]; int n = snprintf(t, sizeof t, "state=%s\nbase=%s\nbase_disk_bytes=%llu\naux_bytes=%llu\necid_tag=%s\n", state, base, (unsigned long long)base_bytes, (unsigned long long)aux_bytes, tag);
    unlinkat(dfd, "cow_state.txt.new", 0);
    int fd = openat(dfd, "cow_state.txt.new", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    int ok = write(fd, t, (size_t)n) == n && fsync(fd) == 0;
    if (close(fd) != 0) ok = 0;
    if (!ok || renameat(dfd, "cow_state.txt.new", dfd, "cow_state.txt") != 0) { unlinkat(dfd, "cow_state.txt.new", 0); return -1; }
    return hv_cc_fsync_dir(dfd) == 0 ? 0 : -1;
}
static inline int hv_cc_copy_aux(int dfd, int in_fd, uint64_t *out_bytes) {
    struct stat si; if (fstat(in_fd, &si) || !S_ISREG(si.st_mode) || si.st_size <= 0) return -1;
    unlinkat(dfd, "macos_aux.img.new", 0);
    int o = openat(dfd, "macos_aux.img.new", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (o < 0) return -1;
    static char buf[1 << 16]; off_t pos = 0; int ok = 1;
    while (pos < si.st_size) {
        size_t want = sizeof buf; if ((off_t)want > si.st_size - pos) want = (size_t)(si.st_size - pos);
        ssize_t r = pread(in_fd, buf, want, pos);
        if (r <= 0 || write(o, buf, (size_t)r) != r) { ok = 0; break; }
        pos += r;
    }
    if (ok && fsync(o) != 0) ok = 0;
    if (close(o) != 0) ok = 0;
    if (!ok || renameat(dfd, "macos_aux.img.new", dfd, "macos_aux.img") != 0) { unlinkat(dfd, "macos_aux.img.new", 0); return -1; }
    *out_bytes = (uint64_t)si.st_size;
    return 0;
}
/* name: "clone-NNN" of the clone to make or reset; base: the base's name for create, ignored (read from the marker) for reset. 0 or -1 with a reason. */
static inline int hv_cowclone_make(const char *ecid_dir, uint64_t ecid, const char *name, const char *base, int reset, char *why, size_t wcap) {
    char ereal[PATH_MAX], tag[17], nd[PATH_MAX + 32], bdir[PATH_MAX + 32], bname[16] = "", mst[400] = "";
    HvClone b; b.dirfd = b.disk_fd = b.aux_fd = -1; int dfd = -1, made = 0, rc = -1;
#define BAD(...) do { snprintf(why, wcap, __VA_ARGS__); goto out; } while (0)
    if (ecid == 0) BAD("no machine identity (ECID)");
    hv_clone_ecid_tag(ecid, tag);
    if (!ecid_dir || ecid_dir[0] != '/' || !realpath(ecid_dir, ereal) || strcmp(ereal, ecid_dir)) BAD("--ecid-dir is not a plain absolute path");
    if (!name || !hv_cc_clone_name_ok(name)) BAD("the clone name is not clone-NNN");
    snprintf(nd, sizeof nd, "%s/clones/%s", ereal, name);
    if (!reset) {
        if (!base || !hv_cc_base_name_ok(base) || !strcmp(base, name)) BAD("the base is neither a different clone-NNN nor original");
        snprintf(bname, sizeof bname, "%s", base);
        if (mkdir(nd, 0700) != 0) BAD("cannot create %s: %s", name, strerror(errno));
        made = 1;
    }
    dfd = open(nd, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dfd < 0) BAD("cannot open %s: %s", name, strerror(errno));
    if (flock(dfd, LOCK_EX | LOCK_NB) != 0) BAD("%s is in use (running or being changed)", name);
    uint64_t base_bytes = 0, aux_bytes = 0;
    if (reset) {
        int mf = openat(dfd, "cow_state.txt", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (mf < 0 || hv_cd_read_all(mf, mst, sizeof mst) < 0) { if (mf >= 0) close(mf); BAD("%s has no readable cow_state.txt: it is not a COW clone", name); }
        close(mf);
        char st[64], et[32];
        if (!hv_cd_line(mst, "state", st, sizeof st) || (strcmp(st, "cow_clone_complete") && strcmp(st, "cow_reset_in_progress"))) BAD("%s is not a COW clone (or an unfinished creation)", name);
        if (!hv_cd_line(mst, "base", bname, sizeof bname) || !hv_cc_base_name_ok(bname) || !strcmp(bname, name)) BAD("cow_state.txt names no valid base");
        if (!hv_cd_line(mst, "ecid_tag", et, sizeof et) || strcmp(et, tag)) BAD("%s belongs to another machine identity", name);
    }
    snprintf(bdir, sizeof bdir, "%s/clones/%s", ereal, bname);
    char bwhy[200];
    if (!strcmp(bname, "original")) { if (hv_direct_open(ereal, ecid, &b, bwhy, sizeof bwhy) != 0) BAD("the original install pair was refused as base: %s", bwhy); }
    else if (hv_clone_open(bdir, ereal, ecid, &b, bwhy, sizeof bwhy) != 0) BAD("the base %s was refused: %s", bname, bwhy);
    struct stat sb; if (fstat(b.disk_fd, &sb) || !S_ISREG(sb.st_mode) || sb.st_size <= 0) BAD("the base disk is not usable");
    base_bytes = (uint64_t)sb.st_size;
    if (reset && hv_cc_write_marker(dfd, "cow_reset_in_progress", bname, base_bytes, 0, tag) != 0) BAD("cannot write the in-progress marker");
    if (hv_cc_copy_aux(dfd, b.aux_fd, &aux_bytes) != 0) BAD("the AUX could not be copied from the base");
    char bp[48], op[PATH_MAX + 32]; snprintf(bp, sizeof bp, "/proc/self/fd/%d", b.disk_fd); snprintf(op, sizeof op, "%s/macos_disk.cow", nd);
    int cr = hv_cow_create(bp, op, 0, reset ? 1 : 0);
    if (cr != 0) BAD("the empty overlay could not be made (%s)", cr < 0 ? strerror(errno) : "folder sync failed");
    if (hv_cc_write_marker(dfd, "cow_clone_complete", bname, base_bytes, aux_bytes, tag) != 0) BAD("cannot write cow_state.txt");
    rc = 0;
out:
    if (rc != 0 && made && dfd >= 0) {   /* create failed: remove only what this call made */
        static const char *mine[] = {"cow_state.txt", "cow_state.txt.new", "macos_aux.img", "macos_aux.img.new", "macos_disk.cow", "macos_disk.cow.new", "macos_disk.cow.lock"};
        for (size_t i = 0; i < sizeof mine / sizeof *mine; i++) unlinkat(dfd, mine[i], 0);
        rmdir(nd);
    }
    hv_clone_close(&b);
    if (dfd >= 0) close(dfd);
    return rc;
#undef BAD
}
#endif
