// SPDX-License-Identifier: MIT
// Henge Reference Test stage 3, priority batch P1-P6 (docs/metal-stage3-priority.md). Synthetic reproduction of six questions, NOT guest command replay.
// Every recorded case holds the bytes this device returned; expected values come from Core/rt_s3.c (plain C, host-tested). Errors are recorded, not hidden.
// NOT compiled where written (CI compiles it). Nothing here has run on an Apple GPU.
import Foundation
import Metal

enum S3Priority {
    static func le32(_ v: UInt32) -> [UInt8] { return [UInt8(v & 0xff), UInt8((v >> 8) & 0xff), UInt8((v >> 16) & 0xff), UInt8(v >> 24)] }
    static func floats(_ f: [Float]) -> [UInt8] { return f.withUnsafeBufferPointer { Array(UnsafeRawBufferPointer($0)) } }
    static func errNote(_ err: String?) -> String { return err ?? "no error reported" }

    /// One compute dispatch; returns the error text, or nil when the command buffer completed.
    static func dispatch(_ e: S3Env, _ ps: MTLComputePipelineState, grid: MTLSize, group: MTLSize, bind: (MTLComputeCommandEncoder) -> Void) -> String? {
        s3trace("dispatch grid \(grid.width)x\(grid.height)x\(grid.depth) group \(group.width)x\(group.height)x\(group.depth)")
        guard let cb = e.queue.makeCommandBuffer(), let enc = cb.makeComputeCommandEncoder() else { return "no command buffer or compute encoder" }
        enc.setComputePipelineState(ps)
        bind(enc)
        enc.dispatchThreads(grid, threadsPerThreadgroup: group)
        enc.endEncoding(); cb.commit(); cb.waitUntilCompleted()
        s3trace("dispatch waited, status \(cb.status.rawValue)")
        if cb.status != .completed { return "command buffer status \(cb.status.rawValue): \(cb.error?.localizedDescription ?? "")" }
        return nil
    }

    static func pipeline(_ e: S3Env, _ lib: MTLLibrary, _ name: String) -> (MTLComputePipelineState?, String) {
        s3trace("pipeline \(name) start")
        guard let fn = lib.makeFunction(name: name) else { return (nil, "function \(name) not found in the library") }
        do { return (try e.dev.makeComputePipelineState(function: fn), "") } catch { return (nil, "\(error)") }
    }

    static func texture(_ e: S3Env, _ pf: MTLPixelFormat, _ w: Int, _ h: Int, _ bytes: [UInt8], usage: MTLTextureUsage) -> MTLTexture? {
        guard let t = e.makeTex(pf, w, h, usage: usage) else { return nil }
        t.replace(region: MTLRegionMake2D(0, 0, w, h), mipmapLevel: 0, withBytes: bytes, bytesPerRow: bytes.count / h)
        return t
    }

    /// Runs `body` twice; returns the first run's bytes and error, and 1 when both runs agree exactly (bytes and error), 0 otherwise.
    static func twiceRaw(_ body: () -> ([UInt8], String?)) -> ([UInt8], String?, Int) {
        let a = body(); let b = body()
        return (a.0, a.1, (a.0 == b.0 && a.1 == b.1) ? 1 : 0)
    }

    /// P5 sampler: nearest, normalised coordinates. addr 0 clampToEdge, 1 clampToZero, 2 border transparentBlack, 3 border opaqueWhite.
    static func sampler(_ e: S3Env, _ addr: Int) -> MTLSamplerState? {
        let d = MTLSamplerDescriptor()
        d.minFilter = .nearest; d.magFilter = .nearest; d.normalizedCoordinates = true
        switch addr {
        case 0: d.sAddressMode = .clampToEdge; d.tAddressMode = .clampToEdge
        case 1: d.sAddressMode = .clampToZero; d.tAddressMode = .clampToZero
        default:
            d.sAddressMode = .clampToBorderColor; d.tAddressMode = .clampToBorderColor
            d.borderColor = addr == 2 ? .transparentBlack : .opaqueWhite
        }
        return e.dev.makeSamplerState(descriptor: d)
    }

