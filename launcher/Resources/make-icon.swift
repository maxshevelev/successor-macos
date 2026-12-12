// Draws the app's own icon (a SOIC-8 flash chip marked ⌘) and writes it as an .iconset folder: make-icon.swift <out.iconset>
// It is what the user sees until the launcher can take the original icon from SUCCESSOR.exe.

import AppKit

func draw(_ s: CGFloat) {
    NSGraphicsContext.current!.cgContext.scaleBy(x: s / 1024, y: s / 1024)
    let small = s <= 32   // heavier lines
    let tiny = s <= 16    // only the chip itself: ⌘ would be a blur
    let amber = NSColor(deviceRed: 1.00, green: 0.80, blue: 0.10, alpha: 1)

    // macOS grid: 824 pt body, 22.4% corner radius
    let body = NSBezierPath(roundedRect: NSRect(x: 100, y: 100, width: 824, height: 824), xRadius: 185, yRadius: 185)
    NSGradient(starting: NSColor(deviceRed: 0.20, green: 0.22, blue: 0.26, alpha: 1),
               ending: NSColor(deviceRed: 0.05, green: 0.06, blue: 0.08, alpha: 1))!.draw(in: body, angle: -90)

    // the chip, enlarged around the centre
    let cg = NSGraphicsContext.current!.cgContext
    cg.translateBy(x: 512, y: 512)
    cg.scaleBy(x: 1.16, y: 1.16)
    cg.translateBy(x: -512, y: -512)

    // four pins on each side
    amber.setFill()
    for i in 0..<4 {
        let y = 305 + CGFloat(i) * 122
        for x in [CGFloat(212), 692] {
            NSBezierPath(roundedRect: NSRect(x: x, y: y, width: 120, height: 48), xRadius: 16, yRadius: 16).fill()
        }
    }
    // package, with the pin 1 mark at the top left
    let chip = NSBezierPath(roundedRect: NSRect(x: 322, y: 242, width: 380, height: 540), xRadius: 44, yRadius: 44)
    NSColor(deviceRed: 0.07, green: 0.08, blue: 0.10, alpha: 1).setFill()
    chip.fill()
    amber.setStroke()
    chip.lineWidth = 36
    chip.stroke()
    if tiny || !small { NSBezierPath(ovalIn: NSRect(x: 388, y: 654, width: 64, height: 64)).fillWith(amber) }

    if tiny { return }

    // ⌘: a square whose sides run on into a loop at each corner
    let side: CGFloat = small ? 44 : 34, loop: CGFloat = small ? 42 : 28   // half the square, loop radius
    let mark = CGMutablePath()
    for q in 0..<4 {
        var t = CGAffineTransform(translationX: 512, y: small ? 512 : 490).rotated(by: CGFloat(q) * .pi / 2)
        let part = CGMutablePath()
        part.move(to: CGPoint(x: side, y: -side - loop))
        part.addLine(to: CGPoint(x: side, y: side + loop))
        part.addArc(center: CGPoint(x: side + loop, y: side + loop), radius: loop, startAngle: .pi, endAngle: -.pi / 2, clockwise: true)
        mark.addPath(part.copy(using: &t)!)
    }
    cg.addPath(mark)
    cg.setStrokeColor(amber.cgColor)
    cg.setLineWidth(small ? 34 : 23)
    cg.strokePath()
}

extension NSBezierPath {
    func fillWith(_ c: NSColor) { c.setFill(); fill() }
}

let out = URL(fileURLWithPath: CommandLine.arguments[1])
try FileManager.default.createDirectory(at: out, withIntermediateDirectories: true)
for pt in [16, 32, 128, 256, 512] {
    for scale in [1, 2] {
        let px = pt * scale
        let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: px, pixelsHigh: px, bitsPerSample: 8, samplesPerPixel: 4,
                                   hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
        draw(CGFloat(px))
        let name = "icon_\(pt)x\(pt)" + (scale == 2 ? "@2x" : "") + ".png"
        try rep.representation(using: .png, properties: [:])!.write(to: out.appendingPathComponent(name))
    }
}
