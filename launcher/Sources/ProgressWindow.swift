// The window shown on first launch: Wine download, then preparing the Windows environment.

import AppKit

final class ProgressWindow: NSObject {
    let window: NSWindow
    private let label: NSTextField
    private let bar = NSProgressIndicator(frame: NSRect(x: 100, y: 56, width: 320, height: 20))
    private let cancelButton: NSButton
    private let onCancel: (() -> Void)?

    /// Without `onCancel` there is no Cancel button.
    init(icon: NSImage?, text: String, onCancel: (() -> Void)? = nil) {
        self.onCancel = onCancel
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 440, height: 144),
                          styleMask: [.titled], backing: .buffered, defer: false)
        label = NSTextField(wrappingLabelWithString: text)
        cancelButton = NSButton(title: "Cancel", target: nil, action: nil)
        super.init()
        window.title = "SUCCESSOR"
        window.isReleasedWhenClosed = false
        let image = NSImageView(frame: NSRect(x: 20, y: 56, width: 64, height: 64))
        image.image = icon
        image.imageScaling = .scaleProportionallyUpOrDown
        label.frame = NSRect(x: 100, y: 84, width: 320, height: 36)
        cancelButton.frame = NSRect(x: 336, y: 14, width: 90, height: 30)
        cancelButton.target = self
        cancelButton.action = #selector(cancelClicked)
        cancelButton.isHidden = onCancel == nil
        for v in [image, label, bar, cancelButton] { window.contentView?.addSubview(v) }
        update(text: text, fraction: nil)
    }

    /// `fraction` nil = no known end.
    func update(text: String, fraction: Double?) {
        label.stringValue = text
        bar.isIndeterminate = fraction == nil
        if let fraction {
            bar.minValue = 0
            bar.maxValue = 1
            bar.doubleValue = fraction
        } else { bar.startAnimation(nil) }
    }

    @objc private func cancelClicked() {
        cancelButton.isEnabled = false
        onCancel?()
    }
}
