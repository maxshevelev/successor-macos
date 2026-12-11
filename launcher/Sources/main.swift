// SUCCESSOR Launcher: runs the unmodified SUCCESSOR.exe under the bundled (patched) Wine,
// with the libusb-backed wdapi1400_32.dll shim and the successor-usbd USB helper.
// Lives in the menu bar; quits when SUCCESSOR exits.

import AppKit
import CoreGraphics

// MARK: - Paths

enum Paths {
    static let fm = FileManager.default
    static let resources = Bundle.main.resourceURL!
    static let wineRoot = resources.appendingPathComponent("wine")
    static let wine = wineRoot.appendingPathComponent("bin/wine")
    static let wineserver = wineRoot.appendingPathComponent("bin/wineserver")
    static let patchedWow64cpu = resources.appendingPathComponent("payload/wow64cpu.dll")
    static let shimDLL = resources.appendingPathComponent("payload/wdapi1400_32.dll")
    static let helper = Bundle.main.url(forAuxiliaryExecutable: "successor-usbd")!

    static let support = fm.homeDirectoryForCurrentUser
        .appendingPathComponent("Library/Application Support/SUCCESSOR Launcher")
    static let appDir = support.appendingPathComponent("SUCCESSOR")
    static let prefix = support.appendingPathComponent("prefix")
    static let logs = fm.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs/SUCCESSOR Launcher")

    static var exe: URL { appDir.appendingPathComponent("SUCCESSOR.exe") }
    static var prefixWow64cpu: URL { prefix.appendingPathComponent("drive_c/windows/system32/wow64cpu.dll") }
}

// MARK: - Small helpers

func sameContents(_ a: URL, _ b: URL) -> Bool {
    guard let da = try? Data(contentsOf: a), let db = try? Data(contentsOf: b) else { return false }
    return da == db
}

/// Copies `src` over `dst`, keeping the first replaced original as `dst + backupSuffix`.
func install(_ src: URL, over dst: URL, backupSuffix: String) throws {
    let fm = Paths.fm
    if fm.fileExists(atPath: dst.path) {
        if sameContents(src, dst) { return }
        let backup = URL(fileURLWithPath: dst.path + backupSuffix)
        if !fm.fileExists(atPath: backup.path) { try fm.copyItem(at: dst, to: backup) }
        try fm.removeItem(at: dst)
    }
    try fm.copyItem(at: src, to: dst)
}

/// `forApp`: environment for running SUCCESSOR itself. It forces the patched wow64cpu.dll from the
/// prefix ("n" = native) over Wine's own builtin copy, which crashes under Rosetta (see wine-patches).
/// wineboot must run without that override.
func wineEnvironment(forApp: Bool = false) -> [String: String] {
    var env = ProcessInfo.processInfo.environment
    env["WINEPREFIX"] = Paths.prefix.path
    env["WINEARCH"] = "win64"
    env["WINEDEBUG"] = "err+all,fixme-all"
    env["WINEDLLOVERRIDES"] = "mscoree,mshtml=" + (forApp ? ";wow64cpu=n" : "")   // no Mono/Gecko prompts
    return env
}

@discardableResult
func runAndWait(_ exe: URL, _ args: [String], env: [String: String]? = nil, cwd: URL? = nil, log: URL? = nil) -> Int32 {
    let p = Process()
    p.executableURL = exe
    p.arguments = args
    if let env { p.environment = env }
    if let cwd { p.currentDirectoryURL = cwd }
    if let log, let h = try? FileHandle(forWritingTo: log) {
        h.seekToEndOfFile()
        p.standardOutput = h
        p.standardError = h
    } else {
        p.standardOutput = FileHandle.nullDevice
        p.standardError = FileHandle.nullDevice
    }
    do { try p.run() } catch { return -1 }
    p.waitUntilExit()
    return p.terminationStatus
}

func freshLog(_ name: String) -> URL {
    try? Paths.fm.createDirectory(at: Paths.logs, withIntermediateDirectories: true)
    let url = Paths.logs.appendingPathComponent(name)
    Paths.fm.createFile(atPath: url.path, contents: nil)
    return url
}

// MARK: - App

final class AppDelegate: NSObject, NSApplicationDelegate {
    private var statusItem: NSStatusItem!
    private let statusLine = NSMenuItem(title: "Starting…", action: nil, keyEquivalent: "")
    private var helper: Process?
    private var dialogs: DialogServer?
    private var wineProc: Process?
    private var progressWindow: NSWindow?
    private var quitting = false
    private var icons: SuccessorIcons.Set?

    func applicationDidFinishLaunching(_ note: Notification) {
        setUpStatusItem()
        DispatchQueue.main.async { self.start() }
    }