    static func run(_ e: S3Env) {
        guard let lib = e.library("s3_priority") else {
            for t in ["p1half", "p2view", "p3ycc", "p4bound", "p5addr", "p6premul"] {
                e.skip(t, t + "-all", S3Doc, "s3_priority.metal.txt did not compile on this device (see compiles in manifest.json)")
            }
            return
        }
        s3trace("P1 start"); p1(e, lib); s3trace("P2 start"); p2(e, lib); s3trace("P3 start"); p3(e, lib)
        s3trace("P4 start"); p4(e, lib); s3trace("P5 start"); p5(e, lib); s3trace("P6 start"); p6(e, lib); s3trace("priority done")
    }

    // MARK: P1 R32Uint texture read as half
    /// The control (texture2d<uint> read of the same texels) is recorded first; then the half-typed sample of the r32Uint texture, whatever the device reports.
    static func p1(_ e: S3Env, _ lib: MTLLibrary) {
        var texels = [UInt32](repeating: 0, count: 16)
        rt_s3p_r32_texels(&texels)
        let texBytes = texels.flatMap { le32($0) }
        guard let tr = texture(e, .r32Uint, 4, 4, texBytes, usage: [.shaderRead]) else {
            e.skip("p1half", "r32uint-read-control", S3Doc, "texture r32Uint could not be created"); return
        }
        let (pu, eu) = pipeline(e, lib, "s3p_uint_read")
        if let pu = pu, let ob = e.dev.makeBuffer(length: 64, options: .storageModeShared) {
            let (rb, err, det) = twiceRaw { () -> ([UInt8], String?) in
                let err = dispatch(e, pu, grid: MTLSize(width: 16, height: 1, depth: 1), group: MTLSize(width: 16, height: 1, depth: 1)) { enc in
                    enc.setTexture(tr, index: 0); enc.setBuffer(ob, offset: 0, index: 0)
                }
                return (Array(UnsafeRawBufferPointer(start: ob.contents(), count: 64)), err)
            }
            e.record(test: "p1half", id: "r32uint-read-control", cls: S3Doc, fmt: "u32 read() of r32Uint (control)", w: 16, h: 1, bpr: 64, elem: "u32", tol: "exact",
                     data: rb, expected: texBytes, det: det, note: "control for the half sample: the same texels read with texture2d<uint>; expected = the texel values written; \(errNote(err))")
        } else {
            e.skip("p1half", "r32uint-read-control", S3Doc, "pipeline failed: \(eu)")
        }

        let uv: [Float] = [0.125, 0.125, 0.375, 0.125, 0.625, 0.375, 0.875, 0.875, 0.5, 0.5]
        let (ph, eh) = pipeline(e, lib, "s3p_half_sample")
        guard let phs = ph else { e.skip("p1half", "r32uint-sampled-as-half", S3Obs, "compute pipeline creation failed (observed): \(eh)"); return }
        guard let smp = sampler(e, 0), let ob = e.dev.makeBuffer(length: 80, options: .storageModeShared) else {
            e.skip("p1half", "r32uint-sampled-as-half", S3Obs, "sampler or output buffer could not be created"); return
        }
        let (rb, err, det) = twiceRaw { () -> ([UInt8], String?) in
            let err = dispatch(e, phs, grid: MTLSize(width: 5, height: 1, depth: 1), group: MTLSize(width: 5, height: 1, depth: 1)) { enc in
                enc.setTexture(tr, index: 0); enc.setSamplerState(smp, index: 0)
                enc.setBytes(uv, length: uv.count * 4, index: 0); enc.setBuffer(ob, offset: 0, index: 1)
            }
            return (Array(UnsafeRawBufferPointer(start: ob.contents(), count: 80)), err)
        }
        e.record(test: "p1half", id: "r32uint-sampled-as-half", cls: S3Obs, fmt: "rgba32float out (r32uint texture declared texture2d<half>)", w: 5, h: 1, bpr: 80, elem: "bytes", tol: "exact",
                 data: rb, expected: [], det: det, note: "no expected value: the declared type does not match the bound format; the pipeline compiled and the dispatch reported: \(errNote(err))")
    }

