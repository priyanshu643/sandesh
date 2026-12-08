import Foundation
import Network
import Security

// Reaching people on other networks through a relay server (relay/ in the
// repository). One connection stays open to say who's online. Everyone
// online there gets a small local listener ("bridge") on 127.0.0.1:
// connecting to it asks the relay to join us to that person, and then the
// bytes go both ways. So the rest of Sandesh treats them like anyone else,
// and its own TLS still runs end to end, through the relay. Their
// connections to us arrive the same way, on our own listening port.
//
// Runs on Net.queue.
final class RelayClient {
    struct Info: Equatable {
        var host: String
        var port: UInt16
        var key: String
        var pin: String

        // sandesh://relay?host=…&port=…&key=…&pin=…
        static func parse(_ link: String) -> Info? {
            guard let parts = URLComponents(string: link.trimmingCharacters(in: .whitespacesAndNewlines)),
                  parts.scheme == "sandesh", parts.host == "relay" else { return nil }
            func item(_ name: String) -> String { parts.queryItems?.first { $0.name == name }?.value ?? "" }
            let info = Info(host: item("host"), port: UInt16(item("port")) ?? 0, key: item("key"), pin: item("pin").lowercased())
            if info.host.isEmpty || info.port == 0 || info.key.isEmpty || info.pin.count != 64 { return nil }
            return info
        }
    }

    var onSeen: ((_ id: String, _ name: String, _ host: String, _ port: UInt16) -> Void)?
    var onGone: ((_ id: String) -> Void)?
    var onStatus: ((String) -> Void)?
    var name = "" {
        didSet { if registered { send(["t": "name", "name": name]) } }
    }
    var localPort: UInt16 = 0

    private struct Bridge {
        var listener: NWListener
        var name: String
        var port: UInt16 = 0
    }

    private let id: String
    private var info: Info?
    private var on = false
    private var control: NWConnection?
    private var generation = 0
    private var registered = false
    private var bridges: [String: Bridge] = [:]
    private var ping: DispatchSourceTimer?
    private var backoff: Double = 2
    private var problem = ""

    init(id: String) { self.id = id }

    func knows(_ peer: String) -> Bool { (bridges[peer]?.port ?? 0) != 0 }
    func bridgePort(_ peer: String) -> UInt16 { bridges[peer]?.port ?? 0 }
    func nameOf(_ peer: String) -> String { bridges[peer]?.name ?? "" }

    func configure(_ info: Info?, on: Bool) {
        if info == self.info && on == self.on { return }
        stop()
        self.info = info
        self.on = on && info != nil
        backoff = 2
        if self.on { start() } else { onStatus?("") }
    }

    // TLS to the relay, checked against the certificate pinned in the link.
    private func parameters(pin: String) -> NWParameters {
        let tls = NWProtocolTLS.Options()
        sec_protocol_options_set_verify_block(tls.securityProtocolOptions, { _, trust, complete in
            let secTrust = sec_trust_copy_ref(trust).takeRetainedValue()
            var matches = false
            if let chain = SecTrustCopyCertificateChain(secTrust) as? [SecCertificate], let first = chain.first {
                matches = Wire.fingerprint(SecCertificateCopyData(first) as Data) == pin
            }
            complete(matches)
        }, Net.queue)
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true
        tcp.enableKeepalive = true
        return NWParameters(tls: tls, tcp: tcp)
    }

    // A connection to the relay that sends `hello` once it's up.
    private func open(_ info: Info, hello: [String: Any], failed: @escaping () -> Void) -> NWConnection {
        let connection = NWConnection(host: NWEndpoint.Host(info.host), port: NWEndpoint.Port(rawValue: info.port)!,
                                      using: parameters(pin: info.pin))
        var sent = false
        connection.stateUpdateHandler = { state in
            switch state {
            case .ready:
                if !sent {
                    sent = true
                    connection.send(content: Wire.encode(hello), completion: .idempotent)
                }
            case .failed, .cancelled:
                failed()
            case .waiting:
                connection.cancel()
            default:
                break
            }
        }
        connection.start(queue: Net.queue)
        return connection
    }

