// The icon of the "SUCCESSOR needs Wine" dialog and the Wine download window: a glass of wine over the SUCCESSOR icon, shifted a little
// towards the bottom right. The glass is drawn here; the repository ships no Wine artwork.

import AppKit

func wineIcon(over base: NSImage) -> NSImage {
    NSImage(size: NSSize(width: 512, height: 512), flipped: false) { rect in
        base.draw(in: rect)
        guard let ctx = NSGraphicsContext.current?.cgContext else { return false }
        ctx.saveGState()
        defer { ctx.restoreGState() }
        // glass coordinates: height about 1, centred on 0,0
        ctx.translateBy(x: rect.width * 0.64, y: rect.height * 0.40)
        ctx.scaleBy(x: rect.width * 0.48, y: rect.height * 0.48)

        let bowl = CGMutablePath()
        bowl.move(to: CGPoint(x: -0.21, y: 0.5))
        bowl.addCurve(to: CGPoint(x: 0, y: -0.08), control1: CGPoint(x: -0.31, y: 0.16), control2: CGPoint(x: -0.22, y: -0.08))
        bowl.addCurve(to: CGPoint(x: 0.21, y: 0.5), control1: CGPoint(x: 0.22, y: -0.08), control2: CGPoint(x: 0.31, y: 0.16))
        bowl.closeSubpath()
        let stand = CGMutablePath()
        stand.addRect(CGRect(x: -0.025, y: -0.46, width: 0.05, height: 0.40))
        stand.addEllipse(in: CGRect(x: -0.19, y: -0.51, width: 0.38, height: 0.09))

        // dark halo, so that the glass stands out from the artwork behind it
        ctx.setLineJoin(.round)
        ctx.setStrokeColor(CGColor(gray: 0, alpha: 0.75))
        ctx.setLineWidth(0.10)
        for p in [stand, bowl] { ctx.addPath(p); ctx.strokePath() }

        let glass = CGColor(red: 0.93, green: 0.95, blue: 0.98, alpha: 1)
        ctx.setFillColor(glass)
        ctx.addPath(stand); ctx.fillPath()
        ctx.setFillColor(CGColor(red: 0.80, green: 0.85, blue: 0.91, alpha: 1))
        ctx.addPath(bowl); ctx.fillPath()

        // wine with a lighter surface
        ctx.saveGState()
        ctx.addPath(bowl); ctx.clip()
        ctx.setFillColor(CGColor(red: 0.60, green: 0.04, blue: 0.14, alpha: 1))
        ctx.fill(CGRect(x: -1, y: -1, width: 2, height: 1.24))
        ctx.setFillColor(CGColor(red: 0.78, green: 0.14, blue: 0.24, alpha: 1))
        ctx.fill(CGRect(x: -1, y: 0.205, width: 2, height: 0.035))
        ctx.restoreGState()

        ctx.setStrokeColor(glass)
        ctx.setLineWidth(0.035)
        ctx.addPath(bowl); ctx.strokePath()
        return true
    }
}
