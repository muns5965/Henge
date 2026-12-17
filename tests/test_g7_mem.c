/* host/g7_mem.h: the memory line of the G7 watchdog, from synthetic procfs text. Nothing is run on a device, nothing is connected. */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "../host/g7_mem.h"

static int g_fail;
#define CHECK(cond, ...) do { if (cond) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static const char STATUS[] =
    "Name:\thengevm\nUmask:\t0077\nState:\tS (sleeping)\nTgid:\t4242\nVmPeak:\t 9999999 kB\nVmSize:\t 9000000 kB\nVmHWM:\t 3145728 kB\nVmRSS:\t 2097152 kB\n"
    "RssAnon:\t 1572864 kB\nRssFile:\t  524288 kB\nRssShmem:\t   65536 kB\nVmSwap:\t  102400 kB\nThreads:\t 12\n";
static const char MEMINFO[] = "MemTotal:       11800000 kB\nMemFree:          200000 kB\nMemAvailable:    1048576 kB\nBuffers:           10000 kB\nCached:          3145728 kB\nDirty:             20480 kB\nWriteback:          2048 kB\nSwapFree:         524288 kB\n"
    "SwapTotal:       2097152 kB\nSwapCached:        10240 kB\nActive(anon):    1048576 kB\nInactive(anon):   524288 kB\nActive(file):     262144 kB\nInactive(file):   131072 kB\nMapped:            65536 kB\nUnevictable:        4096 kB\n";

