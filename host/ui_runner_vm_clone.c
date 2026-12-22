/* CLONE BOOT: a sibling of host/ui_runner_vm_installed.c (same frame publishing, same stdin words, same stop idea) for ONE case that binary refuses by design: a normal, non-installer
   boot of a VERIFIED CLONE of an install pair, with the clone's disk and AUX WRITABLE (macOS writes to its Data volume, Preboot and NVRAM even on a plain boot, so a read-only boot cannot
   tell "the installation is incomplete" from "the write was refused").
   What keeps the original safe, all in this file and re-checked here by host/clone_dir.h (the Java launcher checks them too and is not trusted for it):
     - the only files this binary opens for writing are macos_disk.img and macos_aux.img of --clone-dir; there is no --disk/--aux option
     - --clone-dir must be <ecid-dir>/clones/clone-NNN (plain absolute paths) of the SAME vm folder whose vm_ecid.txt is used; the folder is opened O_NOFOLLOW and locked (a second runner is refused); it holds
       only the known files; the members are regular single-link files that are not the original pair's inodes; the marker has exactly the six lines the app writes (clone_complete, source state, disk size
       equal to the file, allocated size, member count equal to the files, ecid_tag) and BOTH the marker and g7_state.txt carry the tag computed here from the ECID read from vm_ecid.txt
     - the files that passed are KEPT OPEN and the machine is given /proc/self/fd/N paths of them: a file swapped for another after the check is not what is written
     - writable storage is set ONLY after those checks passed (clone_boot_config_ok refuses writable storage without them); everything else hv_runner_config_ok guarantees stays (no guest network, installer 0)
     - the ECID is read from <ecid-dir>/vm_ecid.txt here and is never an option (it does not travel on a command line)
   Output: the same status lines as the installed runner, plus memory lines from read-only procfs: g7-process once at start, g7-mem-stage at each big start-up allocation, g7-mem every 10 s, g7-mem-pss on the first sample and then about every 100 s, "FRAME" lines on the stdin word "frame" (a downsampled copy of what the machine shows
   and a pixel-statistics class: an estimate), and a final VERDICT line that separates "the machine stopped (confirmed)" from "macOS booted" (never claimed here).
   host/ui_runner_vm_installed.c is unchanged: it still boots read-only.
   Arguments: --shm PATH --rom F --clone-dir D --ecid-dir D  [--ram-mb N (2048) --cpus N (2) --disk-vectored 0|1 (0) --jit-mb N (64) --seconds N --stop-wait-ms N --usb-mode 0|1|2 (0) --boot-mode normal (normal; recovery/auto are listed but UNCONFIRMED and refused) --nvram-capture (default OFF) --xhci-intr-zero (default OFF) --usb-tablet (default OFF) --boot-env-export (default OFF: read-only export of the clone's boot environment as 'g7-bootenv:' lines, NO machine is created, see host/g7_bootenv.h; clone only, not with --direct)]. Stdin: "quit" stops, "status" prints one status line, "frame" prints one FRAME line.
   Exit codes: 0 stopped and confirmed; 1 settings refused or machine not made; 2 bad arguments; 3 stop not confirmed. Output lines start with "ui_runner_vm_clone". */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <sys/stat.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "display_mode.h"
#ifdef HV_WITH_TURNIP
#include "vk_turnip.h"
#endif
#include "clone_dir.h"
#include "cow_clone.h"
#include "frame_shm.h"
#include "g7_frame_file.h"
#include "frame_auto.h"
#include "black_watch.h"
#include "screen_history.h"
#include "frame_capture.h"
#include "panic_latch.h"
#include "input_inject.h"
#include "pointer_overlay.h"
#include "xhci.h"
#include "virtio_input.h"
#include "g7_mem.h"
#include "virtio_blk.h"
#include "g7_perf_runner.h"
#include "hv_lockstat.h"
#include "g7_lat.h"
#include "g7_diag.h"
#include "g7_nvram.h"
#include "g7_serial.h"
#include "g7_bootenv.h"
#include "pvg_lite.h"
#include "runner_vm_core.h"
#include "usb_host.h"
#include "../core/waitdiag.h"
#include "../core/sysreg.h"   /* hv_counter() */
#include "../core/idlediag.h"   /* INSTR-001: WFI timer state, PC histogram, guest-vs-host time, common mono_ms key */
#include "vm.h"

extern uint64_t hv_net_tx_frames, hv_net_rx_frames;
extern void (*hv_stage_hook)(const char *name);   /* core/machine.h: called after each big start-up allocation */
static void stage_cb(const char *name) {
    HvG7Mem m; hv_g7m_sample(&m);
    char l[200]; hv_g7m_stage_line(l, sizeof l, name, &m);
    fputs(l, stdout); fflush(stdout);
}

static const HvRunnerApi REAL_API = {
    .boot_display = hv_vm_boot_display,
    .pointer = hv_vm_pointer,
    .key = hv_vm_key,
    .mouse_move = hv_vm_mouse_move,
    .mouse_button = hv_vm_mouse_button,
    .mouse_wheel = hv_vm_mouse_wheel,
    .mouse_hwheel = hv_vm_mouse_hwheel,
};

static atomic_int g_exited, g_exit_reason = -1, g_sig;
static void on_exit_cb(int reason) { atomic_store(&g_exit_reason, reason); atomic_store(&g_exited, 1); }
static void on_signal(int s) { atomic_store(&g_sig, s); }
/* A crash report for a fatal signal (the engine runs in this process; exit 139 alone says nothing about where). Async-signal-safe: only write(), open(), read() and integer formatting. It prints the signal,
   the fault address and, on AArch64, pc / lr / sp / fp of the faulting thread, the address of main (one anchor), and the executable mappings of /proc/self/maps, so that pc can be turned into
   "library + offset" and resolved against the unstripped library offline. It then restores the default action and re-raises, so the exit status and Android's own tombstone are unchanged. */
#include <ucontext.h>
static uint32_t g_mode_w, g_mode_h;   /* --mode, 0 = not given */
int main(int argc, char **argv);
static void crash_put(const char *s) { size_t n = 0; while (s[n]) n++; while (n) { ssize_t w = write(1, s, n); if (w <= 0) break; s += w; n -= (size_t)w; } }
static void crash_hex(const char *label, unsigned long v) {
    char b[48]; int i = 0; const char *x = "0123456789abcdef";
    while (label[i] && i < 24) { b[i] = label[i]; i++; }
    b[i++] = '0'; b[i++] = 'x';
    for (int sh = (int)sizeof v * 8 - 4; sh >= 0; sh -= 4) b[i++] = x[(v >> sh) & 15];
    b[i++] = ' '; b[i] = 0; crash_put(b);
}
static void on_crash(int sig, siginfo_t *si, void *uc_) {
    static volatile int once;
    if (!once) {
        once = 1;
        crash_put("\ng7-crash: ");
        crash_hex("sig=", (unsigned long)sig); crash_hex("code=", (unsigned long)(si ? si->si_code : 0)); crash_hex("fault_addr=", (unsigned long)(si ? si->si_addr : 0));
#if defined(__aarch64__)
        { ucontext_t *uc = uc_; if (uc) { crash_hex("pc=", (unsigned long)uc->uc_mcontext.pc); crash_hex("lr=", (unsigned long)uc->uc_mcontext.regs[30]); crash_hex("sp=", (unsigned long)uc->uc_mcontext.sp); crash_hex("fp=", (unsigned long)uc->uc_mcontext.regs[29]); } }
#else
        (void)uc_;
#endif
        crash_hex("main=", (unsigned long)(void *)&main);
        crash_put("\n");
        int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            static char buf[1 << 15]; ssize_t n; size_t have = 0;
            while ((n = read(fd, buf + have, sizeof buf - 1 - have)) > 0) have += (size_t)n;   /* a mapping list that does not fit is cut: the executable ones that matter come early or are repeated per library */
            close(fd); buf[have] = 0;
            for (char *l = buf; *l; ) {
                char *e = l; while (*e && *e != '\n') e++;
                char keep = *e; *e = 0;
                int xp = 0; for (char *q = l; *q; q++) if (q[0] == ' ' && q[1] == 'r' && q[3] == 'x') { xp = 1; break; }
                if (xp && strstr(l, ".so")) { crash_put("g7-crash-map: "); crash_put(l); crash_put("\n"); }
                *e = keep; l = keep ? e + 1 : e;
            }
        }
    }
    signal(sig, SIG_DFL); raise(sig);
}
static void install_crash_reports(void) {
    static char alt[1 << 16];   /* its own stack, so that a stack overflow is reported too */
    stack_t ss; memset(&ss, 0, sizeof ss); ss.ss_sp = alt; ss.ss_size = sizeof alt; sigaltstack(&ss, NULL);
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_crash; sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND; sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL); sigaction(SIGILL, &sa, NULL); sigaction(SIGFPE, &sa, NULL); sigaction(SIGABRT, &sa, NULL);
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

/* The config check of this binary. Writable storage is allowed only with clone_verified (clone_dir_ok passed); every other guarantee of hv_runner_config_ok stays. */
static int clone_boot_config_ok(const HvVmConfig *c, uint64_t ecid, int clone_verified, char *why, size_t cap) {
#define BAD(msg) do { if (why && cap) snprintf(why, cap, "%s", msg); return -1; } while (0)
    if (!c) BAD("no configuration");
    if (!c->readonly_storage && !clone_verified) BAD("writable storage without a verified clone");
#ifdef HV_GUEST_NET
    if (c->no_net) BAD("the guest-network build must have the guest network on");   /* this binary only (see the build script); every other build keeps the line below */
#else
    if (!c->no_net) BAD("the guest network is not off");
#endif
    if (c->installer) BAD("installer boot must be OFF (normal boot, not DFU)");
    if (c->usb_probe_on_normal_boot && !c->usb_on_normal_boot) BAD("usb probe requested without the usb device port");
    if (ecid == 0) BAD("no valid ECID in vm_ecid.txt");
    if (c->jit_rx || c->jit_rw) BAD("host-provided JIT memory");
    if (!c->rom || !c->disk || !c->aux || !*c->rom || !*c->disk || !*c->aux) BAD("a path is missing");
    if (c->ram_mb < 64 || c->ram_mb > 4096) BAD("RAM size out of range (64..4096 MB)");
    if (c->ncpus < 1 || c->ncpus > 4) BAD("CPU count out of range (1..4)");
    if (c->jit_bytes < ((size_t)16 << 20) || c->jit_bytes > ((size_t)768 << 20)) BAD("JIT size out of range (16..768 MB)");
    if (why && cap) why[0] = 0;
    return 0;
#undef BAD
}

static HvShm *g_shm;
static char g_frame_dir[900];   /* the shared file's folder: where the full-resolution picture file goes (host/g7_frame_file.h) */
static HvRunner *g_run;

/* TEMPORARY guest input test (research/g7-input): stdin lines "inject <command>" (host/input_inject.h) become ordinary hv_vm_key / hv_vm_mouse_* calls, i.e. events of the virtual USB keyboard
   and the virtual mouse. Every step is logged with the devices' own counters: xhci "delivered" = keyboard reports written into a transfer buffer the guest's USB driver posted;
   virtio-input "delivered" = events written into an event buffer the guest's driver posted. Those say the guest-side driver took the report; they do NOT say a guest application acted on it. */
static HvInject g_inj;
static int g_inj_on;
static int inj_tablet_pending(void *ctx) { (void)ctx; return (int)hv_vm_tablet_pending(); }
static uint64_t inj_key_queued(void *ctx) { (void)ctx; return hv_vm_key_seq_queued(); }
static uint64_t inj_key_delivered(void *ctx) { (void)ctx; return hv_vm_key_seq_delivered(); }
static void inj_key_cancel(void *ctx) { (void)ctx; hv_vm_key_release_all(); }
static uint64_t inj_reset_gen(void *ctx) { (void)ctx; return hv_vm_usb_reset_gen(); }
static int g_overlay;   /* --pointer-overlay: paint the HOST's tracked pointer into the frame FILE copy (host/pointer_overlay.h). Host-drawn: it moves even if the guest ignores the mouse. */
static unsigned long g_overlay_drawn, g_overlay_skipped;
static uint64_t boot_ms(void);
/* INSTR-001 (G7_DIAG_VMCLK=0 turns it off, default ON): the end of an INJECT / INJECT-CMD line. t_ms = ms since the runner's start (the zero of every t_ms in this runner's screen timeline); swaps = the guest's display swap count at that moment; mono_ms = CLOCK_MONOTONIC ms,
   the same clock and the same number as the mono_ms of the g7-wfi / g7-pc-hist / g7-vtime lines and of the pvg-lite 'cursor-fb change' lines, so an input line can be joined with when the guest took the pointer. */
static void stamp_tail(void) {
    if (hv_idl_vmclk_on) printf(" | t_ms=%llu mono_ms=%llu swaps=%llu", (unsigned long long)boot_ms(), (unsigned long long)hv_idl_mono_ms(), hv_vm_pvg_swaps());   /* swaps = the guest's display swap count when this line was made (read-only; added at the end) */
    printf("\n");
}
static void inj_log(void *ctx, const char *line) {
    (void)ctx;
    HvVmapple *b = hv_vm_board();
    unsigned long long kd = 0, kp = 0, md = 0, mx = 0, mq = 0, ms = 0;
    if (b && b->usb) { kd = __atomic_load_n(&b->usb->delivered, __ATOMIC_RELAXED); kp = (unsigned long long)(b->usb->rtail - b->usb->rhead); }
    if (b && b->mouse) { md = __atomic_load_n(&b->mouse->delivered, __ATOMIC_RELAXED); mx = __atomic_load_n(&b->mouse->dropped, __ATOMIC_RELAXED); ms = __atomic_load_n(&b->mouse->short_writes, __ATOMIC_RELAXED); mq = (unsigned long long)(b->mouse->tail - b->mouse->head); }
    int px = -1, py = -1, pk = hv_vm_pointer(&px, &py) == 0;
    printf("ui_runner_vm_clone INJECT: %s | kbd reports delivered-to-guest-buffer %llu pending %llu | mouse events delivered-to-guest-buffer %llu pending %llu dropped %llu short_writes %llu | guest pointer %s", line, kd, kp, md, mq, mx, ms, pk ? "" : "not reported");
    if (pk) printf("%d,%d", px, py);
    printf(" | mouse buffers re-posted by the guest (recycled) %llu config_queries %llu | guest consumption by an application: unknown", b && b->mouse ? (unsigned long long)hv_virtio_input_recycled(b->mouse) : 0ULL, b && b->mouse ? (unsigned long long)b->mouse->config_queries : 0ULL);
    stamp_tail();   /* INSTR-001: ' | t_ms=<ms since the runner start> mono_ms=<CLOCK_MONOTONIC ms>' and the newline */
    if (b && b->usb) { char st[1024]; hv_xhci_input_status(b->usb, st, sizeof st); printf("ui_runner_vm_clone %s\n", st); }
    if (b && b->usb && hv_xhci_tablet_present(b->usb)) { char st[1024]; hv_xhci_tablet_status(b->usb, st, sizeof st); printf("ui_runner_vm_clone %s\n", st); }   /* guest_consumed=yes = its xHCI driver read the completion event after the first keyboard report */
    fflush(stdout);
}
static int g_input_line_done;
static HvLat g_lat; static unsigned g_lat_lines;   /* input-to-picture latency (host/g7_lat.h); the first 40 samples are printed, the summary at the end */
/* Once per run, at the first inject command (the counters mean something then): which guest input devices exist and what the guest has taken so far. usb_present is the virtio USB DEVICE port (DFU/probe,
   board.vusb); the keyboard that hv_vm_key feeds is the xhci HID controller (board.usb), a different device that exists in every usb mode. */
