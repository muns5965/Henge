#ifndef HV_JITSTATS_H
#define HV_JITSTATS_H
/* Diagnostics for the translation cache (g7-jit2). Header-only and free of HvMachine, so the host
   tests (tests/test_jitstats.c, any CPU) build the very same code the dispatcher runs.

   "Was this block translated before?" is answered two ways:
   - the hashed bitmaps (2^24 bits each, 2 MiB): cheap, always on with --stats, approximate: a block
     never seen before is reported as seen when its hash collides with an earlier one
     (probability about 1 - exp(-distinct/2^24), no false negatives);
   - the exact set (HV_STATS_EXACT or G7_STATS_EXACT = <max entries in thousands>, default 2048): every (VA, PA, flags)
     with the page generation and flush epoch of its last translation. Open addressing, grows by
     doubling, 24 bytes a slot, at most 2^22 slots (96 MiB) holding at most 2,936,012 keys (70%); beyond that
     it stops inserting and counts the overflow. Growth allocates the new table while the old one is still
     alive (the entries are moved, then the old one is freed), so the PEAK while growing is old + new: the
     last doubling takes 48 + 96 = 144 MiB for a moment and then stays at 96 MiB (the default of 2048
     thousand entries needs the 2^22 table). The table sizes and the peak are measured (cur_bytes, peak_bytes)
     and shown in the stats line. An optional budget (HV_STATS_EXACT_PEAK_MIB / G7_STATS_EXACT_PEAK_MIB,
     default none) refuses a growth whose old + new would pass it, before allocating, and counts the overflow
     like a full table: e.g. 100 stops at the 2^21-slot table (48 MiB, peak 72, 1.47 M keys). With no budget
     the results are what they were. Phone memory is tight: leave it off unless asked.
   Both are touched only under the translation lock. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define HV_JSTAT_BITMAP_BITS 24
#define HV_JSTAT_BITMAP_WORDS (1u << (HV_JSTAT_BITMAP_BITS - 6))

/* The hashes dispatch.c has always used for retrans_va / retrans_vapa (kept bit for bit). */
static inline uint32_t hv_jstat_hash_va(uint64_t va, uint32_t flags) {
    return (uint32_t)(((va >> 2) ^ flags) * 0x9e3779b97f4a7c15ull >> 40);
}
static inline uint32_t hv_jstat_hash_vapa(uint64_t va, uint64_t pa, uint32_t flags) {
    return (uint32_t)((((va >> 2) ^ flags) * 0x9e3779b97f4a7c15ull ^ pa * 0xc2b2ae3d27d4eb4full) >> 40);
}
/* hv_jstat_hash_va above XORs the flags into the low bits of the instruction index before it multiplies, so (VA, flags) and
   (VA ^ 4 * (f1 ^ f2), the other flags) hash alike: two different blocks 4 or 8 bytes apart under different state flags look
   like one, and retrans_va counts a first translation as "again" (tests/test_jit_counters.c measures it). It is kept bit for bit
   because the figures of earlier runs were made with it; the classification below uses this one, which keeps them apart. */
static inline uint32_t hv_jstat_hash_va_x(uint64_t va, uint32_t flags) {
    return (uint32_t)(((va >> 2) * 0x9e3779b97f4a7c15ull ^ (uint64_t)flags * 0xc2b2ae3d27d4eb4full) >> 40);
}
/* g7-jit4 (additive): the same (VA, PA) without the flags, to tell "translated again only because the state flags differ" (FP/SIMD
   trap, SP select, PAN: the same code twice) from the other repeats. The existing two hashes above are untouched. */
static inline uint32_t hv_jstat_hash_vapa_nf(uint64_t va, uint64_t pa) {
    return (uint32_t)(((va >> 2) * 0x9e3779b97f4a7c15ull ^ pa * 0xc2b2ae3d27d4eb4full) >> 40);
}
/* What a block just published is, given what the three bitmaps said BEFORE it was added (each is a "was already set"):
   again_va = (VA, flags) seen; again_vapa = (VA, PA, flags) seen; seen_pa = (VA, PA) seen under any flags.
   Exclusive, checked in this order. All approximate the way the bitmaps are (no false negatives). */
enum { HV_JCLASS_NEW, HV_JCLASS_AGAIN, HV_JCLASS_FLAGS_ONLY, HV_JCLASS_OTHER_PA, HV_JCLASS_N };
static inline int hv_jstat_classify(int again_va, int again_vapa, int seen_pa) {
    if (again_vapa) return HV_JCLASS_AGAIN;      /* same key again: a flush, a changed page, or a lost race */
    if (seen_pa) return HV_JCLASS_FLAGS_ONLY;    /* same code at the same place, other state flags */
    if (again_va) return HV_JCLASS_OTHER_PA;     /* the same VA and flags now backed by another physical page */
    return HV_JCLASS_NEW;
}

/* 1 if the bit was already set; sets it. */
static inline int hv_jstat_bitmap_test_set(uint64_t *bm, uint32_t h) {
    int was = (int)(bm[h >> 6] >> (h & 63) & 1);
    bm[h >> 6] |= 1ull << (h & 63);
    return was;
}

