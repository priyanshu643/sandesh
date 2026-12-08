import Foundation
import Network
import Security

// Everything on the network: finding people, delivering messages, serving
// the files this phone offered, and downloading the ones it accepted. All of
// it runs on one queue; the app model hears about it on the main thread.
final class Net {
    static let queue = DispatchQueue(label: "sandesh.net", qos: .userInitiated)

    struct Offer {
        var peer: String
        var entries: [Entry]
        var sources: [URL]
    }

    struct Events {
        var seen: (String, String) -> Void = { _, _ in }
        var gone: (String) -> Void = { _ in }
        var received: (String, String, [String: Any]) -> Void = { _, _, _ in }
        var delivered: (String, String) -> Void = { _, _ in }
        var serveProgress: (String, Int64, Double) -> Void = { _, _, _ in }
        var serveFinished: (String, Bool, String) -> Void = { _, _, _ in }
        var downloadProgress: (String, Int64, Double) -> Void = { _, _, _ in }
        var downloadFinished: (String, Bool, String) -> Void = { _, _, _ in }
        var mediaClosed: (String, String) -> Void = { _, _ in }
        var relayStatus: (String) -> Void = { _ in }
        var tailnetPeer: (String) -> Void = { _ in }
    }

    // A call's frames arrive here, on Net.queue: audio is played straight
    // from this queue, video goes to the screen.
    var mediaFrame: ((_ peer: String, _ call: String, _ type: UInt8, _ data: Data) -> Void)?

    let identity: Identity
    var events = Events()   // set once, before start(); called on the main thread
    var name = "" {
        didSet {
            discovery.name = name
            relay.name = name
        }
    }
    private(set) var port: UInt16 = 0

    private let discovery: Discovery
    private let relay: RelayClient
    private var listener: NWListener?
    private var addresses: [String: (host: String, port: UInt16)] = [:]
    private var outbound: [String: Outbound] = [:]
    private var inbound: [ObjectIdentifier: Inbound] = [:]
    private var downloads: [String: Download] = [:]
    var offers: [String: Offer] = [:]
    private var timeouts: DispatchSourceTimer?

    init(identity: Identity) {
        self.identity = identity
        discovery = Discovery(id: identity.id)
        relay = RelayClient(id: identity.id)
        discovery.onSeen = { [weak self] id, name, host, port in self?.seen(id, name, host, port) }
        discovery.onGone = { [weak self] id in self?.directGone(id) }
        discovery.onTailnet = { [weak self] host in self?.main { self?.events.tailnetPeer(host) } }
        relay.onSeen = { [weak self] id, name, host, port in
            guard let self, !self.discovery.knows(id) else { return }
            self.seen(id, name, host, port)
        }
        relay.onGone = { [weak self] id in
            guard let self, !self.discovery.knows(id) else { return }
            self.gone(id)
        }
        relay.onStatus = { [weak self] status in self?.main { self?.events.relayStatus(status) } }
    }

    // How to reach people: the local network, Tailscale, addresses to probe
    // directly, and a relay. Any or all at once. Call on Net.queue.
    func configure(lan: Bool, tailscale: Bool, targets: [String], relayInfo: RelayClient.Info?, relayOn: Bool) {
        discovery.lan = lan
        discovery.tailscale = tailscale
        discovery.targets = targets
        relay.localPort = port
        relay.configure(relayInfo, on: relayOn)
    }

    // Someone can be reachable directly and through the relay at once.
    // Directly wins; the relay takes over when the direct path goes quiet.
    private func directGone(_ id: String) {
        if relay.knows(id) {
            seen(id, relay.nameOf(id), "127.0.0.1", relay.bridgePort(id))
        } else {
            gone(id)
        }
    }

    func main(_ work: @escaping () -> Void) { DispatchQueue.main.async(execute: work) }

    // Starts (or, after the app was in the background, restarts) the
    // listener and discovery.
    func start() {
        if listener == nil || listener?.state != .ready { listen(ports: [Wire.port, Wire.fallbackPort, 0]) }
        discovery.start()
        if timeouts == nil {
            let timer = DispatchSource.makeTimerSource(queue: Net.queue)
            timer.schedule(deadline: .now() + 2, repeating: 2)
            timer.setEventHandler { [weak self] in self?.checkTimeouts() }
            timer.resume()
            timeouts = timer
        }
    }

