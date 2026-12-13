/* Henge Reference Test: import of an Android "GPU failure bundle" export (g7_aircap_<run>.zip from G7AirCaptureExport, or a ZIP of one pipefail_<hash> folder / the GPU dump
 * ZIP of G7ExecDumpExport), plus helpers for the results ZIP. Plain C, no Apple APIs: built for the app AND by tests/run.sh on a host (needs zlib only).
 * Bundle layout (libapplegfx-vulkan src/vulkan/pipeline_bundle.h): pipefail_<hash>/{state, vs.spv, fs.spv, vs.bc, fs.bc, exec-failure.txt}; run files segdump_*.bin; export-info.txt. */
#ifndef RT_BUNDLE_H
#define RT_BUNDLE_H
#include <stddef.h>
#include <stdint.h>

typedef struct rt_import rt_import_t;

typedef enum { RT_BLOB_NONE = 0, RT_BLOB_EMPTY, RT_BLOB_METALLIB, RT_BLOB_BITCODE, RT_BLOB_BITCODE_WRAPPER, RT_BLOB_SPIRV, RT_BLOB_OTHER } rt_blob_kind;
typedef enum { RT_PART_STATE = 0, RT_PART_VS_SPV, RT_PART_FS_SPV, RT_PART_VS_BC, RT_PART_FS_BC, RT_PART_EXEC, RT_PART_COUNT } rt_part;

/* What the first bytes of a blob are: MTLB (metallib container), 'BC' 0xC0DE (raw LLVM/AIR bitcode), 0x0B17C0DE (bitcode wrapper), SPIR-V magic (either endianness). */
rt_blob_kind rt_classify(const uint8_t *p, size_t n);
const char *rt_blob_kind_name(rt_blob_kind k);

/* Opens a ZIP held in memory (copied; stored/deflate, no ZIP64, no encryption) and finds the bundles. NULL + err text on failure. */
rt_import_t *rt_import_open(const uint8_t *zip, size_t n, char *err, size_t err_cap);
void rt_import_close(rt_import_t *);
int rt_import_bundle_count(const rt_import_t *);
const char *rt_import_bundle_dir(const rt_import_t *, int bundle);          /* path of the folder inside the ZIP, "" for files at the ZIP root */
const char *rt_import_bundle_field(const rt_import_t *, int bundle, const char *key);   /* parsed state keys: result translator origin vs_entry fs_entry vs_fn fs_fn vs_hash fs_hash dev_name; "" if absent */
int rt_import_bundle_desc_count(const rt_import_t *, int bundle);           /* number of desc.* lines of the state */
/* Part bytes (malloc'd, caller frees; crc and size checked). 0 ok, -1 part missing, -2 read/inflate error (err filled). */
int rt_import_part(const rt_import_t *, int bundle, rt_part part, uint8_t **out, size_t *n, char *err, size_t err_cap);
rt_blob_kind rt_import_part_kind(const rt_import_t *, int bundle, rt_part part);   /* RT_BLOB_NONE if the part is not in the ZIP */
int rt_import_segdump_count(const rt_import_t *);
int rt_import_entry_count(const rt_import_t *);
/* JSON of what was imported (malloc'd, NUL-terminated): entries counts, export-info.txt run id, per bundle the fields + the kind and size of every part. */
char *rt_import_summary_json(const rt_import_t *);

/* ---- output helpers ---- */
/* PNG (8-bit RGBA, zlib level 6, filter 0) from tightly or loosely packed pixels. bgra != 0: input is B,G,R,A and is swapped. 0 ok. malloc'd. */
int rt_png_encode(const uint8_t *px, uint32_t w, uint32_t h, size_t stride, int bgra, uint8_t **out, size_t *n);
typedef struct { uint64_t nonzero_px, fnv1a; uint8_t first[4], center[4]; } rt_pixel_stats_t;   /* first/center as stored (channel order of the input) */
void rt_pixel_stats(const uint8_t *px, uint32_t w, uint32_t h, size_t stride, uint32_t bytes_per_px, rt_pixel_stats_t *s);

/* Growing ZIP writer (stored, CRC-32, names are sanitized to a..z A..Z 0..9 . _ - / and never start with / or contain ..). */
typedef struct rt_zipw rt_zipw_t;
rt_zipw_t *rt_zipw_new(void);
int rt_zipw_add(rt_zipw_t *, const char *name, const void *data, size_t n);   /* 0 ok, -1 bad name/too big, -2 out of memory */
int rt_zipw_add_deflated(rt_zipw_t *, const char *name, const void *data, size_t n);   /* as rt_zipw_add, raw-deflated entry (stage 3) */
int rt_zipw_finish(rt_zipw_t *, uint8_t **out, size_t *n);                      /* malloc'd; frees the writer */
void rt_zipw_free(rt_zipw_t *);

/* Escapes s as a JSON string body (no quotes) into a malloc'd string. */
char *rt_json_escape(const char *s);
#endif
