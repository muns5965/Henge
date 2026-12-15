// SPDX-License-Identifier: MIT
// Henge Reference Test stage 3: shared harness. Written for this project from the public Metal documentation. NOT compiled or run where it was written (CI compiles it).
import Foundation
import Metal
import UIKit

/// class numbers shared with Core/rt_s3.h (documented 0, observed-hardware 1, undefined 2)
let S3Doc = 0, S3Obs = 1, S3Und = 2

/// Step trace for finding a native crash: each harness step is appended and synced to henge-stage3-trace.txt (Documents) before it runs.
/// runAll moves the previous run's trace to henge-stage3-trace-prev.txt; the app shows the last lines of the file it finds at launch.
enum S3Trace {
    static var cur: URL? { FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first?.appendingPathComponent("henge-stage3-trace.txt") }
    static var prev: URL? { FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first?.appendingPathComponent("henge-stage3-trace-prev.txt") }
    static func rotate() {
        guard let c = cur, let p = prev, FileManager.default.fileExists(atPath: c.path) else { return }
        try? FileManager.default.removeItem(at: p)
        try? FileManager.default.moveItem(at: c, to: p)
    }
    static func add(_ s: String) {
        guard let c = cur else { return }
        let line = Data((s + "\n").utf8)
        if let h = try? FileHandle(forWritingTo: c) {
            _ = try? h.seekToEnd(); try? h.write(contentsOf: line); try? h.synchronize(); try? h.close()
        } else { try? line.write(to: c) }
    }
    static func lastRunNote() -> String {
        guard let c = cur, let d = try? String(contentsOf: c, encoding: .utf8) else { return "" }
        let lines = d.split(separator: "\n").suffix(25)
        return "[이전 실행 trace, 마지막 \(lines.count)줄]\n" + lines.joined(separator: "\n") + "\n"
    }
}
func s3trace(_ s: String) { print("[s3trace] " + s); S3Trace.add(s) }

func s3pad2(_ i: Int) -> String { return i < 10 ? "0\(i)" : "\(i)" }

struct S3Att { var tex: MTLTexture; var load: MTLLoadAction; var store: MTLStoreAction; var clear: MTLClearColor }

/// Everything a stage 3 test needs: the device, explicit compile options (recorded), pass/readback helpers and the manifest (C side, Core/rt_s3.c).
final class S3Env {
    let dev: MTLDevice
    let queue: MTLCommandQueue
    let man: OpaquePointer
    var files: [RunFile] = []
    var logText = ""
    var libs: [String: MTLLibrary] = [:]
    var nMatch = 0, nMismatch = 0, nNone = 0, nSkipped = 0, nRefused = 0
    let started = Date()

    init?() {
        guard let d = MTLCreateSystemDefaultDevice(), let q = d.makeCommandQueue(), let m = rt_s3_man_new() else { return nil }
        dev = d; queue = q; man = m
        fillCapability()
    }
    deinit { rt_s3_man_free(man) }

    func log(_ s: String) { logText += s + "\n" }

    // MARK: capability record
    func cap(_ k: String, _ v: String, raw: Bool = false) { _ = rt_s3_man_set(man, 1, k, v, raw ? 1 : 0) }
    func capBool(_ k: String, _ b: Bool) { cap(k, b ? "true" : "false", raw: true) }
    func capNum(_ k: String, _ n: Int) { cap(k, String(n), raw: true) }
    func meta(_ k: String, _ v: String, raw: Bool = false) { _ = rt_s3_man_set(man, 0, k, v, raw ? 1 : 0) }

    func machineId() -> String {
        var sys = utsname(); uname(&sys)
        return withUnsafePointer(to: &sys.machine) { p in p.withMemoryRebound(to: CChar.self, capacity: 1) { String(cString: $0) } }
    }

