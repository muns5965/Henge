// SPDX-License-Identifier: MIT
// Henge Reference Test stage 3, T2a: viewport / scissor / edge-tie coverage bitmaps on a 16x16 R8 target. Cases that need a pixel-centre tie rule are class observed-hardware
// (the expected bitmap uses the common top-left rule; the plan marks Metal's rule as undocumented). A scissor larger than the target and a zero-size viewport are deliberately
// NOT submitted (possible validation abort). NOT compiled where written.
import Foundation
import Metal

enum S3Coverage {
    static func run(_ e: S3Env) {
        guard let lib = e.library("s3_cover") else { e.skip("t2acover", "cover-all", S3Doc, "s3_cover.metal.txt did not compile (see compiles in manifest.json)"); return }
        let (pso, perr) = e.pipeline(lib, vs: "s3c_vertex", fs: "s3c_fragment", formats: [.r8Unorm])
        guard let ps = pso else { e.skip("t2acover", "cover-all", S3Doc, "pipeline failed: \(perr)"); return }
        for i in 0..<Int(rt_s3_cov_count()) {
            var idBuf = [CChar](repeating: 0, count: 64)
            var vp = [Double](repeating: 0, count: 4)
            var hasSc: Int32 = 0, nv: Int32 = 0
            var sc = [Int32](repeating: 0, count: 4)
            var verts = [Float](repeating: 0, count: 256)
            _ = rt_s3_cov_get(Int32(i), &idBuf, &vp, &hasSc, &sc, &verts, &nv)
            let id = "cover-\(s3pad2(i))-" + String(cString: idBuf)
            var bm = [UInt8](repeating: 0, count: 256)
            var ties: Int32 = 0
            let cls = Int(rt_s3_cov_expect(Int32(i), &bm, &ties))
            let tri = Array(verts[0..<(Int(nv) * 2)])
            func render() -> [UInt8]? {
                guard let t = e.makeTex(.r8Unorm, 16, 16) else { return nil }
                let err = e.pass([S3Att(tex: t, load: .clear, store: .store, clear: MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0))]) { enc in
                    enc.setRenderPipelineState(ps)
                    enc.setViewport(MTLViewport(originX: vp[0], originY: vp[1], width: vp[2], height: vp[3], znear: 0, zfar: 1))
                    if hasSc != 0 { enc.setScissorRect(MTLScissorRect(x: Int(sc[0]), y: Int(sc[1]), width: Int(sc[2]), height: Int(sc[3]))) }
                    enc.setVertexBytes(tri, length: tri.count * 4, index: 0)
                    enc.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: Int(nv))
                }
                if let m = err { e.log("coverage render failed: \(m)"); return nil }
                return e.readback(t, bpp: 1)
            }
            guard let (data, det) = e.twice(render) else { e.skip("t2acover", id, S3Doc, "render pass failed (see summary.txt)"); continue }
            let note = "viewport (\(vp[0]), \(vp[1]), \(vp[2]) x \(vp[3])), scissor \(hasSc != 0 ? "(\(sc[0]), \(sc[1]), \(sc[2]) x \(sc[3]))" : "default"), \(nv) vertices; pixel-centre ties in the expected bitmap: \(ties) (resolved by the top-left rule, observation only when > 0)"
            e.record(test: "t2acover", id: id, cls: cls, fmt: "r8unorm coverage (255 = covered)", w: 16, h: 16, bpr: 16, elem: "u8", tol: "exact", data: data, expected: bm, det: det, note: note)
        }
    }
}
