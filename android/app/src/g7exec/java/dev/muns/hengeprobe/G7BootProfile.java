package dev.muns.hengeprobe;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * The ONE definition of the boot settings (APP-001): every option of the boot dialog with its recommended value, the presets, the reset, the comparison before a start, the check of the environment and command line that were
 * really built, and the log lines all come from the table below. Pure Java (no Android classes), tested by tests/java/G7BootProfileTest.java.
 * Changing what a test run should use = change SPEC (and VERSION): an updated app then applies the new recommendation by itself once and keeps the person's own values as the custom profile. No disk, AUX, NVRAM or clone file is
 * touched by anything here.
 */
final class G7BootProfile {
    private G7BootProfile() { }

    static final String ID = "boot005-baseline", NAME = "최신 권장 설정", CUSTOM_NAME = "사용자 지정";
    /** Raise with every change of a recommended value (tests/java/G7BootProfileTest pins the fingerprint of the values, so a change without a new version fails). */
    static final int VERSION = 1;

    /** A control of the dialog (or a stand-in in a test). Values are the strings of SPEC: "0"/"1" for a switch, the meaning (not a list position) where there is one. */
    interface Field { String get(); void set(String v); }

    /** key, label, recommended value, allowed values (space separated; "*" = any text) */
    private static final String[][] SPEC = {
        {"gx", "GPU 실제 실행", "1", "0 1"}, {"cpc", "Compute 실행", "1", "0 1"}, {"wb", "화면 되쓰기", "1", "0 1 2"}, {"f53m", "fmt53 정수 뷰", "1", "0 1 2"}, {"y541", "541 처리", "1", "0 1 2"},
        {"gd", "셰이더·파이프라인 저장", "1", "0 1"}, {"dd", "그리기별 진단", "1", "0 1"}, {"wsc", "쓰기 섀도 장부", "1", "0 1"}, {"tsc", "TLB 무효화 동기화", "1", "0 1"}, {"mrc", "해제 전달", "0", "0 1"}, {"jrc", "JIT 메모리 반환", "0", "0 1"},
        {"de", "디스플레이 이벤트(VBL)", "0", "0 1"}, {"vbl", "VBL 실험", "0", "0 tick_none bit3_once swap_no_or2 bit3_on_enable upstream"}, {"f53", "fmt53 하위 16비트 half", "0", "0 1"},
        {"ram", "게스트 RAM(MiB)", "2048", "2048 3072 4096"}, {"cpu", "게스트 vCPU", "2", "2 4"}, {"jit", "JIT 크기(MiB)", "256", "64 128 256 384 512 768"}, {"limit", "실행 시간(초)", "300", "180 300 600 900 1800 3600 0"},
        {"usb", "USB 모드", "0", "0 1 2 3 4"}, {"utc", "USB 태블릿 포인터", "1", "0 1"}, {"gnc", "게스트 인터넷", "0", "0 1"}, {"vk", "Vulkan 드라이버", "0", "*"}, {"disp", "화면 크기", "0", "0 1 2"}, {"fps", "화면 갱신 속도", "0", "0 1 2 3"},
        {"bea", "부팅 전후 환경 자동 기록", "1", "0 1"}, {"bec", "부팅 환경만 내보내기", "0", "0 1"},
        {"loglvl", "로그 수준", "info", "info trace warn"}, {"wbd", "되쓰기 범위", "0", "0 1 2 3"}, {"wa", "되쓰기 감사", "0", "0 1"}, {"ln", "장치 잠금 축소", "0", "0 1 2 3"}, {"dv", "디스크 I/O 방식", "0", "0 1"},
        {"alg", "렌더 경로", "0", "0 1 2"}, {"gp", "GPU 기능 프로필", "0", "*"},
        {"cdc", "Render Replay 캡처", "0", "0 1"}, {"cdcfrom", "캡처 시작 draw", "0", "0 120 250 380"}, {"cdcpass", "캡처 패스 창", "0", "0 1 2 3"}, {"cdcasync", "캡처 비동기 기록", "0", "0 1"},
        {"fdc", "최종 합성 덤프", "0", "0 1"}, {"nac", "NaN 추적", "0", "0 1"}, {"ndc", "draw별 NaN", "0", "0 1"}, {"gwc", "30초 공백 관찰", "0", "0 1"}, {"vcc", "VTMTS 캡처", "0", "0 1"}, {"vkc", "VTMTS 끄기", "0", "0 1"}, {"vmc", "VTMTS 여백 캡처", "0", "0 1"},
        {"rbc", "독립 readback", "0", "0 1"}, {"wvc", "write-back 검증", "0", "0 1"}, {"gac", "Gamma LUT", "0", "0 1"}, {"rca", "렌더 캐시 수정 A 끄기", "0", "0 1"}, {"rcb", "렌더 캐시 수정 B 끄기", "0", "0 1"}, {"dtc", "drop-task 해석 실험", "0", "0 1"},
        {"mlc", "MSAA 페치 강제", "0", "0 1"}, {"nrc", "Raster-order 끄기", "0", "0 1"}, {"ldc", "예전 셰이더 변환", "0", "0 1"}, {"f9c", "정점 형식 9 RGBA", "0", "0 1"}, {"suc", "Uber 건너뛰기", "0", "0 1"}, {"dmc", "Dispatch 상한 256", "0", "0 1"},
        {"qrc", "격리 기록", "0", "0 1"}, {"qac", "격리 적용", "0", "0 1"}, {"qxc", "격리 목록 초기화", "0", "0 1"}, {"prc", "-13 자동 재시도", "0", "0 1"}, {"pra", "근사 변형 허용", "0", "0 1"}, {"umo", "쓰기 마스크 보정 끄기", "0", "0 1"}, {"dlc", "DontCare LOAD", "0", "0 1"}, {"dcc", "DontCare CLEAR", "0", "0 1"},
        {"pcc", "파이프라인 캐시 파일", "0", "0 1"}, {"pac", "파이프라인 비동기", "0", "0 1"}, {"pch", "채널별 보류", "0", "0 1"}, {"ssc", "SSA 승격", "0", "0 1"}, {"jex", "JIT 정확 통계", "0", "0 1"}, {"jpk", "정확 통계 한도", "100", "100 150 200 0"},
        {"pat", "화면 시험 패턴", "0", "0 1"}, {"nvp", "NVRAM 사전 설정", "0", "0 1"}, {"nvc", "NVRAM 변수 캡처", "0", "0 1"}, {"fb0c", "초기 프레임버퍼 관찰", "0", "0 1"}, {"ffc", "빠른 화면 게시", "0", "0 1"}, {"shc", "화면 이력 저장", "0", "0 1"}, {"fcc", "프레임 캡처", "0", "0 1"},
        {"hlc", "마지막 화면 유지", "0", "0 1"}, {"poc", "호스트 포인터 표시", "0", "0 1"}, {"xic", "xHCI 인터럽터 0", "0", "0 1"}, {"aau", "게스트 소리", "0", "0 1"}, {"dmm", "물리 화면 크기 400x300", "0", "0 1"}, {"injfast", "입력 빠른 처리", "0", "0 1"}, {"injtap", "키 탭 전달 확인", "0", "0 1"},
    };

