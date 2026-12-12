// Native open/save panels for SUCCESSOR.
// The wdapi shim inside the Wine process sends a JSON request (u32 length + JSON) to 127.0.0.1:47020;
// we show NSOpenPanel / NSSavePanel and answer with
//   u32 status (1 = chosen, 0 = cancelled), u32 filter index (1-based), u32 path length, path (UTF-8).

import AppKit
import Darwin

struct DialogRequest {
    var hide = false   // not a dialog: hide the SUCCESSOR application (Cmd+H)
    var save = false
    var pickFolders = false
    var title = ""
    var dir = ""
    var name = ""
    var defExt = ""
    var filters: [(desc: String, exts: [String])] = []   // exts empty = all files
    var filterIndex = 1

    init?(json: Data) {
        guard let o = (try? JSONSerialization.jsonObject(with: json)) as? [String: Any] else { return nil }
        hide = (o["kind"] as? String) == "hide"
        save = (o["kind"] as? String) == "save"
        pickFolders = o["pickFolders"] as? Bool ?? false
        title = o["title"] as? String ?? ""
        dir = o["dir"] as? String ?? ""
        name = o["name"] as? String ?? ""
        defExt = (o["defExt"] as? String ?? "").trimmingCharacters(in: CharacterSet(charactersIn: ". "))
        filterIndex = max(1, o["filterIndex"] as? Int ?? 1)
        for f in o["filters"] as? [[String]] ?? [] where f.count == 2 {
            // "*.bin;*.ROM" -> ["bin", "rom"]; "*.*" or "*" -> all files
            var exts: [String] = []
            var all = false
            for p in f[1].split(separator: ";").map({ $0.trimmingCharacters(in: .whitespaces) }) {
                if p == "*.*" || p == "*" { all = true; continue }
                if let dot = p.lastIndex(of: "."), p[p.index(after: dot)...].allSatisfy({ $0 != "*" && $0 != "?" }) {
                    exts.append(String(p[p.index(after: dot)...]).lowercased())
                }
            }
            filters.append((f[0], all ? [] : exts))
        }
    }
}

/// Keeps the filter popup and the panel in sync.
final class FilterController: NSObject, NSOpenSavePanelDelegate {
    let filters: [(desc: String, exts: [String])]
    weak var panel: NSSavePanel?
    let popup = NSPopUpButton(frame: .zero, pullsDown: false)
    let isSave: Bool

    init(filters: [(desc: String, exts: [String])], selected: Int, isSave: Bool) {
        self.filters = filters
        self.isSave = isSave
        super.init()
        popup.addItems(withTitles: filters.map { $0.desc })
        popup.selectItem(at: min(max(selected - 1, 0), max(filters.count - 1, 0)))
        popup.target = self
        popup.action = #selector(changed)
    }

    var current: [String] { filters.isEmpty ? [] : filters[popup.indexOfSelectedItem].exts }

    func accessoryView() -> NSView {
        let label = NSTextField(labelWithString: "Format:")
        popup.sizeToFit()
        let stack = NSStackView(views: [label, popup])
        stack.orientation = .horizontal
        stack.edgeInsets = NSEdgeInsets(top: 8, left: 12, bottom: 8, right: 12)
        stack.frame = NSRect(x: 0, y: 0, width: max(320, popup.frame.width + 120), height: 40)
        return stack
    }

    @objc func changed() {
        guard let panel else { return }
        if isSave, let first = current.first, !first.isEmpty {
            // swap the extension in the name field to the newly chosen format
            var name = panel.nameFieldStringValue
            if let dot = name.lastIndex(of: "."), dot != name.startIndex { name = String(name[..<dot]) }
            panel.nameFieldStringValue = name + "." + first
        }
        (panel as? NSOpenPanel)?.validateVisibleColumns()
    }

    // open panel: grey out files that don't match the chosen format
    func panel(_ sender: Any, shouldEnable url: URL) -> Bool {
        if isSave || current.isEmpty { return true }
        var isDir: ObjCBool = false
        if FileManager.default.fileExists(atPath: url.path, isDirectory: &isDir), isDir.boolValue { return true }
        return current.contains(url.pathExtension.lowercased())
    }
}

final class DialogServer {
    static let port: UInt16 = 47020
    private let activateSuccessor: () -> Void
    private let hideSuccessor: () -> Void

