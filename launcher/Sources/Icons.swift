// Icons taken from the user's own SUCCESSOR.exe at run time (the repository ships no vendor artwork):
// the app icon, and the menu-bar icon in colour (programmer connected) and grey (not connected).

import AppKit

enum SuccessorIcons {
    /// Reads the first RT_GROUP_ICON of a PE file and returns it as .ico file bytes.
    static func icoData(fromExe url: URL) -> Data? {
        guard let d = try? Data(contentsOf: url) else { return nil }
        let b = [UInt8](d)
        func u16(_ o: Int) -> Int? { o >= 0 && o + 2 <= b.count ? Int(b[o]) | Int(b[o + 1]) << 8 : nil }
        func u32(_ o: Int) -> Int? {
            guard o >= 0, o + 4 <= b.count else { return nil }
            return Int(b[o]) | Int(b[o + 1]) << 8 | Int(b[o + 2]) << 16 | Int(b[o + 3]) << 24
        }
        guard let pe = u32(0x3c), let nsec = u16(pe + 6), let optsz = u16(pe + 20), let magic = u16(pe + 24),
              let rsrcRVA = u32(pe + 24 + (magic == 0x10b ? 96 : 112) + 16), rsrcRVA != 0 else { return nil }
        var secs: [(vs: Int, va: Int, rs: Int, ra: Int)] = []
        for i in 0..<nsec {
            let o = pe + 24 + optsz + i * 40
            guard let vs = u32(o + 8), let va = u32(o + 12), let rs = u32(o + 16), let ra = u32(o + 20) else { return nil }
            secs.append((vs, va, rs, ra))
        }
        func off(_ rva: Int) -> Int? {
            secs.first { $0.va <= rva && rva < $0.va + max($0.vs, $0.rs) }.map { rva - $0.va + $0.ra }
        }
        guard let base = off(rsrcRVA) else { return nil }
        func entries(_ o: Int) -> [(name: Int, ptr: Int)] {
            guard let n1 = u16(o + 12), let n2 = u16(o + 14) else { return [] }
            return (0..<(n1 + n2)).compactMap { i in
                guard let n = u32(o + 16 + i * 8), let p = u32(o + 20 + i * 8) else { return nil }
                return (n, p)
            }
        }
        func leaf(_ p: Int) -> [UInt8]? {   // first data entry below a directory entry
            var ptr = p
            while ptr & 0x8000_0000 != 0 {
                guard let e = entries(base + (ptr & 0x7fff_ffff)).first else { return nil }
                ptr = e.ptr
            }
            guard let rva = u32(base + ptr), let size = u32(base + ptr + 4), let o = off(rva), o + size <= b.count else { return nil }
            return Array(b[o..<(o + size)])
        }
        var groups: [Int: [UInt8]] = [:], icons: [Int: [UInt8]] = [:]
        for t in entries(base) where t.name == 3 || t.name == 14 {
            for e in entries(base + (t.ptr & 0x7fff_ffff)) {
                guard let data = leaf(e.ptr) else { continue }
                if t.name == 3 { icons[e.name] = data } else { groups[e.name] = data }
            }
        }
        // first group = app icon (numeric ids sort before named ones)
        guard let gid = groups.keys.sorted(by: { ($0 & 0x8000_0000, $0) < ($1 & 0x8000_0000, $1) }).first,
              let g = groups[gid], g.count >= 6 else { return nil }
        let cnt = Int(g[4]) | Int(g[5]) << 8
        var dirs = Data(), blobs = Data()
        var offset = 6 + 16 * cnt
        for i in 0..<cnt {
            let e = 6 + i * 14
            guard e + 14 <= g.count, let blob = icons[Int(g[e + 12]) | Int(g[e + 13]) << 8] else { return nil }
            dirs.append(contentsOf: g[e..<(e + 8)])   // w, h, colours, reserved, planes, bpp
            withUnsafeBytes(of: UInt32(blob.count).littleEndian) { dirs.append(contentsOf: $0) }
            withUnsafeBytes(of: UInt32(offset).littleEndian) { dirs.append(contentsOf: $0) }
            blobs.append(contentsOf: blob)
            offset += blob.count
        }
        var ico = Data([0, 0, 1, 0, UInt8(cnt & 0xff), UInt8(cnt >> 8)])
        ico.append(dirs)
        ico.append(blobs)
        return ico
    }