    func sleep() {
        discovery.stop(sayBye: true)
        for peer in Array(outbound.keys) { drop(peer) }
    }

    // MARK: TLS

    func parameters() -> NWParameters {
        let tls = NWProtocolTLS.Options()
        let options = tls.securityProtocolOptions
        sec_protocol_options_set_min_tls_protocol_version(options, .TLSv13)
        if let local = sec_identity_create(identity.secIdentity) {
            sec_protocol_options_set_local_identity(options, local)
        }
        // Ask the other side for its certificate too. Certificates are
        // self-signed, so there's no authority to check them against: each
        // side reads the other's fingerprint and compares it with the id it
        // expects instead.
        sec_protocol_options_set_peer_authentication_required(options, true)
        sec_protocol_options_set_verify_block(options, { _, _, complete in complete(true) }, Net.queue)
        let tcp = NWProtocolTCP.Options()
        tcp.noDelay = true
        tcp.enableKeepalive = true
        tcp.keepaliveIdle = 10
        return NWParameters(tls: tls, tcp: tcp)
    }

    static func peerId(_ connection: NWConnection) -> String? {
        guard let metadata = connection.metadata(definition: NWProtocolTLS.definition) as? NWProtocolTLS.Metadata else { return nil }
        var id: String?
        _ = sec_protocol_metadata_access_peer_certificate_chain(metadata.securityProtocolMetadata) { certificate in
            if id == nil {
                let ref = sec_certificate_copy_ref(certificate).takeRetainedValue()
                id = Wire.fingerprint(SecCertificateCopyData(ref) as Data)
            }
        }
        return id
    }

    static func host(_ endpoint: NWEndpoint) -> String? {
        guard case .hostPort(let host, _) = endpoint else { return nil }
        switch host {
        case .ipv4(let address):
            return address.rawValue.map(String.init).joined(separator: ".")
        case .ipv6(let address):
            if let v4 = address.asIPv4 { return v4.rawValue.map(String.init).joined(separator: ".") }
            return nil
        default:
            return nil
        }
    }

    // MARK: Listening

    private func listen(ports: [UInt16]) {
        listener?.cancel()
        guard let first = ports.first else { return }
        let parameters = parameters()
        parameters.allowLocalEndpointReuse = true
        guard let listener = try? NWListener(using: parameters, on: first == 0 ? .any : NWEndpoint.Port(rawValue: first)!) else {
            listen(ports: Array(ports.dropFirst()))
            return
        }
        self.listener = listener
        listener.newConnectionHandler = { [weak self] connection in self?.accept(connection) }
        listener.stateUpdateHandler = { [weak self, weak listener] state in
            guard let self, let listener, self.listener === listener else { return }
            switch state {
            case .ready:
                self.port = listener.port?.rawValue ?? 0
                self.discovery.tcpPort = self.port
                self.relay.localPort = self.port
                self.discovery.probeNow()
            case .failed:
                self.listener = nil
                listener.cancel()
                self.listen(ports: Array(ports.dropFirst()))
            default:
                break
            }
        }
        listener.start(queue: Net.queue)
    }

    private func accept(_ connection: NWConnection) {
        let session = Inbound(connection: connection, net: self)
        inbound[ObjectIdentifier(session)] = session
        session.start()
    }

    fileprivate func closed(_ session: Inbound) { inbound.removeValue(forKey: ObjectIdentifier(session)) }

    // MARK: People

    private func seen(_ id: String, _ name: String, _ host: String, _ port: UInt16) {
        if let old = addresses[id], old.host != host || old.port != port { drop(id) }
        addresses[id] = (host, port)
        main { self.events.seen(id, name) }
    }

    private func gone(_ id: String) {
        addresses.removeValue(forKey: id)
        drop(id)
        main { self.events.gone(id) }
    }

    fileprivate func heard(_ peer: String, name: String, host: String?, port: UInt16, envelope: [String: Any]) {
        if addresses[peer] == nil, let host, port != 0 {
            addresses[peer] = (host, port)
            main { self.events.seen(peer, name) }
        }
        main { self.events.received(peer, name, envelope) }
    }

