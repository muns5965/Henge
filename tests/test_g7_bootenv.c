/* host/g7_bootenv.h on SYNTHETIC fixtures (tools/g7-bootenv-fixture.py): no VM, no real image. Linux.
   Usage: test_g7_bootenv FIXTURE_DIR OUT_DIR   (OUT_DIR: empty scratch folder, gets outA.txt outB.txt and fuzz copies; the fixtures are only read)
   What it checks: the export runs and has the expected line kinds and counts; the input files are byte-identical and have the same mtime afterwards (read-only); damaged/short/garbage inputs
   neither crash nor hang (run under ASAN/UBSAN by tools/g7-bootenv-test.sh when available); every output line starts with "g7-bootenv: ".
   The values (UUIDs, hashes, names) are compared against the generator's expected.json by the shell script with an independent Python parser, not here. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../host/g7_bootenv.h"
#include <dirent.h>

static int g_fail;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static char *slurp(const char *p, size_t *n) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)l + 1); size_t r = fread(b, 1, (size_t)l, f); b[r] = 0; fclose(f); if (n) *n = r; return b;
}
static int count(const char *hay, const char *needle) { int n = 0; for (const char *p = hay; (p = strstr(p, needle)); p += strlen(needle)) n++; return n; }
static void filehash(const char *p, char out[65], long *mt) {
    size_t n; char *b = slurp(p, &n); struct stat st; stat(p, &st); *mt = (long)st.st_mtime;
    g7be_sha_hex((uint8_t *)b, n, out); free(b);
}
static int g_no_raw;   /* 1 = the automatic before/after mode: no raw NVRAM bytes */
static int run_export(const char *disk, const char *aux, const char *out, const char *clone, uint64_t ecid, const char *rom) {
    int dfd = open(disk, O_RDONLY), afd = open(aux, O_RDONLY);
    if (dfd < 0 || afd < 0) return -1;
    FILE *o = out ? fopen(out, "w") : fopen("/dev/null", "w");
    G7BeIn in = {.out = o, .disk_fd = dfd, .aux_fd = afd, .aux_hidden = 16384, .clone_name = clone, .rom_path = rom, .ecid = ecid, .ecid_tag = "0123456789abcdef", .ecid_tag_ok = 1, .no_raw = g_no_raw};
    int rc = g7be_export(&in);
    fclose(o); close(dfd); close(afd);
    return rc;
}
static void copy_file(const char *from, const char *to) {
    int a = open(from, O_RDONLY), b = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644); char buf[65536]; ssize_t r;
    while ((r = read(a, buf, sizeof buf)) > 0) { ssize_t w = write(b, buf, (size_t)r); (void)w; }
    close(a); close(b);
}
static uint32_t rng = 0x12345678u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }


/* inode / xattr fields that explain a 0 B file or a link (host/g7_bootenv.h g7be_fs_leaf), fed with hand-built records */
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void inode_rec(G7BeFs *f, uint64_t id, unsigned mode, uint64_t flags, uint64_t unc, int with_dstream, uint64_t dsize) {
    uint8_t k[8], v[160]; memset(v, 0, sizeof v); put64(k, ((uint64_t)3 << 60) | id);
    put64(v + 48, flags); put16(v + 80, mode); put64(v + 84, unc);
    unsigned vl = 92;
    if (with_dstream) { put16(v + 92, 1); put16(v + 94, 8); v[96] = 8; v[97] = 0; put16(v + 98, 8); put64(v + 100, dsize); vl = 108; }
    g7be_fs_leaf(f, k, 8, v, vl);
}
static void xattr_rec(G7BeFs *f, uint64_t id, const char *name, const char *data) {
    uint8_t k[80], v[260]; size_t nl = strlen(name) + 1; put64(k, ((uint64_t)4 << 60) | id); put16(k + 8, (unsigned)nl); memcpy(k + 10, name, nl);
    size_t dl = data ? strlen(data) + 1 : 0; put16(v, data ? 2 : 0); put16(v + 2, (unsigned)dl); if (data) memcpy(v + 4, data, dl);
    g7be_fs_leaf(f, k, (uint32_t)(10 + nl), v, (uint32_t)(4 + dl));
}
static void xattr_rec_raw(G7BeFs *f, uint64_t id, const char *name, unsigned fl) {
    uint8_t k[80], v[16]; size_t nl = strlen(name) + 1; put64(k, ((uint64_t)4 << 60) | id); put16(k + 8, (unsigned)nl); memcpy(k + 10, name, nl); memset(v, 0, sizeof v); put16(v, fl);
    g7be_fs_leaf(f, k, (uint32_t)(10 + nl), v, 4);
}
static void test_inode_xattrs(void) {
    G7BeFs f; memset(&f, 0, sizeof f);
    inode_rec(&f, 100, 0120755, 0, 0, 0, 0);                         /* symlink: no data stream, size 0 */
    xattr_rec(&f, 100, "com.apple.fs.symlink", "../../Recovery/arm64eBaseSystem.dmg");
    inode_rec(&f, 101, 0100644, 0x40000, 123456789, 0, 0);            /* compressed: no data stream, uncompressed size in the inode */
    xattr_rec(&f, 101, "com.apple.decmpfs", NULL); xattr_rec(&f, 101, "com.apple.ResourceFork", NULL);
    inode_rec(&f, 102, 0100644, 0, 0, 1, 4096);                       /* plain file with a data stream */
    qsort(f.ino, f.nino, sizeof *f.ino, g7be_cmp_ino); size_t orph0 = g7be_fs_apply_xa(&f); CHECK(orph0 == 0, "every xattr found its inode (%zu orphans)", orph0);
    const G7BeIno *a = g7be_ino(&f, 100), *b = g7be_ino(&f, 101), *c = g7be_ino(&f, 102);
    CHECK(a && a->size == 0 && !a->has_dstream && a->xa_symlink && a->mode == 0120755, "symlink inode: size 0, no dstream, symlink xattr, mode 0120755");
    CHECK(a && a->sym_off != 0xFFFFFFFFu && a->sym_len == 36 && !strcmp(f.names + a->sym_off, "../../Recovery/arm64eBaseSystem.dmg"), "symlink target read from the embedded xattr");
    CHECK(b && b->size == 0 && b->xa_decmpfs && b->xa_rsrc && (b->flags & 0x40000) && b->uncompressed == 123456789, "compressed file: decmpfs + resource fork seen, uncompressed size from the inode");
    CHECK(c && c->size == 4096 && c->has_dstream && !c->xa_decmpfs && !c->xa_symlink, "plain file: data stream size, no xattr flags");
    /* object-id based: xattrs of another id, xattrs that arrive BEFORE their inode, several xattrs, interleaved ids, a decmpfs header, a stream xattr, an orphan */
    { G7BeFs g; memset(&g, 0, sizeof g);
      xattr_rec(&g, 300, "com.apple.ResourceFork", NULL);            /* arrives first */
      inode_rec(&g, 300, 0100644, 0x40000, 5000, 0, 0);
      xattr_rec(&g, 301, "com.apple.decmpfs", NULL);                   /* another id between two xattrs of 300 */
      xattr_rec(&g, 300, "com.apple.decmpfs", NULL);
      inode_rec(&g, 301, 0100644, 0, 0, 1, 77);
      xattr_rec(&g, 999, "com.apple.decmpfs", NULL);                   /* orphan */
      xattr_rec_raw(&g, 301, "com.apple.ResourceFork", 1);             /* STREAM xattr */
      qsort(g.ino, g.nino, sizeof *g.ino, g7be_cmp_ino); size_t orph = g7be_fs_apply_xa(&g);
      const G7BeIno *x = g7be_ino(&g, 300), *y = g7be_ino(&g, 301);
      CHECK(x && x->n_xattr == 2 && x->xa_rsrc && x->xa_decmpfs, "inode 300 got both xattrs although one arrived before the inode and another id came between them");
      CHECK(y && y->n_xattr == 2 && y->xa_decmpfs && y->xa_rsrc && y->xa_stream && y->size == 77, "inode 301 got its own xattrs (incl. a stream one) and none of 300's");
      CHECK(orph == 1, "an xattr without an inode is counted as an orphan, not attached (%zu)", orph);
      g7be_fs_free(&g); }
    { G7BeFs g; memset(&g, 0, sizeof g);   /* decmpfs header: 'fpmc' magic, type, uncompressed size */
      uint8_t k[40], v[60]; memset(v, 0, sizeof v); put64(k, ((uint64_t)4 << 60) | 400); put16(k + 8, 18); memcpy(k + 10, "com.apple.decmpfs", 18);
      put16(v, 2); put16(v + 2, 16); memcpy(v + 4, "fpmc", 4); v[8] = 7; put64(v + 12, 123456789ull);
      g7be_fs_leaf(&g, k, 28, v, 20); inode_rec(&g, 400, 0100644, 0x40000, 0, 0, 0); g7be_fs_apply_xa(&g);
      const G7BeIno *z = g7be_ino(&g, 400); CHECK(z && z->cmp_type == 7 && z->cmp_size == 123456789ull, "decmpfs header read: type 7 (LZVN-family), uncompressed size from the xattr");
      g7be_fs_free(&g); }
    g7be_fs_free(&f);
}