    func fillCapability() {
        cap("device_name", dev.name)
        cap("machine_identifier", machineId())
        cap("os_name", UIDevice.current.systemName)
        cap("os_version", UIDevice.current.systemVersion)
        cap("model", UIDevice.current.model)
        let fam: [(String, MTLGPUFamily)] = [("apple1", .apple1), ("apple2", .apple2), ("apple3", .apple3), ("apple4", .apple4), ("apple5", .apple5), ("apple6", .apple6),
                                             ("apple7", .apple7), ("apple8", .apple8), ("apple9", .apple9), ("common1", .common1), ("common2", .common2), ("common3", .common3), ("metal3", .metal3)]
        for (n, f) in fam { capBool("family_" + n, dev.supportsFamily(f)) }
        capBool("has_unified_memory", dev.hasUnifiedMemory)
        capNum("max_threads_per_threadgroup_width", dev.maxThreadsPerThreadgroup.width)
        capNum("max_buffer_length", dev.maxBufferLength)
        capNum("max_threadgroup_memory_length", dev.maxThreadgroupMemoryLength)
        capNum("argument_buffers_tier_raw", Int(dev.argumentBuffersSupport.rawValue))
        capNum("read_write_texture_tier_raw", Int(dev.readWriteTextureSupport.rawValue))
        capBool("supports_32bit_float_filtering", dev.supports32BitFloatFiltering)
        capBool("supports_32bit_msaa", dev.supports32BitMSAA)
        capBool("supports_pull_model_interpolation", dev.supportsPullModelInterpolation)
        capBool("supports_shader_barycentric_coordinates", dev.supportsShaderBarycentricCoordinates)
        capBool("programmable_sample_positions", dev.areProgrammableSamplePositionsSupported)
        capBool("vertex_amplification_2", dev.supportsVertexAmplificationCount(2))
        cap("msl_language_version_requested", "3.0")
        cap("fast_math_enabled", "false")
        cap("note_stage2_compile_options", "stage 2 (StockRun) compiles with options nil (OS default math mode and language version, not recorded); stage 3 sets both explicitly")
        // tests that depend on a capability read these gates; a failed gate is recorded as skipped with the reason
        capBool("gate_programmable_blending_framebuffer_fetch", dev.supportsFamily(.apple1))
    }

    // MARK: compile (explicit options, recorded)
    func sha(_ s: String) -> String {
        let d = Data(s.utf8); var h = [CChar](repeating: 0, count: 65)
        d.withUnsafeBytes { rt_sha256_hex($0.baseAddress, d.count, &h) }
        return String(cString: h)
    }

    func library(_ res: String, macros: [String: Int] = [:]) -> MTLLibrary? {
        s3trace("library \(res) start")
        let macroText = macros.keys.sorted().map { "\($0)=\(macros[$0] ?? 0)" }.joined(separator: ",")
        let key = res + "|" + macroText
        if let l = libs[key] { return l }
        let opts = "fastMathEnabled=false languageVersion=3.0 macros=[\(macroText)]"
        guard let u = RTRes.url(forResource: res + ".metal", withExtension: "txt"), let src = try? String(contentsOf: u, encoding: .utf8) else {
            _ = rt_s3_man_add_compile(man, res, "", opts, 0, "missing \(res).metal.txt in the app bundle"); log("COMPILE \(res): resource missing"); return nil
        }
        let o = MTLCompileOptions()
        o.fastMathEnabled = false
        o.languageVersion = .version3_0
        if !macros.isEmpty { var d: [String: NSObject] = [:]; for (k, v) in macros { d[k] = NSNumber(value: v) }; o.preprocessorMacros = d }
        do {
            let lib = try dev.makeLibrary(source: src, options: o)
            s3trace("library \(res) compiled")
            libs[key] = lib; _ = rt_s3_man_add_compile(man, res, sha(src), opts, 1, ""); log("COMPILE \(res) [\(macroText)]: ok")
            return lib
        } catch {
            _ = rt_s3_man_add_compile(man, res, sha(src), opts, 0, "\(error)"); log("COMPILE \(res) [\(macroText)]: FAILED \(error)")
            return nil
        }
    }

