/* host/disk_cow.c through the HvDisk API: base protection, partial blocks, zero vs unwritten, persistence across flush, stale base, concurrency, sparse use. Linux, temporary files. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../core/machine.h"
#include "../host/disk.h"
#include "../host/disk_cow.h"

int hv_knob[HV_K_COUNT];
static int g_fail;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

#define BASE_SIZE ((uint64_t)(3 * HV_COW_BLOCK + 12345))   /* last block is short on purpose */
static uint8_t base_byte(uint64_t i) { return (uint8_t)(1 + (i * 131u + (i >> 8)) % 250u); }   /* never 0 */

static uint32_t fnv(const uint8_t *p, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; } return h; }
static uint32_t file_hash(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return 0; uint32_t h = 2166136261u; int ch;
    while ((ch = fgetc(f)) != EOF) { h ^= (uint8_t)ch; h *= 16777619u; } fclose(f); return h;
}
static void make_base(const char *path, uint64_t size, uint64_t hidden) {
    FILE *f = fopen(path, "wb");
    for (uint64_t i = 0; i < size + hidden; i++) fputc(i < hidden ? 0xEE : base_byte(i - hidden), f);
    fclose(f);
}

typedef struct { HvDisk *d; int id; uint8_t *model; } Job;
static void *worker(void *a) {
    Job *j = a;
    /* each thread owns every 4th 16-byte lane of the whole disk, so threads share blocks but never bytes */
    unsigned s = 1234u + (unsigned)j->id;
    for (int k = 0; k < 4000; k++) {
        s = s * 1103515245u + 12345u;
        uint64_t lane = ((uint64_t)(s >> 4) % (BASE_SIZE / 16)) / 4 * 4 + (uint64_t)j->id;
        if ((lane + 1) * 16 > BASE_SIZE) continue;
        uint8_t b[16]; memset(b, 0x40 + j->id * 16 + (k & 15), sizeof b);
        if (hv_disk_write(j->d, lane * 16, b, 16) != 0) { g_fail++; return NULL; }
        memcpy(j->model + lane * 16, b, 16);
        if ((k % 500) == 0) hv_disk_flush(j->d);
    }
    return NULL;
}

