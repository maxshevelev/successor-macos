// Makes "Successor Menlo" out of the Menlo that comes with macOS: the same letters, scaled to the width of Consolas and
// given its line height, so SUCCESSOR's layout stays as on Windows. The result is made on the user's Mac for use in the
// Wine prefix and is never part of the application (Menlo may not be redistributed).

import Foundation

enum MenloFont {
    static let family = "Successor Menlo"
    static let source = URL(fileURLWithPath: "/System/Library/Fonts/Menlo.ttc")

    // Consolas: units per em, advance width, Windows ascent and descent
    private static let consolas = (em: 2048, advance: 1126, ascent: 1884, descent: 514)
    // What GDI needs. Left out on purpose: hdmx (widths for the original size), Apple's layout tables, name (made anew).
    private static let tables = ["OS/2", "cmap", "cvt ", "fpgm", "glyf", "head", "hhea", "hmtx", "loca", "maxp", "post", "prep"]

    static func fileName(bold: Bool) -> String { "SuccessorMenlo-\(bold ? "Bold" : "Regular").ttf" }

    /// nil if the system font is missing or isn't built the way we expect
    static func make(bold: Bool) -> Data? {
        guard let ttc = try? Data(contentsOf: source, options: .mappedIfSafe) else { return nil }
        let d = Bytes([UInt8](ttc))
        guard d.tag(0) == "ttcf", let count = d.u32(8), count < 64 else { return nil }
        for i in 0..<count {
            guard let offset = d.u32(12 + 4 * i), let t = readTables(d, at: offset),
                  let macStyle = t["head"]?.u16(44), let em = t["head"]?.u16(18), let advance = t["hmtx"]?.u16(0) else { return nil }
            if macStyle == (bold ? 1 : 0) { return build(t, bold: bold, em: em, advance: advance) }   // not the italics
        }
        return nil
    }

    private static func readTables(_ d: Bytes, at offset: Int) -> [String: Bytes]? {
        guard let n = d.u16(offset + 4) else { return nil }
        var result: [String: Bytes] = [:]
        for k in 0..<n {
            let r = offset + 12 + 16 * k
            guard let tag = d.tag(r), let start = d.u32(r + 8), let length = d.u32(r + 12) else { return nil }
            guard tables.contains(tag) else { continue }
            guard start + length <= d.b.count else { return nil }
            result[tag] = Bytes(Array(d.b[start..<start + length]))
        }
        return result.count == tables.count ? result : nil
    }

    private static func build(_ source: [String: Bytes], bold: Bool, em: Int, advance: Int) -> Data? {
        guard em > 0, advance > 0, var head = source["head"], var hhea = source["hhea"], var os2 = source["OS/2"],
              head.b.count >= 54, hhea.b.count >= 36, os2.b.count >= 78 else { return nil }
        // a larger em makes the letters smaller
        let newEm = Int((Double(advance) * Double(consolas.em) / Double(consolas.advance)).rounded())
        let ascent = Int((Double(newEm * consolas.ascent) / Double(consolas.em)).rounded())
        let descent = Int((Double(newEm * consolas.descent) / Double(consolas.em)).rounded())
        head.put32(8, 0)          // checksum adjustment, filled in below
        head.put16(18, newEm)
        hhea.put16(4, ascent); hhea.put16(6, -descent); hhea.put16(8, 0)
        os2.put16(2, advance)
        os2.put16(68, ascent); os2.put16(70, -descent); os2.put16(72, 0)
        os2.put16(74, ascent); os2.put16(76, descent)

        var t = source
        t["head"] = head; t["hhea"] = hhea; t["OS/2"] = os2
        t["name"] = nameTable(style: bold ? "Bold" : "Regular")

        let tags = t.keys.sorted()
        var directory = Bytes([]), body = Bytes([])
        let log = Int(log2(Double(tags.count)))
        directory.add32(0x00010000)
        directory.add16(tags.count); directory.add16(16 << log); directory.add16(log)
        directory.add16(tags.count * 16 - (16 << log))
        var headOffset = 0
        let bodyStart = 12 + 16 * tags.count
        for tag in tags {
            var table = t[tag]!
            let length = table.b.count
            while table.b.count % 4 != 0 { table.b.append(0) }
            if tag == "head" { headOffset = bodyStart + body.b.count }
            directory.b += Array(tag.utf8)
            directory.add32(table.checksum); directory.add32(bodyStart + body.b.count); directory.add32(length)
            body.b += table.b
        }
        var font = Bytes(directory.b + body.b)
        font.put32(headOffset + 8, (0xB1B0AFBA - font.checksum) & 0xFFFFFFFF)
        return Data(font.b)
    }

    private static func nameTable(style: String) -> Bytes {
        let names = [(1, family), (2, style), (3, "\(family) \(style) 1.0"), (4, "\(family) \(style)"),
                     (6, "SuccessorMenlo-\(style)")]
        var table = Bytes([]), text: [UInt8] = []
        table.add16(0); table.add16(names.count); table.add16(6 + 12 * names.count)
        for (id, value) in names {
            let utf16 = value.utf16.flatMap { [UInt8($0 >> 8), UInt8($0 & 255)] }
            for v in [3, 1, 0x409, id, utf16.count, text.count] { table.add16(v) }   // Windows, Unicode, English
            text += utf16
        }
        table.b += text
        return table
    }

    /// Big-endian data as used in fonts
    private struct Bytes {
        var b: [UInt8]
        init(_ b: [UInt8]) { self.b = b }
        func u16(_ o: Int) -> Int? { o >= 0 && o + 2 <= b.count ? Int(b[o]) << 8 | Int(b[o + 1]) : nil }
        func u32(_ o: Int) -> Int? { u16(o).flatMap { h in u16(o + 2).map { h << 16 | $0 } } }
        func tag(_ o: Int) -> String? { o + 4 <= b.count ? String(bytes: b[o..<o + 4], encoding: .ascii) : nil }
        mutating func put16(_ o: Int, _ v: Int) { b[o] = UInt8(v >> 8 & 255); b[o + 1] = UInt8(v & 255) }
        mutating func put32(_ o: Int, _ v: Int) { put16(o, v >> 16); put16(o + 2, v) }
        mutating func add16(_ v: Int) { b += [UInt8(v >> 8 & 255), UInt8(v & 255)] }
        mutating func add32(_ v: Int) { add16(v >> 16); add16(v) }
        var checksum: Int {
            var sum: UInt32 = 0
            for o in stride(from: 0, to: b.count - 3, by: 4) { sum &+= UInt32(u32(o)!) }
            return Int(sum)
        }
    }
}
