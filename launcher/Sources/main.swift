// SUCCESSOR Launcher: runs the unmodified SUCCESSOR.exe under Wine (downloaded on first launch),
// with the libusb-backed wdapi1400_32.dll shim and the successor-usbd USB helper.
// Lives in the menu bar; quits when SUCCESSOR exits.

import AppKit
import CoreGraphics
import UniformTypeIdentifiers

// MARK: - Paths

enum Paths {
    static let fm = FileManager.default
    static let resources = Bundle.main.resourceURL!
    static let wineRoot = support.appendingPathComponent("wine-" + WineRuntime.version)
    static let wine = wineRoot.appendingPathComponent("bin/wine")
    static let wineserver = wineRoot.appendingPathComponent("bin/wineserver")
    static let patchedWow64cpu = resources.appendingPathComponent("payload/wow64cpu.dll")
    static let shimDLL = resources.appendingPathComponent("payload/wdapi1400_32.dll")
    static let helper = Bundle.main.url(forAuxiliaryExecutable: "successor-usbd")!

    // The data and log folders keep the old "SUCCESSOR Launcher" name so existing installs keep working.
    static let support = fm.homeDirectoryForCurrentUser
        .appendingPathComponent("Library/Application Support/SUCCESSOR Launcher")
    static let appDir = support.appendingPathComponent("SUCCESSOR")
    static let prefix = support.appendingPathComponent("prefix")
    static let logs = fm.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs/SUCCESSOR Launcher")

    static var exe: URL { appDir.appendingPathComponent(SuccessorFolder.exeName) }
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

/// false for local builds, which are only signed ad hoc
let signedByDeveloper: Bool = {
    var code: SecCode?, file: SecStaticCode?, info: CFDictionary?
    guard SecCodeCopySelf([], &code) == errSecSuccess, let code,
          SecCodeCopyStaticCode(code, [], &file) == errSecSuccess, let file,
          SecCodeCopySigningInformation(file, SecCSFlags(rawValue: kSecCSSigningInformation), &info) == errSecSuccess
    else { return false }
    return (info as? [String: Any])?[kSecCodeInfoTeamIdentifier as String] != nil
}()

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
    private var progress: ProgressWindow?
    private var wineInstaller: WineInstaller?
    private var quitting = false
    private var icons: SuccessorIcons.Set?

    func applicationDidFinishLaunching(_ note: Notification) {
        setUpStatusItem()
        DispatchQueue.main.async { self.start() }
    }

    func applicationWillTerminate(_ note: Notification) {
        helper?.terminate()
        wineInstaller?.cancel()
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
        ensureAppFolder {
            self.loadIcons()
            self.ensureWine { self.prepareAndRun() }
        }
    }