    // MARK: P2 texture view reinterpretation
    /// Writes through the native-format texture, then reads the same memory through a view of another pixel format. The raw bytes are recorded.
    static func p2(_ e: S3Env, _ lib: MTLLibrary) {
        let (pw, ew) = pipeline(e, lib, "s3p_write_u4")
        guard let pw = pw else { e.skip("p2view", "write-all", S3Obs, "compute pipeline creation failed (observed): \(ew)"); return }
        var vals = [UInt32](); vals.reserveCapacity(64)
        for k in 0..<16 { vals += [0x3F800000 + UInt32(k), 0x7F800000, 0xDEADBEEF ^ UInt32(k), UInt32(k)] }   // texel k: 1.0+k bits, +inf bits, sentinel-like, k
        guard let vb = e.dev.makeBuffer(bytes: vals, length: vals.count * 4, options: .storageModeShared) else { e.skip("p2view", "write-all", S3Obs, "value buffer could not be created"); return }
        let fullBytes = vals.flatMap { le32($0) }                    // 256 bytes: the rgba32Uint texels as written
        let xBytes = (0..<16).flatMap { le32(vals[$0 * 4]) }          // 64 bytes: the .x channel only (for r32Uint)
        viewCase(e, pw, vb, id: "rgba32uint-to-rgba32float", basePF: .rgba32Uint, baseBpp: 16, viewPF: .rgba32Float, viewBpp: 16, expected: fullBytes,
                 note: "same size (16 bytes per pixel): written as rgba32Uint, read as rgba32Float; expected = the bytes written (identity)")
        viewCase(e, pw, vb, id: "r32uint-to-bgra8", basePF: .r32Uint, baseBpp: 4, viewPF: .bgra8Unorm, viewBpp: 4, expected: xBytes,
                 note: "same size (4 bytes per pixel): written as r32Uint (.x), read as bgra8Unorm; expected = .x bytes written")
        // Not run: on the A17 Pro run the app terminated inside makeTextureView for the 16-to-8 byte case (trace v2, last line before the stop).
        // Recorded as skipped so the other cases are not lost; this is not a measured value. Re-enable only with a fresh trace that shows the call returns.
        e.skip("p2view", "rgba32uint-to-rgba16float", S3Obs, "not run: a different-size makeTextureView (16 to 8 bytes per pixel) terminated the app on the A17 Pro run (trace v2); no value measured")
        e.skip("p2view", "rgba32uint-to-bgra8", S3Obs, "not run: a different-size makeTextureView (16 to 4 bytes per pixel) skipped with the same cause as the 16-to-8 case; no value measured")
    }

    /// Isolated probe for the two different-size view cases that ended the app. Nothing else runs. Every step is traced to the console and the trace file BEFORE the call that may stop the app,
    /// so the last trace line names the call. A returned nil or a normal return is recorded as such; this measures nothing about pixel contents.
    static func probeDiffSizeViews() -> String {
        S3Trace.rotate(); s3trace("probe start")
        guard let e = S3Env() else { return "probe: no Metal device\n" }
        var out = "probe: device \(e.dev.name)\n"
        let cases: [(MTLPixelFormat, Int, MTLPixelFormat, Int, String)] = [
            (.rgba32Uint, 16, .rgba16Float, 8, "rgba32uint-to-rgba16float"),
            (.rgba32Uint, 16, .bgra8Unorm, 4, "rgba32uint-to-bgra8"),
            (.r32Uint, 4, .rgba8Unorm, 4, "control-r32uint-to-rgba8unorm-same-size")]   // control: same size, must return
        for (bpf, bb, vpf, vb, id) in cases {
            s3trace("probe \(id): create base")
            guard let base = texture(e, bpf, 4, 4, [UInt8](repeating: 0, count: 16 * bb), usage: [.shaderRead, .shaderWrite, .pixelFormatView]) else { out += "\(id): base texture could not be created\n"; continue }
            s3trace("probe \(id): makeTextureView(\(vpf.rawValue)) on \(bpf.rawValue), \(bb) to \(vb) bytes per pixel: CALL")
            let v = base.makeTextureView(pixelFormat: vpf)
            s3trace("probe \(id): RETURNED \(v == nil ? "nil" : "a texture")")
            out += "\(id): makeTextureView returned \(v == nil ? "nil" : "a texture") (\(bb) to \(vb) bytes per pixel)\n"
        }
        s3trace("probe done")
        return out
    }

