// SPDX-License-Identifier: MIT
// Henge Reference Test stage 3, T3: texture sampling and reading through a compute kernel: formats A8/R8/RG8/R16F/RGBA8, address modes clampToZero and the three border colours,
// nearest and linear filtering, texture views (swizzle, BGRA8, sRGB). Every sample point has an expected value derived in Core/rt_s3.c. NOT compiled where written.
import Foundation
import Metal

enum S3Sample {
    static let nPts = 20   // = RT_S3_SMP_POINTS in Core/rt_s3.h (the host test asserts the C side is 20)
    static let pfs: [MTLPixelFormat] = [.a8Unorm, .r8Unorm, .rg8Unorm, .r16Float, .rgba8Unorm]

    static func floats(_ f: [Float]) -> [UInt8] { return f.withUnsafeBufferPointer { Array(UnsafeRawBufferPointer($0)) } }

    /// One dispatch of s3s_kernel: mode 0 sample (points are normalised coordinates), mode 1 read (points are integer texel coordinates). 4 floats per point back.
    static func kernel(_ e: S3Env, _ ps: MTLComputePipelineState, tex: MTLTexture, smp: MTLSamplerState, pts: [Float], mode: UInt32) -> [Float]? {
        let count = pts.count / 2
        guard let ob = e.dev.makeBuffer(length: count * 16, options: .storageModeShared), let cb = e.queue.makeCommandBuffer(), let enc = cb.makeComputeCommandEncoder() else { return nil }
        enc.setComputePipelineState(ps)
        enc.setTexture(tex, index: 0); enc.setSamplerState(smp, index: 0)
        enc.setBytes(pts, length: pts.count * 4, index: 0)
        enc.setBuffer(ob, offset: 0, index: 1)
        var cfg: [UInt32] = [mode, UInt32(count)]
        enc.setBytes(&cfg, length: 8, index: 2)
        enc.dispatchThreadgroups(MTLSize(width: 1, height: 1, depth: 1), threadsPerThreadgroup: MTLSize(width: 32, height: 1, depth: 1))
        enc.endEncoding(); cb.commit(); cb.waitUntilCompleted()
        if cb.status != .completed { e.log("sample kernel failed: \(cb.status.rawValue) \(cb.error?.localizedDescription ?? "")"); return nil }
        let p = ob.contents().bindMemory(to: Float.self, capacity: count * 4)
        return Array(UnsafeBufferPointer(start: p, count: count * 4))
    }

    static func sampler(_ e: S3Env, addr: Int, linear: Bool) -> MTLSamplerState? {
        let d = MTLSamplerDescriptor()
        d.minFilter = linear ? .linear : .nearest; d.magFilter = linear ? .linear : .nearest
        d.normalizedCoordinates = true
        if addr == 0 { d.sAddressMode = .clampToZero; d.tAddressMode = .clampToZero }
        else {
            d.sAddressMode = .clampToBorderColor; d.tAddressMode = .clampToBorderColor
            d.borderColor = addr == 1 ? .transparentBlack : (addr == 2 ? .opaqueBlack : .opaqueWhite)
        }
        return e.dev.makeSamplerState(descriptor: d)
    }

