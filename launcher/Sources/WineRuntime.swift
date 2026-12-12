// Wine is not part of the app: on first launch exactly this build is downloaded (or taken from a file the user
// already has), checked against its SHA-256 and unpacked into Application Support.
// The version is pinned because our patched wow64cpu.dll is built for it (see wine-patches).

import CryptoKit
import Foundation

enum WineRuntime {
    static let version = "11.21"
    static let sha256 = "9909b486657e10ab66c7279371ae1f990345b596b3b1b3a0cf21f28af24fa0ce"
    static let archiveName = "wine-devel-\(version)-macos-x64.tar.xz"
    static let url = URL(string: "https://github.com/Gcenx/macOS_Wine_builds/releases/download/\(version)/\(archiveName)")!
    static let pathInArchive = "Wine Devel.app/Contents/Resources/wine"
    /// .NET and Internet Explorer replacements, 430 MB. The launcher disables both (WINEDLLOVERRIDES).
    static let unneeded = ["share/wine/mono", "share/wine/gecko"]
    static let spaceNeeded: Int64 = 2_000_000_000   // archive + unpacked Wine + prefix, with a margin
}

/// Downloads, verifies and unpacks Wine. install() blocks, so call it off the main thread; cancel() is safe from any.
final class WineInstaller: NSObject, URLSessionDownloadDelegate {
    enum Stage { case downloading(received: Int64, total: Int64), verifying, unpacking(fraction: Double) }

    enum Failure: LocalizedError {
        case cancelled, http(Int), wrongChecksum, noSpace, unpack(String)
        var errorDescription: String? {
            switch self {
            case .cancelled: return "Cancelled."
            case .http(let code): return "The server answered with HTTP status \(code)."
            case .wrongChecksum: return "This is not the expected file, or it is damaged: \(WineRuntime.archiveName) (SHA-256 mismatch)."
            case .noSpace: return "Not enough free disk space: about 2 GB are needed."
            case .unpack(let details): return "Wine could not be unpacked. \(details)"
            }
        }
    }

    private let source: URL, sha256: String, target: URL
    private let onStage: (Stage) -> Void
    private let lock = NSLock()
    private var cancelled = false
    private var task: URLSessionDownloadTask?
    private var unpacker: Process?

    // written by the session's delegate queue, read after `finished` is signalled
    private let finished = DispatchSemaphore(value: 0)
    private var downloadError: Error?
    private var lastReport = Date.distantPast

    private var support: URL { target.deletingLastPathComponent() }
    private var archive: URL { support.appendingPathComponent(".wine-download.tar.xz") }
    private var resumeFile: URL { support.appendingPathComponent(".wine-download.resume") }

    init(target: URL, source: URL = WineRuntime.url, sha256: String = WineRuntime.sha256, onStage: @escaping (Stage) -> Void) {
        self.target = target
        self.source = source
        self.sha256 = sha256
        self.onStage = onStage
    }

    static func isInstalled(at target: URL) -> Bool {
        FileManager.default.isExecutableFile(atPath: target.appendingPathComponent("bin/wine").path)
    }

    func cancel() {
        lock.lock(); defer { lock.unlock() }
        cancelled = true
        // the resume data arrives in didCompleteWithError
        task?.cancel(byProducingResumeData: { _ in })
        if let p = unpacker, p.isRunning { p.terminate() }
    }

