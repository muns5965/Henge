// SPDX-License-Identifier: MIT
// Henge Reference Test stage 3, T4: clear-value matrix across formats, and load/store action combinations. DontCare content is OBSERVED and recorded as class `undefined`:
// it never has an expected value and must never be adopted as a standard. NOT compiled where written.
import Foundation
import Metal

enum S3LoadStore {
    static let clearFormats: [MTLPixelFormat] = [.rgba8Unorm, .bgra8Unorm, .rgba8Unorm_srgb, .rgb10a2Unorm, .rgba16Float, .r8Unorm, .rg8Unorm, .r32Uint]

    static func runClear(_ e: S3Env) {
        for f in 0..<Int(rt_s3_clear_fmt_count()) {
            let name = String(cString: rt_s3_clear_fmt_name(Int32(f)))
            let elem = String(cString: rt_s3_clear_elem(Int32(f)))
            let bpp = Int(rt_s3_clear_bpp(Int32(f)))
            for k in 0..<Int(rt_s3_clear_color_count(Int32(f))) {
                let id = "clear-\(name)-c\(k)"
                var c = [Double](repeating: 0, count: 4)
                rt_s3_clear_color(Int32(f), Int32(k), &c)
                guard let t0 = e.makeTex(clearFormats[f], 2, 2) else { e.skip("t4clear", id, S3Doc, "render target format \(name) could not be created"); continue }
                _ = t0
                func render() -> [UInt8]? {
                    guard let t = e.makeTex(clearFormats[f], 2, 2) else { return nil }
                    let err = e.pass([S3Att(tex: t, load: .clear, store: .store, clear: MTLClearColor(red: c[0], green: c[1], blue: c[2], alpha: c[3]))]) { _ in }
                    if let m = err { e.log("clear render failed: \(m)"); return nil }
                    return e.readback(t, bpp: bpp)
                }
                guard let (data, det) = e.twice(render) else { e.skip("t4clear", id, S3Doc, "render pass failed (see summary.txt)"); continue }
                var px = [UInt8](repeating: 0, count: 16)
                var cls: Int32 = 0
                var tolBuf = [CChar](repeating: 0, count: 24)
                let n = Int(rt_s3_clear_expect(Int32(f), Int32(k), &px, &cls, &tolBuf))
                var exp = [UInt8]()
                for _ in 0..<4 { exp += Array(px[0..<n]) }
                let note = "clear colour (\(c[0]), \(c[1]), \(c[2]), \(c[3])), loadAction clear, storeAction store, no draw; 2x2 target, all four pixels compared; class observed-hardware where a tie, an out-of-range value, sRGB or an integer format makes the rule not fixed by my reading of the documentation"
                e.record(test: "t4clear", id: id, cls: Int(cls), fmt: name, w: 2, h: 2, bpr: 2 * bpp, elem: elem, tol: String(cString: tolBuf), data: data, expected: exp, det: det, note: note)
            }
        }
    }

    static func runLoadStore(_ e: S3Env) {
        guard let lib = e.library("s3_fill") else { e.skip("t4loadstore", "loadstore-all", S3Doc, "s3_fill.metal.txt did not compile (see compiles in manifest.json)"); return }
        let (pso, perr) = e.pipeline(lib, vs: "s3fill_vertex", fs: "s3fill_fragment", formats: [.rgba8Unorm])
        guard let ps = pso else { e.skip("t4loadstore", "loadstore-all", S3Doc, "pipeline failed: \(perr)"); return }
        let loads: [(String, MTLLoadAction)] = [("clear", .clear), ("load", .load), ("dontcare", .dontCare)]
        let stores: [(String, MTLStoreAction)] = [("store", .store), ("dontcare", .dontCare)]
        // the 4x4 block (pixels 2..5) in NDC
        let quad: [Float] = [-0.5, -0.5, 0.5, -0.5, -0.5, 0.5, 0.5, -0.5, 0.5, 0.5, -0.5, 0.5]
        for pat in 0..<2 {
            var p = [UInt8](repeating: 0, count: 256)
            rt_s3_ls_pattern(Int32(pat), &p)
            // positive control: what replace() wrote is what getBytes returns
            if let t = e.makeTex(.rgba8Unorm, 8, 8) {
                t.replace(region: MTLRegionMake2D(0, 0, 8, 8), mipmapLevel: 0, withBytes: p, bytesPerRow: 32)
                e.record(test: "t4loadstore", id: "ctl-pattern-p\(pat)", cls: S3Doc, fmt: "rgba8unorm", w: 8, h: 8, bpr: 32, elem: "u8", tol: "exact", data: e.readback(t, bpp: 4), expected: p, det: -1, note: "positive control: replace() then getBytes() on the 8x8 target, no pass")
            }
            for (li, l) in loads.enumerated() { for (si, s) in stores.enumerated() {
                let id = "loadstore-p\(pat)-load-\(l.0)-store-\(s.0)"
                func render() -> [UInt8]? {
                    guard let t = e.makeTex(.rgba8Unorm, 8, 8) else { return nil }
                    t.replace(region: MTLRegionMake2D(0, 0, 8, 8), mipmapLevel: 0, withBytes: p, bytesPerRow: 32)
                    let err = e.pass([S3Att(tex: t, load: l.1, store: s.1, clear: MTLClearColor(red: 1, green: 0, blue: 1, alpha: 1))]) { enc in
                        var col: [Float] = [0, 1, 0, 1]
                        enc.setRenderPipelineState(ps)
                        enc.setVertexBytes(quad, length: quad.count * 4, index: 0); enc.setFragmentBytes(&col, length: 16, index: 0)
                        enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 6)
                    }
                    if let m = err { e.log("loadstore render failed: \(m)"); return nil }
                    return e.readback(t, bpp: 4)
                }
                guard let (data, det) = e.twice(render) else { e.skip("t4loadstore", id, S3Doc, "render pass failed (see summary.txt)"); continue }
                var exp = [UInt8](repeating: 0, count: 256)
                let n = rt_s3_ls_expect(Int32(li), Int32(si), Int32(pat), &exp)
                let cls = Int(rt_s3_ls_class(Int32(li), Int32(si)))
                if n == 0 { exp = [] }
                var note = "8x8 RGBA8, previous content = pattern \(pat == 0 ? "P" : "Q"), 4x4 block drawn in (0,1,0,1), clear colour (1,0,1,1)"
                if cls == S3Und {
                    var same = true, sameClear = true, zero = true, block = true
                    for y in 0..<8 { for x in 0..<8 {
                        let o = (y * 8 + x) * 4; let inBlock = x >= 2 && x < 6 && y >= 2 && y < 6
                        let px = Array(data[o..<(o + 4)])
                        if inBlock { if px != [0, 255, 0, 255] { block = false } }
                        else {
                            if px != Array(p[o..<(o + 4)]) { same = false }
                            if px != [255, 0, 255, 255] { sameClear = false }
                            if px != [0, 0, 0, 0] { zero = false }
                        }
                    } }
                    note += "; UNDEFINED by the documentation, observation only, never an expected value: pixels outside the block equal the previous content: \(same ? "yes" : "no"); equal the clear colour: \(sameClear ? "yes" : "no"); all zero: \(zero ? "yes" : "no"); block equals the draw colour: \(block ? "yes" : "no")"
                }
                e.record(test: "t4loadstore", id: id, cls: cls, fmt: "rgba8unorm", w: 8, h: 8, bpr: 32, elem: "u8", tol: "exact", data: data, expected: exp, det: det, note: note)
            } }
        }
    }
}
