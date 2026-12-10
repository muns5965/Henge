package dev.muns.hengeprobe;

/** The run service's decisions that need no Android class (G7RunServicePolicy): wake lock hold/release and self-stop timing, the Stop-button action. */
public final class G7RunServicePolicyTest {
    private static int fails;
    private static void check(boolean ok, String what) { System.out.println((ok ? "PASS " : "FAIL ") + what); if (!ok) fails++; }

    public static void main(String[] a) {
        final long P = G7RunServicePolicy.LOCK_IDLE_RELEASE_MS, S = G7RunServicePolicy.IDLE_STOP_MS;
        check(G7RunServicePolicy.holdLock(true, 0) && G7RunServicePolicy.holdLock(true, S * 10), "a live run always holds the lock");
        check(G7RunServicePolicy.holdLock(false, 0) && G7RunServicePolicy.holdLock(false, P - 1), "just after a run ended the lock is still held (restart wait)");
        check(!G7RunServicePolicy.holdLock(false, P) && !G7RunServicePolicy.holdLock(false, S), "after the idle release time the lock is not held");
        check(P > 30_000L, "the lock outlasts the longest automatic-restart wait (30 s)");
        check(P < S, "the lock is released before the service ends");
        check(!G7RunServicePolicy.stopSelf(true, S * 2), "a live run never ends the service");
        check(!G7RunServicePolicy.stopSelf(false, S - 1) && G7RunServicePolicy.stopSelf(false, S), "the service ends after IDLE_STOP_MS without a run");
        check(G7RunServicePolicy.isStopAction(G7RunServicePolicy.ACTION_STOP) && !G7RunServicePolicy.isStopAction(null) && !G7RunServicePolicy.isStopAction("x"), "only the Stop action stops (a null intent does not)");
        check(G7RunServicePolicy.STOP_LOCK_MS >= 25_000L, "the lock kept for a stop covers the app's stop wait (25 s)");
        System.out.println(fails == 0 ? "ALL PASS" : "FAILED " + fails);
        if (fails != 0) System.exit(1);
    }
}