    // MARK: resources
    func makeTex(_ pf: MTLPixelFormat, _ w: Int, _ h: Int, usage: MTLTextureUsage = [.renderTarget, .shaderRead]) -> MTLTexture? {
        let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: pf, width: w, height: h, mipmapped: false)
        d.usage = usage; d.storageMode = .shared
        s3trace("makeTex \(pf.rawValue) \(w)x\(h)")
        return dev.makeTexture(descriptor: d)
    }
    func readback(_ t: MTLTexture, bpp: Int) -> [UInt8] {
        var b = [UInt8](repeating: 0, count: t.width * t.height * bpp)
        t.getBytes(&b, bytesPerRow: t.width * bpp, from: MTLRegionMake2D(0, 0, t.width, t.height), mipmapLevel: 0)
        return b
    }
    func buffer(_ f: [Float]) -> MTLBuffer? { return dev.makeBuffer(bytes: f, length: f.count * 4, options: .storageModeShared) }
    func floatBytes(_ f: [Float]) -> [UInt8] { return f.withUnsafeBufferPointer { Array(UnsafeRawBufferPointer($0)) } }

    /// Runs one render pass; nil = completed, otherwise the error text.
    func pass(_ atts: [S3Att], encode: (MTLRenderCommandEncoder) -> Void) -> String? {
        let pd = MTLRenderPassDescriptor()
        for (i, a) in atts.enumerated() {
            pd.colorAttachments[i].texture = a.tex
            pd.colorAttachments[i].loadAction = a.load
            pd.colorAttachments[i].storeAction = a.store
            pd.colorAttachments[i].clearColor = a.clear
        }
        guard let cb = queue.makeCommandBuffer(), let enc = cb.makeRenderCommandEncoder(descriptor: pd) else { return "no command buffer or encoder" }
        encode(enc)
        enc.endEncoding(); cb.commit(); cb.waitUntilCompleted()
        if cb.status != .completed { return "command buffer status \(cb.status.rawValue): \(cb.error?.localizedDescription ?? "")" }
        return nil
    }

    /// Render pipeline for the given attachment formats; the closure may set blending / write masks per attachment.
    func pipeline(_ lib: MTLLibrary, vs: String, fs: String, formats: [MTLPixelFormat], configure: ((MTLRenderPipelineColorAttachmentDescriptor, Int) -> Void)? = nil) -> (MTLRenderPipelineState?, String) {
        guard let v = lib.makeFunction(name: vs), let f = lib.makeFunction(name: fs) else { return (nil, "function \(vs) or \(fs) not found in the library") }
        let d = MTLRenderPipelineDescriptor()
        d.vertexFunction = v; d.fragmentFunction = f
        for (i, pf) in formats.enumerated() {
            d.colorAttachments[i].pixelFormat = pf
            if let c = configure { c(d.colorAttachments[i], i) }
        }
        do { return (try dev.makeRenderPipelineState(descriptor: d), "") } catch { return (nil, "\(error)") }
    }

    /// Runs `f` twice; returns the first result and 1 when both runs are bit-identical, 0 when they differ.
    func twice(_ f: () -> [UInt8]?) -> ([UInt8], Int)? {
        guard let a = f() else { return nil }
        guard let b = f() else { return (a, -1) }
        return (a, a == b ? 1 : 0)
    }

    // MARK: manifest
    @discardableResult
    func record(test: String, id: String, cls: Int, fmt: String, w: Int, h: Int, bpr: Int, elem: String, tol: String, data: [UInt8], expected: [UInt8], det: Int, note: String) -> Int {
        let file = "stage3/\(test)/\(id).bin"
        let v: Int32 = data.withUnsafeBufferPointer { (dp: UnsafeBufferPointer<UInt8>) -> Int32 in
            expected.withUnsafeBufferPointer { (ep: UnsafeBufferPointer<UInt8>) -> Int32 in
                rt_s3_man_add_case(man, id, test, Int32(cls), fmt, UInt32(w), UInt32(h), UInt32(bpr), elem, tol, file, dp.baseAddress, dp.count, ep.baseAddress, ep.count, Int32(det), note)
            }
        }
        if v == -9 { nRefused += 1; log("REFUSED \(id) (bad or duplicate id)"); return -9 }
        files.append(RunFile(name: file, data: Data(data)))
        let clsName = cls == S3Doc ? "documented" : (cls == S3Obs ? "observed" : "undefined")
        if v == 1 { nMatch += 1 } else if v == 0 { nMismatch += 1 } else { nNone += 1 }
        let vs = v == 1 ? "match" : (v == 0 ? "MISMATCH" : "recorded")
        log("\(vs) [\(clsName)] \(id)" + (det == 0 ? " (two runs DIFFER)" : ""))
        return Int(v)
    }

    func skip(_ test: String, _ id: String, _ cls: Int, _ why: String) {
        _ = rt_s3_man_add_skipped(man, id, test, Int32(cls), why)
        nSkipped += 1; log("SKIP \(id): \(why)")
    }

    func takeString(_ p: UnsafeMutablePointer<CChar>?) -> String {
        guard let p = p else { return "" }
        defer { free(p) }
        return String(cString: p)
    }

    /// Progress file in the app's Documents folder (visible in the Files app): lets the user see how far a run got if the app is killed.
    func flushProgress(_ stage: String) {
        s3trace("done: \(stage)")
        guard let dir = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first else { return }
        let text = "stage 3 progress, last finished group: \(stage)\n" + logText
        try? text.write(to: dir.appendingPathComponent("henge-stage3-progress.txt"), atomically: true, encoding: .utf8)
    }

    /// Builds manifest.json, capability.json, hashes.txt and summary.txt; returns every file of the results ZIP.
    func finish() -> [RunFile] {
        meta("tool", "Henge Reference Test stage 3")
        meta("harness_version", "s3-1")
        meta("started", ISO8601DateFormatter().string(from: started))
        meta("finished", ISO8601DateFormatter().string(from: Date()))
        meta("app_version", (Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "?") + " (" + (Bundle.main.infoDictionary?["CFBundleVersion"] as? String ?? "?") + ")")
        meta("msl_language_version", "3.0"); meta("fast_math_enabled", "false")
        meta("expected_values", "derived in Core/rt_s3.c from public documentation definitions; they are claims under test, not measurements; undefined cases carry none")
        meta("provenance", "one device, one OS version: a data point, not a standard; nothing here is Metal documentation")
        var pc = 0, pb = 0
        rt_s3_plan(&pc, &pb)
        meta("planned_cases", String(pc), raw: true); meta("planned_raw_bytes", String(pb), raw: true)
        meta("seconds", String(Int(Date().timeIntervalSince(started))), raw: true)
        let summary = "Henge Reference Test stage 3\ncases match \(nMatch), mismatch \(nMismatch), recorded only \(nNone), skipped \(nSkipped), refused \(nRefused)\n\n" + logText
        var out: [RunFile] = []
        out.append(RunFile(name: "stage3/manifest.json", data: Data(takeString(rt_s3_man_json(man)).utf8)))
        out.append(RunFile(name: "stage3/capability.json", data: Data(takeString(rt_s3_man_cap_json(man)).utf8)))
        out.append(RunFile(name: "stage3/hashes.txt", data: Data(takeString(rt_s3_man_hashes(man)).utf8)))
        out.append(RunFile(name: "stage3/summary.txt", data: Data(summary.utf8)))
        return out + files
    }
}

