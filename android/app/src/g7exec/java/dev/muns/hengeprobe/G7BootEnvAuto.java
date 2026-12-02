package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * [G7-EXEC] Automatic BEFORE/AFTER boot-environment record of one clone boot (runner option --boot-env-auto, default OFF).
 * The runner itself prints the read-only export (host/g7_bootenv.h, no raw NVRAM bytes) twice into its output: between "g7-bootenv-phase: before begin/end"
 * (before the machine exists) and "g7-bootenv-phase: after begin/end" (after the machine stopped and flushed). This class only SORTS those lines into
 * files in a NEW folder g7_bootenv_&lt;stamp&gt; (stamp = the run's VM-log stamp, so an export finds it by the VM log's name) and writes a plain line diff.
 * It opens no clone, restore or ROM file and starts nothing. No Android classes.
 */
public final class G7BootEnvAuto {
    static final String PREFIX = "g7_bootenv_", BEFORE = "before.txt", AFTER = "after.txt", DIFF = "diff.txt", INFO = "info.txt";
    static final int MAX_LINES = 30000;   // per phase; the runner's own cap is 24000
    static final String LINE = "g7-bootenv:", PHASE = "g7-bootenv-phase:";

    private final File dir;
    private String phase;                       // null outside a phase
    private final List<String> before = new ArrayList<>(), after = new ArrayList<>();
    private boolean beforeDone, afterDone, beforeFailed, afterFailed, afterSkipped, truncated;
    private boolean beforeSaved, afterSaved;      // the FILE was written (separate from the runner's rc=0)
    private final List<String> beforeWhy = new ArrayList<>(), afterWhy = new ArrayList<>();   // why a phase's record is not complete (caps, bad checksums, read failures, truncated walks, no end line)
    private String beforeMs = "?", afterMs = "?", flush = "?";   // timings of the two exports (runner clock) and the final-flush state of the stop
    private String skipNote = "";
    private String error = "";

    public G7BootEnvAuto(File dir) { this.dir = dir; }

    public File dir() { return dir; }

    /** The folder an export looks for: g7_bootenv_ + the stamp of the VM log's name (g7_cboot_STAMP.txt). null when the name does not have that shape. */
    public static File dirFor(File filesDir, File cbootLog) {
        if (filesDir == null || cbootLog == null) return null;
        String n = cbootLog.getName();
        if (!n.startsWith("g7_cboot_") || !n.endsWith(".txt")) return null;
        String stamp = n.substring("g7_cboot_".length(), n.length() - ".txt".length());
        if (stamp.isEmpty() || stamp.indexOf('/') >= 0 || stamp.indexOf('\\') >= 0) return null;
        File d = new File(filesDir, PREFIX + stamp);
        return d.isDirectory() ? d : null;
    }

    /** The regular files of such a folder, sorted by name (no sub-folders are entered). */
    public static List<File> files(File dir) {
        List<File> out = new ArrayList<>();
        File[] fs = dir == null ? null : dir.listFiles();
        if (fs != null) for (File f : fs) if (f.isFile()) out.add(f);
        out.sort((a, b) -> a.getName().compareTo(b.getName()));
        return out;
    }

    /** Offers one runner output line. Returns true when the line belongs to the record (the caller then keeps it out of the VM log). Writes before.txt as soon as that phase ends. */
    public boolean feed(String line) {
        if (line == null) return false;
        String l = line.startsWith("ui_runner_vm_clone ") ? line.substring("ui_runner_vm_clone ".length()) : line;
        if (l.startsWith(PHASE)) {
            String rest = l.substring(PHASE.length()).trim();
            if (rest.equals("before begin")) { phase = "before"; return true; }
            if (rest.startsWith("after begin")) { phase = "after"; flush = field(rest, "flush"); return true; }
            if (rest.startsWith("before end")) { phase = null; beforeDone = true; beforeFailed = !"0".equals(field(rest, "rc")); beforeMs = field(rest, "ms"); beforeSaved = writeLines(BEFORE, before); why(before, beforeWhy); return true; }
            if (rest.startsWith("after end")) { phase = null; afterDone = true; afterFailed = !"0".equals(field(rest, "rc")); afterMs = field(rest, "ms"); afterSaved = writeLines(AFTER, after); why(after, afterWhy); return true; }
            if (rest.startsWith("after skipped")) { afterSkipped = true; skipNote = rest; flush = field(rest, "flush"); return true; }
            return true;
        }
        if (phase != null && l.startsWith(LINE)) {
            List<String> t = phase.equals("before") ? before : after;
            if (t.size() < MAX_LINES) t.add(l); else truncated = true;
            return true;
        }
        return false;
    }