    private func start() {
        guard on, let info, control == nil else { return }
        generation += 1
        let mine = generation
        registered = false
        problem = ""
        onStatus?("Connecting to \(info.host)…")
        let connection = open(info, hello: ["t": "register", "v": 1, "key": info.key, "id": id, "name": name]) { [weak self] in
            guard let self, self.generation == mine else { return }
            self.lost()
        }
        control = connection
        readLines(connection, buffer: Data()) { [weak self] object in
            guard let self, self.generation == mine else { return }
            self.handle(object)
        }
    }

    private func stop() {
        generation += 1
        ping?.cancel()
        ping = nil
        control?.cancel()
        control = nil
        registered = false
        for peer in Array(bridges.keys) { offline(peer) }
    }

    private func lost() {
        control?.cancel()
        control = nil
        ping?.cancel()
        ping = nil
        registered = false
        for peer in Array(bridges.keys) { offline(peer) }
        guard on else { return }
        onStatus?(problem.isEmpty ? "Can't reach the relay; trying again" : "Can't reach the relay: \(problem)")
        let mine = generation
        Net.queue.asyncAfter(deadline: .now() + backoff) { [weak self] in
            guard let self, self.generation == mine else { return }
            self.start()
        }
        backoff = min(backoff * 2, 60)
    }

    private func send(_ object: [String: Any]) {
        control?.send(content: Wire.encode(object), completion: .idempotent)
    }

