/* hv_cow_open_fds must refuse a BASE descriptor that is open for writing (master item #42: the original disk is protected by being opened O_RDONLY; nothing checked it).
   Expected values come from the file system (O_ACCMODE of the descriptor we pass, base bytes hashed before/after), not from disk_cow.c output.
   Scope: host (Linux), temporary files. Build: cc -D_GNU_SOURCE tests/test_cow_base_ro.c <disk_cow.c to test> -lpthread (see tools/cow-base-ro-test.sh). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../host/disk_cow.h"

static int g_fail, g_pass;
#define CHECK(c, ...) do { if (c) { g_pass++; printf("PASS "); } else { g_fail++; printf("FAIL "); } printf(__VA_ARGS__); printf("\n"); } while (0)
static uint32_t fnv_file(const char *p) { FILE *f = fopen(p, "rb"); uint32_t h = 2166136261u; int c; if (!f) return 0; while ((c = fgetc(f)) != EOF) { h ^= (uint8_t)c; h *= 16777619u; } fclose(f); return h; }

int main(void) {
    char dir[] = "/tmp/g7cowro-XXXXXX"; if (!mkdtemp(dir)) return 2;
    char base[128], ovl[128], lk[140];
    snprintf(base, sizeof base, "%s/base.img", dir); snprintf(ovl, sizeof ovl, "%s/o.cow", dir); snprintf(lk, sizeof lk, "%s/o.cow.lock", dir);
    FILE *f = fopen(base, "wb"); for (unsigned i = 0; i < 3 * HV_COW_BLOCK + 777; i++) fputc((int)(1 + i % 250), f); fclose(f);
    uint32_t h0 = fnv_file(base);
    CHECK(hv_cow_create(base, ovl, 0, 0) == 0, "overlay created");
    /* writable base descriptor: must be refused, and must not be usable to write the base */
    int bw = open(base, O_RDWR), of = open(ovl, O_RDWR), lf = open(lk, O_RDWR | O_CREAT, 0600);
    HvCow *c = NULL;
    int rc = hv_cow_open_fds(&c, bw, of, lf, 0);   /* takes ownership of all three */
    CHECK(rc != 0 && c == NULL, "base fd opened O_RDWR is refused (rc %d, errno %d)", rc, rc ? errno : 0);
    if (rc == 0 && c) hv_cow_close(c);
    CHECK(fnv_file(base) == h0, "base bytes unchanged after the refused/accepted open");
    /* the normal case still works */
    int br = open(base, O_RDONLY); of = open(ovl, O_RDWR); lf = open(lk, O_RDWR | O_CREAT, 0600);
    c = NULL; rc = hv_cow_open_fds(&c, br, of, lf, 0);
    CHECK(rc == 0 && c, "base fd opened O_RDONLY is accepted");
    if (c) {
        uint8_t buf[100]; memset(buf, 0x5a, sizeof buf);
        CHECK(hv_cow_write(c, 10, buf, sizeof buf) == 0 && hv_cow_flush(c) == 0, "guest write goes to the overlay");
        hv_cow_close(c);
    }
    CHECK(fnv_file(base) == h0, "base bytes still unchanged after a guest write through the overlay");
    unlink(base); unlink(ovl); unlink(lk); rmdir(dir);
    printf("RESULT pass=%d fail=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
