import Foundation
import Metal
import UIKit

/// Ties import, Metal runs and the results ZIP together. All byte parsing and ZIP/PNG writing is in Core/rt_bundle.c.
enum RunSession {
    struct Outcome { var log: String; var zipURL: URL? }

    #if !REFTEST_NO_STAGE2
    static func json(_ o: Any) -> Data { (try? JSONSerialization.data(withJSONObject: o, options: [.prettyPrinted, .sortedKeys])) ?? Data("{}".utf8) }

    /// imp == nil: only the stock catalog is run.
    static func run(imp: FailureImport?) -> Outcome {
        var log = ""; var files: [RunFile] = []
        var summary: [String: Any] = ["tool": "Henge Reference Test stage 2", "started": ISO8601DateFormatter().string(from: Date())]
        if let d = MTLCreateSystemDefaultDevice() { summary["device"] = ["name": d.name, "apple7": d.supportsFamily(.apple7), "unified_memory": d.hasUnifiedMemory, "os": UIDevice.current.systemVersion, "model": UIDevice.current.model] }
        let cat = StockRun.runCatalog(); files += cat.files; summary["stock_catalog"] = cat.summary
        for r in cat.summary { log += "stock \(r["key"] ?? "?"): \(r["status"] ?? "?") matches_expected=\(r["matches_expected"] ?? "-") \(r["error"] ?? "")\n" }
        if let imp {
            summary["import"] = ["source": imp.sourceName, "bundles": imp.bundles.count, "segdump_files": imp.segdumpCount]
            files.append(RunFile(name: "import.json", data: Data(imp.summaryJSON.utf8)))
            var rows: [[String: Any]] = []
            for b in imp.bundles {
                let r = StockRun.runBundle(imp, b); rows.append(r.summary); files += r.files
                log += "bundle \(b.dir): \(r.summary["status"] ?? "?") \((r.summary["reason"] as? String) ?? (r.summary["error"] as? String) ?? "")\n"
            }
            summary["bundles"] = rows
            if imp.bundles.isEmpty { log += "import: no pipefail_* bundle found in \(imp.sourceName)\n" }
        }
        files.insert(RunFile(name: "summary.json", data: json(summary)), at: 0)
        let z = Out.zip(files.map { ($0.name, $0.data) })
        if !z.refused.isEmpty { log += "ZIP: refused names \(z.refused)\n" }
        guard let data = z.data else { return Outcome(log: log + "ZIP: could not be built\n", zipURL: nil) }
        let name = "henge-reftest-\(Int(Date().timeIntervalSince1970)).zip"
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(name)
        do { try data.write(to: url, options: .atomic) } catch { return Outcome(log: log + "ZIP write failed: \(error)\n", zipURL: nil) }
        return Outcome(log: log + "results: \(name) (\(data.count) bytes, \(files.count) files)\n", zipURL: url)
    }

    #endif

    /// Stage 3 (Stage3/*.swift): the Apple-GPU reference batch. Results ZIP: stage3/manifest.json, capability.json, hashes.txt, summary.txt and one raw .bin per case.
    static func runStage3() -> Outcome {
        let r = S3Harness.runAll()
        var log = r.log
        if r.files.isEmpty { return Outcome(log: log, zipURL: nil) }
        let z = S3Zip.make(r.files)
        if !z.refused.isEmpty { log += "ZIP: refused names \(z.refused)\n" }
        guard let data = z.data else { return Outcome(log: log + "ZIP: could not be built\n", zipURL: nil) }
        let name = "henge-reftest3-\(Int(Date().timeIntervalSince1970)).zip"
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(name)
        do { try data.write(to: url, options: .atomic) } catch { return Outcome(log: log + "ZIP write failed: \(error)\n", zipURL: nil) }
        if let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first { try? data.write(to: docs.appendingPathComponent(name), options: .atomic) }   // also visible in the Files app
        #if REFTEST_SWIFTPM
        let warn = data.count > 3_000_000 ? " WARNING: over 3 MB" : ""   // the package writes stored (uncompressed) ZIP entries
        #else
        let warn = data.count > 300_000 ? " WARNING: over 300 KB" : ""
        #endif
        return Outcome(log: log + "results: \(name) (\(data.count) bytes, \(r.files.count) files)\(warn)\n", zipURL: url)
    }
}