    private func readLines(_ connection: NWConnection, buffer: Data, line: @escaping ([String: Any]) -> Void) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, complete, error in
            var buffer = buffer
            if let data { buffer.append(data) }
            while let newline = buffer.firstIndex(of: 0x0A) {
                let text = buffer[buffer.startIndex..<newline]
                buffer = Data(buffer[(newline + 1)...])
                if let object = Wire.decode(Data(text)) { line(object) }
            }
            if complete || error != nil || buffer.count > 1 << 20 {
                connection.cancel()
                return
            }
            self?.readLines(connection, buffer: buffer, line: line)
        }
    }

    // One line, and whatever came after it.
    private func readLine(_ connection: NWConnection, buffer: Data = Data(), done: @escaping (Data?, Data) -> Void) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, complete, error in
            var buffer = buffer
            if let data { buffer.append(data) }
            if let newline = buffer.firstIndex(of: 0x0A) {
                done(Data(buffer[buffer.startIndex..<newline]), Data(buffer[(newline + 1)...]))
                return
            }
            if complete || error != nil || buffer.count > 4096 {
                done(nil, Data())
                return
            }
            self?.readLine(connection, buffer: buffer, done: done)
        }
    }

    private func handle(_ object: [String: Any]) {
        switch object["t"] as? String ?? "" {
        case "peers":
            registered = true
            backoff = 2
            startPing()
            // The name may have been set after this connection started.
            if !name.isEmpty { send(["t": "name", "name": name]) }
            for case let peer as [String: Any] in object["peers"] as? [Any] ?? [] {
                if let id = peer["id"] as? String { online(id, peer["name"] as? String ?? "") }
            }
            status()
        case "online":
            if let id = object["id"] as? String { online(id, object["name"] as? String ?? "") }
            status()
        case "offline":
            if let id = object["id"] as? String { offline(id) }
            status()
        case "incoming":
            if let session = object["session"] as? String { incoming(session) }
        case "error":
            problem = object["why"] as? String == "key" ? "the relay doesn't know this link's key" : object["why"] as? String ?? ""
            control?.cancel()
        default:
            break
        }
    }

    private func startPing() {
        ping?.cancel()
        let timer = DispatchSource.makeTimerSource(queue: Net.queue)
        timer.schedule(deadline: .now() + 20, repeating: 20)
        timer.setEventHandler { [weak self] in self?.send(["t": "ping"]) }
        timer.resume()
        ping = timer
    }

    private func status() {
        guard let host = info?.host else { return }
        let n = bridges.count
        onStatus?(n == 0 ? "Connected to \(host) · nobody else there yet"
                  : n == 1 ? "Connected to \(host) · 1 person there" : "Connected to \(host) · \(n) people there")
    }

    private func online(_ peer: String, _ rawName: String) {
        let name = Wire.cleanName(rawName)
        guard peer != id, Wire.isPeerId(peer), !name.isEmpty else { return }
        if var bridge = bridges[peer] {
            bridge.name = name
            bridges[peer] = bridge
            if bridge.port != 0 { onSeen?(peer, name, "127.0.0.1", bridge.port) }
            return
        }
        let parameters = NWParameters.tcp
        parameters.acceptLocalOnly = true
        parameters.requiredLocalEndpoint = NWEndpoint.hostPort(host: "127.0.0.1", port: .any)
        guard let listener = try? NWListener(using: parameters) else { return }
        bridges[peer] = Bridge(listener: listener, name: name)
        listener.newConnectionHandler = { [weak self] local in self?.outgoing(peer, local) }
        listener.stateUpdateHandler = { [weak self, weak listener] state in
            guard let self, let listener, case .ready = state, var bridge = self.bridges[peer],
                  bridge.listener === listener, let port = listener.port?.rawValue else { return }
            bridge.port = port
            self.bridges[peer] = bridge
            self.onSeen?(peer, bridge.name, "127.0.0.1", port)
        }
        listener.start(queue: Net.queue)
    }

    private func offline(_ peer: String) {
        guard let bridge = bridges.removeValue(forKey: peer) else { return }
        bridge.listener.cancel()
        if bridge.port != 0 { onGone?(peer) }
    }

    // Something here connected to their bridge: ask the relay for them.
    private func outgoing(_ peer: String, _ local: NWConnection) {
        guard let info else { local.cancel(); return }
        local.start(queue: Net.queue)
        let remote = open(info, hello: ["t": "connect", "v": 1, "key": info.key, "from": id, "to": peer,
                                        "session": UUID().uuidString.lowercased()]) { local.cancel() }
        readLine(remote) { [weak self] line, rest in
            guard let line, Wire.decode(line)?["t"] as? String == "ok" else {
                remote.cancel()
                local.cancel()
                return
            }
            self?.join(local, remote, leftover: rest)
        }
    }

    // They want to reach us: meet them at the relay and hand the connection
    // to our own listener, as if they'd connected to it directly.
    private func incoming(_ session: String) {
        guard let info, !session.isEmpty, session.count <= 64, localPort != 0,
              let port = NWEndpoint.Port(rawValue: localPort) else { return }
        let remote = open(info, hello: ["t": "accept", "v": 1, "key": info.key, "session": session]) {}
        readLine(remote) { [weak self] line, rest in
            guard let line, Wire.decode(line)?["t"] as? String == "ok" else {
                remote.cancel()
                return
            }
            let local = NWConnection(host: "127.0.0.1", port: port, using: .tcp)
            local.stateUpdateHandler = { [weak self] state in
                switch state {
                case .ready: self?.join(local, remote, leftover: rest)
                case .failed, .waiting: local.cancel(); remote.cancel()
                default: break
                }
            }
            local.start(queue: Net.queue)
        }
    }

    // What one reads, the other writes, until either side closes. `leftover`
    // came from `remote` already and goes to `local` first.
    private func join(_ local: NWConnection, _ remote: NWConnection, leftover: Data) {
        var closed = false
        let close = {
            if closed { return }
            closed = true
            local.cancel()
            remote.cancel()
        }
        if !leftover.isEmpty { local.send(content: leftover, completion: .idempotent) }
        pump(from: local, to: remote, close: close)
        pump(from: remote, to: local, close: close)
    }

    private func pump(from: NWConnection, to: NWConnection, close: @escaping () -> Void) {
        from.receive(minimumIncompleteLength: 1, maximumLength: 256 * 1024) { [weak self] data, _, complete, error in
            if let data, !data.isEmpty {
                to.send(content: data, completion: .contentProcessed { sendError in
                    if sendError != nil || complete { close(); return }
                    self?.pump(from: from, to: to, close: close)
                })
                return
            }
            if complete || error != nil { close(); return }
            self?.pump(from: from, to: to, close: close)
        }
    }
}