static void input_path_line(void) {
    HvVmapple *b = hv_vm_board();
    int usb_present = b && b->vusb ? 1 : 0, kbd = b && b->usb ? 1 : 0, mouse = b && b->mouse ? 1 : 0;
    unsigned long long kd = b && b->usb ? __atomic_load_n(&b->usb->delivered, __ATOMIC_RELAXED) : 0, md = b && b->mouse ? __atomic_load_n(&b->mouse->delivered, __ATOMIC_RELAXED) : 0;
    printf("ui_runner_vm_clone g7-input: usb_present=%d (virtio usb device port: DFU/probe only, not the keyboard) hid_keyboard_xhci=%d virtio_mouse=%d can_deliver_keys=%d can_deliver_clicks=%d | "
           "guest USB driver has taken kbd reports into its buffers: %llu, mouse events: %llu (so far; whether the guest acted on them: unknown) | pointer_device=%s (tablet reports delivered: %llu)\n", usb_present, kbd, mouse, kbd, mouse, kd, md,
           b && b->usb && hv_xhci_tablet_present(b->usb) ? "usb-tablet" : "virtio-mouse", b && b->usb ? (unsigned long long)__atomic_load_n(&b->usb->tab_delivered, __ATOMIC_RELAXED) : 0ULL);
    fflush(stdout);
}
/* Automatic boot-environment record around a boot (--boot-env-auto): the same read-only export as --boot-env-export (pread on the verified clone's descriptors, no write, no new file), printed between
   "g7-bootenv-phase: <phase> begin" and "... end rc=N" so the launcher can split the VM log into before/after. Raw NVRAM bytes are left out (no_raw). */
static void boot_env_auto_phase(const char *phase, const char *extra, int disk_fd, int aux_fd, const char *clone_real, const char *rom, uint64_t ecid) {
    char etag[17]; hv_clone_ecid_tag(ecid, etag);
    const char *bn = strrchr(clone_real, '/'); bn = bn ? bn + 1 : clone_real;
    double t0 = now();
    printf("g7-bootenv-phase: %s begin%s\n", phase, extra); fflush(stdout);
    G7BeIn bin = {.out = stdout, .disk_fd = disk_fd, .aux_fd = aux_fd, .aux_hidden = 16384, .clone_name = bn, .rom_path = rom, .ecid = ecid, .ecid_tag = etag, .ecid_tag_ok = 1, .no_raw = 1};
    int xr = g7be_export(&bin);
    fflush(stdout);
    printf("g7-bootenv-phase: %s end rc=%d ms=%lld\n", phase, xr, (long long)((now() - t0) * 1000.0)); fflush(stdout);
}
static G7Perf g_perf;   /* --perf-dir: independent performance statistics files (host/g7_perf.h); off unless the option is given */
static G7PerfSample g_perf_s;
static int g_perf_err_said;
static G7Nv g_nv;   /* NVRAM observer state (host/g7_nvram.h) */
static int g_xhci_intr0;   /* --xhci-intr-zero: QEMU vmapple conditional-intr-mapping equivalent (every xHCI event on interrupter 0), default OFF, UNVERIFIED on this guest */
static int g_boot_env_export;   /* --boot-env-export: read-only export of the clone's disk/AUX boot environment (host/g7_bootenv.h), then exit; no machine is created (default OFF) */
static int g_boot_env_auto;   /* --boot-env-auto: the SAME read-only export (host/g7_bootenv.h), but around a normal boot: once before the machine is created and once after it has stopped and flushed; raw NVRAM bytes are not printed (default OFF) */
static int g_usb_tablet;   /* --usb-tablet: a USB HID tablet (absolute pointer, QEMU usb-tablet shape) on the xHCI's second port; the pointer then goes to it INSTEAD of the virtio-input mouse. Default OFF, UNVERIFIED on this guest */
static int g_nvram_capture;   /* --nvram-capture: log variable NAME + LENGTH of the CHRP 'nvram' partitions in aux requests (read-only, default OFF) */
static int cursor_wake_fd = -1;           /* read end of the pointer-moved doorbell pipe (hv_vm_cursor_wake_open), -1 = none */
static unsigned long cursor_wake_loops;   /* loop passes that the doorbell woke (log only) */

/* Disk counters of the root disk and the auxiliary storage, SEPARATELY (counts, bytes, failed/refused writes, flush results, file size and mtime: metadata only, no contents are read or hashed).
   "host accepted the write / the sync returned success" is what these say; they do NOT say that the guest boot device kept anything. */
static const char *flush_name(int f) { return f == HV_FLUSH_OK ? "ok" : f == HV_FLUSH_FAILED ? "FAILED" : f == HV_FLUSH_SKIPPED ? "skipped" : "never"; }
static void disk_counters_line(const char *tag) {
    HvDiskStats r, a;
    hv_vm_disk_stats(&r, &a);
    printf("ui_runner_vm_clone disk-counters %s: root writes %llu bytes %llu refused %llu failed %llu flush %s (calls %llu failed %llu) file_size %llu mtime %llu | "
           "aux writes %llu bytes %llu refused %llu failed %llu flush %s (calls %llu failed %llu) file_size %llu mtime %llu | io root reads %llu read_syscalls %llu write_syscalls %llu vec_reqs %llu aux reads %llu read_syscalls %llu write_syscalls %llu vec_reqs %llu (write_calls above = disk write calls: one per request when vec_reqs>0, one per segment otherwise) | counts only; not a statement about persistence on the guest boot device\n", tag,
           (unsigned long long)r.write_calls, (unsigned long long)r.write_bytes, (unsigned long long)r.write_refused, (unsigned long long)r.write_failed, flush_name(r.flush_last), (unsigned long long)r.flush_calls, (unsigned long long)r.flush_failed, (unsigned long long)r.file_size, (unsigned long long)r.mtime_s,
           (unsigned long long)a.write_calls, (unsigned long long)a.write_bytes, (unsigned long long)a.write_refused, (unsigned long long)a.write_failed, flush_name(a.flush_last), (unsigned long long)a.flush_calls, (unsigned long long)a.flush_failed, (unsigned long long)a.file_size, (unsigned long long)a.mtime_s,
           (unsigned long long)r.read_calls, (unsigned long long)r.read_syscalls, (unsigned long long)r.write_syscalls, (unsigned long long)r.vec_reqs,
           (unsigned long long)a.read_calls, (unsigned long long)a.read_syscalls, (unsigned long long)a.write_syscalls, (unsigned long long)a.vec_reqs);
    fflush(stdout);
}

static void status_line(const char *tag) {
    HvRunnerStats r;
    hv_runner_stats(g_run, &r);
    HvShmStats st;
    int ok = hv_shm_stats(g_shm, &st) == 0;
    uint64_t wc = 0, wr = 0;
    hv_vm_disk_write_stats(&wc, &wr);
    printf("ui_runner_vm_clone %s: pid %d cmds popped %llu dispatched %llu skipped %llu rejected %llu | calls %llu queries %llu | display present %llu absent %llu | "
           "pointer valid %llu absent %llu | call_errors %llu shm_errors %llu | frames published %llu (pvg %llu pvg_surface %llu boot_args %llu unknown %llu) | "
           "ring pushed %llu popped %llu dropped %llu | disk writes asked %llu refused %llu | "
           "net frames tx %llu rx %llu | recovered %u%s\n",
           tag, (int)getpid(), (unsigned long long)r.cmds_popped, (unsigned long long)r.cmds_dispatched, (unsigned long long)r.cmds_skipped, (unsigned long long)r.cmds_rejected,
           (unsigned long long)r.calls_made, (unsigned long long)r.queries_made, (unsigned long long)r.display_present, (unsigned long long)r.display_absent,
           (unsigned long long)r.pointer_valid, (unsigned long long)r.pointer_absent, (unsigned long long)r.call_errors, (unsigned long long)r.shm_errors,
           (unsigned long long)r.frames_published, (unsigned long long)r.frames_from_pvg, (unsigned long long)r.frames_from_pvg_surface,
           (unsigned long long)r.frames_from_boot_args, (unsigned long long)r.frames_from_unknown_source,
           ok ? (unsigned long long)st.cmds_pushed : 0ull, ok ? (unsigned long long)st.cmds_popped : 0ull,
           ok ? (unsigned long long)st.cmds_dropped : 0ull, (unsigned long long)wc, (unsigned long long)wr, (unsigned long long)hv_net_tx_frames, (unsigned long long)hv_net_rx_frames,
           ok ? st.recovered : 0u, ok ? "" : " (stats lock not taken)");
    {   /* log only: the network stage line (dhcp/dns/tcp/tls as the host saw the frames). It was printed once at attach, before the guest sent anything, so no log could say whether DHCP/DNS ever happened. A separate line: the line above keeps its shape. */
        char nl[1024]; nl[0] = 0;
        if (hv_vm_net_status(nl, sizeof nl) > 0 && nl[0]) printf("ui_runner_vm_clone %s net: %s\n", tag, nl);
    }
    {   /* log only: the pointer-moved doorbell (+0x1220) and the words the display page held at the last one (x/y = -1: "no pointer"). A separate line: the line above keeps its shape. */
        uint64_t db = 0, chg = 0, wk = 0; int lx = -1, ly = -1, lf = 0;
        int seen = hv_vm_cursor_stats(&db, &chg, &wk, &lx, &ly, &lf);
        printf("ui_runner_vm_clone %s cursor: doorbells %llu changed %llu | wakes %llu loops %lu pipe %s | last page words %s x=%d y=%d flag=%d\n", tag,
               (unsigned long long)db, (unsigned long long)chg, (unsigned long long)wk, cursor_wake_loops, cursor_wake_fd >= 0 ? "open" : "none", seen ? "seen" : "none-yet", lx, ly, lf);
    }
    {   /* log only: guest-side input evidence, same shape at every status line and at the end (not only on INJECT). recycled = event buffers the guest re-posted after reading ours = its virtio-input driver consumed events;
           guest_consumed (xHCI) = its xHCI driver read a keyboard completion event. Neither says an application acted on the input. */
        HvVmapple *ib = hv_vm_board();
        unsigned long long md = ib && ib->mouse ? __atomic_load_n(&ib->mouse->delivered, __ATOMIC_RELAXED) : 0, kd = ib && ib->usb ? __atomic_load_n(&ib->usb->delivered, __ATOMIC_RELAXED) : 0;
        printf("ui_runner_vm_clone %s input: mouse delivered %llu recycled %llu empty %llu config_queries %llu | kbd reports delivered %llu\n", tag, md,
               ib && ib->mouse ? (unsigned long long)hv_virtio_input_recycled(ib->mouse) : 0ULL, ib && ib->mouse ? (unsigned long long)ib->mouse->event_buf_empty : 0ULL,
               ib && ib->mouse ? (unsigned long long)ib->mouse->config_queries : 0ULL, kd);
        { int hon = 0; unsigned long hf = 0, hs = 0; hv_vm_hold_stats(&hon, &hf, &hs);
          printf("ui_runner_vm_clone %s hold-last-surface: %s held_frames %lu stored %lu (held_frames = displayed frames that were the kept old picture, not a fresh render)\n", tag, hon ? "ON" : "OFF", hf, hs); }
        { int ds = 0, dv = 0; unsigned long dn[6] = {0}, dt = 0; hv_vm_display_policy_stats(&ds, &dv, dn, &dt);
          printf("ui_runner_vm_clone %s display-policy: state=%s valid_pvg_seen=%d transitions=%lu frames boot_framebuffer=%lu pvg_new=%lu pvg_black=%lu pvg_black_gpu_lost=%lu held_old_picture=%lu pvg_read_failed=%lu\n", tag, hv_vm_display_policy_state_name(ds), dv, dt, dn[0], dn[1], dn[2], dn[3], dn[4], dn[5]); }
        { unsigned long fr = 0, rp = 0, gr = 0, dr = 0; hv_vm_display_policy_extra(&fr, &rp, &gr, &dr);
          printf("ui_runner_vm_clone %s display-policy: pvg frames shown from a new swap=%lu, same swap read again=%lu, display re-announced resets=%lu, direct GPU frames=%lu, longest surface read failure=%llu ms (pvg_new above counts non-black reads, not new swaps)\n", tag, fr, rp, gr, dr, hv_vm_display_policy_longest_read_failure_ms()); }
        if (ib && ib->usb) { char st[1024]; hv_xhci_input_status(ib->usb, st, sizeof st); printf("ui_runner_vm_clone %s %s\n", tag, st); }
        if (ib && ib->usb && hv_xhci_tablet_present(ib->usb)) { char st[1024]; hv_xhci_tablet_status(ib->usb, st, sizeof st); printf("ui_runner_vm_clone %s %s\n", tag, st); }
        for (int k = 0; k < 2; k++) { HvVirtioInput *vi = ib ? (k ? ib->keyboard : ib->mouse) : NULL; if (vi) { char st[768]; hv_virtio_input_status(vi, st, sizeof st); printf("ui_runner_vm_clone %s %s\n", tag, st); } }
    }
    fflush(stdout);
}

/* integ7b T9: the same picture at its own size, as a file for the app (the hex line of frame_line stays a low-resolution diagnostic; the app's preview does not use it). Short line, no pixels.
   D45: also called by the automatic publisher (frame_auto_look below, --frame-file-auto-ms). */
static double g_boot_t0;   /* the runner's own start: the zero of every t_ms in the screen timeline */
static G7Serial g_ser; static int g_ser_on;
static double g7serial_clock(void *c);
static uint64_t boot_ms(void) { double d = now() - g_boot_t0; return d < 0 ? 0 : (uint64_t)(d * 1000.0); }
static double g7serial_clock(void *c) { (void)c; return (double)boot_ms() / 1000.0; }
static void publish_frame_file(uint8_t *buf, uint32_t w, uint32_t h, uint64_t seen) {
    if (g_frame_dir[0]) {
        /* its own line (the FRAMEFILE answer line is parsed exactly by the app and stays as it was): when this picture was published, counted from the runner's start, and a hash of the guest pixels (taken before any host overlay) */
        printf("ui_runner_vm_clone FRAME-STAMP t_ms=%llu seq=%llu w=%u h=%u hash=%016llx\n", (unsigned long long)boot_ms(), (unsigned long long)seen, w, h, (unsigned long long)hv_frame_hash(buf, w, h));
        if (g_overlay) {   /* HOST OVERLAY: drawn on this process's own copy, never into the guest picture or the shared file; green = the guest's pointer feedback, orange = host estimate (dead reckoning / frozen feedback) */
            HvTouchDiag od; int drawn = 0;
            if (g_inj_on) { hv_touch_diag(&g_inj.touch, &od);
                if (od.pointer_known) {
                    HvOverlayPointer op = { (int)lround(od.pointer_x), (int)lround(od.pointer_y), g_inj.dw, g_inj.dh, od.pointer_confirmed, od.has_target, (int)lround(od.target_x), (int)lround(od.target_y) };
                    drawn = hv_overlay_draw(buf, (int)w, (int)h, (int)w * 4, &op);
                } }
            if (drawn) g_overlay_drawn++; else g_overlay_skipped++;
            printf("ui_runner_vm_clone OVERLAY: HOST-DRAWN pointer marker %s in the frame file copy (drawn %lu, not drawn %lu); it shows where the host aimed injected input, NOT where the guest's own cursor is\n",
                   drawn ? "drawn" : "not drawn (host pointer position not known yet)", g_overlay_drawn, g_overlay_skipped);
        }
        if (g7ff_publish(g_frame_dir, buf, w, h, seen) == 0)
            printf("ui_runner_vm_clone FRAMEFILE name=%s w=%u h=%u seq=%llu bytes=%llu format=bgra8888 stride=%u\n", G7FF_NAME, w, h, (unsigned long long)seen, (unsigned long long)(G7FF_HDR + (uint64_t)w * 4 * h + G7FF_TRL), w * 4u);
        else printf("ui_runner_vm_clone FRAMEFILE failed errno=%d (%s)\n", errno, strerror(errno));
        fflush(stdout);
    }
}