/// ZIP with deflated entries (Core/rt_bundle.c rt_zipw_add_deflated).
enum S3Zip {
    static func make(_ files: [RunFile]) -> (data: Data?, refused: [String]) {
        guard let w = rt_zipw_new() else { return (nil, []) }
        var refused: [String] = []
        for f in files {
            let rc: Int32 = f.data.withUnsafeBytes { rt_zipw_add_deflated(w, f.name, $0.baseAddress ?? UnsafeRawPointer(bitPattern: 1), f.data.count) }
            if rc != 0 { refused.append(f.name) }
        }
        var out: UnsafeMutablePointer<UInt8>? = nil; var n = 0
        guard rt_zipw_finish(w, &out, &n) == 0, let o = out else { return (nil, refused) }
        defer { free(o) }
        return (Data(bytes: o, count: n), refused)
    }
}

enum S3Harness {
    /// Runs every stage 3 test in the priority order of the plan; each group is guarded by its own capability checks and records `skipped: <reason>` instead of failing.
    static func runAll() -> (log: String, files: [RunFile]) {
        S3Trace.rotate(); s3trace("runAll start")
        guard let e = S3Env() else { return ("stage 3: no Metal device\n", []) }
        s3trace("S3Env ready")
        e.log("device \(e.dev.name), \(UIDevice.current.systemName) \(UIDevice.current.systemVersion), MSL 3.0 requested, fastMathEnabled=false")
        S3Blend.run(e); e.flushProgress("T1 blend + T2b ring")
        S3LoadStore.runClear(e); e.flushProgress("T4 clear matrix")
        S3Sample.run(e); e.flushProgress("T3 sampling")
        S3LoadStore.runLoadStore(e); e.flushProgress("T4 load/store")
        S3Coverage.run(e); e.flushProgress("T2a coverage")
        S3FbFetch.run(e); e.flushProgress("T5 framebuffer fetch")
        S3Priority.run(e); e.flushProgress("priority P1-P6")
        let files = e.finish()
        return (e.logText + "stage 3: match \(e.nMatch), mismatch \(e.nMismatch), recorded only \(e.nNone), skipped \(e.nSkipped), refused \(e.nRefused)\n", files)
    }
}
