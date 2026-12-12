package dev.muns.hengeprobe;

/**
 * The decisions of the run service that need no Android class, so a plain JVM test can drive them (the service itself only applies them).
 *
 * The lock: held while a run is live, and for LOCK_IDLE_RELEASE_MS after the last one ended (longer than the longest automatic-restart wait,
 * 30 s, so a restart that is about to start still finds the CPU awake); after that the lock is released even though the service waits on for
 * IDLE_STOP_MS. The service: stops itself only after IDLE_STOP_MS without a live run.
 */
public final class G7RunServicePolicy {
    private G7RunServicePolicy() { }
    /** Intent action of the notification's Stop button. */
    public static final String ACTION_STOP = "dev.muns.hengeprobe.action.STOP_RUN";
    public static final long IDLE_STOP_MS = 10 * 60_000L, LOCK_IDLE_RELEASE_MS = 60_000L, STOP_LOCK_MS = 30_000L;

    /** Whether the partial wake lock should be held now. */
    public static boolean holdLock(boolean liveRun, long idleMs) { return liveRun || idleMs < LOCK_IDLE_RELEASE_MS; }

    /** Whether the service should end itself now. */
    public static boolean stopSelf(boolean liveRun, long idleMs) { return !liveRun && idleMs >= IDLE_STOP_MS; }

    /** The service counts a waiting automatic restart as a live run: it neither stops itself nor lets the lock go. */
    public static boolean stopSelf(boolean liveRun, boolean restartWaiting, long idleMs) { return stopSelf(liveRun || restartWaiting, idleMs); }
    public static boolean holdLock(boolean liveRun, boolean restartWaiting, long idleMs) { return holdLock(liveRun || restartWaiting, idleMs); }

    /** True for the intent of the notification's Stop button (a null intent, as after a restart of the service, is not one). */
    public static boolean isStopAction(String action) { return ACTION_STOP.equals(action); }
}
