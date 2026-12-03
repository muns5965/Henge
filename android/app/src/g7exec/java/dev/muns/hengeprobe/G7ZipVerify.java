package dev.muns.hengeprobe;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipException;
import java.util.zip.ZipFile;

/**
 * [G7-EXEC] Looks INSIDE an exported ZIP (G7ExecDumpExport) and says whether it is what its manifest claims. Read-only: the ZIP is only read.
 * Checks: the ZIP opens; names are plain relative paths under logs/ dump/ aircapture/ (plus the two manifest files), no duplicates;
 * every member's bytes have the size and CRC-32 of the ZIP's own directory; export-members.txt (written last by the exporter) lists exactly the other members with the same size and CRC;
 * export-info.txt agrees with the files (vm_log / lagfx_log named and present or "NONE FOUND" and absent, no unnamed log, dump_files, dump_bytes, frame_files, aircapture_folder);
 * the run id of the manifest, of the VM log's first line (g7-run-id:) and of the log file names is one and the same.
 * A ZIP of an older APK (no export-members.txt, no g7-run-id line) is checked as far as it goes and the missing parts are listed as warnings, not problems.
 * Command line: java dev.muns.hengeprobe.G7ZipVerify <export.zip>   exit 0 = no problem, 1 = problems, 2 = cannot read.
 */
public final class G7ZipVerify {
    public static final String MEMBERS = "export-members.txt";

    public static final class Report {
        public final List<String> problems = new ArrayList<>(), warnings = new ArrayList<>(), notes = new ArrayList<>();
        public int members;
        public boolean ok() { return problems.isEmpty(); }
        public String text() {
            StringBuilder b = new StringBuilder(ok() ? "ZIP OK" : "ZIP PROBLEMS " + problems.size()).append(": ").append(members).append(" members\n");
            for (String s : problems) b.append("PROBLEM ").append(s).append('\n');
            for (String s : warnings) b.append("WARN ").append(s).append('\n');
            for (String s : notes) b.append("note ").append(s).append('\n');
            return b.toString();
        }
    }

    private static final class Mem { long size = -1, crc = -1; boolean central; }

    public static Report verify(File zip) {
        Report r = new Report();
        Map<String, Mem> actual = new LinkedHashMap<>();
        Map<String, byte[]> small = new HashMap<>();   // export-info.txt, export-members.txt and the VM log's head
        try (ZipFile zf = new ZipFile(zip)) {
            Set<String> seen = new HashSet<>();
            for (Enumeration<? extends ZipEntry> en = zf.entries(); en.hasMoreElements();) {
                ZipEntry e = en.nextElement(); String n = e.getName();
                if (e.isDirectory()) { r.warnings.add("directory entry " + n); continue; }
                if (!seen.add(n)) { r.problems.add("duplicate member name " + n); continue; }
                String bad = badName(n);
                if (bad != null) { r.problems.add("member name " + n + ": " + bad); continue; }
                Mem m = new Mem(); m.size = e.getSize(); m.crc = e.getCrc();
                CRC32 c = new CRC32(); long cnt = 0;
                java.io.ByteArrayOutputStream keep = wantBytes(n) ? new java.io.ByteArrayOutputStream() : null;
                try (InputStream in = zf.getInputStream(e)) {
                    byte[] b = new byte[64 * 1024]; int k;
                    while ((k = in.read(b)) > 0) { c.update(b, 0, k); cnt += k; if (keep != null && keep.size() < (n.startsWith("logs/") ? 64 * 1024 : 16 * 1024 * 1024)) keep.write(b, 0, k); }
                } catch (ZipException | java.io.EOFException ex) { r.problems.add("member " + n + " cannot be read: " + ex.getMessage()); continue; }
                if (m.size >= 0 && m.size != cnt) r.problems.add("member " + n + ": the ZIP directory says " + m.size + " bytes, the data has " + cnt);
                if (m.crc >= 0 && m.crc != c.getValue()) r.problems.add("member " + n + ": CRC-32 in the ZIP directory " + hex(m.crc) + " but the data gives " + hex(c.getValue()));
                if (m.size < 0 || m.crc < 0) r.warnings.add("member " + n + ": the ZIP directory has no size/CRC (streamed entry)");
                m.size = cnt; m.crc = c.getValue(); m.central = true;
                actual.put(n, m);
                if (keep != null) small.put(n, keep.toByteArray());
            }
        } catch (IOException e) {
            r.problems.add("cannot open as a ZIP: " + e.getMessage());
            return r;
        }
        r.members = actual.size();
        checkMembersList(r, actual, small.get(MEMBERS));
        checkManifest(r, actual, small);
        return r;
    }

    private static boolean wantBytes(String n) { return n.equals("export-info.txt") || n.equals(MEMBERS) || n.startsWith("logs/g7_cboot_"); }
    private static String hex(long v) { return String.format("%08x", v); }

