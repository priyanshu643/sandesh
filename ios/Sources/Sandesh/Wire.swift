import CryptoKit
import Foundation

// The same wire format as Sandesh on Linux: TLS 1.3 between self-signed
// certificates, a person's id is the SHA-256 of their certificate, control
// traffic is one JSON object per line, and a download is a "get" line
// followed by the raw bytes of the offered files, back to back.
enum Wire {
    static let port: UInt16 = 53317
    static let fallbackPort: UInt16 = 47100
    static let version = 1
    static let maxLine = 48 * 1024 * 1024
    static let maxFiles = 250_000
    static let maxText = 64 * 1024

    static func encode(_ object: [String: Any]) -> Data {
        var data = (try? JSONSerialization.data(withJSONObject: object)) ?? Data("{}".utf8)
        data.append(0x0A)
        return data
    }

    static func decode(_ line: Data) -> [String: Any]? {
        (try? JSONSerialization.jsonObject(with: line)) as? [String: Any]
    }

    static func fingerprint(_ certificate: Data) -> String {
        SHA256.hash(data: certificate).map { String(format: "%02x", $0) }.joined()
    }

    static func isPeerId(_ id: String) -> Bool {
        id.count == 64 && id.allSatisfy { ("0"..."9").contains($0) || ("a"..."f").contains($0) }
    }

    // A group is named by a random lowercase UUID.
    static func isGroupId(_ id: String) -> Bool {
        let parts = id.split(separator: "-", omittingEmptySubsequences: false)
        return parts.map(\.count) == [8, 4, 4, 4, 12] && id.allSatisfy { $0 == "-" || ("0"..."9").contains($0) || ("a"..."f").contains($0) }
    }

    static func cleanName(_ name: String) -> String {
        let visible = String(String.UnicodeScalarView(name.unicodeScalars.filter {
            $0.properties.generalCategory != .control && !$0.properties.isNoncharacterCodePoint
        }))
        let words = visible.split(whereSeparator: { $0.isWhitespace })
        return String(words.joined(separator: " ").prefix(32)).trimmingCharacters(in: .whitespaces)
    }

    static func int64(_ value: Any?) -> Int64? {
        guard let number = value as? NSNumber, CFGetTypeID(number) != CFBooleanGetTypeID() else { return nil }
        let double = number.doubleValue
        guard double >= 0, double <= 9_007_199_254_740_992, double == double.rounded() else { return nil }
        return Int64(double)
    }

    static func isSafeRelativePath(_ path: String) -> Bool {
        if path.isEmpty || path.utf8.count > 4096 || path.hasPrefix("/") || path.contains("\0") { return false }
        for part in path.split(separator: "/", omittingEmptySubsequences: false) {
            if part.isEmpty || part == "." || part == ".." || part.utf8.count > 255 { return false }
            if part.unicodeScalars.contains(where: { $0.properties.generalCategory == .control }) { return false }
        }
        return true
    }

    static func entriesToJSON(_ entries: [Entry]) -> [[String: Any]] {
        entries.map { ["p": $0.p, "s": $0.s] }
    }

    // Rejects anything a hostile peer could use to write outside the
    // download folder or to make one file collide with another's folder.
    static func entries(from value: Any?) -> [Entry]? {
        guard let array = value as? [Any], !array.isEmpty, array.count <= maxFiles else { return nil }
        var files = Set<String>(), folders = Set<String>(), result: [Entry] = []
        result.reserveCapacity(array.count)
        for item in array {
            guard let object = item as? [String: Any], let path = object["p"] as? String,
                  let size = int64(object["s"]), isSafeRelativePath(path),
                  !files.contains(path), !folders.contains(path) else { return nil }
            var ancestor = Substring(path)
            while let slash = ancestor.lastIndex(of: "/") {
                ancestor = ancestor[..<slash]
                if files.contains(String(ancestor)) { return nil }
                folders.insert(String(ancestor))
            }
            files.insert(path)
            result.append(Entry(p: path, s: size))
        }
        return result
    }

