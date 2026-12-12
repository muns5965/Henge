package dev.muns.hengeprobe;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

/** The service-owned restart controller on a plain JVM: fake runs, fake clock, fake timer, fake starter. No Activity exists anywhere in this test. */
public class G7RestartControllerTest {
    static int fail;
    static void check(boolean ok, String what) { if (!ok) { fail++; System.out.println("FAIL: " + what); } else System.out.println("PASS " + what); }
    static String line(String flush, String outcome, String psci, String q, String extra) {
        return "ui_runner_vm_clone VERDICT: vm_stop_confirmed=1 stop_kind=guest-initiated disk_flush=" + flush + " macos_boot=not-determined outcome=" + outcome + " psci=" + psci
                + " quiesced=" + q + " uptime_s=30 disk_writes=12 disk_write_refused=0" + extra + " (text)";
    }
    static final String RESET = line("ok", "restart", "SYSTEM_RESET", "1", "");

    static final class FakeRun implements G7RestartController.RunView {
        volatile boolean finished; final G7RunVerdict v; final boolean bad;
        FakeRun(String verdict, boolean bad) { v = G7RunVerdict.parse(verdict); this.bad = bad; }
        public Object id() { return this; } public boolean finished() { return finished; } public G7RunVerdict verdict() { return v; } public boolean cancelledOrFailed() { return bad; }
    }
    static final class Env {
        long now = 1_000_000; FakeRun cur; final List<Object[]> timers = new ArrayList<>(); final List<G7RestartController.Params> starts = new ArrayList<>();
        boolean refuse; boolean prevStillAlive; FakeRun next;
        final G7RestartController c = new G7RestartController(new G7RestartPolicy(), () -> now, (r, d) -> timers.add(new Object[]{r, d}), () -> cur);
        final G7RestartController.Starter starter = p -> {
            starts.add(p);
            if (refuse) return new G7RestartController.StartResult(false, "refused");
            cur = next != null ? next : new FakeRun(RESET, false);   // the new run is live (unfinished)
            return new G7RestartController.StartResult(true, "started");
        };
        void register(File clone, int usb, int sec) { c.register(new G7RestartController.Params(clone, usb, sec), starter); }
        /** Runs the oldest timer. */
        void fireTimer() { Object[] t = timers.remove(0); now += (Long) t[1]; ((Runnable) t[0]).run(); }
    }

