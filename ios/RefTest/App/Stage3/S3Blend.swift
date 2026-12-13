// SPDX-License-Identifier: MIT
// Henge Reference Test stage 3, T1 (fixed-function blend matrix) and T2b (synthetic shadow-ring composite, the control for the "black L" question). NOT compiled where written.
import Foundation
import Metal

enum S3Blend {
    static func run(_ e: S3Env) {
        guard let lib = e.library("s3_blend") else {
            e.skip("t1blend", "blend-all", S3Doc, "s3_blend.metal.txt did not compile on this device (see compiles in manifest.json)")
            e.skip("t2bring", "ring-all", S3Doc, "s3_blend.metal.txt did not compile on this device (see compiles in manifest.json)")
            return
        }
        blendMatrix(e, lib)
        ring(e, lib)
    }

    // MARK: T1
    /// pixel (x, y) of the n x n target: destination colour D[x] written first (blend off), then source colour S[y] drawn with the blend configuration under test.
    static func blendMatrix(_ e: S3Env, _ lib: MTLLibrary) {
        let fmts: [(String, MTLPixelFormat, Int, Int, String, String)] = [   // name, pixel format, bgra flag, mode (0 unorm8, 1 half), element, tolerance
            ("rgba8", .rgba8Unorm, 0, 0, "u8", "lsb:1"), ("bgra8", .bgra8Unorm, 1, 0, "u8", "lsb:1"), ("rgba16f", .rgba16Float, 0, 1, "f16", "ulp:1")]
        var bc = [Float](repeating: 0, count: 4)
        rt_s3_blend_color(&bc)
        for (name, pf, bgra, mode, elem, tol) in fmts {
            let n = Int(rt_s3_blend_grid(Int32(mode)))
            let bpp = mode == 1 ? 8 : 4
            let first = e.makeTex(pf, n, n)
            if first == nil { for i in 0..<Int(rt_s3_blend_config_count()) { e.skip("t1blend", "blend-\(name)-c\(s3pad2(i))", S3Doc, "render target \(name) could not be created") }; continue }
            var S = [Float](repeating: 0, count: 64), D = [Float](repeating: 0, count: 64)
            rt_s3_blend_tables(Int32(mode), &S, &D)
            var dstCols = [Float](), srcCols = [Float]()
            for y in 0..<n { for x in 0..<n { for c in 0..<4 { dstCols.append(D[x * 4 + c]); srcCols.append(S[y * 4 + c]) } } }
            guard let dstBuf = e.buffer(dstCols), let srcBuf = e.buffer(srcCols) else { e.skip("t1blend", "blend-\(name)", S3Doc, "buffer creation failed"); continue }
            let (plain, perr) = e.pipeline(lib, vs: "s3b_vertex", fs: "s3b_fragment", formats: [pf])
            guard let prefill = plain else { e.skip("t1blend", "blend-\(name)", S3Doc, "pipeline without blending failed: \(perr)"); continue }
            for idx in 0..<Int(rt_s3_blend_config_count()) {
                if bgra == 1 && rt_s3_blend_unorm_subset(Int32(idx)) == 0 { continue }
                var sf: Int32 = 0, df: Int32 = 0, op: Int32 = 0
                _ = rt_s3_blend_config(Int32(idx), &sf, &df, &op)
                let id = "blend-\(name)-c\(s3pad2(idx))-s\(sf)-d\(df)-o\(op)"
                guard let sfac = MTLBlendFactor(rawValue: UInt(sf)), let dfac = MTLBlendFactor(rawValue: UInt(df)), let bop = MTLBlendOperation(rawValue: UInt(op)) else {
                    e.skip("t1blend", id, S3Doc, "blend enum raw value not known to this SDK"); continue
                }
                let (bp, berr) = e.pipeline(lib, vs: "s3b_vertex", fs: "s3b_fragment", formats: [pf]) { ca, _ in
                    ca.isBlendingEnabled = true
                    ca.rgbBlendOperation = bop; ca.alphaBlendOperation = bop
                    ca.sourceRGBBlendFactor = sfac; ca.sourceAlphaBlendFactor = sfac
                    ca.destinationRGBBlendFactor = dfac; ca.destinationAlphaBlendFactor = dfac
                }
                guard let ps = bp else { e.skip("t1blend", id, S3Doc, "blend pipeline failed: \(berr)"); continue }
                func render() -> [UInt8]? {
                    guard let t = e.makeTex(pf, n, n) else { return nil }
                    let err = e.pass([S3Att(tex: t, load: .clear, store: .store, clear: MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0))]) { enc in
                        var nn = UInt32(n)
                        enc.setRenderPipelineState(prefill)
                        enc.setVertexBuffer(dstBuf, offset: 0, index: 0); enc.setVertexBytes(&nn, length: 4, index: 1)
                        enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: n * n * 6)
                        enc.setRenderPipelineState(ps)
                        enc.setBlendColor(red: bc[0], green: bc[1], blue: bc[2], alpha: bc[3])
                        enc.setVertexBuffer(srcBuf, offset: 0, index: 0)
                        enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: n * n * 6)
                    }
                    if let m = err { e.log("blend render failed: \(m)"); return nil }
                    return e.readback(t, bpp: bpp)
                }
                guard let (data, det) = e.twice(render) else { e.skip("t1blend", id, S3Doc, "render pass failed (see summary.txt)"); continue }
                var exp = [UInt8](repeating: 0, count: n * n * bpp)
                var ties: Int32 = 0
                let expCap = exp.count
                let wrote = rt_s3_blend_expect(Int32(idx), Int32(mode), Int32(bgra), &exp, expCap, &ties)
                if wrote != expCap { exp = [] }
                let cls = mode == 1 ? S3Obs : S3Doc
                let note = "grid \(n)x\(n): pixel (x,y) = destination table[x] blended with source table[y]; blend colour (0.25,0.5,0.75,0.125); same factor for rgb and alpha; near-tie pixel-channels in the expected value: \(ties); half-float blend precision is not documented, so class observed-hardware"
                e.record(test: "t1blend", id: id, cls: cls, fmt: pf == .rgba16Float ? "rgba16float" : (bgra == 1 ? "bgra8unorm" : "rgba8unorm"), w: n, h: n, bpr: n * bpp, elem: elem, tol: tol, data: data, expected: exp, det: det, note: note)
            }
        }
    }

    // MARK: T2b
    static func ring(_ e: S3Env, _ lib: MTLLibrary) {
        let nTex = 24, nTarget = 32
        var texBytes = [UInt8](repeating: 0, count: nTex * nTex * 4)
        rt_s3_ring_texture(&texBytes)
        guard let tex = e.makeTex(.rgba8Unorm, nTex, nTex, usage: [.shaderRead]) else { e.skip("t2bring", "ring-all", S3Doc, "source texture could not be created"); return }
        tex.replace(region: MTLRegionMake2D(0, 0, nTex, nTex), mipmapLevel: 0, withBytes: texBytes, bytesPerRow: nTex * 4)
        let fmts: [(String, MTLPixelFormat, Int)] = [("rgba8", .rgba8Unorm, 0), ("bgra8", .bgra8Unorm, 1), ("rgba16f", .rgba16Float, 2)]
        for bands in 0..<2 { for lin in 0..<2 {
            let sd = MTLSamplerDescriptor()
            sd.minFilter = lin == 1 ? .linear : .nearest; sd.magFilter = lin == 1 ? .linear : .nearest
            sd.sAddressMode = .clampToZero; sd.tAddressMode = .clampToZero; sd.normalizedCoordinates = true
            var q = [Float](repeating: 0, count: 32)
            let nq = Int(rt_s3_ring_quads(Int32(bands), &q))
            let dims: [Float] = [Float(nTarget), Float(nTarget), Float(nTex), Float(nTex)]
            for (name, pf, fi) in fmts {
                let id = "ring-\(bands == 1 ? "bands" : "single")-\(lin == 1 ? "linear" : "nearest")-\(name)"
                guard let smp = e.dev.makeSamplerState(descriptor: sd) else { e.skip("t2bring", id, S3Doc, "sampler state could not be created"); continue }
                let (bp, berr) = e.pipeline(lib, vs: "s3r_vertex", fs: "s3r_fragment", formats: [pf]) { ca, _ in
                    ca.isBlendingEnabled = true
                    ca.rgbBlendOperation = .add; ca.alphaBlendOperation = .add
                    ca.sourceRGBBlendFactor = .one; ca.sourceAlphaBlendFactor = .one
                    ca.destinationRGBBlendFactor = .oneMinusSourceAlpha; ca.destinationAlphaBlendFactor = .oneMinusSourceAlpha
                }
                guard let ps = bp, let qbuf = e.buffer(Array(q[0..<(nq * 8)])) else { e.skip("t2bring", id, S3Doc, "pipeline failed: \(berr)"); continue }
                let bpp = fi == 2 ? 8 : 4
                func render() -> [UInt8]? {
                    guard let t = e.makeTex(pf, nTarget, nTarget) else { return nil }
                    let bg = 21.0 / 255.0
                    let err = e.pass([S3Att(tex: t, load: .clear, store: .store, clear: MTLClearColor(red: bg, green: bg, blue: bg, alpha: 1))]) { enc in
                        enc.setRenderPipelineState(ps)
                        enc.setVertexBuffer(qbuf, offset: 0, index: 0); enc.setVertexBytes(dims, length: 16, index: 1)
                        enc.setFragmentTexture(tex, index: 0); enc.setFragmentSamplerState(smp, index: 0)
                        enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: nq * 6)
                    }
                    if let m = err { e.log("ring render failed: \(m)"); return nil }
                    return e.readback(t, bpp: bpp)
                }
                guard let (data, det) = e.twice(render) else { e.skip("t2bring", id, S3Doc, "render pass failed (see summary.txt)"); continue }
                var exp = [UInt8](repeating: 0, count: nTarget * nTarget * bpp)
                let expCap = exp.count
                let wrote = rt_s3_ring_expect(Int32(fi), &exp, expCap)
                if wrote != expCap { exp = [] }
                var probe = ""
                if fi < 2 {   // raw bytes (device channel order) at: the outer corner texel (4,4), the hairline corner texel (5,5), a straight hairline texel (5,12)
                    for (x, y) in [(4, 4), (5, 5), (5, 12)] { let o = (y * nTarget + x) * 4; probe += " (\(x),\(y))=\(data[o]),\(data[o + 1]),\(data[o + 2]),\(data[o + 3])" }
                }
                let note = "synthetic premultiplied black shadow ring + hairline frame, 24x24 texture at (4,4) of a 32x32 target, background 21/255 opaque, ONE / ONE_MINUS_SRC_ALPHA, clamp_to_zero, normalised coordinates, \(bands == 1 ? "4 band quads" : "1 quad"); probes:\(probe)"
                e.record(test: "t2bring", id: id, cls: fi == 2 ? S3Obs : S3Doc, fmt: pf == .rgba16Float ? "rgba16float" : (fi == 1 ? "bgra8unorm" : "rgba8unorm"), w: nTarget, h: nTarget, bpr: nTarget * bpp,
                         elem: fi == 2 ? "f16" : "u8", tol: fi == 2 ? "ulp:1" : "lsb:1", data: data, expected: exp, det: det, note: note)
            }
        } }
    }
}