    static String badName(String n) {
        if (n.isEmpty() || n.startsWith("/") || n.contains("\\") || n.contains("\0")) return "not a plain relative path";
        for (String p : n.split("/", -1)) if (p.isEmpty() || p.equals(".") || p.equals("..")) return "path segment '" + p + "' not allowed";
        if (!(n.equals("export-info.txt") || n.equals(MEMBERS) || n.equals("recovery_exp.txt") || n.equals("recovery_stages.txt") || n.startsWith("logs/") || n.startsWith("dump/") || n.startsWith("aircapture/") || n.startsWith("bootenv/") || n.startsWith("screen_history/"))) return "outside export-info.txt, export-members.txt, recovery_exp.txt, recovery_stages.txt, logs/, dump/, aircapture/, bootenv/, screen_history/";
        return null;
    }

    private static void checkMembersList(Report r, Map<String, Mem> actual, byte[] list) {
        if (list == null) { r.warnings.add(MEMBERS + " is missing (a ZIP of an older APK): sizes and CRCs could be checked against the ZIP directory only"); return; }
        String[] lines = new String(list, StandardCharsets.UTF_8).split("\n");
        Matcher h = Pattern.compile("export-members v1 count=(\\d+)").matcher(lines.length > 0 ? lines[0] : "");
        if (!h.matches()) { r.problems.add(MEMBERS + ": first line is not 'export-members v1 count=N'"); return; }
        Map<String, long[]> listed = new LinkedHashMap<>();
        Pattern p = Pattern.compile("crc32=([0-9a-f]{8}) size=(\\d+) name=(.+)");
        for (int i = 1; i < lines.length; i++) {
            if (lines[i].isEmpty()) continue;
            Matcher m = p.matcher(lines[i]);
            if (!m.matches()) { r.problems.add(MEMBERS + " line " + (i + 1) + " is not 'crc32=.. size=.. name=..'"); continue; }
            if (listed.put(m.group(3), new long[] { Long.parseLong(m.group(1), 16), Long.parseLong(m.group(2)) }) != null) r.problems.add(MEMBERS + " lists " + m.group(3) + " twice");
        }
        if (Integer.parseInt(h.group(1)) != listed.size()) r.problems.add(MEMBERS + ": header says count=" + h.group(1) + " but " + listed.size() + " lines");
        for (Map.Entry<String, Mem> e : actual.entrySet()) {
            String n = e.getKey(); if (n.equals(MEMBERS)) continue;
            long[] l = listed.get(n);
            if (l == null) { r.problems.add("member " + n + " is in the ZIP but not in " + MEMBERS); continue; }
            if (l[1] != e.getValue().size) r.problems.add("member " + n + ": listed " + l[1] + " bytes, actual " + e.getValue().size);
            if (l[0] != e.getValue().crc) r.problems.add("member " + n + ": listed CRC-32 " + hex(l[0]) + ", actual " + hex(e.getValue().crc));
        }
        for (String n : listed.keySet()) if (!actual.containsKey(n)) r.problems.add("member " + n + " is listed in " + MEMBERS + " but missing from the ZIP");
    }

    private static String val(String info, String key) {
        Matcher m = Pattern.compile("(?m)^" + Pattern.quote(key) + "=(.*)$").matcher(info);
        return m.find() ? m.group(1) : null;
    }

