package dev.muns.hengeprobe;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * [G7-EXEC] BootModeProvider plan table: for each boot mode (normal / recovery / auto) an ordered list of NVRAM edit STEPS, or UNSUPPORTED with the missing datum named. Pure data: this class writes nothing and does not call
 * the NVRAM editor (the app must not, see tools/check-g7exec-launcher-source.sh); the dry run on a copy lives in tests and in tools/g7-nvram-edit.py --boot-mode. Twin of boot_mode_plan() in tools/g7-nvram-edit.py: the rendered text is compared byte for byte.
 * NORMAL is the only confirmed mode (no change). RECOVERY has NO confirmed selector on a vma2ap guest (docs/research/boot-mode-nvram-evidence.md, recovery-boot-selection.md); the candidates below are public-source guesses
 * for OFFLINE experiments on a copy and are never used by the launcher. No Android classes.
 */
public final class G7BootModePlan {
    private G7BootModePlan() { }

    public static final String[] MODES = {"normal", "recovery", "auto"};
    public static final String MISSING_RECOVERY = "NVRAM variable (or LocalPolicy/boot-policy field) that makes iBoot of this vma2ap guest pick recoveryOS (rp0=...arm64eBaseSystem.dmg): needs a --nvram-capture log of clone-003 vs a never-Recovery clone, see docs/research/boot-mode-nvram-evidence.md section 6";
    public static final String MISSING_AUTO = "rule that decides recovery vs normal for one restore (needs the recovery selector above plus the state to test, e.g. restore finished / volume present)";

    public static final class Step {
        public final String op, section, name; public final byte[] value;   // value null = delete
        Step(String op, String section, String name, byte[] value) { this.op = op; this.section = section; this.name = name; this.value = value; }
    }

    public static final class Plan {
        public final String status; public final List<Step> steps; public final List<String> lines;
        Plan(String s, List<Step> st, List<String> l) { status = s; steps = st; lines = l; }
        public boolean unsupported() { return "UNSUPPORTED".equals(status); }
        public String render() { StringBuilder b = new StringBuilder(); for (String l : lines) b.append(l).append('\n'); return b.toString(); }
    }

    private static String[] cand(String name) {
        switch (name) {
            case "intel-recovery-boot-mode": return new String[] {"recovery-boot-mode=unused", "https://talk.tidbits.com/t/how-to-reboot-to-recovery-from-the-command-line/10943", "Intel-era macOS only; no evidence it works on Apple silicon/vmapple"};
            case "autoboot-off": return new String[] {"auto-boot=false", "https://eclecticlight.co/2024/07/30/nvram-in-apple-silicon-macs/", "documents the variable only; does NOT select recovery, expected to stop booting (effect on this guest unconfirmed)"};
            case "boot-volume": return new String[] {null, "https://asahilinux.org/docs/fw/boot/", "needs the Recovery volume GPT type UUID:partition UUID:volume group UUID of this clone (datum not available offline); value must be given with --candidate-value"};
            default: return null;
        }
    }
    static final String[] CANDIDATE_NAMES = {"autoboot-off", "boot-volume", "intel-recovery-boot-mode"};   // sorted

    /** Throws IllegalArgumentException for an unknown mode / candidate / missing candidate value (Python: ValueError -> exit 1). */
    public static Plan plan(String mode, String candidate, String candidateValue) {
        if (!Arrays.asList(MODES).contains(mode)) throw new IllegalArgumentException("unknown boot mode '" + mode + "'");
        List<String> l = new ArrayList<>(); List<Step> st = new ArrayList<>();
        if (mode.equals("normal")) {
            if (candidate != null) throw new IllegalArgumentException("normal has no candidates");
            l.add("boot-mode plan: mode=normal status=CONFIRMED-NOOP"); l.add("  no NVRAM change (steps: 0)");
            return new Plan("CONFIRMED-NOOP", st, l);
        }
        if (candidate == null) {
            l.add("boot-mode plan: mode=" + mode + " status=UNSUPPORTED"); l.add("  steps: 0");
            l.add("  missing datum: " + (mode.equals("recovery") ? MISSING_RECOVERY : MISSING_AUTO));
            l.add(mode.equals("recovery") ? "  offline candidates (experiments on a copy only): " + String.join(", ", CANDIDATE_NAMES) : "  offline candidates: none");
            return new Plan("UNSUPPORTED", st, l);
        }
        String[] c = mode.equals("recovery") ? cand(candidate) : null;
        if (c == null) throw new IllegalArgumentException("no candidate '" + candidate + "' for mode " + mode);
        if (c[0] == null) {
            if (candidateValue == null) throw new IllegalArgumentException("candidate " + candidate + " needs --candidate-value (" + c[2] + ")");
            st.add(new Step("set", "system", "boot-volume", candidateValue.getBytes(StandardCharsets.UTF_8)));
        } else {
            int eq = c[0].indexOf('='); st.add(new Step("set", "system", c[0].substring(0, eq), c[0].substring(eq + 1).getBytes(StandardCharsets.UTF_8)));
        }
        l.add("boot-mode plan: mode=" + mode + " candidate=" + candidate + " status=EXPERIMENTAL-UNCONFIRMED"); l.add("  steps: " + st.size());
        for (int i = 0; i < st.size(); i++) { Step s = st.get(i); l.add("  step " + (i + 1) + " " + s.op + " " + s.section + "/" + s.name + (s.value == null ? "" : " len=" + s.value.length)); }
        l.add("  source: " + c[1]); l.add("  caveat: " + c[2]);
        l.add("  the launcher still REFUSES this mode (G7BootMode.CONFIRMED); this plan is for offline copies");
        return new Plan("EXPERIMENTAL-UNCONFIRMED", st, l);
    }

    /** The datum a refused start lacks, for the launcher message. */
    public static String missingDatum(int mode) {
        return mode == G7BootMode.RECOVERY ? MISSING_RECOVERY : mode == G7BootMode.AUTO ? MISSING_AUTO : null;
    }
}
