package dev.muns.hengeprobe;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;

/**
 * Keeps the app's process (and the clone-boot runner it spawned) out of the cached/background state while a run is live.
 *
 * Why: the 2026-11-25 device logs show the runner's resident memory falling from 1886 MiB to ~84 MiB with ~2 GB of swap and the guest's
 * CPU samples almost standing still, the pattern of Android compacting/freezing a process that is no longer foreground. That cause is
 * NOT proven (no PSI/freezer measurement yet); this service only removes the app from the cached state so the next run shows whether
 * it was the cause. It starts nothing in the VM, changes no VM setting, and touches no file.
 *
 * It stops itself when no clone-boot run has been live for IDLE_STOP_MS (long enough for the automatic-restart wait) or when the
 * activity asks it to; the wake lock is a partial one (CPU only, the screen may turn off) and always has a timeout.
 */
public final class G7RunService extends Service {
    private static final String CHANNEL = "g7run";
    private static final int NOTE_ID = 7001;
    static final long POLL_MS = 15_000, IDLE_STOP_MS = G7RunServicePolicy.IDLE_STOP_MS, LOCK_MAX_MS = 8 * 3600_000L;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private PowerManager.WakeLock lock;
    private long idleMs, sinceNoteMs;
    private boolean foreground;
    /** True from startForeground() until onDestroy(): what the system really did, as opposed to start()'s 'request accepted'. */
    private static volatile boolean ACTIVE, LOCK_HELD;
    /** The one restart owner of this process (the Activity registers/cancels and only reads its state; this service drives it). */
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final G7RestartController RESTART = new G7RestartController(new G7RestartPolicy(), System::currentTimeMillis, (r, d) -> MAIN.postDelayed(r, d), () -> {
        final G7CloneBoot.Run r = G7CloneBoot.current();
        return r == null ? null : new G7RestartController.RunView() {
            @Override public Object id() { return r; }
            @Override public boolean finished() { return r.finished(); }
            @Override public G7RunVerdict verdict() { return r.parsedVerdict(); }
            @Override public boolean cancelledOrFailed() { return r.wasCancelled() || r.exitCode() != 0; }
        };
    });
    public static G7RestartController restart() { return RESTART; }
    /** The start of an automatic restart: the same G7CloneBoot.start gates as a person's start, with the options captured at that start. */
    public static G7RestartController.Starter starterFor(final java.io.File nativeDir, final java.io.File extDir, final java.io.File priv, final java.io.File filesDir) {
        return p -> {
            final java.util.function.IntSupplier rs = () -> G7ExecLauncher.runnerStatus(android.os.Process.myPid(), filesDir);
            G7CloneBoot.Start st = p.isDirect() ? G7CloneBoot.startDirect(nativeDir, extDir, priv, filesDir, true, rs, p.usbMode, p.seconds)   // the restored original pair booted directly (no copy): same gates as the person's direct start
                    : G7CloneBoot.start(nativeDir, extDir, priv, filesDir, p.cloneDir, true, rs, p.usbMode, p.seconds);
            return new G7RestartController.StartResult(st.started, st.message);
        };
    }
    private final Runnable restartTick = new Runnable() {
        @Override public void run() {
            RESTART.tick();
            if (RESTART.takeSettledNoRestart() && !G7ExecLauncher.hasLiveRun()) { stopSelf(); return; }   // the run ended and nothing restarts: the service has nothing left to do
            if (RESTART.active()) handler.postDelayed(this, 1000);
        }
    };
    public static boolean isActive() { return ACTIVE; }
    public static boolean lockHeld() { return LOCK_HELD; }