    private static void checkManifest(Report r, Map<String, Mem> actual, Map<String, byte[]> small) {
        byte[] ib = small.get("export-info.txt");
        if (ib == null) { r.problems.add("export-info.txt is missing"); return; }
        String info = new String(ib, StandardCharsets.UTF_8);
        if (!info.startsWith("export_of=")) r.problems.add("export-info.txt: the first line is not export_of=...");
        String runId = val(info, "run_id");
        if (runId == null || !runId.matches("\\d{8}-\\d{6}-\\d{3}")) r.problems.add("export-info.txt: run_id missing or malformed (" + runId + ")");
        // logs: named in the manifest <=> present in logs/
        Set<String> named = new HashSet<>();
        for (String[] k : new String[][] { { "vm_log", "g7_cboot_" }, { "lagfx_log", "g7_lagfx_" } }) {
            String v = val(info, k[0]);
            if (v == null) { r.problems.add("export-info.txt: no " + k[0] + " line"); continue; }
            String name = v.split(" ")[0];
            if (name.equals("NONE")) {   // "NONE FOUND"
                boolean any = false; for (String n : actual.keySet()) if (n.startsWith("logs/" + k[1])) any = true;
                if (any) r.problems.add("export-info.txt says " + k[0] + " NONE FOUND but the ZIP has a logs/" + k[1] + "* member");
            } else if (!name.matches(k[1] + "\\d{13}\\.txt")) r.problems.add("export-info.txt: " + k[0] + " '" + name + "' is not a log name");
            else { named.add("logs/" + name); if (!actual.containsKey("logs/" + name)) r.problems.add("export-info.txt names " + k[0] + " " + name + " but logs/" + name + " is not in the ZIP"); }
        }
        for (String n : actual.keySet()) if (n.startsWith("logs/") && !named.contains(n)) r.problems.add("member " + n + " is not named by vm_log= / lagfx_log= of the manifest");
        // dump counts
        int dumpFiles = 0; long dumpBytes = 0; int frames = 0, airFiles = 0;
        for (Map.Entry<String, Mem> e : actual.entrySet()) {
            String n = e.getKey();
            if (n.startsWith("dump/")) { dumpFiles++; dumpBytes += e.getValue().size; String b = n.substring(n.lastIndexOf('/') + 1); if (b.startsWith("g7_frame_") && b.endsWith(".png")) frames++; }
            else if (n.startsWith("aircapture/")) airFiles++;
        }
        String df = val(info, "dump_files");
        Matcher dm = df == null ? null : Pattern.compile("(\\d+) dump_bytes=(\\d+)").matcher(df);
        if (dm == null || !dm.matches()) r.problems.add("export-info.txt: dump_files line missing or malformed");
        else {
            if (Integer.parseInt(dm.group(1)) != dumpFiles) r.problems.add("dump_files=" + dm.group(1) + " in the manifest, " + dumpFiles + " dump/ members in the ZIP");
            if (Long.parseLong(dm.group(2)) != dumpBytes) r.problems.add("dump_bytes=" + dm.group(2) + " in the manifest, " + dumpBytes + " bytes in the dump/ members");
        }
        String ff = val(info, "frame_files");
        Matcher fm = ff == null ? null : Pattern.compile("(\\d+)( .*)?").matcher(ff);
        if (fm == null || !fm.matches()) r.problems.add("export-info.txt: frame_files line missing or malformed");
        else if (Integer.parseInt(fm.group(1)) != frames) r.problems.add("frame_files=" + fm.group(1) + " in the manifest, " + frames + " g7_frame_*.png members under dump/");
        String af = val(info, "aircapture_folder");
        if (af == null) r.problems.add("export-info.txt: no aircapture_folder line");
        else if (af.startsWith("NONE") && airFiles > 0) r.problems.add("aircapture_folder=NONE in the manifest but " + airFiles + " aircapture/ members in the ZIP");
        else if (!af.startsWith("NONE") && airFiles == 0) r.warnings.add("aircapture_folder=" + af + " but the ZIP has no aircapture/ member (the folder was empty)");
        if (info.contains("this run has no GPU dump") && dumpFiles > 0) r.problems.add("the manifest says the run has no GPU dump but the ZIP has dump/ members");
        // one run id everywhere
        String consistent = val(info, "run_id_consistent");
        if (consistent != null && consistent.startsWith("NO")) r.problems.add("manifest: run_id_consistent=" + consistent);
        String loggedMan = val(info, "run_id_logged");
        String firstLogged = null; String cbootName = null;
        for (String n : small.keySet()) if (n.startsWith("logs/g7_cboot_")) cbootName = n.substring(5);
        if (cbootName != null) {
            String head = new String(small.get("logs/" + cbootName), StandardCharsets.UTF_8);
            for (String line : head.split("\n", 40)) { String id = G7RunId.idOfLine(line); if (id != null) { firstLogged = id; break; } }
            if (firstLogged != null && head.indexOf(G7RunId.LINE) != 0) r.problems.add("logs/" + cbootName + ": the g7-run-id line is not the first line");
        }
        if (firstLogged == null) r.warnings.add("the VM log has no g7-run-id line (a run of an older APK): the run id could only be compared with the file names");
        else {
            if (runId != null && !firstLogged.equals(runId)) r.problems.add("run id: manifest " + runId + ", first line of the VM log " + firstLogged);
            if (loggedMan != null && loggedMan.matches("\\d{8}.*") && !loggedMan.equals(firstLogged)) r.problems.add("run id: manifest run_id_logged=" + loggedMan + ", VM log " + firstLogged);
            // new-style run: BOTH logs carry the stamp of the run id
            for (String n : named) if (!G7RunId.nameMatchesId(n.substring(5), firstLogged)) r.problems.add("log file name " + n.substring(5) + " does not carry the run id " + firstLogged + " (its stamp differs)");
        }
        if (cbootName != null && runId != null && !G7RunId.nameMatchesId(cbootName, runId)) r.problems.add("VM log name " + cbootName + " does not carry the manifest run id " + runId);
        r.notes.add("run_id=" + runId + " dump_files=" + dumpFiles + " frames=" + frames + " aircapture_files=" + airFiles + " logs=" + named.size());
    }

    public static void main(String[] a) {
        if (a.length != 1) { System.err.println("usage: G7ZipVerify <export.zip>"); System.exit(2); }
        File f = new File(a[0]);
        if (!f.isFile()) { System.err.println("not a file: " + f); System.exit(2); }
        Report r = verify(f);
        System.out.print(r.text());
        System.exit(r.ok() ? 0 : 1);
    }
}