    // MARK: Sending envelopes

    // Queues an envelope; if it has an "id" the peer acknowledges it and
    // delivered fires. Returns false when the peer's address isn't known.
    @discardableResult
    func send(_ peer: String, _ envelope: [String: Any]) -> Bool {
        guard let address = addresses[peer] else { return false }
        let out: Outbound
        if let existing = outbound[peer] {
            out = existing
        } else {
            out = Outbound(peer: peer, host: address.host, port: address.port, net: self)
            outbound[peer] = out
            out.start()
        }
        if let id = envelope["id"] as? String {
            if out.waiting[id] != nil { return true }
            out.waiting[id] = ProcessInfo.processInfo.systemUptime
        }
        out.write(Wire.encode(envelope))
        return true
    }

    fileprivate func drop(_ peer: String) {
        outbound.removeValue(forKey: peer)?.cancel()
    }

    fileprivate func dropped(_ out: Outbound) {
        if outbound[out.peer] === out { outbound.removeValue(forKey: out.peer) }
    }

    fileprivate func acked(_ peer: String, _ id: String) { main { self.events.delivered(peer, id) } }

    // A message not acknowledged in 15 seconds means the connection died
    // without noticing; drop it so the next send reconnects.
    private func checkTimeouts() {
        let now = ProcessInfo.processInfo.systemUptime
        for (peer, out) in outbound where out.waiting.values.contains(where: { now - $0 > 15 }) { drop(peer) }
    }

    // MARK: Downloads

    struct Job {
        var offer: String
        var peer: String
        var entries: [Entry]
        var targets: [URL]
    }

    func download(_ job: Job) {
        guard let address = addresses[job.peer] else {
            main { self.events.downloadFinished(job.offer, false, "They're offline") }
            return
        }
        downloads[job.offer]?.end(false, "", report: false)
        let download = Download(job: job, host: address.host, port: address.port, net: self)
        downloads[job.offer] = download
        download.start()
    }

    func stopDownload(_ offer: String, reason: String) { downloads[offer]?.end(false, reason) }

    // MARK: Calls

    func openMedia(peer: String, call: String, closed: @escaping () -> Void) -> MediaOut? {
        guard let address = addresses[peer] else { return nil }
        let out = MediaOut(peer: peer, call: call, host: address.host, port: address.port, net: self, closed: closed)
        out.start()
        return out
    }

    fileprivate func mediaEnded(_ peer: String, _ call: String) { main { self.events.mediaClosed(peer, call) } }

    fileprivate func downloadEnded(_ download: Download) {
        if downloads[download.job.offer] === download { downloads.removeValue(forKey: download.job.offer) }
    }
}

// MARK: - One outgoing connection per person, for messages

private final class Outbound {
    let peer: String
    var waiting: [String: TimeInterval] = [:]
    private let connection: NWConnection
    private weak var net: Net?
    private var ready = false
    private var queue: [Data] = []
    private var lines = LineBuffer()
    private var cancelled = false

    init(peer: String, host: String, port: UInt16, net: Net) {
        self.peer = peer
        self.net = net
        connection = NWConnection(host: NWEndpoint.Host(host), port: NWEndpoint.Port(rawValue: port)!, using: net.parameters())
    }

    func start() {
        connection.stateUpdateHandler = { [weak self] state in
            guard let self, let net = self.net else { return }
            switch state {
            case .ready:
                // Whoever answers must hold the key behind the id they announced.
                guard Net.peerId(self.connection) == self.peer else { self.cancel(); net.dropped(self); return }
                self.ready = true
                self.connection.send(content: Wire.encode(["t": "hello", "name": net.name, "port": Int(net.port)]), completion: .idempotent)
                for data in self.queue { self.connection.send(content: data, completion: .idempotent) }
                self.queue.removeAll()
                self.receive()
            case .failed, .cancelled:
                self.cancelled = true
                net.dropped(self)
            case .waiting:
                self.cancel()
                net.dropped(self)
            default:
                break
            }
        }
        connection.start(queue: Net.queue)
    }