    static func run(_ e: S3Env) {
        guard let lib = e.library("s3_sample"), let fn = lib.makeFunction(name: "s3s_kernel") else { e.skip("t3sample", "sample-all", S3Doc, "s3_sample.metal.txt did not compile (see compiles in manifest.json)"); return }
        let ps: MTLComputePipelineState
        do { ps = try e.dev.makeComputePipelineState(function: fn) } catch { e.skip("t3sample", "sample-all", S3Doc, "compute pipeline failed: \(error)"); return }
        if ps.maxTotalThreadsPerThreadgroup < 32 { e.skip("t3sample", "sample-all", S3Doc, "maxTotalThreadsPerThreadgroup \(ps.maxTotalThreadsPerThreadgroup) < 32"); return }
        e.cap("sample_kernel_thread_execution_width", String(ps.threadExecutionWidth), raw: true)
        var texelPts = [Float](repeating: 0, count: S3Sample.nPts * 2)
        rt_s3_sample_points(&texelPts)
        let normPts = texelPts.map { $0 / 4 }
        let readPts: [Float] = (0..<5).map { (i: Int) -> [Float] in [floor(texelPts[i * 2]), floor(texelPts[i * 2 + 1])] }.flatMap { $0 }
        var base: [MTLTexture?] = []
        for f in 0..<5 {
            let bpp = Int(rt_s3_sample_bpp(Int32(f)))
            var bytes = [UInt8](repeating: 0, count: 16 * bpp)
            rt_s3_sample_texels(Int32(f), &bytes)
            if let t = e.makeTex(pfs[f], 4, 4, usage: [.shaderRead, .pixelFormatView]) {
                t.replace(region: MTLRegionMake2D(0, 0, 4, 4), mipmapLevel: 0, withBytes: bytes, bytesPerRow: 4 * bpp); base.append(t)
            } else { base.append(nil) }
        }
        // sample() matrix
        for f in 0..<5 {
            let fname = String(cString: rt_s3_sample_fmt_name(Int32(f)))
            guard let tex = base[f] else { e.skip("t3sample", "sample-\(fname)", S3Doc, "texture format \(fname) could not be created"); continue }
            for lin in 0..<2 { for addr in 0..<4 {
                let fil = lin == 1 ? "linear" : "nearest"
                guard let smp = sampler(e, addr: addr, linear: lin == 1) else { e.skip("t3sample", "sample-\(fname)-\(fil)-addr\(addr)", S3Obs, "sampler state (address mode \(addr)) could not be created on this device"); continue }
                var exp = [Float](repeating: 0, count: S3Sample.nPts * 4)
                rt_s3_sample_expect(Int32(f), Int32(addr), Int32(lin), &exp)
                guard let (rb, det) = e.twice({ () -> [UInt8]? in
                    guard let r = kernel(e, ps, tex: tex, smp: smp, pts: normPts, mode: 0) else { return nil }
                    return floats(r) }) else { e.skip("t3sample", "sample-\(fname)-\(fil)-addr\(addr)", S3Doc, "kernel failed (see summary.txt)"); continue }
                let ex = floats(exp)
                if addr == 0 {   // inside points are independent of the address mode: recorded once, under clampToZero
                    e.record(test: "t3sample", id: "sample-\(fname)-\(fil)-inside", cls: S3Doc, fmt: "rgba32float (sampled \(fname))", w: 5, h: 1, bpr: 80, elem: "f32", tol: lin == 1 ? "abs:2e-3" : "abs:1e-6",
                             data: Array(rb[0..<80]), expected: Array(ex[0..<80]), det: det, note: "5 points at texel centres inside the 4x4 texture")
                }
                e.record(test: "t3sample", id: "sample-\(fname)-\(fil)-addr\(addr)-outside", cls: S3Obs, fmt: "rgba32float (sampled \(fname))", w: 15, h: 1, bpr: 240, elem: "f32", tol: "abs:2e-3",
                         data: Array(rb[80...]), expected: Array(ex[80...]), det: det,
                         note: "15 points outside the texture, on its edges and corners, and one half-way point; address mode \(addr == 0 ? "clampToZero" : ["", "border transparentBlack", "border opaqueBlack", "border opaqueWhite"][addr]); expected follows my reading of the documented definitions (format without alpha returns alpha 1 for clampToZero), observation only")
            } }
            // read()
            if let smp = sampler(e, addr: 0, linear: false) {
                var exp = [Float](repeating: 0, count: S3Sample.nPts * 4)
                rt_s3_sample_expect(Int32(f), 0, 0, &exp)
                if let (rb, det) = e.twice({ () -> [UInt8]? in
                    guard let r = kernel(e, ps, tex: tex, smp: smp, pts: readPts, mode: 1) else { return nil }
                    return floats(r) }) {
                    e.record(test: "t3sample", id: "read-\(fname)", cls: S3Doc, fmt: "rgba32float (read \(fname))", w: 5, h: 1, bpr: 80, elem: "f32", tol: "abs:1e-6", data: rb, expected: floats(Array(exp[0..<20])), det: det, note: "read() at the same five texels")
                }
            }
        }
        // views: swizzle, BGRA8 and sRGB pixel-format views
        for v in 0..<Int(rt_s3_view_count()) {
            let vname = String(cString: rt_s3_view_name(Int32(v)))
            var bf: Int32 = 0, kind: Int32 = 0
            var sw = [Int32](repeating: 0, count: 4)
            _ = rt_s3_view_info(Int32(v), &bf, &sw, &kind)
            guard let b = base[Int(bf)] else { e.skip("t3sample", "view-\(vname)", S3Doc, "base texture missing"); continue }
            let viewPF: MTLPixelFormat = kind == 1 ? .bgra8Unorm : (kind == 2 ? .rgba8Unorm_srgb : pfs[Int(bf)])
            let sc = MTLTextureSwizzleChannels(red: MTLTextureSwizzle(rawValue: UInt8(sw[0])) ?? .red, green: MTLTextureSwizzle(rawValue: UInt8(sw[1])) ?? .green,
                                               blue: MTLTextureSwizzle(rawValue: UInt8(sw[2])) ?? .blue, alpha: MTLTextureSwizzle(rawValue: UInt8(sw[3])) ?? .alpha)
            guard let vt = b.makeTextureView(pixelFormat: viewPF, textureType: .type2D, levels: 0..<1, slices: 0..<1, swizzle: sc), let smp = sampler(e, addr: 0, linear: false) else {
                e.skip("t3sample", "view-\(vname)", S3Doc, "texture view could not be created"); continue
            }
            var exp = [Float](repeating: 0, count: 20)
            rt_s3_view_expect(Int32(v), &exp)
            let tol = v == 10 ? "abs:2e-3" : "abs:1e-6"
            for mode in 0..<2 {
                let pts = mode == 0 ? Array(normPts[0..<10]) : readPts
                if let (rb, det) = e.twice({ () -> [UInt8]? in
                    guard let r = kernel(e, ps, tex: vt, smp: smp, pts: pts, mode: UInt32(mode)) else { return nil }
                    return floats(r) }) {
                    e.record(test: "t3sample", id: "view-\(vname)-\(mode == 0 ? "sample" : "read")", cls: mode == 0 ? S3Doc : S3Obs, fmt: "rgba32float (view \(vname))", w: 5, h: 1, bpr: 80, elem: "f32", tol: tol,
                             data: rb, expected: floats(exp), det: det, note: "swizzle raw \(sw) (0 zero, 1 one, 2 r, 3 g, 4 b, 5 a), view kind \(kind) (0 same format, 1 BGRA8, 2 RGBA8 sRGB); read() through a swizzled view is observation only")
                } else { e.skip("t3sample", "view-\(vname)-\(mode == 0 ? "sample" : "read")", S3Doc, "kernel failed (see summary.txt)") }
            }
        }
    }
}
