#ifndef HENGEVM_G7_BOOTENV_H
#define HENGEVM_G7_BOOTENV_H
/* READ-ONLY boot-environment export of one clone (default OFF: runner option --boot-env-export). Header-only so tests/test_g7_bootenv.c compiles the same code (Linux, no guest, no VM).

   What it does: from the clone's DISK and AUX files (opened O_RDONLY by hv_clone_open; this file only pread()s them, it has no write call, no create, no delete) it prints "g7-bootenv:" lines to the given FILE
   (the runner passes stdout, i.e. the run log, which the launcher already creates as a NEW file with CREATE_NEW; the runner itself must not create files: tools/check-runner-vm-clone-safe.sh):
     run         ROM sha256 + size, whether the clone's ECID tag equals this machine's tag (yes/no; the ECID itself is never printed), file sizes
     gpt         GPT header + one line per partition (type GUID, GUID, name, LBA range) of the DISK (and of the AUX when it carries one)
     apfs-*      for every APFS container found (GPT partitions, plus any 4 KiB-aligned NXSB in the first 64 MiB of the AUX): container UUID, block size, xid, then each volume: name, UUID, role flags, volume group UUID,
                 flags; for volumes that are not System/Data/User/VM: directory listing (names, kind, size) and, for every directory named LocalPolicy, the file names + size + sha256 + "ECID bytes inside: yes/no"
     nvram-*     every CHRP 'nvram' partition in aux guest offsets 0x800000..0xC00000 (the two banks 0xa00000/0xa80000 of the real logs): generation, Adler-32 check, sections, variable name + decoded length + raw length +
                 FNV-1a of the raw value, and the RAW bytes of the used part of each bank's system section as hex (<= 1 MiB of raw bytes in all)
   What it does NOT do: change any byte, mount anything, decrypt anything, read the ECID from anywhere but the caller, or say what boots (it only extracts facts for a comparison: tools/g7-bootenv-compare.py).
   Reading limits: total bytes read <= 512 MiB, <= 20000 B-tree nodes per walk, <= 24000 output lines; a limit that was hit is printed (truncated=...).

   Evidence status of the formats [I = from the public Apple File System Reference / UEFI GPT spec as remembered, NOT checked against a real image of THIS guest; the host tests use synthetic fixtures that were
   written from the same understanding, so they prove the parser matches that understanding, not that a real image parses]. Not handled: non-contiguous checkpoint descriptor areas (the block-0 superblock is used and
   "source=block0" says so), snapshots, sealed volumes' integrity metadata, compressed (decmpfs) or inline-xattr file data, encrypted file data (the stored bytes are hashed, "crypto=nonzero" is printed). */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <sys/stat.h>
#include <unistd.h>
#include "clone_dir.h"   /* hv_cd_sha256 (one-shot SHA-256) */

#define G7BE_MAX_LINES 24000u
#define G7BE_RAW_BUDGET (1u << 20)
#define G7BE_IO_BUDGET (512ull << 20)
#define G7BE_NODE_CAP 20000u
#define G7BE_REC_CAP 150000u
#define G7BE_NAME_POOL (6u << 20)
#define G7BE_DIR_LINES 4000u
#define G7BE_FILE_HASH_MAX (1u << 20)
#define G7BE_AUX_SCAN (64ull << 20)
#define G7BE_NVRAM_LO 0x800000ull
#define G7BE_NVRAM_HI 0xC00000ull
#define G7BE_NVRAM_BANK 0x80000u

typedef struct { int fd; uint64_t base, size; } G7BeDev;   /* base = hidden bytes at the start of the file (aux: 16384); size = bytes the guest sees */
typedef struct { char part[24]; unsigned idx; char uuid[37], group[37], name[64]; uint16_t role; } G7BeVs;   /* one APFS volume of a container (for the cross-checks at the end) */
typedef struct { char part[24]; unsigned vol; char dir[40], hash[100]; uint64_t logical; char loc[24]; } G7BeImg;   /* a BaseSystem image found under /<UUID>/boot/<hash>/ in ANY volume */
typedef struct { char part[24]; char path[200], target[140]; } G7BeLnk;   /* a symlink with "Recovery" in its path (e.g. iSCPreboot SystemRecovery) */
typedef struct { char part[24]; unsigned vol; char dir[40]; unsigned nboot, lp_files; char hash[4][100]; int dmg[4]; uint64_t dmgsize[4]; } G7BePb;   /* one Preboot /<UUID> directory: its boot/<hash> directories and whether each has arm64eBaseSystem.dmg */
#define G7BE_NVC 6
typedef struct {
    FILE *out; unsigned lines; int line_cap_hit; uint64_t io_bytes; int io_cap_hit; uint64_t raw_emitted; uint64_t ecid;
    unsigned nodes; int walk_trunc; unsigned bad_cksum, read_fail; int no_raw; unsigned data_lines;
    char pguid[32][37], ptype[32][37]; int npg;   /* disk GPT partitions in GPT notation (for the boot-volume cross-check) */   /* no_raw: do not print the raw NVRAM bytes (the automatic before/after capture) */
    G7BeVs vs[32]; int nvs; G7BePb pb[16]; int npb; G7BeImg img[16]; int nimg; G7BeLnk lnk[16]; int nlnk;
    char bv[200]; size_t bv_len; int bv_set, bv_distinct;   /* the boot-volume NVRAM value (first seen) and whether another bank holds a different one */
    int nvc_banks; uint32_t nvc_gen[8]; int nvc_len[8][G7BE_NVC]; char nvc_sec[8][G7BE_NVC][8];   /* Recovery-selection variables per NVRAM bank: length (-1 absent) and section */
} G7BeCtx;
typedef struct {
    FILE *out; int disk_fd, aux_fd; uint64_t aux_hidden; const char *clone_name; const char *rom_path; uint64_t ecid; const char *ecid_tag; int ecid_tag_ok; int no_raw;
} G7BeIn;

static inline uint16_t g7be_u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static inline uint32_t g7be_u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint64_t g7be_u64(const uint8_t *p) { return (uint64_t)g7be_u32(p) | (uint64_t)g7be_u32(p + 4) << 32; }