    func write(_ data: Data) {
        if ready { connection.send(content: data, completion: .idempotent) } else { queue.append(data) }
    }

    func cancel() {
        guard !cancelled else { return }
        cancelled = true
        connection.cancel()
    }

    private func receive() {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, complete, error in
            guard let self else { return }
            if let data { self.lines.append(data) }
            while let line = self.lines.nextLine() {
                if let object = Wire.decode(line), object["t"] as? String == "ack", let id = object["id"] as? String,
                   self.waiting.removeValue(forKey: id) != nil {
                    self.net?.acked(self.peer, id)
                }
            }
            if complete || error != nil || self.lines.count > 1 << 20 {
                self.cancel()
                self.net?.dropped(self)
            } else {
                self.receive()
            }
        }
    }
}

// MARK: - One incoming connection: messages, or a download of our files

private final class Inbound {
    private static let chunk = 1 << 20
    private static let inFlightLimit = 8

    private let connection: NWConnection
    private weak var net: Net?
    private var peer = "", name = ""
    private var port: UInt16 = 0
    private var hello = false
    private var lines = LineBuffer()
    private var finished = false

    // A call's frames, once the other side says "media"
    private var mediaCall: String?
    private var media = Data()

    // Serving
    private var serving = false
    private var offerId = ""
    private var offer: Net.Offer?
    private var index = 0
    private var offset: Int64 = 0
    private var base: Int64 = 0
    private var sent: Int64 = 0
    private var inFlight = 0
    private var file: FileHandle?
    private var error = ""
    private var meter = SpeedMeter()
    private var ticker: DispatchSourceTimer?

    init(connection: NWConnection, net: Net) {
        self.connection = connection
        self.net = net
    }

    func start() {
        connection.stateUpdateHandler = { [weak self] state in
            guard let self else { return }
            switch state {
            case .ready:
                guard let id = Net.peerId(self.connection), Wire.isPeerId(id) else { self.fail(""); return }
                self.peer = id
                self.receive()
            case .failed, .cancelled:
                self.finish()
            default:
                break
            }
        }
        connection.start(queue: Net.queue)
        Net.queue.asyncAfter(deadline: .now() + 15) { [weak self] in
            if let self, self.peer.isEmpty { self.fail("") }
        }
    }