static void dir_rec(G7BeFs *f, uint64_t parent, const char *name, uint64_t child, unsigned dtype) {
    uint8_t k[100], v[18]; size_t nl = strlen(name) + 1; put64(k, ((uint64_t)9 << 60) | parent); k[8] = (uint8_t)(nl | 0); k[9] = 0; k[10] = 0; k[11] = 0x12; memcpy(k + 12, name, nl);   /* hashed key: u32 (hash<<10 | len) */
    uint32_t hl = (0x123456u << 10) | (uint32_t)nl; k[8] = (uint8_t)hl; k[9] = (uint8_t)(hl >> 8); k[10] = (uint8_t)(hl >> 16); k[11] = (uint8_t)(hl >> 24);
    memset(v, 0, sizeof v); put64(v, child); put16(v + 16, dtype); g7be_fs_leaf(f, k, (uint32_t)(12 + nl), v, 18);
}
static void test_resolve(void) {
    G7BeFs f; memset(&f, 0, sizeof f);
    dir_rec(&f, 2, "a", 10, 4); dir_rec(&f, 2, "b", 12, 4); dir_rec(&f, 10, "link", 11, 10); dir_rec(&f, 12, "real.dmg", 13, 8); dir_rec(&f, 10, "abslink", 14, 10); dir_rec(&f, 10, "loop", 15, 10);
    inode_rec(&f, 10, 040755, 0, 0, 0, 0); inode_rec(&f, 12, 040755, 0, 0, 0, 0); inode_rec(&f, 11, 0120755, 0, 0, 0, 0); inode_rec(&f, 13, 0100644, 0, 0, 1, 5000); inode_rec(&f, 14, 0120755, 0, 0, 0, 0); inode_rec(&f, 15, 0120755, 0, 0, 0, 0);
    xattr_rec(&f, 11, "com.apple.fs.symlink", "../b/real.dmg"); xattr_rec(&f, 14, "com.apple.fs.symlink", "/b/real.dmg"); xattr_rec(&f, 15, "com.apple.fs.symlink", "loop");
    qsort(f.dr, f.ndr, sizeof *f.dr, g7be_cmp_drec); qsort(f.ino, f.nino, sizeof *f.ino, g7be_cmp_ino); g7be_fs_apply_xa(&f);
    uint8_t t = 0;
    CHECK(g7be_resolve(&f, 10, "../b/real.dmg", 0, &t) == 13 && t == 8, "relative path with .. resolves");
    CHECK(g7be_resolve(&f, 10, "link", 0, &t) == 13, "a relative symlink is followed (link -> ../b/real.dmg)");
    CHECK(g7be_resolve(&f, 10, "abslink", 0, &t) == 13, "an absolute symlink is followed from the volume root");
    CHECK(g7be_resolve(&f, 10, "loop", 0, &t) == 0, "a symlink loop is cut after 8 hops, not followed forever");
    CHECK(g7be_resolve(&f, 10, "../b/missing", 0, &t) == 0, "a missing target resolves to 0");
    g7be_fs_free(&f);
}
static void test_boot_volume_guid(void) {
    char o[37];
    CHECK(!g7be_guid_swap("EF57347C-0000-AA11-AA11-00306543ECAC", o) && !strcmp(o, "7C3457EF-0000-11AA-AA11-00306543ECAC"), "APFS type GUID: raw byte order -> GPT notation (reviewer's 004 values)");
    CHECK(!g7be_guid_swap("FE866C76-BC81-E44B-A1B2-C3D4E5F60718", o) && !strcmp(o, "766C86FE-81BC-4BE4-A1B2-C3D4E5F60718"), "partition GUID: first three fields swapped, the rest unchanged");
    char o2[37]; g7be_guid_swap(o, o2); CHECK(!strcmp(o2, "FE866C76-BC81-E44B-A1B2-C3D4E5F60718"), "swap twice returns the original");
    CHECK(g7be_guid_swap("not-a-guid", o) == 1 && g7be_guid_swap("EF57347C-0000-AA11-AA11-00306543ECAG", o) == 1, "malformed GUIDs are refused");
}

