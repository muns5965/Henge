#if !REFTEST_NO_STAGE2
import Foundation

/// Thin Swift face of Core/rt_bundle.c: all parsing (ZIP, state text, blob kinds) is in C and host-tested; nothing here interprets bytes.
final class FailureImport {
    struct Bundle { let index: Int; let dir: String; let vsFn: String; let fsFn: String; let result: String }
    private let h: OpaquePointer
    let sourceName: String
    let summaryJSON: String
    let bundles: [Bundle]
    let segdumpCount: Int

    init(zip: Data, sourceName: String) throws {
        self.sourceName = sourceName
        var err = [CChar](repeating: 0, count: 256)
        let handle: OpaquePointer? = zip.withUnsafeBytes { raw in
            rt_import_open(raw.bindMemory(to: UInt8.self).baseAddress, raw.count, &err, err.count)
        }
        guard let handle else { throw NSError(domain: "FailureImport", code: 1, userInfo: [NSLocalizedDescriptionKey: String(cString: err)]) }
        h = handle
        var list: [Bundle] = []
        for i in 0..<Int(rt_import_bundle_count(handle)) {
            func f(_ k: String) -> String { String(cString: rt_import_bundle_field(handle, Int32(i), k)) }
            list.append(Bundle(index: i, dir: String(cString: rt_import_bundle_dir(handle, Int32(i))), vsFn: f("vs_fn"), fsFn: f("fs_fn"), result: f("result")))
        }
        bundles = list
        segdumpCount = Int(rt_import_segdump_count(handle))
        if let js = rt_import_summary_json(handle) { summaryJSON = String(cString: js); free(js) } else { summaryJSON = "{}" }
    }
    deinit { rt_import_close(h) }

    func kind(_ b: Int, _ part: rt_part) -> rt_blob_kind { rt_import_part_kind(h, Int32(b), part) }
    func kindName(_ k: rt_blob_kind) -> String { String(cString: rt_blob_kind_name(k)) }

    /// The part's bytes (CRC-checked by the C reader), or nil + a reason.
    func part(_ b: Int, _ part: rt_part) -> (data: Data?, error: String) {
        var p: UnsafeMutablePointer<UInt8>? = nil; var n = 0
        var err = [CChar](repeating: 0, count: 256)
        let rc = rt_import_part(h, Int32(b), part, &p, &n, &err, err.count)
        if rc == 0, let p { let d = Data(bytes: p, count: n); free(p); return (d, "") }
        return (nil, rc == -1 ? "not in the ZIP" : String(cString: err))
    }
}

/// PNG / ZIP writers of Core/rt_bundle.c.
enum Out {
    static func png(_ rgba: [UInt8], w: Int, h: Int, bgra: Bool) -> Data? {
        var out: UnsafeMutablePointer<UInt8>? = nil; var n = 0
        let rc = rgba.withUnsafeBufferPointer { rt_png_encode($0.baseAddress, UInt32(w), UInt32(h), w * 4, bgra ? 1 : 0, &out, &n) }
        guard rc == 0, let out else { return nil }
        defer { free(out) }
        return Data(bytes: out, count: n)
    }
    static func stats(_ px: [UInt8], w: Int, h: Int) -> [String: Any] {
        var s = rt_pixel_stats_t()
        px.withUnsafeBufferPointer { rt_pixel_stats($0.baseAddress, UInt32(w), UInt32(h), w * 4, 4, &s) }
        return ["nonzero_px": s.nonzero_px, "fnv1a": String(format: "%016llx", s.fnv1a),
                "first": [s.first.0, s.first.1, s.first.2, s.first.3], "center": [s.center.0, s.center.1, s.center.2, s.center.3]]
    }
    /// files: relative name -> bytes. Names are restricted by the C writer (a-z A-Z 0-9 . _ - /); returns the names it refused.
    static func zip(_ files: [(String, Data)]) -> (data: Data?, refused: [String]) {
        guard let w = rt_zipw_new() else { return (nil, []) }
        var refused: [String] = []
        for (name, d) in files {
            let rc: Int32 = d.withUnsafeBytes { rt_zipw_add(w, name, $0.baseAddress ?? UnsafeRawPointer(bitPattern: 1), d.count) }
            if rc != 0 { refused.append(name) }
        }
        var out: UnsafeMutablePointer<UInt8>? = nil; var n = 0
        guard rt_zipw_finish(w, &out, &n) == 0, let out else { return (nil, refused) }
        defer { free(out) }
        return (Data(bytes: out, count: n), refused)
    }
}
#endif