    /** Called when the run ended (exit code known). Writes the after file if its phase was cut short, the diff and the info text. Never throws. */
    public void finish(int exitCode, boolean cancelled) {
        try {
            if (phase != null) { // the process ended inside a phase: keep what arrived, say so
                if (phase.equals("before")) { beforeSaved = writeLines(BEFORE, before); beforeDone = true; beforeFailed = true; } else { afterSaved = writeLines(AFTER, after); afterDone = true; afterFailed = true; }
                phase = null;
            }
            List<String> notComparable = new ArrayList<>();
            if (!beforeDone) notComparable.add("before phase missing"); else { if (beforeFailed) notComparable.add("before: runner export failed"); if (!beforeSaved) notComparable.add("before: file not saved"); for (String w : beforeWhy) notComparable.add("before: " + w); }
            if (!afterDone) notComparable.add(afterSkipped ? "after phase skipped (" + skipNote + ")" : "after phase missing"); else { if (afterFailed) notComparable.add("after: runner export failed"); if (!afterSaved) notComparable.add("after: file not saved"); for (String w : afterWhy) notComparable.add("after: " + w); }
            if (truncated) notComparable.add("a phase hit the Java line cap of " + MAX_LINES);
            boolean comparable = notComparable.isEmpty();
            StringBuilder info = new StringBuilder();
            info.append("boot environment record (automatic, read-only; the runner printed it, nothing here opened the clone)\n");
            info.append("before=").append(beforeDone ? (beforeFailed ? "FAILED" : "ok") : "missing").append(" saved=").append(beforeSaved ? "yes" : "no").append(" complete=").append(beforeDone && beforeWhy.isEmpty() ? "yes" : "no").append(" lines=").append(before.size()).append(" export_ms=").append(beforeMs).append('\n');
            info.append("after=").append(afterDone ? (afterFailed ? "FAILED" : "ok") : afterSkipped ? "skipped" : "missing").append(" saved=").append(afterSaved ? "yes" : "no").append(" complete=").append(afterDone && afterWhy.isEmpty() ? "yes" : "no").append(" lines=").append(after.size()).append(" export_ms=").append(afterMs).append('\n');
            info.append("stop_final_flush=").append(flush).append("   (ok = the disks were flushed and the flush call succeeded; FAILED/not-attempted = the after record may not show everything the guest wrote)\n");
            if (afterSkipped) info.append("after_note=").append(skipNote).append('\n');
            if (!afterDone && !afterSkipped) info.append("after_note=the runner ended before the after phase (crash, kill, or the stop was not confirmed); the before record is still valid\n");
            info.append("exit_code=").append(exitCode).append(cancelled ? " (cancelled)" : "").append('\n');
            info.append("raw_nvram_bytes=not included (the detailed --boot-env-export prints them)\n");
            info.append("comparison=").append(comparable ? "possible" : "NOT POSSIBLE").append('\n');
            for (String w : notComparable) info.append("not_comparable_because=").append(w).append('\n');
            if (!error.isEmpty()) info.append("write_error=").append(error).append('\n');
            write(INFO, info.toString());
            if (comparable) write(DIFF, diff(before, after));
            else { StringBuilder d = new StringBuilder("COMPARISON NOT POSSIBLE (this file says nothing about whether the two environments differ):\n"); for (String w : notComparable) d.append("- ").append(w).append('\n'); write(DIFF, d.toString()); }
        } catch (RuntimeException e) { error = e.getClass().getSimpleName(); }
    }