    private func receive() {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 1 << 20) { [weak self] data, _, complete, error in
            guard let self, !self.finished else { return }
            if let data, !self.serving {
                if self.mediaCall != nil {
                    self.media.append(data)
                    self.parseMedia()
                } else {
                    self.lines.append(data)
                    while !self.serving, !self.finished, self.mediaCall == nil, let line = self.lines.nextLine() {
                        guard let object = Wire.decode(line) else { self.fail(""); return }
                        self.handle(object)
                    }
                    if self.mediaCall != nil {
                        self.media.append(self.lines.takeRest())
                        self.parseMedia()
                    }
                    if self.lines.count > Wire.maxLine { self.fail(""); return }
                }
            }
            if complete || error != nil { self.finish(); return }
            self.receive()
        }
    }

    private func handle(_ object: [String: Any]) {
        let type = object["t"] as? String ?? ""
        if !hello {
            guard type == "hello" else { fail(""); return }
            name = Wire.cleanName(object["name"] as? String ?? "")
            let port = object["port"] as? Int ?? 0
            self.port = port > 0 && port <= 65535 ? UInt16(port) : 0
            hello = true
            return
        }
        if type == "get" { beginServe(object); return }
        if type == "media" {
            // From here on: [type: 1 byte][length: 4 bytes, big-endian][payload].
            guard let call = object["call"] as? String, !call.isEmpty else { fail(""); return }
            mediaCall = String(call.prefix(64))
            return
        }
        net?.heard(peer, name: name, host: Net.host(connection.endpoint), port: port, envelope: object)
        if let id = object["id"] as? String, !id.isEmpty {
            connection.send(content: Wire.encode(["t": "ack", "id": id]), completion: .idempotent)
        }
    }

    private func parseMedia() {
        guard let call = mediaCall else { return }
        while media.count >= 5 {
            let start = media.startIndex
            let length = Int(media[start + 1]) << 24 | Int(media[start + 2]) << 16 | Int(media[start + 3]) << 8 | Int(media[start + 4])
            guard length <= 4 << 20 else { fail(""); return }
            guard media.count >= 5 + length else { return }
            let type = media[start]
            let payload = media.subdata(in: (start + 5)..<(start + 5 + length))
            media = media.count == 5 + length ? Data() : Data(media[(start + 5 + length)...])
            net?.mediaFrame?(peer, call, type, payload)
        }
    }

    private func beginServe(_ object: [String: Any]) {
        offerId = object["offer"] as? String ?? ""
        // Only the person an offer was made to can download it.
        guard let offer = net?.offers[offerId], offer.peer == peer else { fail(""); return }
        let index = object["index"] as? Int ?? -1
        let offset = Wire.int64(object["offset"]) ?? -1
        let count = offer.entries.count
        guard index >= 0, index <= count, offset >= 0,
              index < count ? offset <= offer.entries[index].s : offset == 0 else { fail(""); return }
        self.offer = offer
        self.index = index
        self.offset = offset
        base = offer.entries[..<index].reduce(0) { $0 + $1.s } + offset
        serving = true
        let ticker = DispatchSource.makeTimerSource(queue: Net.queue)
        ticker.schedule(deadline: .now(), repeating: 0.25)
        ticker.setEventHandler { [weak self] in self?.tick() }
        ticker.resume()
        self.ticker = ticker
        pump()
    }

    private func pump() {
        guard serving, !finished, error.isEmpty, let offer else { return }
        while inFlight < Self.inFlightLimit, index < offer.entries.count {
            let entry = offer.entries[index]
            if file == nil {
                if offset == entry.s { index += 1; offset = 0; continue }
                let source = offer.sources[index]
                let size = (try? source.resourceValues(forKeys: [.fileSizeKey]).fileSize).map(Int64.init)
                guard let handle = try? FileHandle(forReadingFrom: source) else { fail("Can't read \(source.lastPathComponent)"); return }
                guard size == entry.s else { fail("\(source.lastPathComponent) changed after it was offered"); return }
                do { try handle.seek(toOffset: UInt64(offset)) } catch { fail("Can't read \(source.lastPathComponent)"); return }
                file = handle
            }
            let want = Int(min(Int64(Self.chunk), entry.s - offset))
            guard let data = try? file?.read(upToCount: want), !data.isEmpty else {
                fail("Can't read \(offer.sources[index].lastPathComponent)")
                return
            }
            offset += Int64(data.count)
            if offset == entry.s {
                try? file?.close()
                file = nil
                index += 1
                offset = 0
            }
            inFlight += 1
            connection.send(content: data, completion: .contentProcessed { [weak self] error in
                guard let self else { return }
                self.inFlight -= 1
                if error != nil { self.fail("Connection lost"); return }
                self.sent += Int64(data.count)
                self.pump()
            })
        }
    }

    private func tick() {
        // A cancel on this side removes the offer; stop streaming it.
        guard net?.offers[offerId] != nil else { fail("Cancelled"); return }
        meter.sample(base + sent)
        let done = base + sent, speed = meter.bytesPerSecond
        let offer = offerId
        net?.main { [net] in net?.events.serveProgress(offer, done, speed) }
    }

    private func fail(_ message: String) {
        if error.isEmpty { error = message.isEmpty ? "Connection lost" : message }
        connection.cancel()
        finish()
    }

    private func finish() {
        guard !finished else { return }
        finished = true
        ticker?.cancel()
        try? file?.close()
        if let call = mediaCall { net?.mediaEnded(peer, call) }
        if serving, let net {
            let complete = error.isEmpty && offer.map { index >= $0.entries.count } == true && inFlight == 0
            let done = base + sent, offer = offerId, message = complete ? "" : (error.isEmpty ? "Connection lost" : error)
            net.main { net.events.serveProgress(offer, done, 0); net.events.serveFinished(offer, complete, message) }
        }
        connection.cancel()
        net?.closed(self)
    }
}

// MARK: - Downloading an accepted offer

