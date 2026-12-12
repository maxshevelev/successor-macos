// Downloads the SUCCESSOR distribution from its developer's website. There is no checksum to compare with: the developer
// replaces the file with each new version. HTTPS is required, also after a redirect (App Transport Security).

import Foundation

final class SuccessorDownload: NSObject, URLSessionDownloadDelegate {
    static let url = URL(string: "https://www.vssh.store/VERTYANOV_JIG/OTHER/SUCCESSOR.rar")!

    enum Failure: LocalizedError {
        case http(Int)
        var errorDescription: String? {
            switch self { case .http(let code): return "The server answered with HTTP status \(code)." }
        }
    }

    private let source: URL
    private let onProgress: (_ received: Int64, _ total: Int64) -> Void
    private let onEnd: (Result<URL, Error>) -> Void
    private var task: URLSessionDownloadTask?
    private var result: Result<URL, Error>?

    /// Both are called on the main thread. The file handed to `onEnd` belongs to the caller, who deletes it.
    init(source: URL = SuccessorDownload.url, onProgress: @escaping (Int64, Int64) -> Void, onEnd: @escaping (Result<URL, Error>) -> Void) {
        self.source = source
        self.onProgress = onProgress
        self.onEnd = onEnd
    }

    func start() {
        let session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: .main)
        task = session.downloadTask(with: source)
        task?.resume()
        session.finishTasksAndInvalidate()
    }

    /// Ends with URLError.cancelled.
    func cancel() { task?.cancel() }

    func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didWriteData bytes: Int64,
                    totalBytesWritten received: Int64, totalBytesExpectedToWrite total: Int64) {
        onProgress(received, total)
    }

    func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didFinishDownloadingTo location: URL) {
        let status = (downloadTask.response as? HTTPURLResponse)?.statusCode ?? 200
        guard (200..<300).contains(status) else { result = .failure(Failure.http(status)); return }
        let file = FileManager.default.temporaryDirectory.appendingPathComponent("successor-" + UUID().uuidString + ".rar")
        result = Result { try FileManager.default.moveItem(at: location, to: file); return file }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        if let error { onEnd(.failure(error)) } else { onEnd(result ?? .failure(URLError(.unknown))) }
    }
}
