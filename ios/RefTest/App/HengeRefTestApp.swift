import SwiftUI

@main
struct HengeRefTestApp: App {
    var body: some Scene { WindowGroup { ContentView() } }
}

struct TestItem: Identifiable {
    let id = UUID()
    let title: String, detail: String
    let scenario: String, mb: UInt
}

struct ContentView: View {
    // The USB tests run tests/test_usb_stream.c on the real virtqueue rings (devices/virtio.c) with a test-side guest driver; data is generated in memory, nothing is stored.
    let usb: [TestItem] = [
        .init(title: "USB 기본 (64 MiB × 3 스트림)", detail: "OUT 2개 + IN 1개 동시, 바이트 단위 순서 검증", scenario: "stream", mb: 64),
        .init(title: "USB 단일 스트림 6 GiB", detail: "OUT 한 줄기 6 GiB (Cryptex 규모), 메모리만 사용", scenario: "single", mb: 6144),
        .init(title: "USB 다중 스트림 (2 GiB × 3)", detail: "합계 6 GiB 동시 송수신", scenario: "stream", mb: 2048),
        .init(title: "USB 정체·버퍼 포화 (256 MiB × 3)", detail: "게스트가 무작위로 멈춤", scenario: "stall_heavy", mb: 256),
        .init(title: "USB 전체 시나리오 (버퍼 크기 변형 포함, 64 MiB)", detail: "16390 / 70000 바이트 버퍼, 16384 바이트(잘림 계수 확인)", scenario: "all", mb: 64),
    ]
    @State private var log = "범위: USB 시험은 libusb 대체 계층 + virtio 링(실제 코드) + 시험용 게스트 드라이버입니다. usbmuxd 패킷 계층과 macOS 게스트 드라이버는 포함하지 않습니다. Metal 시험은 일반 셰이더만 실행하며 게스트 AIR는 실행하지 않습니다.\n"
    @State private var running = false

    var body: some View {
        NavigationStack {
            List {
                Section("USB 통신") {
                    ForEach(usb) { t in
                        Button { runUSB(t) } label: { VStack(alignment: .leading) { Text(t.title); Text(t.detail).font(.caption).foregroundStyle(.secondary) } }.disabled(running)
                    }
                }
                Section("Metal 그래픽") {
                    Button("Metal 기본 (ColorFill, 셰이더 그리기, RGBA16Float)") { runMetal() }.disabled(running)
                }
                Section("결과") {
                    Text(log).font(.system(size: 11, design: .monospaced)).textSelection(.enabled)
                    ShareLink(item: log) { Label("결과 텍스트 공유", systemImage: "square.and.arrow.up") }
                }
            }
            .navigationTitle("Henge Reference Test")
        }
    }

    func append(_ s: String) { DispatchQueue.main.async { log += s } }

    func runUSB(_ t: TestItem) {
        running = true
        append("\n=== \(t.title) · \(Date().formatted(date: .omitted, time: .standard))\n")
        let t0 = Date()
        DispatchQueue.global(qos: .userInitiated).async {
            var buf = [CChar](repeating: 0, count: 1 << 16)
            let rc = hv_reftest_usb(t.scenario, t.mb, &buf, buf.count)
            let text = String(cString: buf)
            append(text + "결과 코드 \(rc) (\(rc == 0 ? "모두 통과" : rc == 1 ? "검사 실패" : "알 수 없음")), 경과 \(Int(Date().timeIntervalSince(t0))) s\n")
            DispatchQueue.main.async { running = false }
        }
    }

    func runMetal() {
        running = true
        append("\n=== Metal 기본 · \(Date().formatted(date: .omitted, time: .standard))\n")
        DispatchQueue.global(qos: .userInitiated).async {
            let r = MetalCheck.run()
            append(r.text + (r.ok ? "Metal 기본: 모두 통과\n" : "Metal 기본: 실패 있음\n"))
            DispatchQueue.main.async { running = false }
        }
    }
}