/* One picture of what the machine shows now, read back from the shared file this process itself publishes to (read only: nothing is written anywhere). Downsampled to at most 96 columns and printed
   as hex RGB on ONE line so the app can draw it; plus a coarse class. The class is an ESTIMATE from pixel statistics (black / small bright content / content): it cannot say whether content is the Apple logo,
   a progress bar or a desktop; the picture itself is what to look at. */
static void frame_line(void) {
    /* F3: the copy buffer is kept between requests (grown by hv_shm_read_frame_grow, never freed here): with the app's optional auto refresh a 1080p/4K malloc + free of 8-33 MB per request is avoided */
    static uint8_t *s_buf; static size_t s_cap;
    if (!s_buf) { s_cap = (size_t)1920 * 1080 * 4; s_buf = malloc(s_cap); if (!s_buf) s_cap = 0; }
    size_t cap = s_cap;
    uint8_t *buf = s_buf;
    if (!buf) { printf("ui_runner_vm_clone FRAME none (no memory for a copy)\n"); fflush(stdout); return; }
    uint64_t seen = 0; uint32_t w = 0, h = 0;
    int r = hv_shm_read_frame_grow(g_shm, &seen, &buf, &cap, &w, &h);
    s_buf = buf; s_cap = cap;   /* the helper may have reallocated it */
    if (r != 1 || w == 0 || h == 0 || (size_t)w * h * 4 > cap) { printf("ui_runner_vm_clone FRAME none class=no-frame (read=%d)\n", r); fflush(stdout); return; }
    uint32_t ow = w < 96 ? w : 96, oh = (uint32_t)((uint64_t)h * ow / w); if (oh < 1) oh = 1; if (oh > 64) oh = 64;
    char *hex = malloc((size_t)ow * oh * 6 + 1);
    if (!hex) { printf("ui_runner_vm_clone FRAME none (no memory for the line)\n"); fflush(stdout); return; }
    static uint8_t bins[4096]; memset(bins, 0, sizeof bins);
    size_t k = 0; unsigned long nb = 0, total = (unsigned long)ow * oh;
    for (uint32_t y = 0; y < oh; y++) for (uint32_t x = 0; x < ow; x++) {
        uint64_t sx = (uint64_t)x * w / ow + w / (2 * ow), sy = (uint64_t)y * h / oh + h / (2 * oh);
        if (sx >= w) sx = w - 1;
        if (sy >= h) sy = h - 1;
        const uint8_t *px = buf + (sy * w + sx) * 4;   /* BGRA */
        uint8_t rr = px[2], gg = px[1], bb = px[0];
        if (rr > 24 || gg > 24 || bb > 24) nb++;
        bins[((rr >> 4) << 8) | ((gg >> 4) << 4) | (bb >> 4)] = 1;
        k += (size_t)snprintf(hex + k, 7, "%02x%02x%02x", rr, gg, bb);
    }
    unsigned colors = 0; for (size_t i = 0; i < sizeof bins; i++) colors += bins[i];
    unsigned long pct = total ? nb * 100 / total : 0;
    const char *cls = nb == 0 ? "all-black" : pct < 5 ? "mostly-black-small-content" : colors < 12 ? "few-colors-content" : "many-colors-content";
    printf("ui_runner_vm_clone FRAME src=%ux%u out=%ux%u class=%s nonblack_pct=%lu colors=%u estimate=pixel-statistics-only data=%s\n", w, h, ow, oh, cls, pct, colors, hex);
    fflush(stdout); free(hex);
    publish_frame_file(buf, w, h, seen);
    s_buf = buf; s_cap = cap;
}

/* D45: continuous presentation. Called from the main loop; does nothing unless --frame-file-auto-ms was given. When a look is due it reads the newest picture of the shared file (the frame pump fills it
   ten times a second), and publishes g7_frame.bin + the FRAMEFILE line only if the PIXELS changed (host/frame_auto.h). The app already loads the file whenever a FRAMEFILE line arrives (at most once a
   second), so a picture the guest drew reaches the screen without anybody asking. Never touches the guest; costs one copy + one hash of the picture per look. */
static HvFrameAuto g_fauto;
static void frame_auto_look(uint64_t now_ms) {
    static uint8_t *s_abuf; static size_t s_acap;
    if (!hv_frame_auto_due(&g_fauto, now_ms) || !g_frame_dir[0]) return;
    if (!s_abuf) { s_acap = (size_t)1920 * 1080 * 4; s_abuf = malloc(s_acap); if (!s_abuf) { s_acap = 0; hv_frame_auto_looked(&g_fauto, now_ms); return; } }
    uint64_t seen = 0; uint32_t w = 0, h = 0;
    uint8_t *buf = s_abuf; size_t cap = s_acap;
    int r = hv_shm_read_frame_grow(g_shm, &seen, &buf, &cap, &w, &h);
    s_abuf = buf; s_acap = cap;
    if (r != 1 || !w || !h || (size_t)w * h * 4 > cap) { hv_frame_auto_looked(&g_fauto, now_ms); return; }
    uint64_t hash = hv_frame_hash(buf, w, h);
    if (!hv_frame_auto_decide(&g_fauto, now_ms, hash, w, h)) return;
    publish_frame_file(buf, w, h, seen);   /* may draw the HOST pointer marker into buf: the hash above was taken before */
    hv_frame_auto_published(&g_fauto, now_ms, hash, w, h);
    if (g_fauto.published == 1 || g_fauto.published % 100 == 0) { printf("ui_runner_vm_clone FRAME-AUTO: every %u ms when the picture changed; published %llu, looks %llu, unchanged %llu, keep-alive %llu (the FRAMEFILE line above is the answer the app reads)\n", g_fauto.interval_ms, (unsigned long long)g_fauto.published, (unsigned long long)g_fauto.checks, (unsigned long long)g_fauto.same, (unsigned long long)g_fauto.keepalive); fflush(stdout); }
}

/* Diagnostic screen history (--screen-history-dir, host/screen_history.h): while the machine runs, every 250 ms look at the newest picture of the shared file (the frame pump fills it), note the FIRST picture and the
   FIRST non-black picture (pixel statistics only: no claim about what is on screen), and save a 480x270 PNG when the picture CHANGED and the interval has passed. Costs one copy + one hash per look; reads only. */
static HvScreenHist g_sh; static int g_sh_on;
static uint8_t *s_hbuf, *s_hrgb; static size_t s_hcap;
static double g_sh_cost_ms, g_sh_cost_max_ms; static unsigned long g_sh_looks, g_sh_cost_n;   /* what the diagnostic itself costs: time inside screen_history_look (one copy + hash + downscale per look) */
/* The newest picture of the shared file into the history buffers; 1 = got one. */
static int sh_read(uint64_t *seen, uint32_t *w, uint32_t *h) {
    if (!s_hbuf) { s_hcap = (size_t)1920 * 1080 * 4; s_hbuf = malloc(s_hcap); if (!s_hbuf) { s_hcap = 0; return 0; } }
    if (!s_hrgb) { s_hrgb = malloc((size_t)HV_SH_W * HV_SH_H * 3); if (!s_hrgb) return 0; }
    uint8_t *buf = s_hbuf; size_t cap = s_hcap;
    int r = hv_shm_read_frame_grow(g_shm, seen, &buf, &cap, w, h);
    s_hbuf = buf; s_hcap = cap;
    return r == 1 && *w && *h && (size_t)*w * *h * 4 <= cap;
}
/* Writes the downscaled picture (s_hrgb is filled) as a PNG: 0 ok (counted as saved), -1 failed (counted as a FAILURE, not as a saved picture). */
static int sh_write(const char *tag, uint64_t t, uint64_t seen, uint32_t w, uint32_t h, unsigned long nb, uint64_t hash) {
    char path[1000]; uint64_t fb = 0;
    if (tag) snprintf(path, sizeof path, "%s/hist_%s_t%07llums_%016llx.png", g_sh.dir, tag, (unsigned long long)t, (unsigned long long)hash);
    else snprintf(path, sizeof path, "%s/hist_%03u_t%07llums_%016llx.png", g_sh.dir, g_sh.saved + 1, (unsigned long long)t, (unsigned long long)hash);
    if (hv_sh_write_png(path, s_hrgb, HV_SH_W, HV_SH_H, &fb) != 0) {
        hv_sh_failed(&g_sh, t);
        printf("ui_runner_vm_clone SCREEN-HISTORY write failed errno=%d (%s) failures=%u%s path=%s\n", errno, strerror(errno), g_sh.failed, g_sh.gave_up ? " GIVEN UP (5 in a row): no more pictures are saved" : "", path); fflush(stdout); return -1;
    }
    if (tag) { g_sh.bytes += fb; } else hv_sh_saved(&g_sh, t, hash, fb);
    printf("ui_runner_vm_clone SCREEN-HISTORY %s%s%u t_ms=%llu seq=%llu src=%ux%u nonblack_pct=%lu canvas_nonblack_ppm=%lu content_nonblack_ppm=%lu hash=%016llx bytes=%llu total_bytes=%llu next_interval_ms=%u file=%s\n", tag ? tag : "n=", tag ? " n=" : "", g_sh.saved, (unsigned long long)t, (unsigned long long)seen, w, h, nb * 100 / ((unsigned long)HV_SH_W * HV_SH_H), nb * 1000000 / ((unsigned long)HV_SH_W * HV_SH_H), nb * 1000000 / hv_sh_content_px(w, h, HV_SH_W, HV_SH_H), (unsigned long long)hash, (unsigned long long)fb, (unsigned long long)g_sh.bytes, hv_sh_interval(&g_sh), strrchr(path, '/') + 1);
    fflush(stdout); return 0;
}
static void screen_history_look(void) {
    static uint64_t next_ms, first_pic = (uint64_t)-1, first_nb = (uint64_t)-1; static unsigned warned;
    uint64_t t = boot_ms();
    if (t < next_ms) return;
    next_ms = t + 250;
    double c0 = now(); uint64_t seen = 0; uint32_t w = 0, h = 0;
    if (!sh_read(&seen, &w, &h)) return;
    g_sh_looks++;
    uint64_t hash = hv_frame_hash(s_hbuf, w, h);
    if (first_pic == (uint64_t)-1) { first_pic = t; printf("ui_runner_vm_clone SCREEN-FIRST kind=first-picture t_ms=%llu seq=%llu src=%ux%u hash=%016llx\n", (unsigned long long)t, (unsigned long long)seen, w, h, (unsigned long long)hash); fflush(stdout); }
    int due = hv_sh_decide(&g_sh, t, hash);
    if (!due && first_nb != (uint64_t)-1) {
        if (g_sh.full && !warned) { warned = 1; printf("ui_runner_vm_clone SCREEN-HISTORY full: %u files, %llu bytes (caps %u files / %llu bytes): no more pictures are saved, except the last one at the end\n", g_sh.saved, (unsigned long long)g_sh.bytes, g_sh.max_files, (unsigned long long)g_sh.max_bytes); fflush(stdout); }
    } else {
        unsigned long nb = hv_sh_downscale(s_hbuf, w, h, s_hrgb, HV_SH_W, HV_SH_H);
        if (nb > 0 && first_nb == (uint64_t)-1) {
            first_nb = t; printf("ui_runner_vm_clone SCREEN-FIRST kind=first-nonblack t_ms=%llu seq=%llu src=%ux%u nonblack_pct=%lu canvas_nonblack_ppm=%lu content_nonblack_ppm=%lu hash=%016llx estimate=pixel-statistics-only\n", (unsigned long long)t, (unsigned long long)seen, w, h, nb * 100 / ((unsigned long)HV_SH_W * HV_SH_H), nb * 1000000 / ((unsigned long)HV_SH_W * HV_SH_H), nb * 1000000 / hv_sh_content_px(w, h, HV_SH_W, HV_SH_H), (unsigned long long)hash); fflush(stdout);
            if (!due && !g_sh.full && !g_sh.gave_up) due = 1;   /* the first non-black picture is always kept, whatever the interval says */
        }
        if (due && hv_sh_decide(&g_sh, t, hash) == 1) sh_write(NULL, t, seen, w, h, nb, hash);
        else if (due && g_sh.saved == 0) sh_write(NULL, t, seen, w, h, nb, hash);
    }
    double d = (now() - c0) * 1000.0; g_sh_cost_ms += d; g_sh_cost_n++; if (d > g_sh_cost_max_ms) g_sh_cost_max_ms = d;
    if (g_sh_cost_n % 240 == 0) { printf("ui_runner_vm_clone SCREEN-HISTORY-COST looks=%lu avg_ms=%.2f max_ms=%.2f (copy + hash + downscale per look every 250 ms; compare runs with and without --screen-history-dir)\n", g_sh_looks, g_sh_cost_ms / (double)g_sh_cost_n, g_sh_cost_max_ms); fflush(stdout); }
}
/* Black-screen auto record (host/black_watch.h): default ON (HV_BLACKWATCH=0 turns it off), every 500 ms one copy + one hash + a 1/61 pixel sample of the picture the app already gets. A lasting black SURFACE and a stopped
   frame UPDATE are logged as separate events (bounded: HV_BW_MAX_EVENTS lines), each with the runner's whole status block at that moment (display-policy, disk, input) and a closing summary line before the VERDICT.
   It records; it never reads the GPU, never touches the guest, and makes no claim about the cause. The periodic vbl-diag / g7-gpu-display / g7-mem lines nearest in time carry VBL, GPU and memory state. */
