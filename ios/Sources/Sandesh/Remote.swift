import Foundation
import Observation
import SwiftUI
import UIKit

// Seeing, or controlling, a friend's computer screen, only ever after they
// press Allow on their Linux Sandesh, and only until either of you ends it.
//
//   remote     us -> them   {remote, what: screen|control}
//   remote-ok  them -> us   {remote}
//   remote-no  them -> us   {remote, reason?}
//   remote-end either way   {remote}
//
// Their screen arrives as pictures (frame 2) on a media connection they
// open; our taps and typing go back as input events (frame 4) on one we
// open. An iPhone can't share its own screen, so when someone asks, it
// says it can't right away instead of leaving them waiting.
@MainActor
@Observable
final class RemoteManager {
    var state = "idle"      // idle, asking, open
    var what = ""
    var peer = ""
    var image: UIImage?
    var message = ""
    @ObservationIgnored var dragging = false
    @ObservationIgnored var lastPoint = (0.5, 0.5)

    @ObservationIgnored var send: (String, [String: Any]) -> Bool = { _, _ in false }
    @ObservationIgnored var open: (String, String, @escaping () -> Void) -> MediaOut? = { _, _, _ in nil }
    @ObservationIgnored var nameOf: (String) -> String = { $0 }
    @ObservationIgnored private var id = ""
    @ObservationIgnored private var out: MediaOut?
    @ObservationIgnored private let wire = CallWire()
    @ObservationIgnored private let target = LiveTarget()
    @ObservationIgnored private var timeout: Task<Void, Never>?
    @ObservationIgnored private var lastMove: TimeInterval = 0

    var control: Bool { what == "control" }
    var peerName: String { nameOf(peer) }

    func ask(_ peer: String, _ what: String) {
        guard state == "idle", what == "screen" || what == "control" else { return }
        id = UUID().uuidString.lowercased()
        self.peer = peer
        self.what = what
        image = nil
        message = ""
        guard send(peer, ["t": "remote", "remote": id, "what": what]) else {
            message = "\(nameOf(peer)) isn't around right now"
            self.peer = ""
            id = ""
            return
        }
        state = "asking"
        let asked = id
        timeout?.cancel()
        timeout = Task { [weak self] in
            try? await Task.sleep(for: .seconds(65))
            guard !Task.isCancelled, let self, self.id == asked, self.state == "asking" else { return }
            self.finish("\(self.peerName) didn't answer", tell: true)
        }
    }

    func end() {
        if state != "idle" { finish("", tell: true) }
    }

    func signal(_ from: String, _ envelope: [String: Any]) {
        let type = envelope["t"] as? String ?? ""
        guard let rid = (envelope["remote"] as? String).map({ String($0.prefix(64)) }), !rid.isEmpty else { return }
        if type == "remote" {
            _ = send(from, ["t": "remote-no", "remote": rid, "reason": "busy"])
            return
        }
        guard rid == id, from == peer else { return }
        switch type {
        case "remote-end":
            finish("\(nameOf(from)) ended it", tell: false)
        case "remote-no" where state == "asking":
            finish(envelope["reason"] as? String == "busy" ? "\(nameOf(from)) can't right now" : "\(nameOf(from)) said no", tell: false)
        case "remote-ok" where state == "asking":
            timeout?.cancel()
            state = "open"
            wire.reset()
            target.set(id: id, host: peer)
            if what == "control" {
                let session = id
                out = open(peer, id) { [weak self] in
                    MainActor.assumeIsolated {
                        guard let self, self.id == session, self.state == "open" else { return }
                        self.finish("Connection lost", tell: true)
                    }
                }
            }
        default:
            break
        }
    }

    // From the network queue: their screen, one picture at a time.
    nonisolated func frame(_ from: String, _ rid: String, _ type: UInt8, _ data: Data) {
        guard type == 2, target.matches(id: rid, host: from), wire.beginDecode() else { return }
        CallWire.decoder.async { [wire] in
            let image = UIImage(data: data)?.preparingForDisplay()
            wire.endDecode()
            guard let image else { return }
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    guard self.id == rid, self.state == "open" else { return }
                    self.image = image
                }
            }
        }
    }

    func mediaClosed(_ from: String, _ rid: String) {
        if state == "open", rid == id, from == peer { finish("Connection lost", tell: true) }
    }

    func peerGone(_ id: String) {
        if id == peer, state != "idle" { finish("\(nameOf(id)) went away", tell: false) }
    }

    // MARK: Input, with x and y from 0 to 1 across their screen

    private func input(_ event: [String: Any]) {
        guard control, let out, let data = try? JSONSerialization.data(withJSONObject: event) else { return }
        out.send(4, data)
    }

    func move(_ x: Double, _ y: Double, force: Bool = false) {
        let now = ProcessInfo.processInfo.systemUptime
        guard force || now - lastMove > 1.0 / 60 else { return }
        lastMove = now
        input(["k": "move", "x": min(max(x, 0), 1), "y": min(max(y, 0), 1)])
    }

    func button(_ which: Int, _ down: Bool) { input(["k": "button", "b": which, "down": down]) }

    func click(_ x: Double, _ y: Double, which: Int = 1) {
        move(x, y, force: true)
        button(which, true)
        button(which, false)
    }

    func scroll(_ notches: Double) { input(["k": "scroll", "dy": notches]) }
    func key(_ name: String) { input(["k": "key", "name": name, "mods": [String]()]) }
    func text(_ text: String) { if !text.isEmpty { input(["k": "text", "text": String(text.prefix(64))]) } }

    private func finish(_ text: String, tell: Bool) {
        if tell, !peer.isEmpty { _ = send(peer, ["t": "remote-end", "remote": id]) }
        timeout?.cancel()
        out?.close()
        out = nil
        target.set(id: "", host: "")
        id = ""
        peer = ""
        image = nil
        state = "idle"
        message = text
    }
}

