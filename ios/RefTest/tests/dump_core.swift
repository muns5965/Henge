// Swift twin of tests/dump_core.c: calls the pure-Swift port (App/RTCoreSwift.swift, compiled with -D REFTEST_SWIFTPM) the same way and prints the same text.
// Built as main.swift together with RTCoreSwift.swift by tests/run_equiv.sh (macOS). Change this file and dump_core.c together.
import Foundation

var OUT = ""
func P(_ s: String) { OUT += s }
func hx(_ v: UInt64, _ w: Int) -> String { let s = String(v, radix: 16); return String(repeating: "0", count: max(0, w - s.count)) + s }
func hexb(_ a: [UInt8], _ n: Int) { var s = ""; s.reserveCapacity(n * 2); for i in 0..<n { s += hx(UInt64(a[i]), 2) }; P(s) }
func dbits(_ d: Double) -> String { return d != d ? "nan" : hx(d.bitPattern, 16) }
func fbits(_ f: Float) -> String { return f != f ? "nan" : hx(UInt64(f.bitPattern), 8) }
func p2(_ n: Int) -> Double { return Double(sign: .plus, exponent: n, significand: 1.0) }
var rs: UInt64 = 0x9E3779B97F4A7C15
func rnd() -> UInt64 { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs }
func f16from(_ v: Double) { P("f16from " + dbits(v) + " " + hx(UInt64(rt_f16_from_double(v)), 4) + "\n") }
func fmtG17(_ d: Double) -> String { return String(format: "%.17g", d) }

