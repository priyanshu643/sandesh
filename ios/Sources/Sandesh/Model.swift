import CryptoKit
import Foundation
import Observation
import PhotosUI
import SwiftUI
import UIKit

// What the screens are in the middle of: typing, picking, a sheet open.
// Kept here rather than in SwiftUI's @State, whose macro can't run in the
// Linux toolchain that builds this app.
@MainActor
@Observable
final class UIState {
    var onboardingName = ""
    var accountName = ""
    var drafts: [String: String] = [:]
    var attachOpen = false
    var pickingFiles = false
    var pickingFolder = false
    var pickingPhotos = false
    var photos: [PhotosPickerItem] = []
    var preparing = false
    var tab = "chats"
    var chatPath: [String] = []
    var groupPath: [String] = []
    var newGroupOpen = false
    var newGroupName = ""
    var newGroupPicked: Set<String> = []
    var addingTo: String?
    var leaving: String?
    var blocking: String?
    var deletingChat: String?
    var showingCode: String?
    var miniOffset = CGSize.zero
    var miniDrag = CGSize.zero
    var relayDraft = ""
    var addressDraft = ""
    var connectionsProblem: String?
}

// A person, or a group (with its members, and when the list last changed so
// the newest wins).
struct Peer: Codable, Identifiable, Hashable {
    var id: String
    var name: String
    var lastText = ""
    var lastTime: Double = 0
    var unread = 0
    var group: Bool? = nil
    var members: [Member]? = nil
    var rev: Double? = nil
    var blocked: Bool? = nil

    var isGroup: Bool { group == true }
    var isBlocked: Bool { blocked == true }
}

struct Message: Codable, Identifiable, Hashable {
    var id: String
    var out: Bool
    var text = ""
    var ts: Double
    var status: String            // pending, sent, received
    var offer: String? = nil      // set for a file message
    var from: String? = nil       // who sent it, in a group
    var kind: String? = nil       // "note" for "Lavi created the group", "deleted" once unsent
    var offers: [String]? = nil   // a file sent to a group: one offer per member
    var waiting: [String]? = nil  // group members it hasn't reached yet

    var isNote: Bool { kind == "note" }
    var isDeleted: Bool { kind == "deleted" }
}

struct Transfer: Codable, Identifiable, Hashable {
    var id: String
    var peer: String
    var peerName: String
    var name: String
    var out: Bool
    var entries: [Entry]
    var total: Int64
    var done: Int64 = 0
    var state: String         // incoming, waiting, active, paused, done, declined, cancelled, failed
    var error = ""
    var ts: Double
    var targets: [String]? = nil   // received files, relative to Documents
    var group: String? = nil
    var groupName: String? = nil

    var isFinal: Bool { ["done", "declined", "cancelled"].contains(state) }
    var fraction: Double { total > 0 ? min(1, Double(done) / Double(total)) : (state == "done" ? 1 : 0) }
    var topTarget: String? { targets?.first.flatMap { $0.split(separator: "/").first.map(String.init) } }
    var who: String { groupName.map { "\(peerName) in \($0)" } ?? peerName }
}

// Everything lives in the app's own folder: profile.json, peers.json,
// chats/<id>.json and transfers.json. Received files go to Documents, which
// the Files app shows as On My iPhone › Sandesh.
final class Store {
    let root: URL
    let documents: URL

    init() {
        let fm = FileManager.default
        root = fm.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("sandesh")
        documents = fm.urls(for: .documentDirectory, in: .userDomainMask)[0]
        try? fm.createDirectory(at: root.appendingPathComponent("chats"), withIntermediateDirectories: true)
        try? fm.createDirectory(at: documents, withIntermediateDirectories: true)
    }

    func read<T: Decodable>(_ type: T.Type, _ name: String) -> T? {
        guard let data = try? Data(contentsOf: root.appendingPathComponent(name)) else { return nil }
        return try? JSONDecoder().decode(type, from: data)
    }

    func write<T: Encodable>(_ value: T, _ name: String) {
        guard let data = try? JSONEncoder().encode(value) else { return }
        try? data.write(to: root.appendingPathComponent(name), options: .atomic)
    }

    func remove(_ name: String) {
        try? FileManager.default.removeItem(at: root.appendingPathComponent(name))
    }
}

struct Settings: Codable {
    var name = ""
    var background: Bool? = nil   // keep running in the background (on unless turned off)
    var announced: String? = nil  // the newest version we've told you about
    // How to reach people; any or all at once. Optional so older files still load.
    var lan: Bool? = nil
    var tailscale: Bool? = nil
    var relayLink: String? = nil
    var relayOn: Bool? = nil
    var addresses: [String]? = nil
    var tailnet: [String]? = nil   // Tailscale addresses Sandesh was found on, to look again
}

@MainActor
@Observable
final class AppModel {
    static let shared = AppModel()

    let ui = UIState()
    let call = CallManager()
    let live = LiveManager()
    var myName = ""
    var peers: [String: Peer] = [:]
    var online: Set<String> = []
    var chats: [String: [Message]] = [:]
    var transfers: [Transfer] = []
    var speeds: [String: Double] = [:]
    var problem: String?
    var current: String?          // the chat on screen
    var keepAwake = true
    var update: (version: String, url: String)?
    var active = true
    // Connections
    var lanOn = true
    var tailscaleOn = true
    var relayLink = ""
    var relayOn = false
    var addresses: [String] = []
    var tailnet: [String] = []
    var relayStatus = ""
    let remote = RemoteManager()

    @ObservationIgnored let store = Store()
    @ObservationIgnored private var net: Net?
    @ObservationIgnored private var settings = Settings()
    @ObservationIgnored private let keeper = BackgroundKeeper()
    @ObservationIgnored private var attempts: [String: Int] = [:]
    @ObservationIgnored private var userStop: [String: String] = [:]
    @ObservationIgnored private var scopes: [String: [URL]] = [:]     // security-scoped picks per offer
    @ObservationIgnored private var outboxes: [String: URL] = [:]     // photo copies per offer
    @ObservationIgnored private var pendingTimer: Timer?
    @ObservationIgnored private var saveTimer: Timer?
    @ObservationIgnored private var lastUpdateCheck: Date?