private final class Download {
    let job: Net.Job
    private let connection: NWConnection
    private weak var net: Net?
    private var index = 0
    private var offset: Int64 = 0
    private var done: Int64 = 0
    private var file: FileHandle?
    private var meter = SpeedMeter()
    private var ticker: DispatchSourceTimer?
    private var ended = false

    init(job: Net.Job, host: String, port: UInt16, net: Net) {
        self.job = job
        self.net = net
        connection = NWConnection(host: NWEndpoint.Host(host), port: NWEndpoint.Port(rawValue: port)!, using: net.parameters())
    }

    // Where to start: the first file not fully on disk, and how much of it
    // is there as a .part.
    private func resumePoint() {
        let fm = FileManager.default
        done = 0
        for (i, entry) in job.entries.enumerated() {
            let target = job.targets[i]
            if let size = try? fm.attributesOfItem(atPath: target.path)[.size] as? Int64, size == entry.s {
                done += entry.s
                continue
            }
            let part = target.path + ".part"
            var have = (try? fm.attributesOfItem(atPath: part)[.size] as? Int64) ?? 0
            if have > entry.s {
                try? fm.removeItem(atPath: part)
                have = 0
            }
            index = i
            offset = have
            done += have
            return
        }
        index = job.entries.count
        offset = 0
    }

    func start() {
        resumePoint()
        let ticker = DispatchSource.makeTimerSource(queue: Net.queue)
        ticker.schedule(deadline: .now(), repeating: 0.25)
        ticker.setEventHandler { [weak self] in self?.tick() }
        ticker.resume()
        self.ticker = ticker
        guard openCurrent() else { return }
        if index >= job.entries.count { end(true, ""); return }

        connection.stateUpdateHandler = { [weak self] state in
            guard let self, let net = self.net, !self.ended else { return }
            switch state {
            case .ready:
                guard Net.peerId(self.connection) == self.job.peer else {
                    self.end(false, "Someone else answered for this person; not downloading")
                    return
                }
                self.connection.send(content: Wire.encode(["t": "hello", "name": net.name, "port": Int(net.port)]), completion: .idempotent)
                self.connection.send(content: Wire.encode(["t": "get", "offer": self.job.offer, "index": self.index, "offset": self.offset]),
                                     completion: .idempotent)
                self.receive()
            case .waiting(let error), .failed(let error):
                self.end(false, Self.describe(error))
            default:
                break
            }
        }
        connection.start(queue: Net.queue)
        Net.queue.asyncAfter(deadline: .now() + 15) { [weak self] in
            if let self, !self.ended, self.connection.state != .ready { self.end(false, "Couldn't reach them") }
        }
    }

    private static func describe(_ error: NWError) -> String {
        if case .posix(let code) = error, code == .ECONNREFUSED || code == .ETIMEDOUT || code == .EHOSTUNREACH {
            return "Couldn't reach them"
        }
        return "Connection lost"
    }

    // Opens the .part file for the current entry, finishing any that are
    // already complete (empty files, or a .part left whole).
    private func openCurrent() -> Bool {
        let fm = FileManager.default
        while index < job.entries.count {
            let entry = job.entries[index]
            let target = job.targets[index]
            let part = URL(fileURLWithPath: target.path + ".part")
            do {
                try fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
            } catch {
                end(false, "Can't create the folder for \(target.lastPathComponent)")
                return false
            }
            if offset == entry.s {
                if !fm.fileExists(atPath: part.path) { fm.createFile(atPath: part.path, contents: nil) }
                do { try fm.moveItem(at: part, to: target) } catch {
                    end(false, "Can't finish \(target.lastPathComponent): something with that name is already there")
                    return false
                }
                index += 1
                offset = 0
                continue
            }
            if offset == 0 { fm.createFile(atPath: part.path, contents: nil) }
            guard let handle = try? FileHandle(forWritingTo: part) else {
                end(false, "Can't write \(target.lastPathComponent)")
                return false
            }
            do {
                try handle.truncate(atOffset: UInt64(offset))
                try handle.seekToEnd()
            } catch {
                end(false, "Can't write \(target.lastPathComponent)")
                return false
            }
            file = handle
            return true
        }
        return true
    }