    /// `local`: an archive the user already has (it is only read). nil = download.
    func install(local: URL? = nil) throws {
        let fm = FileManager.default
        try fm.createDirectory(at: support, withIntermediateDirectories: true)
        let free = try support.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]).volumeAvailableCapacityForImportantUsage
        if let free, free > 0, free < WineRuntime.spaceNeeded { throw Failure.noSpace }

        if local == nil, !fm.fileExists(atPath: archive.path) { try download() }
        let file = local ?? archive
        onStage(.verifying)
        guard try checksum(of: file) == sha256 else {
            if local == nil { try? fm.removeItem(at: archive) }
            throw Failure.wrongChecksum
        }
        onStage(.unpacking(fraction: 0))
        try unpack(file)
        if fm.fileExists(atPath: archive.path) { try? fm.removeItem(at: archive) }
        try? fm.removeItem(at: resumeFile)
    }

    // MARK: download

    private func download() throws {
        let session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: nil)
        defer { session.finishTasksAndInvalidate() }
        downloadError = nil
        lock.lock()
        if cancelled { lock.unlock(); throw Failure.cancelled }
        let t: URLSessionDownloadTask
        if let data = try? Data(contentsOf: resumeFile) { t = session.downloadTask(withResumeData: data) }
        else { t = session.downloadTask(with: source) }
        try? FileManager.default.removeItem(at: resumeFile)
        task = t
        t.resume()
        lock.unlock()
        finished.wait()
        lock.lock(); task = nil; let wasCancelled = cancelled; lock.unlock()
        if wasCancelled { throw Failure.cancelled }
        if let e = downloadError { throw e }
    }

    func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didWriteData bytes: Int64,
                    totalBytesWritten received: Int64, totalBytesExpectedToWrite total: Int64) {
        guard Date().timeIntervalSince(lastReport) > 0.1 else { return }
        lastReport = Date()
        onStage(.downloading(received: received, total: total))
    }

    func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didFinishDownloadingTo location: URL) {
        let status = (downloadTask.response as? HTTPURLResponse)?.statusCode ?? 200
        guard (200..<300).contains(status) else { downloadError = Failure.http(status); return }
        do {
            try? FileManager.default.removeItem(at: archive)
            try FileManager.default.moveItem(at: location, to: archive)
        } catch { downloadError = error }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        if let error {
            if let data = (error as NSError).userInfo[NSURLSessionDownloadTaskResumeData] as? Data { try? data.write(to: resumeFile) }
            downloadError = error
        }
        finished.signal()
    }

    // MARK: verify and unpack

    private func checksum(of file: URL) throws -> String {
        let h = try FileHandle(forReadingFrom: file)
        defer { try? h.close() }
        var sha = SHA256()
        while try autoreleasepool(invoking: {
            let chunk = h.readData(ofLength: 4 << 20)
            if chunk.isEmpty { return false }
            try checkCancelled()
            sha.update(data: chunk)
            return true
        }) {}
        return sha.finalize().map { String(format: "%02x", $0) }.joined()
    }

    private func checkCancelled() throws {
        lock.lock(); defer { lock.unlock() }
        if cancelled { throw Failure.cancelled }
    }

    /// Wine appears at `target` only when complete.
    private func unpack(_ file: URL) throws {
        let fm = FileManager.default
        for old in (try? fm.contentsOfDirectory(atPath: support.path)) ?? [] where old.hasPrefix(".wine-unpack-") {
            try? fm.removeItem(at: support.appendingPathComponent(old))
        }
        let tmp = support.appendingPathComponent(".wine-unpack-" + UUID().uuidString)
        try fm.createDirectory(at: tmp, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: tmp) }

        let root = WineRuntime.pathInArchive
        try untar(file, ["-x", "-f", "-", "-C", tmp.path, "--strip-components", String(root.split(separator: "/").count)]
                  + WineRuntime.unneeded.flatMap { ["--exclude", "\(root)/\($0)"] } + [root])
        guard Self.isInstalled(at: tmp) else { throw Failure.unpack("bin/wine is missing.") }
        if fm.fileExists(atPath: target.path) { try fm.removeItem(at: target) }
        try fm.moveItem(at: tmp, to: target)
    }

    /// Runs bsdtar with the archive on its standard input: how much it has taken is the progress. It also means that
    /// bsdtar doesn't see, and so doesn't pass on, the quarantine mark of a file downloaded with a browser.
    private func untar(_ file: URL, _ args: [String]) throws {
        let input = try FileHandle(forReadingFrom: file)
        defer { try? input.close() }
        let size = max(1, try file.resourceValues(forKeys: [.fileSizeKey]).fileSize ?? 1)
        let p = Process(), stdin = Pipe(), err = Pipe()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/bsdtar")
        p.arguments = args
        p.environment = ["LC_ALL": "en_US.UTF-8", "PATH": "/usr/bin:/bin"]
        p.standardInput = stdin
        p.standardOutput = FileHandle.nullDevice
        p.standardError = err
        lock.lock()
        if cancelled { lock.unlock(); throw Failure.cancelled }
        do { try p.run() } catch { lock.unlock(); throw error }
        unpacker = p
        lock.unlock()

        // drained in parallel, or bsdtar could block on a full pipe
        var errors = Data()
        let drained = DispatchSemaphore(value: 0)
        DispatchQueue.global().async {
            errors = err.fileHandleForReading.readDataToEndOfFile()
            drained.signal()
        }
        let fd = stdin.fileHandleForWriting.fileDescriptor
        _ = fcntl(fd, F_SETNOSIGPIPE, 1)   // bsdtar may exit first (cancelled, damaged archive): an error, not a signal
        var done = 0, open = true
        while open {
            open = autoreleasepool {
                let chunk = input.readData(ofLength: 1 << 20)
                let ok = chunk.withUnsafeBytes { buf -> Bool in
                    var sent = 0
                    while sent < buf.count {
                        let n = write(fd, buf.baseAddress! + sent, buf.count - sent)
                        if n < 0 && errno == EINTR { continue }
                        if n <= 0 { return false }
                        sent += n
                    }
                    return true
                }
                done += chunk.count
                if !chunk.isEmpty { onStage(.unpacking(fraction: Double(done) / Double(size))) }
                return ok && !chunk.isEmpty
            }
        }
        try? stdin.fileHandleForWriting.close()
        drained.wait()
        p.waitUntilExit()
        lock.lock(); unpacker = nil; lock.unlock()
        try checkCancelled()
        guard p.terminationStatus == 0 else { throw Failure.unpack(String(decoding: errors.prefix(300), as: UTF8.self)) }
    }
}