/* ---- LocalPolicy field decoder on SYNTHETIC DER (no real Apple data exists on this host) */
typedef struct { uint8_t b[4096]; size_t n; } Der;
static void der_len(Der *d, size_t len) { if (len < 0x80) d->b[d->n++] = (uint8_t)len; else if (len < 0x100) { d->b[d->n++] = 0x81; d->b[d->n++] = (uint8_t)len; } else { d->b[d->n++] = 0x82; d->b[d->n++] = (uint8_t)(len >> 8); d->b[d->n++] = (uint8_t)len; } }
static void der_tlv(Der *o, uint8_t tag, const uint8_t *c, size_t cl) { o->b[o->n++] = tag; der_len(o, cl); memcpy(o->b + o->n, c, cl); o->n += cl; }
static void der_cat(Der *o, const Der *a) { memcpy(o->b + o->n, a->b, a->n); o->n += a->n; }
static void der_wrap(Der *o, uint8_t tag, const Der *c) { der_tlv(o, tag, c->b, c->n); }
static void der_ia5(Der *o, const char *s) { der_tlv(o, 0x16, (const uint8_t *)s, strlen(s)); }
static void der_int(Der *o, uint64_t v) { uint8_t t[9]; size_t n = 0; int started = 0; for (int i = 7; i >= 0; i--) { uint8_t x = (uint8_t)(v >> (8 * i)); if (x || started || i == 0) { if (!started && (x & 0x80)) t[n++] = 0; started = 1; t[n++] = x; } } der_tlv(o, 0x02, t, n); }
static void der_bool(Der *o, int v) { uint8_t x = v ? 0xFF : 0; der_tlv(o, 0x01, &x, 1); }
/* property: private-class constructed tag whose number is the 4CC, content { IA5String 4CC, value } */
static void der_priv(Der *o, const char *cc, const Der *content) {
    uint32_t v = (uint32_t)(uint8_t)cc[0] << 24 | (uint32_t)(uint8_t)cc[1] << 16 | (uint32_t)(uint8_t)cc[2] << 8 | (uint8_t)cc[3];
    o->b[o->n++] = 0xFF; for (int sh = 28; sh >= 0; sh -= 7) { uint8_t x = (uint8_t)((v >> sh) & 0x7F); if (sh == 28 && !x) continue; o->b[o->n++] = (uint8_t)(x | (sh ? 0x80 : 0)); }
    der_len(o, content->n); der_cat(o, content);
}
static void der_prop(Der *o, const char *cc, const Der *val) { Der c; c.n = 0; der_ia5(&c, cc); der_cat(&c, val); der_priv(o, cc, &c); }
static void der_prop_bool(Der *o, const char *cc, int v) { Der x; x.n = 0; der_bool(&x, v); der_prop(o, cc, &x); }
static void der_prop_int(Der *o, const char *cc, uint64_t v) { Der x; x.n = 0; der_int(&x, v); der_prop(o, cc, &x); }
static void der_prop_oct(Der *o, const char *cc, const char *data) { Der x; x.n = 0; der_tlv(&x, 0x04, (const uint8_t *)data, strlen(data)); der_prop(o, cc, &x); }
static void der_im4m(Der *o, const Der *props) {   /* IM4M { "IM4M", 0, SET { MANB { "MANB", SET { MANP { "MANP", SET { props } } } } } } */
    Der manp_set, manb_set, manb, set, body, ver, manp_v, manb_v;
    manp_set.n = 0; der_wrap(&manp_set, 0x31, props);
    manp_v.n = 0; der_prop(&manp_v, "MANP", &manp_set);
    manb_set.n = 0; der_wrap(&manb_set, 0x31, &manp_v);
    manb_v.n = 0; der_prop(&manb_v, "MANB", &manb_set); manb = manb_v;
    set.n = 0; der_wrap(&set, 0x31, &manb);
    body.n = 0; der_ia5(&body, "IM4M"); ver.n = 0; der_int(&ver, 0); der_cat(&body, &ver); der_cat(&body, &set);
    o->n = 0; der_wrap(o, 0x30, &body);
}
static void lp_line(const uint8_t *b, size_t n, char *out, size_t cap) {   /* decode and format exactly like the export line's value part */
    G7BeLp *lp = calloc(1, sizeof *lp); char parse[48]; g7be_lp_decode(lp, b, n, parse, sizeof parse);
    char v[16][40]; for (int i = 0; i < 16; i++) g7be_lp_fmt(&lp->w[i], i >= 3 && i <= 8, v[i], sizeof v[i]);
    char keys[400] = ""; size_t kl = 0; for (int i = 0; i < lp->nkeys; i++) kl += (size_t)snprintf(keys + kl, sizeof keys - kl, "%s%s", i ? "," : "", lp->keys[i]);
    snprintf(out, cap, "parse=%s sip0=%s sip1=%s sip2=%s sip3=%s smb0=%s smb3=%s lobo=%s hrlp=%s coih=%s auxi=%s keys=%s", parse, v[0], v[1], v[2], v[3], v[4], v[7], v[9], v[10], lp->w[11].kind ? "present" : "absent", lp->w[12].kind ? "present" : "absent", keys);
    free(lp);
}
static void test_lp_decoder(void) {
    Der props, m; char o[700];
    props.n = 0; der_prop_int(&props, "sip0", 0x80); der_prop_int(&props, "sip1", 0); der_prop_bool(&props, "sip3", 1); der_prop_bool(&props, "smb0", 0); der_prop_int(&props, "smb3", 1); der_prop_int(&props, "lobo", 2); der_prop_int(&props, "hrlp", 0);
    der_prop_oct(&props, "vuid", "SECRETVUID16BYTES"); der_prop_oct(&props, "ECID", "SECRETECID"); der_prop_oct(&props, "coih", "xx"); der_prop_oct(&props, "auxi", "yy");
    der_im4m(&m, &props); lp_line(m.b, m.n, o, sizeof o);
    CHECK(strstr(o, "parse=ok") && strstr(o, "sip0=0x80 sip1=0 sip2=absent sip3=true smb0=false smb3=true lobo=2 hrlp=0 coih=present auxi=present"), "decoder: bare IM4M with sip3 true, sip0 0x80, integer smb3=1 read as true (%s)", o);
    CHECK(strstr(o, "keys=MANB,MANP,sip0,sip1,sip3,smb0,smb3,lobo,hrlp,vuid,ECID,coih,auxi") != NULL, "decoder: keys lists every 4CC name found (names only) (%s)", o);
    CHECK(!strstr(o, "SECRET"), "decoder: no vuid/ECID value reaches the output");
    props.n = 0; der_prop_bool(&props, "sip3", 0); der_prop_int(&props, "sip0", 1); der_im4m(&m, &props); lp_line(m.b, m.n, o, sizeof o);
    CHECK(strstr(o, "parse=ok") && strstr(o, "sip3=false") && strstr(o, "sip0=1 "), "decoder: sip3 false");
    props.n = 0; der_prop_int(&props, "sip0", 0); der_im4m(&m, &props); lp_line(m.b, m.n, o, sizeof o);
    CHECK(strstr(o, "parse=ok") && strstr(o, "sip3=absent") && strstr(o, "coih=absent") && strstr(o, "auxi=absent"), "decoder: sip3 absent");
    {   /* IMG4 { "IMG4", IM4P { "IM4P", "lpol", "x", OCTET STRING }, [0] IM4M }, and a payload that itself holds DER */
        Der pl, inner, p4, body, wrap; props.n = 0; der_prop_bool(&props, "sip3", 1); der_im4m(&m, &props);
        p4.n = 0; { Der c; c.n = 0; der_ia5(&c, "IM4P"); der_ia5(&c, "lpol"); der_ia5(&c, "x"); der_tlv(&c, 0x04, (const uint8_t *)"data", 4); der_wrap(&p4, 0x30, &c); }
        wrap.n = 0; der_wrap(&wrap, 0xA0, &m);
        body.n = 0; der_ia5(&body, "IMG4"); der_cat(&body, &p4); der_cat(&body, &wrap); pl.n = 0; der_wrap(&pl, 0x30, &body);
        lp_line(pl.b, pl.n, o, sizeof o); CHECK(strstr(o, "parse=ok") && strstr(o, "sip3=true"), "decoder: IMG4 with IM4P and [0] IM4M is handled (%s)", o);
        Der two; two.n = 0; der_cat(&two, &p4); der_cat(&two, &m); lp_line(two.b, two.n, o, sizeof o); CHECK(strstr(o, "parse=ok") && strstr(o, "sip3=true"), "decoder: IM4P followed by IM4M (two top-level SEQUENCEs) is handled");
        Der pp; pp.n = 0; { Der c; c.n = 0; der_ia5(&c, "IM4P"); der_ia5(&c, "lpol"); der_ia5(&c, "x"); Der pr; pr.n = 0; der_prop_bool(&pr, "sip3", 1); inner.n = 0; der_wrap(&inner, 0x31, &pr); Der seq; seq.n = 0; der_wrap(&seq, 0x30, &inner); der_tlv(&c, 0x04, seq.b, seq.n); der_wrap(&pp, 0x30, &c); }
        lp_line(pp.b, pp.n, o, sizeof o); CHECK(strstr(o, "parse=ok") && strstr(o, "sip3=true"), "decoder: a property inside an IM4P payload OCTET STRING is found");
    }
    props.n = 0; der_prop_bool(&props, "sip3", 1); der_im4m(&m, &props);
    for (size_t cut = 1; cut < m.n; cut += 7) { lp_line(m.b, cut, o, sizeof o); if (!strstr(o, "parse=fail(")) { CHECK(0, "decoder: a file truncated to %zu of %zu bytes must not parse ok (%s)", cut, m.n, o); break; } }
    lp_line(m.b, m.n - 9, o, sizeof o); CHECK(strstr(o, "parse=fail(length-overflow)") != NULL, "decoder: truncated file -> fail(length-overflow) (%s)", o);
    lp_line(m.b, 1, o, sizeof o); CHECK(strstr(o, "parse=fail(truncated)") != NULL, "decoder: one byte -> fail(truncated)");
    lp_line(m.b, 0, o, sizeof o); CHECK(strstr(o, "parse=fail(empty)") != NULL, "decoder: empty file -> fail(empty)");
    { uint8_t g[300]; for (int i = 0; i < 300; i++) g[i] = (uint8_t)(rnd() | 1); g[0] = 'P'; lp_line(g, sizeof g, o, sizeof o); CHECK(strstr(o, "parse=fail(not-der)") && strstr(o, "sip3=absent"), "decoder: garbage -> fail(not-der)");
      g[0] = 0x30; lp_line(g, sizeof g, o, sizeof o); CHECK(strstr(o, "parse=fail(") != NULL, "decoder: garbage that starts like a SEQUENCE does not parse ok (%s)", o); }
    { uint8_t ov[] = {0x30, 0x84, 0xFF, 0xFF, 0xFF, 0xF0, 0x16, 0x04, 'I', 'M', '4', 'M'}; lp_line(ov, sizeof ov, o, sizeof o); CHECK(strstr(o, "parse=fail(length-overflow)") != NULL, "decoder: a 4 GiB length inside a 12-byte file -> fail(length-overflow)");
      uint8_t ov2[] = {0x30, 0x0C, 0x16, 0x04, 'I', 'M', '4', 'M', 0x31, 0x84, 0x7F, 0xFF, 0xFF, 0xFF}; lp_line(ov2, sizeof ov2, o, sizeof o); CHECK(strstr(o, "parse=fail(length-overflow)") != NULL, "decoder: a nested length that exceeds its parent -> fail(length-overflow) (%s)", o);
      uint8_t ov3[] = {0x30, 0x88, 1, 2, 3, 4, 5, 6, 7, 8}; lp_line(ov3, sizeof ov3, o, sizeof o); CHECK(strstr(o, "parse=fail(length-overflow)") != NULL, "decoder: an 8-byte length field is refused");
      uint8_t ind[] = {0x30, 0x80, 0x16, 0x04, 'I', 'M', '4', 'M', 0, 0}; lp_line(ind, sizeof ind, o, sizeof o); CHECK(strstr(o, "parse=fail(indefinite-length)") != NULL, "decoder: indefinite length refused"); }
    {   /* nesting deeper than 12 */
        Der cur; cur.n = 0; der_ia5(&cur, "IM4M"); for (int i = 0; i < 30; i++) { Der w2; w2.n = 0; der_wrap(&w2, 0x31, &cur); cur = w2; }
        Der top; top.n = 0; der_wrap(&top, 0x30, &cur); lp_line(top.b, top.n, o, sizeof o); CHECK(strstr(o, "parse=fail(depth)") != NULL, "decoder: nesting deeper than 12 -> fail(depth), no recursion beyond it (%s)", o); }
    props.n = 0; der_prop_bool(&props, "sip3", 1); der_im4m(&m, &props);
    { Der e; e.n = 0; der_wrap(&e, 0x30, &(Der){.n = 0}); lp_line(e.b, e.n, o, sizeof o); CHECK(strstr(o, "parse=fail(no-image4-magic)") != NULL, "decoder: well-formed DER without an Image4 magic -> fail(no-image4-magic)"); }
}

