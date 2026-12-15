import SwiftUI
import UniformTypeIdentifiers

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
    #if !REFTEST_NO_USB
    // The USB tests run tests/test_usb_stream.c on the real virtqueue rings (devices/virtio.c) with a test-side guest driver; data is generated in memory, nothing is stored.
    let usb: [TestItem] = [
        .init(title: "USB 기본 (64 MiB × 3 스트림)", detail: "OUT 2개 + IN 1개 동시, 바이트 단위 순서 검증", scenario: "stream", mb: 64),
        .init(title: "USB 단일 스트림 6 GiB", detail: "OUT 한 줄기 6 GiB (Cryptex 규모), 메모리만 사용", scenario: "single", mb: 6144),
        .init(title: "USB 다중 스트림 (2 GiB × 3)", detail: "합계 6 GiB 동시 송수신", scenario: "stream", mb: 2048),
        .init(title: "USB 정체·버퍼 포화 (256 MiB × 3)", detail: "게스트가 무작위로 멈춤", scenario: "stall_heavy", mb: 256),
        .init(title: "USB 전체 시나리오 (버퍼 크기 변형 포함, 64 MiB)", detail: "16390 / 70000 바이트 버퍼, 16384 바이트(잘림 계수 확인)", scenario: "all", mb: 64),
    ]
    #endif
    @State private var smokeText = "아직 실행하지 않음"
    @State private var log = "범위: USB 시험은 libusb 대체 계층 + virtio 링(실제 코드) + 시험용 게스트 드라이버입니다. usbmuxd 패킷 계층과 macOS 게스트 드라이버는 포함하지 않습니다. Metal 시험은 일반 셰이더와 고정 MSL 목록을 실행하며, 가져온 번들의 AIR는 metallib 형태일 때만 실행합니다.\n" + S3Trace.lastRunNote()
    @State private var running = false
    #if !REFTEST_NO_STAGE2
    @State private var imported: FailureImport? = nil
    #endif
    @State private var showPicker = false
    @State private var zipURL: URL? = nil
    @State private var zip3URL: URL? = nil

    var body: some View {
        NavigationStack {
            List {
                Section("스모크 시험 (먼저 실행: Metal 계산 1개 + 그리기 1개)") {
                    Button("스모크 시험 실행") { runSmoke() }.disabled(running)
                    Text(smokeText).font(.system(size: 12, design: .monospaced)).textSelection(.enabled)
                }
                #if !REFTEST_NO_USB
                Section("USB 통신") {
                    ForEach(usb) { t in
                        Button { runUSB(t) } label: { VStack(alignment: .leading) { Text(t.title); Text(t.detail).font(.caption).foregroundStyle(.secondary) } }.disabled(running)
                    }
                }
                #endif
                Section("Metal 그래픽") {
                    Button("Metal 기본 (ColorFill, 셰이더 그리기, RGBA16Float)") { runMetal() }.disabled(running)
                }
                #if !REFTEST_NO_STAGE2
                Section("Android GPU 실패 번들 (2단계)") {
                    Button("번들 ZIP 가져오기 (g7_aircap_*.zip)") { showPicker = true }.disabled(running)
                    if let imp = imported { Text("\(imp.sourceName): 번들 \(imp.bundles.count)개, segdump \(imp.segdumpCount)개").font(.caption) }
                    #if REFTEST_NO_STOCK
                    Button("Metal로 실행 (번들만; 고정 셰이더 목록은 이 패키지에 없음)") { runStage2() }.disabled(running)
                    #else
                    Button("Metal로 실행 (고정 셰이더 목록 + 번들)") { runStage2() }.disabled(running)
                    #endif
                    if let u = zipURL { ShareLink(item: u) { Label("결과 ZIP 내보내기", systemImage: "square.and.arrow.up.on.square") } }
                }
                #else
                Section("2단계") { Text("이 패키지에서는 2단계(번들 가져오기, 고정 셰이더 목록)를 뺐습니다: Swift Playgrounds 패키지에는 C 코드가 들어갈 수 없어 ZIP 읽기와 PNG 쓰기를 옮기지 않았습니다. 3단계만 실행하세요.").font(.caption) }
                #endif
                Section("Metal 3단계 (Apple GPU 참조값 수집)") {
                    Button("3단계 실행 (블렌드·샘플링·로드/스토어·커버리지·프레임버퍼 페치)") { runStage3() }.disabled(running)
                    Button("P2 크기 다른 view 단독 시험 (앱이 멈출 수 있음)") { runProbe() }.disabled(running)
                    if let u = zip3URL { ShareLink(item: u) { Label("3단계 결과 ZIP 내보내기", systemImage: "square.and.arrow.up.on.square") } }
                }
                Section("결과") {
                    Text(log).font(.system(size: 11, design: .monospaced)).textSelection(.enabled)
                    ShareLink(item: log) { Label("결과 텍스트 공유", systemImage: "square.and.arrow.up") }
                }
            }
            .navigationTitle("Henge Reference Test")
            #if !REFTEST_NO_STAGE2
            .fileImporter(isPresented: $showPicker, allowedContentTypes: [.zip, .data]) { res in importZip(res) }
            #endif
        }
    }

    func append(_ s: String) { DispatchQueue.main.async { log += s } }

    func runSmoke() {
        running = true; smokeText = "실행 중..."
        DispatchQueue.global(qos: .userInitiated).async {
            let r = SmokeTest.run()
            DispatchQueue.main.async { smokeText = r.text; running = false }
        }
    }

    #if !REFTEST_NO_USB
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

    #endif

    func runMetal() {
        running = true
        append("\n=== Metal 기본 · \(Date().formatted(date: .omitted, time: .standard))\n")
        DispatchQueue.global(qos: .userInitiated).async {
            let r = MetalCheck.run()
            append(r.text + (r.ok ? "Metal 기본: 모두 통과\n" : "Metal 기본: 실패 있음\n"))
            DispatchQueue.main.async { running = false }
        }
    }

    #if !REFTEST_NO_STAGE2
    func importZip(_ res: Result<URL, Error>) {
        switch res {
        case .failure(let e): append("\n가져오기 실패: \(e.localizedDescription)\n")
        case .success(let url):
            let access = url.startAccessingSecurityScopedResource(); defer { if access { url.stopAccessingSecurityScopedResource() } }
            do {
                let d = try Data(contentsOf: url, options: .mappedIfSafe)
                let imp = try FailureImport(zip: d, sourceName: url.lastPathComponent)
                imported = imp
                append("\n=== 가져오기 \(url.lastPathComponent): 번들 \(imp.bundles.count)개, segdump \(imp.segdumpCount)개\n")
                for b in imp.bundles { append("  \(b.dir)  vs_fn=\(b.vsFn) fs_fn=\(b.fsFn) result=\(b.result)\n") }
            } catch { append("\n가져오기 실패: \(error.localizedDescription)\n") }
        }
    }

    func runStage2() {
        running = true
        append("\n=== Metal 2단계 (고정 셰이더 + 번들) · \(Date().formatted(date: .omitted, time: .standard))\n")
        let imp = imported
        DispatchQueue.global(qos: .userInitiated).async {
            let o = RunSession.run(imp: imp)
            append(o.log)
            DispatchQueue.main.async { zipURL = o.zipURL; running = false }
        }
    }
    #endif

    func runProbe() {
        running = true
        append("\n=== P2 단독 시험 · \(Date().formatted(date: .omitted, time: .standard))\n")
        DispatchQueue.global(qos: .userInitiated).async {
            let r = S3Priority.probeDiffSizeViews()
            append(r)
            DispatchQueue.main.async { running = false }
        }
    }

    func runStage3() {
        running = true
        append("\n=== Metal 3단계 (참조 배치) · \(Date().formatted(date: .omitted, time: .standard))\n")
        DispatchQueue.global(qos: .userInitiated).async {
            let o = RunSession.runStage3()
            append(o.log)
            DispatchQueue.main.async { zip3URL = o.zipURL; running = false }
        }
    }
}
