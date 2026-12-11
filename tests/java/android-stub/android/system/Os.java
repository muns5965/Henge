package android.system;
/** JVM stand-in, never reached with SDK_INT 0. */
public final class Os { public static void kill(int pid, int sig) { throw new UnsupportedOperationException(); } }
