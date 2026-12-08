import Darwin
import Foundation

// Finds Sandesh users on the same Wi-Fi. The Linux app broadcasts beacons,
// but iOS only lets apps with a special Apple permission send or hear
// broadcasts. So every two seconds the phone sends a small "probe" straight
// to each address on its network instead; every Sandesh that hears one
// answers with a beacon to the phone, and also learns about the phone from
// the probe. A person not heard from for seven seconds is gone.
//
// Runs on Net.queue.
final class Discovery {
    var onSeen: ((_ id: String, _ name: String, _ host: String, _ port: UInt16) -> Void)?
    var onGone: ((_ id: String) -> Void)?

    var name = ""
    var tcpPort: UInt16 = 0
    // Which ways to find people: probes on the local network, Tailscale's
    // 100.64.0.0/10, and addresses to probe directly every two seconds.
    // Anything heard from a way that's off is ignored, unless it comes
    // from one of the direct addresses.
    var lan = true
    var tailscale = true
    var targets: [String] = []
    var onTailnet: ((String) -> Void)?

    func knows(_ peer: String) -> Bool { sightings[peer] != nil }
    private let id: String
    private var socket: Int32 = -1
    private var reader: DispatchSourceRead?
    private var timer: DispatchSourceTimer?
    private var sightings: [String: (name: String, host: String, port: UInt16, last: TimeInterval)] = [:]

    init(id: String) { self.id = id }

