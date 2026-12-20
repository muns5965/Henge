/* host/g7_diag.h: the diagnostic lines of the G7 clone runner, from synthetic procfs text plus one live read of this test's own /proc. Nothing is run on a device. */
#include <stdio.h>
#include <string.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include "../host/g7_diag.h"

static int g_fail;
#define CHECK(cond, ...) do { if (cond) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

int main(void) {
    const char vm[] = "nr_free_pages 123\npswpin 4000\npswpout 52000\npgmajfault 777\nxpswpin 9\n";
    CHECK(hv_g7d_vmstat_field(vm, "pswpin") == 4000 && hv_g7d_vmstat_field(vm, "pswpout") == 52000 && hv_g7d_vmstat_field(vm, "pgmajfault") == 777, "vmstat keys are read");
    CHECK(hv_g7d_vmstat_field(vm, "nope") == HV_G7D_UNKNOWN && hv_g7d_vmstat_field("", "pswpin") == HV_G7D_UNKNOWN && hv_g7d_vmstat_field(NULL, "pswpin") == HV_G7D_UNKNOWN, "a missing key or text is unknown, not 0");
    CHECK(hv_g7d_vmstat_field("xpswpin 5\n", "pswpin") == HV_G7D_UNKNOWN, "a key matches only at the start of a line");

    const char psi[] = "some avg10=1.25 avg60=0.50 avg300=0.10 total=123456\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=789\n";
    char a[16]; uint64_t t;
    CHECK(hv_g7d_psi(psi, "some", a, sizeof a, &t) == 0 && !strcmp(a, "1.25") && t == 123456, "psi some");
    CHECK(hv_g7d_psi(psi, "full", a, sizeof a, &t) == 0 && !strcmp(a, "0.00") && t == 789, "psi full");
    CHECK(hv_g7d_psi("", "some", a, sizeof a, &t) == -1 && !strcmp(a, "?") && t == HV_G7D_UNKNOWN, "no psi text: ? and unknown");
    CHECK(hv_g7d_psi("some avg10=abc total=5\n", "some", a, sizeof a, &t) == -1 && !strcmp(a, "?"), "a malformed avg10 is ?");

    HvG7DThr th;
    const char st[] = "4242 (vcpu 0) ) S 1 4242 4242 0 -1 4194304 1500 0 33 0 250 50 0 0 20 0 12 0 100 1000 1000 18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 3 0 0 0 0 0\n";
    CHECK(hv_g7d_parse_thread_stat(st, &th) == 0 && th.tid == 4242 && th.minflt == 1500 && th.majflt == 33 && th.utime == 250 && th.stime == 50, "thread stat fields (a comm with a space and a ')' is handled)");
    CHECK(!strchr(th.comm, ' ') && !strchr(th.comm, '|'), "the thread name has no space and no separator: %s", th.comm);
    CHECK(hv_g7d_parse_thread_stat("garbage", &th) == -1 && hv_g7d_parse_thread_stat("1 (x) S 1 2", &th) == -1 && hv_g7d_parse_thread_stat(NULL, &th) == -1, "short or broken text is refused");

    char sw[120];
    hv_g7d_swaps("Filename Type Size Used Priority\n/dev/block/zram0 partition 4194300 1843200 -2\n", sw, sizeof sw);
    CHECK(!strcmp(sw, "zram0:1800/4095MiB"), "one swap device, base name only: %s", sw);
    hv_g7d_swaps("Filename Type Size Used Priority\n", sw, sizeof sw); CHECK(!strcmp(sw, "none"), "no device: none");
    hv_g7d_swaps(NULL, sw, sizeof sw); CHECK(!strcmp(sw, "?"), "unreadable: ?");

    char d[48];
    hv_g7d_delta(d, sizeof d, 10, 4); CHECK(!strcmp(d, "10(+6)"), "delta");
    hv_g7d_delta(d, sizeof d, 10, HV_G7D_UNKNOWN); CHECK(!strcmp(d, "10(+?)"), "no previous: +?");
    hv_g7d_delta(d, sizeof d, 3, 9); CHECK(!strcmp(d, "3(+?)"), "a counter that went down: +?");
    hv_g7d_delta(d, sizeof d, HV_G7D_UNKNOWN, 9); CHECK(!strcmp(d, "?"), "unreadable now: ?");

    /* live: two samples of this process; the lines have the fixed shape, end in one newline, and unreadable values are ?, never an invented 0 */
    HvG7DPrev pv; hv_g7d_prev_init(&pv);
    char l1[1024], l2[2048];
    hv_g7d_sample_lines(&pv, 10, l1, sizeof l1, l2, sizeof l2);
    CHECK(!strncmp(l1, "g7-diag: t=10s vm pswpin=", 25) && l1[strlen(l1) - 1] == '\n' && strchr(l1, '\n') == l1 + strlen(l1) - 1, "line 1 shape: %s", l1);
    CHECK(!strncmp(l2, "g7-diag-thr: t=10s", 18) && l2[strlen(l2) - 1] == '\n' && strchr(l2, '\n') == l2 + strlen(l2) - 1, "line 2 shape: %s", l2);
    CHECK(strstr(l1, "(+?)") || strstr(l1, "pswpin=?"), "the first sample has no previous value (+? or ?)");
    hv_g7d_sample_lines(&pv, 20, l1, sizeof l1, l2, sizeof l2);
    CHECK(strstr(l2, "cpu_ms=") && (strstr(l2, "(+0)") || strstr(l2, "(+")), "the second sample carries deltas");

    /* OBSERVATION: scheduler fields of the vCPU threads (schedstat, status), parsed and printed; unreadable = ? */
    {   uint64_t r, w, sl;
        CHECK(hv_g7d_parse_schedstat("123456789 987654 42\n", &r, &w, &sl) == 0 && r == 123456789ull && w == 987654ull && sl == 42, "schedstat parsed");
        CHECK(hv_g7d_parse_schedstat("garbage", &r, &w, &sl) == -1 && r == HV_G7D_UNKNOWN && w == HV_G7D_UNKNOWN && sl == HV_G7D_UNKNOWN, "unreadable schedstat: all unknown (printed ?)");
        CHECK(hv_g7d_parse_schedstat(NULL, &r, &w, &sl) == -1, "no text: unknown");
        const char stt[] = "Name:\thv-vcpu0\nvoluntary_ctxt_switches:\t1500\nnonvoluntary_ctxt_switches:\t77\n";
        CHECK(hv_g7d_status_field(stt, "voluntary_ctxt_switches") == 1500 && hv_g7d_status_field(stt, "nonvoluntary_ctxt_switches") == 77, "context switches: the non- prefix is not mistaken for the plain key");
        CHECK(hv_g7d_status_field("Name:\tx\n", "voluntary_ctxt_switches") == HV_G7D_UNKNOWN && hv_g7d_status_field(NULL, "a") == HV_G7D_UNKNOWN, "absent: unknown");
#ifdef __linux__
        char nm[16];
        /* live: name this thread like a vCPU; its part of the line gets the five fields at the end, other threads are unchanged */
        snprintf(nm, sizeof nm, "hv-vcpu7"); prctl(PR_SET_NAME, nm, 0, 0, 0);
        HvG7DPrev pv2; hv_g7d_prev_init(&pv2); char m1[1024], m2[4096];
        hv_g7d_sample_lines(&pv2, 10, m1, sizeof m1, m2, sizeof m2);
        const char *vp = strstr(m2, ":hv-vcpu7 cpu_ms=");
        CHECK(vp && strstr(vp, " min=") && strstr(vp, " run_ns=") && strstr(vp, " wait_ns=") && strstr(vp, " slices=") && strstr(vp, " vcs=") && strstr(vp, " ivcs=") && strchr(m2, '\n') == m2 + strlen(m2) - 1, "a vCPU-named thread carries the scheduler fields at the end of its part: %.300s", m2);
        hv_g7d_sample_lines(&pv2, 20, m1, sizeof m1, m2, sizeof m2);
        vp = strstr(m2, ":hv-vcpu7 cpu_ms=");
        CHECK(vp && (strstr(vp, "run_ns=?") || strstr(vp, "run_ns=")) && !strstr(m2, "run_ns=-"), "second sample prints run_ns with a delta or ? (kernel without CONFIG_SCHED_INFO): %.300s", m2);
        snprintf(nm, sizeof nm, "g7diag-test"); prctl(PR_SET_NAME, nm, 0, 0, 0);
        hv_g7d_sample_lines(&pv2, 30, m1, sizeof m1, m2, sizeof m2);
        CHECK(!strstr(m2, "run_ns="), "a thread that is not a vCPU gets no scheduler field: %.200s", m2);
#endif
    }

    /* INSTR-002 / P4: field 42 (delayacct_blkio_ticks) and the g7-diag-top line */
    {
        /* 52 fields after the comm like a real kernel line: field 12 majflt=33, 14 utime=250, 15 stime=50, 42 = 77 */
        const char full[] = "4242 (vcpu0) S 1 4242 4242 0 -1 4194304 1500 0 33 0 250 50 0 0 20 0 12 0 100 1000 1000 18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 3 0 0 77 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n";
        HvG7DThr ft;
        CHECK(hv_g7d_parse_thread_stat(full, &ft) == 0 && ft.blkio_ticks == 77 && ft.majflt == 33 && ft.utime == 250 && ft.stime == 50, "field 42 is read: %llu", (unsigned long long)ft.blkio_ticks);
        const char shortl[] = "4242 (vcpu0) S 1 4242 4242 0 -1 4194304 1500 0 33 0 250 50 0 0 20 0 12 0 100 1000 1000\n";
        CHECK(hv_g7d_parse_thread_stat(shortl, &ft) == 0 && ft.blkio_ticks == HV_G7D_UNKNOWN && ft.majflt == 33, "a line without field 42 keeps the other fields and gives unknown, not 0");
        HvG7DTop tp[8]; memset(tp, 0, sizeof tp);
        for (int i = 0; i < 8; i++) { snprintf(tp[i].comm, sizeof tp[i].comm, "t%d", i); tp[i].tid = 100 + (uint64_t)i; tp[i].maj = 1000; tp[i].pmaj = 1000; tp[i].ut_ms = 10; tp[i].st_ms = 5; tp[i].blkio_ms = 0; tp[i].put = 10; tp[i].pst = 5; tp[i].pblk = 0; }
        tp[5].maj = 1900;                                            /* +900 faults: first */
        tp[2].maj = 1100; tp[2].blkio_ms = 40;                       /* +100 faults, 40 ms wait */
        tp[6].maj = 1100; tp[6].blkio_ms = 90;                       /* +100 faults, 90 ms wait: before t2 */
        tp[1].maj = 1100; tp[1].blkio_ms = 40; tp[1].ut_ms = 500;    /* ties t2 on faults and wait, more CPU: before t2 */
        tp[3].blkio_ms = HV_G7D_UNKNOWN; tp[3].pblk = HV_G7D_UNKNOWN; tp[3].maj = 1050; /* unknown wait counts as 0 for the rank, prints ? */
        char l3[1200]; hv_g7d_top_line(tp, 8, 30, "1", l3, sizeof l3);
        const char *p5 = strstr(l3, "105:t5"), *p6 = strstr(l3, "106:t6"), *p1 = strstr(l3, "101:t1"), *p2 = strstr(l3, "102:t2"), *p3 = strstr(l3, "103:t3");
        CHECK(!strncmp(l3, "g7-diag-top: t=30s delayacct=1 top=6/8 ", 39) && p5 && p6 && p1 && p2 && p3 && p5 < p6 && p6 < p1 && p1 < p2 && p2 < p3, "top 6 of 8, ranked by fault delta, then wait, then CPU: %s", l3);
        CHECK(strchr(l3, '\n') == l3 + strlen(l3) - 1 && strstr(l3, "100:t0") && !strstr(l3, "104:t4") && !strstr(l3, "107:t7"), "of the three equally quiet threads the first stays and the last two are left out, one line");
        CHECK(strstr(l3, "105:t5 maj=1900(+900) ut_ms=10(+0) st_ms=5(+0) blkio_ms=0(+0)") && strstr(l3, "103:t3 maj=1050(+50) ut_ms=10(+0) st_ms=5(+0) blkio_ms=?"), "user, system and wait are separate and have deltas; an unknown wait is ?: %s", l3);
        char sm[60]; hv_g7d_top_line(tp, 8, 5, "0", sm, sizeof sm);
        CHECK(memchr(sm, 0, sizeof sm) && sm[strlen(sm) - 1] == '\n', "a small buffer is cut and still ends in a newline");
        hv_g7d_top_line(tp, 0, 5, "?", l3, sizeof l3); CHECK(!strcmp(l3, "g7-diag-top: t=5s delayacct=? top=0/0\n"), "no threads: an empty list, not a crash: %s", l3);
        /* INSTR-001: every hv-vcpu* thread is listed whatever its rank, after the top six of the other threads; a 0 wait is "n/a" when delay accounting is off or unprovable */
        snprintf(tp[7].comm, sizeof tp[7].comm, "hv-vcpu0"); snprintf(tp[0].comm, sizeof tp[0].comm, "hv-vcpu1");   /* quiet threads that would not make the top six */
        tp[7].tid = 107; tp[0].tid = 100; tp[7].blkio_ms = 0; tp[0].blkio_ms = 0;
        hv_g7d_top_line(tp, 8, 30, "1", l3, sizeof l3);
        const char *vc = strstr(l3, " || vcpu=2 ");
        CHECK(!strncmp(l3, "g7-diag-top: t=30s delayacct=1 top=6/8 ", 39) && vc && strstr(vc, "100:hv-vcpu1 maj=1000(+0) ut_ms=10(+0) st_ms=5(+0) blkio_ms=0(+0)") && strstr(vc, "| 107:hv-vcpu0 maj=1000") && !strstr(l3, "top=6/8 100:"),
              "both vCPU threads are listed after the top six: %s", l3);
        CHECK(!strstr(l3, "top=6/8 100:") && strchr(l3, '\n') == l3 + strlen(l3) - 1 && (size_t)(vc - l3) < strlen(l3), "the vCPU threads are not counted in the top six");
        hv_g7d_top_line(tp, 8, 30, "0", l3, sizeof l3);
        CHECK(strstr(l3, "107:hv-vcpu0 maj=1000(+0) ut_ms=10(+0) st_ms=5(+0) blkio_ms=n/a(delayacct=0)") && !strstr(l3, "blkio_ms=0(+0)"), "delayacct=0: the wait is n/a, never 0: %s", l3);
        hv_g7d_top_line(tp, 8, 30, "?", l3, sizeof l3);
        CHECK(strstr(l3, "107:hv-vcpu0 maj=1000(+0) ut_ms=10(+0) st_ms=5(+0) blkio_ms=n/a(delayacct=?,zero)") && strstr(l3, "106:t6 maj=1100(+100) ut_ms=10(+0) st_ms=5(+0) blkio_ms=90(+90)"), "delayacct=?: a zero counter is n/a(?,zero), a nonzero or other value is shown: %s", l3);
        /* live: the third line of the real sampler */
        HvG7DPrev lp; hv_g7d_prev_init(&lp); char a1[1024], a2[4096], a3[2048];
        hv_g7d_sample_all(&lp, 10, a1, sizeof a1, a2, sizeof a2, a3, sizeof a3);
        CHECK(!strncmp(a3, "g7-diag-top: t=10s delayacct=", 29) && strstr(a3, " top=1/1 ") && strchr(a3, '\n') == a3 + strlen(a3) - 1 && strstr(a3, "maj=") && strstr(a3, "blkio_ms="), "live top line: %s", a3);
        hv_g7d_sample_all(&lp, 20, a1, sizeof a1, a2, sizeof a2, a3, sizeof a3);
        CHECK(strstr(a3, "(+0)") != NULL, "the second live sample has deltas: %s", a3);
    }
    printf(g_fail ? "G7DIAG FAILED (%d)\n" : "G7DIAG OK\n", g_fail);
    return g_fail != 0;
}
