// Pure-Swift port of the functions of Core/rt_s3.c and the ZIP writer of Core/rt_bundle.c that the Swift code calls, for the Swift Playgrounds package (no C target is allowed there).
// Compiled only with -D REFTEST_SWIFTPM; the IPA keeps using the C code through Bridge.h. Names, argument order and semantics are those of the C functions on purpose, so no call site differs.
// Equivalence with the C code is checked by tests/dump_core.c vs tests/dump_core.swift (tests/run_equiv.sh, macOS CI): see docs/reftest-swiftpm.md.
// Differences by design: the ZIP entries written by rt_zipw_add_deflated are STORED (method 0, not deflated); no deflate dependency. Integer wrap that the C code relies on is written with &+ &* here.
#if REFTEST_SWIFTPM
import Foundation
import Compression

let RT_S3_DOCUMENTED_: Int32 = 0, RT_S3_OBSERVED_: Int32 = 1, RT_S3_UNDEFINED_: Int32 = 2
let RT_S3_RING_N_ = 24, RT_S3_RING_T_ = 32, RT_S3_SMP_POINTS_ = 20

// keeps NUL-terminated copies of constant strings alive for the functions that return const char *
private var rtInterned: [String: UnsafePointer<CChar>] = [:]
private func rtIntern(_ s: String) -> UnsafePointer<CChar> {
    if let p = rtInterned[s] { return p }
    let p = UnsafePointer<CChar>(strdup(s)!)
    rtInterned[s] = p
    return p
}
private func rtPut(_ s: String, _ dst: UnsafeMutablePointer<CChar>) {   // strcpy of a short ASCII string
    var i = 0
    for b in s.utf8 { dst[i] = CChar(bitPattern: b); i += 1 }
    dst[i] = 0
}
/// 2^n as an exact Double (n small), the ldexp of the C code for the values used here
private func rtP2(_ n: Int) -> Double { return Double(sign: .plus, exponent: n, significand: 1.0) }

func rt_s3_class_name(_ c: Int32) -> String { return c == 0 ? "documented" : c == 1 ? "observed-hardware" : c == 2 ? "undefined" : "invalid" }

// ============================ SHA-256 ============================
private let K256: [UInt32] = [
 0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
 0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
 0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
 0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 ]
@inline(__always) private func ror(_ x: UInt32, _ n: UInt32) -> UInt32 { return (x >> n) | (x << (32 - n)) }
private func shaBlock(_ h: inout [UInt32], _ p: [UInt8], _ off: Int) {
    var w = [UInt32](repeating: 0, count: 64)
    for i in 0..<16 {
        let b = off + i * 4
        let b0 = UInt32(p[b]) << 24, b1 = UInt32(p[b + 1]) << 16, b2 = UInt32(p[b + 2]) << 8, b3 = UInt32(p[b + 3])
        w[i] = b0 | b1 | b2 | b3
    }
    for i in 16..<64 {
        let s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3)
        let s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10)
        w[i] = w[i - 16] &+ s0 &+ w[i - 7] &+ s1
    }
    var a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7]
    for i in 0..<64 {
        let bs1: UInt32 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)
        let ch: UInt32 = (e & f) ^ (~e & g)
        let t1: UInt32 = hh &+ bs1 &+ ch &+ K256[i] &+ w[i]
        let bs0: UInt32 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)
        let mj: UInt32 = (a & b) ^ (a & c) ^ (b & c)
        let t2: UInt32 = bs0 &+ mj
        hh = g; g = f; f = e; e = d &+ t1; d = c; c = b; b = a; a = t1 &+ t2
    }
    h[0] = h[0] &+ a; h[1] = h[1] &+ b; h[2] = h[2] &+ c; h[3] = h[3] &+ d; h[4] = h[4] &+ e; h[5] = h[5] &+ f; h[6] = h[6] &+ g; h[7] = h[7] &+ hh
}
func rtSha256Hex(_ data: [UInt8]) -> String {
    var h: [UInt32] = [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]
    let n = data.count
    var i = 0
    while i + 64 <= n { shaBlock(&h, data, i); i += 64 }
    var t = [UInt8](repeating: 0, count: 128)
    var r = n - i
    for k in 0..<r { t[k] = data[i + k] }
    t[r] = 0x80; r += 1
    let tl = (r + 8 <= 64) ? 64 : 128
    let bits = UInt64(n) &* 8
    for k in 0..<8 { t[tl - 1 - k] = UInt8(truncatingIfNeeded: bits >> UInt64(8 * k)) }
    shaBlock(&h, t, 0); if tl == 128 { shaBlock(&h, t, 64) }
    var s = ""
    for k in 0..<8 { let x = String(h[k], radix: 16); s += String(repeating: "0", count: 8 - x.count) + x }
    return s
}
private func rtBytes(_ p: UnsafeRawPointer?, _ n: Int) -> [UInt8] {
    guard let p = p, n > 0 else { return [] }
    return Array(UnsafeBufferPointer(start: p.assumingMemoryBound(to: UInt8.self), count: n))
}
func rt_sha256_hex(_ p: UnsafeRawPointer?, _ n: Int, _ hex: UnsafeMutablePointer<CChar>) {
    rtPut(rtSha256Hex(rtBytes(p, n)), hex)
}

// ============================ half floats ============================
func rt_f16_to_double(_ h: UInt16) -> Double {
    let s = Int(h >> 15), e = Int((h >> 10) & 31), m = Int(h & 1023)
    var v: Double
    if e == 0 { v = Double(m) * rtP2(-24) } else if e == 31 { v = m != 0 ? Double.nan : Double.infinity } else { v = Double(m + 1024) * rtP2(e - 25) }
    if s != 0 { v = -v }
    return v
}
func rt_f16_from_double(_ v0: Double) -> UInt16 {
    let s: UInt16 = v0.sign == .minus ? 0x8000 : 0
    if v0.isNaN { return 0x7e00 }
    let v = abs(v0)
    if v.isInfinite || v >= 65520.0 { return s | 0x7c00 }
    if v < rtP2(-14) {   // subnormal; q == 1024 becomes the smallest normal
        let q = (v * rtP2(24)).rounded(.toNearestOrEven)
        return s | UInt16(q)
    }
    var e = Int(v.exponent)
    let m = v * rtP2(-e)
    var q = ((m - 1.0) * 1024.0).rounded(.toNearestOrEven)
    if q >= 1024.0 { q = 0; e += 1 }
    if e > 15 { return s | 0x7c00 }
    return s | UInt16((e + 15) << 10) | UInt16(q)
}

// ============================ comparison ============================
private func f16key(_ b: UInt16) -> UInt32 { return (b & 0x8000) != 0 ? UInt32(0x8000 - Int(b & 0x7fff)) : UInt32(0x8000 + Int(b)) }
struct RTCmp { var nElems = 0, ndiff = 0, firstDiff = 0; var maxDiff = 0.0 }
/// C: rt_s3_compare. 1 within tolerance, 0 not, -1 bad spec.
func rtS3Compare(_ a: [UInt8], _ b: [UInt8], _ nb: Int, _ elem: String, _ tol: String, _ o: inout RTCmp) -> Int32 {
    o = RTCmp()
    let es = (elem == "u8" || elem == "bytes") ? 1 : elem == "f16" ? 2 : (elem == "u32" || elem == "f32") ? 4 : 0
    if es == 0 || nb % es != 0 { return -1 }
    let exact = tol == "exact"; var lim = 0.0; var kind = 0   // 1 lsb, 2 ulp, 3 abs
    if !exact {
        if tol.hasPrefix("lsb:") && elem == "u8" { kind = 1 } else if tol.hasPrefix("ulp:") && elem == "f16" { kind = 2 } else if tol.hasPrefix("abs:") && elem == "f32" { kind = 3 } else { return -1 }
        guard let l = Double(String(tol.dropFirst(4))), l >= 0, l == l else { return -1 }
        lim = l
    }
    o.nElems = nb / es; var first = true
    for i in 0..<o.nElems {
        let pa = i * es, pb = i * es; var d = 0.0; var bad: Bool
        if exact || kind == 0 { bad = !(0..<es).allSatisfy { a[pa + $0] == b[pb + $0] }; d = bad ? 1 : 0 }
        else if kind == 1 { d = abs(Double(a[pa]) - Double(b[pb])); bad = d > lim }
        else if kind == 2 {
            let x = UInt16(a[pa]) | UInt16(a[pa + 1]) << 8, y = UInt16(b[pb]) | UInt16(b[pb + 1]) << 8
            let nx = (x & 0x7fff) > 0x7c00, ny = (y & 0x7fff) > 0x7c00
            if nx || ny { bad = !(nx && ny); d = bad ? 65536 : 0 }
            else { let kx = f16key(x), ky = f16key(y); d = kx > ky ? Double(kx - ky) : Double(ky - kx); bad = d > lim }
        } else {
            let xb = UInt32(a[pa]) | UInt32(a[pa + 1]) << 8 | UInt32(a[pa + 2]) << 16 | UInt32(a[pa + 3]) << 24
            let yb = UInt32(b[pb]) | UInt32(b[pb + 1]) << 8 | UInt32(b[pb + 2]) << 16 | UInt32(b[pb + 3]) << 24
            let x = Float(bitPattern: xb), y = Float(bitPattern: yb)
            if x != x || y != y { bad = !(x != x && y != y); d = bad ? Double.infinity : 0 }
            else { d = abs(Double(x) - Double(y)); bad = d > lim }
        }
        if d > o.maxDiff { o.maxDiff = d }
        if bad { o.ndiff += 1; if first { o.firstDiff = i; first = false } }
    }
    return o.ndiff == 0 ? 1 : 0
}

// ============================ JSON ============================
func rtJsonEscape(_ s: String) -> String {
    var o = [UInt8](); o.reserveCapacity(s.utf8.count)
    for c in s.utf8 {
        if c == 0x22 || c == 0x5c { o.append(0x5c); o.append(c) }
        else if c == 0x0a { o.append(0x5c); o.append(0x6e) } else if c == 0x0d { o.append(0x5c); o.append(0x72) } else if c == 0x09 { o.append(0x5c); o.append(0x74) }
        else if c < 0x20 { o.append(contentsOf: Array(String(format: "\\u%04x", UInt32(c)).utf8)) }
        else { o.append(c) }
    }
    return String(decoding: o, as: UTF8.self)
}

// ============================ manifest ============================
private struct KV { var k: String; var v: String; var raw: Bool }
private struct Case {
    var id = "", test = "", format = "", elem = "", tol = "", file = "", sha = "", esha = "", cmp = "", note = "", reason = ""
    var cls: Int32 = 0, verdict: Int32 = -1, det: Int32 = -1; var skipped = false
    var w: UInt32 = 0, h: UInt32 = 0, bpr: UInt32 = 0; var bytes = 0
}
private struct Comp { var name: String, sha: String, options: String, error: String, ok: Bool }
private final class RTMan {
    var meta: [KV] = [], cap: [KV] = [], cases: [Case] = [], comps: [Comp] = []
}
private func manOf(_ p: OpaquePointer) -> RTMan { return Unmanaged<RTMan>.fromOpaque(UnsafeRawPointer(p)).takeUnretainedValue() }