    private func receive() {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 4 << 20) { [weak self] data, _, complete, error in
            guard let self, !self.ended else { return }
            if let data, !data.isEmpty { self.consume(data) }
            if self.ended { return }
            if complete || error != nil {
                if self.index >= self.job.entries.count { self.end(true, "") } else { self.end(false, "Connection lost") }
                return
            }
            self.receive()
        }
    }

    private func consume(_ data: Data) {
        var rest = data[...]
        while !rest.isEmpty, !ended {
            guard index < job.entries.count else { end(false, "They sent more than they offered"); return }
            let entry = job.entries[index]
            let take = Int(min(Int64(rest.count), entry.s - offset))
            let piece = rest.prefix(take)
            do { try file?.write(contentsOf: piece) } catch {
                end(false, "Can't write \(job.targets[index].lastPathComponent): the phone may be full")
                return
            }
            rest = rest.dropFirst(take)
            offset += Int64(take)
            done += Int64(take)
            if offset == entry.s {
                try? file?.close()
                file = nil
                guard openCurrent() else { return }
            }
        }
        if !ended, index >= job.entries.count { end(true, "") }
    }

    private func tick() {
        meter.sample(done)
        let offer = job.offer, done = self.done, speed = meter.bytesPerSecond
        net?.main { [net] in net?.events.downloadProgress(offer, done, speed) }
    }

    func end(_ ok: Bool, _ error: String, report: Bool = true) {
        guard !ended else { return }
        ended = true
        ticker?.cancel()
        try? file?.close()
        file = nil
        connection.cancel()
        let offer = job.offer, done = self.done
        if let net {
            if report { net.main { net.events.downloadProgress(offer, done, 0); net.events.downloadFinished(offer, ok, error) } }
            net.downloadEnded(self)
        }
    }
}

// MARK: - Our half of a call: what we record, to them

final class MediaOut {
    private let peer: String
    private let call: String
    private let connection: NWConnection
    private weak var net: Net?
    private let closed: () -> Void
    private var ready = false
    private var pending = 0
    private var videoPending = 0
    private var done = false

    init(peer: String, call: String, host: String, port: UInt16, net: Net, closed: @escaping () -> Void) {
        self.peer = peer
        self.call = call
        self.net = net
        self.closed = closed
        let parameters = net.parameters()
        parameters.serviceClass = .interactiveVoice
        connection = NWConnection(host: NWEndpoint.Host(host), port: NWEndpoint.Port(rawValue: port)!, using: parameters)
    }

    func start() {
        connection.stateUpdateHandler = { [weak self] state in
            guard let self, let net = self.net else { return }
            switch state {
            case .ready:
                guard Net.peerId(self.connection) == self.peer else { self.close(); return }
                self.connection.send(content: Wire.encode(["t": "hello", "name": net.name, "port": Int(net.port)]), completion: .idempotent)
                self.connection.send(content: Wire.encode(["t": "media", "call": self.call]), completion: .idempotent)
                self.ready = true
            case .failed, .cancelled:
                self.finish()
            case .waiting:
                self.close()
            default:
                break
            }
        }
        connection.start(queue: Net.queue)
    }

    // From any thread. Video is dropped while the link is backed up, so it
    // never delays the audio behind it.
    func send(_ type: UInt8, _ data: Data) {
        Net.queue.async { [weak self] in
            guard let self, self.ready, !self.done else { return }
            // At most two pictures in flight: anything more only adds delay.
            let video = type == 2   // only pictures can be dropped; sound and input always go
            if video && (self.videoPending >= 2 || self.pending > 12) { return }
            var frame = Data([type])
            withUnsafeBytes(of: UInt32(data.count).bigEndian) { frame.append(contentsOf: $0) }
            frame.append(data)
            self.pending += 1
            if video { self.videoPending += 1 }
            self.connection.send(content: frame, completion: .contentProcessed { [weak self] _ in
                self?.pending -= 1
                if video { self?.videoPending -= 1 }
            })
        }
    }

    func close() {
        Net.queue.async { [weak self] in
            guard let self else { return }
            self.connection.cancel()
            self.finish()
        }
    }

    private func finish() {
        guard !done else { return }
        done = true
        DispatchQueue.main.async(execute: closed)
    }
}