    static func viewCase(_ e: S3Env, _ pw: MTLComputePipelineState, _ vb: MTLBuffer, id: String, basePF: MTLPixelFormat, baseBpp: Int, viewPF: MTLPixelFormat, viewBpp: Int,
                         expected: [UInt8], note: String) {
        guard let base = texture(e, basePF, 4, 4, [UInt8](repeating: 0, count: 16 * baseBpp), usage: [.shaderRead, .shaderWrite, .pixelFormatView]) else {
            e.skip("p2view", id, S3Obs, "base texture \(basePF) could not be created"); return
        }
        s3trace("makeTextureView \(viewPF.rawValue) on \(basePF.rawValue) start")
        guard let vw = base.makeTextureView(pixelFormat: viewPF) else {
            e.skip("p2view", id, S3Obs, "observed: makeTextureView(\(viewPF)) returned nil for a \(basePF) base (bytes per pixel \(baseBpp) and \(viewBpp)); no readback taken"); return
        }
        let (rb, err, det) = twiceRaw { () -> ([UInt8], String?) in
            let werr = dispatch(e, pw, grid: MTLSize(width: 4, height: 4, depth: 1), group: MTLSize(width: 4, height: 4, depth: 1)) { enc in
                enc.setTexture(base, index: 0); enc.setBuffer(vb, offset: 0, index: 0)
            }
            return (e.readback(vw, bpp: viewBpp), werr)
        }
        e.record(test: "p2view", id: id, cls: S3Obs, fmt: "raw bytes (\(viewPF) view of \(basePF) base)", w: 4, h: 4, bpr: 4 * viewBpp, elem: "bytes", tol: "exact",
                 data: rb, expected: expected, det: det, note: note + "; write: \(errNote(err))")
    }

    // MARK: P3 YCbCr BT.601 full range, single and double conversion
    static func p3(_ e: S3Env, _ lib: MTLLibrary) {
        let n = 45
        let (pp, ep) = pipeline(e, lib, "s3p_ycc")
        guard let pp = pp else { e.skip("p3ycc", "ycc-all", S3Obs, "compute pipeline creation failed (observed): \(ep)"); return }
        var ycc = [UInt8](repeating: 0, count: n * 3)
        rt_s3p_ycc_points(&ycc)
        var inRGBA = [UInt8](); for i in 0..<n { inRGBA += [ycc[i * 3], ycc[i * 3 + 1], ycc[i * 3 + 2], 255] }
        var single = [UInt8](repeating: 0, count: n * 4), dbl = [UInt8](repeating: 0, count: n * 4)
        rt_s3p_ycc_expect(ycc, &single, &dbl)
        guard let tin = texture(e, .rgba8Unorm, n, 1, inRGBA, usage: [.shaderRead]),
              let t1 = e.makeTex(.rgba8Unorm, n, 1, usage: [.shaderRead, .shaderWrite]),
              let t2 = e.makeTex(.rgba8Unorm, n, 1, usage: [.shaderRead, .shaderWrite]) else {
            e.skip("p3ycc", "ycc-all", S3Obs, "textures could not be created"); return
        }
        let grid = MTLSize(width: n, height: 1, depth: 1)
        let once = { () -> ([UInt8], [UInt8], String) in
            let e1 = dispatch(e, pp, grid: grid, group: grid) { enc in enc.setTexture(tin, index: 0); enc.setTexture(t1, index: 1) }
            let o1 = e.readback(t1, bpp: 4)
            let e2 = dispatch(e, pp, grid: grid, group: grid) { enc in enc.setTexture(t1, index: 0); enc.setTexture(t2, index: 1) }
            let o2 = e.readback(t2, bpp: 4)
            return (o1, o2, [e1, e2].compactMap { $0 }.joined(separator: "; "))
        }
        let a = once(), b = once()
        let det = (a.0 == b.0 && a.1 == b.1 && a.2 == b.2) ? 1 : 0
        let err = a.2.isEmpty ? "no error reported" : a.2
        e.record(test: "p3ycc", id: "ycc-single-bt601-full", cls: S3Obs, fmt: "rgba8unorm out (one YCbCr to RGB conversion)", w: n, h: 1, bpr: n * 4, elem: "u8", tol: "lsb:1",
                 data: a.0, expected: single, det: det, note: "input texel (Y,Cb,Cr,255) for (0,0,0) -> (0,135,0), (0,128,128) -> (0,0,0); BT.601 full range, clamp then round; max diff is in the cmp text; \(err)")
        e.record(test: "p3ycc", id: "ycc-double-bt601-full", cls: S3Obs, fmt: "rgba8unorm out (the single output converted again)", w: n, h: 1, bpr: n * 4, elem: "u8", tol: "lsb:1",
                 data: a.1, expected: dbl, det: det, note: "second dispatch reads the first output as (Y,Cb,Cr); expected = the same equations applied twice in Core/rt_s3.c; \(err)")
    }