func rt_s3_man_new() -> OpaquePointer? { return OpaquePointer(Unmanaged.passRetained(RTMan()).toOpaque()) }
func rt_s3_man_free(_ p: OpaquePointer?) { if let p = p { Unmanaged<RTMan>.fromOpaque(UnsafeRawPointer(p)).release() } }
func rt_s3_man_set(_ mp: OpaquePointer, _ capability: Int32, _ key: String, _ value: String, _ raw: Int32) -> Int32 {
    let m = manOf(mp)
    if capability != 0 {
        if let i = m.cap.firstIndex(where: { $0.k == key }) { m.cap[i].v = value; m.cap[i].raw = raw != 0 } else { m.cap.append(KV(k: key, v: value, raw: raw != 0)) }
    } else {
        if let i = m.meta.firstIndex(where: { $0.k == key }) { m.meta[i].v = value; m.meta[i].raw = raw != 0 } else { m.meta.append(KV(k: key, v: value, raw: raw != 0)) }
    }
    return 0
}
func rt_s3_man_add_compile(_ mp: OpaquePointer, _ name: String, _ sha: String, _ options: String, _ ok: Int32, _ error: String) -> Int32 {
    manOf(mp).comps.append(Comp(name: name, sha: sha, options: options, error: error, ok: ok != 0)); return 0
}
private func idOk(_ s: String) -> Bool {
    let u = Array(s.utf8)
    if u.isEmpty || u.count > 80 { return false }
    for c in u { if !((c >= 97 && c <= 122) || (c >= 65 && c <= 90) || (c >= 48 && c <= 57) || c == 46 || c == 95 || c == 45 || c == 47) { return false } }
    return true
}
private func newCase(_ m: RTMan, _ id: String, _ test: String, _ cls: Int32) -> Int? {
    if !idOk(id) || cls < 0 || cls > 2 || id.contains("..") || id.hasPrefix("/") { return nil }
    if m.cases.contains(where: { $0.id == id }) { return nil }
    var c = Case(); c.id = id; c.test = test; c.cls = cls
    m.cases.append(c); return m.cases.count - 1
}
@discardableResult
func rt_s3_man_add_case(_ mp: OpaquePointer, _ id: String, _ test: String, _ cls: Int32, _ format: String, _ w: UInt32, _ h: UInt32, _ bpr: UInt32, _ elem: String, _ tol: String,
                        _ file: String, _ data: UnsafePointer<UInt8>?, _ n: Int, _ expected: UnsafePointer<UInt8>?, _ en: Int, _ det: Int32, _ note: String) -> Int32 {
    let m = manOf(mp)
    guard let ci = newCase(m, id, test, cls) else { return -9 }
    var c = m.cases[ci]
    c.format = format; c.elem = elem; c.tol = tol; c.file = file; c.note = note
    c.w = w; c.h = h; c.bpr = bpr; c.bytes = n; c.det = det
    let d = rtBytes(data, n)
    c.sha = rtSha256Hex(d)
    if cls != 2 && expected != nil && en != 0 {   // an undefined case never carries an expected value, whatever the caller passes
        let e = rtBytes(expected, en)
        c.esha = rtSha256Hex(e)
        if en != n { c.verdict = 0; c.cmp = "size differs from expected" }
        else {
            var r = RTCmp(); let rc = rtS3Compare(d, e, n, elem, tol, &r)
            if rc < 0 { c.verdict = 0; c.cmp = "bad element/tolerance spec" }
            else { c.verdict = rc; c.cmp = "elements \(r.nElems), outside tolerance \(r.ndiff), first \(r.firstDiff), max diff " + String(format: "%.6g", r.maxDiff) }
        }
    }
    m.cases[ci] = c
    return c.verdict
}
func rt_s3_man_add_skipped(_ mp: OpaquePointer, _ id: String, _ test: String, _ cls: Int32, _ reason: String) -> Int32 {
    let m = manOf(mp)
    guard let ci = newCase(m, id, test, cls) else { return -9 }
    m.cases[ci].skipped = true; m.cases[ci].reason = reason; return 0
}
func rt_s3_man_case_count(_ mp: OpaquePointer) -> Int32 { return Int32(manOf(mp).cases.count) }

private func js(_ s: String) -> String { return "\"" + rtJsonEscape(s) + "\"" }
private func kvs(_ a: [KV]) -> String {
    var s = "{"
    for (i, e) in a.enumerated() {
        if i != 0 { s += "," }
        s += js(e.k); s += ":"
        if e.raw { s += e.v } else { s += js(e.v) }
    }
    return s + "}"
}
private func cstrOut(_ s: String) -> UnsafeMutablePointer<CChar>? { return strdup(s) }
func rt_s3_man_cap_json(_ mp: OpaquePointer) -> UnsafeMutablePointer<CChar>? { return cstrOut(kvs(manOf(mp).cap) + "\n") }
func rt_s3_man_json(_ mp: OpaquePointer) -> UnsafeMutablePointer<CChar>? {
    let m = manOf(mp)
    var nm = 0, nf = 0, nsk = 0, nu = 0, nd = 0, nobs = 0, nund = 0
    for c in m.cases {
        if c.cls == 0 { nd += 1 } else if c.cls == 1 { nobs += 1 } else { nund += 1 }
        if c.skipped { nsk += 1; continue }
        if c.verdict == 1 { nm += 1 } else if c.verdict == 0 { nf += 1 } else { nu += 1 }
    }
    var s = ""
    s += "{\"format\":\"henge-reftest-stage3-manifest-1\",\n"
    s += "\"class_meaning\":{\"documented\":\"rule stated by public documentation; mismatch is informative\",\"observed-hardware\":\"not fixed by documentation; device value only recorded\",\"undefined\":\"documented as undefined; never compared, never an expected value\"},\n"
    s += "\"harness\":"
    s += kvs(m.meta)
    s += ",\n\"capability\":"
    s += kvs(m.cap)
    s += ",\n\"totals\":{\"cases\":\(m.cases.count),\"skipped\":\(nsk),\"match\":\(nm),\"mismatch\":\(nf),"
    s += "\"not_compared\":\(nu),\"class_documented\":\(nd),\"class_observed\":\(nobs),\"class_undefined\":\(nund)},\n"
    s += "\"compiles\":["
    for (i, c) in m.comps.enumerated() {
        s += i != 0 ? "," : ""
        s += "\n{\"name\":"; s += js(c.name)
        s += ",\"source_sha256\":"; s += js(c.sha)
        s += ",\"options\":"; s += js(c.options)
        s += ",\"ok\":"; s += c.ok ? "true" : "false"
        s += ",\"error\":"; s += js(c.error)
        s += "}"
    }
    s += "],\n\"cases\":["
    for (i, c) in m.cases.enumerated() {
        s += i != 0 ? "," : ""
        s += "\n{\"id\":"; s += js(c.id)
        s += ",\"test\":"; s += js(c.test)
        s += ",\"class\":\""; s += rt_s3_class_name(c.cls); s += "\""
        if c.skipped { s += ",\"skipped\":true,\"reason\":"; s += js(c.reason); s += "}"; continue }
        let normative = (c.cls == 0 && c.verdict >= 0) ? "true" : "false"
        s += ",\"skipped\":false,\"normative\":"; s += normative
        s += ",\"format\":"; s += js(c.format)
        s += ",\"width\":\(c.w),\"height\":\(c.h),\"bytes_per_row\":\(c.bpr),\"element\":"; s += js(c.elem)
        s += ",\"tolerance\":"; s += js(c.tol)
        s += ",\"file\":"; s += js(c.file)
        let det = c.det == 1 ? "identical" : (c.det == 0 ? "DIFFERS" : "not-run")
        let verdict = c.verdict == 1 ? "match" : (c.verdict == 0 ? "mismatch" : "not-compared")
        s += ",\"bytes\":\(c.bytes),\"sha256\":\"\(c.sha)\",\"determinism\":\"\(det)\",\"verdict\":\"\(verdict)\""
        s += ",\"expected_sha256\":"
        if c.esha.isEmpty { s += "null" } else { s += "\"\(c.esha)\"" }
        s += ",\"comparison\":"; s += js(c.cmp)
        s += ",\"note\":"; s += js(c.note)
        s += "}"
    }
    s += "]}\n"
    return cstrOut(s)
}
func rt_s3_man_hashes(_ mp: OpaquePointer) -> UnsafeMutablePointer<CChar>? {
    var s = ""
    for c in manOf(mp).cases where !c.skipped { s += c.sha; s += "  "; s += c.file; s += "\n" }
    return cstrOut(s)
}

// ============================ T1 blend ============================
private let S8: [[UInt8]] = [ [0,0,0,0],[255,255,255,255],[255,0,0,128],[0,255,0,221],[0,0,255,1],[128,128,128,128],[200,100,50,254],[10,20,30,40],
    [255,128,0,255],[1,2,3,0],[64,191,32,96],[250,250,250,250],[17,34,51,68],[221,221,221,221],[127,129,255,127],[255,255,0,200] ]
private let D8: [[UInt8]] = [ [0,0,0,0],[255,255,255,255],[0,0,255,255],[21,21,21,255],[255,128,0,128],[100,150,200,50],[0,0,0,255],[255,0,0,1],
    [64,64,64,64],[200,200,200,200],[3,6,9,12],[250,5,128,254],[128,128,128,255],[90,60,30,255],[1,1,1,1],[240,200,160,120] ]
