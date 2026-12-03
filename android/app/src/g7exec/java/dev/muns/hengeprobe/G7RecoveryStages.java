package dev.muns.hengeprobe;

import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * [G7-EXEC] What a clone-boot LOG says about which boot target iBoot chose, step by step. Reads text only, writes nothing, decides nothing about "Recovery works": it prints the facts the log
 * contains (kernel command line, the rp0 path with its UUID and boot hash, panics, the last frame class, the last liveness line) and says what the log cannot show. An optional expected hash
 * prefix (e.g. the clone's own System Recovery boot hash from a read-only export) is compared with the rp0 hash. No Android classes.
 */
public final class G7RecoveryStages {
    private G7RecoveryStages() { }
    /** The System Recovery directory UUID seen in the reviewer-provided 001 and 004 exports (NOT verified here); only used to LABEL the target. */
    public static final String REVIEWER_SYSTEM_RECOVERY_UUID = "3D3287DE-280D-4619-AAAB-D97469CA9C71";
    private static final Pattern CMDLINE = Pattern.compile("g7-boot-fb: boot_args tail .*? cmdline=\"([^\"]*)\"");
    private static final Pattern RP0 = Pattern.compile("(?:rp0|root-dmg)=(?:file://)?(/?[^\\s\"]+)");   // rp0= (001 Recovery run) or root-dmg= (-rootdmg-ramdisk form seen on clone-005 with R3)
    private static final Pattern RP0_PATH = Pattern.compile("^/?([0-9A-Fa-f-]{36})/boot/([0-9A-Fa-f]{12,})(/.*)?$");

    private static final Pattern STATS = Pattern.compile("^stats\\s+([0-9]+)s: blocks ([0-9.]+)M/s");
    private static final Pattern MEM = Pattern.compile("^g7-mem: t=([0-9]+)s rss=([0-9]+)MiB peak=([0-9]+)MiB.*? swap=([0-9]+)MiB available=([0-9]+)MiB");
    private static final Pattern CHAGE = Pattern.compile("\\| ch[0-9]+ .*?age_ms=([0-9]+)");
    private static final Pattern STOPK = Pattern.compile("stop_kind=(\\S+).*?uptime_s=([0-9]+)");

    /** Run-progress facts for "was it a hang or was the time limit too short?": end reason, how fast the guest ran over time, the process's memory against the phone's, and how long the gfx channels were quiet at the end. Numbers copied from the log lines; the verdict words say what the numbers allow, nothing more. */
    static String progress(String log) {
        double firstRate = -1, maxRate = 0, lastRate = -1; int lastRateT = -1;
        int memPeakT = -1, memPeak = 0, rssLast = -1, swapMax = 0, availMin = Integer.MAX_VALUE, tLast = -1; long lastAge = -1; String stop = null, up = null;
        java.util.List<String> mapRows = new java.util.ArrayList<>(); String mapT = null;
        for (String l : log.split("\n")) {
            Matcher m;
            if (l.startsWith("g7-mem-map: t=") && l.contains(" #")) { String tt = l.substring(14, l.indexOf('s', 14) < 0 ? 14 : l.indexOf('s', 14)); if (!tt.equals(mapT)) { mapT = tt; mapRows.clear(); } mapRows.add(l.substring(l.indexOf(" #") + 1)); }
            else if ((m = STATS.matcher(l)).find()) { double r = Double.parseDouble(m.group(2)); if (firstRate < 0) firstRate = r; maxRate = Math.max(maxRate, r); lastRate = r; lastRateT = Integer.parseInt(m.group(1)); }
            else if ((m = MEM.matcher(l)).find()) { int t = Integer.parseInt(m.group(1)), peak = Integer.parseInt(m.group(3)); if (peak > memPeak) { memPeak = peak; memPeakT = t; } rssLast = Integer.parseInt(m.group(2)); tLast = t; swapMax = Math.max(swapMax, Integer.parseInt(m.group(4))); availMin = Math.min(availMin, Integer.parseInt(m.group(5))); }
            else if (l.startsWith("gfx-ch:")) { Matcher a = CHAGE.matcher(l); long mn = -1; while (a.find()) { long v = Long.parseLong(a.group(1)); if (mn < 0 || v < mn) mn = v; } if (mn >= 0) lastAge = mn; }
            else if (l.contains("VERDICT:") && (m = STOPK.matcher(l)).find()) { stop = m.group(1); up = m.group(2); }
        }
        StringBuilder b = new StringBuilder("progress: (numbers from the log; a run cut by the time limit cannot show whether the guest would have finished)\n");
        b.append("  end_reason=").append(stop == null ? "unknown" : stop).append(" uptime_s=").append(up == null ? "?" : up).append('\n');
        if (maxRate > 0) b.append("  guest_blocks_per_s_M first=").append(firstRate).append(" max=").append(maxRate).append(" last=").append(lastRate).append(" (at ").append(lastRateT).append("s)\n");
        if (memPeak > 0) b.append("  process_rss_peak_MiB=").append(memPeak).append(" at ").append(memPeakT).append("s; rss_last_MiB=").append(rssLast).append(" at ").append(tLast).append("s; swap_max_MiB=").append(swapMax).append("; phone_available_min_MiB=").append(availMin).append('\n');
        if (lastAge >= 0) b.append("  gfx_channels_quiet_for_s_at_last_sample=").append(lastAge / 1000).append('\n');
        if (!mapRows.isEmpty()) { b.append("  largest_mappings_at_t=").append(mapT).append("s (rank size rss swap perm name):\n"); for (String r : mapRows) b.append("    ").append(clip(r, 160)).append('\n'); }
        boolean slow = maxRate > 0 && lastRate >= 0 && lastRate < maxRate * 0.25, swapped = swapMax >= 500 && rssLast >= 0 && rssLast < memPeak * 0.6;
        b.append("  throughput_dropped=").append(slow ? "yes" : "no").append(" memory_pressure_pattern=").append(slow && swapped ? "yes(rss fell below 60% of its peak while swap >= 500 MiB, and the guest rate fell below 25% of its best)" : "no").append('\n');
        b.append("  reading: ").append("time-limit".equals(stop) ? "the host stopped the run at its time limit; the guest was not shown to be hung" : stop == null ? "no end verdict in the log" : "stopped by " + stop).append(slow && swapped ? "; a slow guest under memory pressure is a possible reason progress is slow (not proven the cause)" : "").append('\n');
        return b.toString();
    }

    private static String clip(String s, int n) { String t = s.replace('\n', ' ').replace('\r', ' '); return t.length() > n ? t.substring(0, n) + "…" : t; }

    public static String analyze(String log, String expectedHashPrefix) {
        StringBuilder b = new StringBuilder("recovery-stages: (log text only; nothing is decided here)\n");
        if (log == null) log = "";
        Matcher cm = CMDLINE.matcher(log); String cmd = null; while (cm.find()) cmd = cm.group(1);   // the LAST one
        b.append("  cmdline_logged=").append(cmd == null ? "no" : "yes").append('\n');
        String uuid = null, hash = null; boolean base = false;
        if (cmd != null) {
            b.append("  cmdline=").append(clip(cmd, 400)).append('\n');
            base = cmd.contains("BaseSystem.dmg");
            Matcher r = RP0.matcher(cmd);
            if (r.find()) { Matcher p = RP0_PATH.matcher(r.group(1)); if (p.matches()) { uuid = p.group(1).toUpperCase(java.util.Locale.ROOT); hash = p.group(2).toUpperCase(java.util.Locale.ROOT); } b.append("  boot_root_path=").append(clip(r.group(1), 200)).append('\n'); }
        }
        b.append("  rp0_uuid=").append(uuid == null ? "-" : uuid).append(" rp0_boot_hash=").append(hash == null ? "-" : hash).append(" rp0_is_basesystem=").append(cmd == null ? "unknown" : base ? "yes" : "no").append('\n');
        String cls = cmd == null ? "no-kernel-cmdline-in-log(iBoot may not have reached the kernel)" : uuid == null ? (base ? "basesystem-root-with-unrecognised-path" : "no-rp0(normal-boot-shaped)")
                : REVIEWER_SYSTEM_RECOVERY_UUID.equals(uuid) ? "System-Recovery-shaped(UUID as in the reviewer's exports)" : "basesystem-root-other-uuid";
        b.append("  target_class=").append(cls).append('\n');
        if (expectedHashPrefix != null && !expectedHashPrefix.isEmpty())
            b.append("  expected_hash_prefix=").append(expectedHashPrefix.toUpperCase(java.util.Locale.ROOT)).append(" matches_rp0_hash=").append(hash != null && hash.startsWith(expectedHashPrefix.toUpperCase(java.util.Locale.ROOT)) ? "yes" : "no").append('\n');
        int panics = 0; String firstPanic = null, lastFrame = null, lastAlive = null;
        for (String l : log.split("\n")) {
            if (l.startsWith("g7-frame:")) lastFrame = l; else if (l.startsWith("g7-alive:")) lastAlive = l;
            else if (!l.startsWith("hengevm: cpu ") && l.replace("guest_panic=0", "").toLowerCase(java.util.Locale.ROOT).contains("panic")) { panics++; if (firstPanic == null) firstPanic = l; }
        }
        b.append("  panic_lines=").append(panics);
        if (firstPanic != null) b.append(" first=").append(clip(firstPanic, 200));
        b.append('\n');
        b.append("  last_frame=").append(lastFrame == null ? "none" : clip(lastFrame, 200)).append('\n');
        b.append("  last_alive=").append(lastAlive == null ? "none" : clip(lastAlive, 200)).append('\n');
        b.append(progress(log));
        b.append("  limits: whether iBoot loaded the Recovery kernelcache, how far the kernel got and whether user space ran are NOT separately visible in this log; a screen picture and the rp0 line together are the evidence, and 'Choose Startup Disk' is judged by a person looking at the screen.\n");
        return b.toString();
    }
}
