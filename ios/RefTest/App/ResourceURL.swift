import Foundation

/// Where the .metal.txt shader sources are looked up. In the IPA (Xcode project) they are in the main bundle. In the Swift Playgrounds package (REFTEST_SWIFTPM, assembled by
/// tools/make-reftest-swiftpm.sh) resources declared in Package.swift live in Bundle.module; the main bundle is tried as a fallback because which one holds them in the
/// Swift Playgrounds app build is not verified.
enum RTRes {
    static func url(forResource name: String, withExtension ext: String) -> URL? {
        #if REFTEST_SWIFTPM
        if let u = Bundle.module.url(forResource: name, withExtension: ext) { return u }
        #endif
        return Bundle.main.url(forResource: name, withExtension: ext)
    }
}