static void g7be_emit(G7BeCtx *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void g7be_emit(G7BeCtx *c, const char *fmt, ...) {
    if (c->lines >= G7BE_MAX_LINES) { c->line_cap_hit = 1; return; }
    c->lines++;
    fputs("g7-bootenv: ", c->out);
    va_list ap; va_start(ap, fmt); vfprintf(c->out, fmt, ap); va_end(ap);
    fputc('\n', c->out);
}
/* a quoted value: \" \\ and every byte outside 0x20..0x7E as \xNN (so a name never breaks the key=value line format) */
static void g7be_q(char *d, size_t cap, const uint8_t *s, size_t n) {
    size_t k = 0;
    if (cap < 3) { if (cap) d[0] = 0; return; }
    d[k++] = '"';
    for (size_t i = 0; i < n; i++) {
        uint8_t ch = s[i]; size_t need = (ch == '"' || ch == '\\') ? 2 : (ch < 0x20 || ch >= 0x7F) ? 4 : 1;
        if (k + need + 2 > cap) break;
        if (need == 1) d[k++] = (char)ch; else if (need == 2) { d[k++] = '\\'; d[k++] = (char)ch; } else k += (size_t)snprintf(d + k, cap - k, "\\x%02x", ch);
    }
    d[k++] = '"'; d[k] = 0;
}
static void g7be_hex(char *d, const uint8_t *s, size_t n) { for (size_t i = 0; i < n; i++) sprintf(d + 2 * i, "%02x", s[i]); d[2 * n] = 0; }
static void g7be_sha_hex(const uint8_t *p, size_t n, char out[65]) { uint8_t h[32]; hv_cd_sha256(p, n, h); g7be_hex(out, h, 32); }
/* incremental SHA-256 (hv_cd_sha256 is one-shot over a contiguous buffer): used to hash a whole file of the volume piece by piece without holding it in memory */
typedef struct { uint32_t h[8]; uint8_t b[64]; size_t nb; uint64_t len; } G7BeSha;
static const uint32_t g7be_sha_k[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
static void g7be_sha_init(G7BeSha *s) { static const uint32_t iv[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}; memcpy(s->h, iv, sizeof iv); s->nb = 0; s->len = 0; }
static void g7be_sha_block(G7BeSha *s, const uint8_t *p) {
    uint32_t w[64], a, bb, c, d, e, f, g, hh; size_t i;
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 | (uint32_t)p[4*i+2] << 8 | p[4*i+3];
    for (i = 16; i < 64; i++) { uint32_t s0 = hv_cd_ror(w[i-15],7) ^ hv_cd_ror(w[i-15],18) ^ (w[i-15] >> 3), s1 = hv_cd_ror(w[i-2],17) ^ hv_cd_ror(w[i-2],19) ^ (w[i-2] >> 10); w[i] = w[i-16] + s0 + w[i-7] + s1; }
    a = s->h[0]; bb = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; hh = s->h[7];
    for (i = 0; i < 64; i++) {
        uint32_t t1 = hh + (hv_cd_ror(e,6) ^ hv_cd_ror(e,11) ^ hv_cd_ror(e,25)) + ((e & f) ^ (~e & g)) + g7be_sha_k[i] + w[i];
        uint32_t t2 = (hv_cd_ror(a,2) ^ hv_cd_ror(a,13) ^ hv_cd_ror(a,22)) + ((a & bb) ^ (a & c) ^ (bb & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += bb; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += hh;
}
static void g7be_sha_add(G7BeSha *s, const uint8_t *p, size_t n) {
    s->len += n;
    while (n) { size_t t = 64 - s->nb < n ? 64 - s->nb : n; memcpy(s->b + s->nb, p, t); s->nb += t; p += t; n -= t; if (s->nb == 64) { g7be_sha_block(s, s->b); s->nb = 0; } }
}
static void g7be_sha_done(G7BeSha *s, char out[65]) {
    uint64_t bits = s->len * 8; uint8_t pad[72]; size_t pl = (s->nb < 56 ? 56 : 120) - s->nb; memset(pad, 0, sizeof pad); pad[0] = 0x80;
    for (int i = 0; i < 8; i++) pad[pl + (size_t)i] = (uint8_t)(bits >> (56 - 8 * i));
    g7be_sha_add(s, pad, pl + 8);
    uint8_t d[32]; for (int i = 0; i < 8; i++) { d[4*i] = (uint8_t)(s->h[i] >> 24); d[4*i+1] = (uint8_t)(s->h[i] >> 16); d[4*i+2] = (uint8_t)(s->h[i] >> 8); d[4*i+3] = (uint8_t)s->h[i]; }
    g7be_hex(out, d, 32);
}
static void g7be_uuid(const uint8_t u[16], char o[37]) {   /* APFS: the bytes in order */
    snprintf(o, 37, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
}
static void g7be_guid(const uint8_t g[16], char o[37]) {   /* GPT: first three fields little-endian */
    snprintf(o, 37, "%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X", g7be_u32(g), g7be_u16(g + 4), g7be_u16(g + 6), g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}
/* boot-volume in NVRAM is "type:partition:volume-group" with each GUID printed in RAW BYTE ORDER; GPT tools print the first three fields byte-swapped (4/2/2 bytes). Convert one to the other (the operation is its own inverse). Returns 0 and fills o[37] when s is a well-formed GUID, else 1. */
static int g7be_guid_swap(const char *s, char o[37]) {
    static const int pos[16] = {0, 2, 4, 6, 9, 11, 14, 16, 19, 21, 24, 26, 28, 30, 32, 34};
    int hy[4] = {8, 13, 18, 23};
    for (int i = 0; i < 36; i++) { char ch = s[i]; int isd = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'); if (i == hy[0] || i == hy[1] || i == hy[2] || i == hy[3]) { if (ch != '-') return 1; } else if (!isd) return 1; }
    char b[16][2]; for (int i = 0; i < 16; i++) { b[i][0] = (char)toupper((unsigned char)s[pos[i]]); b[i][1] = (char)toupper((unsigned char)s[pos[i] + 1]); }
    static const int sw[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    char t[33]; for (int i = 0; i < 16; i++) { t[2 * i] = b[sw[i]][0]; t[2 * i + 1] = b[sw[i]][1]; } t[32] = 0;
    snprintf(o, 37, "%.8s-%.4s-%.4s-%.4s-%.12s", t, t + 8, t + 12, t + 16, t + 20);
    return 0;
}
static uint32_t g7be_crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}
static uint64_t g7be_fletcher64(const uint8_t *b, size_t n) {   /* APFS object checksum: over bytes 8..n as LE u32 words; [I] */
    const uint64_t M = 0xFFFFFFFFull; uint64_t s1 = 0, s2 = 0;
    for (size_t i = 8; i + 4 <= n; i += 4) { s1 = (s1 + g7be_u32(b + i)) % M; s2 = (s2 + s1) % M; }
    uint64_t c1 = M - ((s1 + s2) % M), c2 = M - ((s1 + c1) % M);
    return c2 << 32 | c1;
}
static int g7be_cksum_ok(const uint8_t *b, size_t n) { return g7be_u64(b) == g7be_fletcher64(b, n); }

static int g7be_rd(G7BeCtx *c, const G7BeDev *d, uint64_t off, void *buf, size_t len) {
    if (!d || d->fd < 0 || off > d->size || len > d->size - off) { c->read_fail++; return -1; }
    if (c->io_bytes + len > G7BE_IO_BUDGET) { c->io_cap_hit = 1; return -1; }
    c->io_bytes += len;
    size_t got = 0;
    while (got < len) {
        ssize_t r = pread(d->fd, (char *)buf + got, len - got, (off_t)(d->base + off + got));
        if (r < 0) { if (errno == EINTR) continue; c->read_fail++; return -1; }
        if (r == 0) break;
        got += (size_t)r;
    }
    if (got != len) { c->read_fail++; return -1; }
    return 0;
}

/* ------------------------------------------------------------------ GPT */
typedef struct { uint64_t first, last; uint8_t type[16], guid[16]; unsigned sector; } G7BePart;
static const char *g7be_type_hint(const uint8_t *g) {
    static const uint8_t apfs[16] = {0xEF, 0x57, 0x34, 0x7C, 0x00, 0x00, 0xAA, 0x11, 0xAA, 0x11, 0x00, 0x30, 0x65, 0x43, 0xEC, 0xAC};   /* 7C3457EF-0000-11AA-AA11-00306543ECAC Apple_APFS */
    static const uint8_t rcvr[16] = {0x72, 0x76, 0x63, 0x52, 0x00, 0x79, 0xAA, 0x11, 0xAA, 0x11, 0x00, 0x30, 0x65, 0x43, 0xEC, 0xAC};   /* 52637672-7900-11AA-AA11-00306543ECAC [I] Apple_APFS_Recovery */
    static const uint8_t efi[16] = {0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B};   /* C12A7328-F81F-11D2-BA4B-00A0C93EC93B */
    if (!memcmp(g, apfs, 16)) return "apple-apfs";
    if (!memcmp(g, rcvr, 16)) return "apple-apfs-recovery[I]";
    if (!memcmp(g, efi, 16)) return "efi-system";
    return "unknown";
}
static void g7be_utf16(const uint8_t *s, size_t units, char *o, size_t cap) {   /* BMP only; anything else '?' */
    size_t k = 0;
    for (size_t i = 0; i < units; i++) {
        uint16_t u = g7be_u16(s + 2 * i); if (!u) break;
        if (u < 0x80) { if (k + 2 > cap) break; o[k++] = (char)u; }
        else if (u < 0x800) { if (k + 3 > cap) break; o[k++] = (char)(0xC0 | u >> 6); o[k++] = (char)(0x80 | (u & 0x3F)); }
        else if (u >= 0xD800 && u < 0xE000) { if (k + 2 > cap) break; o[k++] = '?'; }
        else { if (k + 4 > cap) break; o[k++] = (char)(0xE0 | u >> 12); o[k++] = (char)(0x80 | ((u >> 6) & 0x3F)); o[k++] = (char)(0x80 | (u & 0x3F)); }
    }
    o[k] = 0;
}
/* 1 = a GPT was found (parts filled, *np set), 0 = none */
static int g7be_gpt(G7BeCtx *c, const G7BeDev *d, const char *src, G7BePart *parts, int maxp, int *np) {
    *np = 0;
    static const unsigned secs[2] = {512, 4096};
    for (int si = 0; si < 2; si++) {
        unsigned ss = secs[si]; uint8_t h[512];
        if (g7be_rd(c, d, ss, h, sizeof h)) continue;
        if (memcmp(h, "EFI PART", 8)) continue;
        uint32_t hs = g7be_u32(h + 12);
        int hcrc = 0;
        if (hs >= 92 && hs <= 512) { uint8_t t[512]; memcpy(t, h, hs); memset(t + 16, 0, 4); hcrc = g7be_crc32(t, hs) == g7be_u32(h + 16); }
        uint64_t elba = g7be_u64(h + 72); uint32_t ne = g7be_u32(h + 80), es = g7be_u32(h + 84);
        char dg[37]; g7be_guid(h + 56, dg);
        if (ne == 0 || ne > 1024 || es < 128 || es > 1024 || (es & (es - 1))) { g7be_emit(c, "gpt src=%s sector=%u header_crc=%s disk_guid=%s num_entries=%u entry_size=%u entries=unreadable(bad counts)", src, ss, hcrc ? "ok" : "BAD", dg, ne, es); return 1; }
        size_t tot = (size_t)ne * es; uint8_t *e = malloc(tot);
        if (!e || g7be_rd(c, d, elba * ss, e, tot)) { free(e); g7be_emit(c, "gpt src=%s sector=%u header_crc=%s disk_guid=%s num_entries=%u entry_size=%u entries=unreadable(read failed)", src, ss, hcrc ? "ok" : "BAD", dg, ne, es); return 1; }
        int ecrc = g7be_crc32(e, tot) == g7be_u32(h + 88);
        g7be_emit(c, "gpt src=%s sector=%u header_crc=%s entries_crc=%s disk_guid=%s num_entries=%u entry_size=%u first_usable=%llu last_usable=%llu alt_lba=%llu", src, ss, hcrc ? "ok" : "BAD", ecrc ? "ok" : "BAD", dg,
                  ne, es, (unsigned long long)g7be_u64(h + 40), (unsigned long long)g7be_u64(h + 48), (unsigned long long)g7be_u64(h + 32));
        static const uint8_t zero[16];
        for (uint32_t i = 0; i < ne; i++) {
            const uint8_t *p = e + (size_t)i * es;
            if (!memcmp(p, zero, 16)) continue;
            char tg[37], ug[37], nm[200], q[820]; g7be_utf16(p + 56, (es - 56) / 2 < 36 ? (es - 56) / 2 : 36, nm, sizeof nm); g7be_q(q, sizeof q, (const uint8_t *)nm, strlen(nm));
            g7be_guid(p, tg); g7be_guid(p + 16, ug);
            if (src[0] == 'd' && c->npg < 32) { strcpy(c->ptype[c->npg], tg); strcpy(c->pguid[c->npg], ug); c->npg++; }
            uint64_t f = g7be_u64(p + 32), l = g7be_u64(p + 40);
            g7be_emit(c, "gpt-part src=%s idx=%u type=%s type_hint=%s guid=%s first_lba=%llu last_lba=%llu bytes=%llu attrs=0x%llx name=%s", src, i + 1, tg, g7be_type_hint(p), ug, (unsigned long long)f, (unsigned long long)l,
                      (unsigned long long)((l >= f ? l - f + 1 : 0) * ss), (unsigned long long)g7be_u64(p + 48), q);
            if (*np < maxp) { G7BePart *o = &parts[(*np)++]; memcpy(o->type, p, 16); memcpy(o->guid, p + 16, 16); o->first = f; o->last = l; o->sector = ss; }
        }
        free(e);
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ APFS */
#define G7BE_NXSB 0x4253584Eu
#define G7BE_APSB 0x42535041u
typedef struct {
    const G7BeDev *dev; uint64_t base, blocks, xid, omap_oid; uint32_t bs, max_fs; uint8_t uuid[16]; uint64_t fs_oid[100]; unsigned nfs; int cksum_ok; const char *src;
} G7BeNx;
typedef struct { uint64_t oid, xid, paddr; uint32_t flags, size; } G7BeOm;
typedef struct { G7BeOm *e; size_t n, cap; } G7BeOmap;

static int g7be_blk(G7BeCtx *c, const G7BeNx *nx, uint64_t pa, uint8_t *buf) {
    if ((nx->blocks && pa >= nx->blocks) || pa > UINT64_MAX / nx->bs / 2) { c->read_fail++; return -1; }
    return g7be_rd(c, nx->dev, nx->base + pa * nx->bs, buf, nx->bs);
}
static void g7be_nx_fill(G7BeNx *nx, const uint8_t *b) {
    nx->blocks = g7be_u64(b + 40); nx->xid = g7be_u64(b + 16); memcpy(nx->uuid, b + 72, 16); nx->omap_oid = g7be_u64(b + 160); nx->max_fs = g7be_u32(b + 180);
    if (nx->max_fs > 100) nx->max_fs = 100;
    nx->nfs = 0; for (unsigned i = 0; i < nx->max_fs; i++) { nx->fs_oid[i] = g7be_u64(b + 184 + 8 * i); if (nx->fs_oid[i]) nx->nfs++; }
}
/* the container at byte `base` of dev; 1 = parsed. Takes the newest checkpoint superblock of a CONTIGUOUS descriptor area, else block 0. */
static int g7be_nx_open(G7BeCtx *c, G7BeNx *nx, const G7BeDev *dev, uint64_t base) {
    memset(nx, 0, sizeof *nx); nx->dev = dev; nx->base = base;
    uint8_t h[4096];
    if (g7be_rd(c, dev, base, h, sizeof h) || g7be_u32(h + 32) != G7BE_NXSB) return 0;
    uint32_t bs = g7be_u32(h + 36);
    if (bs < 4096 || bs > 65536 || (bs & (bs - 1))) return 0;
    nx->bs = bs;
    uint8_t *b = malloc(bs), *t = malloc(bs);
    if (!b || !t || g7be_rd(c, dev, base, b, bs)) { free(b); free(t); return 0; }
    nx->cksum_ok = g7be_cksum_ok(b, bs); if (!nx->cksum_ok) c->bad_cksum++;
    g7be_nx_fill(nx, b); nx->src = "block0";
    uint32_t dn = g7be_u32(b + 104); uint64_t db = g7be_u64(b + 112);
    if (!(dn & 0x80000000u) && !(db >> 63) && dn) {
        if (dn > 1024) dn = 1024;
        for (uint32_t i = 0; i < dn; i++) {
            if (g7be_blk(c, nx, db + i, t)) break;
            if ((g7be_u32(t + 24) & 0xFFFF) != 1 || g7be_u32(t + 32) != G7BE_NXSB || !g7be_cksum_ok(t, bs)) continue;
            if (g7be_u64(t + 16) > nx->xid) { g7be_nx_fill(nx, t); nx->src = "checkpoint"; nx->cksum_ok = 1; }
        }
    }
    free(b); free(t);
    return 1;
}

typedef int (*G7BeLeafFn)(void *u, const uint8_t *k, uint32_t kl, const uint8_t *v, uint32_t vl);
typedef int (*G7BeResFn)(void *u, uint64_t v, uint64_t *pa);
/* generic B-tree walk (nodes: obj_phys 32 B, flags u16 @32, level u16 @34, nkeys u32 @36, table space @40, data @56; fixed-size keys use {k,v} u16 offsets, others {koff,klen,voff,vlen}) [I]. 1 = stop. */
static int g7be_bt(G7BeCtx *c, const G7BeNx *nx, uint64_t pa, G7BeResFn rs, void *ru, G7BeLeafFn lf, void *lu, unsigned depth, uint32_t fk, uint32_t fv) {
    if (depth > 12) { c->walk_trunc = 1; return 0; }
    if (c->nodes >= G7BE_NODE_CAP) { c->walk_trunc = 1; return 1; }
    c->nodes++;
    uint32_t bs = nx->bs; uint8_t *b = malloc(bs);
    if (!b) return 1;
    if (g7be_blk(c, nx, pa, b)) { free(b); return 0; }
    if (!g7be_cksum_ok(b, bs)) c->bad_cksum++;
    uint16_t fl = g7be_u16(b + 32); uint32_t nk = g7be_u32(b + 36); uint16_t tso = g7be_u16(b + 40), tsl = g7be_u16(b + 42);
    uint32_t valend = bs - ((fl & 1) ? 40 : 0);
    if (fl & 1) { fk = g7be_u32(b + bs - 40 + 8); fv = g7be_u32(b + bs - 40 + 12); }
    int fixed = (fl & 4) != 0, stop = 0, leaf = (fl & 2) != 0;
    uint32_t keystart = 56u + tso + tsl, esz = fixed ? 4u : 8u;
    if (keystart > bs || nk > bs / esz) { free(b); return 0; }
    for (uint32_t i = 0; i < nk && !stop; i++) {
        const uint8_t *te = b + 56 + tso + (size_t)i * esz; uint32_t ko, kl, vo, vl;
        if (56u + tso + (i + 1) * esz > bs) break;
        if (fixed) { ko = g7be_u16(te); vo = g7be_u16(te + 2); kl = fk; vl = leaf ? fv : 8; }
        else { ko = g7be_u16(te); kl = g7be_u16(te + 2); vo = g7be_u16(te + 4); vl = g7be_u16(te + 6); }
        if (ko == 0xFFFF || vo == 0xFFFF || keystart + ko + kl > bs || vo > valend || vo < vl) continue;
        const uint8_t *k = b + keystart + ko, *v = b + valend - vo;
        if (leaf) { if (lf(lu, k, kl, v, vl)) stop = 1; }
        else if (vl >= 8) { uint64_t cpa; if (rs(ru, g7be_u64(v), &cpa) == 0) stop = g7be_bt(c, nx, cpa, rs, ru, lf, lu, depth + 1, fk, fv); }
    }
    free(b);
    return stop;
}
static int g7be_grow(void **p, size_t *cap, size_t n, size_t esz, size_t maxcap) {
    if (n < *cap) return 0;
    if (*cap >= maxcap) return -1;
    size_t nc = *cap ? *cap * 2 : 256; if (nc > maxcap) nc = maxcap;
    void *q = realloc(*p, nc * esz); if (!q) return -1;
    *p = q; *cap = nc; return 0;
}
static int g7be_om_leaf(void *u, const uint8_t *k, uint32_t kl, const uint8_t *v, uint32_t vl) {
    G7BeOmap *om = u; if (kl < 16 || vl < 16) return 0;
    if (g7be_grow((void **)&om->e, &om->cap, om->n, sizeof *om->e, 100000)) return 1;
    G7BeOm *e = &om->e[om->n++]; e->oid = g7be_u64(k); e->xid = g7be_u64(k + 8); e->flags = g7be_u32(v); e->size = g7be_u32(v + 4); e->paddr = g7be_u64(v + 8);
    return 0;
}
static int g7be_res_phys(void *u, uint64_t v, uint64_t *pa) { (void)u; *pa = v; return 0; }
static int g7be_omap_load(G7BeCtx *c, const G7BeNx *nx, uint64_t omap_pa, G7BeOmap *om) {
    memset(om, 0, sizeof *om);
    uint8_t *b = malloc(nx->bs); if (!b) return -1;
    if (g7be_blk(c, nx, omap_pa, b)) { free(b); return -1; }
    uint64_t tree = g7be_u64(b + 48); free(b);
    c->nodes = 0;
    g7be_bt(c, nx, tree, g7be_res_phys, NULL, g7be_om_leaf, om, 0, 16, 16);
    return 0;
}
static int g7be_om_find(const G7BeOmap *om, uint64_t oid, uint64_t maxxid, uint64_t *pa) {
    int have = 0; uint64_t bx = 0;
    for (size_t i = 0; i < om->n; i++) { const G7BeOm *e = &om->e[i]; if (e->oid == oid && e->xid <= maxxid && !(e->flags & 1) && (!have || e->xid >= bx)) { have = 1; bx = e->xid; *pa = e->paddr; } }
    return have;
}

static const char *g7be_role_name(uint16_t r) {
    switch (r) { case 0: return "none"; case 1: return "system"; case 2: return "user"; case 4: return "recovery"; case 8: return "vm"; case 0x10: return "preboot"; case 0x20: return "installer"; case 0x40: return "data";
        case 0x80: return "baseband"; case 0xC0: return "update"; case 0x100: return "xart"; case 0x140: return "hardware"; case 0x180: return "backup"; case 0x200: return "enterprise"; case 0x240: return "prelogin"; default: return "unknown"; }
}

/* ---- file-system tree index of one volume */
typedef struct { uint64_t parent, child; uint32_t noff; uint16_t nlen; uint8_t dtype; } G7BeDrec;
typedef struct { uint64_t id, size, flags, uncompressed; uint32_t sym_off, sym_len; uint16_t mode; uint8_t has_dstream, xa_decmpfs, xa_rsrc, xa_symlink, n_xattr, xa_stream; uint32_t cmp_type; uint64_t cmp_size, rsrc_oid, rsrc_size; uint64_t mtime, ctime; uint32_t pclass; } G7BeIno;   /* flags / mode / uncompressed: inode fields [I]; sym_*: symlink target (names pool) when the com.apple.fs.symlink xattr is embedded */
typedef struct { uint64_t id, cmp_size, stream_oid, stream_size; uint32_t sym_off, sym_len, cmp_type; uint8_t kind, stream; } G7BeXa;   /* one XATTR record, kept by object id and applied to its inode after the walk (kind 0 other, 1 decmpfs, 2 ResourceFork, 3 fs.symlink) */
typedef struct { uint64_t id, logical, phys, len, crypto; } G7BeExt;
typedef struct {
    G7BeDrec *dr; size_t ndr, cdr; G7BeIno *ino; size_t nino, cino; G7BeExt *ex; size_t nex, cex; G7BeXa *xa; size_t nxa, cxa; char *names; size_t nnames, cnames; int trunc;
    const G7BeOmap *om; uint64_t xid;
} G7BeFs;
static int g7be_fs_res(void *u, uint64_t v, uint64_t *pa) { G7BeFs *f = u; return g7be_om_find(f->om, v, f->xid, pa) ? 0 : -1; }
static int g7be_fs_leaf(void *u, const uint8_t *k, uint32_t kl, const uint8_t *v, uint32_t vl) {
    G7BeFs *f = u; if (kl < 8) return 0;
    uint64_t hd = g7be_u64(k), id = hd & 0x0FFFFFFFFFFFFFFFull; unsigned ty = (unsigned)(hd >> 60);
    if (ty == 9 && kl >= 10 && vl >= 18) {   /* DIR_REC: hashed key (u32 len+hash @8, name @12) or plain (u16 len @8, name @10) */
        uint32_t nl, no;
        if (kl >= 12 && 12 + (g7be_u32(k + 8) & 0x3FF) == kl) { nl = g7be_u32(k + 8) & 0x3FF; no = 12; }
        else if (10 + (uint32_t)g7be_u16(k + 8) == kl) { nl = g7be_u16(k + 8); no = 10; }
        else return 0;
        if (nl && k[no + nl - 1] == 0) nl--;
        if (g7be_grow((void **)&f->dr, &f->cdr, f->ndr, sizeof *f->dr, G7BE_REC_CAP) || f->nnames + nl + 1 > G7BE_NAME_POOL) { f->trunc = 1; return 1; }
        if (f->nnames + nl + 1 > f->cnames) { size_t nc = f->cnames ? f->cnames * 2 : 65536; while (nc < f->nnames + nl + 1) nc *= 2; char *q = realloc(f->names, nc); if (!q) { f->trunc = 1; return 1; } f->names = q; f->cnames = nc; }
        memcpy(f->names + f->nnames, k + no, nl); f->names[f->nnames + nl] = 0;
        G7BeDrec *d = &f->dr[f->ndr++]; d->parent = id; d->child = g7be_u64(v); d->noff = (uint32_t)f->nnames; d->nlen = (uint16_t)nl; d->dtype = (uint8_t)(g7be_u16(v + 16) & 0xF);
        f->nnames += nl + 1;
    } else if (ty == 3 && vl >= 92) {   /* INODE: size from the dstream xfield (type 8) [I] */
        uint64_t size = 0;
        if (vl >= 96) {
            unsigned ne = g7be_u16(v + 92), off = 96 + 4 * ne;
            for (unsigned i = 0; i < ne && 96 + 4 * (i + 1) <= vl; i++) {
                const uint8_t *xf = v + 96 + 4 * i; unsigned xs = g7be_u16(xf + 2);
                if (off + xs > vl) break;
                if (xf[0] == 8 && xs >= 8) size = g7be_u64(v + off);
                off += (xs + 7) & ~7u;
            }
        }
        int has_ds = 0;
        if (vl >= 96) { unsigned ne = g7be_u16(v + 92), off = 96 + 4 * ne; for (unsigned i = 0; i < ne && 96 + 4 * (i + 1) <= vl; i++) { const uint8_t *xf = v + 96 + 4 * i; unsigned xs = g7be_u16(xf + 2); if (off + xs > vl) break; if (xf[0] == 8 && xs >= 8) has_ds = 1; off += (xs + 7) & ~7u; } }
        if (g7be_grow((void **)&f->ino, &f->cino, f->nino, sizeof *f->ino, G7BE_REC_CAP)) { f->trunc = 1; return 1; }
        G7BeIno *ni = &f->ino[f->nino++]; memset(ni, 0, sizeof *ni);
        ni->id = id; ni->size = size; ni->flags = g7be_u64(v + 48); ni->mode = g7be_u16(v + 80); ni->uncompressed = g7be_u64(v + 84); ni->mtime = g7be_u64(v + 24); ni->ctime = g7be_u64(v + 32); ni->pclass = g7be_u32(v + 60); ni->has_dstream = (uint8_t)has_ds; ni->sym_off = 0xFFFFFFFFu;
    } else if (ty == 4 && kl >= 10 && vl >= 4) {   /* XATTR: kept by object id (the walk is key-ordered, but nothing here depends on an inode having been seen first); applied to its inode by g7be_fs_apply_xa() */
        unsigned nl = g7be_u16(k + 8); if (10 + nl > kl) return 0;
        const char *nm = (const char *)(k + 10); if (nl && nm[nl - 1] == 0) nl--;
        if (g7be_grow((void **)&f->xa, &f->cxa, f->nxa, sizeof *f->xa, G7BE_REC_CAP)) { f->trunc = 1; return 1; }
        G7BeXa *x = &f->xa[f->nxa++]; memset(x, 0, sizeof *x); x->id = id; x->sym_off = 0xFFFFFFFFu;
        unsigned fl = g7be_u16(v), dl = g7be_u16(v + 2); x->stream = (fl & 1u) ? 1 : 0;
        if (x->stream && dl >= 16 && 4 + dl <= vl) { x->stream_oid = g7be_u64(v + 4); x->stream_size = g7be_u64(v + 12); }   /* XATTR_DATA_STREAM: xattr_dstream = { object id of the stream, size, alloced size, ... } [I] */
        if (nl == 17 && !memcmp(nm, "com.apple.decmpfs", 17)) {
            x->kind = 1;
            if ((fl & 2u) && dl >= 16 && 4 + dl <= vl && !memcmp(v + 4, "fpmc", 4)) { x->cmp_type = g7be_u32(v + 8); x->cmp_size = g7be_u64(v + 12); }   /* decmpfs header: 'cmpf' magic, compression type, uncompressed size [I] */
        } else if (nl == 22 && !memcmp(nm, "com.apple.ResourceFork", 22)) x->kind = 2;
        else if (nl == 20 && !memcmp(nm, "com.apple.fs.symlink", 20)) {
            x->kind = 3;
            if ((fl & 2u) && 4 + dl <= vl && dl && dl < 400 && f->nnames + dl + 1 <= G7BE_NAME_POOL) {   /* XATTR_DATA_EMBEDDED */
                if (f->nnames + dl + 1 > f->cnames) { size_t nc = f->cnames ? f->cnames * 2 : 65536; while (nc < f->nnames + dl + 1) nc *= 2; char *q = realloc(f->names, nc); if (!q) { f->trunc = 1; return 1; } f->names = q; f->cnames = nc; }
                memcpy(f->names + f->nnames, v + 4, dl); f->names[f->nnames + dl] = 0; x->sym_off = (uint32_t)f->nnames; x->sym_len = dl; f->nnames += dl + 1;
            }
        }
    } else if (ty == 8 && kl >= 16 && vl >= 24) {   /* FILE_EXTENT */
        if (g7be_grow((void **)&f->ex, &f->cex, f->nex, sizeof *f->ex, G7BE_REC_CAP)) { f->trunc = 1; return 1; }
        G7BeExt *e = &f->ex[f->nex++]; e->id = id; e->logical = g7be_u64(k + 8); e->len = g7be_u64(v) & 0x00FFFFFFFFFFFFFFull; e->phys = g7be_u64(v + 8); e->crypto = g7be_u64(v + 16);
    }
    return 0;
}
static int g7be_cmp_drec(const void *a, const void *b) {
    const G7BeDrec *x = a, *y = b; if (x->parent != y->parent) return x->parent < y->parent ? -1 : 1;
    return x->noff < y->noff ? -1 : x->noff > y->noff;   /* insertion order inside a parent; the compare tool sorts by name */
}
static int g7be_cmp_ino(const void *a, const void *b) { const G7BeIno *x = a, *y = b; return x->id < y->id ? -1 : x->id > y->id; }
static int g7be_cmp_ext(const void *a, const void *b) { const G7BeExt *x = a, *y = b; if (x->id != y->id) return x->id < y->id ? -1 : 1; return x->logical < y->logical ? -1 : x->logical > y->logical; }
static void g7be_fs_free(G7BeFs *f) { free(f->dr); free(f->ino); free(f->ex); free(f->xa); free(f->names); memset(f, 0, sizeof *f); }
static const G7BeIno *g7be_ino(const G7BeFs *f, uint64_t id) { G7BeIno k; memset(&k, 0, sizeof k); k.id = id; if (!f->nino) return NULL; return bsearch(&k, f->ino, f->nino, sizeof *f->ino, g7be_cmp_ino); }
/* attach every kept XATTR to the inode with the same object id (call after the inodes are sorted); xattrs whose inode is not in the list are counted, not attached */
static size_t g7be_fs_apply_xa(G7BeFs *f) {
    size_t orphan = 0;
    for (size_t i = 0; i < f->nxa; i++) {
        const G7BeXa *x = &f->xa[i]; G7BeIno *in = (G7BeIno *)g7be_ino(f, x->id);
        if (!in) { orphan++; continue; }
        if (in->n_xattr < 255) in->n_xattr++;
        if (x->stream) in->xa_stream = 1;
        if (x->kind == 1) { in->xa_decmpfs = 1; if (x->stream && !in->rsrc_oid) { in->rsrc_oid = x->stream_oid; in->rsrc_size = x->stream_size; } if (x->cmp_type) { in->cmp_type = x->cmp_type; in->cmp_size = x->cmp_size; } }
        else if (x->kind == 2) { in->xa_rsrc = 1; in->rsrc_oid = x->stream_oid; in->rsrc_size = x->stream_size; }
        else if (x->kind == 3) { in->xa_symlink = 1; if (x->sym_off != 0xFFFFFFFFu) { in->sym_off = x->sym_off; in->sym_len = x->sym_len; } }
    }
    return orphan;
}
static size_t g7be_first_child(const G7BeFs *f, uint64_t parent) {   /* index of the first record of `parent`, or ndr */
    size_t lo = 0, hi = f->ndr;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (f->dr[m].parent < parent) lo = m + 1; else hi = m; }
    return lo;
}
static int g7be_der_has_ecid(const uint8_t *p, size_t n, uint64_t ecid) {   /* DER INTEGER (0x02 len big-endian [0x00 if the top bit is set]) holding the ECID */
    if (!ecid) return 0;
    uint8_t pat[11], be[8]; size_t k = 0;
    for (int i = 0; i < 8; i++) be[i] = (uint8_t)(ecid >> (56 - 8 * i));
    size_t s = 0; while (s < 7 && be[s] == 0) s++;
    int pad = (be[s] & 0x80) ? 1 : 0;
    pat[k++] = 2; pat[k++] = (uint8_t)(8 - s + (size_t)pad); if (pad) pat[k++] = 0; memcpy(pat + k, be + s, 8 - s); k += 8 - s;
    for (size_t i = 0; i + k <= n; i++) if (p[i] == 2 && !memcmp(p + i, pat, k)) return 1;
    return 0;
}
/* read + hash one file of the volume (stored bytes, no decryption). out gets text for the line. */
static void g7be_file_hash(G7BeCtx *c, const G7BeNx *nx, const G7BeFs *f, uint64_t id, char *out, size_t cap) {
    const G7BeIno *in = g7be_ino(f, id); uint64_t size = in ? in->size : 0;
    if (!in) { snprintf(out, cap, "size=unknown sha256=no-inode"); return; }
    if (size > G7BE_FILE_HASH_MAX) { snprintf(out, cap, "size=%llu sha256=skipped(larger-than-%u)", (unsigned long long)size, G7BE_FILE_HASH_MAX); return; }
    uint8_t *buf = calloc(1, size ? (size_t)size : 1), *blk = malloc(nx->bs);
    if (!buf || !blk) { free(buf); free(blk); snprintf(out, cap, "size=%llu sha256=no-memory", (unsigned long long)size); return; }
    G7BeExt key = {id, 0, 0, 0, 0}; size_t lo = 0, hi = f->nex;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (g7be_cmp_ext(&f->ex[m], &key) < 0) lo = m + 1; else hi = m; }
    uint64_t covered = 0; int crypto = 0, fail = 0;
    for (size_t i = lo; i < f->nex && f->ex[i].id == id; i++) {
        const G7BeExt *e = &f->ex[i]; if (e->crypto) crypto = 1;
        for (uint64_t o = 0; o < e->len && e->logical + o < size; o += nx->bs) {
            uint64_t lg = e->logical + o, take = size - lg < nx->bs ? size - lg : nx->bs;
            if (e->phys == 0) { covered = lg + take > covered ? lg + take : covered; continue; }   /* hole: zeros */
            if (g7be_blk(c, nx, e->phys + o / nx->bs, blk)) { fail = 1; break; }
            memcpy(buf + lg, blk, (size_t)take); covered = lg + take > covered ? lg + take : covered;
        }
    }
    char sh[65]; g7be_sha_hex(buf, (size_t)size, sh);
    snprintf(out, cap, "size=%llu sha256=%s extents_cover=%llu%s crypto=%s ecid_bytes_inside=%s", (unsigned long long)size, sh, (unsigned long long)covered, fail ? "(read-failed)" : covered < size ? "(INCOMPLETE)" : "",
             crypto ? "nonzero" : "plain", c->ecid ? (g7be_der_has_ecid(buf, (size_t)size, c->ecid) ? "yes" : "no") : "n/a");
    free(buf); free(blk);
}

/* ---- reading file DATA through the extents (stored bytes, no decryption, no decompression). [off, off+len) is filled; holes read as zeros; *covered = bytes that an extent covers. Returns 0 or -1 on a read failure. */
static int g7be_file_range(G7BeCtx *c, const G7BeNx *nx, const G7BeFs *f, uint64_t id, uint64_t off, size_t len, uint8_t *buf, size_t *covered) {
    memset(buf, 0, len); *covered = 0; if (!len) return 0;
    uint8_t *blk = malloc(nx->bs); if (!blk) return -1;
    G7BeExt key = {id, 0, 0, 0, 0}; size_t lo = 0, hi = f->nex; int rc = 0;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (g7be_cmp_ext(&f->ex[m], &key) < 0) lo = m + 1; else hi = m; }
    for (size_t i = lo; i < f->nex && f->ex[i].id == id && !rc; i++) {
        const G7BeExt *e = &f->ex[i]; uint64_t es = e->logical, ee = es + e->len;
        if (ee <= off || es >= off + len) continue;
        for (uint64_t o = es; o < ee && o < off + len; o += nx->bs) {
            uint64_t bo = o > off ? o : off, be = (o + nx->bs < ee ? o + nx->bs : ee); if (be > off + len) be = off + len; if (be <= bo) continue;
            if (e->phys) { if (g7be_blk(c, nx, e->phys + (o - es) / nx->bs, blk)) { rc = -1; break; } memcpy(buf + (bo - off), blk + (bo - o), (size_t)(be - bo)); }
            *covered += (size_t)(be - bo);
        }
    }
    free(blk); return rc;
}
static uint64_t g7be_child_named(const G7BeFs *f, uint64_t dir, const char *name, size_t nl, uint8_t *dt) {
    for (size_t i = g7be_first_child(f, dir); i < f->ndr && f->dr[i].parent == dir; i++) { const G7BeDrec *d = &f->dr[i]; if (d->nlen == nl && !memcmp(f->names + d->noff, name, nl)) { if (dt) *dt = d->dtype; return d->child; } }
    return 0;
}
static uint64_t g7be_parent_dir(const G7BeFs *f, uint64_t id) { for (size_t i = 0; i < f->ndr; i++) if (f->dr[i].child == id && f->dr[i].dtype == 4) return f->dr[i].parent; return 0; }
/* resolve a path inside ONE volume (absolute = from the volume root 2; symlinks followed up to 8 times). Returns the object id or 0; *dt gets the last record's type. */
static uint64_t g7be_resolve(const G7BeFs *f, uint64_t cur, const char *path, int hops, uint8_t *dt) {
    if (hops > 8) return 0;
    if (path[0] == '/') cur = 2;
    uint8_t t = 4; const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *e = p; while (*e && *e != '/') e++; size_t nl = (size_t)(e - p);
        if (nl == 1 && p[0] == '.') { p = e; continue; }
        if (nl == 2 && p[0] == '.' && p[1] == '.') { cur = g7be_parent_dir(f, cur); if (!cur) return 0; p = e; continue; }
        uint64_t ch = g7be_child_named(f, cur, p, nl, &t); if (!ch) return 0;
        if (t == 10) {
            const G7BeIno *in = g7be_ino(f, ch); if (!in || in->sym_off == 0xFFFFFFFFu) { if (dt) *dt = t; return *e ? 0 : ch; }
            char tgt[420]; snprintf(tgt, sizeof tgt, "%.*s", (int)(in->sym_len < 400 ? in->sym_len : 400), f->names + in->sym_off);
            uint64_t r = g7be_resolve(f, cur, tgt, hops + 1, &t); if (!r) return 0; ch = r;
        }
        cur = ch; p = e;
    }
    if (dt) *dt = t;
    return cur;
}
/* where does the data of a file live, and can it be read: one line, the head hashed (64 KiB), the last 512 bytes searched for the UDIF trailer 'koly'. Never copies the file. */
static void g7be_image_probe(G7BeCtx *c, const G7BeNx *nx, const G7BeFs *f, uint64_t id, const char *tag, unsigned vol, const char *pathq, const char *role) {
    const G7BeIno *in = g7be_ino(f, id);
    if (!in) { g7be_emit(c, "recovery-image part=%s vol=%u role=%s path=%s status=no-inode", tag, vol, role, pathq); return; }
    size_t ne = 0; uint64_t eb = 0; int cr = 0;
    { G7BeExt key = {id, 0, 0, 0, 0}; size_t lo = 0, hi = f->nex; while (lo < hi) { size_t m = (lo + hi) / 2; if (g7be_cmp_ext(&f->ex[m], &key) < 0) lo = m + 1; else hi = m; }
      for (size_t i = lo; i < f->nex && f->ex[i].id == id; i++) { ne++; eb += f->ex[i].len; if (f->ex[i].crypto) cr = 1; } }
    const char *loc = (in->mode & 0170000) == 0120000 ? "symlink" : (in->xa_decmpfs && !in->has_dstream) ? "compressed-decmpfs(not decompressed here)" : (in->has_dstream && ne) ? "extents" : in->has_dstream ? "data-stream-without-extents" : "no-data-stream";
    uint64_t sz = in->size ? in->size : (in->cmp_size ? in->cmp_size : in->uncompressed);
    char hs[65] = "n/a", tl[64] = "n/a", hm[40] = "n/a"; size_t hc = 0, tc = 0; int rf = 0;
    if (in->has_dstream && ne && in->size) {
        size_t hl = in->size < 65536 ? (size_t)in->size : 65536; uint8_t *hb = malloc(hl);
        if (hb) { if (g7be_file_range(c, nx, f, id, 0, hl, hb, &hc)) rf = 1; g7be_sha_hex(hb, hl, hs); for (size_t i = 0; i < 8 && i < hl; i++) snprintf(hm + 2 * i, 3, "%02x", hb[i]); free(hb); }
        uint8_t tb[512]; size_t tlq = in->size < 512 ? (size_t)in->size : 512;
        if (!g7be_file_range(c, nx, f, id, in->size - tlq, tlq, tb, &tc)) snprintf(tl, sizeof tl, "%s", tc == tlq ? (tlq >= 4 && !memcmp(tb, "koly", 4) ? "koly" : "no-koly-at-trailer-start") : "tail-not-covered"); else rf = 1;
    }
    char rs[200] = "n/a";   /* compressed (decmpfs type 8, LZVN in the resource fork [I]): the fork starts with a table of (chunks+1) u32 offsets, chunk = 64 KiB; check its SHAPE without decompressing anything */
    if (in->xa_decmpfs && !in->has_dstream && in->rsrc_oid && sz) {
        uint64_t chunks = (sz + 65535) / 65536, fe = 0; size_t rne = 0, tcov = 0; uint8_t t8[8]; uint32_t first = 0, last = 0; int rrf = 0;
        { G7BeExt key = {in->rsrc_oid, 0, 0, 0, 0}; size_t lo = 0, hi = f->nex; while (lo < hi) { size_t m = (lo + hi) / 2; if (g7be_cmp_ext(&f->ex[m], &key) < 0) lo = m + 1; else hi = m; }
          for (size_t i = lo; i < f->nex && f->ex[i].id == in->rsrc_oid; i++) { rne++; fe += f->ex[i].len; } }
        if (rne && in->cmp_type == 8 && chunks < (1u << 24)) {
            if (g7be_file_range(c, nx, f, in->rsrc_oid, 0, 4, t8, &tcov) || tcov != 4) rrf = 1; else first = g7be_u32(t8);
            if (!rrf && (g7be_file_range(c, nx, f, in->rsrc_oid, 4 * chunks, 4, t8, &tcov) || tcov != 4)) rrf = 1; else if (!rrf) last = g7be_u32(t8);
            snprintf(rs, sizeof rs, "chunks=%llu first_offset=%u expected_first=%llu first_ok=%s last_offset=%u last_within_fork=%s read_failed=%s", (unsigned long long)chunks, first, (unsigned long long)(4 * (chunks + 1)), first == 4 * (chunks + 1) ? "yes" : "no", last, (uint64_t)last <= in->rsrc_size ? "yes" : "no", rrf ? "yes" : "no");
        } else snprintf(rs, sizeof rs, "not-checked(type=%u extents=%zu)", (unsigned)in->cmp_type, rne);
        g7be_emit(c, "recovery-image-fork part=%s vol=%u path=%s rsrc_stored_size=%llu rsrc_extents=%zu rsrc_extent_bytes=%llu decompress=not-attempted(unsupported-here) offset_table=%s", tag, vol, pathq, (unsigned long long)in->rsrc_size, rne, (unsigned long long)fe, rs);
    }
    g7be_emit(c, "recovery-image part=%s vol=%u role=%s path=%s kind=%s data_location=%s logical_size=%llu datastream_size=%llu rsrc_stored_size=%llu uncompressed=%llu decmpfs_type=%u extents=%zu extent_bytes=%llu head_read=%zu head_sha256=%s head8=%s udif_trailer=%s crypto=%s read_failed=%s",
              tag, vol, role, pathq, (in->mode & 0170000) == 0120000 ? "symlink" : (in->mode & 0170000) == 040000 ? "dir" : "file", loc, (unsigned long long)sz, (unsigned long long)in->size, (unsigned long long)in->rsrc_size, (unsigned long long)in->uncompressed, (unsigned)in->cmp_type,
              ne, (unsigned long long)eb, hc, hs, hm, tl, cr ? "nonzero" : "plain", rf ? "yes" : "no");
}
/* restore.log / last_update_result.plist of the Update volume: size, hash and a BOUNDED set of lines (matching lines and the tail), escaped; nothing is written, the file is not copied. */
static int g7be_ci_has(const char *h, size_t hl, const char *n) { size_t nl = strlen(n); for (size_t i = 0; i + nl <= hl; i++) { size_t k = 0; while (k < nl && tolower((unsigned char)h[i + k]) == n[k]) k++; if (k == nl) return 1; } return 0; }
static void g7be_update_file(G7BeCtx *c, const G7BeNx *nx, const G7BeFs *f, uint64_t id, const char *tag, unsigned vol, const char *pathq, int is_log) {
    const G7BeIno *in = g7be_ino(f, id);
    if (!in) { g7be_emit(c, "update-file part=%s vol=%u path=%s status=no-inode", tag, vol, pathq); return; }
    if (!in->has_dstream || !in->size) { g7be_emit(c, "update-file part=%s vol=%u path=%s status=no-readable-data size=%llu dstream=%s decmpfs=%d decmpfs_type=%u uncompressed=%llu", tag, vol, pathq, (unsigned long long)in->size, in->has_dstream ? "yes" : "no", in->xa_decmpfs, (unsigned)in->cmp_type, (unsigned long long)(in->cmp_size ? in->cmp_size : in->uncompressed)); return; }
    size_t want = is_log ? 262144 : 65536; uint64_t off = in->size > want ? in->size - want : 0; size_t len = (size_t)(in->size - off);
    uint8_t *b = malloc(len + 1); size_t cov = 0; if (!b) return;
    int rf = g7be_file_range(c, nx, f, id, off, len, b, &cov); b[len] = 0; char sh[65]; g7be_sha_hex(b, len, sh);
    g7be_emit(c, "update-file part=%s vol=%u path=%s size=%llu read_from=%llu read=%zu covered=%zu sha256_of_read=%s crypto=stored-bytes read_failed=%s", tag, vol, pathq, (unsigned long long)in->size, (unsigned long long)off, len, cov, sh, rf ? "yes" : "no");
    if (len >= 6 && !memcmp(b, "bplist", 6)) {   /* binary plist: printable ASCII runs only (strings, not a full decode) */
        unsigned n = 0; for (size_t i = 0; i < len && n < 80;) { size_t j = i; while (j < len && b[j] >= 32 && b[j] < 127) j++; if (j - i >= 6) { char q[260]; g7be_q(q, sizeof q, b + i, j - i > 120 ? 120 : j - i); g7be_emit(c, "update-text part=%s vol=%u path=%s kind=binary-plist-string n=%u text=%s", tag, vol, pathq, n++, q); } i = j + 1; }
        free(b); return;
    }
    static const char *const kw[] = {"error", "fail", "recovery", "bootstrap", "fatal", "result", "success", "complete", "status", "personaliz", "nvram", "iboot", "localpolicy", NULL};
    size_t nl = 0; for (size_t i = 0; i < len; i++) if (b[i] == '\n') nl++;
    unsigned emitted = 0; size_t ln = 0, ls = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || b[i] == '\n') {
            size_t l = i - ls; int match = 0, tail = ln + 15 >= nl;
            if (is_log) { for (int k = 0; kw[k] && !match; k++) match = g7be_ci_has((const char *)b + ls, l, kw[k]); } else match = 1;
            if ((match || tail) && l && emitted < (is_log ? 90u : 80u)) { char q[420]; g7be_q(q, sizeof q, b + ls, l > 200 ? 200 : l); g7be_emit(c, "update-text part=%s vol=%u path=%s kind=%s n=%zu text=%s", tag, vol, pathq, match ? "line" : "tail", ln, q); emitted++; }
            ln++; ls = i + 1;
        }
    }
    free(b);
}
static int g7be_name_is(const char *n, size_t nl, const char *w) { return nl == strlen(w) && !memcmp(n, w, nl); }
static int g7be_is_boot_hash(const char *n, size_t nl) { if (nl < 12) return 0; for (size_t i = 0; i < nl; i++) if (!isxdigit((unsigned char)n[i])) return 0; return 1; }   /* a boot-hash directory name is all hex digits (96 in real data); "System", "usr" etc. are not */
/* "/<36-char UUID>/boot/<hash>/..." -> dir, hash */
static int g7be_parse_boot_path(const char *p, char dir[40], char hash[100]) {
    if (p[0] != '/' || strlen(p) < 44) return 0;
    for (int i = 0; i < 36; i++) { char ch = p[1 + i]; if (!(isxdigit((unsigned char)ch) || ch == '-')) return 0; }
    if (p[37] != '/' || strncmp(p + 38, "boot/", 5)) return 0;
    const char *h = p + 43, *e = strchr(h, '/'); size_t hl = e ? (size_t)(e - h) : strlen(h);
    if (!g7be_is_boot_hash(h, hl) || hl > 99) return 0;
    memcpy(dir, p + 1, 36); dir[36] = 0; memcpy(hash, h, hl); hash[hl] = 0; return 1;
}
typedef struct { const char *tag; unsigned vol; int emit; unsigned emitted; int trunc_lines; const G7BeNx *nx; unsigned visited; unsigned lp_dirs; uint16_t role; } G7BeWalk;
/* ---- LocalPolicy field decoder (read-only, decodes ON THE DEVICE, prints only a fixed set of integer/boolean fields; never raw bytes, never an ECID/vuid/digest value).
   Image4 DER as remembered from the public format [I, NOT checked against a real LocalPolicy of this guest; the tests use synthetic DER]: IM4M = SEQUENCE { IA5String "IM4M", INTEGER version, SET { private-class tags whose number is a 4CC ... } };
   a file may also be IMG4 = SEQUENCE { "IMG4", IM4P, [0] IM4M } or IM4P and IM4M one after the other. A property is a constructed PRIVATE-class element whose tag number is the 4CC (high-tag-number form 0xFF + base-128),
   holding { IA5String 4CC, value }. The decoder is generic: it walks every constructed element (depth <= 12), takes every private-class element (and every SEQUENCE { IA5String 4CC, value }) as a property, and also looks
   inside an OCTET STRING when that holds exactly one DER SEQUENCE. Every length is checked against the enclosing element; nothing is allocated. */
#define G7BE_LP_DEPTH 12
#define G7BE_LP_KEYS 64
typedef struct { int cls, cons; uint64_t tag; size_t hdr, len; } G7BeTlv;
typedef struct { char name[5]; int kind; uint64_t val; } G7BeLpv;   /* kind: 0 absent, 1 boolean, 2 integer, 3 other (present, not a number) */
typedef struct {
    char keys[G7BE_LP_KEYS][5]; int nkeys, keys_more;
    G7BeLpv w[20]; int magic_m, magic_p, magic_g;   /* IM4M, IM4P, IMG4 seen */
    const char *err; int nodes;
} G7BeLp;
static const char *const g7be_lp_watch[20] = {"sip0", "sip1", "sip2", "sip3", "smb0", "smb1", "smb2", "smb3", "smb4", "lobo", "hrlp", "coih", "auxi", "auxp", "auxr", "auxu", "", "", "", ""};
/* 0 = ok; else an error text for a malformed header */
static const char *g7be_der_hdr(const uint8_t *p, size_t n, G7BeTlv *t) {
    if (n < 2) return "truncated";
    uint8_t b = p[0]; size_t i = 1;
    t->cls = b >> 6; t->cons = (b >> 5) & 1; t->tag = b & 0x1F;
    if (t->tag == 0x1F) {
        t->tag = 0; int k = 0;
        for (;; k++) {
            if (i >= n) return "truncated";
            if (k >= 5) return "bad-tag";
            uint8_t x = p[i++]; if (k == 0 && x == 0x80) return "bad-tag";
            t->tag = t->tag << 7 | (x & 0x7F);
            if (!(x & 0x80)) break;
        }
        if (t->tag > 0xFFFFFFFFull) return "bad-tag";
    }
    if (i >= n) return "truncated";
    uint8_t l = p[i++]; size_t len;
    if (l < 0x80) len = l;
    else if (l == 0x80) return "indefinite-length";
    else {
        unsigned nb = l & 0x7F; if (nb > 4) return "length-overflow";
        if (i + nb > n) return "truncated";
        len = 0; for (unsigned k = 0; k < nb; k++) len = len << 8 | p[i++];
    }
    if (len > n - i) return "length-overflow";
    t->hdr = i; t->len = len; return NULL;
}
static int g7be_4cc_ok(const uint8_t *s) { for (int i = 0; i < 4; i++) if (s[i] < 0x20 || s[i] > 0x7E) return 0; return 1; }
static void g7be_lp_key(G7BeLp *lp, const char *nm) {
    for (int i = 0; i < lp->nkeys; i++) if (!memcmp(lp->keys[i], nm, 4)) return;
    if (lp->nkeys >= G7BE_LP_KEYS) { lp->keys_more = 1; return; }
    memcpy(lp->keys[lp->nkeys], nm, 4); lp->keys[lp->nkeys][4] = 0; lp->nkeys++;
}
static void g7be_lp_val(G7BeLp *lp, const char *nm, const uint8_t *v, size_t vl) {   /* v = the whole value element (header included) */
    for (int i = 0; i < 16; i++) {
        if (memcmp(g7be_lp_watch[i], nm, 4)) continue;
        G7BeLpv *o = &lp->w[i]; if (o->kind) return;   /* first occurrence wins */
        memcpy(o->name, nm, 4); o->name[4] = 0;
        G7BeTlv t; o->kind = 3;
        if (vl && !g7be_der_hdr(v, vl, &t) && t.cls == 0 && !t.cons) {
            if (t.tag == 1 && t.len == 1) { o->kind = 1; o->val = v[t.hdr] != 0; }
            else if (t.tag == 2 && t.len >= 1 && t.len <= 9) { uint64_t x = 0; size_t s = 0; if (t.len == 9) { if (v[t.hdr]) return; s = 1; } for (size_t k = s; k < t.len; k++) x = x << 8 | v[t.hdr + k]; o->kind = 2; o->val = x; }
        }
        return;
    }
}
static void g7be_lp_walk(G7BeLp *lp, const uint8_t *p, size_t n, unsigned depth);
static void g7be_lp_prop(G7BeLp *lp, const char *nm, const uint8_t *c, size_t cl, unsigned depth) {   /* c = content of a property: { [IA5String name,] value } */
    g7be_lp_key(lp, nm);
    G7BeTlv t; size_t off = 0;
    if (!g7be_der_hdr(c, cl, &t)) {
        if (t.cls == 0 && t.tag == 0x16 && t.len == 4) off = t.hdr + t.len;   /* skip the IA5String name */
        if (off < cl) { G7BeTlv v; if (!g7be_der_hdr(c + off, cl - off, &v)) g7be_lp_val(lp, nm, c + off, v.hdr + v.len); }
    }
    g7be_lp_walk(lp, c, cl, depth + 1);
}
static void g7be_lp_walk(G7BeLp *lp, const uint8_t *p, size_t n, unsigned depth) {
    if (depth > G7BE_LP_DEPTH) { if (!lp->err) lp->err = "depth"; return; }
    size_t off = 0;
    while (off < n) {
        G7BeTlv t; const char *e = g7be_der_hdr(p + off, n - off, &t);
        if (e) { if (!lp->err) lp->err = e; return; }
        if (++lp->nodes > 20000) { if (!lp->err) lp->err = "too-many-elements"; return; }
        const uint8_t *c = p + off + t.hdr; size_t cl = t.len;
        if (t.cls == 3 && t.cons && t.tag >= 0x20202020ull) {
            uint8_t nm[5] = {(uint8_t)(t.tag >> 24), (uint8_t)(t.tag >> 16), (uint8_t)(t.tag >> 8), (uint8_t)t.tag, 0};
            if (g7be_4cc_ok(nm)) g7be_lp_prop(lp, (const char *)nm, c, cl, depth); else g7be_lp_walk(lp, c, cl, depth + 1);
        } else if (t.cons) {
            G7BeTlv f;
            if (t.cls == 0 && t.tag == 0x10 && !g7be_der_hdr(c, cl, &f) && f.cls == 0 && f.tag == 0x16 && f.len == 4) {   /* SEQUENCE { IA5String 4CC, ... } */
                const uint8_t *s = c + f.hdr;
                if (!memcmp(s, "IM4M", 4)) lp->magic_m = 1; else if (!memcmp(s, "IM4P", 4)) lp->magic_p = 1; else if (!memcmp(s, "IMG4", 4)) lp->magic_g = 1;
                else if (g7be_4cc_ok(s) && f.hdr + f.len < cl) { char nm[5]; memcpy(nm, s, 4); nm[4] = 0; g7be_lp_prop(lp, nm, c, cl, depth); off += t.hdr + t.len; continue; }
            }
            g7be_lp_walk(lp, c, cl, depth + 1);
        } else if (t.cls == 0 && t.tag == 4 && cl >= 4 && c[0] == 0x30 && depth < 6) {   /* OCTET STRING holding exactly one SEQUENCE (the IM4P payload) */
            G7BeTlv in;
            if (!g7be_der_hdr(c, cl, &in) && in.hdr + in.len == cl) { const char *keep = lp->err; g7be_lp_walk(lp, c, cl, depth + 1); if (!keep) lp->err = NULL; }   /* a payload that is not DER is not an error of the file */
        }
        off += t.hdr + t.len;
    }
}
/* what the file is and whether it parsed: out gets "ok" or "fail(<reason>)" */
static void g7be_lp_decode(G7BeLp *lp, const uint8_t *b, size_t n, char *out, size_t cap) {
    memset(lp, 0, sizeof *lp);
    if (!n) { snprintf(out, cap, "fail(empty)"); return; }
    if (b[0] != 0x30) { snprintf(out, cap, "fail(not-der)"); return; }
    g7be_lp_walk(lp, b, n, 0);
    if (lp->err) snprintf(out, cap, "fail(%s)", lp->err);
    else if (!lp->magic_m && !lp->magic_p && !lp->magic_g) snprintf(out, cap, "fail(no-image4-magic)");
    else snprintf(out, cap, "ok");
}
static void g7be_lp_fmt(const G7BeLpv *v, int want_bool, char *o, size_t cap) {
    if (!v->kind) snprintf(o, cap, "absent");
    else if (v->kind == 1 || (want_bool && v->kind == 2 && v->val <= 1)) snprintf(o, cap, "%s", v->val ? "true" : "false");
    else if (v->kind == 2) snprintf(o, cap, v->val < 10 ? "%llu" : "0x%llx", (unsigned long long)v->val);
    else snprintf(o, cap, "present(non-numeric)");
}
/* the stored bytes of a small file (<= max), no decryption: *crypto = 1 when an extent has a non-zero crypto id. Returns a malloc'd buffer (size bytes, never larger than the file) or NULL. */
static int g7be_ext_crypto(const G7BeFs *f, uint64_t id, size_t *ne) {
    G7BeExt key = {id, 0, 0, 0, 0}; size_t lo = 0, hi = f->nex; int cr = 0; if (ne) *ne = 0;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (g7be_cmp_ext(&f->ex[m], &key) < 0) lo = m + 1; else hi = m; }
    for (size_t i = lo; i < f->nex && f->ex[i].id == id; i++) { if (f->ex[i].crypto) cr = 1; if (ne) (*ne)++; }
    return cr;
}
static uint8_t *g7be_file_load(G7BeCtx *c, const G7BeNx *nx, const G7BeFs *f, uint64_t id, uint64_t max, size_t *n, int *crypto) {
    const G7BeIno *in = g7be_ino(f, id); *n = 0; *crypto = 0;
    if (!in || in->size > max) return NULL;
    *crypto = g7be_ext_crypto(f, id, NULL);
    size_t sz = (size_t)in->size; uint8_t *b = calloc(1, sz ? sz : 1); size_t cov = 0;
    if (!b) return NULL;
    if (sz && g7be_file_range(c, nx, f, id, 0, sz, b, &cov)) { free(b); return NULL; }
    *n = sz; return b;
}
static void g7be_lp_fields(G7BeCtx *c, const G7BeWalk *w, const G7BeFs *f, const G7BeDrec *d, unsigned idx) {
    const char *nm = f->names + d->noff; size_t nl = d->nlen;
    const char *kind = (nl > 10 && strstr(nm, ".recovery.")) ? "recovery" : (nl > 5 && !strcmp(nm + nl - 5, ".img4")) ? "normal" : "index";   /* the normal-boot policy has no ".recovery." in its name */
    size_t n; int cr; uint8_t *b = g7be_file_load(c, w->nx, f, d->child, G7BE_FILE_HASH_MAX, &n, &cr);
    const G7BeIno *in = g7be_ino(f, d->child);
    char parse[48]; G7BeLp *lp = calloc(1, sizeof *lp);
    if (!lp) { free(b); return; }
    if (!b) snprintf(parse, sizeof parse, "fail(unreadable)");
    else if (cr) snprintf(parse, sizeof parse, "fail(encrypted)");
    else g7be_lp_decode(lp, b, n, parse, sizeof parse);
    char v[16][40]; for (int i = 0; i < 16; i++) g7be_lp_fmt(&lp->w[i], i >= 3 && i <= 8, v[i], sizeof v[i]);
    char keys[G7BE_LP_KEYS * 5 + 8] = ""; size_t kl = 0;
    for (int i = 0; i < lp->nkeys; i++) kl += (size_t)snprintf(keys + kl, sizeof keys - kl, "%s%s", i ? "," : "", lp->keys[i]);
    if (lp->keys_more && kl + 4 < sizeof keys) snprintf(keys + kl, sizeof keys - kl, ",...");
    #define LPP(i) (lp->w[i].kind ? "present" : "absent")
    g7be_emit(c, "localpolicy-fields part=%s vol=%u idx=%u file=%s size=%llu parse=%s sip0=%s sip1=%s sip2=%s sip3=%s smb0=%s smb1=%s smb2=%s smb3=%s smb4=%s lobo=%s hrlp=%s coih=%s auxi=%s auxp=%s auxr=%s auxu=%s keys=%s",
              w->tag, w->vol, idx, kind, (unsigned long long)(in ? in->size : 0), parse, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], LPP(11), LPP(12), LPP(13), LPP(14), LPP(15), keys);
    #undef LPP
    free(lp); free(b);
}
static void g7be_lp_dir(G7BeCtx *c, G7BeWalk *w, const G7BeFs *f, uint64_t dirid, const char *path) {
    unsigned fi = 0;
    for (size_t i = g7be_first_child(f, dirid); i < f->ndr && f->dr[i].parent == dirid; i++) {
        const G7BeDrec *d = &f->dr[i]; if (d->dtype == 4) continue;
        char q[1100], pp[1000], txt[400]; snprintf(pp, sizeof pp, "%s/%.*s", path, (int)d->nlen, f->names + d->noff); g7be_q(q, sizeof q, (const uint8_t *)pp, strlen(pp));
        g7be_file_hash(c, w->nx, f, d->child, txt, sizeof txt);
        g7be_emit(c, "localpolicy part=%s vol=%u path=%s %s", w->tag, w->vol, q, txt);
        g7be_lp_fields(c, w, f, d, fi++);
    }
}
static void g7be_dfs(G7BeCtx *c, G7BeWalk *w, const G7BeFs *f, uint64_t dirid, char *path, size_t plen, unsigned depth) {
    if (depth > 10 || w->visited > f->ndr + 8) return;
    for (size_t i = g7be_first_child(f, dirid); i < f->ndr && f->dr[i].parent == dirid; i++) {
        const G7BeDrec *d = &f->dr[i]; w->visited++;
        size_t nl = d->nlen; if (plen + nl + 2 >= 1000) continue;
        path[plen] = '/'; memcpy(path + plen + 1, f->names + d->noff, nl); path[plen + 1 + nl] = 0;
        if (w->emit) {
            int force = depth < 3 || (nl >= 14 && !memcmp(f->names + d->noff + nl - 14, "BaseSystem.dmg", 14));   /* never lose the top directories, the boot/<hash> directories or a BaseSystem file to the line cap */
            if (w->emitted < G7BE_DIR_LINES || force) {
                const G7BeIno *in = g7be_ino(f, d->child); char q[1100], sz[40] = "";
                g7be_q(q, sizeof q, (const uint8_t *)path, strlen(path));
                char xi[640] = "";
                if (d->dtype != 4 && in) snprintf(sz, sizeof sz, " size=%llu", (unsigned long long)in->size);
                if (d->dtype != 4 && in && (in->size == 0 || d->dtype == 10 || in->xa_decmpfs || in->xa_rsrc)) {   /* why a file shows 0 B / what a link points at: inode kind, flags, whether a data stream exists, xattr names [I] */
                    char tq[220] = ""; if (in->sym_off != 0xFFFFFFFFu) g7be_q(tq, sizeof tq, (const uint8_t *)f->names + in->sym_off, in->sym_len > 200 ? 200 : in->sym_len);
                    snprintf(xi, sizeof xi, " inode_mode=0%o inode_flags=0x%llx dstream=%s uncompressed=%llu xattrs=%u decmpfs=%d decmpfs_type=%u decmpfs_size=%llu xattr_stream=%d rsrcfork=%d symlink_xattr=%d%s%s", (unsigned)in->mode, (unsigned long long)in->flags, in->has_dstream ? "yes" : "no", (unsigned long long)in->uncompressed, (unsigned)in->n_xattr, in->xa_decmpfs, (unsigned)in->cmp_type, (unsigned long long)in->cmp_size, in->xa_stream, in->xa_rsrc, in->xa_symlink, tq[0] ? " target=" : "", tq);
                }
                g7be_emit(c, "apfs-dir part=%s vol=%u depth=%u kind=%c%s%s path=%s", w->tag, w->vol, depth + 1, d->dtype == 4 ? 'd' : d->dtype == 10 ? 'l' : d->dtype == 8 ? 'f' : '?', sz, xi, q);
                w->emitted++;
            } else w->trunc_lines = 1;
        }
        if (d->dtype != 4 && w->emit) {
            char q2[1100]; g7be_q(q2, sizeof q2, (const uint8_t *)path, strlen(path));
            if (nl >= 14 && !memcmp(f->names + d->noff + nl - 14, "BaseSystem.dmg", 14)) {   /* the Recovery image: the entry itself, and what a link resolves to inside this volume */
                g7be_image_probe(c, w->nx, f, d->child, w->tag, w->vol, q2, d->dtype == 10 ? "link" : "file");
                if (d->dtype != 10 && c->nimg < 16) { G7BeImg *im = &c->img[c->nimg]; memset(im, 0, sizeof *im);
                    if (g7be_parse_boot_path(path, im->dir, im->hash)) { snprintf(im->part, sizeof im->part, "%s", w->tag); im->vol = w->vol; const G7BeIno *ii = g7be_ino(f, d->child);
                        if (ii) { im->logical = ii->size ? ii->size : ii->cmp_size ? ii->cmp_size : ii->uncompressed; snprintf(im->loc, sizeof im->loc, "%s", ii->has_dstream ? "extents" : ii->xa_decmpfs ? "compressed-decmpfs" : "no-data"); } c->nimg++; } }
                if (d->dtype == 10) { const G7BeIno *li = g7be_ino(f, d->child);
                    if (li && li->sym_off != 0xFFFFFFFFu) { char tgt[420]; snprintf(tgt, sizeof tgt, "%.*s", (int)(li->sym_len < 400 ? li->sym_len : 400), f->names + li->sym_off); uint8_t tt = 0; uint64_t r = g7be_resolve(f, dirid, tgt, 0, &tt);
                        if (r && tt != 10) g7be_image_probe(c, w->nx, f, r, w->tag, w->vol, q2, "link-target"); else g7be_emit(c, "recovery-image part=%s vol=%u role=link-target path=%s status=target-not-in-this-volume", w->tag, w->vol, q2); } }
            }
            if (d->dtype == 10 && c->nlnk < 16 && strstr(path, "Recovery")) { const G7BeIno *li = g7be_ino(f, d->child); G7BeLnk *lk = &c->lnk[c->nlnk]; memset(lk, 0, sizeof *lk);
                if (li && li->sym_off != 0xFFFFFFFFu) { snprintf(lk->part, sizeof lk->part, "%s", w->tag); snprintf(lk->path, sizeof lk->path, "%.190s", path); snprintf(lk->target, sizeof lk->target, "%.*s", (int)(li->sym_len < 130 ? li->sym_len : 130), f->names + li->sym_off); c->nlnk++; } }
            if (g7be_name_is(f->names + d->noff, nl, "restore.log")) g7be_update_file(c, w->nx, f, d->child, w->tag, w->vol, q2, 1);
            else if (g7be_name_is(f->names + d->noff, nl, "last_update_result.plist")) g7be_update_file(c, w->nx, f, d->child, w->tag, w->vol, q2, 0);
        }
        if (d->dtype == 4) {
            if (nl == 11 && !memcmp(f->names + d->noff, "LocalPolicy", 11)) { w->lp_dirs++; g7be_lp_dir(c, w, f, d->child, path); }
            g7be_dfs(c, w, f, d->child, path, plen + 1 + nl, depth + 1);
        }
        path[plen] = 0;
    }
}

static void g7be_safe_name(char *s) { for (; *s; s++) if (!((*s >= '0' && *s <= '9') || (*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || *s == '-' || *s == '_' || *s == '.')) *s = '?'; }   /* names that go into a candidate PATH keep plain characters only */
static void g7be_preboot_scan(G7BeCtx *c, const G7BeFs *f, const char *tag, unsigned vol) {
    for (size_t i = g7be_first_child(f, 2); i < f->ndr && f->dr[i].parent == 2 && c->npb < 16; i++) {
        const G7BeDrec *d = &f->dr[i]; if (d->dtype != 4 || d->nlen != 36) continue;
        G7BePb *pb = &c->pb[c->npb]; memset(pb, 0, sizeof *pb); snprintf(pb->part, sizeof pb->part, "%s", tag); pb->vol = vol; snprintf(pb->dir, sizeof pb->dir, "%.36s", f->names + d->noff); g7be_safe_name(pb->dir);
        uint8_t dt; uint64_t bd = g7be_child_named(f, d->child, "boot", 4, &dt);
        if (bd && dt == 4) for (size_t j = g7be_first_child(f, bd); j < f->ndr && f->dr[j].parent == bd && pb->nboot < 4; j++) {
            const G7BeDrec *h = &f->dr[j]; if (h->dtype != 4 || !g7be_is_boot_hash(f->names + h->noff, h->nlen)) continue;
            unsigned k = pb->nboot++; snprintf(pb->hash[k], sizeof pb->hash[k], "%.*s", h->nlen < 99 ? (int)h->nlen : 99, f->names + h->noff); g7be_safe_name(pb->hash[k]);
            uint64_t r = g7be_resolve(f, h->child, "usr/standalone/firmware/arm64eBaseSystem.dmg", 0, &dt);
            if (r) { const G7BeIno *in = g7be_ino(f, r); pb->dmg[k] = 1; pb->dmgsize[k] = in ? in->size : 0; }
        }
        uint64_t lp = g7be_child_named(f, d->child, "LocalPolicy", 11, &dt);
        if (lp && dt == 4) for (size_t j = g7be_first_child(f, lp); j < f->ndr && f->dr[j].parent == lp; j++) pb->lp_files++;
        c->npb++;
    }
}
/* ---- Data volume: TARGETED read-only diagnostics lookup (role 0x40). The volume is NOT enumerated: fixed paths are resolved by directory-record lookup from the root, a few directories are listed,
   and the text of a few log/report files is shown. Own line budget (G7BE_DATA_LINES + a priority reserve + a text-line budget) so the system/preboot output cannot starve it and the reverse; the end lines say
   what was cut. Only pread() on the O_RDONLY descriptors, same as everything in this file. File data is read as STORED (no decryption, no decompression): a file whose extents carry a crypto id is only
   hashed (first 64 KiB), never shown. [I] crypto id 0 = not encrypted, as remembered from the APFS reference; whether this guest's Data volume is encrypted is UNKNOWN until the run (the begin line prints the volume flags). */
#define G7BE_DATA_LINES 3000u
#define G7BE_DATA_PRIO_RESERVE 1500u
#define G7BE_DATA_TEXT_LINES 12000u
#define G7BE_DATA_FILE_TEXT (192u << 10)
#define G7BE_DATA_HALF (96u << 10)
#define G7BE_DATA_TEXT_TOTAL (2u << 20)
#define G7BE_DATA_CHUNK 360u   /* raw bytes of one source line per text output line; the escaped chunk may be up to 4x as long */
#define G7BE_DATA_FULL_HASH_MAX (32u << 20)    /* a file is hashed completely (all stored bytes) up to this size ... */
#define G7BE_DATA_FULL_HASH_TOTAL (128u << 20) /* ... and up to this much in all, so the 512 MiB read budget is not eaten by hashing */
#define G7BE_DATA_HASH_BYTES (64u << 10)
#define G7BE_DATA_HASH_FILES 300u
#define G7BE_DATA_ENTRIES 40000u
#define G7BE_DATA_PER_PATH 700u   /* ordinary entry lines per listed top path: one huge directory cannot starve the others (highlighted names are exempt) */
typedef struct { char *path; uint64_t id; uint8_t dtype; int rank; int plain_log; size_t ord; unsigned top; } G7BeDe;
typedef struct {
    G7BeCtx *c; const G7BeNx *nx; const G7BeFs *f; const char *tag; unsigned vol;
    unsigned lines, text_lines, textsums, files_seen, enc, plain, dropped, hash_done, entries_dropped, cur_top, per_top[16], path_cap_hits; int cap_hit, text_cap_hit, text_budget_hit;
    uint64_t bytes_read, text_bytes, full_hash_bytes; G7BeDe *e; size_t ne, ce;
} G7BeData;
static const char *const g7be_hl_names[] = {"windowserver", "setup assistant", "setupassistant", "loginwindow", "watchdog", "jetsamevent", "panic", "kernel", ".ips", ".crash", ".diag", ".spin", ".hang", ".stackshot", NULL};
static int g7be_hl_rank(const char *n, size_t nl) { for (int i = 0; g7be_hl_names[i]; i++) if (g7be_ci_has(n, nl, g7be_hl_names[i])) return i; return -1; }
static void g7be_dd_line(G7BeData *D, int kind, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void g7be_dd_line(G7BeData *D, int kind, const char *fmt, ...) {   /* kind 0 = normal, 1 = priority (own reserve), 2 = text, 3 = always (begin/end/summary), 4 = per-file text summary (never dropped, counted as a text line) */
    if (kind == 0 && D->lines >= G7BE_DATA_LINES) { D->cap_hit = 1; D->dropped++; return; }
    if (kind == 1 && D->lines >= G7BE_DATA_LINES + G7BE_DATA_PRIO_RESERVE) { D->cap_hit = 1; D->dropped++; return; }
    if (kind == 2) { if (D->text_lines >= G7BE_DATA_TEXT_LINES) { D->text_cap_hit = 1; return; } D->text_lines++; } else if (kind == 4) { D->text_lines++; D->textsums++; } else D->lines++;
    D->c->data_lines++;
    fputs("g7-bootenv: ", D->c->out);
    va_list ap; va_start(ap, fmt); vfprintf(D->c->out, fmt, ap); va_end(ap);
    fputc('\n', D->c->out);
}
static int g7be_dd_push(G7BeData *D, const char *path, uint64_t id, uint8_t dtype, int rank, int plain) {
    if (D->ne >= G7BE_DATA_ENTRIES) { D->entries_dropped++; return -1; }
    if (g7be_grow((void **)&D->e, &D->ce, D->ne, sizeof *D->e, G7BE_DATA_ENTRIES)) { D->entries_dropped++; return -1; }
    char *cp = strdup(path); if (!cp) { D->entries_dropped++; return -1; }
    G7BeDe *e = &D->e[D->ne++]; e->path = cp; e->id = id; e->dtype = dtype; e->rank = rank; e->plain_log = plain; e->ord = D->ne - 1; e->top = D->cur_top; return 0;
}
static int g7be_name_has_suffix(const char *n, size_t nl, const char *suf) { size_t sl = strlen(suf); return nl >= sl && !strncasecmp(n + nl - sl, suf, sl); }
/* the plain-text logs worth showing from /private/var/log: system.log, install.log, wifi.log, any *.log (and rotated *.log.N); *.asl is binary (size only) */
static int g7be_is_plain_log(const char *n, size_t nl) {
    if (g7be_name_has_suffix(n, nl, ".asl") || g7be_name_has_suffix(n, nl, ".gz") || g7be_name_has_suffix(n, nl, ".bz2") || g7be_name_has_suffix(n, nl, ".tracev3")) return 0;
    if (g7be_name_has_suffix(n, nl, ".log")) return 1;
    for (size_t i = 0; i + 5 <= nl; i++) if (!memcmp(n + i, ".log.", 5)) { for (size_t k = i + 5; k < nl; k++) if (n[k] < '0' || n[k] > '9') return 0; return 1; }
    return 0;
}
/* collect the entries of dir (non-recursive down to maxdepth) */
static void g7be_dd_collect(G7BeData *D, uint64_t dir, const char *path, unsigned depth, unsigned maxdepth, int logs_dir) {
    const G7BeFs *f = D->f; size_t pl = strlen(path);
    for (size_t i = g7be_first_child(f, dir); i < f->ndr && f->dr[i].parent == dir; i++) {
        const G7BeDrec *d = &f->dr[i]; char cp[1000]; if (pl + d->nlen + 2 >= sizeof cp) continue;
        memcpy(cp, path, pl); cp[pl] = '/'; memcpy(cp + pl + 1, f->names + d->noff, d->nlen); cp[pl + 1 + d->nlen] = 0;
        int rank = g7be_hl_rank(f->names + d->noff, d->nlen), plain = logs_dir && depth == 0 && d->dtype != 4 && d->dtype != 10 && g7be_is_plain_log(f->names + d->noff, d->nlen);
        g7be_dd_push(D, cp, d->child, d->dtype, rank, plain);
        if (d->dtype == 4 && depth + 1 < maxdepth) g7be_dd_collect(D, d->child, cp, depth + 1, maxdepth, logs_dir);
    }
}
typedef struct { uint64_t files, dirs, bytes, tfiles, tbytes; unsigned visits; int cut; } G7BeDdCount;
static void g7be_dd_count(const G7BeFs *f, uint64_t dir, unsigned depth, G7BeDdCount *k) {
    for (size_t i = g7be_first_child(f, dir); i < f->ndr && f->dr[i].parent == dir; i++) {
        const G7BeDrec *d = &f->dr[i]; if (++k->visits > 400000u) { k->cut = 1; return; }
        if (d->dtype == 4) { k->dirs++; if (depth < 6) g7be_dd_count(f, d->child, depth + 1, k); else k->cut = 1; }
        else { const G7BeIno *in = g7be_ino(f, d->child); uint64_t sz = in ? (in->size ? in->size : in->uncompressed) : 0; k->files++; k->bytes += sz;
               if (g7be_name_has_suffix(f->names + d->noff, d->nlen, ".tracev3")) { k->tfiles++; k->tbytes += sz; } }
    }
}
/* LOSSLESS text escape of ln[off, off+len): '\' -> \\, every byte < 0x20 or >= 0x7F -> \xHH (lowercase; CR and TAB included, the line break itself is implied by the line structure), and the ':' that would complete the text
   "g7-bootenv:" -> \x3a, so no content line can ever contain the line prefix (and the content only ever follows the " :: " marker). o needs 4*len+1 bytes. Reversible by tools/g7-diag-reassemble.py. */
static void g7be_dd_esc(const uint8_t *ln, size_t off, size_t len, char *o) {
    size_t k = 0;
    for (size_t i = off; i < off + len; i++) {
        uint8_t ch = ln[i];
        if (ch == '\\') { o[k++] = '\\'; o[k++] = '\\'; }
        else if (ch < 0x20 || ch >= 0x7F || (ch == ':' && i >= 10 && !memcmp(ln + i - 10, "g7-bootenv", 10))) { snprintf(o + k, 5, "\\x%02x", ch); k += 4; }
        else o[k++] = (char)ch;
    }
    o[k] = 0;
}
typedef struct { size_t lines, parts, bytes; int stop, final_nl; } G7BeTx;   /* per file: source lines and output parts emitted, source bytes covered (line + its '\n'), budget stop, did the last line end in '\n' */
/* every source line (also an empty one) becomes one output line, or N lines "part=i/N" when longer than G7BE_DATA_CHUNK; a line is emitted whole or not at all (the text-line budget stops the section, tx->stop) */
static void g7be_dd_text(G7BeData *D, const char *shortq, const uint8_t *b, size_t n, const char *tagn, G7BeTx *tx) {
    size_t ls = 0, ln = 1; char t[4 * G7BE_DATA_CHUNK + 1]; const char *tg = tagn ? tagn : "";
    if (n) tx->final_nl = b[n - 1] == '\n';
    for (size_t i = 0; i <= n && !tx->stop; i++) {
        if (i == n || b[i] == '\n') {
            size_t l = i - ls; int term = i < n;
            if (!term && l == 0) break;
            unsigned np = l ? (unsigned)((l + G7BE_DATA_CHUNK - 1) / G7BE_DATA_CHUNK) : 1u;
            if (D->text_lines + np > G7BE_DATA_TEXT_LINES) { D->text_cap_hit = 1; tx->stop = 1; break; }
            for (unsigned p = 0; p < np; p++) {
                size_t off = (size_t)p * G7BE_DATA_CHUNK, pl = l - off < G7BE_DATA_CHUNK ? l - off : G7BE_DATA_CHUNK;
                g7be_dd_esc(b + ls, off, pl, t);
                if (np == 1) g7be_dd_line(D, 2, "data-diag-text file=%s n=%s%zu :: %s", shortq, tg, ln, t);
                else g7be_dd_line(D, 2, "data-diag-text file=%s n=%s%zu part=%u/%u :: %s", shortq, tg, ln, p + 1, np, t);
            }
            tx->lines++; tx->parts += np; tx->bytes += l + (term ? 1u : 0u); ln++; ls = i + 1;
        }
    }
}
/* read the stored bytes of a file's range; returns 0 and bytes_read updated, -1 on failure / incomplete extents */
static int g7be_dd_range(G7BeData *D, uint64_t id, uint64_t off, size_t len, uint8_t *buf) {
    size_t cov = 0; if (g7be_file_range(D->c, D->nx, D->f, id, off, len, buf, &cov) || cov < len) return -1;
    D->bytes_read += len; return 0;
}
/* SHA-256 over ALL stored bytes of the file (not only what is shown), read piece by piece (64 KiB buffer); every byte read is counted in bytes_read and in the shared I/O budget (g7be_rd). Bounded: files over
   G7BE_DATA_FULL_HASH_MAX, or beyond the G7BE_DATA_FULL_HASH_TOTAL of this run, are not hashed and the text says so. */
static void g7be_dd_fullsha(G7BeData *D, uint64_t id, uint64_t size, char *out, size_t cap) {
    if (size > G7BE_DATA_FULL_HASH_MAX) { snprintf(out, cap, "skipped(file-larger-than-%u)", G7BE_DATA_FULL_HASH_MAX); return; }
    if (D->full_hash_bytes + size > G7BE_DATA_FULL_HASH_TOTAL) { snprintf(out, cap, "skipped(hash-budget-%u)", G7BE_DATA_FULL_HASH_TOTAL); return; }
    uint8_t *pb = malloc(64u << 10); if (!pb) { snprintf(out, cap, "unavailable(no-memory)"); return; }
    G7BeSha sh; g7be_sha_init(&sh); D->full_hash_bytes += size; int bad = 0;
    for (uint64_t o = 0; o < size && !bad; ) { size_t t = size - o < (64u << 10) ? (size_t)(size - o) : (64u << 10); if (g7be_dd_range(D, id, o, t, pb)) bad = 1; else { g7be_sha_add(&sh, pb, t); o += t; } }
    free(pb);
    if (bad) snprintf(out, cap, "unavailable(read-failed)"); else g7be_sha_done(&sh, out);
}
static void g7be_dd_emit(G7BeData *D, const G7BeDe *e, int prio) {
    const G7BeFs *f = D->f; const G7BeIno *in = g7be_ino(f, e->id);
    const char *bn = strrchr(e->path, '/'); bn = bn ? bn + 1 : e->path;
    char pq[1100], sq[200]; g7be_q(pq, sizeof pq, (const uint8_t *)e->path, strlen(e->path)); g7be_q(sq, sizeof sq, (const uint8_t *)bn, strlen(bn) > 60 ? 60 : strlen(bn));
    char kind = e->dtype == 4 ? 'd' : e->dtype == 10 ? 'l' : e->dtype == 8 ? 'f' : '?';
    if (!in) { g7be_dd_line(D, prio ? 1 : 0, "data-diag-file path=%s kind=%c size=0 uncompressed=0 mtime_ns=0 ctime_ns=0 mode=0 crypto=n/a decmpfs=0 read=skipped(no-inode)", pq, kind); return; }
    size_t ne = 0; int cr = 0; const char *crs = "n/a";
    if (kind == 'f') { cr = g7be_ext_crypto(f, e->id, &ne); if (ne) crs = cr ? "nonzero" : "zero"; else if (in->xa_decmpfs && in->rsrc_oid) { cr = g7be_ext_crypto(f, in->rsrc_oid, &ne); if (ne) crs = cr ? "nonzero" : "zero"; } }
    int selected = e->rank >= 0 || e->plain_log; char rd[96] = ""; int budget_cut = 0; uint8_t *buf = NULL; size_t bn_ = 0, tail_n = 0; uint8_t *tail = NULL; uint64_t omitted = 0; char hx[96] = "";
    if (kind != 'f') snprintf(rd, sizeof rd, "skipped(%s)", kind == 'd' ? "directory" : kind == 'l' ? "symlink" : "special");
    else {
        D->files_seen++;
        if (cr) { D->enc++; snprintf(rd, sizeof rd, "skipped(encrypted)");
            if ((selected || D->hash_done < G7BE_DATA_HASH_FILES) && in->size && in->has_dstream) { size_t hl = in->size < G7BE_DATA_HASH_BYTES ? (size_t)in->size : G7BE_DATA_HASH_BYTES; uint8_t *hb = malloc(hl);
                if (hb) { if (!g7be_dd_range(D, e->id, 0, hl, hb)) { char sh[65]; g7be_sha_hex(hb, hl, sh); snprintf(hx, sizeof hx, " stored_sha256_64k=%s", sh); D->hash_done++; } free(hb); } } }
        else {
            if (ne) D->plain++;
            if (in->xa_decmpfs && !in->has_dstream) snprintf(rd, sizeof rd, "skipped(decmpfs_type=%u)", (unsigned)in->cmp_type);   /* no decompressor in this read-only exporter */
            else if (g7be_name_has_suffix(bn, strlen(bn), ".asl")) snprintf(rd, sizeof rd, "skipped(binary-asl)");
            else if (!selected) snprintf(rd, sizeof rd, "skipped(not-selected)");
            else if (!in->has_dstream || !ne) snprintf(rd, sizeof rd, in->size ? "skipped(no-extents)" : "ok");
            else if (!in->size) snprintf(rd, sizeof rd, "ok");
            else {
                uint64_t want = in->size <= G7BE_DATA_FILE_TEXT ? in->size : G7BE_DATA_FILE_TEXT, rem = G7BE_DATA_TEXT_TOTAL - D->text_bytes;
                if (rem < 16384) { D->text_budget_hit = 1; snprintf(rd, sizeof rd, "skipped(text-budget)"); }
                else {
                    int cut = 0; if (want > rem) { want = rem; cut = 1; budget_cut = 1; D->text_budget_hit = 1; }
                    size_t head = (size_t)(in->size <= G7BE_DATA_FILE_TEXT || cut ? want : G7BE_DATA_HALF);
                    if (head > in->size) head = (size_t)in->size;
                    buf = malloc(head ? head : 1); bn_ = head;
                    if (!buf || g7be_dd_range(D, e->id, 0, head, buf)) { snprintf(rd, sizeof rd, "skipped(read-failed)"); free(buf); buf = NULL; }
                    else {
                        size_t chk = head < 4096 ? head : 4096, bad = 0; int nul = 0; for (size_t i = 0; i < chk; i++) { uint8_t ch = buf[i]; if (!ch) nul = 1; if ((ch < 9) || (ch > 13 && ch < 32) || ch == 127) bad++; }
                        if (nul || bad * 10 > chk * 3) { snprintf(rd, sizeof rd, "skipped(binary)"); free(buf); buf = NULL; }
                        else {
                            D->text_bytes += head;
                            if (in->size > G7BE_DATA_FILE_TEXT && !cut) {
                                tail_n = G7BE_DATA_HALF; tail = malloc(tail_n); omitted = in->size - head - tail_n;
                                if (tail && g7be_dd_range(D, e->id, in->size - tail_n, tail_n, tail)) { free(tail); tail = NULL; tail_n = 0; omitted = in->size - head; } else if (tail) D->text_bytes += tail_n;
                            } else if (in->size > head) omitted = in->size - head;
                            snprintf(rd, sizeof rd, "ok");
                        }
                    }
                }
            }
        }
    }
    g7be_dd_line(D, prio ? 1 : 0, "data-diag-file path=%s kind=%c size=%llu uncompressed=%llu mtime_ns=%llu ctime_ns=%llu mode=0%o crypto=%s decmpfs=%u read=%s pclass=%u%s", pq, kind, (unsigned long long)in->size, (unsigned long long)in->uncompressed,
                (unsigned long long)in->mtime, (unsigned long long)in->ctime, (unsigned)in->mode & 07777u, crs, in->xa_decmpfs ? (unsigned)in->cmp_type : 0u, rd, in->pclass, hx);
    if (buf) {
        G7BeTx tx; memset(&tx, 0, sizeof tx); tx.final_nl = 1;
        g7be_dd_text(D, sq, buf, bn_, NULL, &tx);
        if (omitted) g7be_dd_line(D, 2, "data-diag-text file=%s n=- :: [%llu stored bytes not shown (head %zu + tail %zu of %llu)]", sq, (unsigned long long)omitted, bn_, tail_n, (unsigned long long)in->size);
        if (tail && !tx.stop) { size_t s0 = 0; while (s0 < tail_n && tail[s0] != '\n') s0++; if (s0 < tail_n) s0++; g7be_dd_text(D, sq, tail + s0, tail_n - s0, "t", &tx); }
        char fsha[96];
        if (!omitted) g7be_sha_hex(buf, bn_, fsha); else g7be_dd_fullsha(D, e->id, in->size, fsha, sizeof fsha);
        const char *cs = (tx.stop || budget_cut) ? "no(budget)" : !omitted ? "yes" : tail_n ? "no(head+tail)" : "no(head)";
        g7be_dd_line(D, 4, "data-diag-textsum file=%s path=%s size=%llu bytes_emitted=%zu lines=%zu complete=%s sha256=%s parts_total=%zu final_newline=%s", sq, pq, (unsigned long long)in->size, tx.bytes, tx.lines, cs, fsha, tx.parts,
                     !strcmp(cs, "yes") ? (tx.final_nl ? "yes" : "no") : "n/a");
    }
    free(buf); free(tail);
}
static int g7be_dd_cmp(const void *a, const void *b) { const G7BeDe *x = a, *y = b; if (x->rank != y->rank) return x->rank < y->rank ? -1 : 1; return x->ord < y->ord ? -1 : x->ord > y->ord; }
static void g7be_dd_path_line(G7BeData *D, const char *path, uint64_t id, uint8_t dt, int found) {
    char pq[1100]; g7be_q(pq, sizeof pq, (const uint8_t *)path, strlen(path));
    if (!found) { g7be_dd_line(D, 1, "data-diag-path path=%s status=missing", pq); return; }
    const G7BeIno *in = g7be_ino(D->f, id);
    g7be_dd_line(D, 1, "data-diag-path path=%s status=present kind=%c size=%llu mtime_ns=%llu ctime_ns=%llu mode=0%o", pq, dt == 4 ? 'd' : dt == 10 ? 'l' : 'f', (unsigned long long)(in ? in->size : 0),
                 (unsigned long long)(in ? in->mtime : 0), (unsigned long long)(in ? in->ctime : 0), in ? (unsigned)in->mode & 07777u : 0u);
}
/* f = the already built index of the Data volume (fs tree of the volume's current xid). Prints everything; never fails the export. */
static void g7be_data_diag(G7BeCtx *c, const G7BeNx *nx, const G7BeFs *f, const char *tag, unsigned vol) {
    G7BeData D; memset(&D, 0, sizeof D); D.c = c; D.nx = nx; D.f = f; D.tag = tag; D.vol = vol;
    static const struct { const char *path; unsigned depth; int mode; } P[] = {   /* mode: 0 list, 1 count only (+ tracev3 totals), 2 stat only, 3 count + list, 4 logs dir (list + plain-text logs) */
        {"/Library/Logs/DiagnosticReports", 2, 0}, {"/private/var/log", 2, 4},
        {"/private/var/db/diagnostics", 3, 3}, {"/private/var/db/uuidtext", 0, 1},
        {"/private/var/db/.AppleSetupDone", 0, 2}, {"/private/var/db/.RunLanguageChooserToo", 0, 2}, {"/private/var/db/.SetupRegComplete", 0, 2},
        {"/Library/Logs", 1, 0}, {"/private/var/log/DiagnosticMessages", 0, 2}, {"/private/var/db/ConfigurationProfiles", 0, 2}};
    char ws[1100];
    for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) {
        uint8_t dt = 0; uint64_t id = g7be_resolve(f, 2, P[i].path, 0, &dt);
        g7be_dd_path_line(&D, P[i].path, id, dt, id != 0);
        if (!id || dt != 4) continue;
        if (P[i].mode == 1 || P[i].mode == 3) {
            G7BeDdCount k; memset(&k, 0, sizeof k); g7be_dd_count(f, id, 0, &k); char pq[1100]; g7be_q(pq, sizeof pq, (const uint8_t *)P[i].path, strlen(P[i].path));
            g7be_dd_line(&D, 1, "data-diag-count path=%s files=%llu dirs=%llu total_size=%llu tracev3_files=%llu tracev3_size=%llu counted_all=%s", pq, (unsigned long long)k.files, (unsigned long long)k.dirs, (unsigned long long)k.bytes, (unsigned long long)k.tfiles, (unsigned long long)k.tbytes, k.cut ? "no(cut)" : "yes");
        }
        if (P[i].mode == 0 || P[i].mode == 3 || P[i].mode == 4) { snprintf(ws, sizeof ws, "%s", P[i].path); D.cur_top = (unsigned)i; g7be_dd_collect(&D, id, ws, 0, P[i].depth, P[i].mode == 4); }
    }
    size_t n = D.ne; G7BeDe *sorted = D.ne ? malloc(D.ne * sizeof *sorted) : NULL;
    if (sorted) {
        size_t k = 0; for (size_t i = 0; i < n; i++) if (D.e[i].rank >= 0) sorted[k++] = D.e[i];
        size_t nh = k; qsort(sorted, nh, sizeof *sorted, g7be_dd_cmp);   /* highlighted names first, in the order of the keyword list; discovery order breaks ties */
        for (size_t i = 0; i < nh; i++) g7be_dd_emit(&D, &sorted[i], 1);
        for (size_t i = 0; i < n; i++) if (D.e[i].rank < 0) { unsigned t = D.e[i].top & 15u; if (D.per_top[t] >= G7BE_DATA_PER_PATH) { D.path_cap_hits++; D.cap_hit = 1; D.dropped++; continue; } D.per_top[t]++; g7be_dd_emit(&D, &D.e[i], 0); }
        free(sorted);
    }
    g7be_dd_line(&D, 3, "data-diag-summary files_seen=%u encrypted=%u plain=%u text_lines=%u bytes_read=%llu textsum_files=%u full_hash_bytes=%llu", D.files_seen, D.enc, D.plain, D.text_lines, (unsigned long long)D.bytes_read, D.textsums, (unsigned long long)D.full_hash_bytes);
    g7be_dd_line(&D, 3, "data-diag-end lines=%u cap_hit=%s dropped_lines=%u per_path_cap=%u per_path_cap_hits=%u entries_collected=%zu entries_dropped=%u line_budget=%u priority_reserve=%u text_lines=%u text_cap_hit=%s text_bytes=%llu text_budget=%u text_budget_hit=%s per_file_text_cap=%u",
                 D.lines + 1, D.cap_hit ? "yes" : "no", D.dropped, G7BE_DATA_PER_PATH, D.path_cap_hits, D.ne, D.entries_dropped, G7BE_DATA_LINES, G7BE_DATA_PRIO_RESERVE, D.text_lines, D.text_cap_hit ? "yes" : "no", (unsigned long long)D.text_bytes, G7BE_DATA_TEXT_TOTAL, D.text_budget_hit ? "yes" : "no", G7BE_DATA_FILE_TEXT);
    for (size_t i = 0; i < D.ne; i++) free(D.e[i].path);
    free(D.e);
}
static void g7be_volume(G7BeCtx *c, const G7BeNx *nx, const G7BeOmap *com, const char *tag, unsigned idx, uint64_t fsoid) {
    uint64_t pa; uint8_t *b = malloc(nx->bs);
    if (!b) return;
    if (!g7be_om_find(com, fsoid, nx->xid, &pa) || g7be_blk(c, nx, pa, b) || g7be_u32(b + 32) != G7BE_APSB) {
        g7be_emit(c, "apfs-volume part=%s idx=%u fs_oid=%llu status=unresolved(omap-lookup-or-APSB-magic-failed)", tag, idx, (unsigned long long)fsoid); free(b); return;
    }
    int ck = g7be_cksum_ok(b, nx->bs); if (!ck) c->bad_cksum++;
    char uu[37], gu[37], q[1300]; uint16_t role = g7be_u16(b + 964);
    g7be_uuid(b + 240, uu); g7be_uuid(b + 1008, gu);
    size_t nl = strnlen((const char *)b + 704, 256); g7be_q(q, sizeof q, b + 704, nl);
    uint64_t fsflags = g7be_u64(b + 264), vxid = g7be_u64(b + 16), omap_oid = g7be_u64(b + 128), root_oid = g7be_u64(b + 136), nsnap = g7be_u64(b + 216);
    if (c->nvs < 32) { G7BeVs *vs = &c->vs[c->nvs++]; memset(vs, 0, sizeof *vs); snprintf(vs->part, sizeof vs->part, "%s", tag); vs->idx = idx; snprintf(vs->uuid, sizeof vs->uuid, "%s", uu); snprintf(vs->group, sizeof vs->group, "%s", gu); vs->role = role; snprintf(vs->name, sizeof vs->name, "%.*s", (int)(nl < 63 ? nl : 63), (const char *)b + 704); }
    int skip = role == 1 || role == 2 || role == 8, data = role == 0x40;   /* the Data volume is not enumerated: only the targeted lookup of g7be_data_diag() runs on it */
    g7be_emit(c, "apfs-volume part=%s idx=%u fs_oid=%llu name=%s uuid=%s role=0x%04x role_name=%s group_uuid=%s fs_flags=0x%llx features=0x%llx incompat=0x%llx files=%llu dirs=%llu snapshots=%llu xid=%llu cksum=%s listed=%s",
              tag, idx, (unsigned long long)fsoid, q, uu, role, g7be_role_name(role), gu, (unsigned long long)fsflags, (unsigned long long)g7be_u64(b + 40), (unsigned long long)g7be_u64(b + 56),
              (unsigned long long)g7be_u64(b + 184), (unsigned long long)g7be_u64(b + 192), (unsigned long long)g7be_u64(b + 216), (unsigned long long)vxid, ck ? "ok" : "BAD", skip ? "no(system-user-vm-role-not-walked)" : data ? "no(data-role-targeted-diag-only)" : "yes");
    free(b);
    if (skip) return;
    if (data) {   /* header of the targeted run: what is known about the volume BEFORE any file is read (encryption: the unencrypted flag 0x1 of fs_flags; the real answer is the per-extent crypto id printed per file) */
        g7be_emit(c, "data-diag-begin part=%s vol=%u name=%s fs_flags=0x%llx volume_unencrypted_flag=%s volume_xid=%llu container_xid=%llu xid_match=%s snapshots=%llu cksum=%s mode=targeted-paths-only read_only=yes", tag, idx, q, (unsigned long long)fsflags,
                  (fsflags & 1) ? "yes" : "no(file data is probably encrypted: only stored-byte hashes can be shown)", (unsigned long long)vxid, (unsigned long long)nx->xid, vxid <= nx->xid ? "ok" : "volume-xid-newer-than-container-xid", (unsigned long long)nsnap, ck ? "ok" : "BAD");
        if (!ck) g7be_emit(c, "data-diag-limit part=%s vol=%u reason=volume-superblock-checksum-bad(continuing with the tree anyway)", tag, idx);
        if (vxid > nx->xid) g7be_emit(c, "data-diag-limit part=%s vol=%u reason=container-xid-mismatch(volume xid %llu is newer than container xid %llu; the volume's own newest tree is read)", tag, idx, (unsigned long long)vxid, (unsigned long long)nx->xid);
    }
    G7BeOmap vom;
    if (g7be_omap_load(c, nx, omap_oid, &vom)) { g7be_emit(c, "%s part=%s vol=%u status=volume-omap-unreadable", data ? "data-diag-limit" : "apfs-vol-tree", tag, idx); if (data) g7be_emit(c, "data-diag-end lines=1 cap_hit=no status=not-walked"); return; }
    G7BeFs f; memset(&f, 0, sizeof f); f.om = &vom; f.xid = vxid;
    uint64_t rpa;
    if (!g7be_om_find(&vom, root_oid, vxid, &rpa)) { g7be_emit(c, "%s part=%s vol=%u status=fs-root-unresolved omap_entries=%zu", data ? "data-diag-limit" : "apfs-vol-tree", tag, idx, vom.n); if (data) g7be_emit(c, "data-diag-end lines=1 cap_hit=no status=not-walked"); free(vom.e); return; }
    unsigned ck0 = c->bad_cksum, rf0 = c->read_fail;
    c->nodes = 0; c->walk_trunc = 0;
    g7be_bt(c, nx, rpa, g7be_fs_res, &f, g7be_fs_leaf, &f, 0, 0, 0);
    if (f.ndr > 1) qsort(f.dr, f.ndr, sizeof *f.dr, g7be_cmp_drec);
    if (f.nino > 1) qsort(f.ino, f.nino, sizeof *f.ino, g7be_cmp_ino);
    size_t xorphan = g7be_fs_apply_xa(&f);
    if (f.nex > 1) qsort(f.ex, f.nex, sizeof *f.ex, g7be_cmp_ext);
    G7BeWalk w = {.tag = tag, .vol = idx, .emit = 1, .nx = nx, .role = role}; char path[1024] = "";
    if (data) {
        if (c->bad_cksum != ck0) g7be_emit(c, "data-diag-limit part=%s vol=%u reason=tree-node-checksum-bad count=%u(the lookup continues on what was read)", tag, idx, c->bad_cksum - ck0);
        if (c->read_fail != rf0) g7be_emit(c, "data-diag-limit part=%s vol=%u reason=tree-read-failures count=%u", tag, idx, c->read_fail - rf0);
        if (c->walk_trunc || f.trunc) g7be_emit(c, "data-diag-limit part=%s vol=%u reason=index-truncated(node/record/name caps; a path may be reported missing although it exists)", tag, idx);
        if (c->io_cap_hit) g7be_emit(c, "data-diag-limit part=%s vol=%u reason=io-budget-exhausted", tag, idx);
        if (!f.ndr) g7be_emit(c, "data-diag-limit part=%s vol=%u reason=no-directory-records(tree empty or unreadable)", tag, idx);
        g7be_data_diag(c, nx, &f, tag, idx);
    } else g7be_dfs(c, &w, &f, 2, path, 0, 0);
    if (role == 0x10) g7be_preboot_scan(c, &f, tag, idx);
    if (!data) g7be_emit(c, "apfs-vol-tree part=%s vol=%u nodes=%u dir_records=%zu inodes=%zu extents=%zu xattrs=%zu xattr_orphans=%zu listed_lines=%u localpolicy_dirs=%u truncated=%s", tag, idx, c->nodes, f.ndr, f.nino, f.nex, f.nxa, xorphan, w.emitted,
              w.lp_dirs, (c->walk_trunc || f.trunc || w.trunc_lines) ? "yes" : "no");
    else g7be_emit(c, "apfs-vol-tree part=%s vol=%u nodes=%u dir_records=%zu inodes=%zu extents=%zu xattrs=%zu xattr_orphans=%zu data_volume_not_enumerated=yes truncated=%s", tag, idx, c->nodes, f.ndr, f.nino, f.nex, f.nxa, xorphan, (c->walk_trunc || f.trunc) ? "yes" : "no");
    g7be_fs_free(&f); free(vom.e);
}
/* returns the container's size in bytes when it was parsed (0 otherwise); the aux probe skips over it so the checkpoint copies of the same container are not reported again */
static uint64_t g7be_container(G7BeCtx *c, const G7BeDev *dev, uint64_t base, const char *tag) {
    G7BeNx nx;
    if (!g7be_nx_open(c, &nx, dev, base)) { g7be_emit(c, "apfs-container part=%s status=no-NXSB-at-start", tag); return 0; }
    char u[37]; g7be_uuid(nx.uuid, u);
    g7be_emit(c, "apfs-container part=%s uuid=%s block_size=%u block_count=%llu xid=%llu volumes=%u max_fs=%u source=%s cksum=%s", tag, u, nx.bs, (unsigned long long)nx.blocks, (unsigned long long)nx.xid, nx.nfs, nx.max_fs, nx.src,
              nx.cksum_ok ? "ok" : "BAD");
    G7BeOmap com;
    uint64_t span = nx.blocks && nx.blocks < (1ull << 40) / nx.bs ? nx.blocks * nx.bs : 0;
    if (g7be_omap_load(c, &nx, nx.omap_oid, &com)) { g7be_emit(c, "apfs-container part=%s status=container-omap-unreadable", tag); return span; }
    for (unsigned i = 0, k = 0; i < nx.max_fs; i++) if (nx.fs_oid[i]) g7be_volume(c, &nx, &com, tag, k++, nx.fs_oid[i]);
    free(com.e);
    return span;
}

/* ------------------------------------------------------------------ NVRAM (CHRP) */
static int g7be_chrp_hdr(const uint8_t *h, unsigned *units, char name[13]) {
    unsigned s = 0;
    for (int i = 4; i < 16; i++) { s += h[i]; if (s > 0xFF) s = (s & 0xFF) + 1; }
    s += h[0]; if (s > 0xFF) s = (s & 0xFF) + 1; s += h[2]; if (s > 0xFF) s = (s & 0xFF) + 1; s += h[3]; if (s > 0xFF) s = (s & 0xFF) + 1;
    if (s != h[1]) return 0;
    *units = (unsigned)h[2] | (unsigned)h[3] << 8; memcpy(name, h + 4, 12); name[12] = 0; return 1;
}
static uint32_t g7be_adler(const uint8_t *p, size_t n) { uint32_t a = 1, b = 0; for (size_t i = 0; i < n; i++) { a = (a + p[i]) % 65521u; b = (b + a) % 65521u; } return b << 16 | a; }
static uint32_t g7be_fnv(const uint8_t *p, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; } return h; }
static size_t g7be_unesc_len(const uint8_t *v, size_t n) {
    size_t len = 0;
    for (size_t i = 0; i < n;) { if (v[i] == 0xFF && i + 1 < n) { len += v[i + 1] & 0x7Fu; i += 2; } else { len++; i++; } }
    return len;
}
static void g7be_nvram(G7BeCtx *c, const G7BeDev *aux) {
    if (aux->size <= G7BE_NVRAM_LO + 32) { g7be_emit(c, "nvram status=aux-too-small size=%llu", (unsigned long long)aux->size); return; }
    size_t len = (size_t)((aux->size < G7BE_NVRAM_HI ? aux->size : G7BE_NVRAM_HI) - G7BE_NVRAM_LO); uint8_t *r = malloc(len);
    if (!r || g7be_rd(c, aux, G7BE_NVRAM_LO, r, len)) { free(r); g7be_emit(c, "nvram status=aux-region-unreadable"); return; }
    int banks = 0;
    for (size_t i = 0; i + 32 <= len && banks < 8; i += 16) {
        unsigned units; char nm[13];
        if (r[i] != 0x5A || !g7be_chrp_hdr(r + i, &units, nm) || strcmp(nm, "nvram")) continue;
        uint64_t goff = G7BE_NVRAM_LO + i; size_t bend = i + G7BE_NVRAM_BANK < len ? i + G7BE_NVRAM_BANK : len;
        uint32_t stored = g7be_u32(r + i + 16), gen = g7be_u32(r + i + 20);
        size_t pos = i + 32; unsigned ns = 0; size_t sp[2], sl[2]; char sn[2][13];
        while (ns < 2 && pos + 16 <= bend) {
            unsigned su; char n2[13];
            if (!g7be_chrp_hdr(r + pos, &su, n2) || (strcmp(n2, "common") && strcmp(n2, "system")) || su < 1 || pos + (size_t)su * 16 > bend) break;
            sp[ns] = pos; sl[ns] = (size_t)su * 16; strcpy(sn[ns], n2); pos += sl[ns]; ns++;
        }
        char adl[40] = "na(sections-incomplete)", bsha[65] = "n/a";
        if (ns == 2) snprintf(adl, sizeof adl, "%s", g7be_adler(r + i + 20, pos - (i + 20)) == stored ? "ok" : "MISMATCH");
        if (i + G7BE_NVRAM_BANK <= len) g7be_sha_hex(r + i, G7BE_NVRAM_BANK, bsha);
        g7be_emit(c, "nvram-bank bank=%d aux_off=0x%llx generation=%u adler=%s stored_adler=%08x sections=%u bank_sha256=%s", banks, (unsigned long long)goff, gen, adl, stored, ns, bsha);
        if (banks < 8) { c->nvc_gen[banks] = gen; for (int w = 0; w < G7BE_NVC; w++) c->nvc_len[banks][w] = -1; if (banks + 1 > c->nvc_banks) c->nvc_banks = banks + 1; }
        for (unsigned s = 0; s < ns; s++) {
            const uint8_t *sb = r + sp[s]; size_t used = 16, nv = 0;
            for (size_t j = 16; j < sl[s];) {
                const uint8_t *z = memchr(sb + j, 0, sl[s] - j); if (!z) break;
                size_t el = (size_t)(z - (sb + j)); const uint8_t *eq = memchr(sb + j, '=', el);
                if (!eq || eq == sb + j) break;
                size_t nl = (size_t)(eq - (sb + j)), rawl = el - nl - 1; char q[300]; g7be_q(q, sizeof q, sb + j, nl);
                {   /* the VALUE of a few boot-selection variables only, as STORED and escaped for printing (val_status=escaped_raw): this is NOT an interpretation of what the bytes mean. A value longer than 160 bytes is not printed
                       (val_status=omitted_length_limit). Every other variable stays name+length+hash. Boot commands and paths may carry machine-specific identifiers, so the list is short and the ZIP must be treated as a diagnostic file. */
                    static const char *const vv[] = {"auto-boot", "boot-volume", "boot-command", "one-time-boot-command", "update-volume", "upgrade-boot-volume", "recovery-boot-mode", "base-system-path", "root-live-fs", "boot-image", NULL};
                    int want = 0; for (int w = 0; vv[w]; w++) if (nl == strlen(vv[w]) && !memcmp(sb + j, vv[w], nl)) want = 1;
                    char vq[400] = "";
                    if (want && rawl <= 160) g7be_q(vq, sizeof vq, (const uint8_t *)eq + 1, rawl);
                    if (nl == 11 && !memcmp(sb + j, "boot-volume", 11) && rawl < sizeof c->bv) {   /* kept for the end-of-export cross-check (every bank is compared with the first) */
                        if (!c->bv_set) { memcpy(c->bv, eq + 1, rawl); c->bv[rawl] = 0; c->bv_len = rawl; c->bv_set = 1; } else if (rawl != c->bv_len || memcmp(c->bv, eq + 1, rawl)) c->bv_distinct = 1; }
                    { static const char *const nvn[G7BE_NVC] = {"boot-command", "recovery-boot-mode", "boot-volume", "iboot-failure-reason", "boot-breadcrumbs", "failboot-breadcrumbs"};
                      for (int w = 0; w < G7BE_NVC && banks < 8; w++) if (nl == strlen(nvn[w]) && !memcmp(sb + j, nvn[w], nl)) { c->nvc_len[banks][w] = (int)g7be_unesc_len(eq + 1, rawl); snprintf(c->nvc_sec[banks][w], sizeof c->nvc_sec[banks][w], "%s", sn[s]); } }
                    if (vq[0]) g7be_emit(c, "nvram-var bank=%d section=%s name=%s len=%zu raw=%zu fnv=%08x val_status=escaped_raw val=%s", banks, sn[s], q, g7be_unesc_len(eq + 1, rawl), rawl, g7be_fnv(eq + 1, rawl), vq);
                    else if (want) g7be_emit(c, "nvram-var bank=%d section=%s name=%s len=%zu raw=%zu fnv=%08x val_status=omitted_length_limit", banks, sn[s], q, g7be_unesc_len(eq + 1, rawl), rawl, g7be_fnv(eq + 1, rawl));
                    else g7be_emit(c, "nvram-var bank=%d section=%s name=%s len=%zu raw=%zu fnv=%08x", banks, sn[s], q, g7be_unesc_len(eq + 1, rawl), rawl, g7be_fnv(eq + 1, rawl));
                }
                j += el + 1; used = j; nv++;
            }
            size_t used16 = (used + 15) & ~(size_t)15; if (used16 > sl[s]) used16 = sl[s];
            char ssha[65]; g7be_sha_hex(sb, used16, ssha);
            g7be_emit(c, "nvram-sect bank=%d section=%s aux_off=0x%llx bytes=%zu used=%zu vars=%zu sha256_used=%s", banks, sn[s], (unsigned long long)(goff + (sp[s] - i)), sl[s], used, nv, ssha);
            if (!strcmp(sn[s], "system") && !c->no_raw) {   /* RAW bytes of header + used part, 128 per line, within the 1 MiB budget */
                size_t done = 0;
                while (done < used16) {
                    size_t n = used16 - done < 128 ? used16 - done : 128;
                    if (c->raw_emitted + n > G7BE_RAW_BUDGET) { g7be_emit(c, "nvram-raw bank=%d section=system truncated=yes budget=%u", banks, G7BE_RAW_BUDGET); break; }
                    char hx[257]; g7be_hex(hx, sb + done, n);
                    g7be_emit(c, "nvram-raw bank=%d section=system off=%zu hex=%s", banks, done, hx);
                    c->raw_emitted += n; done += n;
                }
                g7be_emit(c, "nvram-raw-end bank=%d section=system bytes=%zu of_section=%zu", banks, done, sl[s]);
            }
        }
        banks++; i = (bend > i + 16 ? bend - 16 : i);
    }
    g7be_emit(c, "nvram-summary banks=%d region=0x%llx..0x%llx", banks, (unsigned long long)G7BE_NVRAM_LO, (unsigned long long)(G7BE_NVRAM_LO + len));
    free(r);
}

/* ------------------------------------------------------------------ top level */
/* end-of-export cross-checks: boot-volume against the GPT, the containers and the Recovery targets; the Recovery-selection variables of the newest NVRAM bank against the candidates. READ-ONLY: nothing here writes. */
static void g7be_boot_volume_report(G7BeCtx *c) {
    if (!c->bv_set) { g7be_emit(c, "boot-volume-check status=no-boot-volume-variable"); return; }
    const char *v = c->bv; size_t n = c->bv_len; char tg[37] = "", pg[37] = "", gg[37] = "";
    g7be_emit(c, "boot-volume-check raw_value_len=%zu banks_differ=%s", n, c->bv_distinct ? "yes" : "no");
    if (!(n >= 110 && v[36] == ':' && v[73] == ':' && !g7be_guid_swap(v, tg) && !g7be_guid_swap(v + 37, pg))) { g7be_emit(c, "boot-volume-check format=unrecognised len=%zu", n); return; }
    for (int i = 0; i < 36; i++) gg[i] = (char)toupper((unsigned char)v[74 + i]);
    gg[36] = 0;
    char rt[37], rp[37], rg[37]; memcpy(rt, v, 36); rt[36] = 0; memcpy(rp, v + 37, 36); rp[36] = 0; memcpy(rg, v + 74, 36); rg[36] = 0;
    int pi = 0, ti = 0; for (int i = 0; i < c->npg; i++) { if (!strcasecmp(c->pguid[i], pg)) pi = i + 1; if (!strcasecmp(c->ptype[i], tg)) ti = i + 1; }
    g7be_emit(c, "boot-volume-check raw_type=%s raw_partition=%s raw_group=%s normalized_type_gpt=%s normalized_partition_gpt=%s group_uuid_as_is=%s", rt, rp, rg, tg, pg, gg);
    int ti0 = 0, pi0 = 0; for (int i = 0; i < c->npg; i++) { if (!strcasecmp(c->pguid[i], rp)) pi0 = i + 1; if (!strcasecmp(c->ptype[i], rt)) ti0 = i + 1; }   /* the encoding assumption itself is checked: do the strings match the GPT WITHOUT the byte swap? */
    g7be_emit(c, "boot-volume-check gpt_type_match=%s gpt_partition_match=%s gpt_partition_index=%d match_without_swap_type=%s match_without_swap_partition=%s", ti ? "yes" : "no", pi ? "yes" : "no", pi, ti0 ? "yes" : "no", pi0 ? "yes" : "no");
    char ct[24]; snprintf(ct, sizeof ct, "disk%d", pi); int cm = 0, gm = 0, rtm = 0; char gname[200] = "-";
    for (int i = 0; i < c->nvs; i++) { const G7BeVs *vs = &c->vs[i]; if (pi) cm = cm || !strcmp(vs->part, ct); if (!strcasecmp(vs->group, gg)) { gm++; if (gname[0] == '-') snprintf(gname, sizeof gname, "%s", vs->name); } }
    for (int i = 0; i < c->npb; i++) if (!strcasecmp(c->pb[i].dir, gg) && (!pi || !strcmp(c->pb[i].part, ct))) rtm += (int)c->pb[i].nboot ? 1 : 0;
    g7be_emit(c, "boot-volume-check apfs_container_match=%s volume_group_match=%s volumes_in_group=%d recovery_target_match=%s", cm ? "yes" : "no", gm ? "yes" : "no", gm, rtm ? "yes(preboot-dir-with-boot-hashes)" : "no");
}
static void g7be_nvram_plan(G7BeCtx *c) {
    if (!c->nvc_banks) { g7be_emit(c, "nvram-recovery-plan status=no-nvram-bank"); return; }
    int b = 0; for (int i = 1; i < c->nvc_banks; i++) if (c->nvc_gen[i] > c->nvc_gen[b]) b = i;
    static const char *const nvn[G7BE_NVC] = {"boot-command", "recovery-boot-mode", "boot-volume", "iboot-failure-reason", "boot-breadcrumbs", "failboot-breadcrumbs"};
    static const char *const cand[G7BE_NVC] = {"recover", "iboot", "remove-for-test(R4)", "0x65(a result of a failed boot; lowest priority, not a selection input)", "(not set: written by the boot itself)", "(not set: written by the boot itself)"};
    for (int w = 0; w < G7BE_NVC; w++) {
        char cur[60]; if (c->nvc_len[b][w] < 0) snprintf(cur, sizeof cur, "absent"); else snprintf(cur, sizeof cur, "present(len=%d,section=%s)", c->nvc_len[b][w], c->nvc_sec[b][w]);
        g7be_emit(c, "nvram-recovery-plan bank=%d generation=%u var=%s current=%s candidate_from_reviewer_001=%s verified_on_device=no write=none(read-only)", b, c->nvc_gen[b], nvn[w], cur, cand[w]);
    }
}
/* Recovery target cross-check over ALL containers (the Preboot /<UUID> directory, the volume that owns the UUID, the BaseSystem image and the SystemRecovery-style link usually live in DIFFERENT containers). READ-ONLY. */
static void g7be_recovery_report(G7BeCtx *c) {
    for (int i = 0; i < c->npb; i++) {
        const G7BePb *pb = &c->pb[i]; const char *mk = "none", *mn = "-", *mr = "-", *mp = "-";
        for (int v = 0; v < c->nvs; v++) { const G7BeVs *vs = &c->vs[v];
            if (!strcasecmp(vs->uuid, pb->dir)) { mk = "volume-uuid"; mn = vs->name; mr = g7be_role_name(vs->role); mp = vs->part; break; }
            if (!strcasecmp(vs->group, pb->dir) && !strcmp(mk, "none")) { mk = "volume-group"; mn = vs->name; mr = g7be_role_name(vs->role); mp = vs->part; } }
        char nq[200]; g7be_q(nq, sizeof nq, (const uint8_t *)mn, strlen(mn));
        g7be_emit(c, "recovery-target part=%s preboot_vol=%u dir=%s matches=%s match_volume=%s match_role=%s match_container=%s boot_hash_dirs=%u localpolicy_files=%u reviewer_system_recovery_uuid=%s", pb->part, pb->vol, pb->dir, mk, nq, mr, mp, pb->nboot, pb->lp_files,
                  strcasecmp(pb->dir, "3D3287DE-280D-4619-AAAB-D97469CA9C71") ? "no" : "yes");
    }
    for (int k = 0; k < c->nimg; k++) {
        const G7BeImg *im = &c->img[k]; const char *pbc = "none"; for (int i = 0; i < c->npb; i++) if (!strcasecmp(c->pb[i].dir, im->dir)) { pbc = c->pb[i].part; break; }
        const char *mn = "-", *mr = "-", *mp = "-", *mk = "none";
        for (int v = 0; v < c->nvs; v++) { const G7BeVs *vs = &c->vs[v]; if (!strcasecmp(vs->uuid, im->dir)) { mk = "volume-uuid"; mn = vs->name; mr = g7be_role_name(vs->role); mp = vs->part; break; } if (!strcasecmp(vs->group, im->dir) && !strcmp(mk, "none")) { mk = "volume-group"; mn = vs->name; mr = g7be_role_name(vs->role); mp = vs->part; } }
        char nq[200]; g7be_q(nq, sizeof nq, (const uint8_t *)mn, strlen(mn));
        g7be_emit(c, "recovery-target-boot image_part=%s dir=%s hash=%s basesystem=present logical_size=%llu data_location=%s preboot_dir_in=%s dir_matches=%s match_volume=%s match_role=%s match_container=%s rp0_candidate=/%s/boot/%s/usr/standalone/firmware/arm64eBaseSystem.dmg",
                  im->part, im->dir, im->hash, (unsigned long long)im->logical, im->loc, pbc, mk, nq, mr, mp, im->dir, im->hash);
        char lh[100]; snprintf(lh, sizeof lh, "%s", im->hash); for (char *q = lh; *q; q++) *q = (char)tolower((unsigned char)*q);
        for (int l = 0; l < c->nlnk; l++) if (g7be_ci_has(c->lnk[l].target, strlen(c->lnk[l].target), lh)) { char q1[420], q2[300]; g7be_q(q1, sizeof q1, (const uint8_t *)c->lnk[l].path, strlen(c->lnk[l].path)); g7be_q(q2, sizeof q2, (const uint8_t *)c->lnk[l].target, strlen(c->lnk[l].target));
            g7be_emit(c, "recovery-link part=%s path=%s target=%s points_to_boot_hash=%s image_part=%s", c->lnk[l].part, q1, q2, im->hash, im->part); }
    }
    for (int i = 0; i < c->npb; i++) for (unsigned k = 0; k < c->pb[i].nboot; k++) {   /* a boot hash directory in Preboot whose BaseSystem is not found anywhere */
        int found = 0; for (int m = 0; m < c->nimg; m++) if (!strcasecmp(c->img[m].dir, c->pb[i].dir) && !strcasecmp(c->img[m].hash, c->pb[i].hash[k])) found = 1;
        g7be_emit(c, "recovery-preboot-boot part=%s dir=%s hash=%s basesystem_in_preboot=%s basesystem_found_in_any_container=%s", c->pb[i].part, c->pb[i].dir, c->pb[i].hash[k], c->pb[i].dmg[k] ? "present" : "absent", found ? "yes" : "no");
    }
    if (!c->nimg && !c->npb) g7be_emit(c, "recovery-target status=nothing-found");
}
static int g7be_export(const G7BeIn *in) {
    G7BeCtx c; memset(&c, 0, sizeof c); c.out = in->out; c.ecid = in->ecid; c.no_raw = in->no_raw;
    struct stat sd, sa;
    if (fstat(in->disk_fd, &sd) || fstat(in->aux_fd, &sa) || (uint64_t)sa.st_size <= in->aux_hidden) { fprintf(in->out, "g7-bootenv: begin FAILED(cannot-stat-the-disk-or-aux)\n"); return 1; }
    G7BeDev disk = {in->disk_fd, 0, (uint64_t)sd.st_size}, aux = {in->aux_fd, in->aux_hidden, (uint64_t)sa.st_size - in->aux_hidden};
    g7be_emit(&c, "begin format=1 tool=g7bootenv-1 read_only=yes");
    char rsha[65] = "unreadable", rq[700] = "\"\""; long long rbytes = -1;
    { int fd = in->rom_path ? open(in->rom_path, O_RDONLY | O_CLOEXEC) : -1;
      if (fd >= 0) { struct stat sr; if (!fstat(fd, &sr) && S_ISREG(sr.st_mode) && sr.st_size > 0 && sr.st_size <= (16 << 20)) { uint8_t *rb = malloc((size_t)sr.st_size); size_t g = 0; ssize_t r;
              while (rb && g < (size_t)sr.st_size && (r = read(fd, rb + g, (size_t)sr.st_size - g)) > 0) g += (size_t)r;
              if (rb && g == (size_t)sr.st_size) { g7be_sha_hex(rb, g, rsha); rbytes = (long long)g; } free(rb); } close(fd); } }
    { const char *bn = in->rom_path ? strrchr(in->rom_path, '/') : NULL; bn = bn ? bn + 1 : in->rom_path; if (bn) g7be_q(rq, sizeof rq, (const uint8_t *)bn, strlen(bn)); }
    g7be_emit(&c, "run clone=%s rom_name=%s rom_sha256=%s rom_bytes=%lld ecid_tag=%s ecid_tag_match=%s disk_bytes=%llu aux_bytes=%llu aux_hidden=%llu", in->clone_name ? in->clone_name : "?", rq, rsha, rbytes, in->ecid_tag ? in->ecid_tag : "?",
              in->ecid_tag_ok ? "yes" : "no", (unsigned long long)disk.size, (unsigned long long)aux.size + in->aux_hidden, (unsigned long long)in->aux_hidden);
    G7BePart parts[32]; int np = 0;
    int have = g7be_gpt(&c, &disk, "disk", parts, 32, &np);
    if (!have) g7be_emit(&c, "gpt src=disk status=none");
    for (int i = 0; i < np; i++) {
        uint64_t ss = parts[i].sector, base = parts[i].first * ss, nbytes = parts[i].last >= parts[i].first ? (parts[i].last - parts[i].first + 1) * ss : 0; char tag[24]; snprintf(tag, sizeof tag, "disk%d", i + 1);
        if (nbytes >= (1u << 20)) g7be_container(&c, &disk, base, tag);
    }
    if (!have) g7be_container(&c, &disk, 0, "disk0");
    G7BePart ap[8]; int nap = 0;
    if (g7be_gpt(&c, &aux, "aux", ap, 8, &nap)) { for (int i = 0; i < nap; i++) { char tag[24]; snprintf(tag, sizeof tag, "aux%d", i + 1); g7be_container(&c, &aux, ap[i].first * ap[i].sector, tag); } }
    else {
        int found = 0; uint8_t h[40];
        for (uint64_t o = 0; o < aux.size && o < G7BE_AUX_SCAN && found < 4; o += 4096) {
            if (g7be_rd(&c, &aux, o, h, sizeof h) || g7be_u32(h + 32) != G7BE_NXSB) continue;
            char tag[32]; snprintf(tag, sizeof tag, "auxnx@0x%llx", (unsigned long long)o); uint64_t span = g7be_container(&c, &aux, o, tag); found++;
            if (span > 4096) o += (span - 1) & ~4095ull;   /* continue after this container (its checkpoint copies also carry the NXSB magic) */
        }
        g7be_emit(&c, "aux-probe gpt=none nxsb_found=%d scanned_bytes=%llu", found, (unsigned long long)(aux.size < G7BE_AUX_SCAN ? aux.size : G7BE_AUX_SCAN));
    }
    g7be_nvram(&c, &aux);
    g7be_recovery_report(&c); g7be_boot_volume_report(&c); g7be_nvram_plan(&c);
    g7be_emit(&c, "end lines=%u io_bytes=%llu io_cap_hit=%s line_cap_hit=%s bad_checksums=%u read_failures=%u raw_bytes=%llu", c.lines + c.data_lines + 1, (unsigned long long)c.io_bytes, c.io_cap_hit ? "yes" : "no", c.line_cap_hit ? "yes" : "no",
              c.bad_cksum, c.read_fail, (unsigned long long)c.raw_emitted);
    fflush(in->out);
    return 0;
}
#endif