    static List<String> keys() { List<String> l = new ArrayList<>(); for (String[] s : SPEC) l.add(s[0]); return l; }
    private static String[] spec(String k) { for (String[] s : SPEC) if (s[0].equals(k)) return s; return null; }
    static String label(String k) { String[] s = spec(k); return s == null ? k : s[1]; }
    static boolean valid(String k, String v) { String[] s = spec(k); return s != null && v != null && v.length() <= 80 && v.matches("[A-Za-z0-9._:-]+") && ("*".equals(s[3]) || Arrays.asList(s[3].split(" ")).contains(v)); }

    /** What a test run uses now. */
    static LinkedHashMap<String, String> recommended() { LinkedHashMap<String, String> m = new LinkedHashMap<>(); for (String[] s : SPEC) m.put(s[0], s[2]); return m; }
    /** The base of the presets: the recommendation without the test-only diagnostics, 15 minutes. */
    static LinkedHashMap<String, String> general() { LinkedHashMap<String, String> m = recommended(); m.put("wsc", "0"); m.put("tsc", "0"); m.put("limit", "900"); return m; }

    /** A preset: only the settings it names are changed (what is missing keeps the person's choice). */
    static final class Preset { final String name, text; final LinkedHashMap<String, String> set; Preset(String n, String t, LinkedHashMap<String, String> s) { name = n; text = t; set = s; } }
    private static Preset preset(String name, String text, String over, String keep) {
        LinkedHashMap<String, String> m = general();
        for (String kv : over.split(" ")) if (!kv.isEmpty()) m.put(kv.substring(0, kv.indexOf('=')), kv.substring(kv.indexOf('=') + 1));
        for (String k : keep.split(" ")) m.remove(k);
        return new Preset(name, text, m);
    }
    static List<Preset> presets() {
        return Arrays.asList(
            preset("일반 실행용", "권장 설정에서 시험용 진단(쓰기 섀도·TLB 동기화)만 끔, 실행 15분. 게스트 인터넷 선택은 유지", "", "gnc"),
            preset("경량(진단 끔)", "일반 실행용에서 그리기별 진단과 셰이더 저장도 끔", "dd=0 gd=0", "gnc"),
            preset("화면·입력 시험용", "일반 실행용 + 화면·입력 항목 켜짐, USB 모드 포트 탐침, 실행 5분", "ffc=1 xic=1 shc=1 usb=2 limit=300", "gnc"),
            preset("장시간 실행(제한 없음·게스트 인터넷 켜짐)", "설치·복원을 시작하지 않음. 게스트 인터넷 켜짐, 진단 꺼짐, 실행 시간 제한 없음. 드라이버·JIT·RAM·복제본·USB 모드·되쓰기는 그대로", "dd=0 gd=0 gnc=1 limit=0", "usb jit vk vbl jpk ram wb"),
            preset("GPU 진단용", "일반 실행용 + 화면 이력 저장", "shc=1", "gnc"));
    }
    /** A comparison run = the recommendation with exactly the named changes (one variable at a time). None is offered while the baseline result is open; add one here when a comparison is agreed. */
    static Preset contrast(String name, String key, String value) {
        if (!valid(key, value) || value.equals(recommended().get(key))) throw new IllegalArgumentException(key + "=" + value);
        LinkedHashMap<String, String> m = recommended(); m.put(key, value);
        return new Preset(name, label(key) + ": " + recommended().get(key) + " → " + value + " (나머지는 권장값)", m);
    }

