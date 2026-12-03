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
        b.append("  limits: whether iBoot loaded the Recovery kernelcache, how far the kernel got and whether user space ran are NOT separately visible in this log; a screen picture and the rp0 line together are the evidence, and 'Choose Startup Disk' is judged by a person looking at the screen.\n");
        return b.toString();
    }
}