    /** One line to the live run's log (if there is one) so the device log shows whether the protection was really on. */
    private static void note(String text) {
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r != null && !r.finished()) { r.note(text); return; }
        G7ExecLauncher.Run x = G7ExecLauncher.current();   // a restore run (not a clone boot) is protected by the same service
        if (x != null && !x.finished()) x.note("g7-service: " + text);
    }

    /** /proc/<pid>/<file> first line, or "?" (a process of another uid, a dead pid and a refused read all give "?"). */
    private static String proc(int pid, String file) {
        if (pid <= 0) return "?";
        try {
            java.util.List<String> l = Files.readAllLines(Paths.get("/proc/" + pid + "/" + file), StandardCharsets.UTF_8);
            return l.isEmpty() ? "?" : l.get(0).trim();
        } catch (IOException | RuntimeException e) { return "?"; }
    }

    /** The app process and the runner process are different processes: the runner's own state is read by its pid. oom_score_adj 0..200 = foreground-like, 900+ = cached (what compaction and the freezer act on). */
    private String statusLine() {
        G7CloneBoot.Run r = G7CloneBoot.current();
        int pid = r != null && !r.finished() ? r.runnerPid : 0;
        if (pid == 0) { G7ExecLauncher.Run x = G7ExecLauncher.current(); if (x != null && !x.finished()) pid = x.pid(); }
        String stat = proc(pid, "stat");
        String state = stat.indexOf(')') >= 0 && stat.length() > stat.indexOf(')') + 2 ? stat.substring(stat.indexOf(')') + 2, stat.indexOf(')') + 3) : "?";
        return "status: app_foreground_service=" + (foreground ? 1 : 0) + " wakelock_held=" + (lock != null && lock.isHeld() ? 1 : 0)
                + " runner_pid=" + pid + " runner_oom_score_adj=" + proc(pid, "oom_score_adj") + " runner_state=" + state
                + " app_oom_score_adj=" + proc(android.os.Process.myPid(), "oom_score_adj");
    }

    /** Starts the service; never throws (a refusal by the system only means the run is not protected, which the log shows by the memory pattern). */
    public static boolean start(Context c) {
        try {
            Intent i = new Intent(c, G7RunService.class);
            G7CrashLog.step("SVC-request", "startForegroundService about to be called, sdk " + Build.VERSION.SDK_INT);
            if (Build.VERSION.SDK_INT >= 26) c.startForegroundService(i); else c.startService(i);
            G7CrashLog.step("SVC-request-returned", "the system accepted the request (this is not yet a running service)");
            return true;
        } catch (RuntimeException e) { G7CrashLog.record(Thread.currentThread().getName(), e); G7CrashLog.step("SVC-request-refused", e.getClass().getSimpleName() + " " + e.getMessage()); return false; }
    }

    public static void stop(Context c) {
        try { c.stopService(new Intent(c, G7RunService.class)); } catch (RuntimeException ignored) { }
    }

    @Override public void onCreate() {
        G7CrashLog.step("SVC-onCreate", "enter");
        super.onCreate();
        G7CrashLog.step("SVC-onCreate-done", "return");
    }

    @Override public void onTaskRemoved(Intent rootIntent) {
        G7CrashLog.step("SVC-onTaskRemoved", "the app was removed from the recent list");
        // Nothing is stopped here: the run belongs to this process, and the foreground service keeps the process. The line says what was live, so the device log shows whether the run outlived the swipe.
        note("task removed from the recent list; live run=" + (G7ExecLauncher.hasLiveRun() ? 1 : 0) + " (the run is kept while this process lives; a killed app process closes the runner's input and stops it)");
        super.onTaskRemoved(rootIntent);
    }

    /** Asks every live run to stop by its own graceful path (clone boot: "quit" on its input, then SIGTERM after STOP_WAIT_MS; restore: its own cancel). True when there was one. */
    private static boolean stopLiveRuns(boolean includeRestore) {
        boolean any = false;
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r != null && !r.finished()) { r.cancel(); any = true; }
        if (includeRestore) { G7ExecLauncher.Run x = G7ExecLauncher.current(); if (x != null && !x.finished()) { x.cancel(); any = true; } }
        return any;
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && G7RunServicePolicy.isStopAction(intent.getAction())) {   // the Stop button of the notification: the same path as the screen's stop button
            RESTART.cancel();   // a waiting automatic restart is cancelled too, so nothing starts after the person pressed stop
            boolean any = stopLiveRuns(true);
            note("notification Stop pressed, live run " + (any ? "asked to stop" : "none"));
            if (!any || !foreground) stopSelf(startId);   // with a run the service stays until it ended (the poll stops it after IDLE_STOP_MS)
            return START_NOT_STICKY;
        }
        G7CrashLog.step("SVC-onStartCommand", "enter startId=" + startId + " sdk " + Build.VERSION.SDK_INT);
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (Build.VERSION.SDK_INT >= 26 && nm != null) nm.createNotificationChannel(new NotificationChannel(CHANNEL, "Henge 실행", NotificationManager.IMPORTANCE_LOW));
        Intent open = new Intent(this, G7ExecActivity.class).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_REORDER_TO_FRONT);
        PendingIntent pi = PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        Intent stopIntent = new Intent(this, G7RunService.class).setAction(G7RunServicePolicy.ACTION_STOP);
        PendingIntent stopPi = PendingIntent.getService(this, 1, stopIntent, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        Notification.Builder nb = Build.VERSION.SDK_INT >= 26 ? new Notification.Builder(this, CHANNEL) : new Notification.Builder(this);
        nb.addAction(new Notification.Action.Builder(android.graphics.drawable.Icon.createWithResource(this, android.R.drawable.ic_media_pause), "정지", stopPi).build());
        Notification n = nb.setSmallIcon(android.R.drawable.ic_media_play).setContentTitle("Henge 실행 중")
                .setContentText("앱이 백그라운드로 가도 실행이 느려지지 않게 유지합니다.").setContentIntent(pi).setOngoing(true).build();
        G7CrashLog.step("SVC-startForeground", "about to be called (notification channel created)");
        try {
            if (Build.VERSION.SDK_INT >= 34) startForeground(NOTE_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
            else startForeground(NOTE_ID, n);
            foreground = true; ACTIVE = true;
            G7CrashLog.step("SVC-startForeground-returned", "foreground service active");
            note("foreground service active (type specialUse, sdk " + Build.VERSION.SDK_INT + ")");
        } catch (RuntimeException e) { G7CrashLog.record(Thread.currentThread().getName(), e); G7CrashLog.step("SVC-startForeground-FAILED", e.getClass().getSimpleName() + " " + e.getMessage()); note("foreground service FAILED: " + e.getClass().getSimpleName() + " " + e.getMessage()); stopSelf(); return START_NOT_STICKY; }
        if (lock == null) {
            PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
            if (pm != null) { lock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "henge:g7run"); lock.setReferenceCounted(false); }
        }
        if (lock != null && !lock.isHeld()) lock.acquire(LOCK_MAX_MS);   // also after the idle release below: a restart's new start takes the lock again
        LOCK_HELD = lock != null && lock.isHeld();
        G7CrashLog.step("SVC-ready", "wakelock_held=" + (LOCK_HELD ? 1 : 0));
        note("wakelock " + (lock != null && lock.isHeld() ? "held (max " + LOCK_MAX_MS / 3600_000L + " h, renewed while a run is live)" : "NOT held"));
        handler.removeCallbacks(poll);
        handler.removeCallbacks(restartTick); handler.post(restartTick);
        idleMs = 0;
        handler.postDelayed(poll, POLL_MS);
        return START_NOT_STICKY;   // a killed process has no run left to protect
    }

    private final Runnable poll = new Runnable() {
        @Override public void run() {
            if (G7ExecLauncher.hasLiveRun() || RESTART.waiting()) {   // a restore run, a clone boot, or an automatic restart that is waiting for its start
                idleMs = 0;
                if (lock != null) lock.acquire(LOCK_MAX_MS);   // renewed: a run without a time limit is not cut off by the lock's own timeout
                sinceNoteMs += POLL_MS;
                if (sinceNoteMs >= 60_000) { sinceNoteMs = 0; note(statusLine()); }
            } else {
                idleMs += POLL_MS;
                if (lock != null && lock.isHeld() && !G7RunServicePolicy.holdLock(false, idleMs)) { lock.release(); note("no live run for " + idleMs / 1000 + " s: wakelock released (the service stays for the restart wait)"); }
            }
            if (G7RunServicePolicy.stopSelf(G7ExecLauncher.hasLiveRun(), RESTART.waiting(), idleMs)) { stopSelf(); return; }
            handler.postDelayed(this, POLL_MS);
        }
    };

    @Override public void onDestroy() {
        G7CrashLog.step("SVC-onDestroy", "enter");
        handler.removeCallbacks(poll); handler.removeCallbacks(restartTick);
        ACTIVE = false; LOCK_HELD = false;
        RESTART.cancel();   // no restart without the protection of this service
        boolean was = lock != null && lock.isHeld();
        // A service ended while a clone boot still lives (nothing in the app does this; a system stop would): the runner is asked to stop on its own path (no SIGKILL), and the lock is kept for STOP_LOCK_MS so the CPU stays awake for the flush, then it times out by itself
        boolean live = stopLiveRuns(false);
        if (live && lock != null) { lock.acquire(G7RunServicePolicy.STOP_LOCK_MS); note("service stopped with a live run: it was asked to stop; wakelock kept for " + G7RunServicePolicy.STOP_LOCK_MS / 1000 + " s, then it times out"); }
        else if (was) lock.release();
        lock = null;
        note("service stopped, wakelock " + (live ? "kept for the stop" : was ? "released" : "was not held"));
        super.onDestroy();
    }

    @Override public IBinder onBind(Intent intent) { return null; }
}