    static func describe(_ entries: [Entry]) -> String {
        let tops = Array(Set(entries.map { $0.p.split(separator: "/").first.map(String.init) ?? $0.p }))
        if tops.count == 1 { return tops[0] }
        return "\(tops.sorted()[0]) and \(tops.count - 1) more"
    }

    // Paths under root, with each top-level name made unique ("Game (2)")
    // so a download never lands on something already there.
    static func planTargets(root: URL, entries: [Entry], reserved: Set<String>) -> [String] {
        var renamed: [String: String] = [:]
        let fm = FileManager.default
        return entries.map { entry in
            let top = String(entry.p.split(separator: "/", maxSplits: 1).first ?? "")
            let rest = String(entry.p.dropFirst(top.count))
            if renamed[top] == nil {
                let isFolder = !rest.isEmpty
                var candidate = top, n = 2
                while reserved.contains(candidate) || renamed.values.contains(candidate) ||
                      fm.fileExists(atPath: root.appendingPathComponent(candidate).path) ||
                      fm.fileExists(atPath: root.appendingPathComponent(candidate + ".part").path) {
                    candidate = numbered(top, isFolder: isFolder, n)
                    n += 1
                }
                renamed[top] = candidate
            }
            return renamed[top]! + rest
        }
    }

    private static func numbered(_ name: String, isFolder: Bool, _ n: Int) -> String {
        if !isFolder, let dot = name.dropFirst().firstIndex(of: ".") {
            return "\(name[..<dot]) (\(n))\(name[dot...])"
        }
        return "\(name) (\(n))"
    }
}

struct Member: Codable, Hashable {
    var id: String
    var name: String
}

struct Entry: Codable, Hashable {
    var p: String   // relative, '/'-separated; the first part is the top-level name
    var s: Int64
}

// Splits a byte stream into lines.
struct LineBuffer {
    private var data = Data()
    var count: Int { data.count }

    mutating func append(_ more: Data) { data.append(more) }

    mutating func nextLine() -> Data? {
        guard let newline = data.firstIndex(of: 0x0A) else { return nil }
        let line = data[data.startIndex..<newline]
        data = Data(data[(newline + 1)...])
        return Data(line)
    }

    mutating func takeRest() -> Data {
        defer { data = Data() }
        return data
    }
}

// Speed over the last two seconds.
struct SpeedMeter {
    private var samples: [(time: TimeInterval, bytes: Int64)] = []

    mutating func sample(_ bytes: Int64, at time: TimeInterval = ProcessInfo.processInfo.systemUptime) {
        samples.append((time, bytes))
        while let first = samples.first, time - first.time > 2, samples.count > 2 { samples.removeFirst() }
    }

    var bytesPerSecond: Double {
        guard let first = samples.first, let last = samples.last, last.time - first.time > 0.2 else { return 0 }
        return max(0, Double(last.bytes - first.bytes) / (last.time - first.time))
    }
}

enum Format {
    static func size(_ bytes: Int64) -> String {
        ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file)
    }

    static func speed(_ bytesPerSecond: Double) -> String {
        let mb = bytesPerSecond / 1_000_000
        let mbps = bytesPerSecond * 8 / 1_000_000
        return String(format: mb >= 10 ? "%.0f MB/s · %.0f Mbps" : "%.1f MB/s · %.0f Mbps", mb, mbps)
    }

    static func eta(remaining: Int64, speed: Double) -> String {
        guard speed > 1000 else { return "" }
        let seconds = Double(remaining) / speed
        if seconds < 60 { return "\(max(1, Int(seconds))) s left" }
        if seconds < 3600 { return "\(Int(seconds / 60)) min left" }
        return String(format: "%.1f h left", seconds / 3600)
    }

    static func time(_ ms: Double) -> String {
        let date = Date(timeIntervalSince1970: ms / 1000)
        if Calendar.current.isDateInToday(date) { return date.formatted(date: .omitted, time: .shortened) }
        return date.formatted(.dateTime.day().month(.abbreviated))
    }
}

func nowMs() -> Double { (Date().timeIntervalSince1970 * 1000).rounded() }
