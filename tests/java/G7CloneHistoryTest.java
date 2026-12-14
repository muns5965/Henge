package dev.muns.hengeprobe;

import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;

public class G7CloneHistoryTest {
    static int failed = 0;
    static void check(String n, boolean ok) { System.out.println((ok ? "PASS " : "FAIL ") + n); if (!ok) failed++; }
    static void log(Path files, long ms, String clone, String body) throws Exception {
        Files.write(files.resolve("g7_cboot_" + ms + ".txt"), ("g7-cboot-start: " + ms + "\nui_runner_vm_clone: clone folder /data/data/x/files/vm/clones/" + clone + " verified (same vm folder)\n" + body).getBytes("UTF-8"));
    }
    public static void main(String[] a) throws Exception {
        Path files = Files.createTempDirectory("hist"), priv = Files.createDirectories(files.resolve("vm"));
        log(files, 1795600000000L, "clone-001", "Supervisor iBootStage1\nEnd of iBootStage2 serial output\ng7-stage: kernel first seen at 40s (estimate)\nui_runner_vm_clone status: pid 1 cmds popped 5 dispatched 5 | frames published 8356 (pvg 0)\nvm_stop_confirmed=1 stop_kind=time-limit disk_flush=ok macos_boot=not-determined\ng7-cboot-exit: 0\n");
        log(files, 1795622923682L, "clone-006", "Supervisor iBootStage1\nEntering iBootStage1 recovery mode, starting command prompt\nui_runner_vm_clone status: pid 1 cmds popped 0 dispatched 0 | frames published 0 (pvg 0)\n");
        // the REAL boot_args lines of 2026-11-29: clone-003 names a BaseSystem.dmg root (196 bytes), clone-004 has an empty command line
        log(files, 1795955737564L, "clone-003", "g7-boot-fb: boot_args tail (INFER: offsets) machineType=0 deviceTreeP=0xfffffe001ba80000 deviceTreeLength=556016 cmdline_len=196 terminated=1 nonprintable=0 shown=196 cmdline=\" rp0=file:///3D3287DE-280D-4619-AAAB-D97469CA9C71/boot/E019/usr/standalone/firmware/arm64eBaseSystem.dmg\"\nui_runner_vm_clone status: pid 1 cmds popped 0 | frames published 265 (pvg 0)\n");
        log(files, 1795955018766L, "clone-004", "g7-boot-fb: boot_args tail (INFER: offsets) machineType=0 deviceTreeP=0xfffffe00173f0000 deviceTreeLength=557200 cmdline_len=0 terminated=1 nonprintable=0 shown=0 cmdline=\"\"\nui_runner_vm_clone status: pid 1 cmds popped 0 | frames published 269 (pvg 0)\n");
        log(files, 1795955000000L, "clone-007", "Supervisor iBootStage1\n");
        G7CloneHistory.Boots b3 = G7CloneHistory.bootsOf(files.toFile(), "clone-003"), b4 = G7CloneHistory.bootsOf(files.toFile(), "clone-004"), b7 = G7CloneHistory.bootsOf(files.toFile(), "clone-007");
        // clone_origins.txt as G7Clone writes it: the LAST line of a name wins; source_state and the copy time are read, never guessed
        Files.write(priv.resolve("clone_origins.txt"), ("clone-003 from=clone-001 source_state=in_progress t=1795900000000\nclone-004 from=install-pair source_state=done t=1795910000000\nclone-004 from=install-pair source_state=in_progress t=1795920000000\nclone-009 from=bogus source_state=done t=1\n").getBytes("UTF-8"));
        String[] o3 = G7Clone.originInfoOf(priv.toFile(), "clone-003"), o4 = G7Clone.originInfoOf(priv.toFile(), "clone-004"), o9 = G7Clone.originInfoOf(priv.toFile(), "clone-009"), o0 = G7Clone.originInfoOf(priv.toFile(), "clone-123");
        check("origin info: from / source_state / time of clone-003", "clone-001".equals(o3[0]) && "in_progress".equals(o3[1]) && "1795900000000".equals(o3[2]));
        check("origin info: the LAST line of a name wins", "install-pair".equals(o4[0]) && "in_progress".equals(o4[1]) && "1795920000000".equals(o4[2]));
        check("origin info: a malformed 'from' and an unknown clone give nothing", o9[0] == null && o9[1] == null && o0[0] == null && o0[2] == null);
        String t3 = G7CloneHistory.originText(o3, null, "done");
        check("origin text names in_progress as an unfinished restore and shows g7_state", t3.contains("in_progress(복원 미완료)") && t3.contains("g7_state done") && t3.contains("복제 기록"));
        check("origin text without any record says so, and the marker's source_state is the fallback", G7CloneHistory.originText(o0, null, "unknown").contains("복제 시각 기록 없음") && G7CloneHistory.originText(o0, null, "unknown").contains("원본 상태 기록 없음") && G7CloneHistory.originText(o0, "done", "done").contains("done(복원 완료)"));
        String bf1 = G7CloneHistory.briefLine(false, null, "done", "11-29 20:15 생성", 19_649_000_000L), bf2 = G7CloneHistory.briefLine(false, null, null, null, -1), bf3 = G7CloneHistory.briefLine(true, "clone-004", null, "12-03 15:40 생성", 33_000_000L), bf4 = G7CloneHistory.briefLine(false, null, "in_progress", "x", 0);
        check("brief line: restore state, real size and made time on one line, no log text", bf1.startsWith("복제 당시 원본: 복원 완료 · 실제 ") && bf1.endsWith("11-29 20:15 생성") && !bf1.contains("\n") && !bf1.contains("부팅 로그"));
        check("brief line: unknown parts are said as unknown, never hidden or shown as 0", bf2.contains("복원 출처 미확인") && bf2.contains("측정 불가") && bf2.contains("생성 시각 모름"));
        check("brief line: COW names its base; an unfinished restore is named", bf3.startsWith("COW · 기준 clone-004") && bf4.startsWith("복제 당시 원본: 복원 미완료"));
        { G7CloneHistory.Boots none = new G7CloneHistory.Boots(), ran = new G7CloneHistory.Boots(); ran.runs = 2; ran.lastMs = 1_700_000_000_000L; ran.lastStop = "timeout";
          String c0 = G7CloneHistory.compactLine(none, 19_649_000_000L, false), c1 = G7CloneHistory.compactLine(ran, -1, true), c2 = G7CloneHistory.compactLine(null, 0, false);
          check("compact row: no boot log says so, plus the real size, on one line", c0.startsWith("부팅 기록 없음 · 실제 ") && !c0.contains("\n") && !c0.contains("측정 불가"));
          check("compact row: last boot time and stop kind, unknown size and a warning are all said", c1.contains("마지막 부팅 ") && c1.contains("종료 timeout") && c1.contains("측정 불가") && c1.contains("주의 있음"));
          check("compact row: nothing about origin or restore (that is in the detail); a missing Boots does not fail", !c0.contains("복원") && !c1.contains("복원") && c2.startsWith("부팅 기록 없음")); }
        String mm = G7CloneHistory.originText(o3, "done", "done");
        check("origin text: two source_state records that differ are both shown and flagged", mm.contains("서로 다름") && mm.contains("clone_origins.txt in_progress") && mm.contains("clone_state.txt done") && !G7CloneHistory.originText(o3, "in_progress", "done").contains("서로 다름"));
        check("recovery wording is about the log, not about the machine", G7CloneHistory.summary(G7CloneHistory.bootsOf(files.toFile(), "clone-001")).contains("복구 모드 문구 미관측") && !G7CloneHistory.summary(G7CloneHistory.bootsOf(files.toFile(), "clone-001")).contains("복구 모드 아님") && G7CloneHistory.summary(G7CloneHistory.bootsOf(files.toFile(), "clone-006")).contains("복구 모드 문구 관측"));
        Path cdq = Files.createDirectories(priv.resolve("clones").resolve("clone-003")); Files.write(cdq.resolve("clone_state.txt"), "state=clone_complete\nsource_state=done\n".getBytes("UTF-8")); Files.write(cdq.resolve("g7_state.txt"), "state=in_progress\n".getBytes("UTF-8"));
        String ml = G7CloneHistory.manifestLines(priv.toFile(), "clone-003");
        check("manifest lines: origin, time, both source_states, agreement NO, g7_state", ml.contains("run_clone_origin=clone-001") && ml.contains("run_clone_copied_at_ms=1795900000000") && ml.contains("origins_txt=in_progress") && ml.contains("clone_state_txt=done") && ml.contains("agree=NO") && ml.contains("g7_state_now=in_progress"));
        check("manifest lines: no clone known / no record say so", G7CloneHistory.manifestLines(priv.toFile(), null).contains("UNKNOWN") && G7CloneHistory.manifestLines(priv.toFile(), "clone-123").contains("no record"));
        // a synthetic GPT disk (512-byte sectors): EFI, APFS 1 MiB, APFS-Recovery 0.5 MiB; the same without the recovery entry; a file that is no disk
        Path gd = Files.createDirectories(files.resolve("gpt")); byte[] img = new byte[512 * 100]; java.nio.ByteBuffer gb = java.nio.ByteBuffer.wrap(img).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        System.arraycopy("EFI PART".getBytes("US-ASCII"), 0, img, 512, 8); gb.putLong(512 + 72, 2); gb.putInt(512 + 80, 4); gb.putInt(512 + 84, 128);
        String[][] types = { {"28732AC11FF8D211BA4B00A0C93EC93B", "EFI"}, {"EF57347C0000AA11AA1100306543ECAC", "main"}, {"7276635200 79AA11AA1100306543ECAC".replace(" ", ""), "rec"} };
        long[][] ext = { {4, 7}, {8, 2055}, {2056, 3079} };
        for (int i = 0; i < 3; i++) { int o = 1024 + i * 128; for (int k = 0; k < 16; k++) img[o + k] = (byte) Integer.parseInt(types[i][0].substring(k * 2, k * 2 + 2), 16); gb.putLong(o + 32, ext[i][0]); gb.putLong(o + 40, ext[i][1]); byte[] nm = types[i][1].getBytes("UTF-16LE"); System.arraycopy(nm, 0, img, o + 56, nm.length); }
        Files.write(gd.resolve("macos_disk.img"), img);
        G7DiskLayout.Layout gl = G7DiskLayout.read(gd.resolve("macos_disk.img").toFile());
        check("GPT: 3 partitions read with type, name and size (APFS 1 MiB, recovery 0.5 MiB)", gl.gpt && gl.parts.size() == 3 && gl.parts.get(1).type.equals(G7DiskLayout.APFS) && gl.parts.get(1).bytes() == 2048L * 512 && gl.parts.get(2).type.equals(G7DiskLayout.APFS_RECOVERY) && gl.parts.get(2).bytes() == 1024L * 512 && gl.parts.get(1).name.equals("main"));
        check("GPT: summary names the recovery container and says APFS volumes are not looked at", G7DiskLayout.summary(gl).contains("복구 컨테이너(APFS-Recovery) 1개 있음") && G7DiskLayout.summary(gl).contains("APFS 안의 볼륨"));
        check("GPT: manifest lines list the partitions and the recovery container", G7DiskLayout.manifest(gl, "clone-x").contains("run_clone_disk_part3=APFS-Recovery") && G7DiskLayout.manifest(gl, "x").contains("recovery_container=present"));
        for (int k = 0; k < 16; k++) img[1024 + 2 * 128 + k] = 0; Files.write(gd.resolve("macos_disk.img"), img);
        check("GPT: without the recovery entry the line says absent in the GPT", G7DiskLayout.summary(G7DiskLayout.read(gd.resolve("macos_disk.img").toFile())).contains("없음") && G7DiskLayout.manifest(G7DiskLayout.read(gd.resolve("macos_disk.img").toFile()), "x").contains("absent in GPT"));
        Files.write(gd.resolve("nodisk.img"), new byte[4096 * 3]);
        check("GPT: a file without a GPT is reported as unreadable, a missing file too, nothing is guessed", !G7DiskLayout.read(gd.resolve("nodisk.img").toFile()).gpt && G7DiskLayout.summary(G7DiskLayout.read(gd.resolve("nodisk.img").toFile())).contains("읽지 못함") && !G7DiskLayout.read(gd.resolve("none.img").toFile()).gpt);
        Path cdm = Files.createDirectories(files.resolve("cdm")); Files.write(cdm.resolve("clone_state.txt"), "state=clone_complete\nsource_state=done\nlogical_disk_bytes=1\n".getBytes("UTF-8"));
        check("marker source_state is read from clone_state.txt", "done".equals(G7Clone.markerSourceState(cdm.toFile())) && G7Clone.markerSourceState(files.resolve("nope").toFile()) == null);
        check("clone-003: the BaseSystem.dmg root in the kernel command line is read (196 bytes)", b3.cmdlineLen == 196 && b3.baseSystemBoot && G7CloneHistory.summary(b3).contains("BaseSystem.dmg 루트") && G7CloneHistory.summary(b3).contains("확정 못 함"));
        check("clone-004: an empty command line is read as such, not as a BaseSystem boot", b4.cmdlineLen == 0 && !b4.baseSystemBoot && G7CloneHistory.summary(b4).contains("커널 인자 없음"));
        check("a log without any boot_args line says the command line was not logged", b7.cmdlineLen == -1 && !b7.baseSystemBoot && G7CloneHistory.summary(b7).contains("커널 인자 기록 없음"));
        log(files, 1795622999999L, "clone-001", "Supervisor iBootStage1\nui_runner_vm_clone status: pid 1 cmds popped 0 | frames published 12 (pvg 0)\n");
        Files.write(files.resolve("g7_cboot_1795623000000.txt"), "no clone line in this one frames published 99999".getBytes());
        G7CloneHistory.Boots b1 = G7CloneHistory.bootsOf(files.toFile(), "clone-001"), b6 = G7CloneHistory.bootsOf(files.toFile(), "clone-006"), b2 = G7CloneHistory.bootsOf(files.toFile(), "clone-002");
        check("clone-001: 2 runs, stage2 and kernel estimate from an earlier run, max frames and gpu cmds over runs", b1.runs == 2 && b1.stage2 && b1.kernelEstimate && b1.maxFrames == 8356 && b1.maxGpuCmds == 5);
        check("clone-001: the last run was not a recovery run", !b1.recoveryLast && !b1.recoveryEver);
        check("clone-006: recovery mode, no stage 2, no kernel, nothing from a log without a clone line", b6.runs == 1 && b6.recoveryLast && b6.recoveryEver && !b6.stage2 && !b6.kernelEstimate && b6.maxFrames == 0);
        check("clone-002: no log = no runs, text says unknown, never good", b2.runs == 0 && G7CloneHistory.summary(b2).contains("미확인"));
        String s6 = G7CloneHistory.summary(b6), s1 = G7CloneHistory.summary(b1);
        check("summary names recovery for 006; kernel is called an estimate; macOS boot is 'not confirmed' for 001", s6.contains("복구 모드") && s1.contains("추정") && s1.contains("확인 안 됨"));
        // label: origin + size from the marker, date from the marker file
        Path cd = Files.createDirectories(priv.resolve("clones").resolve("clone-001"));
        Files.write(cd.resolve("clone_state.txt"), "state=clone_complete\nsource_state=in_progress\nlogical_disk_bytes=5\nallocated_bytes=1048576\nmembers=3\necid_tag=none\n".getBytes());
        Files.write(priv.resolve("clone_origins.txt"), "clone-001 from=install-pair source_state=in_progress t=1\n".getBytes());
        String lab = G7CloneHistory.label(files.toFile(), priv.toFile(), cd.toFile());
        check("label: name, made, origin, real size, boot summary", lab.startsWith("clone-001\n") && lab.contains("생성") && lab.contains("출처 설치 쌍") && lab.contains("실제") && lab.contains("저장된 부팅 로그 2회"));
        Files.delete(priv.resolve("clone_origins.txt"));
        check("label without an origin record says so", G7CloneHistory.label(files.toFile(), priv.toFile(), cd.toFile()).contains("출처 기록 없음"));
        // regression (crash 21:25 / 21:51, OutOfMemoryError "Required array size too large"): a COW folder holds disk images; allocatedOf must never read them whole
        File big = files.resolve("huge.img").toFile();
        try (java.io.RandomAccessFile rf = new java.io.RandomAccessFile(big, "rw")) { rf.setLength(3L * 1024 * 1024 * 1024); }   // sparse 3 GiB (> int range for readAllBytes)
        check("allocatedOf of a multi-GiB file is unknown, not an out-of-memory crash", G7CloneHistory.allocatedOf(big) == -1);
        File small = files.resolve("m.txt").toFile(); Files.write(small.toPath(), "x=1\nallocated_bytes=12345\n".getBytes());
        check("allocatedOf of a small marker still reads the value", G7CloneHistory.allocatedOf(small) == 12345);
        check("allocatedOf of a folder or a missing file is unknown", G7CloneHistory.allocatedOf(files.toFile()) == -1 && G7CloneHistory.allocatedOf(new File(files.toFile(), "nope")) == -1);
        // regression: a COW folder with huge sparse images, a small state file, a corrupt marker, next to a raw clone: listing reads no file content and allocates nothing in proportion to size
        File cow = files.resolve("vm/clones/clone-cow").toFile(); cow.mkdirs();
        for (String n : new String[] {"macos_disk.cow", "macos_disk.big"}) try (java.io.RandomAccessFile rf = new java.io.RandomAccessFile(new File(cow, n), "rw")) { rf.setLength(n.endsWith("cow") ? 128L * 1024 * 1024 * 1024 : 3L * 1024 * 1024 * 1024); }
        Files.write(new File(cow, G7Storage.COW_MARKER).toPath(), "base=clone-001\n".getBytes());
        Files.write(new File(cow, "corrupt.txt").toPath(), new byte[] {(byte) 0xff, (byte) 0xfe, 0, 1});
        new File(cow, "subdir").mkdirs();
        final int[] sized = {0};
        G7CloneHistory.sizer = null;
        check("no sizer: the folder size is unknown (-1), never 0", G7CloneHistory.allocatedDir(cow) == -1);
        check("no sizer: the pick-list line says 측정 불가", G7CloneHistory.briefLine(true, "clone-001", null, null, G7CloneHistory.allocatedDir(cow)).contains("측정 불가") && G7CloneHistory.label(files.toFile(), priv.toFile(), cow).contains("측정 불가"));
        G7CloneHistory.sizer = f -> { sized[0]++; return 4096L * (f.getName().endsWith(".cow") ? 1000 : 1); };
        check("with a sizer: sum of the regular files' allocated bytes (sub-folders skipped), no content read", G7CloneHistory.allocatedDir(cow) == 4096L * 1000 + 4096L * 3 && sized[0] == 4);
        String brief = G7CloneHistory.briefLine(true, "clone-001", null, null, G7CloneHistory.allocatedDir(cow));
        check("COW row text shows the measured size", brief.contains("COW") && brief.contains("실제") && !brief.contains("측정 불가"));
        check("COW label and raw label both build without reading images", G7CloneHistory.label(files.toFile(), priv.toFile(), cow).contains("COW") && G7CloneHistory.label(files.toFile(), priv.toFile(), cd.toFile()).startsWith("clone-001"));
        G7CloneHistory.sizer = f -> { throw new java.io.IOException("stat failed"); };
        check("a size query failure makes the whole folder 측정 불가 (not a partial number shown as exact)", G7CloneHistory.allocatedDir(cow) == -1);
        G7CloneHistory.sizer = null;
        File bad = files.resolve("bad.txt").toFile(); Files.write(bad.toPath(), new byte[] {(byte) 0xff, 0, 0x41});
        check("a corrupt or missing state file is unknown", G7CloneHistory.allocatedOf(bad) == -1 && G7CloneHistory.allocatedOf(new File(cow, "none")) == -1);
        System.out.println(failed == 0 ? "G7CLONEHISTORY OK" : "G7CLONEHISTORY FAILED " + failed);
        System.exit(failed == 0 ? 0 : 1);
    }
}