private let SH: [[Float]] = [ [0,0,0,0],[1,1,1,1],[0.5,0.25,0.125,0.5],[2,-0.5,1.5,0.75],[0.875,0.875,0.875,0.875],[-1,0.5,3,0.25],[0.25,0.5,1,1],[4,4,4,0.5] ]
private let DH: [[Float]] = [ [0,0,0,0],[1,1,1,1],[0.5,0.5,0.5,0.5],[-0.5,2,1.5,1],[0.125,0.25,0.375,0.5],[8,0.5,-2,0.75],[1,0,0,1],[0.0625,0.9375,0.5,0.25] ]
func rt_s3_blend_config_count() -> Int32 { return 36 }
func rt_s3_blend_config(_ i: Int32, _ sf: UnsafeMutablePointer<Int32>, _ df: UnsafeMutablePointer<Int32>, _ op: UnsafeMutablePointer<Int32>) -> Int32 {
    let dsw: [Int32] = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14]
    if i < 0 || i >= 36 { return -1 }
    if i < 15 { sf.pointee = i; df.pointee = 0; op.pointee = 0 }
    else if i < 29 { sf.pointee = 0; df.pointee = dsw[Int(i) - 15]; op.pointee = 0 }
    else if i < 34 { sf.pointee = 1; df.pointee = 1; op.pointee = i - 29 }
    else if i == 34 { sf.pointee = 1; df.pointee = 5; op.pointee = 0 }
    else { sf.pointee = 4; df.pointee = 5; op.pointee = 0 }
    return 0
}
func rt_s3_blend_unorm_subset(_ i: Int32) -> Int32 { return i >= 29 ? 1 : 0 }
func rt_s3_blend_color(_ bc: UnsafeMutablePointer<Float>) { bc[0] = 0.25; bc[1] = 0.5; bc[2] = 0.75; bc[3] = 0.125 }
func rt_s3_blend_grid(_ mode: Int32) -> Int32 { return mode != 0 ? 8 : 16 }
func rt_s3_blend_tables(_ mode: Int32, _ S: UnsafeMutablePointer<Float>, _ D: UnsafeMutablePointer<Float>) {
    let n = Int(rt_s3_blend_grid(mode))
    for i in 0..<n { for c in 0..<4 {
        S[i * 4 + c] = mode != 0 ? SH[i][c] : Float(S8[i][c]) / 255.0
        D[i * 4 + c] = mode != 0 ? DH[i][c] : Float(D8[i][c]) / 255.0
    } }
}
private func bfac(_ f: Int32, _ c: Int, _ s: [Double], _ d: [Double], _ bc: [Double]) -> Double {
    switch f {
    case 0: return 0
    case 1: return 1
    case 2: return s[c]
    case 3: return 1 - s[c]
    case 4: return s[3]
    case 5: return 1 - s[3]
    case 6: return d[c]
    case 7: return 1 - d[c]
    case 8: return d[3]
    case 9: return 1 - d[3]
    case 10: return c == 3 ? 1 : fmin(s[3], 1 - d[3])
    case 11: return bc[c]
    case 12: return 1 - bc[c]
    case 13: return bc[3]
    case 14: return 1 - bc[3]
    default: return 0
    }
}
private func bop(_ op: Int32, _ a: Double, _ b: Double, _ sf: Double, _ df: Double) -> Double {   // a = source, b = destination
    switch op {
    case 0: return a * sf + b * df
    case 1: return a * sf - b * df
    case 2: return b * df - a * sf
    case 3: return fmin(a, b)
    default: return fmax(a, b)
    }
}
func rt_s3_blend_expect(_ idx: Int32, _ mode: Int32, _ bgra: Int32, _ out: UnsafeMutablePointer<UInt8>, _ cap: Int, _ nearTies: UnsafeMutablePointer<Int32>?) -> Int {
    var sf: Int32 = 0, df: Int32 = 0, op: Int32 = 0; let n = Int(rt_s3_blend_grid(mode))
    if rt_s3_blend_config(idx, &sf, &df, &op) != 0 { return 0 }
    let need = n * n * (mode != 0 ? 8 : 4); if cap < need { return 0 }
    var S = [Float](repeating: 0, count: 64), D = [Float](repeating: 0, count: 64), bcf = [Float](repeating: 0, count: 4)
    rt_s3_blend_tables(mode, &S, &D); rt_s3_blend_color(&bcf)
    let bc = [Double(bcf[0]), Double(bcf[1]), Double(bcf[2]), Double(bcf[3])]; var ties: Int32 = 0
    for y in 0..<n { for x in 0..<n {
        var s = [Double](repeating: 0, count: 4), d = s, r = s
        for c in 0..<4 { s[c] = Double(S[y * 4 + c]); d[c] = Double(D[x * 4 + c]) }
        for c in 0..<4 { r[c] = bop(op, s[c], d[c], bfac(sf, c, s, d, bc), bfac(df, c, s, d, bc)) }
        if mode != 0 {
            let o = out + (y * n + x) * 8
            for c in 0..<4 { let h = rt_f16_from_double(r[c]); o[c * 2] = UInt8(truncatingIfNeeded: h); o[c * 2 + 1] = UInt8(truncatingIfNeeded: h >> 8) }
        } else {
            let o = out + (y * n + x) * 4; var v = [UInt8](repeating: 0, count: 4)
            for c in 0..<4 {
                let t = fmin(fmax(r[c], 0.0), 1.0) * 255.0
                if fabs((t - floor(t)) - 0.5) < 1e-3 { ties += 1 }
                v[c] = UInt8(floor(t + 0.5))
            }
            if bgra != 0 { o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; o[3] = v[3] } else { for c in 0..<4 { o[c] = v[c] } }
        }
    } }
    if let nt = nearTies { nt.pointee = ties }
    return need
}

// ============================ T2b ring ============================
func rt_s3_ring_texture(_ out: UnsafeMutablePointer<UInt8>) {
    let N = RT_S3_RING_N_
    for y in 0..<N { for x in 0..<N {
        let px = Double(x) + 0.5 - 12.0, py = Double(y) + 0.5 - 12.0, qx = fabs(px) - (6.0 - 4.0), qy = fabs(py) - (6.0 - 4.0)   // rounded rect: half size 6, corner radius 4, centre (12,12)
        let sd = hypot(fmax(qx, 0.0), fmax(qy, 0.0)) + fmin(fmax(qx, qy), 0.0) - 4.0
        var a = sd <= 0 ? 0 : Int(floor(224.0 * fmax(0.0, 1.0 - sd / 6.0) + 0.5))
        if x == 1 || x == 22 || y == 1 || y == 22 { if x >= 1 && x <= 22 && y >= 1 && y <= 22 { a = 221 } }   // square hairline frame, corners included
        let o = out + (y * N + x) * 4; o[0] = 0; o[1] = 0; o[2] = 0; o[3] = UInt8(truncatingIfNeeded: a)
    } }
}
func rt_s3_ring_quads(_ bands: Int32, _ q: UnsafeMutablePointer<Float>) -> Int32 {
    let one: [Float] = [4, 4, 28, 28, 0, 0, 24, 24]
    let four: [Float] = [4, 4, 28, 12, 0, 0, 24, 8,  4, 20, 28, 28, 0, 16, 24, 24,  4, 12, 12, 20, 0, 8, 8, 16,  20, 12, 28, 20, 16, 8, 24, 16]
    if bands == 0 { for i in 0..<8 { q[i] = one[i] }; return 1 }
    for i in 0..<32 { q[i] = four[i] }; return 4
}
func rt_s3_ring_expect(_ fmt: Int32, _ out: UnsafeMutablePointer<UInt8>, _ cap: Int) -> Int {
    let T = RT_S3_RING_T_, N = RT_S3_RING_N_; let px = fmt == 2 ? 8 : 4, need = T * T * px
    if cap < need || fmt < 0 || fmt > 2 { return 0 }
    var tex = [UInt8](repeating: 0, count: N * N * 4); rt_s3_ring_texture(&tex)
    let bg = 21.0 / 255.0   // the 8-bit clear value is exactly 21; the half clear value is half(21/255)
    let bgs = fmt == 2 ? rt_f16_to_double(rt_f16_from_double(bg)) : bg
    for y in 0..<T { for x in 0..<T {
        var a = 0.0; let inn = x >= 4 && x < 28 && y >= 4 && y < 28
        if inn { a = Double(tex[((y - 4) * N + (x - 4)) * 4 + 3]) / 255.0 }
        let r = [bgs * (1 - a), bgs * (1 - a), bgs * (1 - a), a + 1.0 * (1 - a)]   // premultiplied source (0,0,0,a) ONE / ONE_MINUS_SRC_ALPHA over opaque background
        let o = out + (y * T + x) * px
        if fmt == 2 { for c in 0..<4 { let h = rt_f16_from_double(r[c]); o[c * 2] = UInt8(truncatingIfNeeded: h); o[c * 2 + 1] = UInt8(truncatingIfNeeded: h >> 8) } }
        else {
            var v = [UInt8](repeating: 0, count: 4)
            for c in 0..<4 { v[c] = UInt8(floor(fmin(fmax(r[c], 0), 1) * 255.0 + 0.5)) }
            if fmt == 1 { o[0] = v[2]; o[1] = v[1]; o[2] = v[0]; o[3] = v[3] } else { for c in 0..<4 { o[c] = v[c] } }
        }
    } }
    return need
}

// ============================ T4 clear and load/store ============================
private let CFN = ["rgba8unorm", "bgra8unorm", "rgba8unorm_srgb", "rgb10a2unorm", "rgba16float", "r8unorm", "rg8unorm", "r32uint"]
private let CBPP: [Int32] = [4, 4, 4, 4, 8, 1, 2, 4]
func rt_s3_clear_fmt_count() -> Int32 { return 8 }
func rt_s3_clear_fmt_name(_ f: Int32) -> UnsafePointer<CChar> { return rtIntern(CFN[Int(f)]) }
func rt_s3_clear_elem(_ f: Int32) -> UnsafePointer<CChar> { return rtIntern(f == 4 ? "f16" : (f == 3 || f == 7) ? "u32" : "u8") }
func rt_s3_clear_bpp(_ f: Int32) -> Int32 { return CBPP[Int(f)] }
func rt_s3_clear_color_count(_ f: Int32) -> Int32 { return f == 7 ? 5 : 6 }
func rt_s3_clear_color(_ f: Int32, _ k: Int32, _ c: UnsafeMutablePointer<Double>) {
    let fc: [[Double]] = [[0,0,0,0], [1,1,1,1], [0.25,0.75,0.125,1], [0.1,0.2,0.3,0.4], [1.5,-0.5,0.25,2], [0.2,0.4,0.6,0.8]]
    let ic: [Double] = [0, 1, 255, 65535, 4294967295.0]
    if f == 7 { c[0] = ic[Int(k)]; c[1] = 0; c[2] = 0; c[3] = 0 } else { for i in 0..<4 { c[i] = fc[Int(k)][i] } }
}
private func srgbEnc(_ l: Double) -> Double { return l <= 0.0031308 ? 12.92 * l : 1.055 * pow(l, 1.0 / 2.4) - 0.055 }
private func u8r(_ v0: Double) -> UInt8 { let v = fmin(fmax(v0, 0.0), 1.0) * 255.0; return UInt8(floor(v + 0.5)) }
private func tieish(_ scaled: Double) -> Int32 { let t = fmin(fmax(scaled, 0.0), 1e12); return fabs((t - floor(t)) - 0.5) < 1e-3 ? 1 : 0 }
func rt_s3_clear_expect(_ f: Int32, _ k: Int32, _ px: UnsafeMutablePointer<UInt8>, _ cls: UnsafeMutablePointer<Int32>, _ tol: UnsafeMutablePointer<CChar>) -> Int32 {
    var c = [Double](repeating: 0, count: 4); rt_s3_clear_color(f, k, &c); var ties: Int32 = 0; var oor = false
    for i in 0..<4 { if c[i] < 0 || c[i] > 1 { oor = true } }
    rtPut("exact", tol)
    switch f {
    case 0, 1, 2:
        var v = [UInt8](repeating: 0, count: 4)
        for i in 0..<4 {
            v[i] = u8r(f == 2 && i < 3 ? srgbEnc(fmin(fmax(c[i], 0), 1)) : c[i])
            if f != 2 || i == 3 { ties += tieish(c[i] * 255.0) }
        }
        if f == 1 { px[0] = v[2]; px[1] = v[1]; px[2] = v[0]; px[3] = v[3] } else { for i in 0..<4 { px[i] = v[i] } }
        if ties != 0 || f == 2 { rtPut("lsb:1", tol) }
        cls.pointee = (ties != 0 || oor || f == 2) ? 1 : 0; return 4
    case 3:
        var r = [UInt32](repeating: 0, count: 4); let sc: [Double] = [1023, 1023, 1023, 3]
        for i in 0..<4 { let t = fmin(fmax(c[i], 0), 1) * sc[i]; r[i] = UInt32(floor(t + 0.5)); ties += tieish(c[i] * sc[i]) }
        let w = r[0] | r[1] << 10 | r[2] << 20 | r[3] << 30
        for i in 0..<4 { px[i] = UInt8(truncatingIfNeeded: w >> UInt32(8 * i)) }
        cls.pointee = (ties != 0 || oor) ? 1 : 0; return 4
    case 4:
        for i in 0..<4 { let h = rt_f16_from_double(c[i]); px[i * 2] = UInt8(truncatingIfNeeded: h); px[i * 2 + 1] = UInt8(truncatingIfNeeded: h >> 8) }
        rtPut("ulp:1", tol); cls.pointee = 1; if !oor { cls.pointee = 0 }; return 8
    case 5:
        px[0] = u8r(c[0]); cls.pointee = (tieish(c[0] * 255.0) != 0 || oor) ? 1 : 0; if tieish(c[0] * 255.0) != 0 { rtPut("lsb:1", tol) }; return 1
    case 6:
        px[0] = u8r(c[0]); px[1] = u8r(c[1]); ties = tieish(c[0] * 255.0) + tieish(c[1] * 255.0); if ties != 0 { rtPut("lsb:1", tol) }
        cls.pointee = (ties != 0 || oor) ? 1 : 0; return 2
    default:
        let v = fmin(fmax(c[0], 0.0), 4294967295.0); let u = UInt32(v)
        for i in 0..<4 { px[i] = UInt8(truncatingIfNeeded: u >> UInt32(8 * i)) }
        cls.pointee = 1; return 4
    }
}
func rt_s3_ls_pattern(_ which: Int32, _ o: UnsafeMutablePointer<UInt8>) {
    for y in 0..<8 { for x in 0..<8 {
        let p = o + (y * 8 + x) * 4
        if which == 0 { p[0] = UInt8(truncatingIfNeeded: x * 30 + 10); p[1] = UInt8(truncatingIfNeeded: y * 30 + 10); p[2] = 100; p[3] = 255 }
        else { p[0] = UInt8(truncatingIfNeeded: 250 - x * 30); p[1] = 200; p[2] = UInt8(truncatingIfNeeded: y * 30 + 5); p[3] = 255 }
    } }
}
func rt_s3_ls_class(_ lm: Int32, _ sm: Int32) -> Int32 { return (lm != 2 && sm == 0) ? 0 : 2 }
func rt_s3_ls_expect(_ lm: Int32, _ sm: Int32, _ pat: Int32, _ out: UnsafeMutablePointer<UInt8>) -> Int {
    if rt_s3_ls_class(lm, sm) == 2 { return 0 }
    var p = [UInt8](repeating: 0, count: 256); rt_s3_ls_pattern(pat, &p)
    for y in 0..<8 { for x in 0..<8 {
        let o = out + (y * 8 + x) * 4
        if x >= 2 && x < 6 && y >= 2 && y < 6 { o[0] = 0; o[1] = 255; o[2] = 0; o[3] = 255 }   // the covered 4x4 block: draw colour (0,1,0,1)
        else if lm == 0 { o[0] = 255; o[1] = 0; o[2] = 255; o[3] = 255 }                         // clear colour (1,0,1,1)
        else { for c in 0..<4 { o[c] = p[(y * 8 + x) * 4 + c] } }
    } }
    return 256
}