    public static void main(String[] a) {
        File clone = new File("/x/clone-001");
        // 1. Activity absent at VERDICT: only the service-side tick exists; the reset restarts with the person's options, after the first wait.
        Env e = new Env(); e.register(clone, 3, 600); e.cur = new FakeRun(RESET, false);
        e.c.tick(); check(e.starts.isEmpty() && !e.c.waiting(), "a live run: no decision, no start");
        e.cur.finished = true; e.c.tick();
        check(e.c.waiting() && e.timers.size() == 1 && (Long) e.timers.get(0)[1] == 2000, "VERDICT restart with no Activity: waiting, first wait is 2 s");
        check(e.starts.isEmpty(), "nothing is started before the wait is over");
        e.fireTimer();
        check(e.starts.size() == 1 && e.starts.get(0).cloneDir == clone && e.starts.get(0).usbMode == 3 && e.starts.get(0).seconds == 600, "restart used the same clone, USB mode and run-time limit");
        check(!e.c.waiting() && e.c.active() && e.c.restarts() == 1, "after the start: not waiting, still registered");

        // 2. duplicate request suppressed: tick many times (service, a second caller, a recreated screen) for one finished run
        e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun(RESET, false); e.cur.finished = true;
        for (int i = 0; i < 5; i++) e.c.tick();
        check(e.timers.size() == 1, "five ticks for one finished run schedule exactly one restart");
        e.fireTimer(); for (int i = 0; i < 5; i++) e.c.tick();
        check(e.starts.size() == 1 && e.timers.isEmpty(), "ticks after the start (new run live) do not start a second runner");
        Object[] old = null;
        // a stale timer from before a re-registration does nothing
        e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun(RESET, false); e.cur.finished = true; e.c.tick();
        Runnable stale = (Runnable) e.timers.get(0)[0]; e.register(clone, 0, 300); stale.run();
        check(e.starts.isEmpty(), "a timer of an earlier registration is ignored (generation changed)");

        // 3. cancel during the wait
        e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun(RESET, false); e.cur.finished = true; e.c.tick();
        check(e.c.cancel() && !e.c.waiting() && !e.c.active(), "person's stop during the wait cancels it");
        e.fireTimer(); check(e.starts.isEmpty(), "the timer that was already scheduled starts nothing after the cancel");
        e.c.tick(); check(e.starts.isEmpty() && e.timers.isEmpty(), "ticks after the cancel decide nothing");

        // 4. no restart cases through the controller
        String[][] no = {{"disk_flush FAILED", line("FAILED", "restart", "SYSTEM_RESET", "1", "")}, {"guest panic", line("ok", "guest-panic", "none", "1", "")},
                {"outcome=restart with guest_panic=1", line("ok", "restart", "SYSTEM_RESET", "1", " guest_panic=1")}, {"not quiesced", line("ok", "restart", "SYSTEM_RESET", "0", "")},
                {"shutdown", line("ok", "shutdown", "SYSTEM_OFF", "1", "")}, {"host stop", line("ok", "host-stop", "none", "1", "")}};
        for (String[] n : no) {
            e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun(n[1], false); e.cur.finished = true; e.c.tick();
            check(e.timers.isEmpty() && e.starts.isEmpty() && !e.c.active() && e.c.takeSettledNoRestart(), n[0] + ": no restart, settled (the service may stop)");
        }
        e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun(RESET, true); e.cur.finished = true; e.c.tick();
        check(e.timers.isEmpty() && !e.c.active(), "cancelled / failed exit: no restart");
        e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun("garbage", false); e.cur.finished = true; e.c.tick();
        check(e.timers.isEmpty() && !e.c.active(), "no parsable VERDICT: no restart");

        // 5. limit: 3 per 10 minutes with waits 2/8/30 s, all through the controller, options unchanged on every restart
        e = new Env(); e.register(clone, 3, 1800); e.cur = new FakeRun(RESET, false); long[] waits = {2000, 8000, 30000};
        for (int i = 0; i < 3; i++) {
            e.cur.finished = true; e.c.tick();
            check(e.timers.size() == 1 && (Long) e.timers.get(0)[1] == waits[i], "restart " + (i + 1) + " waits " + waits[i] / 1000 + " s");
            e.fireTimer();
        }
        check(e.starts.size() == 3 && e.starts.get(2).usbMode == 3 && e.starts.get(2).seconds == 1800 && e.starts.get(2).cloneDir == clone, "options identical on the third restart");
        e.cur.finished = true; e.c.tick();
        check(e.timers.isEmpty() && !e.c.active() && e.c.message().contains("반복 방지"), "fourth reset within 10 min: loop limit, no restart");

        // 6. the new runner starts only after the previous one fully ended
        e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun(RESET, false); e.cur.finished = true; e.c.tick();
        e.cur.finished = false;   // (the fake run's process is somehow still there when the wait is over)
        e.fireTimer();
        check(e.starts.isEmpty() && e.timers.size() == 1 && e.c.waiting(), "previous runner not finished at the due time: no start, retried");
        e.cur.finished = true; e.fireTimer();
        check(e.starts.size() == 1, "started once the previous runner has finished");
        e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun(RESET, false); e.cur.finished = true; e.c.tick(); e.cur.finished = false;
        for (int i = 0; i <= G7RestartController.NOT_FINISHED_RETRIES + 1 && !e.timers.isEmpty(); i++) e.fireTimer();
        check(e.starts.isEmpty() && !e.c.active(), "a runner that never ends: the restart gives up, nothing is started beside it");

        // 7. a refused restart start: settled, no endless retry
        e = new Env(); e.register(clone, 0, 600); e.refuse = true; e.cur = new FakeRun(RESET, false); e.cur.finished = true; e.c.tick(); e.fireTimer();
        check(e.starts.size() == 1 && !e.c.active() && e.c.takeSettledNoRestart() && e.c.message().contains("refused"), "start refused by the gates: reported, no further restart");

        // 8. a person's own start resets the policy and replaces the options
        e = new Env(); e.register(clone, 0, 600); e.cur = new FakeRun(RESET, false);
        for (int i = 0; i < 3; i++) { e.cur.finished = true; e.c.tick(); e.fireTimer(); }
        e.register(new File("/x/clone-002"), 1, 60); e.cur = new FakeRun(RESET, false); e.cur.finished = true; e.c.tick();
        check(e.c.waiting() && (Long) e.timers.get(0)[1] == 2000, "a person's start resets the loop limit (first wait again)");
        e.fireTimer(); check(e.starts.get(e.starts.size() - 1).cloneDir.getName().equals("clone-002") && e.starts.get(e.starts.size() - 1).seconds == 60, "restart follows the newest person's start");
        e.c.unregister(); e.cur.finished = true; e.c.tick(); check(e.timers.isEmpty(), "unregistered (direct boot): never restarts");

        // 8b. a boot of the restored ORIGINAL pair (no clone folder) restarts after a guest reset like a clone boot, with the person's options; a flush failure still does not
        e = new Env(); e.c.register(G7RestartController.Params.direct(0, 900), e.starter); e.cur = new FakeRun(RESET, false); e.cur.finished = true; e.c.tick(); e.fireTimer();
        check(e.starts.size() == 1 && e.starts.get(0).isDirect() && e.starts.get(0).cloneDir == null && e.starts.get(0).seconds == 900 && e.starts.get(0).usbMode == 0, "direct (original pair) boot: a guest reset restarts it as a direct start with the same options");
        check(!new G7RestartController.Params(clone, 0, 600).isDirect(), "a clone start is not a direct start");
        e = new Env(); e.c.register(G7RestartController.Params.direct(0, 900), e.starter); e.cur = new FakeRun(line("FAILED", "restart", "SYSTEM_RESET", "1", ""), false); e.cur.finished = true; e.c.tick();
        check(e.timers.isEmpty() && e.starts.isEmpty(), "direct boot: a failed disk flush never restarts (same policy as a clone)");

        // 9. service stop policy: a waiting restart is a live run
        check(!G7RunServicePolicy.stopSelf(false, true, 10 * 60_000L) && G7RunServicePolicy.holdLock(false, true, 10 * 60_000L), "restart waiting: the service does not stop itself and holds the lock");
        check(G7RunServicePolicy.stopSelf(false, false, 10 * 60_000L) && !G7RunServicePolicy.holdLock(false, false, 10 * 60_000L), "nothing live and nothing waiting: the existing stop and lock-release rules");
        check(G7RunServicePolicy.LOCK_IDLE_RELEASE_MS > 30000, "the lock outlives the longest wait even without the waiting flag");

        System.out.println(fail == 0 ? "ALL PASS" : fail + " FAILED");
        if (fail != 0) System.exit(1);
    }
}