    var myId: String { net?.identity.id ?? "" }

    var people: [Peer] { sorted(peers.values.filter { !$0.isGroup }) }
    var groups: [Peer] { sorted(peers.values.filter(\.isGroup)) }

    private func sorted(_ list: [Peer]) -> [Peer] {
        list.sorted {
            let a = online.contains($0.id), b = online.contains($1.id)
            if a != b && !$0.isGroup { return a }
            if $0.lastTime != $1.lastTime { return $0.lastTime > $1.lastTime }
            return $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending
        }
    }

    var incomingCount: Int { transfers.filter { $0.state == "incoming" }.count }
    var unreadPeople: Int { peers.values.filter { !$0.isGroup }.reduce(0) { $0 + $1.unread } }
    var unreadGroups: Int { peers.values.filter(\.isGroup).reduce(0) { $0 + $1.unread } }

    init() {
        if let saved = store.read(Settings.self, "settings.json") {
            settings = saved
        } else if let profile = store.read([String: String].self, "profile.json") {
            settings.name = profile["name"] ?? ""
        }
        myName = settings.name
        keepAwake = settings.background ?? true
        lanOn = settings.lan ?? true
        tailscaleOn = settings.tailscale ?? true
        relayLink = settings.relayLink ?? ""
        relayOn = settings.relayOn ?? false
        addresses = settings.addresses ?? []
        tailnet = settings.tailnet ?? []
        for peer in store.read([Peer].self, "peers.json") ?? [] { peers[peer.id] = peer }
        transfers = store.read([Transfer].self, "transfers.json") ?? []
        // Offers from this phone can't be served after a restart (the picked
        // files are no longer open), and downloads wait for a tap.
        for i in transfers.indices where !transfers[i].isFinal {
            if transfers[i].out {
                transfers[i].state = "failed"
                transfers[i].error = "Sandesh was closed. Send it again."
            } else if transfers[i].state == "active" {
                transfers[i].state = "paused"
            }
        }
        do {
            let identity = try Identity.load(directory: store.root.appendingPathComponent("identity"))
            let net = Net(identity: identity)
            net.events = events()
            net.name = myName
            let call = self.call
            let live = self.live
            let remote = self.remote
            net.mediaFrame = { peer, id, type, data in
                call.frame(peer, id, type, data)
                live.frame(peer, id, type, data)
                remote.frame(peer, id, type, data)
            }
            self.net = net
        } catch {
            problem = error.localizedDescription
        }
        setUpCalls()
        setUpLive()
        setUpRemote()
        Notifier.shared.onOpen = { [weak self] chat in MainActor.assumeIsolated { self?.show(chat) } }
        Notifier.shared.shouldShowInForeground = { [weak self] chat in
            MainActor.assumeIsolated { self.map { !$0.active || $0.current != chat } ?? true }
        }
        pendingTimer = Timer.scheduledTimer(withTimeInterval: 3, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.flushAll() }
        }
    }

    // MARK: Lifecycle

    func wake() {
        active = true
        keeper.stop()
        if let net { Net.queue.async { net.start() } }
        applyConnections()
        if let current { Notifier.shared.clear(chat: current) }
        checkForUpdate()
    }

    // MARK: Connections

    func setLan(_ on: Bool) { lanOn = on; settings.lan = on; connectionsChanged() }
    func setTailscale(_ on: Bool) { tailscaleOn = on; settings.tailscale = on; connectionsChanged() }

    func setRelayOn(_ on: Bool) {
        guard !on || RelayClient.Info.parse(relayLink) != nil else { return }
        relayOn = on
        settings.relayOn = on
        connectionsChanged()
    }

    // An error to show, or nil when it worked.
    func setRelayLink(_ raw: String) -> String? {
        let link = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if link.isEmpty {
            relayLink = ""
            relayOn = false
        } else {
            guard RelayClient.Info.parse(link) != nil else {
                return "That isn't a relay link. It starts with sandesh://relay? and comes from the relay when it starts."
            }
            relayLink = link
            relayOn = true
        }
        settings.relayLink = relayLink
        settings.relayOn = relayOn
        connectionsChanged()
        return nil
    }

    func addAddress(_ raw: String) -> String? {
        let address = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !address.isEmpty, !address.contains(" "), address.count <= 253 else {
            return "Type an address like 192.168.1.20, 100.101.102.103, or a Tailscale name like laptop"
        }
        if !addresses.contains(where: { $0.caseInsensitiveCompare(address) == .orderedSame }) {
            addresses.append(address)
            settings.addresses = addresses
            connectionsChanged()
        }
        return nil
    }

    func removeAddress(_ address: String) {
        addresses.removeAll { $0 == address }
        settings.addresses = addresses
        connectionsChanged()
    }

    private func connectionsChanged() {
        saveSettings()
        applyConnections()
    }

    // Typed-in names are looked up off the main thread, then everything goes
    // to the network side.
    func applyConnections() {
        guard let net else { return }
        let lan = lanOn, tailscale = tailscaleOn, names = addresses, known = tailnet
        let relay = RelayClient.Info.parse(relayLink), useRelay = relayOn
        DispatchQueue.global(qos: .utility).async {
            var targets = names.flatMap(Self.resolve)
            if tailscale { targets += known }
            var seen = Set<String>()
            targets = targets.filter { seen.insert($0).inserted }
            Net.queue.async { net.configure(lan: lan, tailscale: tailscale, targets: targets, relayInfo: relay, relayOn: useRelay) }
        }
    }

    nonisolated static func resolve(_ name: String) -> [String] {
        var hints = addrinfo(ai_flags: 0, ai_family: AF_INET, ai_socktype: SOCK_DGRAM, ai_protocol: 0,
                             ai_addrlen: 0, ai_canonname: nil, ai_addr: nil, ai_next: nil)
        var list: UnsafeMutablePointer<addrinfo>?
        guard getaddrinfo(name, nil, &hints, &list) == 0 else { return [] }
        defer { freeaddrinfo(list) }
        var found: [String] = []
        var cursor = list
        while let entry = cursor?.pointee {
            if let address = entry.ai_addr, address.pointee.sa_family == sa_family_t(AF_INET) {
                let ip = address.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { UInt32(bigEndian: $0.pointee.sin_addr.s_addr) }
                found.append(Discovery.string(ip))
            }
            cursor = entry.ai_next
        }
        return found
    }

    private func setUpRemote() {
        remote.send = call.send
        remote.nameOf = { [weak self] peer in self?.peers[peer]?.name ?? "Someone" }
        remote.open = call.open
    }

    // Leaving the app: keep listening if allowed (so messages, files and
    // calls still arrive), otherwise say goodbye.
    func background() {
        active = false
        if keepAwake && !myName.isEmpty {
            if !call.isActive { keeper.start() }
        } else if let net, !call.isActive {
            Net.queue.async { net.sleep() }
        }
    }

    func setKeepAwake(_ on: Bool) {
        keepAwake = on
        settings.background = on
        saveSettings()
    }

    func setName(_ name: String) -> Bool {
        let cleaned = Wire.cleanName(name)
        guard !cleaned.isEmpty else { return false }
        let first = myName.isEmpty
        myName = cleaned
        settings.name = cleaned
        saveSettings()
        if let net { Net.queue.async { net.name = cleaned; net.start() } }
        if first { Notifier.shared.setUp() }
        return true
    }

    private func saveSettings() { store.write(settings, "settings.json") }

    func checkForUpdate() {
        if let last = lastUpdateCheck, Date().timeIntervalSince(last) < 12 * 3600 { return }
        lastUpdateCheck = Date()
        Task {
            guard let found = await Updates.latest() else { return }
            update = found
            if settings.announced != found.version {
                settings.announced = found.version
                saveSettings()
                Notifier.shared.post(id: "update-\(found.version)", chat: "update", title: "Sandesh \(found.version) is out",
                                     body: "Plug in your iPhone and reinstall it from your laptop to get it.")
            }
        }
    }

    // A notification was tapped: open that chat.
    func show(_ chat: String) {
        if chat.hasPrefix("live:") {
            live.watch(String(chat.dropFirst(5)))
            return
        }
        guard let peer = peers[chat] else { return }
        if peer.isGroup {
            ui.tab = "groups"
            ui.groupPath = [chat]
        } else {
            ui.tab = "chats"
            ui.chatPath = [chat]
        }
    }

    // MARK: Network events

    private func events() -> Net.Events {
        var events = Net.Events()
        events.seen = { [weak self] id, name in MainActor.assumeIsolated { self?.seen(id, name) } }
        events.gone = { [weak self] id in MainActor.assumeIsolated { self?.gone(id) } }
        events.received = { [weak self] peer, name, envelope in MainActor.assumeIsolated { self?.received(peer, name, envelope) } }
        events.delivered = { [weak self] peer, id in MainActor.assumeIsolated { self?.delivered(peer, id) } }
        events.serveProgress = { [weak self] offer, done, speed in MainActor.assumeIsolated { self?.serveProgress(offer, done, speed) } }
        events.serveFinished = { [weak self] offer, ok, error in MainActor.assumeIsolated { self?.serveFinished(offer, ok, error) } }
        events.downloadProgress = { [weak self] offer, done, speed in MainActor.assumeIsolated { self?.downloadProgress(offer, done, speed) } }
        events.downloadFinished = { [weak self] offer, ok, error in MainActor.assumeIsolated { self?.downloadFinished(offer, ok, error) } }
        events.mediaClosed = { [weak self] peer, call in
            MainActor.assumeIsolated {
                self?.call.mediaClosed(peer, call)
                self?.live.mediaClosed(peer, call)
                self?.remote.mediaClosed(peer, call)
            }
        }
        events.relayStatus = { [weak self] status in MainActor.assumeIsolated { self?.relayStatus = status } }
        events.tailnetPeer = { [weak self] host in
            MainActor.assumeIsolated {
                guard let self, !self.tailnet.contains(host) else { return }
                self.tailnet = Array(([host] + self.tailnet).prefix(32))
                self.settings.tailnet = self.tailnet
                self.connectionsChanged()
            }
        }
        return events
    }

    private func setUpLive() {
        live.send = call.send
        live.nameOf = { [weak self] peer in self?.peers[peer]?.name ?? "Someone" }
        live.onAnnounce = { [weak self] offer in
            guard let self else { return }
            let name = self.peers[offer.host]?.name ?? "Someone"
            Notifier.shared.post(id: "live-\(offer.host)", chat: "live:\(offer.id)", title: "\(name) is live",
                                 body: "\(offer.title) · Tap to watch")
        }
    }

    private func setUpCalls() {
        call.send = { [weak self] peer, envelope in
            guard let self, let net = self.net, self.online.contains(peer) else { return false }
            Net.queue.async { net.send(peer, envelope) }
            return true
        }
        call.open = { [weak self] peer, id, closed in
            guard let net = self?.net else { return nil }
            return Net.queue.sync { net.openMedia(peer: peer, call: id, closed: closed) }
        }
        call.nameOf = { [weak self] peer in self?.peers[peer]?.name ?? "Someone" }
        call.onRing = { [weak self] peer, name, video in
            guard let self, !self.active else { return }
            Notifier.shared.post(id: "call-\(peer)", chat: peer, title: video ? "\(name) is video calling" : "\(name) is calling",
                                 body: "Tap to answer", call: true)
        }
        call.onEnd = { [weak self] in
            guard let self, !self.active, self.keepAwake else { return }
            self.keeper.start()
        }
    }

    private func seen(_ id: String, _ name: String) {
        online.insert(id)
        if peers[id] == nil {
            peers[id] = Peer(id: id, name: name)
            savePeers()
        } else if !name.isEmpty, peers[id]!.name != name {
            peers[id]!.name = name
            savePeers()
        }
        flush(id)
        for group in groups where members(group.id).contains(id) { flushGroup(group.id, only: id) }
        // Downloads cut off when they went away pick up where they stopped.
        for t in transfers where t.peer == id && !t.out && t.state == "failed" && !t.error.hasPrefix("Can't") {
            attempts[t.id] = 0
            startDownload(t.id)
        }
    }

    private func gone(_ id: String) {
        online.remove(id)
        call.peerGone(id)
        live.peerGone(id)
        remote.peerGone(id)
    }

    func isOnline(_ chat: String) -> Bool {
        guard let peer = peers[chat] else { return false }
        return peer.isGroup ? members(chat).contains(where: online.contains) : online.contains(chat)
    }

    private func received(_ peer: String, _ name: String, _ envelope: [String: Any]) {
        let type = envelope["t"] as? String ?? ""
        // Nothing from someone you blocked gets through.
        if peers[peer]?.isBlocked == true { return }
        if type == "unsend" {
            let group = envelope["group"] as? String
            let chatId = group ?? peer
            if let group {
                guard let g = peers[group], g.isGroup, g.members?.contains(where: { $0.id == peer }) == true else { return }
            }
            var messages = chat(chatId)
            guard let id = envelope["msg"] as? String,
                  let i = messages.firstIndex(where: { $0.id == id && !$0.out && $0.offer == nil && (group == nil || $0.from == peer) })
            else { return }
            messages[i].kind = "deleted"
            messages[i].text = ""
            chats[chatId] = messages
            saveChat(chatId)
            if i == messages.count - 1 { peers[chatId]?.lastText = "Message deleted"; savePeers() }
            return
        }
        if type == "clear" {
            guard peers[peer] != nil else { return }
            chats[peer] = []
            peers[peer]?.lastText = ""
            peers[peer]?.unread = 0
            record(peer, Message(id: UUID().uuidString.lowercased(), out: false, text: "deleted this chat", ts: nowMs(),
                                 status: "received", from: peer, kind: "note"))
            return
        }
        if type.hasPrefix("remote") {
            remote.signal(peer, envelope)
            return
        }
        if type.hasPrefix("live") {
            live.signal(peer, envelope)
            return
        }
        if type.hasPrefix("call") {
            call.signal(peer, envelope)
            return
        }
        if peers[peer] == nil {
            peers[peer] = Peer(id: peer, name: name.isEmpty ? "Someone" : name)
            savePeers()
        }
        if type == "gmsg" || type == "gnote" || (type == "offer" && envelope["group"] != nil) {
            guard adoptGroup(from: peer, envelope), let group = envelope["group"] as? String else { return }
            if type == "offer" { offerReceived(peer, envelope, group: group); return }
            guard let id = envelope["id"] as? String, !id.isEmpty, id.count <= 64,
                  let text = (envelope["text"] as? String).map({ String($0.prefix(Wire.maxText)) }),
                  !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty,
                  !chat(group).contains(where: { $0.id == id }) else { return }
            record(group, Message(id: id, out: false, text: text, ts: nowMs(), status: "received", from: peer,
                                  kind: type == "gnote" ? "note" : nil))
            if type == "gmsg" { notify(group, title: peers[group]?.name ?? "Group", body: "\(memberName(group, peer)): \(text)") }
            return
        }
        switch type {
        case "gleave":
            guard let group = envelope["group"] as? String, var g = peers[group], g.isGroup,
                  g.members?.contains(where: { $0.id == peer }) == true else { return }
            g.members?.removeAll { $0.id == peer }
            peers[group] = g
            savePeers()
            record(group, Message(id: UUID().uuidString.lowercased(), out: false, text: "left", ts: nowMs(),
                                  status: "received", from: peer, kind: "note"))
        case "msg":
            guard let id = envelope["id"] as? String, !id.isEmpty, id.count <= 64,
                  let text = (envelope["text"] as? String).map({ String($0.prefix(Wire.maxText)) }),
                  !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty,
                  !chat(peer).contains(where: { $0.id == id }) else { return }
            record(peer, Message(id: id, out: false, text: text, ts: nowMs(), status: "received"))
            notify(peer, title: peers[peer]?.name ?? "Sandesh", body: text)
        case "offer":
            offerReceived(peer, envelope, group: nil)
        default:
            guard let offer = envelope["offer"] as? String, let i = transfers.firstIndex(where: { $0.id == offer }),
                  transfers[i].peer == peer else { return }
            let t = transfers[i]
            if type == "accept", t.out, t.state == "waiting" {
                transfers[i].state = "active"
                transfers[i].error = ""
            } else if type == "decline", t.out, t.state == "waiting" || t.state == "active" {
                withdraw(offer)
                transfers[i].state = "declined"
            } else if type == "cancel", !t.isFinal {
                if t.out {
                    withdraw(offer)
                    transfers[i].state = "cancelled"
                } else if t.state == "active" {
                    userStop[offer] = "cancel"
                    stopDownload(offer, "Cancelled")
                } else {
                    transfers[i].state = "cancelled"
                    removePartials(transfers[i])
                }
            }
            speeds[offer] = nil
            saveTransfers()
        }
    }

    private func notify(_ chat: String, title: String, body: String) {
        guard !active || current != chat else { return }
        Notifier.shared.post(id: UUID().uuidString, chat: chat, title: title, body: body)
    }

    private func offerReceived(_ peer: String, _ envelope: [String: Any], group: String?) {
        let chatId = group ?? peer
        guard let messageId = envelope["id"] as? String, !messageId.isEmpty, messageId.count <= 64,
              let offer = envelope["offer"] as? String, offer.count == 36,
              offer.allSatisfy({ $0.isHexDigit || $0 == "-" }), offer == offer.lowercased(),
              !chat(chatId).contains(where: { $0.id == messageId }),
              !transfers.contains(where: { $0.id == offer }),
              let entries = Wire.entries(from: envelope["files"]) else { return }
        let t = Transfer(id: offer, peer: peer, peerName: memberName(chatId, peer), name: Wire.describe(entries),
                         out: false, entries: entries, total: entries.reduce(0) { $0 + $1.s }, state: "incoming", ts: nowMs(),
                         group: group, groupName: group.flatMap { peers[$0]?.name })
        transfers.insert(t, at: 0)
        saveTransfers()
        record(chatId, Message(id: messageId, out: false, text: t.name, ts: nowMs(), status: "received", offer: offer,
                               from: group == nil ? nil : peer))
        notify(chatId, title: group == nil ? "\(t.peerName) wants to send you something" : "\(t.peerName) shared in \(t.groupName ?? "a group")",
               body: "\(t.name) (\(Format.size(t.total)))")
    }

    private func delivered(_ peer: String, _ id: String) {
        // A message to them, or to a group they're in.
        var candidates = [peer]
        candidates += groups.filter { members($0.id).contains(peer) }.map(\.id)
        for chatId in candidates {
            var messages = chat(chatId)
            guard let i = messages.firstIndex(where: { $0.id == id }) else { continue }
            if peers[chatId]?.isGroup == true {
                messages[i].waiting?.removeAll { $0 == peer }
                if messages[i].waiting?.isEmpty ?? true { messages[i].status = "sent" }
            } else {
                messages[i].status = "sent"
            }
            chats[chatId] = messages
            saveChat(chatId)
            return
        }
    }

    // MARK: Groups

    func members(_ group: String) -> [String] {
        (peers[group]?.members ?? []).map(\.id).filter { $0 != myId }
    }

    func memberNames(_ group: String) -> String {
        (peers[group]?.members ?? []).map { $0.id == myId ? "You" : $0.name }.joined(separator: ", ")
    }

    func memberName(_ chat: String, _ id: String) -> String {
        if let p = peers[id], !p.isGroup { return p.name }
        return peers[chat]?.members?.first { $0.id == id }?.name ?? "Someone"
    }

    // Every group envelope carries the group, so a member who missed an
    // earlier one still learns its name and who's in it. Only members can
    // speak in it, and a newer member list replaces an older one.
    private func adoptGroup(from: String, _ envelope: [String: Any]) -> Bool {
        guard let group = envelope["group"] as? String, Wire.isGroupId(group) else { return false }
        let name = Wire.cleanName(envelope["gname"] as? String ?? "")
        let rev = (envelope["rev"] as? NSNumber)?.doubleValue ?? 0
        var list: [Member] = []
        for case let m as [String: Any] in envelope["members"] as? [Any] ?? [] {
            guard let id = m["id"] as? String, Wire.isPeerId(id), list.count < 256, !list.contains(where: { $0.id == id }) else { continue }
            list.append(Member(id: id, name: Wire.cleanName(m["name"] as? String ?? "")))
        }
        let hasMe = list.contains { $0.id == myId }, hasSender = list.contains { $0.id == from }
        if var existing = peers[group] {
            guard existing.isGroup, existing.members?.contains(where: { $0.id == from }) == true else { return false }
            if rev > existing.rev ?? 0, hasMe, hasSender, !name.isEmpty {
                existing.name = name
                existing.members = list
                existing.rev = rev
                peers[group] = existing
                savePeers()
            }
        } else {
            guard hasMe, hasSender, !name.isEmpty else { return false }
            peers[group] = Peer(id: group, name: name, lastTime: nowMs(), group: true, members: list, rev: rev)
            savePeers()
        }
        return true
    }

    private func groupMeta(_ group: String) -> [String: Any] {
        guard let g = peers[group] else { return [:] }
        return ["group": group, "gname": g.name, "rev": g.rev ?? 0,
                "members": (g.members ?? []).map { ["id": $0.id, "name": $0.name] }]
    }

    @discardableResult
    func createGroup(name: String, people ids: Set<String>) -> String? {
        let name = Wire.cleanName(name)
        var list = [Member(id: myId, name: myName)]
        for id in ids.sorted() where Wire.isPeerId(id) && id != myId {
            if let p = peers[id], !p.isGroup { list.append(Member(id: id, name: p.name)) }
        }
        guard !name.isEmpty, list.count >= 2 else {
            problem = name.isEmpty ? "Give the group a name" : "Pick at least one person for the group"
            return nil
        }
        let group = UUID().uuidString.lowercased()
        peers[group] = Peer(id: group, name: name, lastTime: nowMs(), group: true, members: list, rev: nowMs())
        savePeers()
        note(group, "created the group")
        return group
    }

    func addToGroup(_ group: String, people ids: Set<String>) {
        guard var g = peers[group], g.isGroup else { return }
        var added: [String] = []
        for id in ids.sorted() where !(g.members ?? []).contains(where: { $0.id == id }) {
            if let p = peers[id], !p.isGroup {
                g.members?.append(Member(id: id, name: p.name))
                added.append(p.name)
            }
        }
        guard !added.isEmpty else { return }
        g.rev = nowMs()
        peers[group] = g
        savePeers()
        note(group, "added \(added.joined(separator: ", "))")
    }

    func leaveGroup(_ group: String) {
        guard peers[group]?.isGroup == true, let net else { return }
        let others = members(group).filter(online.contains)
        Net.queue.async { for id in others { net.send(id, ["t": "gleave", "group": group]) } }
        peers.removeValue(forKey: group)
        chats.removeValue(forKey: group)
        store.remove("chats/\(group).json")
        savePeers()
        ui.groupPath.removeAll { $0 == group }
    }

    private func note(_ group: String, _ text: String) {
        let to = members(group)
        record(group, Message(id: UUID().uuidString.lowercased(), out: true, text: text, ts: nowMs(),
                              status: to.isEmpty ? "sent" : "pending", kind: "note", waiting: to))
        flushGroup(group)
    }

    // MARK: Chat

    func chat(_ chatId: String) -> [Message] {
        if let messages = chats[chatId] { return messages }
        let messages = store.read([Message].self, "chats/\(chatId).json") ?? []
        chats[chatId] = messages
        return messages
    }

    func open(_ chatId: String) {
        current = chatId
        _ = chat(chatId)
        Notifier.shared.clear(chat: chatId)
        if peers[chatId]?.unread ?? 0 > 0 {
            peers[chatId]?.unread = 0
            savePeers()
        }
    }

    func close(_ chatId: String) {
        if current == chatId { current = nil }
    }

    func send(_ text: String, to chatId: String) {
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, peers[chatId]?.isBlocked != true else { return }
        let group = peers[chatId]?.isGroup == true
        let to = group ? members(chatId) : []
        record(chatId, Message(id: UUID().uuidString.lowercased(), out: true, text: String(text.prefix(Wire.maxText)),
                               ts: nowMs(), status: group && to.isEmpty ? "sent" : "pending", waiting: group ? to : nil))
        if group { flushGroup(chatId) } else { flush(chatId) }
    }

    // MARK: Blocking and deleting

    func setBlocked(_ peer: String, _ blocked: Bool) {
        guard peers[peer] != nil, peers[peer]?.isGroup != true else { return }
        peers[peer]?.blocked = blocked ? true : nil
        if blocked, call.peer == peer { call.hangUp() }
        savePeers()
    }

    // Yours can be deleted for everyone (it becomes "deleted" on every side);
    // anything can be deleted just here.
    func deleteMessage(_ id: String, in chatId: String, forEveryone: Bool) {
        var messages = chat(chatId)
        guard let i = messages.firstIndex(where: { $0.id == id }) else { return }
        let group = peers[chatId]?.isGroup == true
        if forEveryone, messages[i].out, messages[i].offer == nil {
            var envelope: [String: Any] = ["t": "unsend", "msg": id]
            if group { envelope["group"] = chatId }
            let to = group ? members(chatId) : [chatId]
            if let net { Net.queue.async { for peer in to { net.send(peer, envelope) } } }
            messages[i].kind = "deleted"
            messages[i].text = ""
            messages[i].status = "sent"
            messages[i].waiting = nil
            if i == messages.count - 1 { peers[chatId]?.lastText = "Message deleted" }
        } else {
            messages.remove(at: i)
        }
        chats[chatId] = messages
        saveChat(chatId)
        savePeers()
    }

    func deleteChat(_ chatId: String, forBoth: Bool) {
        if forBoth, peers[chatId]?.isGroup != true, let net {
            Net.queue.async { net.send(chatId, ["t": "clear"]) }
        }
        chats[chatId] = []
        saveChat(chatId)
        peers[chatId]?.lastText = ""
        peers[chatId]?.unread = 0
        savePeers()
    }

    // Sixty digits both people see the same if nobody is in between; the
    // Linux app works them out the same way.
    func safetyCode(_ peer: String) -> String {
        let me = myId
        let joined = me < peer ? me + peer : peer + me
        let hash = Array(SHA256.hash(data: Data(joined.utf8)))
        return (0..<12).map { i in String(format: "%05d", Int(hash[2 * i]) << 8 | Int(hash[2 * i + 1])) }.joined(separator: " ")
    }

    private func record(_ chatId: String, _ message: Message) {
        var messages = chat(chatId)
        messages.append(message)
        chats[chatId] = messages
        saveChat(chatId)
        if var p = peers[chatId] {
            let who = message.out ? "You" : message.from.map { memberName(chatId, $0) }
            if message.isNote {
                p.lastText = "\(who ?? "") \(message.text)"
            } else if message.offer != nil {
                p.lastText = (who.map { "\($0): " } ?? "") + "📎 " + message.text
            } else {
                p.lastText = (p.isGroup || message.out ? (who.map { "\($0): " } ?? "") : "") + message.text
            }
            p.lastTime = message.ts
            if !message.out && !message.isNote && (current != chatId || !active) { p.unread += 1 }
            peers[chatId] = p
            savePeers()
        }
        if !message.out && !message.isNote && active { UIImpactFeedbackGenerator(style: .light).impactOccurred() }
    }

    private func envelope(_ message: Message, chat chatId: String, to recipient: String) -> [String: Any]? {
        let group = peers[chatId]?.isGroup == true
        var envelope: [String: Any]
        if message.offer != nil {
            let ids = message.offers ?? [message.offer!]
            guard let t = transfers.first(where: { ids.contains($0.id) && $0.peer == recipient }),
                  t.state == "waiting" || t.state == "active" else { return nil }
            envelope = ["t": "offer", "id": message.id, "offer": t.id, "total": t.total, "files": Wire.entriesToJSON(t.entries)]
        } else if group {
            envelope = ["t": message.isNote ? "gnote" : "gmsg", "id": message.id, "text": message.text, "ts": message.ts]
        } else {
            return ["t": "msg", "id": message.id, "text": message.text, "ts": message.ts]
        }
        if group { envelope.merge(groupMeta(chatId)) { a, _ in a } }
        return envelope
    }

    // Sends everything still unacknowledged. The receiver ignores ids it has
    // already seen, so sending twice is harmless.
    private func flush(_ peer: String) {
        guard let net, online.contains(peer) else { return }
        let envelopes = chat(peer).filter { $0.out && $0.status == "pending" }.compactMap { envelope($0, chat: peer, to: peer) }
        guard !envelopes.isEmpty else { return }
        Net.queue.async { for e in envelopes { net.send(peer, e) } }
    }

    private func flushGroup(_ group: String, only: String? = nil) {
        guard let net else { return }
        var batch: [(String, [String: Any])] = []
        for message in chat(group) where message.out && message.status == "pending" {
            for member in message.waiting ?? [] where online.contains(member) && (only == nil || only == member) {
                if let e = envelope(message, chat: group, to: member) { batch.append((member, e)) }
            }
        }
        guard !batch.isEmpty else { return }
        Net.queue.async { for (member, e) in batch { net.send(member, e) } }
    }

    private func flushAll() {
        for peer in online { flush(peer) }
        for group in groups { flushGroup(group.id) }
    }

    // MARK: Sending files

    // Files picked in the Files app: kept open (security-scoped) while the
    // offer stands, and served straight from where they are.
    func offer(urls: [URL], to chatId: String, outbox: URL? = nil) {
        var accessed: [URL] = []
        for url in urls where url.startAccessingSecurityScopedResource() { accessed.append(url) }
        ui.preparing = true
        Task.detached(priority: .userInitiated) {
            let result = Self.manifest(urls)
            await MainActor.run {
                self.ui.preparing = false
                switch result {
                case .success(let (entries, sources)):
                    self.createOffer(chatId, entries: entries, sources: sources, scopes: accessed, outbox: outbox)
                case .failure(let error):
                    for url in accessed { url.stopAccessingSecurityScopedResource() }
                    if let outbox { try? FileManager.default.removeItem(at: outbox) }
                    self.problem = error.message
                }
            }
        }
    }

    struct Problem: Error { let message: String }

    nonisolated static func manifest(_ urls: [URL]) -> Result<([Entry], [URL]), Problem> {
        var found: [(Entry, URL)] = []
        var tops = Set<String>()
        let fm = FileManager.default
        for url in urls {
            var top = url.lastPathComponent.isEmpty ? "Shared" : url.lastPathComponent
            let base = top
            var n = 2
            while tops.contains(top) { top = "\(base) (\(n))"; n += 1 }
            tops.insert(top)
            let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .fileSizeKey, .isRegularFileKey])
            if values?.isDirectory != true {
                guard let size = values?.fileSize else { return .failure(Problem(message: "Can't read \(url.lastPathComponent)")) }
                found.append((Entry(p: top, s: Int64(size)), url))
                continue
            }
            let keys: [URLResourceKey] = [.isRegularFileKey, .isSymbolicLinkKey, .fileSizeKey]
            guard let walker = fm.enumerator(at: url, includingPropertiesForKeys: keys) else { continue }
            let rootPath = url.standardizedFileURL.path
            for case let file as URL in walker {
                guard let v = try? file.resourceValues(forKeys: Set(keys)), v.isRegularFile == true,
                      v.isSymbolicLink != true, let size = v.fileSize else { continue }
                let relative = String(file.standardizedFileURL.path.dropFirst(rootPath.count)).trimmingCharacters(in: CharacterSet(charactersIn: "/"))
                found.append((Entry(p: top + "/" + relative, s: Int64(size)), file))
                if found.count > Wire.maxFiles { return .failure(Problem(message: "That's too many files. Zip the folder and send the zip.")) }
            }
        }
        if found.isEmpty { return .failure(Problem(message: "There are no files to send in that selection")) }
        found.sort { $0.0.p < $1.0.p }
        return .success((found.map(\.0), found.map(\.1)))
    }

    private func createOffer(_ chatId: String, entries: [Entry], sources: [URL], scopes: [URL], outbox: URL?) {
        guard let net else { return }
        let group = peers[chatId]?.isGroup == true
        let recipients = group ? members(chatId) : [chatId]
        guard !recipients.isEmpty else { problem = "Nobody else is in this group"; return }
        let name = Wire.describe(entries)
        let total = entries.reduce(0) { $0 + $1.s }
        var ids: [String] = []
        var offers: [(String, Net.Offer)] = []
        for member in recipients {
            let id = UUID().uuidString.lowercased()
            ids.append(id)
            transfers.insert(Transfer(id: id, peer: member, peerName: memberName(chatId, member), name: name, out: true,
                                      entries: entries, total: total, state: "waiting", ts: nowMs(),
                                      group: group ? chatId : nil, groupName: group ? peers[chatId]?.name : nil), at: 0)
            offers.append((id, Net.Offer(peer: member, entries: entries, sources: sources)))
        }
        // The files stay open until every member's offer is done with.
        for id in ids { self.scopes[id] = [] }
        self.scopes[ids[0]] = scopes
        if let outbox { outboxes[ids[0]] = outbox }
        sharedFiles[ids[0]] = Set(ids)
        saveTransfers()
        Net.queue.async { for (id, offer) in offers { net.offers[id] = offer } }
        record(chatId, Message(id: UUID().uuidString.lowercased(), out: true, text: name, ts: nowMs(), status: "pending",
                               offer: ids[0], offers: group ? ids : nil, waiting: group ? recipients : nil))
        if group { flushGroup(chatId) } else { flush(chatId) }
    }

    @ObservationIgnored private var sharedFiles: [String: Set<String>] = [:]   // first offer -> all offers sharing its files

    // Stops serving an offer and, once no offer needs them, lets go of its files.
    private func withdraw(_ offer: String) {
        if let net { Net.queue.async { net.offers.removeValue(forKey: offer) } }
        guard let owner = sharedFiles.first(where: { $0.value.contains(offer) })?.key ?? (scopes[offer] != nil ? offer : nil) else { return }
        sharedFiles[owner]?.remove(offer)
        if let left = sharedFiles[owner], !left.isEmpty,
           left.contains(where: { id in transfers.first { $0.id == id }.map { !$0.isFinal } ?? false }) { return }
        sharedFiles.removeValue(forKey: owner)
        for url in scopes.removeValue(forKey: owner) ?? [] { url.stopAccessingSecurityScopedResource() }
        if let outbox = outboxes.removeValue(forKey: owner) { try? FileManager.default.removeItem(at: outbox) }
    }

    private func serveProgress(_ offer: String, _ done: Int64, _ speed: Double) {
        guard let i = transfers.firstIndex(where: { $0.id == offer }), transfers[i].out, !transfers[i].isFinal else { return }
        transfers[i].done = done
        if transfers[i].state == "waiting" { transfers[i].state = "active" }
        speeds[offer] = speed
        updateIdle()
    }

    private func serveFinished(_ offer: String, _ ok: Bool, _ error: String) {
        guard let i = transfers.firstIndex(where: { $0.id == offer }), transfers[i].out, !transfers[i].isFinal else { return }
        speeds[offer] = nil
        if ok {
            transfers[i].state = "done"
            transfers[i].done = transfers[i].total
            transfers[i].error = ""
            withdraw(offer)
        } else {
            // They resume on their own when they can; keep the offer up.
            transfers[i].error = error
        }
        saveTransfers()
        updateIdle()
    }

    // MARK: Receiving files

    func accept(_ offer: String) {
        guard let i = transfers.firstIndex(where: { $0.id == offer }), !transfers[i].out, transfers[i].state == "incoming" else { return }
        let free = (try? store.documents.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]))?
            .volumeAvailableCapacityForImportantUsage ?? Int64.max
        if transfers[i].total > free {
            problem = "\(transfers[i].name) needs \(Format.size(transfers[i].total)) but the phone has \(Format.size(free)) free."
            return
        }
        let reserved = Set(transfers.filter { !$0.out && !$0.isFinal }.compactMap(\.topTarget))
        transfers[i].targets = Wire.planTargets(root: store.documents, entries: transfers[i].entries, reserved: reserved)
        control(transfers[i].peer, "accept", offer)
        startDownload(offer)
    }

    func decline(_ offer: String) {
        guard let i = transfers.firstIndex(where: { $0.id == offer }), transfers[i].state == "incoming" else { return }
        transfers[i].state = "declined"
        control(transfers[i].peer, "decline", offer)
        saveTransfers()
    }

    func cancel(_ offer: String) {
        guard let i = transfers.firstIndex(where: { $0.id == offer }), !transfers[i].isFinal else { return }
        control(transfers[i].peer, "cancel", offer)
        if transfers[i].out {
            transfers[i].state = "cancelled"
            withdraw(offer)
        } else if transfers[i].state == "active" {
            userStop[offer] = "cancel"
            stopDownload(offer, "Cancelled")
            return
        } else {
            transfers[i].state = "cancelled"
            removePartials(transfers[i])
        }
        speeds[offer] = nil
        saveTransfers()
        updateIdle()
    }

    func pause(_ offer: String) {
        guard let t = transfers.first(where: { $0.id == offer }), !t.out, t.state == "active" else { return }
        userStop[offer] = "pause"
        stopDownload(offer, "Paused")
    }

    func resume(_ offer: String) {
        guard let t = transfers.first(where: { $0.id == offer }), !t.out, t.state == "paused" || t.state == "failed" else { return }
        attempts[offer] = 0
        startDownload(offer)
    }

    func clearFinished() {
        transfers.removeAll { $0.isFinal || ($0.out && $0.state == "failed") }
        saveTransfers()
    }

    private func startDownload(_ offer: String) {
        guard let net, let i = transfers.firstIndex(where: { $0.id == offer }), let targets = transfers[i].targets else { return }
        userStop[offer] = nil
        transfers[i].state = "active"
        transfers[i].error = ""
        saveTransfers()
        let job = Net.Job(offer: offer, peer: transfers[i].peer, entries: transfers[i].entries,
                          targets: targets.map { store.documents.appendingPathComponent($0) })
        Net.queue.async { net.download(job) }
        updateIdle()
    }

    private func stopDownload(_ offer: String, _ reason: String) {
        guard let net else { return }
        Net.queue.async { net.stopDownload(offer, reason: reason) }
    }

    private func downloadProgress(_ offer: String, _ done: Int64, _ speed: Double) {
        guard let i = transfers.firstIndex(where: { $0.id == offer }), transfers[i].state == "active" else { return }
        transfers[i].done = done
        speeds[offer] = speed
    }

    private func downloadFinished(_ offer: String, _ ok: Bool, _ error: String) {
        guard let i = transfers.firstIndex(where: { $0.id == offer }) else { return }
        speeds[offer] = nil
        let stop = userStop.removeValue(forKey: offer)
        if ok {
            transfers[i].state = "done"
            transfers[i].done = transfers[i].total
            attempts[offer] = nil
            if !active {
                Notifier.shared.post(id: "got-\(offer)", chat: transfers[i].group ?? transfers[i].peer,
                                     title: "Received \(transfers[i].name)", body: "From \(transfers[i].who) · \(Format.size(transfers[i].total))")
            }
        } else if stop == "cancel" {
            transfers[i].state = "cancelled"
            removePartials(transfers[i])
        } else if stop == "pause" {
            transfers[i].state = "paused"
        } else {
            // A dropped connection resumes from the exact byte, a few times.
            let attempt = (attempts[offer] ?? 0) + 1
            attempts[offer] = attempt
            transfers[i].state = "failed"
            transfers[i].error = error
            if attempt <= 5 {
                DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [weak self] in
                    guard let self, let t = self.transfers.first(where: { $0.id == offer }), t.state == "failed",
                          self.online.contains(t.peer) else { return }
                    self.startDownload(offer)
                }
            }
        }
        saveTransfers()
        updateIdle()
    }

    private func removePartials(_ t: Transfer) {
        guard let targets = t.targets else { return }
        for target in targets {
            try? FileManager.default.removeItem(at: store.documents.appendingPathComponent(target + ".part"))
        }
    }

    private func control(_ peer: String, _ type: String, _ offer: String) {
        guard let net else { return }
        Net.queue.async { net.send(peer, ["t": type, "offer": offer]) }
    }

    func fileURL(_ t: Transfer) -> URL? {
        t.topTarget.map { store.documents.appendingPathComponent($0) }
    }

    // Keeps the screen on while files move in front of you.
    private func updateIdle() {
        UIApplication.shared.isIdleTimerDisabled = transfers.contains { $0.state == "active" }
    }

    // MARK: Saving

    private func savePeers() {
        saveTimer?.invalidate()
        saveTimer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.store.write(Array(self.peers.values), "peers.json")
            }
        }
    }

    private func saveChat(_ chatId: String) {
        if let messages = chats[chatId] { store.write(messages, "chats/\(chatId).json") }
    }

    private func saveTransfers() {
        store.write(transfers, "transfers.json")
    }
}