// ============================ T3 sampling ============================
private let SFN = ["a8unorm", "r8unorm", "rg8unorm", "r16float", "rgba8unorm"]
private let SBPP: [Int] = [1, 1, 2, 2, 4]
func rt_s3_sample_fmt_count() -> Int32 { return 5 }
func rt_s3_sample_fmt_name(_ f: Int32) -> UnsafePointer<CChar> { return rtIntern(SFN[Int(f)]) }
func rt_s3_sample_bpp(_ f: Int32) -> Int32 { return Int32(SBPP[Int(f)]) }
private func tv(_ x: Int, _ y: Int) -> Int { return 10 * (3 * x + 5 * y + 1) }
func rt_s3_sample_texels(_ f0: Int32, _ o: UnsafeMutablePointer<UInt8>) {
    let f = Int(f0)
    for y in 0..<4 { for x in 0..<4 {
        let v = tv(x, y); let p = o + (y * 4 + x) * SBPP[f]
        if f <= 1 { p[0] = UInt8(truncatingIfNeeded: v) }
        else if f == 2 { p[0] = UInt8(truncatingIfNeeded: v); p[1] = UInt8(truncatingIfNeeded: 255 - v) }
        else if f == 3 { let h = rt_f16_from_double(Double(v) / 32.0); p[0] = UInt8(truncatingIfNeeded: h); p[1] = UInt8(truncatingIfNeeded: h >> 8) }
        else { p[0] = UInt8(truncatingIfNeeded: v); p[1] = UInt8(truncatingIfNeeded: v + 1); p[2] = UInt8(truncatingIfNeeded: 255 - v); p[3] = UInt8(truncatingIfNeeded: 128 + 4 * x + y) }
    } }
}
func rt_s3_sample_points(_ p: UnsafeMutablePointer<Float>) {
    let t: [Float] = [0.5,0.5, 3.5,0.5, 0.5,3.5, 3.5,3.5, 1.5,2.5,  -1.5,1.5, 5.5,1.5, 1.5,-1.5, 1.5,5.5,  -100.5,1.5, 100.5,100.5,
                      0,1.5, 4,1.5, 1.5,0, 1.5,4,  0,0, 4,0, 0,4, 4,4,  1.0,1.5]
    for i in 0..<40 { p[i] = t[i] }
}
func rt_s3_sample_point_inside(_ i: Int32) -> Int32 { return (i >= 0 && i < 5) ? 1 : 0 }
private func decode(_ f: Int, _ x: Int, _ y: Int, _ o: inout [Double]) {
    var t = [UInt8](repeating: 0, count: 16 * 4); rt_s3_sample_texels(Int32(f), &t)
    let b = (y * 4 + x) * SBPP[f]; let v = Double(t[b]) / 255.0
    if f == 0 { o[0] = 0; o[1] = 0; o[2] = 0; o[3] = v }
    else if f == 1 { o[0] = v; o[1] = 0; o[2] = 0; o[3] = 1 }
    else if f == 2 { o[0] = v; o[1] = Double(t[b + 1]) / 255.0; o[2] = 0; o[3] = 1 }
    else if f == 3 { o[0] = rt_f16_to_double(UInt16(t[b]) | UInt16(t[b + 1]) << 8); o[1] = 0; o[2] = 0; o[3] = 1 }
    else { o[0] = v; o[1] = Double(t[b + 1]) / 255.0; o[2] = Double(t[b + 2]) / 255.0; o[3] = Double(t[b + 3]) / 255.0 }
}
private func fetch(_ f: Int, _ x: Int, _ y: Int, _ addr: Int32, _ o: inout [Double]) {
    if x >= 0 && x < 4 && y >= 0 && y < 4 { decode(f, x, y, &o); return }
    o[0] = 0; o[1] = 0; o[2] = 0; o[3] = 0
    if addr == 0 { o[3] = (f == 0 || f == 4) ? 0 : 1 } else if addr == 2 { o[3] = 1 } else if addr == 3 { o[0] = 1; o[1] = 1; o[2] = 1; o[3] = 1 }
}
func rt_s3_sample_expect(_ f0: Int32, _ addr: Int32, _ linear: Int32, _ out: UnsafeMutablePointer<Float>) {
    let f = Int(f0)
    var pts = [Float](repeating: 0, count: RT_S3_SMP_POINTS_ * 2); rt_s3_sample_points(&pts)
    for i in 0..<RT_S3_SMP_POINTS_ {
        let u = Double(pts[i * 2]), v = Double(pts[i * 2 + 1]); var r = [0.0, 0.0, 0.0, 0.0]
        if linear == 0 { fetch(f, Int(floor(u)), Int(floor(v)), addr, &r) }
        else {
            let fu = u - 0.5, fv = v - 0.5; let x0 = Int(floor(fu)), y0 = Int(floor(fv)); let wx = fu - Double(x0), wy = fv - Double(y0)
            for dy in 0..<2 { for dx in 0..<2 {
                var t = [0.0, 0.0, 0.0, 0.0]; let w = (dx != 0 ? wx : 1 - wx) * (dy != 0 ? wy : 1 - wy)
                fetch(f, x0 + dx, y0 + dy, addr, &t)
                for c in 0..<4 { r[c] += w * t[c] }
            } }
        }
        for c in 0..<4 { out[i * 4 + c] = Float(r[c]) }
    }
}
private let VSW: [[Int]] = [ [2,3,4,5], [4,3,2,5], [5,2,3,4], [0,1,2,5], [1,1,1,1], [2,2,2,1], [0,0,0,5], [2,2,2,1], [0,0,0,2], [2,3,4,5], [2,3,4,5] ]
private let VNM = ["rgba8-base", "rgba8-swz-bgra", "rgba8-swz-argb", "rgba8-swz-zero-one-r-a", "rgba8-swz-ones", "rgba8-swz-rrr1", "rgba8-swz-000a", "r8-swz-rrr1", "r8-swz-000r", "rgba8-view-bgra8", "rgba8-view-srgb"]
func rt_s3_view_count() -> Int32 { return 11 }
func rt_s3_view_name(_ v: Int32) -> UnsafePointer<CChar> { return rtIntern(VNM[Int(v)]) }
func rt_s3_view_info(_ v: Int32, _ bf: UnsafeMutablePointer<Int32>, _ swz: UnsafeMutablePointer<Int32>, _ kind: UnsafeMutablePointer<Int32>) -> Int32 {
    if v < 0 || v > 10 { return -1 }
    bf.pointee = (v == 7 || v == 8) ? 1 : 4
    for i in 0..<4 { swz[i] = Int32(VSW[Int(v)][i]) }
    kind.pointee = v == 9 ? 1 : v == 10 ? 2 : 0
    return 0
}
func rt_s3_view_expect(_ v: Int32, _ out: UnsafeMutablePointer<Float>) {
    let tx: [[Int]] = [[0,0], [3,0], [0,3], [3,3], [1,2]]
    var bf: Int32 = 0, kind: Int32 = 0; var swz = [Int32](repeating: 0, count: 4); _ = rt_s3_view_info(v, &bf, &swz, &kind)
    for i in 0..<5 {
        var b = [0.0, 0.0, 0.0, 0.0]; var s = [Double](repeating: 0, count: 6)
        decode(Int(bf), tx[i][0], tx[i][1], &b)
        if kind == 1 { let t = b[0]; b[0] = b[2]; b[2] = t }
        if kind == 2 { for c in 0..<3 { b[c] = b[c] <= 0.04045 ? b[c] / 12.92 : pow((b[c] + 0.055) / 1.055, 2.4) } }
        s[0] = 0; s[1] = 1; s[2] = b[0]; s[3] = b[1]; s[4] = b[2]; s[5] = b[3]
        for c in 0..<4 { out[i * 4 + c] = Float(s[Int(swz[c])]) }
    }
}