static HvBlackWatch g_bw; static int g_bw_on = -1; static double g_bw_cost_ms, g_bw_cost_max_ms; static uint64_t g_bw_last_nonblack_t, g_bw_last_seq;
static uint32_t g_bw_ppm; static uint32_t g_bw_w, g_bw_h;
static void black_watch_look(void) {
    static uint64_t next_ms;
    if (g_bw_on < 0) { const char *e = getenv("HV_BLACKWATCH"); g_bw_on = !(e && e[0] == '0'); hv_bw_init(&g_bw); }
    if (!g_bw_on) return;
    uint64_t t = boot_ms(); if (t < next_ms) return; next_ms = t + 500;
    double c0 = now(); uint64_t seen = 0; uint32_t w = 0, h = 0;
    if (!sh_read(&seen, &w, &h)) return;
    size_t npx = (size_t)w * h, sampled = 0, nonblack = 0;
    for (size_t i = 0; i < npx; i += 61) { const uint8_t *px = s_hbuf + i * 4; sampled++; if (px[0] > 12 || px[1] > 12 || px[2] > 12) nonblack++; }
    uint32_t ppm = sampled ? (uint32_t)(nonblack * 1000000ull / sampled) : 0;
    uint64_t hash = hv_frame_hash(s_hbuf, w, h);
    g_bw_ppm = ppm; g_bw_w = w; g_bw_h = h; g_bw_last_seq = seen; if (ppm > HV_BW_BLACK_PPM) g_bw_last_nonblack_t = t;
    int ev = hv_bw_look(&g_bw, t, hash, ppm);
    if (ev && hv_bw_may_log(&g_bw)) {
        static const char *nm[] = { "", "black-begin", "black-end", "stall-begin", "stall-end" };
        printf("ui_runner_vm_clone BLACKWATCH kind=%s t_ms=%llu run_start_ms=%llu run_ms=%llu seq=%llu src=%ux%u hash=%016llx nonblack_ppm=%u last_nonblack_ms=%llu looks=%llu black_looks=%llu event_no=%llu "
               "(black = the surface content is black; stall = not black but unchanged; sampled 1/61 pixels, estimate)\n", nm[ev], (unsigned long long)t, (unsigned long long)g_bw.ev_start, (unsigned long long)g_bw.ev_len,
               (unsigned long long)seen, w, h, (unsigned long long)hash, ppm, (unsigned long long)g_bw_last_nonblack_t, (unsigned long long)g_bw.looks, (unsigned long long)g_bw.black_looks, (unsigned long long)g_bw.events);
        if (ev == HV_BW_EV_BLACK_BEGIN || ev == HV_BW_EV_STALL_BEGIN) status_line("BLACKWATCH-CTX");
        fflush(stdout);
    }
    double d = (now() - c0) * 1000.0; g_bw_cost_ms += d; if (d > g_bw_cost_max_ms) g_bw_cost_max_ms = d;
}
/* Always printed at the end (before the VERDICT), with the counters even when the event lines hit their cap or the VM stopped while black. */
static void black_watch_final(void) {
    if (!g_bw_on || !g_bw.looks) { printf("ui_runner_vm_clone BLACKWATCH final: %s\n", g_bw_on ? "no picture was looked at" : "off (HV_BLACKWATCH=0)"); fflush(stdout); return; }
    hv_bw_finish(&g_bw, boot_ms());
    printf("ui_runner_vm_clone BLACKWATCH final: state=%s looks=%llu black_looks=%llu black_runs=%llu longest_black_ms=%llu total_black_ms=%llu stall_runs=%llu longest_stall_ms=%llu events=%llu%s last_nonblack_ms=%llu last_ppm=%u src=%ux%u last_seq=%llu cost_avg_ms=%.2f cost_max_ms=%.2f\n",
           g_bw.state == HV_BW_BLACK ? "BLACK" : g_bw.state == HV_BW_STALL ? "STALL" : "ok", (unsigned long long)g_bw.looks, (unsigned long long)g_bw.black_looks, (unsigned long long)g_bw.black_runs,
           (unsigned long long)g_bw.longest_black_ms, (unsigned long long)g_bw.total_black_ms, (unsigned long long)g_bw.stall_runs, (unsigned long long)g_bw.longest_stall_ms, (unsigned long long)g_bw.events,
           g_bw.events > HV_BW_MAX_EVENTS ? " (event lines capped)" : "", (unsigned long long)g_bw_last_nonblack_t, g_bw_ppm, g_bw_w, g_bw_h, (unsigned long long)g_bw_last_seq, g_bw.looks ? g_bw_cost_ms / (double)g_bw.looks : 0.0, g_bw_cost_max_ms);
    fflush(stdout);
}
/* At the end of the run: the last picture is kept even past the caps (one extra file), and the cost line is printed once. */
static void screen_history_final(void) {
    if (!g_sh_on) return;
    uint64_t seen = 0; uint32_t w = 0, h = 0;
    if (sh_read(&seen, &w, &h)) {
        uint64_t hash = hv_frame_hash(s_hbuf, w, h);
        if (hv_sh_want_final(&g_sh, hash)) { unsigned long nb = hv_sh_downscale(s_hbuf, w, h, s_hrgb, HV_SH_W, HV_SH_H); sh_write("final", boot_ms(), seen, w, h, nb, hash); }
    }
    if (g_sh_cost_n) printf("ui_runner_vm_clone SCREEN-HISTORY-COST looks=%lu avg_ms=%.2f max_ms=%.2f saved=%u failed=%u (final)\n", g_sh_looks, g_sh_cost_ms / (double)g_sh_cost_n, g_sh_cost_max_ms, g_sh.saved, g_sh.failed);
    fflush(stdout);
}

/* Staged frame capture (--frame-capture-dir, host/frame_capture.h): every 250 ms the picture the app gets (the shared file's frame = stage D) is looked at for a trigger (first PVG output, path or
   resolution change, large content change) or a manual request (stdin word "capture"). On a trigger the guest's surface is read AGAIN as stage C (raw RGBA16Float + BGRA8, one hold of the device lock),
   together with the boot_args framebuffer, and one set-NNN folder is written. D is the same picture as C only if their BGRA pixels are equal (checked, not assumed: up to 4 tries 40 ms apart, because
   the guest may swap in between). Default OFF: no buffers, no reads, no files. */
static HvFc g_fc; static int g_fc_on;
static uint8_t *fc_d, *fc_raw, *fc_c, *fc_b; static size_t fc_dcap, fc_rawcap, fc_ccap, fc_bcap;
static int fc_grow(uint8_t **p, size_t *cap, size_t need) { if (*cap >= need) return 1; uint8_t *n = realloc(*p, need); if (!n) return 0; *p = n; *cap = need; return 1; }
static int fc_read_d(uint64_t *seen, uint32_t *w, uint32_t *h) {
    if (!fc_d) { fc_dcap = (size_t)1920 * 1080 * 4; fc_d = malloc(fc_dcap); if (!fc_d) { fc_dcap = 0; return 0; } }
    uint8_t *b = fc_d; size_t cap = fc_dcap; int r = hv_shm_read_frame_grow(g_shm, seen, &b, &cap, w, h); fc_d = b; fc_dcap = cap;
    return r == 1 && *w && *h && (size_t)*w * *h * 4 <= cap;
}
static void frame_capture_do(uint64_t t, HvFcWhy why, int src, uint64_t dseq, uint32_t dw, uint32_t dh) {
    double c0 = now(); HvPvgCapMeta pm; size_t need = 0; int got = -1, same = -1;
    for (int tries = 0; tries < 4; tries++) {
        if (!fc_grow(&fc_c, &fc_ccap, (size_t)(dw > 8192 ? 8192 : dw) * (dh > 8192 ? 8192 : dh) * 4)) break;
        if (!fc_raw) { fc_rawcap = (size_t)1920 * 1080 * 8; fc_raw = malloc(fc_rawcap); if (!fc_raw) { fc_rawcap = 0; break; } }
        got = hv_vm_capture_stage_c(&fc_raw, &fc_rawcap, fc_c, fc_ccap, &pm, &need);
        if (got != 0 && need > fc_ccap && fc_grow(&fc_c, &fc_ccap, need)) got = hv_vm_capture_stage_c(&fc_raw, &fc_rawcap, fc_c, fc_ccap, &pm, &need);
        if (got != 0) break;
        same = (pm.width == dw && pm.height == dh && memcmp(fc_c, fc_d, (size_t)dw * dh * 4) == 0) ? 1 : 0;
        if (same) break;
        struct timespec ts = { 0, 40 * 1000000L }; nanosleep(&ts, NULL);
        uint64_t s2 = 0; uint32_t w2 = 0, h2 = 0; if (!fc_read_d(&s2, &w2, &h2)) break; dseq = s2; dw = w2; dh = h2;   /* a newer D to compare with the next C */
    }
    HvBootDisplay bd; memset(&bd, 0, sizeof bd); int have_b = hv_vm_capture_boot_args(&bd) == 0 && bd.pixels && bd.width && bd.height && bd.stride >= bd.width * 4;
    size_t bn = have_b ? (size_t)bd.width * bd.height * 4 : 0;
    if (have_b && fc_grow(&fc_b, &fc_bcap, bn)) { for (uint32_t y = 0; y < bd.height; y++) memcpy(fc_b + (size_t)y * bd.width * 4, bd.pixels + (size_t)y * bd.stride, (size_t)bd.width * 4); } else have_b = 0;
    HvFcMeta m; memset(&m, 0, sizeof m); m.t_ms = t; m.why = hv_fc_why_name(why); m.src = src; m.d_seq = dseq; m.d_w = dw; m.d_h = dh; m.d_same_frame = got == 0 ? same : -1;
    HvFcFile fl[7]; size_t nf = 0;
    fl[nf++] = (HvFcFile){ "gpu_render.raw", NULL, 0 };           /* A: libapplegfx-vulkan (not collected by Henge) */
    fl[nf++] = (HvFcFile){ "guest_surface.raw", NULL, 0 };        /* B: libapplegfx-vulkan (not collected by Henge) */
    if (got == 0) {
        m.swap_id = pm.swap_id; m.mapping_id = pm.mapping_id; m.page_hash = pm.page_hash; m.row_bytes = pm.row_bytes; m.first_off = pm.first_off; m.npages = pm.npages; m.w = pm.width; m.h = pm.height;
        m.fourcc = pm.fourcc; m.raw_bpp = pm.raw_bpp; m.page0 = pm.page0; m.page_last = pm.page_last; m.pixel_format = pm.raw_bpp == 8 ? "RGBA16Float (RGhA), tight rows" : "BGRA8, tight rows";
        fl[nf++] = (HvFcFile){ "pvg_raw.raw", fc_raw, (size_t)pm.width * pm.height * pm.raw_bpp };
        fl[nf++] = (HvFcFile){ "pvg_bgra.raw", fc_c, (size_t)pm.width * pm.height * 4 };
    } else m.pixel_format = "none (no PVG surface could be read)";
    fl[nf++] = (HvFcFile){ "android_frame.raw", fc_d, (size_t)dw * dh * 4 };   /* D: BGRA8 of the shared frame (stage D) */
    if (have_b) { m.boot_w = bd.width; m.boot_h = bd.height; m.boot_stride = bd.stride; fl[nf++] = (HvFcFile){ "boot_args_fb.raw", fc_b, bn }; }
    m.cost_ms = (now() - c0) * 1000.0;
    uint64_t est = 0; for (size_t i = 0; i < nf; i++) est += fl[i].len;
    if (!hv_fc_room(&g_fc, est + 8192, why == HV_FC_MANUAL)) { printf("ui_runner_vm_clone FRAME-CAPTURE refused (%s): sets %u/%u bytes %llu/%llu, this set would need %llu\n", m.why, g_fc.sets, HV_FC_MAX_SETS, (unsigned long long)g_fc.bytes, (unsigned long long)HV_FC_MAX_BYTES, (unsigned long long)est); g_fc.manual_pending = 0; fflush(stdout); return; }
    double w0 = now(); uint64_t wrote = hv_fc_write_set(&g_fc, &m, fl, nf); double wms = (now() - w0) * 1000.0;
    g_fc.cost_ms += m.cost_ms + wms; g_fc.cost_n++; if (m.cost_ms + wms > g_fc.cost_max_ms) g_fc.cost_max_ms = m.cost_ms + wms;
    if (!wrote) { g_fc.manual_pending = 0; printf("ui_runner_vm_clone FRAME-CAPTURE write failed errno=%d (%s) failures=%u\n", errno, strerror(errno), g_fc.failed); fflush(stdout); return; }
    printf("ui_runner_vm_clone FRAME-CAPTURE set=%u trigger=%s t_ms=%llu swap_id=%llu mapping_id=%llu C=%s D=%ux%u seq=%llu same_frame_C_vs_D=%s boot_args=%s bytes=%llu total_bytes=%llu A,B=not-collected(libapplegfx-vulkan) read_ms=%.1f write_ms=%.1f (the frame pump is not held: the surface read takes the device lock only for the copy)\n",
           g_fc.sets, m.why, (unsigned long long)t, (unsigned long long)m.swap_id, (unsigned long long)m.mapping_id, got == 0 ? "ok" : "none", dw, dh, (unsigned long long)dseq, same < 0 ? "unknown" : same ? "yes" : "NO", have_b ? "ok" : "none",
           (unsigned long long)wrote, (unsigned long long)g_fc.bytes, m.cost_ms, wms);
    fflush(stdout);
}
static void frame_capture_look(void) {
    static uint64_t next_ms;
    uint64_t t = boot_ms();
    if (t < next_ms) return;
    next_ms = t + 250;
    uint64_t seen = 0; uint32_t w = 0, h = 0;
    if (!fc_read_d(&seen, &w, &h)) { if (g_fc.manual_pending && g_fc.sets < HV_FC_MAX_SETS) { /* nothing to compare with yet: a manual request still captures what stage C can read */ w = h = 0; } else return; }
    int src = hv_vm_last_display_src(), is_pvg = src == 0 || src == 2 || src == 6;   /* 6 = a black PVG frame shown (host/display_policy.h) */
    HvFcWhy why = w && h ? hv_fc_decide(&g_fc, t, src, is_pvg, fc_d, w, h) : (g_fc.manual_pending ? HV_FC_MANUAL : HV_FC_NONE);
    if (why == HV_FC_NONE) return;
    if (!w || !h) { printf("ui_runner_vm_clone FRAME-CAPTURE manual request: no picture has been published yet, nothing to capture\n"); g_fc.manual_pending = 0; fflush(stdout); return; }
    frame_capture_do(t, why, src, seen, w, h);
}
static void frame_capture_final(void) {
    if (!g_fc_on) return;
    printf("ui_runner_vm_clone FRAME-CAPTURE-COST sets=%u failed=%u bytes=%llu captures=%u avg_ms=%.1f max_ms=%.1f (read + convert + file write on the runner thread; the guest is held only for the surface copy)\n", g_fc.sets, g_fc.failed, (unsigned long long)g_fc.bytes, g_fc.cost_n, g_fc.cost_n ? g_fc.cost_ms / g_fc.cost_n : 0.0, g_fc.cost_max_ms);
    fflush(stdout);
}