typedef struct {
    uint64_t va, pa_flags; /* pa_flags: the PA with the flags in bits 56..63 */
    uint32_t gen;          /* page generation at the last translation */
    uint32_t epoch1;       /* flush epoch of the last translation, plus one (0: empty slot) */
} HvJstatSlot;

typedef struct {
    HvJstatSlot *slot;
    uint64_t nslots, count, overflow;
    uint64_t max_slots; /* power of two */
    uint64_t cur_bytes, peak_bytes; /* the table now; the most held at once (old + new while growing) */
    uint64_t budget_bytes;          /* 0: none; else a growth whose old + new would pass it is refused */
} HvJstatExact;

static inline uint64_t hv_jstat_mix(uint64_t va, uint64_t pa_flags) {
    uint64_t x = va * 0x9e3779b97f4a7c15ull ^ (pa_flags + 0x632be59bd9b4e019ull) * 0xc2b2ae3d27d4eb4full;
    x ^= x >> 29;
    x *= 0xbf58476d1ce4e5b9ull;
    return x ^ (x >> 32);
}

/* max_entries: the most distinct keys to hold (rounded up to a power of two of slots at 70% load). */
static inline void hv_jstat_exact_init(HvJstatExact *s, uint64_t max_entries) {
    memset(s, 0, sizeof *s);
    uint64_t want = max_entries * 10 / 7 + 1, n = 1u << 12;
    while (n < want && n < (1ull << 22)) n <<= 1;
    s->max_slots = n;
}

/* Call after init: peak (old + new) memory allowed while growing, in bytes; 0 for none. */
static inline void hv_jstat_exact_set_budget(HvJstatExact *s, uint64_t bytes) { s->budget_bytes = bytes; }

static inline int hv_jstat_exact_grow(HvJstatExact *s) {
    uint64_t nn = s->nslots ? s->nslots * 2 : (1u << 12);
    if (nn > s->max_slots) return -1;
    uint64_t both = s->cur_bytes + nn * sizeof(HvJstatSlot); /* old and new are alive together */
    if (s->budget_bytes && both > s->budget_bytes) return -1; /* refused before allocating */
    HvJstatSlot *ns = (HvJstatSlot *)calloc(nn, sizeof *ns);
    if (!ns) return -1;
    if (both > s->peak_bytes) s->peak_bytes = both;
    for (uint64_t i = 0; i < s->nslots; i++) {
        HvJstatSlot *o = &s->slot[i];
        if (!o->epoch1) continue;
        uint64_t j = hv_jstat_mix(o->va, o->pa_flags) & (nn - 1);
        while (ns[j].epoch1) j = (j + 1) & (nn - 1);
        ns[j] = *o;
    }
    free(s->slot);
    s->slot = ns;
    s->nslots = nn;
    s->cur_bytes = nn * sizeof(HvJstatSlot);
    return 0;
}

/* Record a translation of (va, pa, flags) at page generation gen in flush epoch epoch.
   Returns: 0 new, 1 seen before (*old_gen and *old_epoch say when), -1 the table is full (not recorded). */
static inline int hv_jstat_exact_note(HvJstatExact *s, uint64_t va, uint64_t pa, uint32_t flags, uint32_t gen, uint32_t epoch,
                                      uint32_t *old_gen, uint32_t *old_epoch) {
    uint64_t pf = pa | (uint64_t)flags << 56, j;
    if (!s->nslots || (s->count + 1) * 10 > s->nslots * 7) {
        if (hv_jstat_exact_grow(s) != 0) {
            if (!s->nslots) {
                s->overflow++;
                return -1;
            }
            /* Cannot grow: still find an old key, but add no new one. */
            j = hv_jstat_mix(va, pf) & (s->nslots - 1);
            for (uint64_t probes = 0; s->slot[j].epoch1 && probes < s->nslots; probes++, j = (j + 1) & (s->nslots - 1))
                if (s->slot[j].va == va && s->slot[j].pa_flags == pf) goto found;
            s->overflow++;
            return -1;
        }
    }
    j = hv_jstat_mix(va, pf) & (s->nslots - 1);
    while (s->slot[j].epoch1) {
        if (s->slot[j].va == va && s->slot[j].pa_flags == pf) goto found;
        j = (j + 1) & (s->nslots - 1);
    }
    s->slot[j] = (HvJstatSlot){va, pf, gen, epoch + 1};
    s->count++;
    return 0;
found:
    *old_gen = s->slot[j].gen;
    *old_epoch = s->slot[j].epoch1 - 1;
    s->slot[j].gen = gen;
    s->slot[j].epoch1 = epoch + 1;
    return 1;
}

/* Which gap bucket a retranslation falls in: flush epochs since the last translation of the block
   (0: same epoch, which a lost race or a changed page can give; 1; 2; 3-4; 5 or more). */
static inline int hv_jstat_gap_bucket(uint32_t gap) {
    return gap == 0 ? 0 : gap == 1 ? 1 : gap == 2 ? 2 : gap <= 4 ? 3 : 4;
}

#endif
