// SPDX-License-Identifier: MIT
// Henge Reference Test stage 3, T5: framebuffer fetch ([[color(n)]]) ordering on R32Uint targets. 64 overlapping full-target triangles with the non-commutative step v = v*3 + tag.
// Capability gated: programmable blending needs an Apple-family GPU; any pipeline failure is recorded as skipped. NOT compiled where written.
import Foundation
import Metal

enum S3FbFetch {
    static func run(_ e: S3Env) {
        guard e.dev.supportsFamily(.apple1) else {
            for n in ["prims", "instances", "two-draws", "mrt-c0", "mrt-c1", "prims-primitive-id"] { e.skip("t5fbfetch", "fbfetch-\(n)", S3Doc, "device does not report an Apple GPU family (programmable blending / framebuffer fetch is not assumed)") }
            return
        }
        guard let lib = e.library("s3_fbf") else { e.skip("t5fbfetch", "fbfetch-all", S3Doc, "s3_fbf.metal.txt did not compile (see compiles in manifest.json)"); return }
        var exp1 = [UInt32](repeating: 0, count: 64), exp2 = [UInt32](repeating: 0, count: 64)
        rt_s3_fbf_expect(0, &exp1); rt_s3_fbf_expect(1, &exp2)
        func u32bytes(_ v: [UInt32]) -> [UInt8] { return v.withUnsafeBufferPointer { Array(UnsafeRawBufferPointer($0)) } }
        let note0 = "8x8 R32Uint, initial value 1 written by a draw in the same pass, then 64 overlapping triangles v = v*3 + tag; documented claim: per-pixel primitive order is preserved for framebuffer fetch"
        let mrtFormats: [MTLPixelFormat] = [.r32Uint, .rg32Uint]

        // single target variants
        let (initP, e0) = e.pipeline(lib, vs: "s3f_vtx_prims", fs: "s3f_init", formats: [.r32Uint])
        let (stepP, e1) = e.pipeline(lib, vs: "s3f_vtx_prims", fs: "s3f_step", formats: [.r32Uint])
        let (stepI, e2) = e.pipeline(lib, vs: "s3f_vtx_inst", fs: "s3f_step", formats: [.r32Uint])
        func single(_ id: String, _ steps: MTLRenderPipelineState?, _ why: String, _ draws: @escaping (MTLRenderCommandEncoder) -> Void) {
            guard let ip = initP, let sp = steps else { e.skip("t5fbfetch", id, S3Doc, "pipeline failed: \(e0) \(why)"); return }
            func render() -> [UInt8]? {
                guard let t = e.makeTex(.r32Uint, 8, 8) else { return nil }
                let err = e.pass([S3Att(tex: t, load: .clear, store: .store, clear: MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0))]) { enc in
                    var base: UInt32 = 0
                    enc.setRenderPipelineState(ip); enc.setVertexBytes(&base, length: 4, index: 0); enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
                    enc.setRenderPipelineState(sp); draws(enc)
                }
                if let m = err { e.log("fbfetch render failed: \(m)"); return nil }
                return e.readback(t, bpp: 4)
            }
            guard let (data, det) = e.twice(render) else { e.skip("t5fbfetch", id, S3Doc, "render pass failed (see summary.txt)"); return }
            e.record(test: "t5fbfetch", id: id, cls: S3Doc, fmt: "r32uint", w: 8, h: 8, bpr: 32, elem: "u32", tol: "exact", data: data, expected: u32bytes(exp1), det: det, note: note0)
        }
        single("fbfetch-prims", stepP, e1) { enc in var b: UInt32 = 0; enc.setVertexBytes(&b, length: 4, index: 0); enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 192) }
        single("fbfetch-instances", stepI, e2) { enc in enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3, instanceCount: 64) }
        single("fbfetch-two-draws", stepP, e1) { enc in
            var b: UInt32 = 0
            enc.setVertexBytes(&b, length: 4, index: 0); enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 96)
            b = 32
            enc.setVertexBytes(&b, length: 4, index: 0); enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 96)
        }

        // primitive_id variant: its own library build (macro), so a compile failure only skips this case
        if let lp = e.library("s3_fbf", macros: ["S3F_PRIMID": 1]) {
            let (sp2, e3) = e.pipeline(lp, vs: "s3f_vtx_prims", fs: "s3f_step_pid", formats: [.r32Uint])
            single("fbfetch-prims-primitive-id", sp2, e3) { enc in var b: UInt32 = 0; enc.setVertexBytes(&b, length: 4, index: 0); enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 192) }
        } else { e.skip("t5fbfetch", "fbfetch-prims-primitive-id", S3Doc, "library with [[primitive_id]] in the fragment stage did not compile (see compiles in manifest.json)") }

        // two targets read, only target 0 written (target 1 has an empty write mask so it must stay (7,9))
        let (initM, e4) = e.pipeline(lib, vs: "s3f_vtx_prims", fs: "s3f_init2", formats: mrtFormats)
        let (stepM, e5) = e.pipeline(lib, vs: "s3f_vtx_prims", fs: "s3f_step_mrt", formats: mrtFormats) { ca, i in if i == 1 { ca.writeMask = [] } }
        if let ip = initM, let sp = stepM {
            func render() -> ([UInt8], [UInt8])? {
                guard let t0 = e.makeTex(.r32Uint, 8, 8), let t1 = e.makeTex(.rg32Uint, 8, 8) else { return nil }
                let clr = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0)
                let err = e.pass([S3Att(tex: t0, load: .clear, store: .store, clear: clr), S3Att(tex: t1, load: .clear, store: .store, clear: clr)]) { enc in
                    var b: UInt32 = 0
                    enc.setRenderPipelineState(ip); enc.setVertexBytes(&b, length: 4, index: 0); enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
                    enc.setRenderPipelineState(sp); enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 192)
                }
                if let m = err { e.log("fbfetch mrt render failed: \(m)"); return nil }
                return (e.readback(t0, bpp: 4), e.readback(t1, bpp: 8))
            }
            if let a = render(), let b = render() {
                let det = (a.0 == b.0 && a.1 == b.1) ? 1 : 0
                e.record(test: "t5fbfetch", id: "fbfetch-mrt-c0", cls: S3Doc, fmt: "r32uint", w: 8, h: 8, bpr: 32, elem: "u32", tol: "exact", data: a.0, expected: u32bytes(exp2), det: det, note: note0 + "; two targets: v = v*3 + tag + c1.x with c1 = (7,9) read from the second target")
                var e1b = [UInt32](); for _ in 0..<64 { e1b += [7, 9] }
                e.record(test: "t5fbfetch", id: "fbfetch-mrt-c1", cls: S3Doc, fmt: "rg32uint", w: 8, h: 8, bpr: 64, elem: "u32", tol: "exact", data: a.1, expected: u32bytes(e1b), det: det, note: "second target stays (7,9): written by the init draw, write mask empty afterwards")
            } else { e.skip("t5fbfetch", "fbfetch-mrt-c0", S3Doc, "render pass failed (see summary.txt)"); e.skip("t5fbfetch", "fbfetch-mrt-c1", S3Doc, "render pass failed (see summary.txt)") }
        } else {
            e.skip("t5fbfetch", "fbfetch-mrt-c0", S3Doc, "pipeline failed: \(e4) \(e5)"); e.skip("t5fbfetch", "fbfetch-mrt-c1", S3Doc, "pipeline failed: \(e4) \(e5)")
        }
    }
}