    /** Applies the named values to the controls, in table order. Returns the settings that did not take the value (no such control, or it refused): empty = all applied. */
    static List<String> apply(Map<String, String> values, Map<String, Field> controls) {
        List<String> bad = new ArrayList<>();
        for (String k : keys()) {
            String v = values.get(k); if (v == null) continue;
            Field f = controls.get(k);
            try { if (f == null) { bad.add(k); continue; } f.set(v); } catch (RuntimeException e) { bad.add(k); }
        }
        for (String k : keys()) { String v = values.get(k); Field f = controls.get(k); if (v != null && f != null && !bad.contains(k) && !v.equals(f.get())) bad.add(k); }   // a later control may have changed an earlier one
        return bad;
    }
    static LinkedHashMap<String, String> collect(Map<String, Field> controls) { LinkedHashMap<String, String> m = new LinkedHashMap<>(); for (String k : keys()) { Field f = controls.get(k); m.put(k, f == null ? "?" : f.get()); } return m; }

    /** Settings of `now` that differ from the recommendation, as "label: recommended → now". */
    static List<String> diff(Map<String, String> now) {
        List<String> d = new ArrayList<>(); Map<String, String> r = recommended();
        for (String k : keys()) if (!r.get(k).equals(now.get(k))) d.add(label(k) + ": 권장 " + r.get(k) + " → 현재 " + now.get(k));
        return d;
    }