// Their screen. With control: tap to click, drag to drag, long-press for
// right-click and scrolling, and type with the keyboard button.
struct RemoteView: View {
    @Environment(AppModel.self) private var model
    @FocusState private var typing: Bool

    var body: some View {
        let remote = model.remote
        ZStack {
            Color.black.ignoresSafeArea()
            if remote.state == "asking" {
                VStack(spacing: 14) {
                    ProgressView().controlSize(.large).tint(.white)
                    Text("Asking \(remote.peerName)…").font(.title2.bold()).foregroundStyle(.white)
                    Text("They need to press Allow on their computer to let you \(remote.control ? "control" : "see") their screen.")
                        .multilineTextAlignment(.center).foregroundStyle(.secondary).padding(.horizontal, 32)
                    Button("Cancel") { remote.end() }.buttonStyle(.glass)
                }
            } else if let image = remote.image {
                GeometryReader { geometry in
                    let fit = min(geometry.size.width / image.size.width, geometry.size.height / image.size.height)
                    let shown = CGSize(width: image.size.width * fit, height: image.size.height * fit)
                    let origin = CGPoint(x: (geometry.size.width - shown.width) / 2, y: (geometry.size.height - shown.height) / 2)
                    let toScreen = { (p: CGPoint) in ((p.x - origin.x) / shown.width, (p.y - origin.y) / shown.height) }
                    Image(uiImage: image).resizable().scaledToFit()
                        .frame(width: geometry.size.width, height: geometry.size.height)
                        .contentShape(.rect)
                        .gesture(
                            DragGesture(minimumDistance: 8)
                                .onChanged { drag in
                                    guard remote.control else { return }
                                    let start = toScreen(drag.startLocation), now = toScreen(drag.location)
                                    if drag.translation == .zero { return }
                                    if !remote.dragging {
                                        remote.dragging = true
                                        remote.move(start.0, start.1, force: true)
                                        remote.button(1, true)
                                    }
                                    remote.move(now.0, now.1)
                                }
                                .onEnded { _ in
                                    guard remote.control, remote.dragging else { return }
                                    remote.dragging = false
                                    remote.button(1, false)
                                }
                        )
                        .simultaneousGesture(
                            SpatialTapGesture().onEnded { tap in
                                guard remote.control else { return }
                                let p = toScreen(tap.location)
                                remote.lastPoint = (Double(p.0), Double(p.1))
                                remote.click(p.0, p.1)
                            }
                        )
                        .contextMenu(remote.control ? ContextMenu {
                            Button("Right-click there", systemImage: "cursorarrow.click") {
                                remote.click(remote.lastPoint.0, remote.lastPoint.1, which: 2)
                            }
                            Button("Scroll up", systemImage: "arrow.up") { remote.scroll(-3) }
                            Button("Scroll down", systemImage: "arrow.down") { remote.scroll(3) }
                            Button("Enter", systemImage: "return") { remote.key("Return") }
                            Button("Escape", systemImage: "escape") { remote.key("Escape") }
                        } : nil)
                }
                .ignoresSafeArea()
            } else {
                VStack(spacing: 12) {
                    ProgressView().tint(.white)
                    Text("Connecting to \(remote.peerName)'s screen…").foregroundStyle(.white)
                }
            }
            VStack {
                HStack(spacing: 10) {
                    Image(systemName: remote.control ? "cursorarrow.click.2" : "display").foregroundStyle(Color.sandesh)
                    Text(remote.control ? "Controlling \(remote.peerName)'s screen" : "Seeing \(remote.peerName)'s screen")
                        .font(.subheadline.bold()).foregroundStyle(.white).lineLimit(1)
                    Spacer()
                    if remote.control && remote.state == "open" {
                        Button { typing.toggle() } label: {
                            Image(systemName: "keyboard").font(.headline).frame(width: 40, height: 40).contentShape(.circle)
                        }
                        .buttonStyle(.plain)
                        .glassEffect(.regular.interactive(), in: .circle)
                    }
                    Button("End", role: .destructive) { remote.end() }.buttonStyle(.glassProminent).tint(.red)
                }
                .padding(.horizontal, 16)
                .padding(.top, 8)
                Spacer()
                // A hidden field that catches the keyboard: each change goes
                // across as typing, and deleting as backspace.
                TextField("", text: Binding(get: { "  " }, set: { now in
                    if now.count < 2 { remote.key("BackSpace") } else { remote.text(String(now.dropFirst(2))) }
                }))
                .focused($typing)
                .textInputAutocapitalization(.never)
                .autocorrectionDisabled()
                .submitLabel(.return)
                .onSubmit { remote.key("Return"); typing = true }
                .frame(width: 1, height: 1)
                .opacity(0.01)
            }
        }
        .preferredColorScheme(.dark)
        .persistentSystemOverlays(.hidden)
    }
}
