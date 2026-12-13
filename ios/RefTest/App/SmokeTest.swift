import Foundation
import Metal

/// Small first check (one compute test, one render test) so a first run shows within a second whether this host (the iPad app, or Swift Playgrounds on an iPad) runs Metal at all.
/// Independent of the 265 stage 3 cases and of Core/*.c.
enum SmokeTest {
    static func compute() -> (ok: Bool, text: String) {
        guard let dev = MTLCreateSystemDefaultDevice(), let q = dev.makeCommandQueue() else { return (false, "FAIL 계산 시험: Metal 장치를 얻지 못함") }
        let src = """
        #include <metal_stdlib>
        using namespace metal;
        kernel void smoke_k(device uint *d [[buffer(0)]], uint i [[thread_position_in_grid]]) { d[i] = i * 3u + 7u; }
        """
        do {
            let lib = try dev.makeLibrary(source: src, options: nil)
            guard let fn = lib.makeFunction(name: "smoke_k") else { return (false, "FAIL 계산 시험: 함수 smoke_k 없음") }
            let ps = try dev.makeComputePipelineState(function: fn)
            let n = 256
            guard let buf = dev.makeBuffer(length: n * 4, options: .storageModeShared), let cb = q.makeCommandBuffer(), let e = cb.makeComputeCommandEncoder() else { return (false, "FAIL 계산 시험: 버퍼 또는 인코더 생성 실패") }
            memset(buf.contents(), 0, n * 4)
            e.setComputePipelineState(ps); e.setBuffer(buf, offset: 0, index: 0)
            e.dispatchThreads(MTLSize(width: n, height: 1, depth: 1), threadsPerThreadgroup: MTLSize(width: min(n, ps.maxTotalThreadsPerThreadgroup), height: 1, depth: 1))
            e.endEncoding(); cb.commit(); cb.waitUntilCompleted()
            let p = buf.contents().bindMemory(to: UInt32.self, capacity: n)
            var bad = 0
            for i in 0..<n where p[i] != UInt32(i * 3 + 7) { bad += 1 }
            let ok = cb.status == .completed && bad == 0
            return (ok, (ok ? "PASS" : "FAIL") + " 계산 시험: 장치 \(dev.name), 256개 중 틀린 값 \(bad)개, 명령 상태 \(cb.status.rawValue)")
        } catch { return (false, "FAIL 계산 시험: \(error)") }
    }

    static func render() -> (ok: Bool, text: String) {
        guard let dev = MTLCreateSystemDefaultDevice(), let q = dev.makeCommandQueue() else { return (false, "FAIL 그리기 시험: Metal 장치를 얻지 못함") }
        let src = """
        #include <metal_stdlib>
        using namespace metal;
        struct V { float4 p [[position]]; };
        vertex V smoke_vs(uint i [[vertex_id]]) { float2 P[3] = { float2(-1,-1), float2(3,-1), float2(-1,3) }; V v; v.p = float4(P[i], 0, 1); return v; }
        fragment half4 smoke_fs(V v [[stage_in]]) { return half4(0.25h, 0.5h, 0.75h, 1.0h); }
        """
        do {
            let lib = try dev.makeLibrary(source: src, options: nil)
            let pdsc = MTLRenderPipelineDescriptor()
            pdsc.vertexFunction = lib.makeFunction(name: "smoke_vs"); pdsc.fragmentFunction = lib.makeFunction(name: "smoke_fs"); pdsc.colorAttachments[0].pixelFormat = .bgra8Unorm
            let ps = try dev.makeRenderPipelineState(descriptor: pdsc)
            let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .bgra8Unorm, width: 32, height: 32, mipmapped: false)
            d.usage = [.renderTarget, .shaderRead]; d.storageMode = .shared
            guard let t = dev.makeTexture(descriptor: d) else { return (false, "FAIL 그리기 시험: 텍스처 생성 실패") }
            let pd = MTLRenderPassDescriptor()
            pd.colorAttachments[0].texture = t; pd.colorAttachments[0].loadAction = .clear; pd.colorAttachments[0].storeAction = .store
            pd.colorAttachments[0].clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0)
            guard let cb = q.makeCommandBuffer(), let e = cb.makeRenderCommandEncoder(descriptor: pd) else { return (false, "FAIL 그리기 시험: 명령 버퍼 또는 인코더 생성 실패") }
            e.setRenderPipelineState(ps); e.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3); e.endEncoding(); cb.commit(); cb.waitUntilCompleted()
            var px = [UInt8](repeating: 0, count: 4)
            t.getBytes(&px, bytesPerRow: 128, from: MTLRegionMake2D(16, 16, 1, 1), mipmapLevel: 0)   // B,G,R,A
            let ok = cb.status == .completed && abs(Int(px[2]) - 64) <= 1 && abs(Int(px[1]) - 128) <= 1 && abs(Int(px[0]) - 191) <= 1 && px[3] == 255
            return (ok, (ok ? "PASS" : "FAIL") + " 그리기 시험: 가운데 픽셀 (B,G,R,A) = \(px), 기대 (191,128,64,255)")
        } catch { return (false, "FAIL 그리기 시험: \(error)") }
    }

    static func run() -> (ok: Bool, text: String) {
        let c = compute(), r = render()
        return (c.ok && r.ok, c.text + "\n" + r.text + "\n" + (c.ok && r.ok ? "스모크 시험 통과: 이 환경에서 Metal 계산과 그리기가 동작합니다." : "스모크 시험 실패: 위 줄을 화면 캡처해서 보내 주세요."))
    }
}
