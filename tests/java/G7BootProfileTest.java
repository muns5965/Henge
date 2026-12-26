package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.util.*;

/** The single definition of the boot settings (APP-001 / APP-004): a new installation, an update of an existing one, presets, comparison, log lines, and the recommended values against the REAL environment builder. JVM only: no dialog, no device. */
public final class G7BootProfileTest {
    static int fail;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) fail++; }
    static final class Box implements G7BootProfile.Field { String v; Runnable after; Box(String v) { this.v = v; } public String get() { return v; } public void set(String x) { v = x; if (after != null) after.run(); } }
    static LinkedHashMap<String, G7BootProfile.Field> controls(String start) { LinkedHashMap<String, G7BootProfile.Field> m = new LinkedHashMap<>(); for (String k : G7BootProfile.keys()) m.put(k, new Box(start)); return m; }

    public static void main(String[] a) throws Exception {
        Map<String, String> r = G7BootProfile.recommended();
        // the values the baseline run was asked to use, written out here independently of the table
        String[][] want = {{"ram", "2048"}, {"gx", "1"}, {"f53m", "1"}, {"y541", "1"}, {"gd", "1"}, {"wb", "1"}, {"mrc", "0"}, {"jrc", "0"}, {"de", "0"}, {"vbl", "0"}, {"wsc", "1"}, {"tsc", "1"}, {"f53", "0"}, {"limit", "300"}, {"cdc", "0"}, {"bea", "1"}, {"vk", "0"}};
        for (String[] w : want) check("recommended " + w[0] + "=" + w[1], w[1].equals(r.get(w[0])));
        boolean valid = new HashSet<>(G7BootProfile.keys()).size() == G7BootProfile.keys().size(); for (String k : r.keySet()) if (!G7BootProfile.valid(k, r.get(k))) valid = false;
        check("keys are unique and every recommended value is an allowed one", valid);
        int fp = G7BootProfile.pack(r).hashCode();
        check("version 1 = this set of values (changing a value needs a new VERSION and a new fingerprint here): " + fp, G7BootProfile.VERSION == 1 && fp == FP);

        // new installation
        G7BootProfile.Plan p = G7BootProfile.planFor(null, 0, false, null, new HashMap<>());
        check("new installation: the recommendation, no custom profile, no message", !p.custom && p.updated && p.values.equals(r) && p.customPack == null && p.note.isEmpty());
        p = G7BootProfile.planFor(G7BootProfile.ID, 1, false, null, new HashMap<>());
        check("second open: still the recommendation, nothing announced", !p.custom && !p.updated && p.values.equals(r) && p.note.isEmpty());

        // update from an app without profiles: its remembered choices become the custom profile, the recommendation applies
        Map<String, String> old = new HashMap<>(); old.put("gnc", "1"); old.put("cpu", "4"); old.put("ram", "3072"); old.put("loglvl", "bogus");
        p = G7BootProfile.planFor(null, 0, false, null, old);
        Map<String, String> own = G7BootProfile.unpack(p.customPack);
        check("update from an app without profiles: the recommendation applies and says so", !p.custom && p.updated && p.values.equals(r) && !p.note.isEmpty());
        check("... the old choices are kept as the custom profile (an invalid one is dropped)", "1".equals(own.get("gnc")) && "4".equals(own.get("cpu")) && "3072".equals(own.get("ram")) && "info".equals(own.get("loglvl")));
        check("... and what the old app did not remember keeps the old defaults (fmt53 off, 15 minutes, no write shadow)", "0".equals(own.get("f53m")) && "900".equals(own.get("limit")) && "0".equals(own.get("wsc")) && "0".equals(own.get("tsc")));

        // the person's own profile, then an app update with a newer recommendation
        G7BootProfile.Plan c = G7BootProfile.planFor(G7BootProfile.ID, 1, true, p.customPack, old);
        check("the custom profile stays selected while the recommendation is unchanged", c.custom && !c.updated && "3072".equals(c.values.get("ram")));
        for (Object[] s : new Object[][] {{G7BootProfile.ID, 0}, {G7BootProfile.ID, 2}, {"earlier-profile", 1}}) {
            c = G7BootProfile.planFor((String) s[0], (Integer) s[1], true, p.customPack, old);
            check("app update (seen " + s[0] + " v" + s[1] + "): the new recommendation applies, the custom profile is untouched", !c.custom && c.updated && c.values.equals(r) && p.customPack.equals(c.customPack));
        }
        check("unknown and invalid stored values are dropped, missing ones take the recommendation", G7BootProfile.unpack("nosuch=1;ram=9999;gx=0;junk").equals(with(r, "gx", "0")));
        check("the NVRAM pre-seed and the export-only switch are never stored", !G7BootProfile.pack(G7BootProfile.forStorage(with(with(r, "nvp", "1"), "bec", "1"))).matches(".*(nvp|bec)=1.*"));

        // applying to controls
        LinkedHashMap<String, G7BootProfile.Field> ctl = controls("1");
        check("apply sets every control, from any starting state", G7BootProfile.apply(r, ctl).isEmpty() && G7BootProfile.collect(ctl).equals(r) && G7BootProfile.diff(G7BootProfile.collect(ctl)).isEmpty());
        ctl.remove("tsc"); check("a setting without a control is reported, not ignored", G7BootProfile.apply(r, ctl).equals(Arrays.asList("tsc")) && !G7BootProfile.diff(G7BootProfile.collect(ctl)).isEmpty());
        ctl = controls("0"); { final Box w = (Box) ctl.get("wsc"); ((Box) ctl.get("jrc")).after = () -> w.v = "0"; }
        check("a control that another control changes back is reported", G7BootProfile.apply(r, ctl).equals(Arrays.asList("wsc")));
        boolean each = true; for (String k : r.keySet()) if (G7BootProfile.diff(with(r, k, "zz")).size() != 1) each = false;
        check("a difference in any single setting is found", each);

        // presets and comparison runs
        for (G7BootProfile.Preset q : G7BootProfile.presets()) { boolean ok = true; for (String k : q.set.keySet()) ok &= G7BootProfile.valid(k, q.set.get(k)); check("preset values are allowed: " + q.name, ok); }
        LinkedHashMap<String, String> lng = G7BootProfile.presets().get(3).set;
        check("long-run preset: no limit, internet on, audit / diagnostics off, driver, JIT, RAM, USB mode, write-back untouched", "0".equals(lng.get("limit")) && "1".equals(lng.get("gnc")) && "0".equals(lng.get("wa")) && "0".equals(lng.get("dd")) && "0".equals(lng.get("wsc")) && "info".equals(lng.get("loglvl")) && "2".equals(lng.get("cpu"))
                && "0".equals(lng.get("wbd")) && "0".equals(lng.get("dv")) && "0".equals(lng.get("ln")) && "0".equals(lng.get("fps")) && !lng.containsKey("vk") && !lng.containsKey("jit") && !lng.containsKey("ram") && !lng.containsKey("usb") && !lng.containsKey("wb"));
        check("a comparison run differs from the recommendation in exactly the named setting", G7BootProfile.diff(G7BootProfile.contrast("x", "mrc", "1").set).size() == 1);
        boolean threw = false; try { G7BootProfile.contrast("x", "mrc", "0"); } catch (IllegalArgumentException e) { threw = true; } check("a comparison that changes nothing is refused", threw);

        // the recommendation against the environment the launcher really builds (G7CloneBoot.lagfxEnv), then with one switch wrong at a time
        File files = Files.createTempDirectory("prof").toFile();
        G7CloneBoot.gpuExec = true; G7CloneBoot.computeExp = true; G7CloneBoot.gpuWritebackMode = 1; G7CloneBoot.fmt53Mode = 1; G7CloneBoot.rgb541Mode = 1; G7CloneBoot.writeShadow = true; G7CloneBoot.tlbiSyncSingle = true; G7CloneBoot.drawDiag = true; G7CloneBoot.gpuDumpDir = new File(files, "dump");
        check("recommended switches: chosen = built", verify(r, files, "2048", "300").isEmpty());
        G7CloneBoot.fmt53Mode = 0; List<String> bad = verify(r, files, "2048", "300"); check("fmt53 not passed on: found " + bad, bad.size() == 1 && bad.get(0).contains("LAGFX_FMT53_UINTVIEW")); G7CloneBoot.fmt53Mode = 1;
        G7CloneBoot.writeShadow = false; check("write shadow not passed on: found", verify(r, files, "2048", "300").size() == 1); G7CloneBoot.writeShadow = true;
        G7CloneBoot.mappedRelease = true; check("a switch that must be OFF but is ON: found", verify(r, files, "2048", "300").size() == 1); G7CloneBoot.mappedRelease = false;
        G7CloneBoot.tlbiSyncSingle = false; check("TLB sync not passed on: found", verify(r, files, "2048", "300").size() == 1); G7CloneBoot.tlbiSyncSingle = true;
        G7CloneBoot.gpuWritebackMode = 2; check("deferred instead of immediate write-back: found", verify(r, files, "2048", "300").size() == 1); G7CloneBoot.gpuWritebackMode = 1;
        G7CloneBoot.gpuDumpDir = null; check("shader store not passed on: found", verify(r, files, "2048", "300").size() == 1); G7CloneBoot.gpuDumpDir = new File(files, "dump");
        check("other RAM and run time on the command line: found", verify(r, files, "3072", "900").size() == 2);

        List<String> log = G7BootProfile.logLines(r, new ArrayList<>());
        check("run log: profile, version and all values", log.size() == 2 && log.get(0).equals("g7-profile: id=" + G7BootProfile.ID + " version=1 base=" + G7BootProfile.ID + " differs=0 applied_mismatch=0") && log.get(1).split(" ").length == G7BootProfile.keys().size() + 1);
        log = G7BootProfile.logLines(with(r, "ram", "3072"), bad);
        check("run log: a changed setting and a mismatch are named", log.get(0).contains("id=custom") && log.get(0).contains("differs=1 applied_mismatch=1") && log.get(2).startsWith("g7-profile-diff: ") && log.get(3).startsWith("g7-profile-MISMATCH: "));
        System.out.println(fail == 0 ? "ALL PASS G7BootProfileTest" : "FAILED " + fail); if (fail != 0) System.exit(1);
    }
    static final int FP = -427972988;
    static LinkedHashMap<String, String> with(Map<String, String> m, String k, String v) { LinkedHashMap<String, String> c = new LinkedHashMap<>(m); c.put(k, v); return c; }
    static List<String> verify(Map<String, String> v, File files, String ram, String sec) throws Exception {
        Thread.sleep(3);   // the dump folder name has milliseconds and must be new
        List<String> cmd = new ArrayList<>(Arrays.asList("/x/libg7cloneboot.so", "--shm", files.getPath() + "/g7_cloneboot.shm", "--rom", "/r", "--seconds", sec, "--ram-mb", ram, "--cpus", "2", "--disk-vectored", "0", "--jit-mb", "256", "--usb-mode", "0", "--usb-tablet"));
        Map<String, String> env = new HashMap<>(); G7CloneBoot.lagfxEnv(env, cmd); return G7BootProfile.verify(v, env, cmd);
    }
}