    // MARK: P4 RGBA32Uint view write with a dispatch smaller than the texture
    static func p4(_ e: S3Env, _ lib: MTLLibrary) {
        let (pb, eb) = pipeline(e, lib, "s3p_write_bound")
        guard let pb = pb else { e.skip("p4bound", "dispatch-5x5-on-8x8", S3Doc, "compute pipeline creation failed (observed): \(eb)"); return }
        var start = [UInt8](repeating: 0, count: 1024), want = [UInt8](repeating: 0, count: 1024)
        rt_s3p_boundary(0, &start)
        rt_s3p_boundary(1, &want)
        guard let base = texture(e, .rgba32Uint, 8, 8, start, usage: [.shaderRead, .shaderWrite, .pixelFormatView]),
              let wv = base.makeTextureView(pixelFormat: .rgba32Uint) else {
            e.skip("p4bound", "dispatch-5x5-on-8x8", S3Doc, "texture or identity view could not be created"); return
        }
        let once = { () -> ([UInt8], String?) in
            base.replace(region: MTLRegionMake2D(0, 0, 8, 8), mipmapLevel: 0, withBytes: start, bytesPerRow: 128)   // sentinel start state (CPU write, not a GPU write)
            let err = dispatch(e, pb, grid: MTLSize(width: 5, height: 5, depth: 1), group: MTLSize(width: 5, height: 5, depth: 1)) { enc in enc.setTexture(wv, index: 0) }
            return (e.readback(base, bpp: 16), err)
        }
        let a = once(), b = once()
        let det = (a.0 == b.0 && a.1 == b.1) ? 1 : 0
        e.record(test: "p4bound", id: "dispatch-5x5-on-8x8", cls: S3Doc, fmt: "raw bytes rgba32Uint 8x8 (written through an identity view)", w: 8, h: 8, bpr: 128, elem: "bytes", tol: "exact",
                 data: a.0, expected: want, det: det, note: "dispatch extent 5x5 over an 8x8 texture; texels outside keep the sentinel A5A5..; expected from Core/rt_s3.c; \(errNote(a.1))")
    }

    // MARK: P5 sampler address modes on a uniform source
    static func p5(_ e: S3Env, _ lib: MTLLibrary) {
        let (ps, es) = pipeline(e, lib, "s3p_sample_uniform")
        guard let ps = ps else { e.skip("p5addr", "uniform-all", S3Obs, "compute pipeline creation failed (observed): \(es)"); return }
        var px = [UInt8](repeating: 0, count: 4)
        rt_s3p_uniform_texel(&px)
        let uniform = (0..<16).flatMap { _ in px }
        guard let tex = texture(e, .rgba8Unorm, 4, 4, uniform, usage: [.shaderRead]) else { e.skip("p5addr", "uniform-all", S3Obs, "texture could not be created"); return }
        var uv = [Float](repeating: 0, count: 16)
        rt_s3p_sample_points(&uv)
        let names = ["clamp-to-edge", "clamp-to-zero", "clamp-to-border-transparent", "clamp-to-border-opaque-white"]
        let grid = MTLSize(width: 8, height: 1, depth: 1)
        for addr in 0..<4 {
            let id = "uniform-nearest-" + names[addr]
            let cls = addr == 0 ? S3Doc : S3Obs   // clamp-to-edge is stated by the documentation; the border and zero cases are recorded as observations
            guard let smp = sampler(e, addr), let ob = e.dev.makeBuffer(length: 128, options: .storageModeShared) else {
                e.skip("p5addr", id, cls, "sampler state (\(names[addr])) or output buffer could not be created on this device"); continue
            }
            var exp = [Float](repeating: 0, count: 32)
            rt_s3p_sample_expect(Int32(addr), &exp)
            let (rb, err, det) = twiceRaw { () -> ([UInt8], String?) in
                let err = dispatch(e, ps, grid: grid, group: grid) { enc in
                    enc.setTexture(tex, index: 0); enc.setSamplerState(smp, index: 0)
                    enc.setBytes(uv, length: uv.count * 4, index: 0); enc.setBuffer(ob, offset: 0, index: 1)
                }
                return (Array(UnsafeRawBufferPointer(start: ob.contents(), count: 128)), err)
            }
            e.record(test: "p5addr", id: id, cls: cls, fmt: "rgba32float (sample of rgba8 uniform source)", w: 8, h: 1, bpr: 128, elem: "f32", tol: "abs:1e-6",
                     data: rb, expected: floats(exp), det: det, note: "point 0 inside [0,1]^2, points 1-7 outside; nearest; expected from Core/rt_s3.c; \(errNote(err))")
        }
    }