// ---- sha256 ----
for n in 0...300 {
    var b = [UInt8](repeating: 0, count: n + 1); for i in 0..<n { b[i] = UInt8(truncatingIfNeeded: i * 7 + 3) }
    var h = [CChar](repeating: 0, count: 65); b.withUnsafeBytes { rt_sha256_hex($0.baseAddress, n, &h) }; P("sha \(n) " + String(cString: h) + "\n")
}
for n in [1000, 4096, 65535, 65536, 100003] {
    var b = [UInt8](repeating: 0, count: n); for i in 0..<n { b[i] = UInt8(truncatingIfNeeded: i * 7 + 3) }
    var h = [CChar](repeating: 0, count: 65); b.withUnsafeBytes { rt_sha256_hex($0.baseAddress, n, &h) }; P("sha \(n) " + String(cString: h) + "\n")
}
// ---- half -> double ----
for h in 0..<65536 { P("f16to " + hx(UInt64(h), 4) + " " + dbits(rt_f16_to_double(UInt16(h))) + "\n") }
// ---- double -> half ----
for h in 0..<0x7c00 {
    let a = rt_f16_to_double(UInt16(h)), b = rt_f16_to_double(UInt16(h + 1))
    let m = (a + b) / 2
    f16from(a); f16from(-a); f16from(m); f16from(-m); f16from(m.nextDown); f16from(m.nextUp); f16from(-m.nextDown); f16from(-m.nextUp)
}
do {
    let sp: [Double] = [0.0, -0.0, Double.infinity, -Double.infinity, Double.nan, -Double.nan, 65504.0, 65519.0, 65519.99999999999, 65520.0, 65520.00000000001, 65536.0, 1e30, -1e30, 1e-30, -1e-30,
        p2(-14), p2(-14).nextDown, p2(-14).nextUp, p2(-24), p2(-25), p2(-25).nextDown, p2(-25).nextUp, p2(-26),
        p2(-24) * 1.5, p2(-24) * 2.5, 1023.5 * p2(-24), 1023.0 * p2(-24), 1024.0 * p2(-24) - p2(-40), 4.9e-324, 1.0, 0.1, 1.0 / 3.0, 2047.5, 2048.5, 4095.0, 4097.0]
    for v in sp { f16from(v) }
}
for i in 0..<20000 {
    var u = rnd(); var d: Double
    if i % 2 != 0 { u &= 0xffffffff; d = Double(sign: .plus, exponent: Int(rnd() % 50) - 30, significand: Double(u) / 4294967296.0); if (rnd() & 1) != 0 { d = -d } }
    else { d = Double(bitPattern: u) }
    f16from(d)
}
// ---- comparison ----
do {
    let E = ["u8", "u8", "u8", "f16", "f16", "f16", "f32", "f32", "u32", "bytes", "f32", "u8", "u8", "f16", "u8", "u32", "u16", "f16"]
    let T = ["exact", "lsb:1", "lsb:3", "ulp:1", "ulp:4", "exact", "abs:0.5", "exact", "exact", "exact", "lsb:1", "ulp:1", "lsb:x", "ulp:-1", "lsb:0", "ulp:1", "exact", "ulp:1"]
    let H: [UInt16] = [0x0000, 0x8000, 0x0001, 0x8001, 0x3c00, 0x3c01, 0x3bff, 0x7bff, 0xfbff, 0x7c00, 0xfc00, 0x7c01, 0x7e00, 0xfe00, 0xffff, 0x03ff, 0x0400, 0x83ff]
    let F: [UInt32] = [0x00000000, 0x80000000, 0x3f800000, 0x3f800001, 0x3fc00000, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00000, 0x00000001, 0x7f7fffff, 0x3f000000, 0xbf000000, 0x40000000]
    for t in 0..<18 { for rep in 0..<40 {
        let nb = (t == 17 && rep % 2 != 0) ? 7 : 64
        var a = [UInt8](repeating: 0, count: 64), b = [UInt8](repeating: 0, count: 64)
        for i in 0..<64 {
            a[i] = UInt8(truncatingIfNeeded: rnd())
            b[i] = (rnd() % 3) != 0 ? a[i] : UInt8(truncatingIfNeeded: Int(a[i]) + Int(rnd() % 7) - 3)
        }
        if E[t] == "f16" || t == 17 {
            for i in 0..<32 {
                let x = H[Int(rnd() % 18)]; var y = (rnd() % 2) != 0 ? x : H[Int(rnd() % 18)]
                if rnd() % 4 == 0 { y = x &+ 1 }
                a[i * 2] = UInt8(truncatingIfNeeded: x); a[i * 2 + 1] = UInt8(truncatingIfNeeded: x >> 8); b[i * 2] = UInt8(truncatingIfNeeded: y); b[i * 2 + 1] = UInt8(truncatingIfNeeded: y >> 8)
            }
        }
        if E[t] == "f32" {
            for i in 0..<16 {
                let x = F[Int(rnd() % 14)]; let y = (rnd() % 2) != 0 ? x : F[Int(rnd() % 14)]
                for k in 0..<4 { a[i * 4 + k] = UInt8(truncatingIfNeeded: x >> UInt32(8 * k)); b[i * 4 + k] = UInt8(truncatingIfNeeded: y >> UInt32(8 * k)) }
            }
        }
        if rep % 4 == 0 { b = a } else if rep % 4 == 1 { b = a; let k = Int(rnd() % UInt64(nb)); b[k] = b[k] &+ 1 }
        var r = RTCmp(); let rc = rtS3Compare(a, b, nb, E[t], T[t], &r)
        P("cmp \(E[t]) \(T[t]) n=\(nb) rc=\(rc) elems=\(r.nElems) ndiff=\(r.ndiff) first=\(r.firstDiff) max=" + fmtG17(r.maxDiff) + "\n")
    } }
}
// ---- expected-value derivations ----
P("blendcount \(rt_s3_blend_config_count()) grid \(rt_s3_blend_grid(0)) \(rt_s3_blend_grid(1))\n")
do { var bc = [Float](repeating: 0, count: 4); rt_s3_blend_color(&bc); P("blendcolor "); for i in 0..<4 { P(fbits(bc[i]) + " ") }; P("\n") }
for mode in 0..<2 {
    var S = [Float](repeating: 0, count: 64), D = [Float](repeating: 0, count: 64); let n = Int(rt_s3_blend_grid(Int32(mode))); rt_s3_blend_tables(Int32(mode), &S, &D)
    P("blendtab \(mode) "); for i in 0..<(n * 4) { P(fbits(S[i]) + " " + fbits(D[i]) + " ") }; P("\n")
}
for i in -1...36 {
    var sf: Int32 = -7, df: Int32 = -7, op: Int32 = -7; let rc = rt_s3_blend_config(Int32(i), &sf, &df, &op)
    P("blendcfg \(i) rc=\(rc) \(rc != 0 ? 0 : sf) \(rc != 0 ? 0 : df) \(rc != 0 ? 0 : op) unorm=\(rt_s3_blend_unorm_subset(Int32(i)))\n")
}
for mode in 0..<2 { for bgra in 0..<2 { for i in 0..<37 {
    var out = [UInt8](repeating: 0xAA, count: 2048); var ties: Int32 = -5
    let cap = out.count
    let w = rt_s3_blend_expect(Int32(i), Int32(mode), Int32(bgra), &out, cap, &ties)
    P("blendexp \(mode) \(bgra) \(i) wrote=\(w) ties=\(w != 0 ? ties : 0) "); hexb(out, w); P("\n")
} } }
do { var o = [UInt8](repeating: 0, count: 16); let w = rt_s3_blend_expect(0, 0, 0, &o, 16, nil); P("blendexp-small wrote=\(w)\n") }
do { var t = [UInt8](repeating: 0, count: 24 * 24 * 4); rt_s3_ring_texture(&t); P("ringtex "); hexb(t, t.count); P("\n") }
for b in 0..<2 { var q = [Float](repeating: 0, count: 32); let n = Int(rt_s3_ring_quads(Int32(b), &q)); P("ringquads \(b) n=\(n) "); for i in 0..<(n * 8) { P(fbits(q[i]) + " ") }; P("\n") }
for f in -1..<4 { var o = [UInt8](repeating: 0, count: 32 * 32 * 8); let cap = o.count; let w = rt_s3_ring_expect(Int32(f), &o, cap); P("ringexp \(f) wrote=\(w) "); hexb(o, w); P("\n") }
P("clearcount \(rt_s3_clear_fmt_count())\n")
for f in 0..<8 { for k in 0..<Int(rt_s3_clear_color_count(Int32(f))) {
    var c = [Double](repeating: 0, count: 4); rt_s3_clear_color(Int32(f), Int32(k), &c)
    var px = [UInt8](repeating: 0, count: 16); var cls: Int32 = -1; var tol = [CChar](repeating: 0, count: 24)
    let n = rt_s3_clear_expect(Int32(f), Int32(k), &px, &cls, &tol)
    P("clear \(f) \(k) name=" + String(cString: rt_s3_clear_fmt_name(Int32(f))) + " elem=" + String(cString: rt_s3_clear_elem(Int32(f))) + " bpp=\(rt_s3_clear_bpp(Int32(f))) col=")
    for i in 0..<4 { P(dbits(c[i]) + " ") }
    P("n=\(n) cls=\(cls) tol=" + String(cString: tol) + " px="); hexb(px, 16); P("\n")
} }
for w in 0..<2 { var p = [UInt8](repeating: 0, count: 256); rt_s3_ls_pattern(Int32(w), &p); P("lspat \(w) "); hexb(p, 256); P("\n") }
for lm in 0..<3 { for sm in 0..<2 { for pat in 0..<2 {
    var o = [UInt8](repeating: 0x55, count: 256); let n = rt_s3_ls_expect(Int32(lm), Int32(sm), Int32(pat), &o)
    P("lsexp \(lm) \(sm) \(pat) cls=\(rt_s3_ls_class(Int32(lm), Int32(sm))) n=\(n) "); hexb(o, n); P("\n")
} } }
P("samplecount \(rt_s3_sample_fmt_count()) views \(rt_s3_view_count()) points \(RT_S3_SMP_POINTS_)\n")
do {
    var p = [Float](repeating: 0, count: 40); rt_s3_sample_points(&p); P("samplepts "); for i in 0..<40 { P(fbits(p[i]) + " ") }; P("\n")
    for i in -1...20 { P("inside \(i) \(rt_s3_sample_point_inside(Int32(i)))\n") }
}
for f in 0..<5 {
    var t = [UInt8](repeating: 0, count: 64); rt_s3_sample_texels(Int32(f), &t)
    P("sample \(f) name=" + String(cString: rt_s3_sample_fmt_name(Int32(f))) + " bpp=\(rt_s3_sample_bpp(Int32(f))) texels="); hexb(t, 16 * Int(rt_s3_sample_bpp(Int32(f)))); P("\n")
    for addr in 0..<4 { for lin in 0..<2 {
        var o = [Float](repeating: 0, count: 80); rt_s3_sample_expect(Int32(f), Int32(addr), Int32(lin), &o)
        P("sampleexp \(f) \(addr) \(lin) "); for i in 0..<80 { P(fbits(o[i]) + " ") }; P("\n")
    } }
}
for v in -1...11 {
    var bf: Int32 = -1, kind: Int32 = -1; var swz: [Int32] = [-1, -1, -1, -1]; let rc = rt_s3_view_info(Int32(v), &bf, &swz, &kind)
    P("view \(v) rc=\(rc) bf=\(rc != 0 ? 0 : bf) swz=\(rc != 0 ? 0 : swz[0]),\(rc != 0 ? 0 : swz[1]),\(rc != 0 ? 0 : swz[2]),\(rc != 0 ? 0 : swz[3]) kind=\(rc != 0 ? 0 : kind)")
    if rc == 0 { var o = [Float](repeating: 0, count: 20); rt_s3_view_expect(Int32(v), &o); P(" name=" + String(cString: rt_s3_view_name(Int32(v))) + " exp="); for i in 0..<20 { P(fbits(o[i]) + " ") } }
    P("\n")
}
P("covcount \(rt_s3_cov_count())\n")
for i in -1..<33 {
    var id = [CChar](repeating: 0, count: 64); var vp = [Double](repeating: 0, count: 4); var hs: Int32 = -1; var sc = [Int32](repeating: 0, count: 4)
    var v = [Float](repeating: 0, count: 256); var nv: Int32 = -1
    let rc = rt_s3_cov_get(Int32(i), &id, &vp, &hs, &sc, &v, &nv)
    var bm = [UInt8](repeating: 0, count: 256); var ties: Int32 = -1; let cls = rt_s3_cov_expect(Int32(i), &bm, &ties)
    P("cov \(i) rc=\(rc) cls=\(cls)")
    if rc == 0 {
        P(" id=" + String(cString: id) + " vp="); for k in 0..<4 { P(dbits(vp[k]) + ",") }
        P(" hs=\(hs) sc=\(sc[0]),\(sc[1]),\(sc[2]),\(sc[3]) nv=\(nv) v="); for k in 0..<(Int(nv) * 2) { P(fbits(v[k]) + ",") }
        P(" ties=\(ties) bm="); hexb(bm, 256)
    }
    P("\n")
}
for c1 in 0..<2 { var o = [UInt32](repeating: 0, count: 64); rt_s3_fbf_expect(Int32(c1), &o); var same = 1; for k in 1..<64 { if o[k] != o[0] { same = 0 } }; P("fbf \(c1) " + hx(UInt64(o[0]), 8) + " same=\(same)\n") }
do { var c = 0, b = 0; rt_s3_plan(&c, &b); P("plan \(c) \(b)\n") }
// ---- manifest ----
do {
    let m = rt_s3_man_new()!
    func bytesOf(_ a: [Float]) -> [UInt8] { var r = [UInt8](); for f in a { let u = f.bitPattern; for k in 0..<4 { r.append(UInt8(truncatingIfNeeded: u >> UInt32(8 * k))) } }; return r }
    func addCase(_ id: String, _ test: String, _ cls: Int32, _ fmt: String, _ w: UInt32, _ h: UInt32, _ bpr: UInt32, _ elem: String, _ tol: String, _ file: String, _ data: [UInt8]?, _ n: Int, _ exp: [UInt8]?, _ en: Int, _ det: Int32, _ note: String) -> Int32 {
        func with<R>(_ a: [UInt8]?, _ f: (UnsafePointer<UInt8>?) -> R) -> R { if let a = a { return a.withUnsafeBufferPointer { f($0.baseAddress) } } else { return f(nil) } }
        return with(data) { dp in with(exp) { ep in rt_s3_man_add_case(m, id, test, cls, fmt, w, h, bpr, elem, tol, file, dp, n, ep, en, det, note) } }
    }
    _ = rt_s3_man_set(m, 1, "device_name", "Test \"Pad\" \\ \u{fc}\n\t\u{01}", 0); _ = rt_s3_man_set(m, 1, "family_apple9", "true", 1); _ = rt_s3_man_set(m, 1, "max_buffer_length", "1234567", 1); _ = rt_s3_man_set(m, 1, "family_apple9", "false", 1)
    _ = rt_s3_man_set(m, 0, "app_version", "1.0 (1)", 0); _ = rt_s3_man_set(m, 0, "seconds", "12", 1); _ = rt_s3_man_set(m, 0, "provenance", "one device", 0)
    P("addcompile \(rt_s3_man_add_compile(m, "s3_blend", "abcd", "fastMathEnabled=false languageVersion=3.0 macros=[]", 1, ""))\n")
    P("addcompile \(rt_s3_man_add_compile(m, "s3_fill", "", "opts", 0, "error: \"x\"\nline2\ttab \\ \u{fc}"))\n")
    var a8 = [UInt8](repeating: 0, count: 16), e8 = a8, e8b = a8
    for i in 0..<16 { a8[i] = UInt8(truncatingIfNeeded: i * 3); e8[i] = a8[i]; e8b[i] = UInt8(truncatingIfNeeded: Int(a8[i]) + (i == 5 ? 2 : 0)) }
    let h1: [UInt8] = [0x00, 0x3c, 0x01, 0x3c, 0x00, 0x7e, 0x00, 0x7c, 0, 0, 0, 0, 0, 0, 0, 0], h2: [UInt8] = [0x01, 0x3c, 0x03, 0x3c, 0x01, 0x7e, 0x00, 0x7c, 0, 0, 0, 0, 0, 0, 0, 0]
    let fa = bytesOf([1.0, 2.0, 3.0, Float.nan]), fe = bytesOf([1.0, 2.25, 3.0, Float.nan])
    P("case \(addCase("match-1", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "stage3/t1blend/match-1.bin", a8, 16, e8, 16, 1, "note a"))\n")
    P("case \(addCase("mismatch-1", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "stage3/t1blend/mismatch-1.bin", a8, 16, e8b, 16, 0, "note \"b\""))\n")
    P("case \(addCase("lsb-1", "t4clear", 1, "r8unorm", 4, 4, 4, "u8", "lsb:2", "stage3/t4clear/lsb-1.bin", a8, 16, e8b, 16, -1, ""))\n")
    P("case \(addCase("und-1", "t4loadstore", 2, "rgba8unorm", 8, 8, 32, "u8", "exact", "stage3/t4loadstore/und-1.bin", a8, 16, e8, 16, 1, "undefined with expected"))\n")
    P("case \(addCase("noexp-1", "t3sample", 1, "r16float", 2, 2, 4, "f16", "ulp:1", "stage3/t3sample/noexp-1.bin", h1, 8, nil, 0, 1, "no expected"))\n")
    P("case \(addCase("f16-ulp", "t3sample", 0, "r16float", 2, 2, 4, "f16", "ulp:1", "stage3/t3sample/f16-ulp.bin", h1, 8, h2, 8, 1, "ulp"))\n")
    P("case \(addCase("f32-abs", "t3sample", 0, "r32float", 2, 2, 8, "f32", "abs:0.1", "stage3/t3sample/f32-abs.bin", fa, 16, fe, 16, 0, "abs"))\n")
    P("case \(addCase("size-diff", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "stage3/t1blend/size-diff.bin", a8, 16, e8, 8, 1, ""))\n")
    P("case \(addCase("badspec", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "ulp:1", "stage3/t1blend/badspec.bin", a8, 16, e8, 16, 1, ""))\n")
    P("case \(addCase("match-1", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "x.bin", a8, 16, e8, 16, 1, "duplicate id"))\n")
    P("case \(addCase("bad id", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "x.bin", a8, 16, e8, 16, 1, "space"))\n")
    P("case \(addCase("../up", "t1blend", 0, "rgba8unorm", 2, 2, 8, "u8", "exact", "x.bin", a8, 16, e8, 16, 1, "dotdot"))\n")
    P("case \(addCase("badclass", "t1blend", 3, "rgba8unorm", 2, 2, 8, "u8", "exact", "x.bin", a8, 16, e8, 16, 1, "cls 3"))\n")
    P("case \(addCase("empty-data", "t1blend", 1, "none", 0, 0, 0, "bytes", "exact", "stage3/t1blend/empty-data.bin", nil, 0, nil, 0, -1, "empty"))\n")
    P("skipped \(rt_s3_man_add_skipped(m, "skip-1", "t5fbfetch", 1, "no \"fb fetch\" here"))\n")
    P("skipped \(rt_s3_man_add_skipped(m, "skip-1", "t5fbfetch", 1, "duplicate"))\n")
    P("count \(rt_s3_man_case_count(m))\n")
    let j = rt_s3_man_json(m)!, cj = rt_s3_man_cap_json(m)!, hs = rt_s3_man_hashes(m)!
    P("MANIFEST-BEGIN\n" + String(cString: j) + "MANIFEST-END\nCAP-BEGIN\n" + String(cString: cj) + "CAP-END\nHASHES-BEGIN\n" + String(cString: hs) + "HASHES-END\n")
    free(j); free(cj); free(hs); rt_s3_man_free(m)
}
// ---- ZIP ----
do {
    let w = rt_zipw_new()!; let sizes = [0, 1, 100, 65536, 100000]
    for i in 0..<5 {
        var d = [UInt8](repeating: 0, count: sizes[i]); for j in 0..<sizes[i] { d[j] = UInt8(truncatingIfNeeded: j * 31 + i * 7 + 5) }
        let nm = "stage3/t\(i)/file-\(i).bin"
        let rc: Int32 = d.withUnsafeBytes { rt_zipw_add_deflated(w, nm, $0.baseAddress, sizes[i]) }
        P("zipadd \(nm) \(rc)\n")
    }
    let d10: [UInt8] = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    for nm in ["../x", "a b", "/abs", "", "ok-name_1.txt"] { let rc: Int32 = d10.withUnsafeBytes { rt_zipw_add(w, nm, $0.baseAddress, 10) }; P("zipadd \(nm) \(rc)\n") }
    var out: UnsafeMutablePointer<UInt8>? = nil; var n = 0
    let rc = rt_zipw_finish(w, &out, &n); P("zipfinish \(rc)\n")
    guard let o = out else { exit(3) }
    try! Data(bytes: o, count: n).write(to: URL(fileURLWithPath: CommandLine.arguments[1])); free(o)
}
FileHandle.standardOutput.write(OUT.data(using: .utf8)!)