    /* ---- what is remembered ---- */
    /** The two settings that are never stored, not even in the custom profile: the one that writes the NVRAM before a boot and the one that starts no machine. */
    static LinkedHashMap<String, String> forStorage(Map<String, String> m) { LinkedHashMap<String, String> r = new LinkedHashMap<>(m); r.put("nvp", "0"); r.put("bec", "0"); return r; }
    static String pack(Map<String, String> m) { StringBuilder b = new StringBuilder(); for (String k : keys()) if (valid(k, m.get(k))) b.append(b.length() > 0 ? ";" : "").append(k).append('=').append(m.get(k)); return b.toString(); }
    /** Unknown settings and values an older or newer app wrote are dropped; what is missing takes the recommendation (new settings of an updated app). */
    static LinkedHashMap<String, String> unpack(String s) {
        LinkedHashMap<String, String> m = recommended();
        if (s != null) for (String kv : s.split(";")) { int e = kv.indexOf('='); if (e > 0 && valid(kv.substring(0, e), kv.substring(e + 1))) m.put(kv.substring(0, e), kv.substring(e + 1)); }
        return m;
    }
    /** The decision when the app opens. custom / customPack: the person's own values (null = none); note: one sentence for the screen, "" = nothing happened. */
    static final class Plan {
        final boolean custom, updated; final LinkedHashMap<String, String> values; final String customPack, note;
        Plan(boolean c, boolean u, LinkedHashMap<String, String> v, String p, String n) { custom = c; updated = u; values = v; customPack = p; note = n; }
        String title() { return custom ? CUSTOM_NAME : NAME + " v" + VERSION; }
    }
    /**
     * seenId / seenVersion: the recommendation this installation last applied (null / 0 = never: a new installation or an update from an app without profiles). legacy: the values such an older app remembered (null or empty = none).
     * A recommendation that was not seen yet is applied by itself; the person's own values stay stored as the custom profile and can be chosen again.
     */
    static Plan planFor(String seenId, int seenVersion, boolean customMode, String customPack, Map<String, String> legacy) {
        boolean seen = ID.equals(seenId) && seenVersion == VERSION, first = seenId == null;
        String own = customPack != null && !customPack.isEmpty() ? customPack : null;
        if (first && own == null && legacy != null && !legacy.isEmpty()) { LinkedHashMap<String, String> m = oldAppDefaults(); for (Map.Entry<String, String> e : legacy.entrySet()) if (valid(e.getKey(), e.getValue())) m.put(e.getKey(), e.getValue()); own = pack(m); }
        if (!seen) return new Plan(false, true, recommended(), own, first && own == null ? "" : "새 권장 설정(v" + VERSION + ")을 적용했습니다." + (own != null ? " 이전 설정은 '" + CUSTOM_NAME + "'에 보존했습니다." : ""));
        if (customMode && own != null) return new Plan(true, false, unpack(own), own, "");
        return new Plan(false, false, recommended(), own, "");
    }
    /** What the dialog started with before profiles existed, where that differs from today's recommendation. */
    static LinkedHashMap<String, String> oldAppDefaults() { LinkedHashMap<String, String> m = general(); m.put("f53m", "0"); m.put("gd", "0"); return m; }

