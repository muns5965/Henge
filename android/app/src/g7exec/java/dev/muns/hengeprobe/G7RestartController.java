package dev.muns.hengeprobe;

import java.io.File;
import java.util.function.LongSupplier;
import java.util.function.Supplier;

/**
 * Owner of the automatic restart after a guest-initiated reset. It lives in the process (not in the screen) and is driven by the run service, so
 * the decision no longer depends on the Activity being alive when the runner prints its VERDICT. Pure Java: the clock, the timer, the view of the
 * current run and the start itself are handed in, so a plain JVM test drives it with fake runs.
 *
 * The decision itself is G7RestartPolicy (unchanged: only a structured VERDICT with outcome=restart, confirmed stop, disk_flush=ok, quiesced=1;
 * never after a cancel or a guest panic; 3 per 10 minutes; waits 2/8/30 s). This class only decides WHEN it is asked and WHO starts:
 *  - each finished run is decided exactly once (by identity), however often tick() is called and from wherever;
 *  - the new runner is started only when the previous one has finished (process gone, log closed, so the disk is no longer held);
 *  - a person's own start registers the options and resets the policy; a person's stop cancels a waiting restart.
 * It does not survive the death of the process: nothing is persisted.
 */
public final class G7RestartController {
    /** What the controller needs to know about a run. id() identifies it (the same object while the run lives). */
    public interface RunView { Object id(); boolean finished(); G7RunVerdict verdict(); boolean cancelledOrFailed(); }
    public interface Scheduler { void schedule(Runnable r, long delayMs); }
    public static final class StartResult { public final boolean started; public final String message; public StartResult(boolean s, String m) { started = s; message = m; } }
    /** Starts the run again with exactly the options captured at the person's start. */
    public interface Starter { StartResult start(Params p); }
    public static final class Params {
        public final File cloneDir; public final int usbMode, seconds;
        public Params(File cloneDir, int usbMode, int seconds) { this.cloneDir = cloneDir; this.usbMode = usbMode; this.seconds = seconds; }
        /** The options of a boot of the restored ORIGINAL pair itself (no clone folder): a guest reset restarts it the same way, with the same consent the person gave at the first start. */
        public static Params direct(int usbMode, int seconds) { return new Params(null, usbMode, seconds); }
        public boolean isDirect() { return cloneDir == null; }
    }
    public static final long NOT_FINISHED_RETRY_MS = 500; public static final int NOT_FINISHED_RETRIES = 40;

    private final G7RestartPolicy policy; private final LongSupplier clock; private final Scheduler scheduler; private final Supplier<RunView> current;
    private Params params; private Starter starter; private boolean waiting, settledNoRestart; private int gen, retries, restarts;
    private long dueMs; private Object decided; private String message = "";

    public G7RestartController(G7RestartPolicy policy, LongSupplier clock, Scheduler scheduler, Supplier<RunView> current) {
        this.policy = policy; this.clock = clock; this.scheduler = scheduler; this.current = current;
    }

    /** A person started a clone boot: the options of this start are what every automatic restart will use; the policy's window starts over. */
    public synchronized void register(Params p, Starter s) {
        policy.reset(); gen++; params = p; starter = s; waiting = false; settledNoRestart = false; decided = null; message = ""; retries = 0;
    }
    /** The restart is over (or a start that must never restart, which no start of this app is any more: a direct boot registers Params.direct). */
    public synchronized void unregister() { policy.reset(); gen++; params = null; starter = null; waiting = false; settledNoRestart = false; message = ""; }

    /** The person pressed stop: a waiting restart is cancelled and nothing further restarts. True when a restart was waiting. */
    public synchronized boolean cancel() {
        boolean was = waiting;
        gen++; params = null; starter = null; waiting = false; settledNoRestart = false;
        if (was) message = "예약된 자동 재시작을 취소했습니다.";
        return was;
    }

    public synchronized boolean active() { return params != null; }
    public synchronized boolean waiting() { return waiting; }
    public synchronized long dueMs() { return dueMs; }
    public synchronized String message() { return message; }
    public synchronized int restarts() { return restarts; }
    /** True once, after a run ended with no restart (the service may then stop itself if nothing else lives). */
    public synchronized boolean takeSettledNoRestart() { boolean b = settledNoRestart; settledNoRestart = false; return b; }

    /** Called by the service about once a second while active(). Safe to call any number of times: a finished run is decided once. */
    public synchronized void tick() {
        if (params == null || waiting) return;
        RunView r = current.get();
        if (r == null || !r.finished() || r == decided || (decided != null && r.id() == decided)) return;
        decided = r.id();
        G7RestartPolicy.Decision d = policy.decide(r.verdict(), r.cancelledOrFailed(), clock.getAsLong());
        message = d.reason;
        if (!d.restart) { params = null; starter = null; settledNoRestart = true; return; }
        waiting = true; retries = 0; dueMs = clock.getAsLong() + d.delayMs;
        final int g = ++gen;
        scheduler.schedule(() -> fire(g), d.delayMs);
    }

    private synchronized void fire(int g) {
        if (g != gen || !waiting || params == null) return;   // cancelled, or a newer start replaced this one
        RunView r = current.get();
        if (r != null && !r.finished()) {   // the previous runner has not fully gone: wait for it, never start beside it
            if (++retries > NOT_FINISHED_RETRIES) { waiting = false; params = null; starter = null; settledNoRestart = true; message = "이전 실행이 끝나지 않아 자동 재시작하지 않았습니다."; return; }
            scheduler.schedule(() -> fire(g), NOT_FINISHED_RETRY_MS); return;
        }
        waiting = false;
        StartResult st;
        try { st = starter.start(params); } catch (RuntimeException e) { st = new StartResult(false, "시작 중 오류: " + e); }
        if (st.started) { restarts++; message = "자동 재시작: " + st.message; }
        else { message = "자동 재시작: " + st.message; params = null; starter = null; settledNoRestart = true; }
    }
}