// ============================ T2a coverage ============================
private struct Cov { var id = ""; var vp: [Double] = [0, 0, 16, 16]; var hasSc = false; var sc = [Int](repeating: 0, count: 4); var v = [Float](); var nv: Int { return v.count / 2 } }
private func px2n(_ px: Double, _ py: Double) -> (Float, Float) { return (Float(px / 8.0 - 1.0), Float(1.0 - py / 8.0)) }
private func quadNdc(_ c: inout Cov, _ x0: Double, _ y0: Double, _ x1: Double, _ y1: Double) {   // NDC rect -> two triangles; vertex order P0 P1 P2 | P1 P3 P2, diagonal P1-P2 internal
    let P: [[Double]] = [[x0, y0], [x1, y0], [x0, y1], [x1, y1]]; let ix = [0, 1, 2, 1, 3, 2]
    for i in 0..<6 { c.v.append(Float(P[ix[i]][0])); c.v.append(Float(P[ix[i]][1])) }
}
private func quadPx(_ c: inout Cov, _ x0: Double, _ y0: Double, _ x1: Double, _ y1: Double) {
    let a = px2n(x0, y0), b = px2n(x1, y1); quadNdc(&c, Double(a.0), Double(a.1), Double(b.0), Double(b.1))
}
private func triPx(_ c: inout Cov, _ x0: Double, _ y0: Double, _ x1: Double, _ y1: Double, _ x2: Double, _ y2: Double) {
    for p in [px2n(x0, y0), px2n(x1, y1), px2n(x2, y2)] { c.v.append(p.0); c.v.append(p.1) }
}
private let COVN = 31
private func covBuild(_ i: Int) -> Cov {
    var c = Cov()
    func VP(_ a: Double, _ b: Double, _ w: Double, _ h: Double) { c.vp = [a, b, w, h] }
    func SC(_ a: Int, _ b: Int, _ w: Int, _ h: Int) { c.hasSc = true; c.sc = [a, b, w, h] }
    switch i {
    case 0: c.id = "vp-full"; quadNdc(&c, -1, -1, 1, 1)
    case 1: c.id = "default-tl-quadrant"; quadNdc(&c, -1, 0, 0, 1)
    case 2: c.id = "default-br-quadrant"; quadNdc(&c, 0, -1, 1, 0)
    case 3: c.id = "vp-4-2-8x8-full"; VP(4, 2, 8, 8); quadNdc(&c, -1, -1, 1, 1)
    case 4: c.id = "vp-4-2-8x8-tl"; VP(4, 2, 8, 8); quadNdc(&c, -1, 0, 0, 1)
    case 5: c.id = "vp-6-9-8x6-br"; VP(6, 9, 8, 6); quadNdc(&c, 0, -1, 1, 0)
    case 6: c.id = "vp-10-10-4x4-small"; VP(10, 10, 4, 4); quadNdc(&c, -0.5, -0.5, 0.5, 0.5)
    case 7: c.id = "vp-4-2-8x8-sc-6-3-4x4"; VP(4, 2, 8, 8); SC(6, 3, 4, 4); quadNdc(&c, -1, -1, 1, 1)
    case 8: c.id = "vp-full-sc-6-3-4x4"; SC(6, 3, 4, 4); quadNdc(&c, -1, -1, 1, 1)
    case 9: c.id = "default-sc-6-3-4x4"; SC(6, 3, 4, 4); quadNdc(&c, -1, -1, 1, 1)
    case 10: c.id = "vp-8-8-16x16-past"; VP(8, 8, 16, 16); quadNdc(&c, -1, -1, 1, 1)
    case 11: c.id = "vp-8-8-16x16-past-tl"; VP(8, 8, 16, 16); quadNdc(&c, -1, 0, 0, 1)
    case 12: c.id = "vp-neg-4-4-16x16"; VP(-4, -4, 16, 16); quadNdc(&c, -1, -1, 1, 1)
    case 13: c.id = "vp-neg-4-4-16x16-br"; VP(-4, -4, 16, 16); quadNdc(&c, 0, -1, 1, 0)
    case 14: c.id = "vp-frac-1.25-2.25-4x6"; VP(1.25, 2.25, 4, 6); quadNdc(&c, -1, -1, 1, 1)
    case 15: c.id = "vp-frac-1.25-2.25-8.5x6-tl"; VP(1.25, 2.25, 8.5, 6); quadNdc(&c, -1, 0, 0, 1)
    case 16: c.id = "vp-0-0-32x32-tl"; VP(0, 0, 32, 32); quadNdc(&c, -1, 0, 0, 1)
    case 17: c.id = "vp-frac-2.5-2.5-8x8-edge-on-centre"; VP(2.5, 2.5, 8, 8); quadNdc(&c, -1, -1, 1, 1)
    case 18: c.id = "sc-0-0-1x1"; SC(0, 0, 1, 1); quadNdc(&c, -1, -1, 1, 1)
    case 19: c.id = "sc-15-15-1x1"; SC(15, 15, 1, 1); quadNdc(&c, -1, -1, 1, 1)
    case 20: c.id = "sc-0-5-16x2"; SC(0, 5, 16, 2); quadNdc(&c, -1, -1, 1, 1)
    case 21: c.id = "tie-left-edge-2.5"; quadPx(&c, 2.5, 2, 12, 12)
    case 22: c.id = "tie-right-edge-10.5"; quadPx(&c, 2, 2, 10.5, 12)
    case 23: c.id = "tie-top-edge-2.5"; quadPx(&c, 2, 2.5, 12, 12)
    case 24: c.id = "tie-bottom-edge-10.5"; quadPx(&c, 2, 2, 12, 10.5)
    case 25: c.id = "tie-diagonal-a"; triPx(&c, 0, 0, 16, 0, 0, 16)
    case 26: c.id = "tie-diagonal-b"; triPx(&c, 0, 0, 16, 16, 0, 16)
    case 27: c.id = "sweep-left-edge"; for k in 0..<13 { quadPx(&c, 2 + Double(26 + k) / 64.0, Double(k), 12, Double(k + 1)) }
    case 28: c.id = "sweep-right-edge"; for k in 0..<13 { quadPx(&c, 0, Double(k), 2 + Double(26 + k) / 64.0, Double(k + 1)) }
    case 29: c.id = "sweep-top-edge"; for k in 0..<13 { quadPx(&c, Double(k), 2 + Double(26 + k) / 64.0, Double(k + 1), 12) }
    default: c.id = "sweep-bottom-edge"; for k in 0..<13 { quadPx(&c, Double(k), 0, Double(k + 1), 2 + Double(26 + k) / 64.0) }
    }
    return c
}
func rt_s3_cov_count() -> Int32 { return Int32(COVN) }
func rt_s3_cov_get(_ i: Int32, _ id: UnsafeMutablePointer<CChar>, _ vp: UnsafeMutablePointer<Double>, _ hasSc: UnsafeMutablePointer<Int32>, _ sc: UnsafeMutablePointer<Int32>,
                   _ verts: UnsafeMutablePointer<Float>, _ nv: UnsafeMutablePointer<Int32>) -> Int32 {
    if i < 0 || Int(i) >= COVN { return -1 }
    let c = covBuild(Int(i))
    rtPut(c.id, id)
    for k in 0..<4 { vp[k] = c.vp[k]; sc[k] = Int32(c.sc[k]) }
    hasSc.pointee = c.hasSc ? 1 : 0
    for k in 0..<c.v.count { verts[k] = c.v[k] }
    nv.pointee = Int32(c.nv); return 0
}
func rt_s3_cov_expect(_ i: Int32, _ bm: UnsafeMutablePointer<UInt8>, _ tiePx: UnsafeMutablePointer<Int32>?) -> Int32 {
    if i < 0 || Int(i) >= COVN { return -1 }
    let c = covBuild(Int(i))
    for k in 0..<256 { bm[k] = 0 }
    var tied = [UInt8](repeating: 0, count: 256)
    var sx0 = 0, sy0 = 0, sx1 = 16, sy1 = 16
    if c.hasSc { sx0 = c.sc[0]; sy0 = c.sc[1]; sx1 = c.sc[0] + c.sc[2]; sy1 = c.sc[1] + c.sc[3] }
    if sx0 < 0 { sx0 = 0 }
    if sy0 < 0 { sy0 = 0 }
    if sx1 > 16 { sx1 = 16 }
    if sy1 > 16 { sy1 = 16 }
    for t in 0..<(c.nv / 3) {
        var P = [[Double]](repeating: [0, 0], count: 3)
        for k in 0..<3 {
            P[k][0] = c.vp[0] + (Double(c.v[(t * 3 + k) * 2]) + 1.0) / 2.0 * c.vp[2]
            P[k][1] = c.vp[1] + (1.0 - Double(c.v[(t * 3 + k) * 2 + 1])) / 2.0 * c.vp[3]
        }
        // quads are emitted as (P0 P1 P2) (P1 P3 P2): the shared diagonal is edge 1 of the first and edge 2 of the second triangle; a lone triangle has no internal edge
        var internalE = [false, false, false]
        if c.nv != 3 { internalE[(t & 1) != 0 ? 2 : 1] = true }
        let area = (P[1][0] - P[0][0]) * (P[2][1] - P[0][1]) - (P[1][1] - P[0][1]) * (P[2][0] - P[0][0])
        if area == 0 { continue }
        let sg: Double = area > 0 ? 1 : -1
        if sy0 >= sy1 || sx0 >= sx1 { continue }
        for y in sy0..<sy1 { for x in sx0..<sx1 {
            let px = Double(x) + 0.5, py = Double(y) + 0.5; var inside = true, onedge = false, outer = false
            for e in 0..<3 {
                let a = P[e], b = P[(e + 1) % 3]
                let w = sg * ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]))
                if w < 0 { inside = false; onedge = false; outer = false; break }
                if w == 0 {
                    let dx = sg * (b[0] - a[0]), dy = sg * (b[1] - a[1])
                    let tl = dy < 0 || (dy == 0 && dx > 0)
                    if !tl { inside = false }
                    onedge = true; if !internalE[e] { outer = true }
                }
            }
            // w >= 0 for every edge: the centre is inside or exactly on the triangle boundary; resolved by the top-left rule above
            var geometric = true
            for e in 0..<3 {
                let a = P[e], b = P[(e + 1) % 3]
                let w = sg * ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]))
                if w < 0 { geometric = false }
            }
            if geometric && onedge && outer { tied[y * 16 + x] = 1 }
            if inside { bm[y * 16 + x] = 255 }
        } }
    }
    var ties: Int32 = 0; for k in 0..<256 { ties += Int32(tied[k]) }
    if let tp = tiePx { tp.pointee = ties }
    return ties != 0 ? 1 : 0
}

// ============================ T5 fb fetch ============================
func rt_s3_fbf_expect(_ c1: Int32, _ o: UnsafeMutablePointer<UInt32>) {
    var v: UInt32 = 1
    for i in 0..<64 { v = v &* 3 &+ UInt32(i + 1) &+ (c1 != 0 ? 7 : 0) }
    for k in 0..<64 { o[k] = v }
}

// ============================ budget ============================
func rt_s3_plan(_ cases: UnsafeMutablePointer<Int>, _ bytes: UnsafeMutablePointer<Int>) {
    var nc = 0, nb = 0
    for i in 0..<36 { nc += 1; nb += 1024; nc += 1; nb += 512; if rt_s3_blend_unorm_subset(Int32(i)) != 0 { nc += 1; nb += 1024 } }
    nc += 12; nb += 4 * (8192 + 4096 + 4096)
    for f in 0..<8 { for _ in 0..<Int(rt_s3_clear_color_count(Int32(f))) { nc += 1; nb += 4 * Int(CBPP[f]) } }
    nc += 14; nb += 14 * 256
    nc += 10 + 40 + 5 + 22; nb += 10 * 80 + 40 * 240 + 5 * 80 + 22 * 80
    nc += COVN; nb += COVN * 256
    nc += 6; nb += 6 * 256 + 512
    cases.pointee = nc; bytes.pointee = nb + nc * 650
}