    /** Line diff of two exports: lines only in BEFORE ("-") and only in AFTER ("+"), grouped by the record kind (first word after "g7-bootenv: "). Order = first appearance. */
    public static String diff(List<String> a, List<String> b) {
        Map<String, Integer> restB = count(b), restA = count(a);
        StringBuilder out = new StringBuilder();
        int minus = 0, plus = 0;
        Map<String, List<String>> byKind = new LinkedHashMap<>();
        for (String l : a) { int have = restB.getOrDefault(l, 0); if (have > 0) restB.put(l, have - 1); else { byKind.computeIfAbsent(kind(l), k -> new ArrayList<>()).add("- " + l); minus++; } }
        for (String l : b) { int have = restA.getOrDefault(l, 0); if (have > 0) restA.put(l, have - 1); else { byKind.computeIfAbsent(kind(l), k -> new ArrayList<>()).add("+ " + l); plus++; } }
        out.append("boot environment diff (before -> after): removed=").append(minus).append(" added=").append(plus).append(minus + plus == 0 ? " (identical)" : "").append('\n');
        for (Map.Entry<String, List<String>> e : byKind.entrySet()) {
            out.append("## ").append(e.getKey()).append(" (").append(e.getValue().size()).append(")\n");
            for (String s : e.getValue()) out.append(s).append('\n');
        }
        return out.toString();
    }

    private static Map<String, Integer> count(List<String> l) { Map<String, Integer> m = new LinkedHashMap<>(); for (String s : l) m.merge(s, 1, Integer::sum); return m; }
    static String kind(String l) { String r = l.startsWith(LINE) ? l.substring(LINE.length()).trim() : l; int sp = r.indexOf(' '); return sp < 0 ? r : r.substring(0, sp); }

    /** value of key=value in a marker text, "?" when absent */
    static String field(String rest, String key) { for (String t : rest.split("[ ]+")) if (t.startsWith(key + "=")) return t.substring(key.length() + 1); return "?"; }

    /** Reasons a phase's lines cannot stand for the whole environment: no end line, a cap hit, bad checksums, read failures, a truncated walk, an unresolved or mismatching part. */
    static void why(List<String> lines, List<String> out) {
        boolean end = false;
        for (String l : lines) {
            String k = kind(l);
            if (k.equals("end")) { end = true;
                if ("yes".equals(field(l, "io_cap_hit"))) out.add("I/O byte cap hit");
                if ("yes".equals(field(l, "line_cap_hit"))) out.add("runner line cap hit");
                String bc = field(l, "bad_checksums"), rf = field(l, "read_failures");
                if (!"0".equals(bc)) out.add("bad_checksums=" + bc);
                if (!"0".equals(rf)) out.add("read_failures=" + rf);
            }
            if (!k.equals("nvram-raw") && l.contains(" truncated=yes") && !out.contains("a walk was truncated")) out.add("a walk was truncated");
            if (l.contains("status=unresolved") && !out.contains("a part is unresolved")) out.add("a part is unresolved");
            if (l.contains("adler=MISMATCH") && !out.contains("an NVRAM checksum mismatches")) out.add("an NVRAM checksum mismatches");
        }
        if (!end) out.add("no end line");
    }

    private boolean writeLines(String name, List<String> lines) { StringBuilder s = new StringBuilder(); for (String l : lines) s.append(l).append('\n'); return write(name, s.toString()); }

    /** Creates the folder and the file (CREATE_NEW; a file of the same name in this run's own folder is replaced only through delete of OUR earlier partial, never another run's). */
    private boolean write(String name, String text) {
        try {
            Files.createDirectories(dir.toPath());
            File f = new File(dir, name);
            if (f.exists() && !f.delete()) { error = "cannot replace " + name; return false; }
            Files.write(f.toPath(), text.getBytes(StandardCharsets.UTF_8), StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE);
            return true;
        } catch (IOException e) { error = e.getClass().getSimpleName() + " " + name; return false; }
    }
}