    struct Set {
        let app: NSImage
        let statusOn: NSImage
        let statusOff: NSImage

        /// The app icon as an .ico file, for the Dock icon of the Wine process (see shim/dockicon.c).
        var dockIcon: Data? {
            let sizes = [16, 32, 48, 64, 128, 256]
            var dirs = Data([0, 0, 1, 0, UInt8(sizes.count), 0]), blobs = Data()
            for px in sizes {
                let picture = SuccessorIcons.bitmap(px) { s in
                    app.draw(in: NSRect(x: 0, y: 0, width: s, height: s), from: .zero, operation: .copy, fraction: 1)
                }
                guard let png = picture.representation(using: .png, properties: [:]) else { return nil }
                dirs.append(contentsOf: [UInt8(px & 0xff), UInt8(px & 0xff), 0, 0, 1, 0, 32, 0])   // 0 = 256
                for n in [png.count, 6 + 16 * sizes.count + blobs.count] {
                    withUnsafeBytes(of: UInt32(n).littleEndian) { dirs.append(contentsOf: $0) }
                }
                blobs.append(png)
            }
            return dirs + blobs
        }
    }

    private static func bitmap(_ px: Int, _ draw: (CGFloat) -> Void) -> NSBitmapImageRep {
        let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: px, pixelsHigh: px, bitsPerSample: 8,
                                   samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB,
                                   bytesPerRow: 0, bitsPerPixel: 0)!
        NSGraphicsContext.saveGraphicsState()
        let ctx = NSGraphicsContext(bitmapImageRep: rep)!
        ctx.imageInterpolation = .high
        NSGraphicsContext.current = ctx
        draw(CGFloat(px))
        NSGraphicsContext.restoreGraphicsState()
        return rep
    }

    static func load(exe: URL) -> Set? {
        guard let ico = icoData(fromExe: exe), let src = NSImage(data: ico), !src.representations.isEmpty else { return nil }

        func source(for px: Int) -> NSImage {   // smallest rep that is >= px, else the largest
            let reps = src.representations.sorted { $0.pixelsWide < $1.pixelsWide }
            let rep = reps.first { $0.pixelsWide >= px } ?? reps.last!
            let img = NSImage(size: NSSize(width: rep.pixelsWide, height: rep.pixelsHigh))
            img.addRepresentation(rep)
            return img
        }
        // App icon: macOS grid (824/1024 body, ~22.4% corner radius), original artwork clipped inside.
        let app = NSImage(size: NSSize(width: 512, height: 512))
        for px in [32, 64, 128, 256, 512, 1024] {
            app.addRepresentation(bitmap(px) { s in
                let body = s * 824 / 1024, inset = (s - body) / 2
                let rect = NSRect(x: inset, y: inset, width: body, height: body)
                let path = NSBezierPath(roundedRect: rect, xRadius: body * 0.224, yRadius: body * 0.224)
                NSColor.black.setFill()
                path.fill()
                path.addClip()
                let art = rect.insetBy(dx: body * 0.08, dy: body * 0.08)
                source(for: Int(art.width)).draw(in: art, from: .zero, operation: .sourceOver, fraction: 1)
            })
        }

        // Menu-bar icons: key out the black background (alpha = brightest channel), optionally greyed.
        func status(grey: Bool) -> NSImage {
            let img = NSImage(size: NSSize(width: 18, height: 18))
            for px in [18, 36] {
                let rep = bitmap(px) { s in
                    source(for: px).draw(in: NSRect(x: 0, y: 0, width: s, height: s), from: .zero, operation: .copy, fraction: 1)
                }
                for y in 0..<px {
                    for x in 0..<px {
                        guard let c = rep.colorAt(x: x, y: y)?.usingColorSpace(.deviceRGB) else { continue }
                        let a = max(c.redComponent, c.greenComponent, c.blueComponent)
                        var r = a > 0 ? c.redComponent / a : 0, g = a > 0 ? c.greenComponent / a : 0, bl = a > 0 ? c.blueComponent / a : 0
                        if grey { r = 0.55; g = 0.55; bl = 0.55 }
                        rep.setColor(NSColor(deviceRed: r, green: g, blue: bl, alpha: a), atX: x, y: y)
                    }
                }
                img.addRepresentation(rep)
            }
            return img
        }
        return Set(app: app, statusOn: status(grey: false), statusOff: status(grey: true))
    }
}