// ============================ priority batch P1-P6 (C: Core/rt_s3.c, declared in Core/rt_s3.h lines 93-104) ============================
private let RT_S3P_YCC_N_ = 45      // RT_S3P_YCC_N
private let RT_S3P_SMP_N_ = 8       // RT_S3P_SMP_N
/// C: s3p_u8. NaN gives 0; the value is clamped to 0...255 and rounded half up.
private func s3pU8(_ v0: Double) -> UInt8 {
    if v0.isNaN { return 0 }
    let v = v0 < 0 ? 0 : (v0 > 255 ? 255 : v0)
    return UInt8(floor(v + 0.5))
}
/// C: s3p_bt601. BT.601 full range, input (Y, Cb, Cr), output RGBA8 with alpha 255.
private func s3pBT601(_ i: UnsafePointer<UInt8>, _ o: UnsafeMutablePointer<UInt8>) {
    let y = Double(i[0]), cb = Double(i[1]) - 128.0, cr = Double(i[2]) - 128.0
    o[0] = s3pU8(y + 1.402 * cr)
    o[1] = s3pU8(y - 0.344136 * cb - 0.714136 * cr)
    o[2] = s3pU8(y + 1.772 * cb)
    o[3] = 255
}
/// C: le32 (little-endian store, static helper of rt_s3.c)
private func s3pLE32(_ p: UnsafeMutablePointer<UInt8>, _ v: UInt32) {
    p[0] = UInt8(truncatingIfNeeded: v)
    p[1] = UInt8(truncatingIfNeeded: v >> 8)
    p[2] = UInt8(truncatingIfNeeded: v >> 16)
    p[3] = UInt8(truncatingIfNeeded: v >> 24)
}
/// C: rt_s3p_ycc_points. 45 x (Y, Cb, Cr); Y outermost, then Cb, then Cr.
func rt_s3p_ycc_points(_ o: UnsafeMutablePointer<UInt8>) {
    let Y: [UInt8] = [0, 16, 128, 235, 255], C: [UInt8] = [0, 128, 255]
    var k = 0
    for y in Y { for cb in C { for cr in C {
        o[k * 3] = y; o[k * 3 + 1] = cb; o[k * 3 + 2] = cr
        k += 1
    } } }
}
/// C: rt_s3p_ycc_expect. single = one conversion; dbl = the single output converted again.
func rt_s3p_ycc_expect(_ ycc: UnsafePointer<UInt8>, _ single: UnsafeMutablePointer<UInt8>, _ dbl: UnsafeMutablePointer<UInt8>) {
    for i in 0..<RT_S3P_YCC_N_ {
        s3pBT601(ycc + i * 3, single + i * 4)
        s3pBT601(single + i * 4, dbl + i * 4)
    }
}
/// C: rt_s3p_r32_texels. P1 r32Uint texels: each UInt32 packs two 16-bit values, low 0x3C00 + k and high 0x3800 + k (k = 0...15).
func rt_s3p_r32_texels(_ v: UnsafeMutablePointer<UInt32>) {
    for k in 0..<16 {
        let u = UInt32(k)
        v[k] = (0x3C00 &+ u) | ((0x3800 &+ u) << 16)
    }
}
/// C: rt_s3p_sample_points. 8 x (u, v) normalised; point 0 inside, 1..7 outside the 4x4 texture.
func rt_s3p_sample_points(_ uv: UnsafeMutablePointer<Float>) {
    let P: [Float] = [0.5, 0.5, -0.5, 0.5, -0.1, 0.5, 1.25, 0.5, 0.5, -0.25, 0.5, 1.5, 1.5, 1.5, -2.0, -2.0]
    for i in 0..<(RT_S3P_SMP_N_ * 2) { uv[i] = P[i] }
}
/// C: rt_s3p_uniform_texel. P5 uniform rgba8 source.
func rt_s3p_uniform_texel(_ px: UnsafeMutablePointer<UInt8>) {
    px[0] = 64; px[1] = 128; px[2] = 192; px[3] = 255
}
/// C: rt_s3p_sample_expect. addr 0 clampToEdge, 1 clampToZero, 2 border transparentBlack, 3 border opaqueWhite; 8 x RGBA float.
func rt_s3p_sample_expect(_ addr: Int32, _ out: UnsafeMutablePointer<Float>) {
    var t = [UInt8](repeating: 0, count: 4)
    rt_s3p_uniform_texel(&t)
    for i in 0..<RT_S3P_SMP_N_ {
        let inside = i == 0   // only point 0 lies inside [0,1]^2
        for c in 0..<4 {
            var v = Float(t[c]) / 255.0
            if !inside && addr == 1 { v = 0 }
            if !inside && addr == 2 { v = 0 }
            if !inside && addr == 3 { v = 1 }
            out[i * 4 + c] = v
        }
    }
}
/// C: rt_s3p_boundary. P4 8x8 RGBA32Uint, 1024 bytes. phase 1 writes (x, y, id, 0x00C0FFEE) in the 5x5 region; everything else is the sentinel.
func rt_s3p_boundary(_ phase: Int32, _ o: UnsafeMutablePointer<UInt8>) {
    for y in 0..<8 { for x in 0..<8 {
        let p = o + (y * 8 + x) * 16
        let id = UInt32(y * 8 + x)
        if phase == 1 && x < 5 && y < 5 {
            s3pLE32(p, UInt32(x)); s3pLE32(p + 4, UInt32(y)); s3pLE32(p + 8, id); s3pLE32(p + 12, 0x00C0FFEE)
        } else {
            s3pLE32(p, 0xA5A50000 | id); s3pLE32(p + 4, 0xA5A5A5A5); s3pLE32(p + 8, 0x5A5A0000 | id); s3pLE32(p + 12, 0x0F0F0F0F)
        }
    } }
}
/// C: rt_s3p_mask8. P6 text-mask-like coverage.
func rt_s3p_mask8(_ m: UnsafeMutablePointer<UInt8>) {
    let M: [UInt8] = [0, 32, 64, 96, 128, 160, 192, 255]
    for i in 0..<8 { m[i] = M[i] }
}
/// C: rt_s3p_blend_expect. 8 pixels RGBA8. mode 0 premultiplied ONE / ONE_MINUS_SRC_ALPHA; mode 1 straight colour, ONE / ONE_MINUS_SRC_ALPHA; mode 2 straight colour, SRC_ALPHA / ONE_MINUS_SRC_ALPHA.
func rt_s3p_blend_expect(_ mode: Int32, _ o: UnsafeMutablePointer<UInt8>) {
    let BG: [Double] = [20, 40, 220], COL: [Double] = [200, 100, 50]
    var m8 = [UInt8](repeating: 0, count: 8)
    rt_s3p_mask8(&m8)
    for x in 0..<8 {
        let a = Double(m8[x]) / 255.0
        for c in 0..<3 {
            let d = BG[c] / 255.0, s = COL[c] / 255.0
            let r = mode == 1 ? s + d * (1.0 - a) : s * a + d * (1.0 - a)
            o[x * 4 + c] = s3pU8(r * 255.0)
        }
        // alpha: modes 0 and 1 give a + (1 - a) = 1; mode 2 gives a * a + (1 - a)
        o[x * 4 + 3] = mode == 2 ? s3pU8((a * a + (1.0 - a)) * 255.0) : 255
    }
}

// ============================ ZIP writer (entries STORED) ============================
private let crcTable: [UInt32] = (0..<256).map { (n: Int) -> UInt32 in
    var c = UInt32(n)
    for _ in 0..<8 { c = (c & 1) != 0 ? (0xEDB88320 ^ (c >> 1)) : (c >> 1) }
    return c
}
func rtCrc32(_ d: [UInt8]) -> UInt32 {
    var c: UInt32 = 0xFFFFFFFF
    for b in d { c = crcTable[Int((c ^ UInt32(b)) & 0xFF)] ^ (c >> 8) }
    return c ^ 0xFFFFFFFF
}
private final class RTZip { var d = [UInt8](), cd = [UInt8](); var cnt = 0 }
private func le16(_ a: inout [UInt8], _ v: UInt16) { a.append(UInt8(truncatingIfNeeded: v)); a.append(UInt8(truncatingIfNeeded: v >> 8)) }
private func le32(_ a: inout [UInt8], _ v: UInt32) { le16(&a, UInt16(truncatingIfNeeded: v)); le16(&a, UInt16(truncatingIfNeeded: v >> 16)) }
func rt_zipw_new() -> OpaquePointer? { return OpaquePointer(Unmanaged.passRetained(RTZip()).toOpaque()) }
func rt_zipw_free(_ p: OpaquePointer?) { if let p = p { Unmanaged<RTZip>.fromOpaque(UnsafeRawPointer(p)).release() } }
func rt_zipw_add(_ p: OpaquePointer, _ name: String, _ data: UnsafeRawPointer?, _ n: Int) -> Int32 {
    let w = Unmanaged<RTZip>.fromOpaque(UnsafeRawPointer(p)).takeUnretainedValue()
    let nm = Array(name.utf8); let nl = nm.count
    if nl == 0 || nl > 240 || nm[0] == 0x2f || name.contains("..") || n > 0x7fffffff || w.cnt >= 65000 || w.d.count + n > 0x7fffffff { return -1 }
    for c in nm { if !((c >= 97 && c <= 122) || (c >= 65 && c <= 90) || (c >= 48 && c <= 57) || c == 46 || c == 95 || c == 45 || c == 47) { return -1 } }
    let body = rtBytes(data, n)
    let crc = rtCrc32(body), off = UInt32(w.d.count)
    le32(&w.d, 0x04034b50); le16(&w.d, 20); le16(&w.d, 0x0800); le16(&w.d, 0); le16(&w.d, 0); le16(&w.d, 0)   // version, flags, method 0, time, date
    le32(&w.d, crc); le32(&w.d, UInt32(n)); le32(&w.d, UInt32(n)); le16(&w.d, UInt16(nl)); le16(&w.d, 0)
    w.d.append(contentsOf: nm); w.d.append(contentsOf: body)
    le32(&w.cd, 0x02014b50); le16(&w.cd, 20); le16(&w.cd, 20); le16(&w.cd, 0x0800); le16(&w.cd, 0); le16(&w.cd, 0); le16(&w.cd, 0)
    le32(&w.cd, crc); le32(&w.cd, UInt32(n)); le32(&w.cd, UInt32(n)); le16(&w.cd, UInt16(nl))
    le16(&w.cd, 0); le16(&w.cd, 0); le16(&w.cd, 0); le16(&w.cd, 0); le32(&w.cd, 0); le32(&w.cd, off)   // extra, comment, disk, int attr, ext attr, offset
    w.cd.append(contentsOf: nm); w.cnt += 1
    return 0
}
/// Same call as the C function of that name; the entry is stored, not deflated, in this package variant.
func rt_zipw_add_deflated(_ p: OpaquePointer, _ name: String, _ data: UnsafeRawPointer?, _ n: Int) -> Int32 { return rt_zipw_add(p, name, data, n) }
func rt_zipw_finish(_ p: OpaquePointer, _ out: UnsafeMutablePointer<UnsafeMutablePointer<UInt8>?>, _ on: UnsafeMutablePointer<Int>) -> Int32 {
    let w = Unmanaged<RTZip>.fromOpaque(UnsafeRawPointer(p)).takeUnretainedValue()
    let cdoff = UInt32(w.d.count)
    var all = w.d; all.append(contentsOf: w.cd)
    le32(&all, 0x06054b50); le16(&all, 0); le16(&all, 0); le16(&all, UInt16(truncatingIfNeeded: w.cnt)); le16(&all, UInt16(truncatingIfNeeded: w.cnt)); le32(&all, UInt32(w.cd.count)); le32(&all, cdoff); le16(&all, 0)
    guard let m = malloc(all.count) else { rt_zipw_free(p); return -2 }
    all.withUnsafeBytes { m.copyMemory(from: $0.baseAddress!, byteCount: all.count) }
    out.pointee = m.assumingMemoryBound(to: UInt8.self); on.pointee = all.count
    rt_zipw_free(p); return 0
}
// ============================ Stage 2: bundle import, PNG, pixel statistics (Swift port of the rest of Core/rt_bundle.c) ============================
// Same names, argument order and semantics as the C functions, so FailureImport.swift / StockRun.swift / RunSession.swift are the same files as in the IPA. Not compiled or run where it was written.
// Differences by design: deflated ZIP entries are read with Apple's Compression framework (COMPRESSION_ZLIB = raw DEFLATE, which is what ZIP entries hold); the PNG is written with STORED
// deflate blocks (pixel content identical to the C encoder, file larger, no compression dependency). The five stock shaders are NOT part of this package (REFTEST_NO_STOCK).
struct rt_blob_kind: Equatable { var rawValue: UInt32; init(rawValue: UInt32) { self.rawValue = rawValue } }
let RT_BLOB_NONE = rt_blob_kind(rawValue: 0), RT_BLOB_EMPTY = rt_blob_kind(rawValue: 1), RT_BLOB_METALLIB = rt_blob_kind(rawValue: 2), RT_BLOB_BITCODE = rt_blob_kind(rawValue: 3)
let RT_BLOB_BITCODE_WRAPPER = rt_blob_kind(rawValue: 4), RT_BLOB_SPIRV = rt_blob_kind(rawValue: 5), RT_BLOB_OTHER = rt_blob_kind(rawValue: 6)
struct rt_part: Equatable { var rawValue: UInt32; init(rawValue: UInt32) { self.rawValue = rawValue } }
let RT_PART_STATE = rt_part(rawValue: 0), RT_PART_VS_SPV = rt_part(rawValue: 1), RT_PART_FS_SPV = rt_part(rawValue: 2), RT_PART_VS_BC = rt_part(rawValue: 3)
let RT_PART_FS_BC = rt_part(rawValue: 4), RT_PART_EXEC = rt_part(rawValue: 5)