    func applicationWillTerminate(_ note: Notification) {
        helper?.terminate()
    }

    // MARK: menu bar

    private func setUpStatusItem() {
        statusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        setConnected(false)
        let menu = NSMenu()
        statusLine.isEnabled = false
        menu.addItem(statusLine)
        menu.addItem(.separator())
        menu.addItem(withTitle: "Show SUCCESSOR Window", action: #selector(showWindow), keyEquivalent: "s").target = self
        menu.addItem(withTitle: "Open SUCCESSOR Folder", action: #selector(openAppFolder), keyEquivalent: "o").target = self
        menu.addItem(withTitle: "Open Logs", action: #selector(openLogs), keyEquivalent: "l").target = self
        menu.addItem(.separator())
        menu.addItem(withTitle: "Quit", action: #selector(quitClicked), keyEquivalent: "q").target = self
        statusItem.menu = menu
    }

    private func setConnected(_ on: Bool) {
        // SUCCESSOR's own icon: yellow when the programmer is connected, grey when not
        let img = (on ? icons?.statusOn : icons?.statusOff)
            ?? NSImage(systemSymbolName: on ? "memorychip.fill" : "memorychip", accessibilityDescription: "SUCCESSOR")
        img?.size = NSSize(width: 18, height: 18)
        statusItem.button?.image = img
        statusItem.button?.toolTip = on ? "SUCCESSOR: programmer connected" : "SUCCESSOR: programmer not connected"
        statusLine.title = on ? "Programmer connected" : "Programmer not connected"
    }

    @objc private func openAppFolder() { NSWorkspace.shared.open(Paths.appDir) }
    @objc private func openLogs() {
        try? Paths.fm.createDirectory(at: Paths.logs, withIntermediateDirectories: true)
        NSWorkspace.shared.open(Paths.logs)
    }

    @objc private func showWindow() { _ = activateSuccessorWindow() }

    @objc private func quitClicked() {
        guard let w = wineProc, w.isRunning else { NSApp.terminate(nil); return }
        let a = NSAlert()
        a.messageText = "Quit SUCCESSOR?"
        a.informativeText = "If the programmer is reading or writing a chip right now, the operation will be interrupted. Closing the SUCCESSOR window is usually the better way."
        a.addButton(withTitle: "Quit")
        a.addButton(withTitle: "Cancel")
        NSApp.activate(ignoringOtherApps: true)
        guard a.runModal() == .alertFirstButtonReturn else { return }
        quitting = true
        DispatchQueue.global().async {
            runAndWait(Paths.wineserver, ["-k"], env: wineEnvironment())
        }
    }

    // MARK: startup sequence

    private func start() {
        guard ensureRosetta() else { NSApp.terminate(nil); return }
        guard ensureAppFolder() else { NSApp.terminate(nil); return }
        loadIcons()

        let firstRun = !Paths.fm.fileExists(atPath: Paths.prefix.appendingPathComponent("system.reg").path)
        if firstRun { showProgress("First launch: preparing the Windows environment.\nThis takes about a minute.") }

        DispatchQueue.global(qos: .userInitiated).async {
            let error = self.prepare(firstRun: firstRun)
            DispatchQueue.main.async {
                self.hideProgress()
                if let error {
                    self.fail(error)
                    return
                }
                self.startHelper()
                self.dialogs = DialogServer { [weak self] in self?.activateSuccessorWindow() }
                self.dialogs?.start()
                self.startSuccessor()
            }
        }
    }

    private func ensureRosetta() -> Bool {
        #if arch(arm64)
        if runAndWait(URL(fileURLWithPath: "/usr/bin/arch"), ["-x86_64", "/usr/bin/true"]) == 0 { return true }
        let a = NSAlert()
        a.messageText = "Rosetta 2 Required"
        a.informativeText = "SUCCESSOR runs through Wine, which needs Rosetta 2 on Apple Silicon. Install it now? macOS will ask for an administrator password."
        a.addButton(withTitle: "Install")
        a.addButton(withTitle: "Cancel")
        NSApp.activate(ignoringOtherApps: true)
        guard a.runModal() == .alertFirstButtonReturn else { return false }
        let script = "do shell script \"/usr/sbin/softwareupdate --install-rosetta --agree-to-license\" with administrator privileges"
        var err: NSDictionary?
        NSAppleScript(source: script)?.executeAndReturnError(&err)
        if runAndWait(URL(fileURLWithPath: "/usr/bin/arch"), ["-x86_64", "/usr/bin/true"]) == 0 { return true }
        fail("Rosetta 2 is not installed.")
        return false
        #else
        return true
        #endif
    }

    /// Makes sure Application Support holds a SUCCESSOR folder. On first run it asks where SUCCESSOR is
    /// installed and copies that folder (the original stays untouched; SUCCESSOR updates itself in the copy).
    private func ensureAppFolder() -> Bool {
        if Paths.fm.fileExists(atPath: Paths.exe.path) { return true }
        NSApp.activate(ignoringOtherApps: true)
        let panel = NSOpenPanel()
        panel.title = "SUCCESSOR Launcher: first launch"
        panel.message = "Choose the folder where SUCCESSOR is installed (the one with SUCCESSOR.exe). A working copy is kept in Application Support; the original stays untouched."
        panel.prompt = "Choose"
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = false
        let desktop = Paths.fm.homeDirectoryForCurrentUser.appendingPathComponent("Desktop/SUCCESSOR")
        if Paths.fm.fileExists(atPath: desktop.path) { panel.directoryURL = desktop }
        while true {
            guard panel.runModal() == .OK, let src = panel.url else { return false }
            guard Paths.fm.fileExists(atPath: src.appendingPathComponent("SUCCESSOR.exe").path) else {
                let a = NSAlert()
                a.messageText = "This folder has no SUCCESSOR.exe"
                a.informativeText = "Choose the SUCCESSOR folder copied from a Windows installation (it contains SUCCESSOR.exe and wdapi1400_32.dll)."
                a.runModal()
                continue
            }
            do {
                try Paths.fm.createDirectory(at: Paths.support, withIntermediateDirectories: true)
                if Paths.fm.fileExists(atPath: Paths.appDir.path) { try Paths.fm.removeItem(at: Paths.appDir) }
                try Paths.fm.copyItem(at: src, to: Paths.appDir)
                UserDefaults.standard.set(src.path, forKey: "SourceFolder")
                return true
            } catch {
                fail("Could not copy the folder: \(error.localizedDescription)")
                return false
            }
        }
    }

    /// App and menu-bar icons come from SUCCESSOR.exe itself; the SF Symbol stays if that fails.
    private func loadIcons() {
        guard let set = SuccessorIcons.load(exe: Paths.exe) else { return }
        icons = set
        NSApp.applicationIconImage = set.app
        setConnected(false)
        // give the bundle the same icon in Finder (once; fails harmlessly if the app is read-only)
        let key = "BundleIconSet:" + Bundle.main.bundlePath
        if !UserDefaults.standard.bool(forKey: key),
           NSWorkspace.shared.setIcon(set.app, forFile: Bundle.main.bundlePath, options: []) {
            UserDefaults.standard.set(true, forKey: key)
        }
    }

    /// Prefix creation (first run) and re-applying our two patched files. Returns an error text or nil.
    private func prepare(firstRun: Bool) -> String? {
        let log = freshLog("setup.log")
        if firstRun {
            try? Paths.fm.createDirectory(at: Paths.support, withIntermediateDirectories: true)
            let rc = runAndWait(Paths.wine.deletingLastPathComponent().appendingPathComponent("wineboot"),
                                ["--init"], env: wineEnvironment(), log: log)
            runAndWait(Paths.wineserver, ["-w"], env: wineEnvironment())
            if rc != 0 || !Paths.fm.fileExists(atPath: Paths.prefix.appendingPathComponent("system.reg").path) {
                return "Could not create the Windows environment (wineboot exit code \(rc)). See setup.log for details."
            }
        }
        do {
            // Wine loads wow64cpu from the prefix: keep our Rosetta-safe build there.
            try Paths.fm.createDirectory(at: Paths.prefixWow64cpu.deletingLastPathComponent(), withIntermediateDirectories: true)
            try install(Paths.patchedWow64cpu, over: Paths.prefixWow64cpu, backupSuffix: ".orig")
            // SUCCESSOR's updater only replaces the exe and .txt files, but re-check anyway.
            try install(Paths.shimDLL, over: Paths.appDir.appendingPathComponent("wdapi1400_32.dll"), backupSuffix: ".jungo")
        } catch {
            return "Could not install components: \(error.localizedDescription)"
        }
        return nil
    }

    // MARK: processes

    private func startHelper() {
        // a helper left over from a crashed session would hold the port and the device
        runAndWait(URL(fileURLWithPath: "/usr/bin/pkill"), ["-x", "successor-usbd"])

        let log = freshLog("usbd.log")
        let logHandle = try? FileHandle(forWritingTo: log)
        let p = Process()
        p.executableURL = Paths.helper
        let pipe = Pipe()
        p.standardError = pipe
        p.standardOutput = FileHandle.nullDevice
        var pending = ""
        pipe.fileHandleForReading.readabilityHandler = { [weak self] h in
            let data = h.availableData
            guard !data.isEmpty else { h.readabilityHandler = nil; return }
            logHandle?.write(data)
            pending += String(decoding: data, as: UTF8.self)
            while let nl = pending.firstIndex(of: "\n") {
                let line = String(pending[..<nl])
                pending = String(pending[pending.index(after: nl)...])
                if line.contains("programmer attached") { DispatchQueue.main.async { self?.setConnected(true) } }
                if line.contains("programmer detached") { DispatchQueue.main.async { self?.setConnected(false) } }
            }
        }
        let started = Date()
        p.terminationHandler = { [weak self] proc in
            let how = proc.terminationReason == .uncaughtSignal ? "signal \(proc.terminationStatus)"
                                                                : "exit code \(proc.terminationStatus)"
            logHandle?.write(Data("[launcher] successor-usbd terminated: \(how)\n".utf8))
            DispatchQueue.main.async {
                guard let self, !self.quitting else { return }
                self.setConnected(false)
                self.statusLine.title = "USB helper stopped (\(how)), see logs"
                if Date().timeIntervalSince(started) < 10 {
                    let a = NSAlert()
                    a.alertStyle = .warning
                    a.messageText = "USB helper failed to start"
                    a.informativeText = "successor-usbd stopped right after launch (\(how)). SUCCESSOR will not see the programmer.\n\nDetails: ~/Library/Logs/SUCCESSOR Launcher/usbd.log"
                    NSApp.activate(ignoringOtherApps: true)
                    a.runModal()
                }
            }
        }
        do { try p.run(); helper = p } catch { fail("Could not start the USB helper: \(error.localizedDescription)") }
    }

    private func startSuccessor() {
        let log = freshLog("wine.log")
        let p = Process()
        p.executableURL = Paths.wine
        p.arguments = ["SUCCESSOR.exe"]
        p.currentDirectoryURL = Paths.appDir
        p.environment = wineEnvironment(forApp: true)
        if let h = try? FileHandle(forWritingTo: log) { p.standardOutput = h; p.standardError = h }
        p.terminationHandler = { [weak self] _ in
            DispatchQueue.main.async { self?.successorExited() }
        }
        do {
            try p.run()
            wineProc = p
        } catch {
            fail("Could not start Wine: \(error.localizedDescription)")
            return
        }
        // bring the window forward once it appears (Wine may open it behind other apps)
        var tries = 0
        Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { [weak self] t in
            tries += 1
            if self?.activateSuccessorWindow() == true || tries > 180 { t.invalidate() }
        }
    }

    private func successorExited() {
        quitting = true
        helper?.terminate()
        DispatchQueue.global().async {
            runAndWait(Paths.wineserver, ["-k"], env: wineEnvironment())
            DispatchQueue.main.async { NSApp.terminate(nil) }
        }
    }

    /// Finds the SUCCESSOR main window (owned by a Wine process) and activates its process.
    @discardableResult
    func activateSuccessorWindow() -> Bool {
        guard let list = CGWindowListCopyWindowInfo([.optionAll], kCGNullWindowID) as? [[String: Any]] else { return false }
        for w in list {
            let name = w[kCGWindowName as String] as? String ?? ""
            guard name.contains("Successor SW"), let pid = w[kCGWindowOwnerPID as String] as? pid_t,
                  let app = NSRunningApplication(processIdentifier: pid) else { continue }
            app.unhide()
            return app.activate(options: [.activateAllWindows])
        }
        return false
    }

    // MARK: UI bits

    private func showProgress(_ text: String) {
        let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 380, height: 120),
                         styleMask: [.titled], backing: .buffered, defer: false)
        w.title = "SUCCESSOR"
        let label = NSTextField(wrappingLabelWithString: text)
        label.frame = NSRect(x: 20, y: 50, width: 340, height: 50)
        let spinner = NSProgressIndicator(frame: NSRect(x: 20, y: 20, width: 340, height: 20))
        spinner.isIndeterminate = true
        spinner.startAnimation(nil)
        w.contentView?.addSubview(label)
        w.contentView?.addSubview(spinner)
        w.center()
        NSApp.activate(ignoringOtherApps: true)
        w.makeKeyAndOrderFront(nil)
        progressWindow = w
    }

    private func hideProgress() {
        progressWindow?.orderOut(nil)
        progressWindow = nil
    }

    private func fail(_ text: String) {
        let a = NSAlert()
        a.alertStyle = .critical
        a.messageText = "SUCCESSOR Launcher"
        a.informativeText = text
        NSApp.activate(ignoringOtherApps: true)
        a.runModal()
        helper?.terminate()
        NSApp.terminate(nil)
    }
}

let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.accessory)
app.run()
