// Finding the user's SUCCESSOR (the distribution archive, its unpacked folder or an existing installation) and
// importing it into the launcher's working folder. SUCCESSOR itself is never part of the app bundle.

import Foundation

enum SuccessorFolder {
    static let exeName = "SUCCESSOR.exe"

    enum ImportError: LocalizedError {
        case overlapsWorkingFolder
        case exeNotFound
        case cannotUnpack(String)
        var errorDescription: String? {
            switch self {
            case .overlapsWorkingFolder:
                return "This folder is, contains, or is inside the app's own working folder."
            case .exeNotFound:
                return "There is no SUCCESSOR.exe here, or there are several copies. Choose the archive or the folder that contains exactly one SUCCESSOR.exe."
            case .cannotUnpack(let details):
                return "The archive could not be unpacked. It may be damaged or password-protected, or this macOS version may not support its format. Unpack it yourself and choose the resulting folder.\n\n\(details)"
            }
        }
    }

    static let archiveExtensions = ["rar", "zip", "7z"]

    /// Imports whatever the user chose: the distribution archive or a folder.
    static func importAny(from chosen: URL, to dst: URL) throws {
        var isDir: ObjCBool = false
        if FileManager.default.fileExists(atPath: chosen.path, isDirectory: &isDir), isDir.boolValue {
            guard let src = locate(in: chosen) else { throw ImportError.exeNotFound }
            try importCopy(from: src, to: dst)
            return
        }
        let tmp = FileManager.default.temporaryDirectory.appendingPathComponent("successor-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: tmp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tmp) }
        try unpack(chosen, into: tmp)
        guard let src = locate(in: tmp) else { throw ImportError.exeNotFound }
        try importCopy(from: src, to: dst)
    }

    /// macOS's own bsdtar reads RAR, ZIP and 7z; without -P it refuses paths that lead outside `dir`.
    private static func unpack(_ archive: URL, into dir: URL) throws {
        let p = Process(), err = Pipe()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/bsdtar")
        p.arguments = ["-x", "-f", archive.path, "-C", dir.path]
        // apps started from Finder have no locale, and the archive has non-ASCII file names
        p.environment = ["LC_ALL": "en_US.UTF-8", "PATH": "/usr/bin:/bin"]
        p.standardInput = FileHandle.nullDevice
        p.standardOutput = FileHandle.nullDevice
        p.standardError = err
        try p.run()
        let text = String(decoding: err.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
        p.waitUntilExit()
        guard p.terminationStatus == 0 else { throw ImportError.cannotUnpack(String(text.prefix(300))) }
    }

    /// The folder that holds SUCCESSOR.exe: `root` itself or, if an archive was unpacked into an extra
    /// folder or a parent was chosen, the only match up to two levels below. nil if none or ambiguous.
    static func locate(in root: URL) -> URL? {
        var level = [root]
        for _ in 0...2 {
            let hits = level.filter(hasExe)
            if !hits.isEmpty { return hits.count == 1 ? hits[0] : nil }
            level = level.flatMap(subfolders)
        }
        return nil
    }

    /// Copies `src` to `dst`. The copy appears at `dst` only when complete, and a folder already at `dst`
    /// (it may hold dumps) is moved aside, not deleted. `src` is only read.
    static func importCopy(from src: URL, to dst: URL) throws {
        let fm = FileManager.default
        let parent = dst.deletingLastPathComponent()
        try fm.createDirectory(at: parent, withIntermediateDirectories: true)
        let s = canonical(src), p = canonical(parent)
        guard !(s + "/").hasPrefix(p + "/"), !(p + "/").hasPrefix(s + "/") else { throw ImportError.overlapsWorkingFolder }

        let tmp = parent.appendingPathComponent(".import-" + UUID().uuidString)
        do {
            try fm.copyItem(at: src, to: tmp)
            if fm.fileExists(atPath: dst.path) {
                let f = DateFormatter()
                f.locale = Locale(identifier: "en_US_POSIX")
                f.dateFormat = "yyyy-MM-dd HH-mm-ss"
                try fm.moveItem(at: dst, to: parent.appendingPathComponent("\(dst.lastPathComponent) (old \(f.string(from: Date())))"))
            }
            try fm.moveItem(at: tmp, to: dst)
        } catch {
            try? fm.removeItem(at: tmp)
            throw error
        }
    }

    private static func hasExe(_ dir: URL) -> Bool {
        var isDir: ObjCBool = false
        return FileManager.default.fileExists(atPath: dir.appendingPathComponent(exeName).path, isDirectory: &isDir) && !isDir.boolValue
    }

    private static func subfolders(_ dir: URL) -> [URL] {
        let items = (try? FileManager.default.contentsOfDirectory(at: dir, includingPropertiesForKeys: [.isDirectoryKey],
                                                                  options: [.skipsHiddenFiles, .skipsPackageDescendants])) ?? []
        return items.filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true && $0.pathExtension != "app" }
    }

    private static func canonical(_ url: URL) -> String {
        let u = url.resolvingSymlinksInPath()
        return ((try? u.resourceValues(forKeys: [.canonicalPathKey]))?.canonicalPath ?? u.path).lowercased()
    }
}
