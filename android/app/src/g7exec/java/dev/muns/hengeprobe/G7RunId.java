package dev.muns.hengeprobe;

import java.io.File;

/**
 * [G7-EXEC] ONE run identity per clone boot, generated at the start of the run and carried by every artefact of that run.
 * Before this, the VM log (g7_cboot_), the GPU log (g7_lagfx_), the dump folder (run-...) and the export ZIP each read the clock on their own, so one run had up to four different timestamps.
 * Now the run start millisecond is read ONCE; it is
 *   - the 13-digit stamp of g7_cboot_<ms>.txt and g7_lagfx_<ms>.txt (same digits: the existing name patterns and the "newest" ordering are unchanged),
 *   - the run id text yyyyMMdd-HHmmss-SSS (the name of the dump / air-capture folder run-<id>, run_id= in run-info.txt, the export ZIP name g7_export_<id>.zip),
 *   - written in the first line of the VM log ("g7-run-id: ...", which also holds the clone and its origin as they were AT THE START), in g7-run-config and in run-info.txt.
 * Pure text and file-name logic, no Android classes.
 */
final class G7RunId {
    static final String LINE = "g7-run-id: ";
    final long ms;
    final String id;
    final String clone;     // "clone-007", "original" (direct boot) or "?"
    final String origin;    // where the clone was copied from, as recorded when the run STARTED ("install-pair", "clone-001", "no record", "n/a")

    private G7RunId(long ms, String clone, String origin) { this.ms = ms; this.id = idOf(ms); this.clone = clean(clone); this.origin = clean(origin); }

    private static String clean(String s) { return s == null || s.isEmpty() ? "?" : s.replaceAll("[\\s;=]", "_"); }

    /** The identity of a run starting at `nowMs`. The millisecond is moved forward until no artefact of the VM-log / GPU-log pair with that stamp exists in filesDir (two starts in the same ms, or a clock that stood still). */
    static G7RunId begin(File filesDir, long nowMs, String clone, String origin) {
        long ms = nowMs;
        while (filesDir != null && (new File(filesDir, cbootName(ms)).exists() || new File(filesDir, lagfxName(ms)).exists())) ms++;
        return new G7RunId(ms, clone, origin);
    }

    /** yyyyMMdd-HHmmss-SSS in the device time zone: the same text G7ExecDumpExport.newId gives (and the run folders always had). */
    static String idOf(long ms) { return new java.text.SimpleDateFormat("yyyyMMdd-HHmmss-SSS", java.util.Locale.US).format(new java.util.Date(ms)); }
    static String stamp(long ms) { return String.format("%013d", ms); }
    static String cbootName(long ms) { return "g7_cboot_" + stamp(ms) + ".txt"; }
    static String lagfxName(long ms) { return "g7_lagfx_" + stamp(ms) + ".txt"; }
    /** The folder of the runner's independent performance files (--perf-dir): g7_perf.csv and g7_perf_summary.json. Same 13-digit stamp as the VM log of the run. */
    static String perfDirName(long ms) { return PERF_PREFIX + stamp(ms); }
    static final String PERF_PREFIX = "g7_perf_";
    String cbootName() { return cbootName(ms); }
    String lagfxName() { return lagfxName(ms); }
    String perfDirName() { return perfDirName(ms); }
    String dumpFolderName() { return "run-" + id; }

    /** The first line of the VM log. */
    String headerLine() { return LINE + id + " ms=" + ms + " clone=" + clone + " clone_origin_at_start=" + origin + "\n"; }
    /** Added to g7-run-config (log text only). */
    String configText() { return "run_id=" + id + "; run_ms=" + ms + "; clone_origin_at_start=" + origin; }
    /** Lines of the run-info.txt of the dump / capture folder. */
    String infoLines() { return "run_id=" + id + "\nrun_ms=" + ms + "\nclone=" + clone + "\nclone_origin_at_start=" + origin + "\n"; }

    /** The run id in a "g7-run-id:" line, or null. */
    static String idOfLine(String line) {
        if (line == null || !line.startsWith(LINE)) return null;
        String v = line.substring(LINE.length()); int sp = v.indexOf(' ');
        String id = sp < 0 ? v.trim() : v.substring(0, sp);
        return id.matches("\\d{8}-\\d{6}-\\d{3}") ? id : null;
    }
    /** The ms value of a "g7-run-id:" line, or -1. */
    static long msOfLine(String line) {
        if (idOfLine(line) == null) return -1;
        java.util.regex.Matcher m = java.util.regex.Pattern.compile(" ms=(\\d{13})( |$)").matcher(line);
        return m.find() ? Long.parseLong(m.group(1)) : -1;
    }
    /** The value of a key=... token of a "g7-run-id:" line, or null. */
    static String tokenOfLine(String line, String key) {
        if (idOfLine(line) == null) return null;
        java.util.regex.Matcher m = java.util.regex.Pattern.compile(" " + java.util.regex.Pattern.quote(key) + "=(\\S+)").matcher(line);
        return m.find() ? m.group(1) : null;
    }
    /** Do the id text and the stamp of a VM-log name agree (g7_cboot_<ms>.txt belongs to id)?
     *  The id text is the LOCAL time of the device that made the run, the stamp is epoch ms. On the device (same zone) the text must be exactly idOf(ms).
     *  A ZIP is also verified on other machines (another time zone, or the phone's zone changed): then the id read as UTC must differ from the stamp by a real UTC offset
     *  (a multiple of 15 min within -12h..+14h) and have the same millisecond part. A wrong stamp (seconds or minutes off) is still found; a wrong stamp that is exactly a whole
     *  number of hours off cannot be told from another time zone. */
    static boolean nameMatchesId(String fileName, String id) {
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("g7_(?:cboot|lagfx)_(\\d{13})\\.txt").matcher(fileName == null ? "" : fileName);
        if (!m.matches() || id == null || !id.matches("\\d{8}-\\d{6}-\\d{3}")) return false;
        long ms = Long.parseLong(m.group(1));
        if (id.equals(idOf(ms))) return true;
        try {
            java.text.SimpleDateFormat f = new java.text.SimpleDateFormat("yyyyMMdd-HHmmss-SSS", java.util.Locale.US);
            f.setTimeZone(java.util.TimeZone.getTimeZone("UTC")); f.setLenient(false);
            long off = f.parse(id).getTime() - ms;
            return off % 900000L == 0 && off >= -12L * 3600000L && off <= 14L * 3600000L;
        } catch (java.text.ParseException e) { return false; }
    }
}
