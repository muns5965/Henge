package dev.muns.hengeprobe;

public class G7RecoveryStagesTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    public static void main(String[] a) {
        String h = "02BEDC0774023C1501C8A09C12B86DFF2063F72CAED18CA59A3D6BFAF78503B957910397DE854FB9611B799C1682CEBA";
        String rec = "g7-boot-fb: boot_args tail x cmdline=\"rp0=file:///3D3287DE-280D-4619-AAAB-D97469CA9C71/boot/" + h + "/usr/standalone/firmware/arm64eBaseSystem.dmg rd=md0\"\ng7-alive: t=20s guest_blocks=cpu0:5\ng7-frame: class=solid nonblack_pct=99\n";
        String t = G7RecoveryStages.analyze(rec, "02BEDC07");
        check("System Recovery shaped target recognised", t.contains("target_class=System-Recovery-shaped") && t.contains("rp0_boot_hash=" + h) && t.contains("rp0_is_basesystem=yes"));
        check("expected hash prefix matches", t.contains("matches_rp0_hash=yes"));
        check("no panic line", t.contains("panic_lines=0") && t.contains("last_frame=g7-frame: class=solid"));
        String n = G7RecoveryStages.analyze("g7-boot-fb: boot_args tail x cmdline=\"rp0=file:///A0000002-0000-0000-0000-000000000003/boot/50C967CF00112233/usr/standalone/firmware/arm64eBaseSystem.dmg\"\n", "02BEDC07");
        check("another UUID is labelled as such and the hash does not match", n.contains("basesystem-root-other-uuid") && n.contains("matches_rp0_hash=no"));
        String nr = G7RecoveryStages.analyze("g7-boot-fb: boot_args tail x cmdline=\"-v\"\n", null);
        check("a cmdline without rp0 is normal-boot-shaped", nr.contains("no-rp0") && nr.contains("rp0_is_basesystem=no") && !nr.contains("expected_hash_prefix"));
        String p = G7RecoveryStages.analyze("hengevm: cpu 0 pc sample #1 panic\nPanic: rootvp failed\n", null);
        check("no cmdline is stated and a panic is counted (cpu sample lines are not panics)", p.contains("cmdline_logged=no") && p.contains("panic_lines=1") && p.contains("no-kernel-cmdline"));
        check("null log does not crash", G7RecoveryStages.analyze(null, null).contains("cmdline_logged=no"));
        String real = "g7-boot-fb: boot_args tail (INFER) machineType=0 cmdline_len=218 terminated=1 cmdline=\" -rootdmg-ramdisk root-dmg=file:///67A17420-91D0-487B-95B9-87773AA78C4D/boot/50C967CF43E03A0743D1000FF5D72689C4C62294CB3B1743111BE42B600C96A00ABAE12AD2CD9351921C4F0D426F2735/usr/standalone/firmware/arm64eBaseSystem.dmg\"\nui_runner_vm_clone VERDICT: vm_stop_confirmed=1 guest_panic=0 outcome=host-stop\n";
        String rr = G7RecoveryStages.analyze(real, "50C967CF");
        check("real clone-005 R3 line: root-dmg= form gives UUID and boot hash, another UUID than the reviewer's Recovery one", rr.contains("rp0_uuid=67A17420-91D0-487B-95B9-87773AA78C4D") && rr.contains("rp0_boot_hash=50C967CF43E0") && rr.contains("basesystem-root-other-uuid") && rr.contains("matches_rp0_hash=yes"));
        check("guest_panic=0 is not a panic", rr.contains("panic_lines=0"));
        check("the limits are always stated", t.contains("limits:"));
        System.exit(failed == 0 ? 0 : 1);
    }
}