    /* ---- the check of what was really built ---- */
    private static final String ABSENT = "(없음)";
    private static void want(List<String> bad, Map<String, String> v, String key, String name, String expect, String got) { if (!expect.equals(got == null ? ABSENT : got)) bad.add(label(key) + "(" + v.get(key) + "): " + name + " 기대 " + expect + ", 실제 " + (got == null ? ABSENT : got)); }
    private static String arg(List<String> cmd, String name) { int i = cmd.indexOf(name); return i >= 0 && i + 1 < cmd.size() ? cmd.get(i + 1) : null; }
    /** Compares the chosen values with the environment and command line of the process about to start. Empty = everything that has a variable or an argument here arrived. */
    static List<String> verify(Map<String, String> v, Map<String, String> env, List<String> cmd) {
        List<String> bad = new ArrayList<>(); boolean g = "1".equals(v.get("gx")), dump = "1".equals(v.get("gd")), cap = g && dump;
        want(bad, v, "gx", "LAGFX_ARM64_EXEC", g ? "1" : ABSENT, env.get("LAGFX_ARM64_EXEC"));
        want(bad, v, "wb", "LAGFX_ARM64_MAPPED_WRITEBACK", !g || "0".equals(v.get("wb")) ? ABSENT : "1".equals(v.get("wb")) ? "1" : "swap", env.get("LAGFX_ARM64_MAPPED_WRITEBACK"));
        want(bad, v, "f53m", "LAGFX_FMT53_UINTVIEW", !g || "0".equals(v.get("f53m")) ? ABSENT : "1".equals(v.get("f53m")) ? "1" : "auto", env.get("LAGFX_FMT53_UINTVIEW"));
        want(bad, v, "y541", "LAGFX_422F_RGB541", !g || "0".equals(v.get("y541")) ? ABSENT : "1".equals(v.get("y541")) ? "raw" : "1", env.get("LAGFX_422F_RGB541"));
        want(bad, v, "vbl", "LAGFX_VBL_EXP", "0".equals(v.get("vbl")) ? ABSENT : v.get("vbl"), env.get("LAGFX_VBL_EXP"));
        want(bad, v, "f53", "LAGFX_FMT53_RAWHALF", g && on(v, "f53") && "0".equals(v.get("f53m")) ? "1" : ABSENT, env.get("LAGFX_FMT53_RAWHALF"));
        want(bad, v, "gd", "LAGFX_ARM64_DUMP", dump ? "1" : ABSENT, env.get("LAGFX_ARM64_DUMP"));
        want(bad, v, "dd", "G7_DRAW_DIAG", on(v, "dd") ? "1" : "0", env.get("G7_DRAW_DIAG"));
        want(bad, v, "loglvl", "LAGFX_LOG_LEVEL", v.get("loglvl"), env.get("LAGFX_LOG_LEVEL"));
        want(bad, v, "cdc", "LAGFX_ARM64_DUMP_DATA", cap && on(v, "cdc") ? "1" : ABSENT, env.get("LAGFX_ARM64_DUMP_DATA"));
        String[][] flags = {{"cpc", "LAGFX_ARM64_COMPUTE", "1", "g"}, {"mrc", "LAGFX_ARM64_MAPPED_RELEASE", "1", ""}, {"wsc", "LAGFX_ARM64_WRITE_SHADOW", "1", ""}, {"tsc", "G7_TLBI_SYNC_SINGLE", "1", ""}, {"jrc", "G7_JIT_RELEASE", "1", ""}, {"de", "G7_PVG_DISPLAY_EVENTS", "1", ""},
            {"rbc", "LAGFX_GPU_READBACK", "1", ""}, {"wvc", "LAGFX_WB_VERIFY", "1", ""}, {"gac", "LAGFX_GAMMA_APPLY", "1", ""}, {"rca", "LAGFX_RES_LOOKUP_VERIFY_ROOT", "0", ""}, {"rcb", "LAGFX_RENDER_PIPE_VERIFY_DEP", "0", ""}, {"dtc", "LAGFX_DROP_TASK_OPERAND", "task", ""}, {"nrc", "LAGFX_VK_NO_RASTER_ORDER", "1", ""},
            {"ldc", "LAGFX_DISPATCH_ACYCLIC", "0", ""}, {"suc", "LAGFX_SKIP_UBER", "1", ""}, {"dmc", "LAGFX_DISPATCH_MAX_ITERS", "256", ""}, {"pac", "LAGFX_PIPE_ASYNC", "1", ""}, {"ssc", "LAGFX_SPV_SSA", "3", ""}, {"fb0c", "G7_FB0", "1", ""}, {"f9c", "LAGFX_VERTEX_FMT9", "rgba", ""}};
        for (String[] f : flags) want(bad, v, f[0], f[1], on(v, f[0]) && (f[3].isEmpty() || g) ? f[2] : ABSENT, env.get(f[1]));
        String[][] args = {{"ram", "--ram-mb"}, {"cpu", "--cpus"}, {"jit", "--jit-mb"}, {"limit", "--seconds"}, {"dv", "--disk-vectored"}};
        for (String[] a : args) want(bad, v, a[0], a[1], v.get(a[0]), arg(cmd, a[1]));
        if (!on(v, "bec")) want(bad, v, "usb", "--usb-mode", v.get("usb"), arg(cmd, "--usb-mode"));
        want(bad, v, "utc", "--usb-tablet", on(v, "utc") ? "있음" : ABSENT, cmd.contains("--usb-tablet") ? "있음" : null);
        return bad;
    }
    private static boolean on(Map<String, String> v, String k) { return "1".equals(v.get(k)); }

    /** Header lines of the run log: which profile, what differs, every applied value, and the result of verify(). */
    static List<String> logLines(Map<String, String> v, List<String> verifyBad) {
        if (v == null) return Collections.singletonList("g7-profile: none (this start did not come from the boot settings)");
        List<String> d = diff(v), out = new ArrayList<>();
        out.add("g7-profile: id=" + (d.isEmpty() ? ID : "custom") + " version=" + VERSION + " base=" + ID + " differs=" + d.size() + " applied_mismatch=" + (verifyBad == null ? "not_checked" : String.valueOf(verifyBad.size())));
        out.add("g7-profile-values: " + pack(v).replace(';', ' '));
        for (String x : d) out.add("g7-profile-diff: " + x);
        if (verifyBad != null) for (String x : verifyBad) out.add("g7-profile-MISMATCH: " + x);
        return out;
    }
}