int main(int argc, char **argv) {
    g_boot_t0 = now();
    const char *shm_path = NULL, *rom = NULL, *clone_dir = NULL, *ecid_dir = NULL, *cow_dir = NULL; HvClone cl; HvCowClone cc; int is_cow = 0;
    const char *perf_dir = NULL;   /* --perf-dir */
    const char *boot_mode = "normal";   /* --boot-mode: only "normal" is confirmed (nothing is changed); "recovery" and "auto" are accepted as names but refused below: no boot-mode variable/option is confirmed for this guest (docs/research/recovery-boot-selection.md) */
    int direct = 0;   /* --direct: boot the restored ORIGINAL pair (no copy), see hv_direct_open */
    int disk_vectored = 0;   /* DEFAULT 0 (earlier per-segment path) until the vectored path is verified on a device */
    long ram_mb = 2048, cpus = 2, jit_mb = 256, seconds = 0, stop_wait_ms = 5000, usb_mode = 0, frame_auto_ms = 0, shm_frame_ms = 100; unsigned sh_ms = 0, sh_max = 0;   /* usb_mode: 0 = A none, 1 = B device port only, 2 = C port + enumeration (the same two flags host/ui_runner_vm.c sets) */
    
    for (int i = 1; i < argc; i++) {
        int more = i + 1 < argc;
        if (!strcmp(argv[i], "--shm") && more) shm_path = argv[++i];
        else if (!strcmp(argv[i], "--rom") && more) rom = argv[++i];
        else if (!strcmp(argv[i], "--clone-dir") && more) clone_dir = argv[++i];
        else if (!strcmp(argv[i], "--cow-clone-dir") && more) cow_dir = argv[++i];   /* a copy-on-write clone (host/cow_clone.h): its disk is a verified base clone read-only plus its own overlay; see ledger 182 */
        else if (!strcmp(argv[i], "--ecid-dir") && more) ecid_dir = argv[++i];
        else if (!strcmp(argv[i], "--direct")) direct = 1;
        else if (!strcmp(argv[i], "--hold-last-surface")) hv_vm_set_hold_last_surface(1);   /* keep the last non-black PVG surface (the boot logo) instead of the bar-only boot framebuffer; host/surface_hold.h */
        else if (!strcmp(argv[i], "--frame-file-auto-ms") && more) { frame_auto_ms = atol(argv[++i]); if (hv_frame_auto_init(&g_fauto, frame_auto_ms) != 0) { fprintf(stderr, "ui_runner_vm_clone: --frame-file-auto-ms must be 0 (off) or %u..%u\n", HV_FRAME_AUTO_MIN_MS, HV_FRAME_AUTO_MAX_MS); return 2; } }   /* default OFF: publish g7_frame.bin by itself when the picture changed (host/frame_auto.h) */
        else if (!strcmp(argv[i], "--shm-frame-ms") && more) { shm_frame_ms = atol(argv[++i]); if (shm_frame_ms < 16 || shm_frame_ms > 1000) { fprintf(stderr, "ui_runner_vm_clone: --shm-frame-ms must be 16..1000 (default 100): how often the runner looks for a new picture and publishes it to the shared file\n"); return 2; } }
        else if (!strcmp(argv[i], "--frame-capture-dir") && more) { const char *d = argv[++i]; const char *bn = strrchr(d, '/'); if (hv_fc_init(&g_fc, d, bn ? bn + 1 : d) != 0) { fprintf(stderr, "ui_runner_vm_clone: --frame-capture-dir needs a folder name\n"); return 2; } g_fc_on = 1; }
        else if (!strcmp(argv[i], "--screen-history-dir") && more) { const char *d = argv[++i]; if (hv_sh_init(&g_sh, d, g_sh.interval_ms ? g_sh.interval_ms : HV_SH_DEFAULT_INTERVAL_MS, g_sh.max_files ? g_sh.max_files : HV_SH_DEFAULT_MAX_FILES, 0) != 0) { fprintf(stderr, "ui_runner_vm_clone: --screen-history-dir needs a folder name\n"); return 2; } g_sh_on = 1; }
        else if (!strcmp(argv[i], "--screen-history-ms") && more) { long v = atol(argv[++i]); if (v < 250 || v > 600000) { fprintf(stderr, "ui_runner_vm_clone: --screen-history-ms must be 250..600000 (default 1000)\n"); return 2; } sh_ms = (unsigned)v; }
        else if (!strcmp(argv[i], "--screen-history-max") && more) { long v = atol(argv[++i]); if (v < 1 || v > 500) { fprintf(stderr, "ui_runner_vm_clone: --screen-history-max must be 1..500 (default 60)\n"); return 2; } sh_max = (unsigned)v; }
        else if (!strcmp(argv[i], "--perf-dir") && more) perf_dir = argv[++i];   /* default OFF: g7_perf.csv + g7_perf_summary.json (host/g7_perf.h) in this folder, independent of the app's log cap */
        else if (!strcmp(argv[i], "--pointer-overlay")) g_overlay = 1;   /* default OFF: paint the host's tracked pointer into the published frame file (labelled HOST; not evidence about the guest) */
        else if (!strcmp(argv[i], "--usb-mode") && more) { usb_mode = atol(argv[++i]); if (usb_mode < 0 || usb_mode > 4) { fprintf(stderr, "ui_runner_vm_clone: --usb-mode must be 0, 1, 2, 3 or 4\n"); return 2; } }
        else if (!strcmp(argv[i], "--boot-mode") && more) boot_mode = argv[++i];
        else if (!strcmp(argv[i], "--mode") && more) { if (!hv_display_mode_parse(argv[++i], &g_mode_w, &g_mode_h)) { fprintf(stderr, "ui_runner_vm_clone: --mode must be 1920x1080, 1600x900 or 1280x720 (experimental; default is 1920x1080)\n"); return 2; } }   /* default OFF: the size the display offers the guest (host/display_mode.h) */
        else if (!strcmp(argv[i], "--xhci-intr-zero")) g_xhci_intr0 = 1;
        else if (!strcmp(argv[i], "--boot-env-export")) g_boot_env_export = 1;   /* default OFF: print GPT/APFS/NVRAM/LocalPolicy facts of the clone as g7-bootenv lines and exit; changes nothing */
        else if (!strcmp(argv[i], "--boot-env-auto")) g_boot_env_auto = 1;   /* default OFF: read-only boot-environment record before the machine is created and after it stopped (verified non-COW clone only) */
        else if (!strcmp(argv[i], "--usb-tablet")) g_usb_tablet = 1;
        else if (!strcmp(argv[i], "--nvram-capture")) g_nvram_capture = 1;   /* default OFF: one-shot capture of NVRAM variable names+lengths seen in aux requests (host/g7_nvram.h g7nv_chrp_scan); changes nothing */
        else if (!strcmp(argv[i], "--ram-mb") && more) ram_mb = atol(argv[++i]);
        else if (!strcmp(argv[i], "--cpus") && more) cpus = atol(argv[++i]);
        else if (!strcmp(argv[i], "--disk-vectored") && more) {   /* 0 = one host I/O per descriptor segment (earlier path), 1 = one vectored host I/O per guest request; chosen here, before the machine exists, never changed while it runs */
            const char *dv = argv[++i];
            if (!strcmp(dv, "0")) disk_vectored = 0; else if (!strcmp(dv, "1")) disk_vectored = 1;
            else { fprintf(stderr, "ui_runner_vm_clone: --disk-vectored takes 0 or 1\n"); return 2; }
        }
        else if (!strcmp(argv[i], "--jit-mb") && more) jit_mb = atol(argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && more) seconds = atol(argv[++i]);
        else if (!strcmp(argv[i], "--stop-wait-ms") && more) stop_wait_ms = atol(argv[++i]);
        else {
            fprintf(stderr, "ui_runner_vm_clone: unknown or incomplete argument '%s' (accepted: --mode --disk-vectored --shm --rom --clone-dir --direct --hold-last-surface --frame-file-auto-ms --ecid-dir --ram-mb --cpus --jit-mb --seconds --stop-wait-ms --usb-mode --boot-mode --nvram-capture --boot-env-export --xhci-intr-zero --usb-tablet --shm-frame-ms --screen-history-dir --screen-history-ms --screen-history-max --frame-capture-dir --perf-dir)\n", argv[i]);
            return 2;
        }
    }
    if (strcmp(boot_mode, "normal") != 0) {
        int known = !strcmp(boot_mode, "recovery") || !strcmp(boot_mode, "auto");
        fprintf(stderr, "ui_runner_vm_clone: --boot-mode %s is %s; only normal is supported\n", boot_mode, known ? "UNCONFIRMED (no boot-mode variable or option is confirmed for this guest)" : "unknown");
        printf("ui_runner_vm_clone RESULT: FAILED, boot mode %s is %s; not started\n", known ? boot_mode : "?", known ? "unconfirmed" : "unknown");
        return 2;
    }
    if (g_boot_env_export && direct) {
        fprintf(stderr, "ui_runner_vm_clone: --boot-env-export works on a verified clone only, not with --direct\n");
        printf("ui_runner_vm_clone RESULT: FAILED, --boot-env-export is not allowed with --direct; not started\n");
        return 2;
    }
    if (g_boot_env_auto && (direct || cow_dir || g_boot_env_export)) {
        fprintf(stderr, "ui_runner_vm_clone: --boot-env-auto works on a verified plain clone only (not --direct, not --cow-clone-dir, not together with --boot-env-export)\n");
        printf("ui_runner_vm_clone RESULT: FAILED, --boot-env-auto is not allowed here; not started\n");
        return 2;
    }
    if (g_boot_env_export && cow_dir) {
        fprintf(stderr, "ui_runner_vm_clone: --boot-env-export reads the files themselves and does not support a copy-on-write clone yet\n");
        printf("ui_runner_vm_clone RESULT: FAILED, --boot-env-export is not supported with --cow-clone-dir yet; not started\n");
        return 2;
    }
    if (cow_dir) {
        if (clone_dir || direct) { fprintf(stderr, "ui_runner_vm_clone: --cow-clone-dir excludes --clone-dir and --direct\n"); return 2; }
        is_cow = 1;
    } else
    if (direct ? clone_dir != NULL : !clone_dir) { fprintf(stderr, "ui_runner_vm_clone: give exactly one of --clone-dir (a verified copy), --cow-clone-dir (a copy-on-write clone) or --direct (the restored original pair)\n"); return 2; }
    if (!shm_path || !rom || !ecid_dir || seconds < 0 || stop_wait_ms < 0 || stop_wait_ms > 600000) {
        fprintf(stderr, "ui_runner_vm_clone: --shm --rom --clone-dir --ecid-dir are required and the numbers must be sensible\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (g_sh_on) {   /* the options may come in any order: the interval and the count are applied once all are read */
        char sd[900]; snprintf(sd, sizeof sd, "%s", g_sh.dir);
        if (hv_sh_init(&g_sh, sd, sh_ms ? sh_ms : HV_SH_DEFAULT_INTERVAL_MS, sh_max ? sh_max : HV_SH_DEFAULT_MAX_FILES, 0) != 0 || hv_sh_mkdir(&g_sh) != 0) { printf("ui_runner_vm_clone SCREEN-HISTORY OFF: the folder '%s' cannot be used (errno=%d)\n", sd, errno); g_sh_on = 0; }
        else printf("ui_runner_vm_clone SCREEN-HISTORY: ON, folder %s, a 480x270 PNG when the picture changed, at most every %u ms, at most %u files / %llu bytes (diagnostic; reads the shared picture only)\n", sd, g_sh.interval_ms, g_sh.max_files, (unsigned long long)g_sh.max_bytes);
        fflush(stdout);
    }
    if (g_fc_on) {
        if (hv_fc_mkdir(&g_fc) != 0) { printf("ui_runner_vm_clone FRAME-CAPTURE OFF: the folder '%s' cannot be used (errno=%d)\n", g_fc.dir, errno); g_fc_on = 0; }
        else printf("ui_runner_vm_clone FRAME-CAPTURE: ON, folder %s, stages C (PVG surface raw + BGRA8), D (shared frame), boot_args framebuffer; A and B come from libapplegfx-vulkan and are marked not collected; at most %u sets (%u automatic) / %llu bytes; triggers: first PVG output, path/resolution change, large content change, stdin word \"capture\" (diagnostic; default OFF)\n", g_fc.dir, HV_FC_MAX_SETS, HV_FC_AUTO_SETS, (unsigned long long)HV_FC_MAX_BYTES);
        fflush(stdout);
    }
    if (frame_auto_ms) printf("ui_runner_vm_clone FRAME-AUTO: ON, %ld ms (--frame-file-auto-ms): g7_frame.bin is written by the runner when the picture changed, not only on a \"frame\" request\n", frame_auto_ms);
    install_crash_reports();

    char names[512], left[512];
    int scrubbed = hv_runner_scrub_env(names, sizeof names, left, sizeof left);
    if (scrubbed < 0) {
        fprintf(stderr, "ui_runner_vm_clone: the environment is not clean, HV_* variable(s) left: %s\n", left[0] ? left : "(unknown)");
        printf("ui_runner_vm_clone RESULT: FAILED, HV_* variable(s) could not be removed: %s\n", left[0] ? left : "(unknown)");
        return 1;
    }

    char cwhy[200] = "";
    uint64_t ecid = hv_clone_read_ecid(ecid_dir);
    /* checked AND opened in one step: the machine below is given /proc/self/fd paths of the very files that passed, so a swap after this point changes nothing */
    if (is_cow) {
        if (hv_cowclone_open(cow_dir, ecid_dir, ecid, &cc, cwhy, sizeof cwhy) != 0) {
            fprintf(stderr, "ui_runner_vm_clone: the copy-on-write clone was refused: %s\n", cwhy);
            printf("ui_runner_vm_clone RESULT: FAILED, the copy-on-write clone was refused (%s)\n", cwhy);
            return 1;
        }
        /* the rest of this binary reads the same HvClone fields: the base disk (read-only descriptor), the clone's own AUX, the clone's folder name; closing is done through cc, not cl */
        memset(&cl, 0, sizeof cl); cl.dirfd = -1; cl.disk_fd = cc.base.disk_fd; cl.aux_fd = cc.aux_fd;
        snprintf(cl.disk, sizeof cl.disk, "%s", cc.base.disk); snprintf(cl.aux, sizeof cl.aux, "%s", cc.aux); snprintf(cl.real, sizeof cl.real, "%s", cc.real);
    } else
    if ((direct ? hv_direct_open(ecid_dir, ecid, &cl, cwhy, sizeof cwhy) : hv_clone_open(clone_dir, ecid_dir, ecid, &cl, cwhy, sizeof cwhy)) != 0) {
        fprintf(stderr, "ui_runner_vm_clone: the %s was refused: %s\n", direct ? "original pair" : "clone", cwhy);
        printf("ui_runner_vm_clone RESULT: FAILED, the %s was refused (%s)\n", direct ? "original pair" : "clone", cwhy);
        return 1;
    }
    if (is_cow) printf("ui_runner_vm_clone: COPY-ON-WRITE clone %s verified (base %s verified and locked read-only, own AUX and overlay opened and locked, ECID tag equal); the base disk is never written, the guest's disk writes go to the overlay\n", cc.real, cc.base_name);
    else
    if (direct) printf("ui_runner_vm_clone: DIRECT BOOT of the original install pair in %s verified (state=done, ECID tag equal, plain single-link files opened and locked); the original disk and AUX are written by this run\n", cl.real);
    else printf("ui_runner_vm_clone: clone folder %s verified (same vm folder, ECID tag equal, marker complete, files opened and locked)\n", cl.real);
    if (g_boot_env_export) {
        /* READ-ONLY export (host/g7_bootenv.h): the descriptors of the files that passed hv_clone_open are O_RDONLY; the report goes to stdout (= the launcher's NEW run log). No machine, no shm, no guest. */
        char etag[17]; hv_clone_ecid_tag(ecid, etag);
        const char *bn = strrchr(cl.real, '/'); bn = bn ? bn + 1 : cl.real;
        printf("ui_runner_vm_clone: --boot-env-export: reading the clone's disk and AUX (both opened read-only) and printing 'g7-bootenv:' lines; no machine is created and nothing is written\n"); fflush(stdout);
        G7BeIn bin = {.out = stdout, .disk_fd = cl.disk_fd, .aux_fd = cl.aux_fd, .aux_hidden = 16384, .clone_name = bn, .rom_path = rom, .ecid = ecid, .ecid_tag = etag, .ecid_tag_ok = 1 /* hv_clone_open compared g7_state.txt and clone_state.txt with this tag */};
        int xr = g7be_export(&bin);
        fflush(stdout);
        hv_clone_close(&cl);
        printf("ui_runner_vm_clone RESULT: %s\n", xr ? "FAILED, the boot environment could not be exported" : "OK, boot environment exported (no machine was started)");
        return xr ? 1 : 0;
    }
    if (g_boot_env_auto) boot_env_auto_phase("before", "", cl.disk_fd, cl.aux_fd, cl.real, rom, ecid);   /* read-only; the machine does not exist yet */
    HvVmConfig cfg;
    hv_virtio_blk_set_default_vectored(disk_vectored);
    hv_runner_make_config(&cfg, rom, cl.disk, cl.aux, (uint64_t)(ram_mb < 0 ? 0 : ram_mb), (int)cpus, (size_t)(jit_mb < 0 ? 0 : jit_mb));
    /* [this binary's whole point, reviewed and explicitly approved] hv_runner_make_config leaves these at 0/0
       (host/runner_vm_core.c is unchanged); this binary alone sets them, after every other guarantee that
       function makes (readonly storage, no network, installer=0 -- all untouched above) is already built. */
    if (is_cow) { cfg.overlay_fds_valid = 1; cfg.overlay_base_fd = cc.base.disk_fd; cfg.overlay_fd = cc.ovl_fd; cfg.overlay_lock_fd = cc.lock_fd; }   /* vm.c opens the disk as base + overlay from these, not from cfg.disk */
    cfg.readonly_storage = 0;   /* the disk and AUX are writable, and only because hv_clone_open (a verified copy) or hv_direct_open (the restored original, state=done, explicit consent in the launcher) passed above */
#ifdef HV_GUEST_NET
    hv_runner_allow_guest_net(&cfg);   /* the guest-network build only: the guest gets a user-mode NAT (NAT to the phone's connection, nothing forwarded in, no shared folder) */
    printf("ui_runner_vm_clone guest network: ON (guest-network build; user-mode NAT only)\n");
#endif
    cfg.ecid = ecid;
    cfg.seed = 0;
    /* Guest sound: hv_runner_make_config leaves no_sound=1, so hv_audio_attach (vm.c) was never called on any runner and the AAudio backend (host/audio_android.c, used by stubs_portable.c on Android)
       was unreachable. Only HV_AAUDIO=1 (the launcher's option, default off) clears it; without it nothing changes. */
    /* Physical display size told to the guest (A/B for the display scale / window placement): only HV_DISPLAY_MM="WxH" (mm, both 1..2000) sets it; unset keeps the 400 mm width and the derived height. */
    { const char *dm = getenv("HV_DISPLAY_MM"); unsigned mw = 0, mh = 0; if (dm && sscanf(dm, "%ux%u", &mw, &mh) == 2 && mw >= 1 && mw <= 2000 && mh >= 1 && mh <= 2000) { hv_pvg_lite_set_size_mm(mw, mh); printf("ui_runner_vm_clone display physical size: %ux%u mm (HV_DISPLAY_MM, experimental)\n", mw, mh); } }
    { const char *aa = getenv("HV_AAUDIO"); if (aa && !strcmp(aa, "1")) { cfg.no_sound = 0; printf("ui_runner_vm_clone guest sound: ON (HV_AAUDIO=1; AAudio on Android, the stub elsewhere)\n"); } }
    /* USB test modes (explicitly approved): 0 = none, 1 = the guest-facing virtual USB device port only, 2 = port plus hv_usb_probe_start's non-destructive enumeration -- exactly what host/ui_runner_vm.c
       sets for its normal boot. installer stays 0 in every mode; this is not host USB and not the restore (usbmuxd/idevicerestore) path. */
    if (usb_mode == 4) {
        /* Mode E (explicitly approved for ONE clone): refused unless the verified clone folder is named exactly clone-001. */
        const char *bn = strrchr(cl.real, '/'); bn = bn ? bn + 1 : cl.real;
        if (strcmp(bn, "clone-001") != 0) {
            fprintf(stderr, "ui_runner_vm_clone: usb mode 4 is approved for clone-001 only\n");
            printf("ui_runner_vm_clone RESULT: FAILED, usb mode 4 is approved for clone-001 only; not started\n");
            return 2;
        }
    }
    cfg.usb_on_normal_boot = usb_mode >= 1;
    cfg.usb_probe_on_normal_boot = usb_mode >= 2;
    /* Mode 3 = mode 2 plus a read-only "getenv" of five recovery variables (host/usb_host.c); no setenv/saveenv/reboot exists anywhere in that path. */
    hv_usb_probe_enable_getenv(usb_mode >= 3);
    /* Mode 4 = mode 3 plus the fixed auto-boot sequence (host/usb_host.c autoboot_fix); the only write this binary can make to the recovery environment. */
    hv_usb_probe_enable_autoboot_fix(usb_mode >= 4);
    /* Diagnostic, default OFF: the display test pattern (devices/pvg_lite.c) is switched on only if the plain file <ecid-dir>/pvg_test_pattern starts with '1' (read-only check; this
       runner scrubs every HV_* variable and takes no new option, so a marker file is the switch). Nothing is written by this runner. */
    {
        char marker[PATH_MAX + 32];
        snprintf(marker, sizeof marker, "%s/pvg_test_pattern", ecid_dir);
        int tp = 0;
        FILE *mf = fopen(marker, "r");   /* ON only if the file exists and its first byte is '1' */
        if (mf) { int c = fgetc(mf); tp = (c == '1'); fclose(mf); }
        hv_pvg_lite_set_test_pattern(tp);
        printf("ui_runner_vm_clone display test pattern: %s\n", tp ? "ON (marker file pvg_test_pattern says 1; the guest's swapped surface is overwritten by a diagnostic picture)" : "off");
    }
    /* D9: this (Android) runner keeps the stricter ring-command length check (a length that is not a multiple of 4 is dropped); the device default for macOS/iOS/Linux is the origin/main behaviour. */
    hv_pvg_lite_set_strict_len4(1);
    if (g_mode_w && g_mode_h) { hv_pvg_lite_set_mode(g_mode_w, g_mode_h); printf("ui_runner_vm_clone display mode: %ux%u (experimental --mode; announced to the guest before it starts, the guest's own choice is not visible here)\n", g_mode_w, g_mode_h); }
    /* Display-events experiment (default OFF). The scrub above removes every HV_* variable, including HV_PVG_DISPLAY_EVENTS, so that name can never reach the device from here
       (the 2026-11-26 21:36 run showed "1 HV_* variable(s) removed: HV_PVG_DISPLAY_EVENTS" and the device stayed off). The app passes a name outside HV_*; it is read AFTER the scrub
       and handed to the device directly. The scrub itself is unchanged. */
    {
        const char *rq = getenv("G7_PVG_DISPLAY_EVENTS");
        int want = rq && *rq && *rq != '0';
        hv_pvg_lite_set_display_events(want);
        int got = hv_pvg_lite_display_events_applied();
        printf("ui_runner_vm_clone display events: requested=%d applied=%d%s\n", want, got, want == got ? "" : "  WARNING: request and applied value differ");
    }
    char why[160], line[400];
    if (clone_boot_config_ok(&cfg, ecid, 1, why, sizeof why) != 0) {
        fprintf(stderr, "ui_runner_vm_clone: the settings were refused: %s\n", why);
        printf("ui_runner_vm_clone RESULT: FAILED, settings refused (%s)\n", why);
        return 1;
    }

#ifdef HV_WITH_TURNIP
    /* TURNIP VARIANT ONLY (tools/lagfx-clone-build.sh with TURNIP=1; the normal runners never contain this): route every Vulkan call to the Mesa Turnip driver BEFORE the machine
       or the GPU device exists. No fallback to the system driver: if Turnip cannot be loaded the runner stops here and says why, so a Turnip test is never silently a Qualcomm test. */
    {
        char twhy[200] = "";
        const char *tdrv = getenv("G7_TURNIP_DRIVER");   /* set by the app from the start dialog (not an HV_* name); validated against a fixed list inside hv_turnip_init */
        printf("ui_runner_vm_clone: Turnip driver requested: %s\n", tdrv && *tdrv ? tdrv : "(default)");
        int tr = hv_turnip_init(tdrv, twhy, sizeof twhy);
        if (tr != 0) {
            fprintf(stderr, "ui_runner_vm_clone: Turnip could not be loaded: %s\n", twhy);
            printf("ui_runner_vm_clone RESULT: FAILED, TURNIP INIT FAILED (%d): %s; the machine was not started and the system driver was NOT used\n", tr, twhy);
            return 3;
        }
        int pr = hv_turnip_probe();
        printf("ui_runner_vm_clone: Turnip driver active (probe %s)\n", pr == 0 ? "ok" : "FAILED");
        if (pr != 0) { printf("ui_runner_vm_clone RESULT: FAILED, TURNIP PROBE FAILED (%d); the machine was not started\n", pr); return 3; }
    }
#endif
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    { const char *sl = strrchr(shm_path, '/'); size_t dl = sl ? (size_t)(sl - shm_path) : 0; if (sl && dl && dl < sizeof g_frame_dir) { memcpy(g_frame_dir, shm_path, dl); g_frame_dir[dl] = 0; } else if (!sl) strcpy(g_frame_dir, "."); }
    if (hv_shm_create(shm_path, &g_shm) != 0) { fprintf(stderr, "ui_runner_vm_clone: cannot make the shared file: %s\n", strerror(errno)); return 2; }
    g_run = hv_runner_create(&REAL_API, g_shm);
    if (!g_run) { fprintf(stderr, "ui_runner_vm_clone: out of memory\n"); hv_shm_set_state(g_shm, HV_SHM_STOPPED); return 2; }

    printf("ui_runner_vm_clone: started pid %d, verified-clone virtual machine mode (normal boot, writable clone, nonzero machine identity)\n", (int)getpid());
    hv_runner_config_line(&cfg, line, sizeof line);
    printf("ui_runner_vm_clone config (the structure passed to hv_vm_create): %s\n", line);
    printf("ui_runner_vm_clone usb mode %ld (%s): usb_on_normal_boot=%d usb_probe_on_normal_boot=%d installer=%d\n", usb_mode, usb_mode == 0 ? "A none" : usb_mode == 1 ? "B port only" : usb_mode == 2 ? "C port+enumeration" : usb_mode == 3 ? "D port+enumeration+getenv(read-only)" : "E clone-001 only: getenv + fixed setenv auto-boot true + saveenv",
           cfg.usb_on_normal_boot, cfg.usb_probe_on_normal_boot, cfg.installer);
    printf("ui_runner_vm_clone env: %d HV_* variable(s) removed%s%s\n", scrubbed, scrubbed ? ": " : "", scrubbed ? names : "");
    hv_idl_configure();   /* INSTR-001: G7_DIAG_WFI / G7_DIAG_PCHIST / G7_DIAG_VMCLK (not HV_* names, so the scrub above leaves them); each "0" = off, default ON. Before the machine starts. */
    { const char *ce = getenv("G7_DIAG_CURSORFB"); printf("g7-diag-knobs: wfi=%d pchist=%d vmclk=%d cursorfb=%d (INSTR-001 read-only diagnostics; env G7_DIAG_WFI / G7_DIAG_PCHIST / G7_DIAG_VMCLK / G7_DIAG_CURSORFB, \"0\" = off; clock of every mono_ms = CLOCK_MONOTONIC) mono_ms=%llu\n",
             hv_idl_wfi_on, hv_idl_pc_on, hv_idl_vmclk_on, !(ce && ce[0] == '0' && !ce[1]), (unsigned long long)hv_idl_mono_ms()); }
    fflush(stdout);

    printf("g7-process: runner_pid=%ld\n", (long)getpid());
    hv_stage_hook = stage_cb;   /* from here the start-up stages report their memory */
    char err[256] = "";
    double t0 = now();
    cursor_wake_fd = hv_vm_cursor_wake_open();   /* before the machine: the doorbell listener reads the fd */
    hv_xhci_set_force_intr0(g_xhci_intr0);   /* process defaults, copied into the controller hv_vm_create makes (this run's own; counters start at 0) */
    hv_xhci_set_tablet(g_usb_tablet);
    printf("input: requested xhci force-interrupter-0 %s (--xhci-intr-zero, default OFF), usb-tablet %s (--usb-tablet, default OFF)\n", g_xhci_intr0 ? "ON" : "OFF", g_usb_tablet ? "ON" : "OFF");
    hv_vm_set_pvg_surface_fallback(1);   /* D16: these Android runners have no GPU frame; the other platforms keep the boot_args-only fallback */
    if (hv_vm_create(&cfg, err, sizeof err) != 0) {
        printf("ui_runner_vm_clone RESULT: FAILED, the machine could not be made: %s\n", err);
        hv_shm_set_state(g_shm, HV_SHM_STOPPED);
        return 1;
    }
    /* HV_* experiment knobs requested by the app. The scrub above removes every HV_* variable (the 2026-12-22 15:25 run showed "1 HV_* variable(s) removed: HV_TLBI_SYNC_SINGLE" and the
       switch never reached the machine), so the app passes names outside HV_* (G7_TLBI_SYNC_SINGLE, G7_JIT_RELEASE). They are read AFTER the scrub and set on the knob table directly, before
       the vCPUs start; what is actually applied is printed (g7-hv-knobs) and the TLBI counter is printed every 10 s while the knob is on (g7-tlbi-sync). The scrub itself is unchanged. */
    {
        const char *rt = getenv("G7_TLBI_SYNC_SINGLE"), *rj = getenv("G7_JIT_RELEASE");
        int wt = rt && *rt && *rt != '0', wj = rj && *rj && *rj != '0';
        hv_knob[HV_K_TLBISYNC] = wt; hv_knob[HV_K_JITREL] = wj;
        printf("g7-hv-knobs: tlbi_sync_single requested=%d applied=%d; jit_release requested=%d applied=%d%s\n", wt, hv_knob[HV_K_TLBISYNC] != 0, wj, hv_knob[HV_K_JITREL] != 0,
               (wt == (hv_knob[HV_K_TLBISYNC] != 0) && wj == (hv_knob[HV_K_JITREL] != 0)) ? "" : "  WARNING: request and applied value differ");
    }
    hv_vm_machine()->stats_interval = 10;   /* engine's own periodic "stats" lines (stderr: WFI idle %, how long the CPU thread ran, blocks chained, retranslation, JIT use); hv_vm_create clears it, so it is set here, before the vCPUs start */
    /* guest serial console -> "g7-serial:" lines with the run clock (host/g7_serial.h; read-only toward the guest, it only formats what the guest transmits; G7_SERIAL_LOG=0 keeps the old raw output) */
    {
        const char *sl = getenv("G7_SERIAL_LOG");
        HvVmapple *sb = hv_vm_board();
        if (sb && sb->uart && !(sl && sl[0] == '0')) { g7serial_init(&g_ser, stdout, g7serial_clock, NULL); sb->uart->output = g7serial_byte; sb->uart->output_opaque = &g_ser; g_ser_on = 1; }
        printf("g7-serial: guest serial console log %s (G7_SERIAL_LOG=0 turns it off); the guest prints on it only if the boot-args ask for it (e.g. serial=3)\n", g_ser_on ? "ON" : "OFF");
    }
    HvVmapple *bd = hv_vm_board();
    int usb_present = bd && bd->vusb ? 1 : 0;
    printf("ui_runner_vm_clone: machine created in %.0f ms; usb device port present: %d (want %d for usb mode %ld)\n", (now() - t0) * 1e3, usb_present, cfg.usb_on_normal_boot, usb_mode);
    if (bd && bd->usb) {   /* what the controller actually got (read back from the device, not from the flags) */
        HvXhci *ux = bd->usb;
        printf("input: effective xhci force-interrupter-0 %s, root ports %d (MaxPorts as the guest reads it), usb-tablet %s | keyboard: xHCI HID on port 1 | pointer fed to: %s%s\n", ux->force_intr0 ? "ON" : "OFF", ux->nports,
               hv_xhci_tablet_present(ux) ? "present on port 2" : "absent", hv_xhci_tablet_present(ux) ? "the USB tablet once the guest has configured it (absolute reports; until then the virtio-input mouse, relative, is fed)" : "the virtio-input mouse (relative, as before)",
               ux->force_intr0 != (g_xhci_intr0 != 0) || hv_xhci_tablet_present(ux) != (g_usb_tablet != 0) ? " | MISMATCH between the flags and the controller" : "");
        fflush(stdout);
    }
    disk_counters_line("at process start (per-process counters begin at 0; file size/mtime are what the previous process left)");
    if (!bd || usb_present != cfg.usb_on_normal_boot) {
        printf("ui_runner_vm_clone RESULT: FAILED, usb device port present=%d, expected %d for usb mode %ld; not started\n", usb_present, cfg.usb_on_normal_boot, usb_mode);
        hv_shm_set_state(g_shm, HV_SHM_STOPPED);
        return 1;
    }

    /* NVRAM diagnostics (host/g7_nvram.h). The guest's NVRAM lives inside the aux image, so there is no NVRAM device to hook: the observer below looks at the aux disk's reads, writes and flushes (read-only,
       never changes a request) and prints at most 200 "g7-nvram:" lines plus one summary at stop. Default ON (light); G7_NVRAM_LOG=0 turns it off. The opt-in pre-seed (default OFF) runs BEFORE the
       observer is installed and BEFORE the machine starts; it writes only when a valid v3 store is found in the aux image, and only to the clone's own aux disk (the same writable file the guest uses).
       Requested by G7_NVRAM_PRESEED or HENGE_NVRAM_PRESEED (neither is an HV_* name, so the scrub does not touch them) or by the marker file <ecid-dir>/nvram_preseed (the boot dialog's checkbox writes it). */
    {
        const char *lg = getenv("G7_NVRAM_LOG");
        g7nv_init(&g_nv, stdout, !(lg && lg[0] == '0'));
        g_nv.capture = g_nvram_capture;
        printf("g7-nvram: chrp capture %s (variable name + length only, %d lines max, read-only; --nvram-capture, default OFF)\n", g_nv.capture ? "ON" : "OFF", G7NV_CAP_LINES);
        char ftxt[512] = "", spec[512] = "", mp[PATH_MAX + 32];
        int have_file = 0, marker_bad = 0; char mwhy[300] = "";
        snprintf(mp, sizeof mp, "%s/nvram_preseed", ecid_dir);
        /* integ7b T4: the marker is read whole or not at all (unreadable, longer than the buffer, NUL / non-printable bytes: refused with the reason, nothing written); absent = off */
        { int mr = g7nv_read_marker(mp, ftxt, sizeof ftxt, mwhy, sizeof mwhy); if (mr == 1) have_file = 1; else if (mr < 0) { marker_bad = 1; ftxt[0] = 0; printf("g7-nvram: preseed marker REFUSED: %s; nothing written from it\n", mwhy); } }
        const char *src = g7nv_spec_source(getenv("G7_NVRAM_PRESEED"), getenv("HENGE_NVRAM_PRESEED"), have_file ? ftxt : NULL, spec, sizeof spec);
        G7NvSeed items[G7NV_SEED_MAX]; char perr[96] = ""; int ni = src ? g7nv_parse_spec(spec, items, G7NV_SEED_MAX, perr, sizeof perr) : 0;
        printf("g7-nvram: log %s (cap %d lines + 1 summary; default ON, G7_NVRAM_LOG=0 turns it off) | preseed %s\n", g_nv.on ? "ON" : "OFF", G7NV_LINE_CAP,
               marker_bad && !src ? "REFUSED (marker file unusable, nothing written)" : !src ? "OFF (default, nothing requested)" : ni < 0 ? "REFUSED (bad request, nothing written)" : ni == 0 ? "OFF (request says off)" : "REQUESTED");
        if (src && ni < 0) printf("g7-nvram: preseed request from %s refused: %s\n", src, perr);
        if (src && ni > 0) {
            printf("g7-nvram: preseed requested via %s: %d item(s):", src, ni);
            for (int q = 0; q < ni; q++) printf(" %s=<%zu bytes>", items[q].name, items[q].vlen);   /* names and sizes only; the values are in the result lines */
            printf("\n"); fflush(stdout);
            HvDisk *ad = hv_vm_aux_disk();
            if (!ad || ad->readonly) printf("g7-nvram: preseed skipped: the aux disk is not writable here; nothing written\n");
            else {
                G7NvGuard gd = {.target_ok = 1 /* hv_clone_open verified this clone above; the aux disk is its own file */, .clone_real = cl.real};
                G7NvGuardResult gr = g7nv_preseed_guarded(ad, items, ni, stdout, &gd);
                if (gr.possibly_modified) {   /* fail closed: a half-changed aux is never booted */
                    fflush(stdout);
                    printf("ui_runner_vm_clone RESULT: FAILED, the NVRAM pre-seed failed and the aux image may be modified; restore from %s; not started\n", gr.backup);
                    hv_shm_set_state(g_shm, HV_SHM_STOPPED);
                    return 1;
                }
            }
        }
        fflush(stdout);
        if ((g_nv.on || g_nv.capture) && hv_vm_aux_disk()) hv_disk_set_trace(hv_vm_aux_disk(), g7nv_trace, &g_nv);
    }

    hv_vm_start(1, on_exit_cb);
    if (hv_vm_start_failed()) {   /* a vCPU thread could not be created: the machine is not whole, do not report it as running */
        printf("ui_runner_vm_clone RESULT: FAILED, the machine could not start all its threads; not running\n");
        hv_vm_stop();
        double tw = now(); while (!atomic_load(&g_exited) && (now() - tw) * 1000 < (double)stop_wait_ms) usleep(2000);
        if (atomic_load(&g_exited)) (void)hv_vm_flush_disks_checked();
        hv_shm_set_state(g_shm, HV_SHM_STOPPED);
        return 1;
    }
    hv_runner_set_ready(g_run, 1);
    { HvInputSink isk = {hv_vm_key, hv_vm_mouse_move, hv_vm_mouse_button, hv_vm_mouse_wheel, hv_vm_mouse_hwheel, g_usb_tablet ? hv_vm_mouse_abs : NULL}; hv_inject_init(&g_inj, &isk, inj_log, NULL); g_inj_on = 1;
      hv_inject_set_abs_pending(&g_inj, inj_tablet_pending, NULL);
      hv_inject_set_key_delivery(&g_inj, inj_key_queued, inj_key_delivered, inj_key_cancel, NULL);
      hv_inject_set_reset_gen(&g_inj, inj_reset_gen, NULL);
      hv_inject_set_paths(&g_inj, bd && bd->usb, "no virtual xhci HID keyboard device (board.usb is NULL)", bd && bd->mouse, "no virtual mouse device (board.mouse is NULL)"); }
    /* Android runner only: while the guest has not taken the mouse events (no buffer posted yet, or it is slow), merge the pending motion groups and never drop a button/SYN edge on overflow
       (devices/virtio_input.h). Device default stays OFF for macOS/iOS/Linux. */
    if (bd && bd->mouse) hv_virtio_input_set_coalesce(bd->mouse, 1);
    hv_shm_set_state(g_shm, HV_SHM_RUNNING);

    const char *why_stop = "quit", *stop_kind = "requested-quit";
    char reason_txt[700];   /* outlives the loop: why_stop may point at it after the break */
    double tstart = now(), next_frame = 0, next_mem = 0; unsigned nmem = 0;
    if (hv_idl_vmclk_on) printf("g7-clock-loop: t=0s of the g7-mem / g7-diag* / g7-jit / wd / g7-wfi / g7-pc-hist / g7-vtime lines is t_ms=%llu (runner start = 0) mono_ms=%llu (CLOCK_MONOTONIC)\n", (unsigned long long)boot_ms(), (unsigned long long)hv_idl_mono_ms());   /* INSTR-001: maps the 10 s lines' t= onto the other clocks */
    if (perf_dir) {   /* a folder that cannot be made only switches the statistics off: the run itself goes on as before */
        struct timespec rt; clock_gettime(CLOCK_REALTIME, &rt);
        if (g7perf_open(&g_perf, perf_dir, (uint64_t)(tstart * 1000.0), (uint64_t)rt.tv_sec * 1000 + (uint64_t)rt.tv_nsec / 1000000) == 0) printf("g7-perf: on, files g7_perf.csv and g7_perf_summary.json in the --perf-dir folder every 10 s and at stop (counters / measured values only; empty = not available)\n");
        else printf("g7-perf: OFF, the --perf-dir folder could not be prepared (errno %d); the run continues without these files\n", errno);
        fflush(stdout);
    }
    HvG7DPrev diag_prev; hv_g7d_prev_init(&diag_prev);
    double next_fine = 0; uint64_t fine_prev_maj = HV_G7M_UNKNOWN;   /* INSTR-002 / P1: g7-mem-1s lines, once a second for the first 30 s of the loop */
    {   /* INSTR-002 / P2: tell the per-mapping memory line which address ranges are guest RAM and the JIT cache (labels only; nothing is read from them) */
        HvMachine *rm = hv_vm_machine();
        hv_g7m_roles_clear();
        if (rm && rm->main_ram && rm->main_ram->host) hv_g7m_role_add(rm->main_ram->host, rm->main_ram->size, "guest_ram");
        if (rm && rm->jit.base) {
            uint64_t jb = (uint64_t)rm->jit.capacity * sizeof(uint32_t);
            if (rm->jit.rw_diff) { hv_g7m_role_add(rm->jit.base, jb, "jit_rx"); hv_g7m_role_add((const char *)rm->jit.base + rm->jit.rw_diff, jb, "jit_rw"); }
            else hv_g7m_role_add(rm->jit.base, jb, "jit_rwx");
        }
    }
    char inl[256]; size_t ll = 0; long ignored = 0;
    for (;;) {
        if (atomic_load(&g_sig)) { why_stop = "signal"; stop_kind = "signal"; break; }
        if (hv_shm_app_closed(g_shm)) { why_stop = "app closed"; stop_kind = "app-closed"; break; }
        if (atomic_load(&g_exited)) {
            int er = atomic_load(&g_exit_reason);
            uint32_t pfn = 0, pcpu = 0; uint64_t ppc = 0, plr = 0;
            /* Same read-only accessors host/ui_runner_vm.c uses: a PSCI SYSTEM_OFF/SYSTEM_RESET halt says which call, which cpu, pc and lr, and the raw stack words
               (nothing is interpreted here). Without a PSCI record the line stays as before. */
            if (hv_vm_psci_halt_info(&pfn, &pcpu, &ppc, &plr)) {
                int rn = snprintf(reason_txt, sizeof reason_txt, "the machine stopped itself, reason %d (%s), psci %s (fn=%#x) by cpu%u at pc=%#llx lr=%#llx",
                                  er, hv_vm_reason_name(er), pfn == 0x84000008 ? "SYSTEM_OFF" : "SYSTEM_RESET", pfn, pcpu, (unsigned long long)ppc, (unsigned long long)plr);
                uint64_t psp = 0, px26 = 0, pstack[HV_PSCI_HALT_STACK_WORDS]; int pn = 0;
                if (rn > 0 && (size_t)rn < sizeof reason_txt && hv_vm_psci_halt_stack(&psp, &px26, pstack, &pn)) {
                    char words[HV_PSCI_HALT_STACK_WORDS * 17 + 1] = ""; size_t wo = 0;
                    for (int i = 0; i < pn && wo + 18 < sizeof words; i++)
                        wo += (size_t)snprintf(words + wo, sizeof words - wo, "%s%016llx", i ? "," : "", (unsigned long long)pstack[i]);
                    snprintf(reason_txt + rn, sizeof reason_txt - (size_t)rn, " sp=%#llx x26=%#llx stack(sp+0..sp+%#x)=%s", (unsigned long long)psp, (unsigned long long)px26, pn * 8, words);
                }
            } else
                snprintf(reason_txt, sizeof reason_txt, "the machine stopped itself, reason %d (%s) [no PSCI record: stop address or other]", er, hv_vm_reason_name(er));
            why_stop = reason_txt; stop_kind = "guest-initiated"; break;
        }
        if (seconds && now() - tstart >= (double)seconds) { why_stop = "time limit"; stop_kind = "time-limit"; break; }
        /* fd 0 is the app's command line; the second fd (when the pipe could be made) is the pointer-moved doorbell: the loop wakes at once and the pump below asks for the pointer. */
        struct pollfd pf[2] = {{0, POLLIN, 0}, {cursor_wake_fd, POLLIN, 0}};
        struct pollfd p;
        int poll_ms = 10;   /* wake for the next picture publication, not only on the 10 ms grid: with a 33 ms interval a fixed 10 ms wait publishes every ~40 ms */
        { double due = (next_frame - now()) * 1000.0; if (due < 10.0) poll_ms = due <= 1.0 ? 1 : (int)(due + 0.999); }
        int r = poll(pf, cursor_wake_fd >= 0 ? 2 : 1, poll_ms);
        p = pf[0];
        if (r < 0 && errno != EINTR) { why_stop = "input error"; stop_kind = "input-error"; break; }
        if (r > 0 && cursor_wake_fd >= 0 && (pf[1].revents & POLLIN)) { hv_vm_cursor_wake_drain(); cursor_wake_loops++; r = (p.revents & (POLLIN | POLLHUP | POLLERR)) ? r : 0; }   /* the pointer is asked for at work: just below, before anything else */
        if (r > 0 && (p.revents & (POLLIN | POLLHUP | POLLERR))) {
            char c;
            ssize_t n = read(0, &c, 1);
            if (n == 0) { why_stop = "input closed"; stop_kind = "input-closed"; break; }
            if (n < 0) { if (errno == EINTR || errno == EAGAIN) goto work; why_stop = "input error"; stop_kind = "input-error"; break; }
            if (c == '\n') {
                inl[ll] = 0; ll = 0;
                if (!strcmp(inl, "quit")) { why_stop = "quit"; break; }
                else if (!strcmp(inl, "status")) status_line("status");
                else if (!strcmp(inl, "frame")) frame_line();
                else if (!strcmp(inl, "capture")) { if (g_fc_on) { g_fc.manual_pending = 1; printf("ui_runner_vm_clone FRAME-CAPTURE manual request accepted (taken at the next 250 ms look)\n"); } else printf("ui_runner_vm_clone FRAME-CAPTURE manual request ignored: --frame-capture-dir was not given for this run\n"); fflush(stdout); }
                else if (!strncmp(inl, "inject ", 7)) {
                    char im[120] = "";
                    int ir = g_inj_on ? hv_inject_command(&g_inj, inl + 7, (int64_t)(now() * 1000), im, sizeof im) : -1;
                    if (ir == 0) hv_lat_input(&g_lat, now());
                    if (!g_input_line_done) { g_input_line_done = 1; input_path_line(); }
                    /* REJECTED = the device the command needs does not exist: nothing was queued or sent, no counter moved. "queued" = accepted by the injector only; it says nothing about the guest. */
                    printf("ui_runner_vm_clone INJECT-CMD: '%s' -> %s%s%s", inl + 7, ir == 0 ? "queued (accepted by the injector; guest delivery is reported by the INJECT lines)" : ir == -2 ? "REJECTED" : "refused", im[0] || !g_inj_on ? ": " : "", g_inj_on ? im : "machine not running"); stamp_tail(); fflush(stdout);
                }
                else ignored++;
            } else if (ll + 1 < sizeof inl) inl[ll++] = c;
        }
    work:
        if (g_inj_on) { int sw_ = 0, sh_ = 0; if (hv_vm_pointer_space(&sw_, &sh_) == 0) hv_inject_set_guest_space(&g_inj, sw_, sh_); }
        if (g_inj_on) { int ix = 0, iy = 0, ik = hv_vm_pointer(&ix, &iy) == 0; hv_inject_tick(&g_inj, ik, ix, iy, (int64_t)(now() * 1000)); }
        hv_runner_pump_cmds(g_run);
        hv_runner_pump_pointer(g_run);
        double t = now();
        if (t >= next_frame) { double iv = (double)shm_frame_ms / 1000.0; int pf = hv_runner_pump_frame(g_run); if (pf == HV_DISP_NEW) { char ll[360]; if (hv_lat_frame(&g_lat, now(), (unsigned)shm_frame_ms, ll, sizeof ll) && g_lat_lines++ < 40) fputs(ll, stdout); } next_frame += iv; if (next_frame < t) next_frame = t + iv; }   /* fixed rhythm (no drift); after a long stall it restarts from now instead of firing a burst */
        if (frame_auto_ms) frame_auto_look((uint64_t)(t * 1000.0));
        if (g_sh_on) screen_history_look();
        black_watch_look();
        if (g_fc_on) frame_capture_look();
        hv_shm_heartbeat(g_shm);
        if (t - tstart < 30.0 && t >= next_fine) {   /* P1: finer memory timeline while the guest RAM is first touched; two procfs reads and one getrusage per second, for 30 s */
            struct rusage fru; uint64_t fmaj = getrusage(RUSAGE_SELF, &fru) == 0 ? (uint64_t)fru.ru_majflt : HV_G7M_UNKNOWN;
            HvG7Mem fm1; hv_g7m_sample(&fm1); char fl[HV_G7M_FINE_MAX]; hv_g7m_fine_line(fl, sizeof fl, (uint64_t)(t - tstart), &fm1, fmaj, fine_prev_maj); hv_idl_put_stamped(fl, stdout); fflush(stdout);
            fine_prev_maj = fmaj; next_fine = t + 1.0;
        }
        if (t >= next_mem) {   /* one memory line every 10 s (read-only procfs), the slower PSS on the first and every 10th */
            HvG7Mem m; hv_g7m_sample(&m); char ml[HV_G7M_LINE_MAX]; hv_g7m_line(ml, sizeof ml, (uint64_t)(t - tstart), &m); hv_idl_put_stamped(ml, stdout);
            if (nmem % 3 == 2) { static char mm[1400]; if (hv_g7m_maps_sample(mm, sizeof mm, (uint64_t)(t - tstart))) hv_idl_put_stamped(mm, stdout); }   /* read-only: where the process's memory sits, per mapping (guest RAM / JIT / shared / GPU), every 30 s */
            if (nmem == 0 || nmem % 10 == 9) { char pl[100]; hv_g7m_pss_line(pl, sizeof pl, (uint64_t)(t - tstart), hv_g7m_pss_kb()); hv_idl_put_stamped(pl, stdout); }
            char d1[900], d2[1800], d3[2400]; hv_g7d_sample_all(&diag_prev, (uint64_t)(t - tstart), d1, sizeof d1, d2, sizeof d2, d3, sizeof d3); hv_idl_put_stamped(d1, stdout); hv_idl_put_stamped(d2, stdout); hv_idl_put_stamped(d3, stdout);   /* read-only: vmstat, PSI, swaps, one line per thread, and (P4) the six threads with the most major faults with user/system CPU and block-I/O wait apart */
            {   /* INSTR-001, read-only (core/idlediag.h): what each guest vCPU is waiting for in WFI (g7-wfi), where it runs (g7-pc-hist), guest virtual time vs host time (g7-vtime); every line carries mono_ms */
                static char il[HV_IDL_LINE_MAX]; int nc = hv_vm_machine()->ncpus; uint64_t ts_ = (uint64_t)(t - tstart), mn_ = hv_idl_mono_ns();
                size_t iln = hv_idl_wfi_report(il, sizeof il, ts_, mn_ / 1000000ull, nc); if (iln) fputs(il, stdout);
                iln = hv_idl_pc_report(il, sizeof il, ts_, mn_ / 1000000ull, nc); if (iln) fputs(il, stdout);
                if (hv_knob[HV_K_TLBISYNC]) printf("g7-tlbi-sync: t=%llus knob=1 single_page_tlbi_posted_and_waited=%llu\n", (unsigned long long)ts_ / 1000ull, (unsigned long long)__atomic_load_n(&hv_vm_machine()->stats.tlbi_sync_single, __ATOMIC_RELAXED));
                if (hv_idl_vmclk_on && hv_vm_machine()->cpus[0]) { iln = hv_idl_vtime_line(il, sizeof il, ts_, mn_, hv_counter(), hv_vm_machine()->cpus[0]->cntvoff); if (iln) fputs(il, stdout); }
            }
            {   /* read-only wait-site timing (core/waitdiag.h): why a stalled boot stalled. wd: one line per wait site, wd-cpu: one per vCPU (last pc / exit reason / which wait it is in), gfx-ch: the gfx channels' ring pointers */
                static char wd[6000], gl[3200];
                size_t wl = hv_wd_report(wd, sizeof wd, (uint64_t)(t - tstart), hv_vm_machine()); if (wl) fputs(wd, stdout);
                size_t gn = hv_vm_gfx_diag(gl, sizeof gl); if (gn) fputs(gl, stdout);
                static char lk[1400]; if (hv_lk_format(lk, sizeof lk, (uint64_t)(t - tstart))) fputs(lk, stdout);   /* g7-lock: device-lock hold/wait per holder class (core/hv_lockstat.h), cumulative */
            }
            {   /* g7-jit (research/g7-hjit2): the JIT region size and the whole-flush counters of this 10 s window next to the process's rss/swap/major faults, so a JIT-size A/B reads from one line. Only numbers the loop already has (HvG7Mem above, the engine's counters) plus one getrusage(); no extra sampling. Format: docs/g7-analysis-notes.md. */
                static uint64_t pf = 0, pfull = 0, pdrop = 0, pmaj = 0, preq = 0; struct rusage ru; uint64_t maj = getrusage(RUSAGE_SELF, &ru) == 0 ? (uint64_t)ru.ru_majflt : 0;
                const HvStats *js = &hv_vm_machine()->stats;
                char jr[24], jw[24]; hv_g7m_mib(jr, sizeof jr, m.rss_kb); hv_g7m_mib(jw, sizeof jw, m.swap_kb);
                /* integ7: engine counters appended after the old fields (parsers of the old prefix keep working). req = all whole-flush requests, by cause: region = code region full, table = block table full, emitfail = a block that could not be emitted, pend_lookup/pend_publish = a flush was already pending when a block was looked up / about to be published, other = hv_knob_set / HV_IC_FLUSH. dup = blocks made twice (another CPU published the key first): count, MiB of code placed, seconds of emit time. ef_region/ef_det/ef_exh = emit failures: region full / cause belongs to the block / blocks given up after the flush limit. first_s / retrans_s = emit seconds of published blocks not seen / seen before (hashed bitmaps, approximate); they and dup are kept because stats_interval is set above. */
                printf("g7-jit: t=%llus jit_mb=%zu used_mb=%.0f flushes=%llu(+%llu) full=%llu(+%llu) dropped_blocks=%llu(+%llu) emit_fail=%llu table_full=%llu rss=%s swap=%s majflt=%llu(+%llu)"
                       " req=%llu(+%llu) req_region=%llu req_table=%llu req_emitfail=%llu req_pend_lookup=%llu req_pend_publish=%llu req_other=%llu req_stw=%llu"
                       " dup=%llu dup_mb=%.1f dup_s=%.2f ef_region=%llu ef_det=%llu ef_exh=%llu first_s=%.2f retrans_s=%.2f\n", (unsigned long long)(t - tstart), cfg.jit_bytes >> 20, (double)hv_vm_machine()->jit.used * 4 / (1 << 20),
                       (unsigned long long)js->block_flushes, (unsigned long long)(js->block_flushes - pf), (unsigned long long)js->flush_full, (unsigned long long)(js->flush_full - pfull), (unsigned long long)js->flushed_blocks, (unsigned long long)(js->flushed_blocks - pdrop),
                       (unsigned long long)js->flush_emit_fail, (unsigned long long)js->flush_table_full, jr, jw, (unsigned long long)maj, (unsigned long long)(maj - pmaj),
                       (unsigned long long)js->flush_requests, (unsigned long long)(js->flush_requests - preq), (unsigned long long)js->flush_code_region_full, (unsigned long long)js->flush_table_full, (unsigned long long)js->flush_emit_fail,
                       (unsigned long long)js->flush_pending_at_lookup, (unsigned long long)js->flush_pending_at_publish, (unsigned long long)js->flush_req_other, (unsigned long long)js->flush_req_during_stw,
                       (unsigned long long)js->duplicate_translation_count, (double)js->duplicate_translation_words * 4 / (1 << 20), (double)js->duplicate_translation_ticks / 24e6,
                       (unsigned long long)js->emit_fail_region, (unsigned long long)js->emit_fail_deterministic, (unsigned long long)js->emit_fail_retry_exhausted,
                       (double)js->first_translation_ticks / 24e6, (double)js->retranslation_ticks / 24e6);
                if (hv_knob[HV_K_JITREL]) printf("g7-jit-release: t=%llus enabled=1 (HV_JIT_RELEASE; dead code pages are given back at each whole flush) calls=%llu released_mb=%.0f refused=%llu\n", (unsigned long long)(t - tstart), (unsigned long long)js->jit_release_calls, (double)js->jit_release_bytes / (1 << 20), (unsigned long long)js->jit_release_fail);
                pf = js->block_flushes; preq = js->flush_requests; pfull = js->flush_full; pdrop = js->flushed_blocks; pmaj = maj;
            }
            if (g_perf.on) { HvRunnerStats prs; hv_runner_stats(g_run, &prs); g7perf_collect(&g_perf_s, &m, &prs); if (g7perf_wb_audit_write(&g_perf) < 0 && !g_perf_err_said) { g_perf_err_said = 1; printf("g7-perf: the write-back audit file could not be written (errno %d)\n", errno); }
            if (g7perf_tick(&g_perf, (uint64_t)(now() * 1000.0), &g_perf_s, 0, NULL) != 0 && !g_perf_err_said) { g_perf_err_said = 1; printf("g7-perf: a write failed (errno %d); the files may be incomplete, the run is not affected\n", errno); } }
            fflush(stdout); nmem++; next_mem = t + 10.0;
        }
    }

    hv_shm_set_state(g_shm, HV_SHM_STOPPING);
    hv_runner_set_ready(g_run, 0);
    hv_runner_close_display(g_run);
    hv_vm_save_last_frame();   /* the newest PVG surface, as a file next to the GPU dump (a worker thread writes it; nothing happens without LAGFX_ARM64_DUMP_DIR) */
    hv_vm_frames_flush();
    screen_history_final();
    black_watch_final();
    frame_capture_final();   /* the picture of the last moment, before the machine is stopped */
    if (g_inj_on) hv_inject_release_all_wait(&g_inj, HV_INJECT_RELEASE_WAIT_MS);   /* bounded (<= 200 ms) wait for the UP reports to reach the guest; abandoned and counted otherwise. */ /* keys / button the injector still holds (Tap/Hold experiment) are let go before the machine stops */
    if (!atomic_load(&g_exited)) hv_vm_stop();
    if (g_ser_on) g7serial_finish(&g_ser);
    double ts = now();
    while (!atomic_load(&g_exited) && (now() - ts) * 1000 < (double)stop_wait_ms) usleep(2000);
    int confirmed = atomic_load(&g_exited);
    /* integ7b (T1): the engine itself gave up (a block the translator can never emit) and stopped the whole VM. Whatever else ended the loop, this is what the run is reported as: a distinct stop_kind and
       outcome ("engine-fatal"), a loud line with cpu/va/pa/cause, and exit status 4 (3 stays "stop not confirmed"). The disks were flushed by the ordinary exit path (quiesce, then flush) like any stop. */
    HvVmEngineFatal efat; int engine_fatal = hv_vm_engine_fatal(&efat);
    char efat_txt[400] = "";
    if (engine_fatal) {
        snprintf(efat_txt, sizeof efat_txt, "ENGINE FATAL: cpu%u cannot translate block va=%#llx pa=%#llx flags=%#x gen=%u cause=%s (%d) after %u flush(es); the engine stopped the whole VM",
                 efat.cpu, (unsigned long long)efat.va, (unsigned long long)efat.pa, efat.flags, efat.gen, efat.cause_name, efat.rc, efat.flushes);
        printf("ui_runner_vm_clone ENGINE-FATAL: %s (loop ended by: %s)\n", efat_txt, why_stop);
        why_stop = efat_txt; stop_kind = "engine-fatal";
    }
    int flush_rc = confirmed && hv_vm_quiesced_ok() == 1 ? hv_vm_flush_disks_checked() : -2;   /* -2 also when the other threads or the disk workers did not end: the flush alone then proves nothing */   /* -2: not attempted (the machine's stop was not confirmed) */
    hv_shm_set_state(g_shm, HV_SHM_STOPPED);
    disk_counters_line(confirmed ? "at stop (after the final flush; a guest SYSTEM_RESET stop included)" : "at stop (stop NOT confirmed)");
    g7nv_summary(&g_nv);   /* one line: what the guest asked of the aux disk (where its NVRAM lives) during this run */
    status_line("final");
    if (g_perf.on) {   /* the last interval, after the final flush: the disk counters then include everything the guest asked for; "final" = 1 in both files */
        HvG7Mem fm; hv_g7m_sample(&fm); HvRunnerStats prs; hv_runner_stats(g_run, &prs); g7perf_collect(&g_perf_s, &fm, &prs);
        if (g7perf_wb_audit_write(&g_perf) < 0) printf("g7-perf: the final write-back audit file could not be written (errno %d)\n", errno);
        if (g7perf_tick(&g_perf, (uint64_t)(now() * 1000.0), &g_perf_s, 1, stop_kind) != 0) printf("g7-perf: the final write failed (errno %d)\n", errno);
        else printf("g7-perf: final row and summary written\n");
    }
    { char ls[420]; if (hv_lat_summary(&g_lat, ls, sizeof ls) > 0) fputs(ls, stdout); }
    printf("ui_runner_vm_clone RESULT: %s (%s), ignored input lines %ld\n", confirmed ? "stopped, confirmed" : "STOP NOT CONFIRMED within the wait; ending the process anyway", why_stop, ignored);
    /* Structured end result for the app (appended AFTER macos_boot=..., so the app's older pattern, which ends in ".*$", still matches). outcome says what the app may do next: only a
       confirmed guest SYSTEM_RESET is "restart"; a guest pvpanic is "guest-panic"; everything the host ended, an unconfirmed stop, or a halt without a PSCI record is not. */
    uint32_t vfn = 0, vcpu = 0; uint64_t vpc = 0, vlr = 0;
    int have_psci = hv_vm_psci_halt_info(&vfn, &vcpu, &vpc, &vlr);
    const char *psci_name = !have_psci ? "none" : vfn == 0x84000008 ? "SYSTEM_OFF" : "SYSTEM_RESET";
    int guest_end = !strcmp(stop_kind, "guest-initiated");
    int guest_panic = hv_vm_guest_panic();   /* a pvpanic came first: never a restart, whatever the stop that followed */
    const char *outcome = hv_run_outcome(confirmed, engine_fatal, guest_panic, guest_end, have_psci, vfn);
    int qok = hv_vm_quiesced_ok();
    uint64_t wcalls = 0, wrefused = 0; hv_vm_disk_write_stats(&wcalls, &wrefused);
    HvDiskStats vr, va; hv_vm_disk_stats(&vr, &va);   /* the split counters: NEW optional trailing fields of the VERDICT line, after disk_write_refused= */
    printf("ui_runner_vm_clone VERDICT: vm_stop_confirmed=%d stop_kind=%s disk_flush=%s macos_boot=not-determined outcome=%s psci=%s quiesced=%s uptime_s=%d disk_writes=%llu disk_write_refused=%llu root_writes=%llu root_write_bytes=%llu root_write_refused=%llu root_write_failed=%llu root_flush=%s root_flush_calls=%llu root_flush_failed=%llu aux_writes=%llu aux_write_bytes=%llu aux_write_refused=%llu aux_write_failed=%llu aux_flush=%s aux_flush_calls=%llu aux_flush_failed=%llu guest_panic=%d (the root_ and aux_ fields are host-side counts of the writes the guest asked for and of the sync results; they do not prove that the guest boot device or the auxiliary storage kept anything. a confirmed stop says only that the machine ended; it does not say macOS booted, and it is not a flush result; quiesced=1 means every CPU thread and the kicker were joined and the disk workers stopped before the flush)\n",
           confirmed ? 1 : 0, stop_kind, flush_rc == 0 ? "ok" : flush_rc == -2 ? "not-attempted" : "FAILED",
           outcome, psci_name, qok == 1 ? "1" : qok == 0 ? "0" : "n/a", (int)(now() - tstart), (unsigned long long)wcalls, (unsigned long long)wrefused,
           (unsigned long long)vr.write_calls, (unsigned long long)vr.write_bytes, (unsigned long long)vr.write_refused, (unsigned long long)vr.write_failed, flush_name(vr.flush_last), (unsigned long long)vr.flush_calls, (unsigned long long)vr.flush_failed,
           (unsigned long long)va.write_calls, (unsigned long long)va.write_bytes, (unsigned long long)va.write_refused, (unsigned long long)va.write_failed, flush_name(va.flush_last), (unsigned long long)va.flush_calls, (unsigned long long)va.flush_failed, guest_panic ? 1 : 0);
    fflush(stdout);
    /* Only a machine whose threads and disk workers all ended is torn down here. When quiesce failed a thread or a disk worker may still use the runner, the shared state and the clone's
       descriptors: they are left as they are and the process end (immediately below) releases them, so nothing is freed or unlocked under a live user. */
    if (g_boot_env_auto) {   /* after the stop and the final flush, before the descriptors are closed; only when every thread and disk worker ended (otherwise a read would race a writer and prove nothing) */
        const char *fl = flush_rc == 0 ? "ok" : flush_rc == -2 ? "not-attempted" : "FAILED";   /* the disks having stopped is not the same as the final flush having succeeded: the after record says which */
        if (confirmed && qok == 1) { char ex[48]; snprintf(ex, sizeof ex, " flush=%s", fl); boot_env_auto_phase("after", ex, cl.disk_fd, cl.aux_fd, cl.real, rom, ecid); }
        else printf("g7-bootenv-phase: after skipped (stop confirmed=%d quiesced=%d) flush=%s\n", confirmed, qok, fl);
        fflush(stdout);
    }
    if (confirmed && qok == 1) { hv_runner_destroy(g_run); hv_shm_close(g_shm); if (is_cow) hv_cowclone_close(&cc); else hv_clone_close(&cl); }
    return confirmed ? (engine_fatal ? 4 : 0) : 3;   /* 4: the engine stopped the VM (integ7b); 3: the stop was not confirmed */
}