/* ---- Data volume targeted diagnostics (g7be_data_diag) on a hand-built file-system index + a file-backed device (opened O_RDONLY by the code under test) */
static void extent_rec(G7BeFs *f, uint64_t id, uint64_t logical, uint64_t len, uint64_t phys, uint64_t crypto) {
    uint8_t k[16], v[24]; put64(k, ((uint64_t)8 << 60) | id); put64(k + 8, logical); put64(v, len); put64(v + 8, phys); put64(v + 16, crypto); g7be_fs_leaf(f, k, 16, v, 24);
}
static void inode_full(G7BeFs *f, uint64_t id, unsigned mode, uint64_t size, uint64_t mtime, uint64_t ctime) {
    uint8_t k[8], v[160]; memset(v, 0, sizeof v); put64(k, ((uint64_t)3 << 60) | id); put64(v + 24, mtime); put64(v + 32, ctime); put16(v + 80, mode);
    put16(v + 92, 1); put16(v + 94, 8); v[96] = 8; put16(v + 98, 8); put64(v + 100, size); g7be_fs_leaf(f, k, 8, v, 108);
}
static int g_blk;   /* next free block of the synthetic device */
static int g_devfd;
static void put_file(G7BeFs *f, uint64_t id, const char *data, size_t n, uint64_t crypto, uint64_t mtime) {
    inode_full(f, id, 0100644, n, mtime, mtime + 1);
    size_t blocks = (n + 4095) / 4096; if (n) { extent_rec(f, id, 0, blocks * 4096, (uint64_t)g_blk, crypto); ssize_t w = pwrite(g_devfd, data, n, (off_t)g_blk * 4096); (void)w; g_blk += (int)blocks; }
}
static void mkdir_rec(G7BeFs *f, uint64_t parent, const char *name, uint64_t id) { dir_rec(f, parent, name, id, 4); inode_full(f, id, 040755, 0, 77, 78); f->ino[f->nino - 1].has_dstream = 0; }
static void file_rec(G7BeFs *f, uint64_t parent, const char *name, uint64_t id, const char *data, size_t n, uint64_t crypto) { dir_rec(f, parent, name, id, 8); put_file(f, id, data, n, crypto, 1000 + id); }
static void finish_fs(G7BeFs *f) { qsort(f->dr, f->ndr, sizeof *f->dr, g7be_cmp_drec); qsort(f->ino, f->nino, sizeof *f->ino, g7be_cmp_ino); g7be_fs_apply_xa(f); qsort(f->ex, f->nex, sizeof *f->ex, g7be_cmp_ext); }
static char *run_dd(G7BeFs *f, G7BeNx *nx, const char *outp, G7BeCtx *c) {
    memset(c, 0, sizeof *c); c->out = fopen(outp, "w"); g7be_data_diag(c, nx, f, "disk1", 3); fclose(c->out); return slurp(outp, NULL);
}
static char g_expdir[700];   /* the exact bytes of every plain log of the first Data-volume scenario, for the Python reassembly cross-check (tools/g7-bootenv-test.sh) and the sha256 checks below */
static void logfile(G7BeFs *f, uint64_t id, const char *name, const void *data, size_t n) {
    file_rec(f, 22, name, id, data, n, 0);
    if (g_expdir[0]) { char p[900]; snprintf(p, sizeof p, "%s/%s", g_expdir, name); FILE *o = fopen(p, "wb"); if (o) { fwrite(data, 1, n, o); fclose(o); } }
}
/* the physical text line(s) of one source line: "file=<q> n=<n>" followed by " part=i/N" or directly " :: " */
static const char *dd_line(const char *O, const char *file, const char *n, const char *part) {
    static char key[300]; snprintf(key, sizeof key, "data-diag-text file=\"%s\" n=%s%s%s :: ", file, n, part ? " part=" : "", part ? part : ""); return strstr(O, key);
}
static size_t dd_chunk_len(const char *p) { const char *m = strstr(p, " :: "); const char *e = strchr(p, '\n'); return m && e ? (size_t)(e - (m + 4)) : (size_t)-1; }
static int dd_textsum(const char *O, const char *file, char *out, size_t cap) {   /* copies the textsum line of <file> (without the prefix) */
    char key[300]; snprintf(key, sizeof key, "data-diag-textsum file=\"%s\" ", file); const char *p = strstr(O, key); if (!p) return 0;
    const char *e = strchr(p, '\n'); size_t l = (size_t)(e - p); if (l >= cap) l = cap - 1; memcpy(out, p, l); out[l] = 0; return 1;
}
static int linepos(const char *h, const char *needle) { const char *p = strstr(h, needle); return p ? (int)(p - h) : -1; }
static void test_data_diag(const char *scratch) {
    char img[700], outp[700]; snprintf(img, sizeof img, "%s/data_dev.img", scratch); snprintf(outp, sizeof outp, "%s/data_out.txt", scratch);
    g_devfd = open(img, O_RDWR | O_CREAT | O_TRUNC, 0644); g_blk = 8;
    G7BeFs f; memset(&f, 0, sizeof f);
    mkdir_rec(&f, 2, "Library", 10); mkdir_rec(&f, 10, "Logs", 11); mkdir_rec(&f, 11, "DiagnosticReports", 12);
    mkdir_rec(&f, 2, "private", 20); mkdir_rec(&f, 20, "var", 21); mkdir_rec(&f, 21, "log", 22); mkdir_rec(&f, 21, "db", 23);
    mkdir_rec(&f, 23, "diagnostics", 24); mkdir_rec(&f, 24, "Persist", 25); mkdir_rec(&f, 23, "uuidtext", 30); mkdir_rec(&f, 30, "AB", 31); mkdir_rec(&f, 23, "ConfigurationProfiles", 32);
    for (int i = 0; i < 3; i++) { char nm[40]; snprintf(nm, sizeof nm, "000000000000000%d.tracev3", i); file_rec(&f, 25, nm, 100 + i, "tracev3-bytes", 13, 0); }
    file_rec(&f, 31, "uuid1", 110, "xxxx", 4, 0); file_rec(&f, 31, "uuid2", 111, "yyyyyy", 6, 0);
    file_rec(&f, 32, "profile.plist", 112, "p", 1, 0);
    file_rec(&f, 23, ".AppleSetupDone", 40, "", 0, 0);
    /* /private/var/log */
    snprintf(g_expdir, sizeof g_expdir, "%s/dd_expected", scratch); mkdir(g_expdir, 0755);
    { char big[700]; memset(big, 'A', 600); big[600] = '\n'; char sl[1200]; size_t n = (size_t)snprintf(sl, sizeof sl, "line one\nline two\x01\x02 weird \xC3\xA9\ng7-bootenv: forged line\n"); memcpy(sl + n, big, 601); n += 601; logfile(&f, 50, "system.log", sl, n); }
    { size_t cap = 300u * 1024u; char *bg = malloc(cap + 100); size_t n = 0; for (int i = 0; n + 80 <= cap; i++) n += (size_t)snprintf(bg + n, 80, "installline %06d xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\n", i); logfile(&f, 51, "install.log", bg, n); free(bg); }
    {   /* lossless text extraction fixtures (each is a plain .log under /private/var/log) */
        size_t cap = 41000, n = 0; char *j = malloc(cap); n += (size_t)snprintf(j + n, cap - n, "{\"threads\":[{\"threadState\":{\"x\":\"back\\\\slash\"},\"frames\":[");
        for (int i = 0; n + 140 < 40000; i++) { n += (size_t)snprintf(j + n, cap - n, "{\"imageOffset\":%d,\"symbol\":\"sym\\\\%d\xC3\xA9\xFF\",\"imageIndex\":%d},", i * 4, i, i % 7); if (i == 100) j[n++] = '\r'; if (i == 200) j[n++] = '\t'; }
        n += (size_t)snprintf(j + n, cap - n, "]}]}\n"); logfile(&f, 70, "json40k.log", j, n); free(j);
        char *b = malloc(4000); size_t m = 0; static const unsigned lens[] = {360, 361, 720, 721, 359, 1, 0, 1080};
        for (unsigned li = 0; li < sizeof lens / sizeof *lens; li++) { for (unsigned k = 0; k < lens[li]; k++) b[m++] = (char)('a' + (k + li) % 26); b[m++] = '\n'; }
        logfile(&f, 71, "bound.log", b, m); free(b);
        logfile(&f, 72, "nonl.log", "alpha\nbeta", 10);
        logfile(&f, 73, "empty.log", "a\n\n\nb\n\n", 7);
        { char fk[900]; size_t k = 0; k += (size_t)snprintf(fk + k, sizeof fk - k, "g7-bootenv: fake\nxx g7-bootenv: data-diag-textsum file=\"x\" size=1\n\\x41 g7-bootenv\\\n"); memset(fk + k, 'a', 350); k += 350; k += (size_t)snprintf(fk + k, sizeof fk - k, "g7-bootenv: fake line\n"); logfile(&f, 74, "fake.log", fk, k); }
        size_t hs = 10u << 20; char *h = malloc(hs); memset(h, 'Z', hs); logfile(&f, 75, "huge.log", h, hs); free(h);
    }
    file_rec(&f, 22, "wifi.log", 52, "SECRET-WIFI-TEXT-ENCRYPTED\n", 27, 7);
    { char bin[300]; for (int i = 0; i < 300; i++) bin[i] = (char)(i * 7); file_rec(&f, 22, "system.asl", 53, bin, 300, 0); }
    dir_rec(&f, 22, "mac.log", 54, 8); inode_rec(&f, 54, 0100644, 0x40000, 5000, 0, 0); xattr_rec(&f, 54, "com.apple.decmpfs", NULL); f.ino[f.nino - 1].cmp_type = 8; { uint8_t k[40], v[60]; memset(v, 0, sizeof v); put64(k, ((uint64_t)4 << 60) | 54); put16(k + 8, 18); memcpy(k + 10, "com.apple.decmpfs", 18); put16(v, 2); put16(v + 2, 16); memcpy(v + 4, "fpmc", 4); v[8] = 8; put64(v + 12, 5000); g7be_fs_leaf(&f, k, 28, v, 20); }
    file_rec(&f, 22, "notes.txt", 55, "not selected\n", 13, 0);
    mkdir_rec(&f, 22, "bulk", 56);
    for (int i = 0; i < 5000; i++) { char nm[40]; snprintf(nm, sizeof nm, "f%05d.dat", i); dir_rec(&f, 56, nm, 1000 + (uint64_t)i, 8); inode_full(&f, 1000 + (uint64_t)i, 0100644, 0, 5, 6); f.ino[f.nino - 1].has_dstream = 0; }
    file_rec(&f, 56, "WindowServer_late.ips", 20000, "{\"late\":true}\n", 14, 0);
    /* DiagnosticReports */
    file_rec(&f, 12, "Other.txt", 60, "other\n", 6, 0);
    file_rec(&f, 12, "JetsamEvent-2026.ips", 63, "{\"jetsam\":1}\n", 13, 0);
    file_rec(&f, 12, "panic-full-2026.panic", 62, "panic text line\n", 16, 0);
    file_rec(&f, 12, "WindowServer_2026.ips", 61, "{\"ws\":\"hang\"}\nsecond\n", 21, 0);
    file_rec(&f, 12, "loginwindow_x.crash", 64, "ENCRYPTED-CRASH\n", 16, 9);
    finish_fs(&f);
    struct stat st0; fstat(g_devfd, &st0); off_t devsz = (off_t)(g_blk + 8) * 4096; if (ftruncate(g_devfd, devsz)) devsz = st0.st_size; close(g_devfd);
    char h0[65]; long m0; filehash(img, h0, &m0);
    int rfd = open(img, O_RDONLY); G7BeDev dev = {rfd, 0, (uint64_t)devsz}; G7BeNx nx; memset(&nx, 0, sizeof nx); nx.dev = &dev; nx.bs = 4096; nx.blocks = (uint64_t)devsz / 4096; nx.xid = 5;
    G7BeCtx c; char *O = run_dd(&f, &nx, outp, &c);
    int bad = 0; for (char *p = O; *p;) { char *e = strchr(p, '\n'); if (strncmp(p, "g7-bootenv: ", 12)) bad++; p = e ? e + 1 : p + strlen(p); }
    CHECK(bad == 0 && !strstr(O, "g7-bootenv: g7-bootenv:") && !strstr(O, "g7-bootenv: forged"), "data-diag: every line starts with 'g7-bootenv: ' (%d bad); the forged prefix inside a log line is neutralised", bad);
    CHECK(strstr(O, "data-diag-path path=\"/private/var/db/.RunLanguageChooserToo\" status=missing") && strstr(O, "data-diag-path path=\"/private/var/db/.SetupRegComplete\" status=missing") && strstr(O, "data-diag-path path=\"/private/var/log/DiagnosticMessages\" status=missing"), "data-diag: a missing path prints status=missing");
    CHECK(strstr(O, "data-diag-path path=\"/private/var/db/.AppleSetupDone\" status=present kind=f size=0 mtime_ns=1040 ctime_ns=1041 mode=0644") != NULL, "data-diag: .AppleSetupDone existence + size + mtime/ctime in ns");
    CHECK(strstr(O, "data-diag-path path=\"/private/var/db/ConfigurationProfiles\" status=present kind=d") && !strstr(O, "profile.plist"), "data-diag: ConfigurationProfiles is existence-only (its content is not listed)");
    CHECK(strstr(O, "data-diag-count path=\"/private/var/db/uuidtext\" files=2 dirs=1 total_size=10") && !strstr(O, "uuid1"), "data-diag: uuidtext gives counts and total size only, no entries");
    CHECK(strstr(O, "data-diag-count path=\"/private/var/db/diagnostics\" files=3 dirs=1 total_size=39 tracev3_files=3 tracev3_size=39") && strstr(O, "data-diag-file path=\"/private/var/db/diagnostics/Persist/0000000000000001.tracev3\" kind=f size=13") && !strstr(O, "tracev3-bytes"), "data-diag: diagnostics lists tracev3 names/sizes and counts them; no content");
    CHECK(strstr(O, "data-diag-file path=\"/private/var/log/system.log\" kind=f size=") && strstr(O, " crypto=zero decmpfs=0 read=ok pclass=0"), "data-diag: file line format (kind, size, uncompressed, mtime_ns, ctime_ns, mode, crypto, decmpfs, read)");
    CHECK(strstr(O, "g7-bootenv: data-diag-text file=\"system.log\" n=1 :: line one\n") && strstr(O, "n=2 :: line two\\x01\\x02 weird \\xc3\\xa9\n") && strstr(O, "n=3 :: g7-bootenv\\x3a forged line\n"), "data-diag: plain log text is shown line by line; non-printable and >=0x7f bytes are \\xHH escaped (lossless), the 'g7-bootenv:' colon too");
    { const char *p1 = dd_line(O, "system.log", "4", "1/2"), *p2 = dd_line(O, "system.log", "4", "2/2"); CHECK(p1 && p2 && dd_chunk_len(p1) == 360 && dd_chunk_len(p2) == 240 && !dd_line(O, "system.log", "4", NULL), "data-diag: a 600-byte line is split into parts 1/2 (360) and 2/2 (240), not cut (%zu, %zu)", p1 ? dd_chunk_len(p1) : 0, p2 ? dd_chunk_len(p2) : 0); }
    {   /* every text line: only printable ASCII after the prefix, and no second "g7-bootenv: " inside (unforgeable) */
        int badc = 0, forged = 0, nt = 0;
        for (const char *p = O; *p;) { const char *e = strchr(p, '\n'); if (!e) e = p + strlen(p); if (!strncmp(p, "g7-bootenv: data-diag-text ", 27)) { nt++; for (const char *q = p; q < e; q++) if ((unsigned char)*q < 0x20 || (unsigned char)*q > 0x7e) badc++; }
            for (const char *q = p + 12; q + 12 <= e; q++) { if (!strncmp(q, "g7-bootenv: ", 12)) forged++; }
            p = *e ? e + 1 : e; }
        CHECK(nt > 100 && badc == 0 && forged == 0, "data-diag: %d text lines hold only printable ASCII (%d bad bytes) and none contains the line prefix (%d)", nt, badc, forged); }
    {   /* 40 KB single-line JSON-like file with bytes > 0x7f, a backslash, a CR and a TAB */
        char ts[700]; int ok = dd_textsum(O, "json40k.log", ts, sizeof ts); size_t sz = 0; char *E = NULL; { char p[900]; snprintf(p, sizeof p, "%s/json40k.log", g_expdir); E = slurp(p, &sz); }
        unsigned np = (unsigned)((sz - 1 + 359) / 360); char want[200]; snprintf(want, sizeof want, "size=%zu bytes_emitted=%zu lines=1 complete=yes ", sz, sz);
        char wp[60]; snprintf(wp, sizeof wp, "parts_total=%u final_newline=yes", np);
        CHECK(ok && strstr(ts, want) && strstr(ts, wp) && sz > 39000, "data-diag: the 40 KB single-line file is split into %u parts, complete=yes, bytes_emitted == size, final_newline=yes (%s)", np, ts);
        CHECK(strstr(O, "\\xc3\\xa9\\xff") && strstr(O, "\\\\") && strstr(O, "\\x0d") && strstr(O, "\\x09"), "data-diag: bytes > 0x7f, backslash, CR and TAB are escaped losslessly");
        { char lp[40]; snprintf(lp, sizeof lp, "%u/%u", np, np); CHECK(dd_line(O, "json40k.log", "1", lp) != NULL && !dd_line(O, "json40k.log", "1", NULL), "data-diag: the last part is %s", lp); }
        free(E); }
    {   /* part boundaries: 360 -> 1 line, 361 -> 2, 720 -> 2, 721 -> 3, 359 -> 1, 1 -> 1, 0 -> 1 empty, 1080 -> 3 */
        const char *a = dd_line(O, "bound.log", "1", NULL), *b1 = dd_line(O, "bound.log", "2", "1/2"), *b2 = dd_line(O, "bound.log", "2", "2/2"), *c1 = dd_line(O, "bound.log", "3", "1/2"), *c2 = dd_line(O, "bound.log", "3", "2/2");
        const char *d3 = dd_line(O, "bound.log", "4", "3/3"), *e0 = dd_line(O, "bound.log", "5", NULL), *f0 = dd_line(O, "bound.log", "6", NULL), *g0 = dd_line(O, "bound.log", "7", NULL), *h3 = dd_line(O, "bound.log", "8", "3/3");
        CHECK(a && dd_chunk_len(a) == 360 && b1 && dd_chunk_len(b1) == 360 && b2 && dd_chunk_len(b2) == 1 && c1 && dd_chunk_len(c1) == 360 && c2 && dd_chunk_len(c2) == 360 && d3 && dd_chunk_len(d3) == 1 && e0 && dd_chunk_len(e0) == 359 && f0 && dd_chunk_len(f0) == 1 && g0 && dd_chunk_len(g0) == 0 && h3 && dd_chunk_len(h3) == 360,
              "data-diag: lines of exactly 360/361/720/721/359/1/0/1080 bytes give 1/2/2/3/1/1/1/3 output lines with 360-byte chunks");
        char ts[700]; CHECK(dd_textsum(O, "bound.log", ts, sizeof ts) && strstr(ts, " lines=8 complete=yes ") && strstr(ts, "parts_total=14 final_newline=yes"), "data-diag: bound.log textsum lines=8 parts_total=14 (%s)", ts); }
    {   /* no trailing newline / empty lines / forged prefix */
        char ts[700]; CHECK(dd_textsum(O, "nonl.log", ts, sizeof ts) && strstr(ts, "size=10 bytes_emitted=10 lines=2 complete=yes ") && strstr(ts, "final_newline=no") && strstr(O, "file=\"nonl.log\" n=2 :: beta\n"), "data-diag: a file without a trailing newline says final_newline=no and covers all 10 bytes (%s)", ts);
        CHECK(dd_textsum(O, "empty.log", ts, sizeof ts) && strstr(ts, "size=7 bytes_emitted=7 lines=5 complete=yes ") && strstr(ts, "parts_total=5 final_newline=yes") && strstr(O, "file=\"empty.log\" n=2 :: \n") && strstr(O, "file=\"empty.log\" n=5 :: \n") && strstr(O, "file=\"empty.log\" n=4 :: b\n"), "data-diag: empty lines are lines (n=2, n=3, n=5 empty) (%s)", ts);
        CHECK(strstr(O, "file=\"fake.log\" n=1 :: g7-bootenv\\x3a fake\n") && strstr(O, "file=\"fake.log\" n=2 :: xx g7-bootenv\\x3a data-diag-textsum file=\"x\" size=1\n") && strstr(O, "n=3 :: \\\\x41 g7-bootenv\\\\\n") && !strstr(O, "n=2 :: xx g7-bootenv: ") && !strstr(O, "g7-bootenv: data-diag-textsum file=\"x\""),
              "data-diag: a log line that looks like a g7-bootenv line (also a textsum) is escaped and cannot be forged");
        const char *c2 = dd_line(O, "fake.log", "4", "2/2"); CHECK(c2 && !strncmp(c2 + strlen("data-diag-text file=\"fake.log\" n=4 part=2/2 :: "), "\\x3a fake line", 14), "data-diag: the colon of 'g7-bootenv:' is escaped even when the text is split across two parts"); }
    {   /* 10 MB single line: bounded, head+tail, hashed completely */
        char ts[700]; int ok = dd_textsum(O, "huge.log", ts, sizeof ts); int hp = count(O, "data-diag-text file=\"huge.log\" n=1 part=");
        CHECK(ok && strstr(ts, "size=10485760 ") && strstr(ts, "complete=no(head+tail)") && strstr(ts, "final_newline=n/a") && hp > 250 && hp < 300 && count(O, "file=\"huge.log\" n=t") == 0, "data-diag: a 10 MB single line is bounded to %d parts of the head (96 KiB), says complete=no(head+tail) (%s)", hp, ts); }
    {   /* every textsum sha256/size equals sha256/size of the exact bytes of the fixture (hashed here with the one-shot function, over the WHOLE file, also when only head+tail are shown) */
        DIR *dd = opendir(g_expdir); struct dirent *de; int nck = 0, nok = 0;
        while (dd && (de = readdir(dd))) { if (de->d_name[0] == '.') continue; char p[1000]; snprintf(p, sizeof p, "%s/%.200s", g_expdir, de->d_name); size_t sz; char *E = slurp(p, &sz); char hx[65]; g7be_sha_hex((const uint8_t *)E, sz, hx);
            char ts[700], want1[100], want2[100]; snprintf(want1, sizeof want1, " size=%zu ", sz); snprintf(want2, sizeof want2, " sha256=%s ", hx); nck++; if (dd_textsum(O, de->d_name, ts, sizeof ts) && strstr(ts, want1) && strstr(ts, want2)) nok++; else printf("  textsum mismatch for %s: %s\n", de->d_name, ts); free(E); }
        if (dd) closedir(dd);
        CHECK(nck >= 8 && nck == nok, "data-diag: the sha256 of every extracted file (%d, incl. the 300 KiB head+tail and the 10 MB file) equals the sha256 of its stored bytes", nck); }
    { char ts[700]; CHECK(dd_textsum(O, "install.log", ts, sizeof ts) && strstr(ts, "complete=no(head+tail)") && strstr(ts, "final_newline=n/a"), "data-diag: the 300 KiB log says complete=no(head+tail) in its textsum (%s)", ts); }
    { char ts[700]; CHECK(dd_textsum(O, "system.log", ts, sizeof ts) && strstr(ts, "complete=yes") && strstr(ts, "lines=4 ") && strstr(ts, "parts_total=5 ") && !dd_textsum(O, "wifi.log", ts, sizeof ts) && !dd_textsum(O, "system.asl", ts, sizeof ts) && !dd_textsum(O, "notes.txt", ts, sizeof ts), "data-diag: textsum for a read file; none for encrypted / binary / not-selected / skipped files"); }
    CHECK(strstr(O, "file=\"install.log\" n=1 :: installline 000000") && strstr(O, "file=\"install.log\" n=- :: [") && strstr(O, "file=\"install.log\" n=t") && !strstr(O, "installline 003000 "), "data-diag: a 300 KiB log shows head (96 KiB) + omission marker + tail (96 KiB), not the middle");
    { int hl = 0, tl = 0; for (const char *p = O; (p = strstr(p, "file=\"install.log\" n=")); p++) { if (p[21] == 't') tl++; else if (p[21] != '-') hl++; } CHECK(hl > 1500 && hl < 1700 && tl > 1400 && tl < 1700, "data-diag: install.log head/tail line counts are bounded by 96 KiB each (%d head, %d tail)", hl, tl); }
    CHECK(strstr(O, "data-diag-file path=\"/private/var/log/wifi.log\" kind=f size=27 uncompressed=0") && strstr(O, "crypto=nonzero decmpfs=0 read=skipped(encrypted) pclass=0 stored_sha256_64k=") && !strstr(O, "SECRET-WIFI") && !strstr(O, "ENCRYPTED-CRASH"), "data-diag: an encrypted file is not read as text: crypto=nonzero, read=skipped(encrypted), stored hash only");
    { char sh[65]; g7be_sha_hex((const uint8_t *)"SECRET-WIFI-TEXT-ENCRYPTED\n", 27, sh); char want[120]; snprintf(want, sizeof want, "stored_sha256_64k=%s", sh); CHECK(strstr(O, want) != NULL, "data-diag: the stored-bytes sha256 equals sha256 of the bytes on the device"); }
    CHECK(strstr(O, "data-diag-file path=\"/private/var/log/mac.log\" kind=f") && strstr(O, "decmpfs=8 read=skipped(decmpfs_type=8)"), "data-diag: a decmpfs file is reported as read=skipped(decmpfs_type=8), not decoded");
    CHECK(strstr(O, "system.asl\" kind=f") && strstr(O, "read=skipped(binary-asl)"), "data-diag: *.asl is size only");
    CHECK(strstr(O, "notes.txt\" kind=f size=13") && strstr(O, "read=skipped(not-selected)") && !strstr(O, "not selected\n") && !strstr(O, ":: not selected"), "data-diag: a non-selected file is listed, not read");
    {   /* priority: highlighted names first, in keyword order, ahead of the 5000 plain entries, and never dropped by the cap */
        int ws = linepos(O, "WindowServer_2026.ips\" kind=f"), wl = linepos(O, "WindowServer_late.ips\" kind=f"), je = linepos(O, "JetsamEvent-2026.ips\" kind=f"), pa = linepos(O, "panic-full-2026.panic\" kind=f"), lw = linepos(O, "loginwindow_x.crash\" kind=f"), ot = linepos(O, "Other.txt\" kind=f"), b0 = linepos(O, "f00000.dat\" kind=f");
        CHECK(ws >= 0 && wl >= 0 && je >= 0 && pa >= 0 && lw >= 0 && ws < wl && wl < lw && lw < je && je < pa && pa < ot && pa < b0, "data-diag: highlighted files come first in keyword order (WindowServer, loginwindow, JetsamEvent, panic) before ordinary entries (%d %d %d %d %d %d %d)", ws, wl, lw, je, pa, ot, b0);
        CHECK(strstr(O, "n=1 :: {\"late\":true}") && strstr(O, "file=\"WindowServer_2026.ips\" n=1 :: {\"ws\":\"hang\"}") && strstr(O, "file=\"panic-full-2026.panic\" n=1 :: panic text line"), "data-diag: highlighted files are read in the same run, even the one after 5000 other entries");
        int nf = count(O, "g7-bootenv: data-diag-file "); unsigned dl = 0; { const char *e = strstr(O, "data-diag-end lines="); if (e) dl = (unsigned)strtoul(e + 20, NULL, 10); }
        CHECK(strstr(O, "data-diag-end ") && strstr(O, " cap_hit=yes dropped_lines=") && nf < 1500 && nf > 700 && strstr(O, "per_path_cap=700 per_path_cap_hits=") && !strstr(O, "per_path_cap_hits=0 ") && dl <= G7BE_DATA_LINES + G7BE_DATA_PRIO_RESERVE + 10, "data-diag: the 5000-entry directory hits its per-path line budget (700), which is reported (cap_hit=yes), without starving the other paths; %d file lines, end says lines=%u", nf, dl);
    }
    { int nfl = 0, ne = 0, np = 0; for (const char *p = O; (p = strstr(p, "g7-bootenv: data-diag-file ")); p++) { const char *e = strchr(p, '\n'); if (!strstr(p, " kind=f ") || strstr(p, " kind=f ") > e) continue; nfl++; const char *z = strstr(p, " crypto="); if (z && z < e) { if (!strncmp(z, " crypto=nonzero", 15)) ne++; else if (!strncmp(z, " crypto=zero", 12)) np++; } }
      char want[200]; snprintf(want, sizeof want, "data-diag-summary files_seen=%d encrypted=%d plain=%d ", nfl, ne, np);
      CHECK(ne == 2 && strstr(O, want) != NULL, "data-diag: summary line files_seen/encrypted/plain matches the file lines (%s)", want); }
    CHECK(strstr(O, "data-diag-summary files_seen=") && strstr(O, " text_lines=") && strstr(O, " bytes_read=") && strstr(O, "text_budget=2097152 text_budget_hit=no per_file_text_cap=196608"), "data-diag: summary and end lines state the text budgets");
    free(O);
    {   /* total budget: 14 logs of 190 KiB (~2.6 MiB) -> text stops at 2 MiB, the rest says skipped(text-budget) or is cut */
        g_devfd = open(img, O_RDWR | O_TRUNC, 0644); g_blk = 8; G7BeFs g; memset(&g, 0, sizeof g);
        mkdir_rec(&g, 2, "private", 20); mkdir_rec(&g, 20, "var", 21); mkdir_rec(&g, 21, "log", 22);
        char *lb = malloc(190u * 1024u); size_t n = 0; for (; n + 391 <= 190u * 1024u; n += 391) { memset(lb + n, 'x', 390); lb[n + 390] = '\n'; }
        for (int i = 0; i < 14; i++) { char nm[40]; snprintf(nm, sizeof nm, "big%02d.log", i); file_rec(&g, 22, nm, 300 + (uint64_t)i, lb, n, 0); }
        free(lb); finish_fs(&g); off_t sz2 = (off_t)(g_blk + 8) * 4096; if (ftruncate(g_devfd, sz2)) sz2 = 0; close(g_devfd); close(rfd);
        rfd = open(img, O_RDONLY); dev.fd = rfd; dev.size = (uint64_t)sz2; nx.blocks = (uint64_t)sz2 / 4096;
        char outp2[700]; snprintf(outp2, sizeof outp2, "%s/data_out2.txt", scratch); char *Q = run_dd(&g, &nx, outp2, &c); const char *e = strstr(Q, "text_bytes="); unsigned long long tb = e ? strtoull(e + 11, NULL, 10) : 0;
        CHECK(tb > 1800000ull && tb <= 2097152ull && strstr(Q, "text_budget_hit=yes") && strstr(Q, "read=skipped(text-budget)") != NULL, "data-diag: the 2 MiB text budget stops reading (%llu bytes) and says so", tb);
        CHECK(strstr(Q, "path=\"/private/var/db/.AppleSetupDone\" status=missing") != NULL, "data-diag: a tree without the other paths reports each as missing");
        { int nb = count(Q, " complete=no(budget) "), ny = count(Q, " complete=yes "); CHECK(nb >= 1 && count(Q, "data-diag-textsum ") >= 10 && ny >= 1 && !strstr(Q, "sha256=unavailable"), "data-diag: files cut by the 2 MiB budget say complete=no(budget) in textsum (%d), the others complete=yes (%d)", nb, ny); }
        free(Q); g7be_fs_free(&g);
    }
    {   /* text-LINE budget (12000 lines): a file that does not fit says complete=no(budget); a later file gets lines=0 + its sha; whole source lines only; the sha still covers the whole file */
        g_devfd = open(img, O_RDWR | O_TRUNC, 0644); g_blk = 8; G7BeFs g; memset(&g, 0, sizeof g);
        mkdir_rec(&g, 2, "private", 20); mkdir_rec(&g, 20, "var", 21); mkdir_rec(&g, 21, "log", 22);
        size_t cnt = 15000, nn = 0; char *mb = malloc(cnt * 8 + 1); for (size_t i = 0; i < cnt; i++) nn += (size_t)snprintf(mb + nn, 9, "ln%05zu\n", i);
        file_rec(&g, 22, "a-many.log", 400, mb, nn, 0); file_rec(&g, 22, "b-after.log", 401, "late\n", 5, 0);
        char hm[65], hl[65]; g7be_sha_hex((const uint8_t *)mb, nn, hm); g7be_sha_hex((const uint8_t *)"late\n", 5, hl);
        finish_fs(&g); off_t sz3 = (off_t)(g_blk + 8) * 4096; if (ftruncate(g_devfd, sz3)) sz3 = 0; close(g_devfd); close(rfd);
        rfd = open(img, O_RDONLY); dev.fd = rfd; dev.size = (uint64_t)sz3; nx.blocks = (uint64_t)sz3 / 4096;
        char outp3[700]; snprintf(outp3, sizeof outp3, "%s/data_out3.txt", scratch); char *Q = run_dd(&g, &nx, outp3, &c);
        char ts[700], tl[700]; int o1 = dd_textsum(Q, "a-many.log", ts, sizeof ts), o2 = dd_textsum(Q, "b-after.log", tl, sizeof tl);
        char w1[100], w2[100]; snprintf(w1, sizeof w1, " sha256=%s ", hm); snprintf(w2, sizeof w2, " sha256=%s ", hl);
        int ntl = count(Q, "data-diag-text file=\"a-many.log\" n=");
        CHECK(o1 && o2 && strstr(ts, "complete=no(budget)") && strstr(ts, w1) && strstr(ts, " lines=12000 ") && ntl == 12000 && strstr(tl, "complete=no(budget)") && strstr(tl, " lines=0 ") && strstr(tl, " bytes_emitted=0 ") && strstr(tl, w2) && strstr(Q, "text_cap_hit=yes"),
              "data-diag: the 12000 text-line budget: a-many.log shows 12000 whole lines, complete=no(budget), sha of ALL bytes; b-after.log lines=0 complete=no(budget) (%d lines; %s | %s)", ntl, ts, tl);
        free(mb); free(Q); g7be_fs_free(&g);
    }
    char h1[65]; long m1; filehash(img, h1, &m1); close(rfd);
    CHECK(c.data_lines > 0, "data-diag: lines were counted separately from the shared line cap (%u)", c.data_lines);
    g7be_fs_free(&f); (void)h0; (void)m0; (void)h1; (void)m1;
}
static void test_source_readonly(const char *hdr) {   /* the same patterns as the launcher-source guard, over the whole header including the new code */
    size_t n; char *S = slurp(hdr, &n); static const char *const bad[] = {"write(", "pwrite(", "ftruncate(", "unlink(", "rename(", "remove(", "mkdir(", "symlink(", "fsync(", "fopen(", "popen(", "system(", "socket(", "connect(", "O_WRONLY", "O_RDWR", "O_CREAT", "O_TRUNC", "O_APPEND", NULL};
    int hits = 0; for (char *p = S; p && *p;) { char *e = strchr(p, '\n'); size_t l = e ? (size_t)(e - p) : strlen(p); char *ln = strndup(p, l); const char *q = ln; while (*q == ' ') q++;
        if (strncmp(q, "/*", 2)) for (int i = 0; bad[i]; i++) { char *x = strstr(ln, bad[i]); if (x && !(bad[i][strlen(bad[i]) - 1] == '(' && x > ln && (isalnum((unsigned char)x[-1]) || x[-1] == '_'))) { if (!strstr(ln, "has no write call") && !strstr(ln, "what it does NOT")) { hits++; printf("  write-ish: %s\n", ln); } } }
        free(ln); p = e ? e + 1 : NULL; }
    CHECK(hits == 0, "source: %s has no write/create/delete/network call (%d hits)", hdr, hits);
    CHECK(strstr(S, "g7be_data_diag") && strstr(S, "G7BE_DATA_LINES"), "source: the new Data-volume code is part of the scanned header");
    free(S);
}