private struct RTZEnt { var name: String; var method: UInt32; var crc: UInt32; var csize: UInt32; var usize: UInt32; var off: UInt32 }
private struct RTBun { var dir = ""; var part = [Int](repeating: -1, count: 6); var f = [String](repeating: "", count: 10); var ndesc = 0 }
private final class RTImp { var d = [UInt8](); var e = [RTZEnt](); var b = [RTBun](); var nseg = 0; var runId = "" }
private let rtKeys = ["result", "translator", "origin", "vs_entry", "fs_entry", "vs_fn", "fs_fn", "vs_hash", "fs_hash", "dev_name"]
private let rtPartNames = ["state", "vs.spv", "fs.spv", "vs.bc", "fs.bc", "exec-failure.txt"]
private func impOf(_ p: OpaquePointer) -> RTImp { return Unmanaged<RTImp>.fromOpaque(UnsafeRawPointer(p)).takeUnretainedValue() }
private func rd16(_ d: [UInt8], _ o: Int) -> UInt32 { return UInt32(d[o]) | (UInt32(d[o + 1]) << 8) }
private func rd32(_ d: [UInt8], _ o: Int) -> UInt32 { return UInt32(d[o]) | (UInt32(d[o + 1]) << 8) | (UInt32(d[o + 2]) << 16) | (UInt32(d[o + 3]) << 24) }
private func rtSetErr(_ err: UnsafeMutablePointer<CChar>?, _ cap: Int, _ m: String) {
    guard let err = err, cap > 0 else { return }
    let u = Array(m.utf8.prefix(cap - 1))
    for (i, c) in u.enumerated() { err[i] = CChar(bitPattern: c) }
    err[u.count] = 0
}
private func rtClassify(_ b: [UInt8]) -> rt_blob_kind {
    if b.isEmpty { return RT_BLOB_EMPTY }
    if b.count >= 4 {
        if b[0] == 0x4D && b[1] == 0x54 && b[2] == 0x4C && b[3] == 0x42 { return RT_BLOB_METALLIB }                 // "MTLB"
        if b[0] == 0x42 && b[1] == 0x43 && b[2] == 0xC0 && b[3] == 0xDE { return RT_BLOB_BITCODE }                  // 'B' 'C' 0xC0 0xDE
        if rd32(b, 0) == 0x0B17C0DE { return RT_BLOB_BITCODE_WRAPPER }
        if rd32(b, 0) == 0x07230203 || (b[0] == 0x07 && b[1] == 0x23 && b[2] == 0x02 && b[3] == 0x03) { return RT_BLOB_SPIRV }
    }
    return RT_BLOB_OTHER
}
func rt_blob_kind_name(_ k: rt_blob_kind) -> UnsafePointer<CChar> {
    let n = ["none", "empty", "metallib", "air-bitcode", "air-bitcode-wrapper", "spirv", "other"]
    return rtIntern(Int(k.rawValue) < n.count ? n[Int(k.rawValue)] : "?")
}
private func rtSafeName(_ s: String) -> Bool { return !s.isEmpty && !s.hasPrefix("/") && !s.contains("..") && !s.contains("\\") }

/// One entry's bytes: stored or deflated, size and CRC checked. nil + a reason in err.
private func rtInflate(_ z: RTImp, _ e: RTZEnt, _ err: UnsafeMutablePointer<CChar>?, _ cap: Int) -> [UInt8]? {
    let n = z.d.count
    if e.usize > 67108864 { rtSetErr(err, cap, "entry too large"); return nil }
    let off = Int(e.off)
    if off + 30 > n || rd32(z.d, off) != 0x04034b50 { rtSetErr(err, cap, "bad local header"); return nil }
    let ds = off + 30 + Int(rd16(z.d, off + 26)) + Int(rd16(z.d, off + 28))
    let cs = Int(e.csize), us = Int(e.usize)
    if ds > n || cs > n - ds { rtSetErr(err, cap, "entry data outside the file"); return nil }
    var out = [UInt8](repeating: 0, count: us)
    if e.method == 0 {
        if cs != us { rtSetErr(err, cap, "stored size mismatch"); return nil }
        if us > 0 { out = Array(z.d[ds..<(ds + us)]) }
    } else if e.method == 8 {
        if us > 0 {
            if cs == 0 { rtSetErr(err, cap, "inflate failed or size mismatch"); return nil }
            let got: Int = out.withUnsafeMutableBufferPointer { dst in
                z.d.withUnsafeBufferPointer { src in
                    compression_decode_buffer(dst.baseAddress!, us, src.baseAddress! + ds, cs, nil, COMPRESSION_ZLIB)
                }
            }
            if got != us { rtSetErr(err, cap, "inflate failed or size mismatch"); return nil }
        }
    } else { rtSetErr(err, cap, "unsupported compression method"); return nil }
    if rtCrc32(out) != e.crc { rtSetErr(err, cap, "CRC mismatch"); return nil }
    return out
}
private func rtFind(_ z: RTImp, _ want: String) -> Int { for i in 0..<z.e.count where z.e[i].name == want { return i }; return -1 }
private func rtValue(_ t: [UInt8], _ s: Int, _ len: Int) -> String { let vl = min(len, 159); return vl > 0 ? String(decoding: t[s..<(s + vl)], as: UTF8.self) : "" }
private func rtParseState(_ t: [UInt8], _ b: inout RTBun) {
    var i = 0; let n = t.count
    while i < n {
        var j = i
        while j < n && t[j] != 10 { j += 1 }
        let l = j - i
        if l > 0 && t[i] != 35 {   // not a '#' comment
            var sp = -1; var k = i
            while k < i + l { if t[k] == 32 { sp = k; break }; k += 1 }
            let kl = sp >= 0 ? sp - i : l
            let key = String(decoding: t[i..<(i + kl)], as: UTF8.self)
            if kl > 5 && key.hasPrefix("desc.") { b.ndesc += 1 }
            else if kl == 8 && key == "dev.name" && sp >= 0 { b.f[9] = rtValue(t, sp + 1, l - kl - 1) }
            else if let ki = rtKeys[0..<9].firstIndex(of: key) { b.f[ki] = sp >= 0 ? rtValue(t, sp + 1, l - kl - 1) : "" }
        }
        i = j + (j < n ? 1 : 0)
    }
}