    init(activateSuccessor: @escaping () -> Void, hideSuccessor: @escaping () -> Void) {
        self.activateSuccessor = activateSuccessor
        self.hideSuccessor = hideSuccessor
    }

    func start() {
        let t = Thread { [weak self] in self?.serve() }
        t.name = "dialog-server"
        t.start()
    }

    private func serve() {
        let srv = socket(AF_INET, SOCK_STREAM, 0)
        var one: Int32 = 1
        setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, socklen_t(MemoryLayout<Int32>.size))
        var addr = sockaddr_in()
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = Self.port.bigEndian
        addr.sin_addr.s_addr = inet_addr("127.0.0.1")   // local only
        let ok = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                bind(srv, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) == 0
            }
        }
        guard ok, listen(srv, 4) == 0 else {
            NSLog("dialog server: cannot listen on 127.0.0.1:\(Self.port)")
            return
        }
        while true {
            let fd = accept(srv, nil, nil)
            if fd < 0 { continue }
            handle(fd)   // one dialog at a time, like a modal dialog
            close(fd)
        }
    }

    private func readAll(_ fd: Int32, _ n: Int) -> Data? {
        var d = Data(count: n), got = 0
        while got < n {
            let r = d.withUnsafeMutableBytes { recv(fd, $0.baseAddress! + got, n - got, 0) }
            if r <= 0 { return nil }
            got += r
        }
        return d
    }

    private func handle(_ fd: Int32) {
        guard let lenData = readAll(fd, 4) else { return }
        let len = Int(lenData.withUnsafeBytes { $0.load(as: UInt32.self) })
        guard len > 0, len < 1 << 20, let body = readAll(fd, len), let req = DialogRequest(json: body) else { return }

        if req.hide { DispatchQueue.main.async { self.hideSuccessor() }; return }

        var result: (path: String?, filter: Int) = (nil, 0)
        DispatchQueue.main.sync { result = self.present(req) }

        let path = Array((result.path ?? "").utf8)
        var resp = Data()
        for v in [UInt32(result.path == nil ? 0 : 1), UInt32(result.filter), UInt32(path.count)] {
            withUnsafeBytes(of: v.littleEndian) { resp.append(contentsOf: $0) }
        }
        resp.append(contentsOf: path)
        _ = resp.withUnsafeBytes { send(fd, $0.baseAddress!, resp.count, 0) }
    }

    private func present(_ req: DialogRequest) -> (path: String?, filter: Int) {
        let panel: NSSavePanel = req.save ? NSSavePanel() : NSOpenPanel()
        if let open = panel as? NSOpenPanel {
            open.canChooseFiles = !req.pickFolders
            open.canChooseDirectories = req.pickFolders
            open.allowsMultipleSelection = false
        }
        panel.canCreateDirectories = true
        panel.showsHiddenFiles = false
        if !req.title.isEmpty { panel.message = req.title; panel.title = req.title }
        if !req.dir.isEmpty, FileManager.default.fileExists(atPath: req.dir) {
            panel.directoryURL = URL(fileURLWithPath: req.dir, isDirectory: true)
        }

        let controller = FilterController(filters: req.filters, selected: req.filterIndex, isSave: req.save)
        controller.panel = panel
        panel.delegate = controller
        if req.filters.count > 1 {
            panel.accessoryView = controller.accessoryView()
            (panel as? NSOpenPanel)?.isAccessoryViewDisclosed = true
        }
        if req.save {
            var name = req.name
            let ext = controller.current.first ?? req.defExt
            if !name.isEmpty, !ext.isEmpty, !name.contains(".") { name += "." + ext }
            panel.nameFieldStringValue = name
            panel.isExtensionHidden = false
        }

        NSApp.activate(ignoringOtherApps: true)
        let response = panel.runModal()
        defer { DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) { self.activateSuccessor() } }
        guard response == .OK, var url = panel.url else { return (nil, 0) }

        if req.save, url.pathExtension.isEmpty {
            let ext = controller.current.first ?? req.defExt
            if !ext.isEmpty { url.appendPathExtension(ext) }
        }
        let filter = req.filters.isEmpty ? 0 : controller.popup.indexOfSelectedItem + 1
        return (url.path, filter)
    }
}