    func start() {
        stop(sayBye: false)
        let fd = Darwin.socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)
        guard fd >= 0 else { return }
        var yes: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, socklen_t(MemoryLayout<Int32>.size))
        setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, socklen_t(MemoryLayout<Int32>.size))
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, socklen_t(MemoryLayout<Int32>.size))
        var address = sockaddr_in()
        address.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        address.sin_family = sa_family_t(AF_INET)
        address.sin_port = Wire.port.bigEndian
        address.sin_addr = in_addr(s_addr: INADDR_ANY)
        let bound = withUnsafePointer(to: &address) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) }
        }
        guard bound == 0 else { close(fd); return }
        _ = fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK)
        socket = fd

        let reader = DispatchSource.makeReadSource(fileDescriptor: fd, queue: Net.queue)
        reader.setEventHandler { [weak self] in self?.read() }
        reader.setCancelHandler { close(fd) }
        reader.resume()
        self.reader = reader

        let timer = DispatchSource.makeTimerSource(queue: Net.queue)
        timer.schedule(deadline: .now(), repeating: 2)
        timer.setEventHandler { [weak self] in
            self?.probe()
            self?.expire()
        }
        timer.resume()
        self.timer = timer
    }

    func stop(sayBye: Bool) {
        if sayBye, socket >= 0 {
            let bye = packet("bye")
            for sighting in sightings.values { send(bye, to: sighting.host) }
            for target in targets { send(bye, to: target) }
        }
        timer?.cancel()
        timer = nil
        reader?.cancel()
        reader = nil
        socket = -1
        for id in sightings.keys { onGone?(id) }
        sightings.removeAll()
    }

    func probeNow() { probe() }

    private func packet(_ type: String) -> Data {
        Wire.encode(["app": "sandesh", "v": Wire.version, "t": type, "id": id, "name": name, "port": Int(tcpPort)])
    }

    private func probe() {
        guard socket >= 0, !name.isEmpty, tcpPort != 0 else { return }
        let data = packet("probe")
        var sent = Set<UInt32>()
        for network in lan ? Self.networks() : [] {
            // A /24 is 254 tiny packets. Bigger networks get the /24 around
            // this phone's own address, which is where people almost always are.
            var mask = network.mask
            if mask.nonzeroBitCount < 22 { mask = 0xFFFF_FF00 }
            let base = network.address & mask
            let broadcast = base | ~mask
            send(data, toIPv4: broadcast) // works only where iOS allows it; harmless otherwise
            var host = base &+ 1
            while host < broadcast {
                if host != network.address, sent.insert(host).inserted { send(data, toIPv4: host) }
                host &+= 1
            }
        }
        var asked = Set<String>()
        for sighting in sightings.values where asked.insert(sighting.host).inserted { send(data, to: sighting.host) }
        for target in targets where asked.insert(target).inserted { send(data, to: target) }
    }

    private func read() {
        var buffer = [UInt8](repeating: 0, count: 4096)
        while true {
            var from = sockaddr_in()
            var length = socklen_t(MemoryLayout<sockaddr_in>.size)
            let count = withUnsafeMutablePointer(to: &from) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    recvfrom(socket, &buffer, buffer.count, 0, $0, &length)
                }
            }
            if count <= 0 { return }
            let host = Self.string(UInt32(bigEndian: from.sin_addr.s_addr))
            handle(Data(buffer[0..<count]), from: host)
        }
    }

    private func handle(_ data: Data, from host: String) {
        guard let object = Wire.decode(data), object["app"] as? String == "sandesh",
              let peer = object["id"] as? String, peer != id, Wire.isPeerId(peer) else { return }
        if !targets.contains(host) && !(Self.isTailnet(host) ? tailscale : lan) { return }
        let type = object["t"] as? String ?? ""
        if type == "bye" {
            if sightings.removeValue(forKey: peer) != nil { onGone?(peer) }
            return
        }
        if type == "probe", !name.isEmpty, tcpPort != 0 { send(packet("beacon"), to: host) }
        let name = Wire.cleanName(object["name"] as? String ?? "")
        guard !name.isEmpty, let port = object["port"] as? Int, port > 0, port <= 65535 else { return }
        let now = ProcessInfo.processInfo.systemUptime
        let old = sightings[peer]
        // Heard over two paths (Wi-Fi and Tailscale)? Stick to the local
        // network, and only switch when the current path goes quiet.
        if let old, old.host != host {
            let better = Self.isTailnet(old.host) && !Self.isTailnet(host)
            let stale = now - old.last > 5
            if !better && !stale { return }
        }
        sightings[peer] = (name, host, UInt16(port), now)
        if old == nil || old!.name != name || old!.host != host || old!.port != UInt16(port) {
            if Self.isTailnet(host) { onTailnet?(host) }
            onSeen?(peer, name, host, UInt16(port))
        }
    }

    private func expire() {
        let now = ProcessInfo.processInfo.systemUptime
        for (peer, sighting) in sightings where now - sighting.last > 7 {
            sightings.removeValue(forKey: peer)
            onGone?(peer)
        }
    }

    private func send(_ data: Data, to host: String) {
        var address = in_addr()
        if inet_pton(AF_INET, host, &address) == 1 { send(data, toIPv4: UInt32(bigEndian: address.s_addr)) }
    }

    private func send(_ data: Data, toIPv4 host: UInt32) {
        guard socket >= 0 else { return }
        var address = sockaddr_in()
        address.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        address.sin_family = sa_family_t(AF_INET)
        address.sin_port = Wire.port.bigEndian
        address.sin_addr = in_addr(s_addr: host.bigEndian)
        data.withUnsafeBytes { bytes in
            withUnsafePointer(to: &address) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    _ = sendto(socket, bytes.baseAddress, data.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
        }
    }

    // The phone's IPv4 networks: Wi-Fi (en*) and its own hotspot (bridge*).
    static func networks() -> [(address: UInt32, mask: UInt32)] {
        var result: [(UInt32, UInt32)] = []
        var list: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&list) == 0 else { return [] }
        defer { freeifaddrs(list) }
        var cursor = list
        while let entry = cursor?.pointee {
            defer { cursor = entry.ifa_next }
            let name = String(cString: entry.ifa_name)
            let flags = Int32(entry.ifa_flags)
            guard name.hasPrefix("en") || name.hasPrefix("bridge"),
                  flags & IFF_UP != 0, flags & IFF_RUNNING != 0, flags & IFF_LOOPBACK == 0,
                  let address = entry.ifa_addr, address.pointee.sa_family == sa_family_t(AF_INET),
                  let netmask = entry.ifa_netmask else { continue }
            let ip = address.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { UInt32(bigEndian: $0.pointee.sin_addr.s_addr) }
            let mask = netmask.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { UInt32(bigEndian: $0.pointee.sin_addr.s_addr) }
            if ip >> 16 == 0xA9FE { continue } // 169.254: no real network here
            result.append((ip, mask))
        }
        return result
    }

    static func isTailnet(_ host: String) -> Bool {
        let parts = host.split(separator: ".").compactMap { Int($0) }
        return parts.count == 4 && parts[0] == 100 && (64...127).contains(parts[1])
    }

    static func string(_ ip: UInt32) -> String {
        "\(ip >> 24 & 0xFF).\(ip >> 16 & 0xFF).\(ip >> 8 & 0xFF).\(ip & 0xFF)"
    }
}