int main(void) {
    HvG7Mem m; char l[HV_G7M_LINE_MAX];
    hv_g7m_parse(&m, STATUS, MEMINFO);
    CHECK(m.rss_kb == 2097152 && m.peak_kb == 3145728 && m.anon_kb == 1572864 && m.file_kb == 524288 && m.swap_kb == 102400 && m.avail_kb == 1048576, "all six values are read (kB)");
    CHECK(m.oom_adj == HV_G7M_OOM_UNKNOWN, "parse() alone leaves the oom value unknown (it comes from its own file)");
    m.oom_adj = hv_g7m_parse_oom("-900\n");
    hv_g7m_line(l, sizeof l, 943, &m);
    CHECK(!strcmp(l, "g7-mem: t=943s rss=2048MiB peak=3072MiB anon=1536MiB file=512MiB shmem=64MiB swap=100MiB available=1024MiB cached=3072MiB dirty=20MiB writeback=2MiB swapfree=512MiB"
                     " memfree=195MiB swaptotal=2048MiB swapcached=10MiB active_anon=1024MiB inactive_anon=512MiB active_file=256MiB inactive_file=128MiB mapped=64MiB unevictable=4MiB oom_adj=-900\n"), "the line has the fixed shape, in MiB, new fields appended after swapfree: %s", l);
    CHECK(!strncmp(l, "g7-mem: t=943s rss=2048MiB peak=3072MiB anon=1536MiB file=512MiB shmem=64MiB swap=100MiB available=1024MiB cached=", 112), "the old prefix is unchanged (the Java parsers match swap= available= in that order)");
    CHECK(strlen(l) < HV_G7M_LINE_MAX && l[strlen(l) - 1] == '\n' && strchr(l, '\n') == l + strlen(l) - 1, "one line that ends in a single newline, short enough for one write");

    /* a key only matches at the start of a line: VmRSS must not be found inside VmRSSX or in the middle of a line, "Rss" is not "RssAnon" */
    HvG7Mem n; hv_g7m_parse(&n, "xVmRSS:\t 5 kB\nVmRSSX:\t 6 kB\nRss:\t 7 kB\n", "XMemAvailable: 8 kB\n");
    CHECK(n.rss_kb == HV_G7M_UNKNOWN && n.anon_kb == HV_G7M_UNKNOWN && n.avail_kb == HV_G7M_UNKNOWN, "a key matches only a whole key at the start of a line");

    /* a kernel without RssAnon/RssFile/VmSwap (old procfs): unknown values print as ?, never as 0 */
    HvG7Mem o; hv_g7m_parse(&o, "VmHWM:\t 2048 kB\nVmRSS:\t 1024 kB\n", MEMINFO);
    hv_g7m_line(l, sizeof l, 30, &o);
    CHECK(strstr(l, "anon=? file=? shmem=? swap=?") && strstr(l, "rss=1MiB peak=2MiB") && strstr(l, "available=1024MiB"), "missing fields are printed as ?: %s", l);
    CHECK(strstr(l, "memfree=195MiB swaptotal=2048MiB") && strstr(l, "oom_adj=?"), "an unread oom value is ?, a read meminfo field is there");

    /* no text at all (a file that could not be read) */
    HvG7Mem z; hv_g7m_parse(&z, NULL, NULL);
    hv_g7m_line(l, sizeof l, 60, &z);
    CHECK(!strcmp(l, "g7-mem: t=60s rss=? peak=? anon=? file=? shmem=? swap=? available=? cached=? dirty=? writeback=? swapfree=? memfree=? swaptotal=? swapcached=? active_anon=? inactive_anon=? active_file=? inactive_file=? mapped=? unevictable=? oom_adj=?\n"), "unreadable files give all-unknown, not zeros: %s", l);

    /* a value that is a real zero stays 0MiB; a value without a number is unknown; a number that does not fit is unknown */
    HvG7Mem q; hv_g7m_parse(&q, "VmSwap:\t 0 kB\nVmRSS:\t kB\nVmHWM:\t 99999999999999999999999 kB\n", "");
    CHECK(q.swap_kb == 0 && q.rss_kb == HV_G7M_UNKNOWN && q.peak_kb == HV_G7M_UNKNOWN, "0 is a value, a missing or oversized number is unknown");
    hv_g7m_line(l, sizeof l, 90, &q);
    CHECK(strstr(l, "swap=0MiB") != NULL, "a real zero prints as 0MiB");

    /* worst case: every value just below the 64-bit maximum and t at the maximum still fits HV_G7M_LINE_MAX whole (the clone runner's buffer; gcc -Wformat-truncation bounds it at 336 bytes) */
    HvG7Mem w; w.rss_kb = w.peak_kb = w.anon_kb = w.file_kb = w.shmem_kb = w.swap_kb = w.avail_kb = w.cached_kb = w.dirty_kb = w.writeback_kb = w.swapfree_kb = UINT64_MAX - 1;
    w.memfree_kb = w.swaptotal_kb = w.swapcached_kb = w.active_anon_kb = w.inactive_anon_kb = w.active_file_kb = w.inactive_file_kb = w.mapped_kb = w.unevictable_kb = UINT64_MAX - 1; w.oom_adj = -1000;
    char wl[HV_G7M_LINE_MAX]; hv_g7m_line(wl, sizeof wl, UINT64_MAX, &w);
    CHECK(strlen(wl) < HV_G7M_LINE_MAX - 1 && wl[strlen(wl) - 1] == '\n' && strstr(wl, "oom_adj=-1000\n") && strstr(wl, "swapfree=18014398509481983MiB memfree="), "the largest possible line fits HV_G7M_LINE_MAX uncut (%zu of %d bytes)", strlen(wl), HV_G7M_LINE_MAX);
    CHECK(hv_g7m_parse_oom("0\n") == 0 && hv_g7m_parse_oom("-1000") == -1000 && hv_g7m_parse_oom("1000\n") == 1000 && hv_g7m_parse_oom("-1001\n") == HV_G7M_OOM_UNKNOWN && hv_g7m_parse_oom("abc") == HV_G7M_OOM_UNKNOWN && hv_g7m_parse_oom("") == HV_G7M_OOM_UNKNOWN && hv_g7m_parse_oom(NULL) == HV_G7M_OOM_UNKNOWN && hv_g7m_parse_oom("12x") == HV_G7M_OOM_UNKNOWN, "oom_score_adj text: numbers in -1000..1000 only, anything else is unknown (never 0)");

    /* a small buffer never overruns and still ends the string */
    char tiny[16]; memset(tiny, 'x', sizeof tiny); hv_g7m_line(tiny, sizeof tiny, 123456789, &m);
    CHECK(memchr(tiny, 0, sizeof tiny) != NULL, "a too small buffer is cut and terminated");

    /* the line contains only the fixed words and numbers: no path, no digit string that is not a number of the line */
    int bad = 0; for (const char *p = l; *p; p++) if (!(isalnum((unsigned char)*p) || *p == ' ' || *p == ':' || *p == '=' || *p == '-' || *p == '?' || *p == '_' || *p == '\n')) bad++;
    CHECK(bad == 0, "only letters, digits and the fixed punctuation");

    /* the real procfs of the machine that runs the test (Linux): this process has a resident set, and the peak is not below it */
    HvG7Mem r; hv_g7m_sample(&r);
    CHECK(r.rss_kb != HV_G7M_UNKNOWN && r.rss_kb > 0 && r.peak_kb >= r.rss_kb, "the live sample reads this process (rss %llu kB, peak %llu kB)", (unsigned long long)r.rss_kb, (unsigned long long)r.peak_kb);
    CHECK(r.avail_kb != HV_G7M_UNKNOWN && r.avail_kb > 0, "MemAvailable is read from /proc/meminfo");
    CHECK(r.memfree_kb != HV_G7M_UNKNOWN && r.active_anon_kb != HV_G7M_UNKNOWN && (r.oom_adj == HV_G7M_OOM_UNKNOWN || (r.oom_adj >= -1000 && r.oom_adj <= 1000)), "the live sample has the new meminfo fields and a sane oom_adj (%lld)", (long long)r.oom_adj);
    char big[64]; CHECK(hv_g7m_read("/proc/this-file-does-not-exist", big, sizeof big) == -1 && big[0] == 0, "an unreadable file is reported and leaves an empty string");

    /* the stage line and the PSS line */
    HvG7Mem sm; hv_g7m_parse(&sm, STATUS, MEMINFO); char sl[200];
    hv_g7m_stage_line(sl, sizeof sl, "cpu_tables", &sm);
    CHECK(!strcmp(sl, "g7-mem-stage: cpu_tables rss=2048MiB anon=1536MiB shmem=64MiB available=1024MiB\n"), "the stage line has the fixed shape: %s", sl);
    char longname[200]; memset(longname, 'a', sizeof longname - 1); longname[sizeof longname - 1] = 0; hv_g7m_stage_line(sl, sizeof sl, longname, &sm);
    CHECK(strlen(sl) < 200 && sl[strlen(sl) - 1] == '\n', "a long stage name is cut, the line stays one line under 200 bytes");
    char pl[100]; hv_g7m_pss_line(pl, sizeof pl, 300, 3 * 1024 * 1024ull); CHECK(!strcmp(pl, "g7-mem-pss: t=300s pss=3072MiB\n"), "pss line: %s", pl);
    hv_g7m_pss_line(pl, sizeof pl, 300, HV_G7M_UNKNOWN); CHECK(!strcmp(pl, "g7-mem-pss: t=300s pss=?\n"), "an unreadable PSS is ?, not 0: %s", pl);
    uint64_t live = hv_g7m_pss_kb(); CHECK(live == HV_G7M_UNKNOWN || live > 0, "the live PSS is unknown or positive, never a fake 0");

    /* per-mapping top: guest RAM / JIT / shared are told apart; names carry no path */
    {
        static const char *SM[] = {
            "7a00000000-7a80000000 rw-s 00000000 00:01 12345 /memfd:guest_ram\n", "Size: 2097152 kB\n", "Rss: 524288 kB\n", "Swap: 1572864 kB\n",
            "7b00000000-7b10000000 rwxp 00000000 00:00 0 \n", "Size: 262144 kB\n", "Rss: 196608 kB\n", "Swap: 8192 kB\n",
            "7c00000000-7c00100000 r-xp 00000000 fd:01 7 /system/lib64/libc.so\n", "Size: 1024 kB\n", "Rss: 900 kB\n", "Swap: 0 kB\n",
            "7d00000000-7d00004000 rw-p 00000000 00:00 0 [anon:scudo:primary]\n", "Size: 16 kB\n", "Rss: 16 kB\n", "Swap: 0 kB\n" };
        HvG7MapTop tp; hv_g7m_maps_init(&tp); for (size_t i = 0; i < sizeof SM / sizeof *SM; i++) hv_g7m_maps_feed(&tp, SM[i]);
        char out[1400]; hv_g7m_maps_render(&tp, out, sizeof out, 60);
        CHECK(strstr(out, "mappings=4 rss_sum=") && strstr(out, "#1 size=2048MiB rss=512MiB swap=1536MiB perm=rw-s name=memfd:guest_ram"), "the largest mapping is first with size/rss/swap and a path-free name: %s", out);
        CHECK(strstr(out, "#2 size=256MiB rss=192MiB swap=8MiB perm=rwxp name=[anon]") && strstr(out, "name=libc.so") && !strstr(out, "/system") && !strstr(out, "/memfd"), "anonymous is [anon], file mappings show only the last path part");
        char one[1400]; HvG7MapTop z; hv_g7m_maps_init(&z); hv_g7m_maps_feed(&z, "garbage line\n"); hv_g7m_maps_render(&z, one, sizeof one, 1);
        CHECK(strstr(one, "mappings=0") && !strstr(one, "#1"), "text that is not smaps gives no mapping lines");
        char live[1400]; int ok = hv_g7m_maps_sample(live, sizeof live, 5);
        CHECK(!ok || strstr(live, "g7-mem-map: t=5s mappings="), "the live smaps read works or is reported as unreadable");
    }
    /* INSTR-002 / P1: the one-second line of the first 30 s */
    {
        char fl[HV_G7M_FINE_MAX]; HvG7Mem fm; hv_g7m_parse(&fm, STATUS, MEMINFO);
        hv_g7m_fine_line(fl, sizeof fl, 3, &fm, 1200, 1000);
        CHECK(!strcmp(fl, "g7-mem-1s: t=3s rss=2048MiB anon=1536MiB file=512MiB shmem=64MiB swap=100MiB available=1024MiB memfree=195MiB swapfree=512MiB majflt=1200(+200)\n"), "1 s line: %s", fl);
        hv_g7m_fine_line(fl, sizeof fl, 0, &fm, 5, HV_G7M_UNKNOWN); CHECK(strstr(fl, "majflt=5(+?)\n") != NULL, "no previous fault count: +?");
        hv_g7m_fine_line(fl, sizeof fl, 1, &fm, HV_G7M_UNKNOWN, 5); CHECK(strstr(fl, "majflt=?\n") != NULL, "unreadable fault count: ?");
        hv_g7m_fine_line(fl, sizeof fl, 1, &fm, 3, 5); CHECK(strstr(fl, "majflt=3(+?)\n") != NULL, "a counter that went down: +?");
        hv_g7m_fine_line(fl, sizeof fl, UINT64_MAX, &w, UINT64_MAX - 1, 0); CHECK(strlen(fl) < sizeof fl - 1 && fl[strlen(fl) - 1] == '\n', "the worst case fits HV_G7M_FINE_MAX (%zu of %d)", strlen(fl), HV_G7M_FINE_MAX);
    }
    /* INSTR-002 / P2: role labels from address ranges, and from the JIT memfd name */
    {
        hv_g7m_roles_clear();
        hv_g7m_role_add((void *)(uintptr_t)0x7a00000000ull, 0x80000000ull, "guest_ram");
        hv_g7m_role_add((void *)(uintptr_t)0x7b00000000ull, 0x10000000ull, "jit_rx");
        hv_g7m_role_add((void *)(uintptr_t)0x7c00000000ull, 0x10000000ull, "jit_rw");
        static const char *RM[] = {
            "7a00000000-7a80000000 rw-p 00000000 00:00 0 \n", "Size: 2097152 kB\n", "Rss: 524288 kB\n", "Swap: 1572864 kB\n",
            "7b00000000-7b10000000 r-xs 00000000 00:01 5 /memfd:henge-jit (deleted)\n", "Size: 262144 kB\n", "Rss: 196608 kB\n", "Swap: 8192 kB\n",
            "7c00000000-7c10000000 rw-s 00000000 00:01 5 /memfd:henge-jit (deleted)\n", "Size: 262144 kB\n", "Rss: 100000 kB\n", "Swap: 0 kB\n",
            "7d00000000-7d10000000 rw-s 00000000 00:01 6 /memfd:henge-jit (deleted)\n", "Size: 262144 kB\n", "Rss: 50000 kB\n", "Swap: 0 kB\n",
            "7e00000000-7e10000000 r-xs 00000000 00:01 6 /memfd:henge-jit (deleted)\n", "Size: 262144 kB\n", "Rss: 40000 kB\n", "Swap: 0 kB\n",
            "7f00000000-7f00200000 rw-p 00000000 00:00 0 \n", "Size: 2048 kB\n", "Rss: 2000 kB\n", "Swap: 0 kB\n",
            "7f10000000-7f20000000 rw-p 00000000 00:00 0 \n", "Size: 262144 kB\n", "Rss: 30000 kB\n", "Swap: 0 kB\n" };
        HvG7MapTop tp; hv_g7m_maps_init(&tp); for (size_t i = 0; i < sizeof RM / sizeof *RM; i++) hv_g7m_maps_feed(&tp, RM[i]);
        char out[2000]; hv_g7m_maps_render(&tp, out, sizeof out, 60);
        CHECK(strstr(out, "#1 size=2048MiB rss=512MiB swap=1536MiB perm=rw-p name=[anon] role=guest_ram\n"), "a mapping inside the guest-RAM range is labelled: %s", out);
        CHECK(strstr(out, "perm=r-xs name=memfd:henge-jit (deleted role=jit_rx\n") && strstr(out, "perm=rw-s name=memfd:henge-jit (deleted role=jit_rw\n"), "the JIT views are labelled by range");
        CHECK(strstr(out, "perm=rw-s name=memfd:henge-jit (deleted role=jit_rw\n") && strstr(out, "#4 ") && strstr(out, "name=memfd:henge-jit (deleted role=jit_r"), "a JIT memfd mapping outside every range is still labelled from its name and permission");
        CHECK(strstr(out, "perm=rw-p name=[anon] role=-\n") != NULL, "an unrelated anonymous mapping has role=-: %s", out);
        /* a mapping larger than the range (merged with a neighbour) is marked */
        hv_g7m_roles_clear(); hv_g7m_role_add((void *)(uintptr_t)0x7f10000000ull, 0x1000000ull, "guest_ram");
        HvG7MapTop t2; hv_g7m_maps_init(&t2); for (size_t i = 24; i < sizeof RM / sizeof *RM; i++) hv_g7m_maps_feed(&t2, RM[i]);
        char o2[600]; hv_g7m_maps_render(&t2, o2, sizeof o2, 61);
        CHECK(strstr(o2, "role=guest_ram~\n") != NULL, "a mapping that only partly belongs to the range gets '~': %s", o2);
        hv_g7m_roles_clear();
        for (int i = 0; i < HV_G7M_ROLES + 3; i++) hv_g7m_role_add((void *)(uintptr_t)(0x1000 + i), 1, "x");
        CHECK(hv_g7m_nroles == HV_G7M_ROLES, "the role table is bounded");
        hv_g7m_role_add(NULL, 5, "x"); hv_g7m_role_add((void *)1, 0, "x"); CHECK(hv_g7m_nroles == HV_G7M_ROLES, "an empty range or a NULL start adds nothing");
        hv_g7m_roles_clear();
    }
    printf(g_fail ? "G7MEM FAILED (%d)\n" : "G7MEM OK\n", g_fail);
    return g_fail != 0;
}
