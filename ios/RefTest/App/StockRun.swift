import Foundation
import Metal

/// One output file of a run (relative name inside the results ZIP).
struct RunFile { let name: String; let data: Data }

#if !REFTEST_NO_STAGE2

/// Runs through Metal (a) the stock MSL catalog of libapplegfx-vulkan (App/Shaders/*.metal.txt, copies of src/shaders/msl) and (b) the shaders of an imported failure bundle where Metal can load them.
/// Every render goes to a 64x64 RGBA8 target; the readback bytes are kept as .rgba plus a PNG. Nothing here is compared with Android pixels: the summary only records what this GPU produced.
enum StockRun {
    static let W = 64, H = 64
    typealias Px = [UInt8]

    struct Render { var px: Px; var status: String; var error: String }

    static func device() -> (MTLDevice, MTLCommandQueue)? {
        guard let d = MTLCreateSystemDefaultDevice(), let q = d.makeCommandQueue() else { return nil }
        return (d, q)
    }

    static func target(_ dev: MTLDevice) -> MTLTexture? {
        let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .rgba8Unorm, width: W, height: H, mipmapped: false)
        d.usage = [.renderTarget, .shaderRead]; d.storageMode = .shared
        return dev.makeTexture(descriptor: d)
    }

    /// Draws with `encode` into a cleared target and reads the pixels back.
    static func draw(_ dev: MTLDevice, _ q: MTLCommandQueue, pipeline: MTLRenderPipelineState, encode: (MTLRenderCommandEncoder) -> Void) -> Render {
        guard let t = target(dev) else { return Render(px: [], status: "error", error: "no target texture") }
        let pd = MTLRenderPassDescriptor()
        pd.colorAttachments[0].texture = t; pd.colorAttachments[0].loadAction = .clear; pd.colorAttachments[0].storeAction = .store
        pd.colorAttachments[0].clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0)
        guard let cb = q.makeCommandBuffer(), let e = cb.makeRenderCommandEncoder(descriptor: pd) else { return Render(px: [], status: "error", error: "no encoder") }
        e.setRenderPipelineState(pipeline); encode(e); e.endEncoding(); cb.commit(); cb.waitUntilCompleted()
        var px = Px(repeating: 0, count: W * H * 4)
        t.getBytes(&px, bytesPerRow: W * 4, from: MTLRegionMake2D(0, 0, W, H), mipmapLevel: 0)
        if cb.status != .completed { return Render(px: px, status: "error", error: "command buffer status \(cb.status.rawValue): \(cb.error?.localizedDescription ?? "")") }
        return Render(px: px, status: "ok", error: "")
    }

    static func texture(_ dev: MTLDevice, _ rgba: (Int, Int) -> [UInt8]) -> MTLTexture? {
        let n = 16
        let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .rgba8Unorm, width: n, height: n, mipmapped: false)
        d.usage = .shaderRead; d.storageMode = .shared
        guard let t = dev.makeTexture(descriptor: d) else { return nil }
        var b = [UInt8](); for y in 0..<n { for x in 0..<n { b += rgba(x, y) } }
        t.replace(region: MTLRegionMake2D(0, 0, n, n), mipmapLevel: 0, withBytes: b, bytesPerRow: n * 4)
        return t
    }

    static func pixel(_ px: Px, _ x: Int, _ y: Int) -> [Int] { let i = (y * W + x) * 4; return [Int(px[i]), Int(px[i + 1]), Int(px[i + 2]), Int(px[i + 3])] }
    static func near(_ a: [Int], _ b: [Int], _ tol: Int = 2) -> Bool { zip(a, b).allSatisfy { abs($0 - $1) <= tol } }

    /// A stock scenario: which two functions, how to feed them, and what the centre pixel must be (expected computed from the shader source, not from another GPU).
    struct Scenario { let key: String; let vs: String; let fs: String; let expect: String }
    static let catalog: [Scenario] = [
        Scenario(key: "clear", vs: "clear_vertex", fs: "clear_fragment", expect: "whole target = uniform colour (0.25,0.5,0.75,1) -> RGBA 64,128,191,255"),
        Scenario(key: "color_fill", vs: "color_fill_vertex", fs: "color_fill_fragment", expect: "centre inside the rectangle (-0.5..0.5) = uniform colour (1,0.5,0,1) -> 255,128,0,255; corner (2,2) stays 0"),
        Scenario(key: "blit", vs: "blit_vertex", fs: "blit_fragment", expect: "16x16 gradient (R=x*16, G=y*16, B=128) sampled nearest across the target: centre = gradient texel 8,8 -> 128,128,128,255"),
        Scenario(key: "composite_over", vs: "composite_over_vertex", fs: "composite_over_fragment", expect: "src (255,0,0 @a=128/255) over dst (0,0,255 opaque) at centre: premultiplied-style s.rgb + d.rgb*(1-s.a) -> about 255,0,127,255"),
        Scenario(key: "cursor", vs: "cursor_vertex", fs: "cursor_fragment", expect: "opaque green glyph quad (ndc_pos -1,0, ndc_size 1,1) in the upper-left quadrant of the image; pixel (16,16) = 0,255,0,255, pixel (60,60) stays 0"),
    ]

    static func source(_ key: String) -> String? {
        guard let u = RTRes.url(forResource: key + ".metal", withExtension: "txt") else { return nil }
        return try? String(contentsOf: u, encoding: .utf8)
    }

    static func runCatalog() -> (summary: [[String: Any]], files: [RunFile]) {
        var rows: [[String: Any]] = []; var files: [RunFile] = []
        #if REFTEST_NO_STOCK
        return ([["key": "all", "status": "skipped", "error": "stock shaders omitted in this package: licence review pending"]], [])
        #endif
        guard let (dev, q) = device() else { return ([["status": "error", "error": "no Metal device"]], []) }
        for s in catalog {
            var row: [String: Any] = ["key": s.key, "vs": s.vs, "fs": s.fs, "expected": s.expect]
            guard let src = source(s.key) else { row["status"] = "error"; row["error"] = "missing App/Shaders/\(s.key).metal.txt in the app bundle"; rows.append(row); continue }
            do {
                let lib = try dev.makeLibrary(source: src, options: nil)
                let pdsc = MTLRenderPipelineDescriptor()
                pdsc.vertexFunction = lib.makeFunction(name: s.vs); pdsc.fragmentFunction = lib.makeFunction(name: s.fs)
                pdsc.colorAttachments[0].pixelFormat = .rgba8Unorm
                if s.key == "color_fill" || s.key == "composite_over" {
                    let vd = MTLVertexDescriptor()
                    vd.attributes[0].format = .float2; vd.attributes[0].offset = 0; vd.attributes[0].bufferIndex = 1
                    if s.key == "composite_over" { vd.attributes[1].format = .float2; vd.attributes[1].offset = 8; vd.attributes[1].bufferIndex = 1; vd.layouts[1].stride = 16 } else { vd.layouts[1].stride = 8 }
                    pdsc.vertexDescriptor = vd
                }
                let ps = try dev.makeRenderPipelineState(descriptor: pdsc)
                let sm: MTLSamplerState = { let d = MTLSamplerDescriptor(); d.minFilter = .nearest; d.magFilter = .nearest; return dev.makeSamplerState(descriptor: d)! }()
                var r: Render; var ok = false
                switch s.key {
                case "clear":
                    var c: [Float] = [0.25, 0.5, 0.75, 1]
                    r = draw(dev, q, pipeline: ps) { e in e.setFragmentBytes(&c, length: 16, index: 0); e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3) }
                    if r.status == "ok" { ok = near(pixel(r.px, 32, 32), [64, 128, 191, 255]) && near(pixel(r.px, 0, 0), [64, 128, 191, 255]) }
                case "color_fill":
                    var c: [Float] = [1, 0.5, 0, 1]
                    let v: [Float] = [-0.5, -0.5, 0.5, -0.5, -0.5, 0.5, 0.5, -0.5, 0.5, 0.5, -0.5, 0.5]
                    r = draw(dev, q, pipeline: ps) { e in e.setVertexBytes(v, length: v.count * 4, index: 1); e.setFragmentBytes(&c, length: 16, index: 0); e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 6) }
                    if r.status == "ok" { ok = near(pixel(r.px, 32, 32), [255, 128, 0, 255]) && pixel(r.px, 1, 1) == [0, 0, 0, 0] }
                case "blit":
                    let t = texture(dev) { x, y in [UInt8(x * 16), UInt8(y * 16), 128, 255] }!
                    r = draw(dev, q, pipeline: ps) { e in e.setFragmentTexture(t, index: 0); e.setFragmentSamplerState(sm, index: 0); e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3) }
                    if r.status == "ok" { let c = pixel(r.px, 32, 32); ok = abs(c[0] - 128) <= 16 && abs(c[1] - 128) <= 16 && c[2] == 128 && c[3] == 255 }   // nearest texel within one step of 8,8 (the uv origin is at the NDC centre)
                case "composite_over":
                    let src = texture(dev) { _, _ in [255, 0, 0, 128] }!, dst = texture(dev) { _, _ in [0, 0, 255, 255] }!
                    let v: [Float] = [-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, -1, 1, 0, 1, 1, 1, 1, -1, 1, 0, 1]
                    r = draw(dev, q, pipeline: ps) { e in
                        e.setVertexBytes(v, length: v.count * 4, index: 1)
                        e.setFragmentTexture(src, index: 0); e.setFragmentSamplerState(sm, index: 0); e.setFragmentTexture(dst, index: 1); e.setFragmentSamplerState(sm, index: 1)
                        e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 6)
                    }
                    if r.status == "ok" { ok = near(pixel(r.px, 32, 32), [255, 0, 127, 255], 3) }
                default:   // cursor
                    let g = texture(dev) { _, _ in [0, 255, 0, 255] }!
                    var p: [Float] = [-1, 0, 1, 1]   // ndc_pos (-1,0), ndc_size (1,1): corner (0,1)=top-left -> x -1..0, y 0..1 (uv-flipped); upper-left quadrant of the target
                    r = draw(dev, q, pipeline: ps) { e in
                        e.setVertexBytes(&p, length: 16, index: 0); e.setFragmentTexture(g, index: 0); e.setFragmentSamplerState(sm, index: 0)
                        e.drawPrimitives(type: .triangleStrip, vertexStart: 0, vertexCount: 4)
                    }
                    if r.status == "ok" { ok = near(pixel(r.px, 16, 16), [0, 255, 0, 255]) && pixel(r.px, 60, 60) == [0, 0, 0, 0] }   // y up in NDC: the quad sits in the UPPER-left of the image (row 0 = top)
                }
                row["status"] = r.status; if !r.error.isEmpty { row["error"] = r.error }
                row["matches_expected"] = ok
                if r.status == "ok" {
                    row["center_rgba"] = pixel(r.px, 32, 32); row["stats"] = Out.stats(r.px, w: W, h: H)
                    if let png = Out.png(r.px, w: W, h: H, bgra: false) { files.append(RunFile(name: "stock/\(s.key).png", data: png)) }
                    files.append(RunFile(name: "stock/\(s.key).rgba", data: Data(r.px)))
                }
            } catch { row["status"] = "error"; row["error"] = "\(error)" }
            rows.append(row)
        }
        return (rows, files)
    }

    /// The shaders of one imported bundle. Metal's public API loads only a metallib container (magic MTLB), never raw AIR bitcode or SPIR-V; those are reported as not runnable, with the reason.
    static func runBundle(_ imp: FailureImport, _ b: FailureImport.Bundle) -> (summary: [String: Any], files: [RunFile]) {
        var row: [String: Any] = ["dir": b.dir, "vs_fn": b.vsFn, "fs_fn": b.fsFn, "android_result": b.result]
        var files: [RunFile] = []; var notes: [String] = []
        let tag = "bundle\(b.index)"
        var kinds: [String: String] = [:]
        for (nm, p) in [("vs.bc", RT_PART_VS_BC), ("fs.bc", RT_PART_FS_BC), ("vs.spv", RT_PART_VS_SPV), ("fs.spv", RT_PART_FS_SPV)] { kinds[nm] = imp.kindName(imp.kind(b.index, p)) }
        row["part_kinds"] = kinds
        if let stock = catalog.first(where: { $0.vs == b.vsFn && $0.fs == b.fsFn }) {
            row["matches_stock_catalog"] = stock.key
            notes.append("function names are the stock catalog's \(stock.key): see stock/\(stock.key).* for the Metal run of that shader")
        }
        guard let (dev, q) = device() else { row["status"] = "error"; row["error"] = "no Metal device"; return (row, files) }
        var libs: [(String, MTLLibrary)] = []
        for (nm, p) in [("vs.bc", RT_PART_VS_BC), ("fs.bc", RT_PART_FS_BC)] {
            let (d, e) = imp.part(b.index, p)
            guard let d else { notes.append("\(nm): \(e)"); continue }
            let k = imp.kindName(imp.kind(b.index, p))
            if k == "metallib" {
                do { let lib = try d.withUnsafeBytes { try dev.makeLibrary(data: DispatchData(bytes: $0)) }; libs.append((nm, lib)); notes.append("\(nm): metallib loaded, functions \(lib.functionNames)") }
                catch { notes.append("\(nm): metallib refused by Metal: \(error)") }
            } else if k == "air-bitcode" || k == "air-bitcode-wrapper" {
                notes.append("\(nm): raw AIR bitcode (\(d.count) bytes); Metal loads only metallib containers, so it is not run here (wrap it with metallib offline and re-import)")
            } else { notes.append("\(nm): \(k) is not loadable by Metal") }
        }
        row["notes"] = notes
        // vertex and fragment function from the loaded metallib(s), named by the bundle's state
        func fn(_ name: String) -> MTLFunction? { for (_, l) in libs { if let f = l.makeFunction(name: name) { return f } }; return nil }
        if let vf = fn(b.vsFn), let ff = fn(b.fsFn) {
            do {
                let pdsc = MTLRenderPipelineDescriptor(); pdsc.vertexFunction = vf; pdsc.fragmentFunction = ff; pdsc.colorAttachments[0].pixelFormat = .rgba8Unorm
                let ps = try dev.makeRenderPipelineState(descriptor: pdsc)
                let r = draw(dev, q, pipeline: ps) { e in e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3) }   // no buffers or textures are bound: only the pipeline and a bare draw are tested
                row["status"] = r.status; if !r.error.isEmpty { row["error"] = r.error }
                row["draw"] = "3 vertices, no resources bound (the captured descriptor bindings are not replayed)"
                if r.status == "ok" {
                    row["stats"] = Out.stats(r.px, w: W, h: H)
                    if let png = Out.png(r.px, w: W, h: H, bgra: false) { files.append(RunFile(name: "\(tag)/draw.png", data: png)) }
                    files.append(RunFile(name: "\(tag)/draw.rgba", data: Data(r.px)))
                }
            } catch { row["status"] = "pipeline_error"; row["error"] = "\(error)" }
        } else { row["status"] = "not_run"; row["reason"] = libs.isEmpty ? "no metallib among the captured shaders (AIR bitcode / SPIR-V cannot be loaded by Metal's public API)" : "metallib has no function named like the bundle's vs_fn/fs_fn" }
        return (row, files)
    }
}
#endif
