import Foundation
import Metal

/// A basic Metal check on this device's GPU: clear colour, a compiled shader that draws a triangle, an RGBA16Float target. It tests what Apple's GPU does with plain Metal;
/// it says nothing about AIR shaders captured from a guest (not run here).
enum MetalCheck {
    static func run() -> (ok: Bool, text: String) {
        var log = ""; var ok = true
        func line(_ pass: Bool, _ s: String) { log += (pass ? "PASS " : "FAIL ") + s + "\n"; if !pass { ok = false } }
        guard let dev = MTLCreateSystemDefaultDevice(), let q = dev.makeCommandQueue() else { return (false, "FAIL no Metal device\n") }
        log += "note: device \(dev.name), unified memory \(dev.hasUnifiedMemory), apple GPU family 7: \(dev.supportsFamily(.apple7))\n"
        func target(_ fmt: MTLPixelFormat, _ w: Int, _ h: Int) -> MTLTexture? {
            let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: fmt, width: w, height: h, mipmapped: false)
            d.usage = [.renderTarget, .shaderRead]; d.storageMode = .shared
            return dev.makeTexture(descriptor: d)
        }
        // 1. clear colour into BGRA8
        if let t = target(.bgra8Unorm, 64, 64) {
            let pd = MTLRenderPassDescriptor()
            pd.colorAttachments[0].texture = t; pd.colorAttachments[0].loadAction = .clear; pd.colorAttachments[0].storeAction = .store
            pd.colorAttachments[0].clearColor = MTLClearColor(red: 1, green: 0.5, blue: 0, alpha: 1)
            if let cb = q.makeCommandBuffer(), let e = cb.makeRenderCommandEncoder(descriptor: pd) { e.endEncoding(); cb.commit(); cb.waitUntilCompleted()
                var px = [UInt8](repeating: 0, count: 4)
                t.getBytes(&px, bytesPerRow: 256, from: MTLRegionMake2D(32, 32, 1, 1), mipmapLevel: 0)
                line(cb.status == .completed && px[2] == 255 && abs(Int(px[1]) - 128) <= 1 && px[0] == 0 && px[3] == 255, "ColorFill BGRA8: pixel (B,G,R,A) = \(px)")
            } else { line(false, "ColorFill BGRA8: no command buffer") }
        } else { line(false, "ColorFill BGRA8: no texture") }
        // 2. a compiled shader drawing a full-target triangle into BGRA8 and RGBA16Float
        let src = """
        #include <metal_stdlib>
        using namespace metal;
        struct V { float4 p [[position]]; };
        vertex V vs(uint i [[vertex_id]]) { float2 P[3] = { float2(-1,-1), float2(3,-1), float2(-1,3) }; V v; v.p = float4(P[i], 0, 1); return v; }
        fragment half4 fs(V v [[stage_in]]) { return half4(0.25h, 0.5h, 0.75h, 1.0h); }
        """
        do {
            let lib = try dev.makeLibrary(source: src, options: nil)
            for (fmt, name) in [(MTLPixelFormat.bgra8Unorm, "BGRA8"), (MTLPixelFormat.rgba16Float, "RGBA16Float")] {
                let pdsc = MTLRenderPipelineDescriptor()
                pdsc.vertexFunction = lib.makeFunction(name: "vs"); pdsc.fragmentFunction = lib.makeFunction(name: "fs"); pdsc.colorAttachments[0].pixelFormat = fmt
                let ps = try dev.makeRenderPipelineState(descriptor: pdsc)
                guard let t = target(fmt, 64, 64) else { line(false, "shader draw \(name): no texture"); continue }
                let pd = MTLRenderPassDescriptor(); pd.colorAttachments[0].texture = t; pd.colorAttachments[0].loadAction = .clear; pd.colorAttachments[0].storeAction = .store
                pd.colorAttachments[0].clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0)
                guard let cb = q.makeCommandBuffer(), let e = cb.makeRenderCommandEncoder(descriptor: pd) else { line(false, "shader draw \(name): no encoder"); continue }
                e.setRenderPipelineState(ps); e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3); e.endEncoding(); cb.commit(); cb.waitUntilCompleted()
                if fmt == .bgra8Unorm {
                    var px = [UInt8](repeating: 0, count: 4); t.getBytes(&px, bytesPerRow: 256, from: MTLRegionMake2D(10, 10, 1, 1), mipmapLevel: 0)
                    line(cb.status == .completed && abs(Int(px[2]) - 64) <= 1 && abs(Int(px[1]) - 128) <= 1 && abs(Int(px[0]) - 191) <= 1, "shader draw BGRA8: (B,G,R,A) = \(px)")
                } else {
                    var px = [Float16](repeating: 0, count: 4); t.getBytes(&px, bytesPerRow: 512, from: MTLRegionMake2D(10, 10, 1, 1), mipmapLevel: 0)
                    line(cb.status == .completed && abs(Float(px[0]) - 0.25) < 0.002 && abs(Float(px[1]) - 0.5) < 0.002 && abs(Float(px[2]) - 0.75) < 0.002, "shader draw RGBA16Float: (R,G,B,A) = \(px)")
                }
            }
        } catch { line(false, "shader compile or pipeline: \(error)") }
        return (ok, log)
    }
}