int main(void) {
    char dir[] = "/tmp/hvcow-XXXXXX";
    if (!mkdtemp(dir)) return 2;
    char base[200], ov[200], out[200];
    snprintf(base, sizeof base, "%s/base.img", dir); snprintf(ov, sizeof ov, "%s/ov.cow", dir); snprintf(out, sizeof out, "%s/ov2.cow", dir);
    make_base(base, BASE_SIZE, 0);
    uint32_t base_h = file_hash(base);
    uint8_t *model = malloc(BASE_SIZE), *got = malloc(BASE_SIZE);
    for (uint64_t i = 0; i < BASE_SIZE; i++) model[i] = base_byte(i);

    CHECK(hv_cow_create(base, ov, 0, 0) == 0, "create an empty overlay");
    CHECK(hv_cow_create(base, ov, 0, 0) == -1 && errno == EEXIST, "create refuses to replace an existing overlay (EEXIST)");
    HvDisk d; CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0 && d.size == BASE_SIZE, "open as an HvDisk, size = base size");
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "fresh overlay reads exactly the base");

    uint8_t w[100]; memset(w, 0x77, sizeof w);
    CHECK(hv_disk_write(&d, 70000, w, sizeof w) == 0, "partial write inside block 1");
    memcpy(model + 70000, w, sizeof w);
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "partial write merged with the base block; neighbours and other blocks unchanged");
    CHECK(file_hash(base) == base_h, "the base file is byte-identical after the write");

    uint8_t *z = calloc(1, HV_COW_BLOCK);
    CHECK(hv_disk_write(&d, 0, z, HV_COW_BLOCK) == 0, "overwrite the whole of block 0 with zeros");
    memset(model, 0, HV_COW_BLOCK);
    CHECK(hv_disk_read(&d, 0, got, HV_COW_BLOCK) == 0 && !memcmp(got, model, HV_COW_BLOCK), "a zeroed block reads zeros (written, not 'unchanged')");
    HvCowInfo ci; hv_cow_info(d.cow, &ci);
    CHECK(ci.blocks_written == 2 && ci.blocks_total == 4, "2 of 4 blocks marked written (block 0 zeroed, block 1 partial)");

    uint8_t x[3000]; memset(x, 0x5A, sizeof x);
    CHECK(hv_disk_write(&d, 2 * HV_COW_BLOCK - 1000, x, sizeof x) == 0, "write straddling blocks 1 and 2");
    memcpy(model + 2 * HV_COW_BLOCK - 1000, x, sizeof x);
    uint8_t y[500]; memset(y, 0x33, sizeof y);
    CHECK(hv_disk_write(&d, BASE_SIZE - sizeof y, y, sizeof y) == 0, "write at the very end (short last block)");
    memcpy(model + BASE_SIZE - sizeof y, y, sizeof y);
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "whole disk matches the model");
    CHECK(hv_disk_write(&d, BASE_SIZE - 10, y, 100) == -1 && hv_disk_read(&d, BASE_SIZE - 10, got, 100) == -1, "access past the end refused (write and read)");
    HvDiskStats s; hv_disk_stats(&d, &s);
    CHECK(s.write_calls == 5 && s.write_refused == 1 && s.write_failed == 0, "write_calls counted through the cow path (5: 4 good + 1 refused)");

    CHECK(hv_disk_flush(&d) == 0, "flush");
    hv_disk_stats(&d, &s); CHECK(s.flush_last == HV_FLUSH_OK, "flush reported ok");
    hv_disk_close(&d);
    CHECK(d.fd == -1 && d.cow == NULL, "close clears the descriptor and the cow pointer");

    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0, "reopen the overlay");
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "everything flushed is there after reopen");
    hv_disk_close(&d);
    /* crash case: a first write into a block the overlay did not own, then close without flush: the bit never reached the file, so the block reads as the base (never a block without its data) */
    { char cr[200]; snprintf(cr, sizeof cr, "%s/crash.cow", dir); uint8_t c9[64]; memset(c9, 0x99, sizeof c9);
      CHECK(hv_cow_create(base, cr, 0, 0) == 0 && hv_disk_open_cow(&d, base, cr, 0) == 0 && hv_disk_write(&d, 2 * HV_COW_BLOCK + 10, c9, sizeof c9) == 0, "crash case: unflushed first write to block 2");
      hv_disk_close(&d);
      CHECK(hv_disk_open_cow(&d, base, cr, 0) == 0 && hv_disk_read(&d, 2 * HV_COW_BLOCK, got, 100) == 0 && got[20] == base_byte(2 * HV_COW_BLOCK + 20), "after the 'crash' the unflushed block reads as the base");
      hv_disk_write(&d, 2 * HV_COW_BLOCK + 10, c9, sizeof c9); hv_disk_flush(&d); hv_disk_close(&d);
      CHECK(hv_disk_open_cow(&d, base, cr, 0) == 0 && hv_disk_read(&d, 2 * HV_COW_BLOCK + 10, got, 64) == 0 && got[0] == 0x99 && got[63] == 0x99, "the same write, flushed, survives a reopen");
      hv_disk_close(&d); }

    /* stale base */
    { FILE *f = fopen(base, "r+b"); fseek(f, 5, SEEK_SET); fputc(0xAB, f); fclose(f); }
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == ESTALE, "a base that was written to since is refused (ESTALE)");
    { FILE *f = fopen(base, "r+b"); fseek(f, 5, SEEK_SET); fputc(base_byte(5), f); fclose(f); }
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == ESTALE, "restoring the byte does not bring it back: mtime moved, still refused");
    CHECK(hv_cow_create(base, ov, 0, 1) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "reset (create force) gives an empty overlay again");
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, (uint8_t[]){0}, 0) && got[5] == base_byte(5) && got[70000] == base_byte(70000), "after the reset the disk is the base again");
    hv_disk_close(&d);

    /* header damage */
    { int fd = open(ov, O_RDWR); uint8_t b = 0xFF; pwrite(fd, &b, 1, 20); close(fd); }
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == EINVAL, "a damaged header is refused (EINVAL)");
    CHECK(hv_disk_open_cow(&d, base, "/nonexistent/ov.cow", 0) == -1, "a missing overlay is refused");

    /* concurrency, over a fresh overlay */
    CHECK(hv_cow_create(base, ov, 0, 1) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "fresh overlay for the thread test");
    for (uint64_t i = 0; i < BASE_SIZE; i++) model[i] = base_byte(i);
    pthread_t th[4]; Job jobs[4];
    for (int i = 0; i < 4; i++) { jobs[i] = (Job){ &d, i, model }; pthread_create(&th[i], NULL, worker, &jobs[i]); }
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "4 writer threads sharing blocks: no lost update (disjoint lanes all present)");
    CHECK(hv_disk_flush(&d) == 0, "flush after the threads");
    hv_disk_close(&d);
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0 && hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "after close and reopen the thread results persisted");
    hv_disk_close(&d);

    /* hidden offset, as the AUX image has */
    char aux[200]; snprintf(aux, sizeof aux, "%s/aux.img", dir);
    make_base(aux, 70000, 16384);
    CHECK(hv_cow_create(aux, out, 16384, 0) == 0 && hv_disk_open_cow(&d, aux, out, 16384) == 0 && d.size == 70000, "offset 16384: visible size excludes the hidden part");
    CHECK(hv_disk_read(&d, 0, got, 100) == 0 && got[0] == base_byte(0) && got[99] == base_byte(99), "offset: first guest byte is the byte after the hidden part");
    CHECK(hv_disk_write(&d, 10, w, 5) == 0 && hv_disk_read(&d, 8, got, 9) == 0 && got[0] == base_byte(8) && got[2] == 0x77 && got[6] == 0x77 && got[7] == base_byte(15), "offset: partial write lands at the right place");
    hv_disk_close(&d);
    CHECK(hv_disk_open_cow(&d, aux, out, 0) == -1 && errno == ESTALE, "opening with a different hidden offset is refused");

    /* sparse use on a big disk */
    char big[200], bov[200]; snprintf(big, sizeof big, "%s/big.img", dir); snprintf(bov, sizeof bov, "%s/big.cow", dir);
    { int fd = open(big, O_CREAT | O_RDWR, 0600); ftruncate(fd, (off_t)1 << 30); close(fd); }   /* 1 GiB hole */
    CHECK(hv_cow_create(big, bov, 0, 0) == 0 && hv_disk_open_cow(&d, big, bov, 0) == 0, "1 GiB base, overlay made");
    uint8_t k[4096]; memset(k, 1, sizeof k);
    for (int i = 0; i < 8; i++) hv_disk_write(&d, (uint64_t)i * (100u << 20), k, sizeof k);
    hv_disk_flush(&d); hv_cow_info(d.cow, &ci);
    CHECK(ci.blocks_written == 8 && ci.overlay_bytes_allocated < (8u << 20), "8 small writes spread over 1 GiB: 8 blocks used, overlay %llu bytes allocated (< 8 MiB)", (unsigned long long)ci.overlay_bytes_allocated);
    struct stat bst; stat(big, &bst);
    CHECK(bst.st_blocks == 0, "and the base stayed a hole");
    hv_disk_close(&d);

    free(model); free(got); free(z);
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}
    printf(g_fail ? "DISK-COW FAILED\n" : "DISK-COW OK\n");
    (void)fnv;
    return g_fail != 0;
}