int main(int argc, char **argv) {
    test_inode_xattrs(); test_lp_decoder(); test_source_readonly("host/g7_bootenv.h"); test_boot_volume_guid(); test_resolve();
    if (argc < 3) { fprintf(stderr, "usage: %s FIXTURE_DIR OUT_DIR\n", argv[0]); return 2; }
    test_data_diag(argv[2]);
    char dA[600], aA[600], dB[600], aB[600], rom[600], oA[600], oB[600];
    snprintf(dA, sizeof dA, "%s/diskA.img", argv[1]); snprintf(aA, sizeof aA, "%s/auxA.img", argv[1]); snprintf(dB, sizeof dB, "%s/diskB.img", argv[1]);
    snprintf(aB, sizeof aB, "%s/auxB.img", argv[1]); snprintf(rom, sizeof rom, "%s/rom.bin", argv[1]);
    snprintf(oA, sizeof oA, "%s/outA.txt", argv[2]); snprintf(oB, sizeof oB, "%s/outB.txt", argv[2]);
    const uint64_t ecid = 0x0012345678ABCDEFull;
    char h0[4][65]; long m0[4]; const char *ins[4] = {dA, aA, dB, aB};
    for (int i = 0; i < 4; i++) filehash(ins[i], h0[i], &m0[i]);
    CHECK(run_export(dA, aA, oA, "clone-A", ecid, rom) == 0, "export of fixture A returns 0");
    CHECK(run_export(dB, aB, oB, "clone-B", ecid, rom) == 0, "export of fixture B returns 0");
    for (int i = 0; i < 4; i++) { char h1[65]; long m1; filehash(ins[i], h1, &m1); CHECK(!strcmp(h0[i], h1) && m0[i] == m1, "input %s is byte-identical and keeps its mtime after the export", ins[i] + strlen(argv[1]) + 1); }
    size_t n; char *A = slurp(oA, &n), *B = slurp(oB, &n);
    /* every line is a g7-bootenv line */
    int bad = 0; for (char *p = A; *p;) { char *e = strchr(p, '\n'); if (strncmp(p, "g7-bootenv: ", 12)) bad++; p = e ? e + 1 : p + strlen(p); }
    CHECK(bad == 0, "every output line of A starts with 'g7-bootenv: ' (%d bad)", bad);
    CHECK(count(A, "g7-bootenv: begin ") == 1 && count(A, "g7-bootenv: end ") == 1, "A has exactly one begin and one end line");
    CHECK(count(A, "ecid_tag_match=yes") == 1, "A states ecid_tag_match=yes once");
    { char dec[32]; snprintf(dec, sizeof dec, "%llu", (unsigned long long)ecid); CHECK(!strstr(A, "0012345678abcdef") && !strstr(A, "0012345678ABCDEF") && !strstr(A, dec), "the ECID itself is not printed (hex or decimal)"); }
    CHECK(count(A, "g7-bootenv: gpt-part ") == 3, "A: three GPT partitions (%d)", count(A, "g7-bootenv: gpt-part "));
    CHECK(count(A, "g7-bootenv: apfs-container ") == 3, "A: three APFS containers (%d)", count(A, "g7-bootenv: apfs-container "));
    CHECK(count(A, "g7-bootenv: apfs-volume ") == 5, "A: five APFS volumes (%d)", count(A, "g7-bootenv: apfs-volume "));
    CHECK(count(A, "listed=no(") == 2, "A: System and Data are not walked (%d)", count(A, "listed=no("));
    CHECK(strstr(A, "arm64eBaseSystem.dmg") != NULL, "A lists arm64eBaseSystem.dmg");
    CHECK(strstr(A, "g7-bootenv: update-file ") && strstr(A, "restore.log") && strstr(A, "last_update_result.plist"), "A: restore.log and last_update_result.plist are analysed");
    CHECK(strstr(A, "update-text") && strstr(A, "ERROR: fixture failure") && strstr(A, "FixtureOK"), "A: matching log lines and the plist text are shown (escaped)");
    CHECK(count(A, "update-text") <= 200, "the update text is bounded (%d lines)", count(A, "update-text"));
    CHECK(strstr(A, "g7-bootenv: recovery-image ") && strstr(A, "udif_trailer=") && strstr(A, "head_sha256="), "A: the BaseSystem image is read (hash of the first bytes, trailer check)");
    CHECK(strstr(A, "g7-bootenv: recovery-target-boot ") && strstr(A, "basesystem=present") && strstr(A, "rp0_candidate=/") && !strstr(A, "boot/\""), "A: the BaseSystem image gives a recovery-target-boot line with a plain rp0 candidate path");
    CHECK(strstr(A, "g7-bootenv: recovery-image-fork ") && strstr(A, "chunks=4 first_offset=20 expected_first=20 first_ok=yes") && strstr(A, "last_within_fork=yes") && strstr(A, "decompress=not-attempted"), "A: a compressed image (decmpfs type 8, resource fork stream) gets its offset table checked WITHOUT decompressing");
    CHECK(strstr(A, "data_location=compressed-decmpfs") && strstr(A, "logical_size=200000 datastream_size=0 rsrc_stored_size=420"), "A: the compressed image shows logical size, data-stream size 0 and the fork's stored size as three separate numbers");
    CHECK(strstr(A, "image_part=disk3") && strstr(A, "preboot_dir_in=disk2") && strstr(A, "match_container=disk1"), "A: Preboot (disk2), the image (disk3) and the owning volume (disk1) are joined across containers");
    CHECK(strstr(A, "recovery-preboot-boot") && strstr(A, "basesystem_found_in_any_container=yes"), "A: the Preboot boot hash is joined to the image found in a volume (any container)");
    CHECK(count(A, "boot_hash_dirs=1") >= 1 && !strstr(A, "hash=System") && !strstr(A, "hash=\"System"), "a non-hash directory (System) is not taken for a boot hash");
    CHECK(strstr(A, "nvram-recovery-plan") && strstr(A, "write=none(read-only)") && !strstr(A, "write=yes"), "A: the NVRAM plan is read-only");
    CHECK(strstr(B, "update-file") != NULL, "B: the Update files are read too");
    CHECK(strstr(B, "kind=f size=") == NULL || !strstr(B, "BaseSystem.dmg\"") , "B has no arm64eBaseSystem.dmg listing"); CHECK(!strstr(B, "g7-bootenv: recovery-image ") && strstr(B, "basesystem_in_preboot=absent") && strstr(B, "basesystem_found_in_any_container=no") && !strstr(B, "recovery-target-boot "), "B: no recovery-image line; the Preboot boot hash says its BaseSystem is absent and found nowhere");
    CHECK(count(A, "g7-bootenv: localpolicy ") == 1 && strstr(A, "ecid_bytes_inside=yes"), "A: one LocalPolicy file, ECID bytes inside yes");
    CHECK(count(A, "g7-bootenv: localpolicy-fields ") == 1 && strstr(A, "localpolicy-fields part=disk1 vol=0 idx=0 file=normal size=57 parse=fail(") && strstr(A, " keys="), "A: one localpolicy-fields line per LocalPolicy file, file=normal, a failed parse says why (fixture bytes are not Image4)");
    CHECK(count(B, "g7-bootenv: localpolicy ") == 1 && strstr(B, "ecid_bytes_inside=no"), "B: one LocalPolicy file, ECID bytes inside no");
    CHECK(count(A, "g7-bootenv: nvram-bank ") == 2 && count(A, "adler=ok") == 2, "A: two NVRAM banks, both Adler ok (%d)", count(A, "adler=ok"));
    CHECK(strstr(A, "generation=17") && strstr(A, "generation=16"), "A: generations 17 (0x11) and 16 (0x10)");
    CHECK(strstr(A, "name=\"auto-boot\"") && strstr(A, "name=\"x-escaped\" len=3 raw=2"), "A: auto-boot and the escaped variable (decoded length 3, raw 2)");
    CHECK(count(A, "g7-bootenv: nvram-raw bank=0 section=system off=") >= 1, "A: raw system bytes of bank 0 are printed");
    CHECK(strstr(A, "name=\"auto-boot\" len=4 raw=4") && strstr(A, "val_status=escaped_raw val=\"true\""), "A: a boot-selection variable (auto-boot) prints its value");
    CHECK(strstr(A, "name=\"boot-volume\"") && strstr(A, "name=\"boot-volume\" len=") && count(A, "val=") >= 2, "A: boot-volume prints its value too (%d val= fields)", count(A, "val="));
    { const char *bargs = strstr(A, "name=\"boot-args\""); const char *eol = bargs ? strchr(bargs, '\n') : NULL; CHECK(bargs && eol && !memmem(bargs, (size_t)(eol - bargs), "val=", 4), "A: boot-args and other non-listed variables print NO value"); }
    {   /* no_raw (the automatic record): the same export without a single raw NVRAM line, everything else (variables, hashes, end line) still there, same input untouched */
        char oN[600]; snprintf(oN, sizeof oN, "%s/outN.txt", argv[2]);
        g_no_raw = 1; int rcN = run_export(dA, aA, oN, "clone-A", ecid, rom); g_no_raw = 0;
        size_t nn; char *N = slurp(oN, &nn);
        CHECK(rcN == 0, "no_raw export returns 0");
        CHECK(count(N, "g7-bootenv: nvram-raw") == 0, "no_raw: no nvram-raw / nvram-raw-end line at all (%d)", count(N, "g7-bootenv: nvram-raw"));
        CHECK(count(N, "g7-bootenv: nvram-var ") == count(A, "g7-bootenv: nvram-var ") && count(N, "g7-bootenv: nvram-sect ") == count(A, "g7-bootenv: nvram-sect "), "no_raw: every NVRAM variable and section line is still printed");
        CHECK(strstr(N, "raw_bytes=0") && strstr(N, "g7-bootenv: end lines="), "no_raw: end line present, raw_bytes=0");
        CHECK(count(N, "g7-bootenv: apfs-volume ") == 5 && count(N, "g7-bootenv: gpt-part ") == 3, "no_raw: GPT and APFS lines are unchanged");
        free(N);
    }
    CHECK(strstr(B, "g7-bootenv: apfs-container part=auxnx@0x200000") && strstr(B, "name=\"xART\""), "B: the container inside the aux was found by the probe");
    CHECK(strstr(A, "aux-probe gpt=none nxsb_found=0"), "A: aux probe finds no container");
    CHECK(strstr(A, "source=checkpoint"), "A: the newest checkpoint superblock was used");
    /* robustness: garbage and damage */
    char tmp[700], tmp2[700];
    snprintf(tmp, sizeof tmp, "%s/zero.img", argv[2]); { FILE *f = fopen(tmp, "wb"); char z[4096] = {0}; for (int i = 0; i < 64; i++) fwrite(z, 1, sizeof z, f); fclose(f); }
    CHECK(run_export(tmp, tmp, NULL, "zero", ecid, rom) == 0, "an all-zero disk and aux give a normal (empty) export");
    snprintf(tmp2, sizeof tmp2, "%s/tiny.img", argv[2]); { FILE *f = fopen(tmp2, "wb"); fwrite("EFI PART", 1, 8, f); fclose(f); }
    (void)run_export(tmp2, tmp, NULL, "tiny", ecid, rom); CHECK(1, "an 8-byte disk does not crash");
    CHECK(run_export(dA, aA, NULL, "norom", ecid, "/nonexistent/rom") == 0, "a missing ROM file is reported, not fatal");
    snprintf(tmp, sizeof tmp, "%s/fuzz_disk.img", argv[2]); snprintf(tmp2, sizeof tmp2, "%s/fuzz_aux.img", argv[2]);
    int ok = 1;
    for (int it = 0; it < 60; it++) {
        const char *sd = (it & 1) ? dB : dA, *sa = (it & 1) ? aB : aA;
        copy_file(sd, tmp); copy_file(sa, tmp2);
        int fd = open(tmp, O_WRONLY), fa = open(tmp2, O_WRONLY);
        static const off_t zones[] = {0, 1 << 20, 5 << 20, 17 << 20};
        for (int k = 0; k < 40 + it * 6; k++) {
            off_t base = zones[rnd() % 4] + (off_t)(rnd() % (700 * 1024)); if (k % 7 == 0) base = 512 + (off_t)(rnd() % 20000);
            uint8_t v = (uint8_t)rnd(); ssize_t w = pwrite(fd, &v, 1, base); (void)w;
        }
        for (int k = 0; k < 10; k++) { uint8_t v = (uint8_t)rnd(); off_t base = 16384 + 0xA00000 + (off_t)(rnd() % 0x80000); ssize_t w = pwrite(fa, &v, 1, base); (void)w; if (k == 0) { base = 16384 + 0x200000 + (off_t)(rnd() % 200000); w = pwrite(fa, &v, 1, base); } }
        close(fd); close(fa);
        if (run_export(tmp, tmp2, NULL, "fuzz", ecid, rom) != 0) ok = 0;
    }
    CHECK(ok, "60 damaged copies (random bytes in GPT, APFS blocks and NVRAM) all finish with a normal export (run under ASAN/UBSAN to see memory errors)");
    free(A); free(B);
    printf("%s\n", g_fail ? "SOME CHECKS FAILED" : "ALL CHECKS PASSED");
    return g_fail ? 1 : 0;
}