func rt_import_open(_ zip: UnsafePointer<UInt8>?, _ n: Int, _ err: UnsafeMutablePointer<CChar>?, _ cap: Int) -> OpaquePointer? {
    guard let zip = zip, n >= 22 else { rtSetErr(err, cap, "not a ZIP (too small)"); return nil }
    let z = RTImp()
    z.d = Array(UnsafeBufferPointer(start: zip, count: n))
    var eo = n - 22; let lim = n > 22 + 65535 ? n - 22 - 65535 : 0; var found = false
    while true {
        if rd32(z.d, eo) == 0x06054b50 { found = true; break }
        if eo == lim { break }
        eo -= 1
    }
    if !found { rtSetErr(err, cap, "not a ZIP (no end-of-central-directory record)"); return nil }
    let cnt = Int(rd16(z.d, eo + 10)), cdsz = Int(rd32(z.d, eo + 12)), cdoff = Int(rd32(z.d, eo + 16))
    if cnt == 0xFFFF || cdoff == 0xFFFFFFFF { rtSetErr(err, cap, "ZIP64 is not supported"); return nil }
    if cnt > 20000 || cdoff + cdsz > n { rtSetErr(err, cap, "bad central directory"); return nil }
    var p = cdoff
    for _ in 0..<cnt {
        if p + 46 > n || rd32(z.d, p) != 0x02014b50 { rtSetErr(err, cap, "bad central directory entry"); return nil }
        let fl = rd16(z.d, p + 8), nl = Int(rd16(z.d, p + 28)), xl = Int(rd16(z.d, p + 30)), cl = Int(rd16(z.d, p + 32))
        if p + 46 + nl + xl + cl > n { rtSetErr(err, cap, "bad central directory entry"); return nil }
        if (fl & 1) != 0 { rtSetErr(err, cap, "encrypted ZIP is not supported"); return nil }
        let name = String(decoding: z.d[(p + 46)..<(p + 46 + nl)], as: UTF8.self)
        let lastByte: UInt8 = nl > 0 ? z.d[p + 46 + nl - 1] : 0
        if nl > 0 && lastByte != 47 && rtSafeName(name) {   // directories and unsafe names are ignored
            z.e.append(RTZEnt(name: name, method: rd16(z.d, p + 10), crc: rd32(z.d, p + 16), csize: rd32(z.d, p + 20), usize: rd32(z.d, p + 24), off: rd32(z.d, p + 42)))
        }
        p += 46 + nl + xl + cl
    }
    // bundles = every directory prefix that holds a "state" file next to at least one shader part
    for i in 0..<z.e.count {
        let nm = z.e[i].name
        var base = nm; var dirStr = ""
        if let slash = nm.lastIndex(of: "/") { base = String(nm[nm.index(after: slash)...]); dirStr = String(nm[...slash]) }
        if base.hasPrefix("segdump_") { z.nseg += 1 }
        if nm == "export-info.txt" || nm.hasSuffix("/export-info.txt") {
            if z.runId.isEmpty && z.e[i].usize < 65536, let t = rtInflate(z, z.e[i], nil, 0) {
                for ln in t.split(separator: 10, omittingEmptySubsequences: false) where ln.count > 7 && ln.starts(with: Array("run_id=".utf8)) {
                    z.runId = String(decoding: ln.dropFirst(7).prefix(63), as: UTF8.self); break
                }
            }
        }
        if base != "state" { continue }
        if dirStr.utf8.count >= 256 || z.b.count >= 64 { continue }
        var b = RTBun(); b.dir = dirStr
        for k in 0..<6 { b.part[k] = rtFind(z, dirStr + rtPartNames[k]) }
        if b.part[1] < 0 && b.part[3] < 0 && b.part[2] < 0 && b.part[4] < 0 { continue }   // not a bundle: a stray file called state
        if z.e[i].usize <= 64 * 1024 + 4096, let t = rtInflate(z, z.e[i], nil, 0) { rtParseState(t, &b) }
        z.b.append(b)
    }
    return OpaquePointer(Unmanaged.passRetained(z).toOpaque())
}
func rt_import_close(_ p: OpaquePointer?) { if let p = p { Unmanaged<RTImp>.fromOpaque(UnsafeRawPointer(p)).release() } }
func rt_import_bundle_count(_ p: OpaquePointer?) -> Int32 { guard let p = p else { return 0 }; return Int32(impOf(p).b.count) }
func rt_import_bundle_dir(_ p: OpaquePointer?, _ b: Int32) -> UnsafePointer<CChar> {
    guard let p = p, b >= 0, Int(b) < impOf(p).b.count else { return rtIntern("") }
    return rtIntern(impOf(p).b[Int(b)].dir)
}
func rt_import_bundle_field(_ p: OpaquePointer?, _ b: Int32, _ key: String) -> UnsafePointer<CChar> {
    guard let p = p, b >= 0, Int(b) < impOf(p).b.count, let ki = rtKeys.firstIndex(of: key) else { return rtIntern("") }
    return rtIntern(impOf(p).b[Int(b)].f[ki])
}
func rt_import_bundle_desc_count(_ p: OpaquePointer?, _ b: Int32) -> Int32 { guard let p = p, b >= 0, Int(b) < impOf(p).b.count else { return 0 }; return Int32(impOf(p).b[Int(b)].ndesc) }
func rt_import_segdump_count(_ p: OpaquePointer?) -> Int32 { guard let p = p else { return 0 }; return Int32(impOf(p).nseg) }
func rt_import_entry_count(_ p: OpaquePointer?) -> Int32 { guard let p = p else { return 0 }; return Int32(impOf(p).e.count) }
/// 0 ok (bytes malloc'd, the caller frees), -1 part missing, -2 read / inflate error (err filled).
func rt_import_part(_ p: OpaquePointer?, _ b: Int32, _ part: rt_part, _ out: UnsafeMutablePointer<UnsafeMutablePointer<UInt8>?>, _ n: UnsafeMutablePointer<Int>, _ err: UnsafeMutablePointer<CChar>?, _ cap: Int) -> Int32 {
    guard let p = p, b >= 0, Int(b) < impOf(p).b.count, part.rawValue < 6, impOf(p).b[Int(b)].part[Int(part.rawValue)] >= 0 else { return -1 }
    let z = impOf(p)
    guard let bytes = rtInflate(z, z.e[z.b[Int(b)].part[Int(part.rawValue)]], err, cap) else { return -2 }
    guard let m = malloc(bytes.isEmpty ? 1 : bytes.count) else { rtSetErr(err, cap, "out of memory"); return -2 }
    if !bytes.isEmpty { bytes.withUnsafeBytes { m.copyMemory(from: $0.baseAddress!, byteCount: bytes.count) } }
    out.pointee = m.assumingMemoryBound(to: UInt8.self); n.pointee = bytes.count
    return 0
}
func rt_import_part_kind(_ p: OpaquePointer?, _ b: Int32, _ part: rt_part) -> rt_blob_kind {
    guard let p = p, b >= 0, Int(b) < impOf(p).b.count, part.rawValue < 6, impOf(p).b[Int(b)].part[Int(part.rawValue)] >= 0 else { return RT_BLOB_NONE }
    let z = impOf(p); let e = z.e[z.b[Int(b)].part[Int(part.rawValue)]]
    if e.usize == 0 { return RT_BLOB_EMPTY }
    guard let t = rtInflate(z, e, nil, 0) else { return RT_BLOB_OTHER }
    return rtClassify(t)
}
private func rtJsonStr(_ s: String) -> String {
    var o = "\""
    for u in s.unicodeScalars {
        switch u.value {
        case 0x22: o += "\\\""
        case 0x5C: o += "\\\\"
        case 0x0A: o += "\\n"
        case 0x0D: o += "\\r"
        case 0x09: o += "\\t"
        case 0..<0x20: o += String(format: "\\u%04x", u.value)
        default: o.unicodeScalars.append(u)
        }
    }
    return o + "\""
}
/// JSON of what was imported (malloc'd, NUL-terminated; the caller frees): entry counts, run id, per bundle the fields and the kind and size of every part.
func rt_import_summary_json(_ p: OpaquePointer?) -> UnsafeMutablePointer<CChar>? {
    guard let p = p else { return nil }
    let z = impOf(p)
    var s = "{\"zip_entries\":" + String(z.e.count) + ",\"segdump_files\":" + String(z.nseg) + ",\"run_id\":" + rtJsonStr(z.runId) + ",\"bundles\":["
    for i in 0..<z.b.count {
        let b = z.b[i]
        s += (i > 0 ? "," : "") + "{\"dir\":" + rtJsonStr(b.dir)
        for k in 0..<10 { s += ",\"" + rtKeys[k] + "\":" + rtJsonStr(b.f[k]) }
        s += ",\"desc_lines\":" + String(b.ndesc) + ",\"parts\":{"
        for k in 0..<6 {
            let ix = b.part[k]
            s += (k > 0 ? "," : "") + "\"" + rtPartNames[k] + "\":"
            if ix < 0 { s += "null" } else {
                let kn = String(cString: rt_blob_kind_name(rt_import_part_kind(p, Int32(i), rt_part(rawValue: UInt32(k)))))
                s += "{\"bytes\":" + String(z.e[ix].usize) + ",\"kind\":\"" + kn + "\"}"
            }
        }
        s += "}}"
    }
    s += "]}"
    return strdup(s)
}

// ---- PNG (8-bit RGBA, filter 0, STORED deflate blocks) and pixel statistics ----
private func be32(_ a: inout [UInt8], _ v: UInt32) { a.append(UInt8(truncatingIfNeeded: v >> 24)); a.append(UInt8(truncatingIfNeeded: v >> 16)); a.append(UInt8(truncatingIfNeeded: v >> 8)); a.append(UInt8(truncatingIfNeeded: v)) }
private func pngChunk(_ o: inout [UInt8], _ type: String, _ d: [UInt8]) {
    be32(&o, UInt32(d.count))
    let td = Array(type.utf8) + d
    o.append(contentsOf: td)
    be32(&o, rtCrc32(td))
}
func rt_png_encode(_ px: UnsafePointer<UInt8>?, _ w: UInt32, _ h: UInt32, _ stride: Int, _ bgra: Int32, _ out: UnsafeMutablePointer<UnsafeMutablePointer<UInt8>?>, _ on: UnsafeMutablePointer<Int>) -> Int32 {
    guard let px = px, w > 0, h > 0, w <= 16384, h <= 16384, stride >= Int(w) * 4 else { return -1 }
    let W = Int(w), H = Int(h), rowBytes = 1 + W * 4
    var raw = [UInt8](repeating: 0, count: H * rowBytes)
    for y in 0..<H {
        let d = y * rowBytes, s = y * stride
        for x in 0..<W {
            let a = s + x * 4, o = d + 1 + x * 4
            raw[o] = px[a + (bgra != 0 ? 2 : 0)]; raw[o + 1] = px[a + 1]; raw[o + 2] = px[a + (bgra != 0 ? 0 : 2)]; raw[o + 3] = px[a + 3]
        }
    }
    var z: [UInt8] = [0x78, 0x01]   // zlib header, no compression
    var pos = 0
    repeat {
        let len = min(65535, raw.count - pos)
        z.append(pos + len >= raw.count ? 1 : 0)
        z.append(UInt8(len & 0xFF)); z.append(UInt8((len >> 8) & 0xFF)); z.append(UInt8(~len & 0xFF)); z.append(UInt8((~len >> 8) & 0xFF))
        z.append(contentsOf: raw[pos..<(pos + len)])
        pos += len
    } while pos < raw.count
    var a1: UInt32 = 1, a2: UInt32 = 0
    for v in raw { a1 = (a1 + UInt32(v)) % 65521; a2 = (a2 + a1) % 65521 }
    be32(&z, (a2 << 16) | a1)
    var o: [UInt8] = [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]
    var ih = [UInt8](); be32(&ih, w); be32(&ih, h); ih.append(contentsOf: [8, 6, 0, 0, 0])
    pngChunk(&o, "IHDR", ih); pngChunk(&o, "IDAT", z); pngChunk(&o, "IEND", [])
    guard let m = malloc(o.count) else { return -1 }
    o.withUnsafeBytes { m.copyMemory(from: $0.baseAddress!, byteCount: o.count) }
    out.pointee = m.assumingMemoryBound(to: UInt8.self); on.pointee = o.count
    return 0
}
struct rt_pixel_stats_t { var nonzero_px: UInt64 = 0; var fnv1a: UInt64 = 0; var first: (UInt8, UInt8, UInt8, UInt8) = (0, 0, 0, 0); var center: (UInt8, UInt8, UInt8, UInt8) = (0, 0, 0, 0) }
private func rtFirst4(_ px: UnsafePointer<UInt8>, _ p: Int, _ b: Int) -> (UInt8, UInt8, UInt8, UInt8) {
    return (b > 0 ? px[p] : 0, b > 1 ? px[p + 1] : 0, b > 2 ? px[p + 2] : 0, b > 3 ? px[p + 3] : 0)
}
func rt_pixel_stats(_ px: UnsafePointer<UInt8>?, _ w: UInt32, _ h: UInt32, _ stride: Int, _ bpp: UInt32, _ s: UnsafeMutablePointer<rt_pixel_stats_t>) {
    var st = rt_pixel_stats_t(); st.fnv1a = 1469598103934665603
    guard let px = px else { s.pointee = st; return }
    let W = Int(w), H = Int(h), B = Int(bpp)
    for y in 0..<H {
        for x in 0..<W {
            let p = y * stride + x * B; var nz = false
            for k in 0..<B { let v = px[p + k]; st.fnv1a = (st.fnv1a ^ UInt64(v)) &* 1099511628211; if v != 0 { nz = true } }
            if nz { st.nonzero_px += 1 }
            if x == 0 && y == 0 { st.first = rtFirst4(px, p, B) }
            if x == W / 2 && y == H / 2 { st.center = rtFirst4(px, p, B) }
        }
    }
    s.pointee = st
}
#endif