    private func prepareAndRun() {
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
                self.dialogs = DialogServer(activateSuccessor: { [weak self] in self?.activateSuccessorWindow() },
                                            hideSuccessor: { [weak self] in self?.hideSuccessorApp() })
                self.dialogs?.start()
                self.startSuccessor()
            }
        }
    }

    /// Wine is downloaded once, after asking: it is where nearly all the disk space goes.
    private func ensureWine(error: String? = nil, then next: @escaping () -> Void) {
        if WineInstaller.isInstalled(at: Paths.wineRoot) { next(); return }
        let a = NSAlert()
        a.alertStyle = error == nil ? .informational : .warning
        a.icon = wineDialogIcon
        a.messageText = error == nil ? "SUCCESSOR needs Wine" : "Wine could not be installed"
        a.informativeText = (error.map { $0 + "\n\n" } ?? "")
            + "SUCCESSOR is a Windows program; Wine \(WineRuntime.version) runs it on macOS. It is a one-time download of about 226 MB and takes about 600 MB on disk.\n\nWithout an internet connection, download \(WineRuntime.archiveName) on another computer and choose that file."
        a.addButton(withTitle: error == nil ? "Download" : "Try Again")
        a.addButton(withTitle: "Choose File…")
        a.addButton(withTitle: "Quit")
        NSApp.activate(ignoringOtherApps: true)
        switch a.runModal() {
        case .alertFirstButtonReturn:
            installWine(from: nil, then: next)
        case .alertSecondButtonReturn:
            let panel = NSOpenPanel()
            panel.message = "Choose \(WineRuntime.archiveName)"
            panel.allowedContentTypes = [UTType(filenameExtension: "xz")].compactMap { $0 }
            if panel.runModal() == .OK, let file = panel.url { installWine(from: file, then: next) }
            else { ensureWine(error: error, then: next) }
        default:
            NSApp.terminate(nil)
        }
    }

    private func installWine(from file: URL?, then next: @escaping () -> Void) {
        let installer = WineInstaller(target: Paths.wineRoot) { stage in
            DispatchQueue.main.async { [weak self] in
                switch stage {
                case .downloading(let received, let total):
                    let f = ByteCountFormatter()
                    f.countStyle = .file
                    let of = total > 0 ? " of " + f.string(fromByteCount: total) : ""
                    self?.progress?.update(text: "Downloading Wine \(WineRuntime.version)\n" + f.string(fromByteCount: received) + of,
                                           fraction: total > 0 ? Double(received) / Double(total) : nil)
                case .verifying: self?.progress?.update(text: "Checking the Wine archive…", fraction: nil)
                case .unpacking(let fraction): self?.progress?.update(text: "Unpacking Wine…", fraction: fraction)
                }
            }
        }
        wineInstaller = installer
        showProgress("Connecting…", icon: wineDialogIcon, onCancel: { installer.cancel() })
        DispatchQueue.global(qos: .userInitiated).async {
            let result = Result { try installer.install(local: file) }
            DispatchQueue.main.async {
                self.wineInstaller = nil
                self.hideProgress()
                switch result {
                case .success: next()
                case .failure(WineInstaller.Failure.cancelled): self.ensureWine(then: next)
                case .failure(let e): self.ensureWine(error: e.localizedDescription, then: next)
                }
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

    /// Makes sure Application Support holds a SUCCESSOR folder. On first run SUCCESSOR is downloaded from its developer's
    /// website, or the user chooses a copy (archive, unpacked folder or existing installation). That one stays untouched:
    /// SUCCESSOR runs and updates itself in the working folder.
    private func ensureAppFolder(error: String? = nil, then next: @escaping () -> Void) {
        if Paths.fm.fileExists(atPath: Paths.exe.path) { next(); return }
        // All explanations are here: macOS 27 doesn't wrap the message of an open panel but widens the panel.
        let a = NSAlert()
        a.alertStyle = error == nil ? .informational : .warning
        a.messageText = error == nil ? "SUCCESSOR is not installed yet" : "SUCCESSOR could not be installed"
        a.informativeText = (error.map { $0 + "\n\n" } ?? "")
            + "Download it from the developer's website, \(SuccessorDownload.url.host ?? "") (about 9 MB), or choose a copy you already have: the archive (.rar), the folder unpacked from it, or an existing installation. Your copy stays untouched."
        a.addButton(withTitle: "Download")
        a.addButton(withTitle: "Choose…")
        a.addButton(withTitle: "Quit")
        NSApp.activate(ignoringOtherApps: true)
        switch a.runModal() {
        case .alertFirstButtonReturn:
            downloadSuccessor(then: next)
        case .alertSecondButtonReturn:
            let panel = NSOpenPanel()
            panel.message = "Choose the SUCCESSOR archive or folder"
            panel.prompt = "Choose"
            panel.canChooseDirectories = true
            panel.canChooseFiles = true
            panel.allowedContentTypes = SuccessorFolder.archiveExtensions.compactMap { UTType(filenameExtension: $0) }
            panel.allowsMultipleSelection = false
            let desktop = Paths.fm.homeDirectoryForCurrentUser.appendingPathComponent("Desktop/SUCCESSOR")
            if Paths.fm.fileExists(atPath: desktop.path) { panel.directoryURL = desktop }
            if panel.runModal() == .OK, let chosen = panel.url { importSuccessor(from: chosen, then: next) }
            else { ensureAppFolder(error: error, then: next) }
        default:
            NSApp.terminate(nil)
        }
    }

    private func downloadSuccessor(then next: @escaping () -> Void) {
        let f = ByteCountFormatter()
        f.countStyle = .file
        let download = SuccessorDownload(onProgress: { [weak self] received, total in
            let of = total > 0 ? " of " + f.string(fromByteCount: total) : ""
            self?.progress?.update(text: "Downloading SUCCESSOR\n" + f.string(fromByteCount: received) + of,
                                   fraction: total > 0 ? Double(received) / Double(total) : nil)
        }, onEnd: { result in
            self.hideProgress()
            switch result {
            case .success(let file): self.importSuccessor(from: file, deleteAfterwards: true, then: next)
            case .failure(URLError.cancelled): self.ensureAppFolder(then: next)
            case .failure(let e): self.ensureAppFolder(error: e.localizedDescription, then: next)
            }
        })
        showProgress("Connecting…", onCancel: { download.cancel() })
        download.start()
    }

    private func importSuccessor(from source: URL, deleteAfterwards: Bool = false, then next: @escaping () -> Void) {
        showProgress("Installing SUCCESSOR…")
        DispatchQueue.global(qos: .userInitiated).async {
            let result = Result { try SuccessorFolder.importAny(from: source, to: Paths.appDir) }
            if deleteAfterwards { try? Paths.fm.removeItem(at: source) }
            DispatchQueue.main.async {
                self.hideProgress()
                switch result {
                case .success: next()
                case .failure(let e): self.ensureAppFolder(error: e.localizedDescription, then: next)
                }
            }
        }
    }

    /// App and menu-bar icons come from SUCCESSOR.exe itself; the SF Symbol stays if that fails.
    private func loadIcons() {
        guard let set = SuccessorIcons.load(exe: Paths.exe) else { return }
        icons = set
        NSApp.applicationIconImage = set.app
        setConnected(false)
        // Give the bundle the same icon in Finder (fails harmlessly if the app is read-only). Look at the bundle
        // itself, not at a saved flag: replacing the app with a new version loses the icon.
        // Not for a release signed with a Developer ID: anything added to the bundle breaks its signature.
        let bundle = Bundle.main.bundlePath
        if !signedByDeveloper, !Paths.fm.fileExists(atPath: bundle + "/Icon\r") {
            NSWorkspace.shared.setIcon(set.app, forFile: bundle, options: [])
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
            try installFont(log: log)
            setUpRetina(log: log)
            if let icon = icons?.dockIcon {   // without it the Dock shows the square original
                let dst = Paths.appDir.appendingPathComponent("dock-icon.ico")
                if (try? Data(contentsOf: dst)) != icon { try? icon.write(to: dst, options: .atomic) }
            }
        } catch {
            return "Could not install components: \(error.localizedDescription)"
        }
        return nil
    }

    /// SUCCESSOR's interface uses Consolas, which Wine would replace with Arial. Both stand-ins have its metrics:
    /// Successor Menlo, made here from the system's Menlo, and Successor Mono (see fonts/), used if that fails or if
    /// chosen with `defaults write local.successor-launcher Font mono`. Wine ignores the replacement if a real Consolas
    /// is installed.
    private func installFont(log: URL) throws {
        let fonts = Paths.prefix.appendingPathComponent("drive_c/windows/Fonts")
        try Paths.fm.createDirectory(at: fonts, withIntermediateDirectories: true)
        for name in ["SuccessorMono-Regular.ttf", "SuccessorMono-Bold.ttf"] {
            let dst = fonts.appendingPathComponent(name)
            if !sameContents(Paths.resources.appendingPathComponent("payload/" + name), dst) {
                try? Paths.fm.removeItem(at: dst)
                try Paths.fm.copyItem(at: Paths.resources.appendingPathComponent("payload/" + name), to: dst)
            }
        }
        var family = "Successor Mono"
        if UserDefaults.standard.string(forKey: "Font") != "mono",
           let regular = MenloFont.make(bold: false), let bold = MenloFont.make(bold: true) {
            for (data, isBold) in [(regular, false), (bold, true)] {
                let dst = fonts.appendingPathComponent(MenloFont.fileName(bold: isBold))
                if (try? Data(contentsOf: dst)) != data { try data.write(to: dst, options: .atomic) }
            }
            family = MenloFont.family
        }
        let registry = (try? Data(contentsOf: Paths.prefix.appendingPathComponent("user.reg"))) ?? Data()
        if registry.range(of: Data("\"Consolas\"=\"\(family)\"".utf8)) == nil {
            runAndWait(Paths.wine, ["reg", "add", "HKCU\\Software\\Wine\\Fonts\\Replacements", "/v", "Consolas",
                                    "/d", family, "/f"], env: wineEnvironment(), log: log)
            runAndWait(Paths.wineserver, ["-w"], env: wineEnvironment())
        }
    }

    /// On a Retina display Wine normally draws at half the resolution and macOS enlarges the result. With Wine's Retina
    /// mode and 192 DPI SUCCESSOR draws everything at full resolution (see shim/retina.c). Can be turned off with
    /// `defaults write local.successor-launcher Retina -bool NO`.
    private func setUpRetina(log: URL) {
        let wanted = UserDefaults.standard.object(forKey: "Retina") as? Bool ?? true
        let on = wanted && NSScreen.screens.contains { $0.backingScaleFactor >= 2 }
        let registry = (try? String(contentsOf: Paths.prefix.appendingPathComponent("user.reg"), encoding: .utf8)) ?? ""
        func value(_ section: String, _ name: String) -> String? {
            var inside = false
            for line in registry.split(separator: "\n") {
                if line.hasPrefix("[") { inside = line.hasPrefix("[" + section + "]") }
                else if inside, line.hasPrefix("\"\(name)\"=") { return String(line.dropFirst(name.count + 3)) }
            }
            return nil
        }
        let retina = value("Software\\\\Wine\\\\Mac Driver", "RetinaMode") ?? "\"n\""
        let dpi = value("Control Panel\\\\Desktop", "LogPixels") ?? "dword:00000060"
        if retina == (on ? "\"y\"" : "\"n\""), dpi == (on ? "dword:000000c0" : "dword:00000060") { return }
        runAndWait(Paths.wine, ["reg", "add", "HKCU\\Software\\Wine\\Mac Driver", "/v", "RetinaMode", "/d", on ? "y" : "n", "/f"],
                   env: wineEnvironment(), log: log)
        runAndWait(Paths.wine, ["reg", "add", "HKCU\\Control Panel\\Desktop", "/v", "LogPixels", "/t", "REG_DWORD",
                                "/d", on ? "192" : "96", "/f"], env: wineEnvironment(), log: log)
        runAndWait(Paths.wineserver, ["-w"], env: wineEnvironment())   // Wine reads both when it starts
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

    /// Cmd+H in SUCCESSOR. The window title isn't needed here: the app is recognised by our own copy of Wine.
    private func hideSuccessorApp() {
        let wine = Paths.wineRoot.resolvingSymlinksInPath().path + "/"
        for app in NSWorkspace.shared.runningApplications
        where app.activationPolicy == .regular && (app.executableURL?.resolvingSymlinksInPath().path ?? "").hasPrefix(wine) {
            app.hide()
        }
    }

    // MARK: UI bits

    private var appIcon: NSImage? { icons?.app ?? NSApp.applicationIconImage }
    private var wineDialogIcon: NSImage? { appIcon.map(wineIcon(over:)) }

    private func showProgress(_ text: String, icon: NSImage? = nil, onCancel: (() -> Void)? = nil) {
        let p = ProgressWindow(icon: icon ?? appIcon, text: text, onCancel: onCancel)
        p.window.center()
        NSApp.activate(ignoringOtherApps: true)
        p.window.makeKeyAndOrderFront(nil)
        progress = p
    }

    private func hideProgress() {
        progress?.window.orderOut(nil)
        progress = nil
    }

    private func fail(_ text: String) {
        let a = NSAlert()
        a.alertStyle = .critical
        a.messageText = "SUCCESSOR"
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
