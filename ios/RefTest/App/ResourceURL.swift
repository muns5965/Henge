import Foundation

/// Where the .metal.txt shader sources are looked up. In the IPA (Xcode project) they are in the main bundle. In the Swift Playgrounds package (assembled by
/// tools/make-reftest-swiftpm.sh) the resources may be in the main bundle or in a nested resource bundle, depending on how the app is built; Bundle.module is
/// deliberately not used (it does not exist in every build of the package). The main bundle is searched first, then every other loaded bundle, then any
/// *.bundle directory inside the main bundle.
enum RTRes {
    static func url(forResource name: String, withExtension ext: String) -> URL? {
        if let u = Bundle.main.url(forResource: name, withExtension: ext) { return u }
        for b in Bundle.allBundles + Bundle.allFrameworks {
            if let u = b.url(forResource: name, withExtension: ext) { return u }
        }
        if let dir = Bundle.main.resourceURL,
           let items = try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: nil) {
            for it in items where it.pathExtension == "bundle" {
                if let b = Bundle(url: it), let u = b.url(forResource: name, withExtension: ext) { return u }
            }
        }
        return nil
    }
}