    // MARK: P6 alpha versus premultiplied alpha of a text-mask-like source
    static func p6(_ e: S3Env, _ lib: MTLLibrary) {
        var m8 = [UInt8](repeating: 0, count: 8)
        rt_s3p_mask8(&m8)
        let maskF = m8.map { Float($0) / 255.0 }
        let colF: [Float] = [200.0 / 255.0, 100.0 / 255.0, 50.0 / 255.0, 1.0]
        let bg = MTLClearColor(red: 20.0 / 255.0, green: 40.0 / 255.0, blue: 220.0 / 255.0, alpha: 1.0)
        // id, fragment, source factor (rgb and alpha), destination factor, expected mode in Core/rt_s3.c
        let cfgs: [(String, String, MTLBlendFactor, MTLBlendFactor, Int32)] = [
            ("straight-sourcealpha", "s3p_frag_straight", .sourceAlpha, .oneMinusSourceAlpha, 2),
            ("premul-one", "s3p_frag_premul", .one, .oneMinusSourceAlpha, 0),
            ("straight-one-wrong-pairing", "s3p_frag_straight", .one, .oneMinusSourceAlpha, 1),
        ]
        for (name, fs, src, dst, mode) in cfgs {
            let id = "mask8-" + name
            let d = MTLRenderPipelineDescriptor()
            guard let v = lib.makeFunction(name: "s3p_fsvs"), let f = lib.makeFunction(name: fs) else { e.skip("p6premul", id, S3Doc, "shader function missing"); continue }
            d.vertexFunction = v; d.fragmentFunction = f
            d.colorAttachments[0].pixelFormat = .rgba8Unorm
            d.colorAttachments[0].isBlendingEnabled = true
            d.colorAttachments[0].rgbBlendOperation = .add; d.colorAttachments[0].alphaBlendOperation = .add
            d.colorAttachments[0].sourceRGBBlendFactor = src; d.colorAttachments[0].destinationRGBBlendFactor = dst
            d.colorAttachments[0].sourceAlphaBlendFactor = src; d.colorAttachments[0].destinationAlphaBlendFactor = dst
            let ps: MTLRenderPipelineState
            do { ps = try e.dev.makeRenderPipelineState(descriptor: d) } catch { e.skip("p6premul", id, S3Doc, "render pipeline failed (observed): \(error)"); continue }
            var exp = [UInt8](repeating: 0, count: 32)
            rt_s3p_blend_expect(mode, &exp)
            let expected = (0..<8).flatMap { _ in exp }    // 8 identical rows
            let (rb, err, det) = twiceRaw { () -> ([UInt8], String?) in
                guard let tgt = e.makeTex(.rgba8Unorm, 8, 8) else { return ([], "target texture could not be created") }
                let err = e.pass([S3Att(tex: tgt, load: .clear, store: .store, clear: bg)]) { enc in
                    enc.setRenderPipelineState(ps)
                    enc.setFragmentBytes(maskF, length: maskF.count * 4, index: 0)
                    enc.setFragmentBytes(colF, length: colF.count * 4, index: 1)
                    enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
                }
                return (e.readback(tgt, bpp: 4), err)
            }
            e.record(test: "p6premul", id: id, cls: S3Doc, fmt: "rgba8unorm raw (8x8 target, blend over clear colour 20,40,220,255)", w: 8, h: 8, bpr: 32, elem: "u8", tol: "lsb:1",
                     data: rb, expected: expected, det: det, note: "mask 0,32,...,255 across x; colour 200,100,50; mode \(mode) in Core/rt_s3.c; \(errNote(err))")
        }
    }
}
