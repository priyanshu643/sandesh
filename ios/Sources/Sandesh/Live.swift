import AVFoundation
import Foundation
import Observation
import SwiftUI
import UIKit

// Watching someone go live from their Linux Sandesh: their screen with its
// sound, or a video or song they play for everyone. They announce it with
// "live"; joining asks them to open a media connection to us, which then
// carries frames of
//   2 = a JPEG picture
//   3 = 20 ms of 48 kHz stereo 16-bit audio
@MainActor
@Observable
final class LiveManager {
    struct Offer: Identifiable, Hashable {
        var id: String
        var host: String
        var title: String
        var kind: String          // screen, video, music
        var since: Date
    }

    var offers: [String: Offer] = [:]   // by host
    var watching: Offer?
    var image: UIImage?
    var message = ""

    @ObservationIgnored var send: (String, [String: Any]) -> Bool = { _, _ in false }
    @ObservationIgnored var nameOf: (String) -> String = { $0 }
    @ObservationIgnored var onAnnounce: (Offer) -> Void = { _ in }
    @ObservationIgnored private let audio = LiveAudio()
    @ObservationIgnored private let target = LiveTarget()
    @ObservationIgnored private let wire = CallWire()
    @ObservationIgnored private var timeout: Task<Void, Never>?

    var available: [Offer] { offers.values.sorted { $0.since > $1.since } }

    func signal(_ from: String, _ envelope: [String: Any]) {
        let type = envelope["t"] as? String ?? ""
        guard let id = (envelope["live"] as? String).map({ String($0.prefix(64)) }), !id.isEmpty else { return }
        switch type {
        case "live":
            let kind = envelope["kind"] as? String ?? ""
            guard ["screen", "video", "music"].contains(kind) else { return }
            let fresh = offers[from]?.id != id
            let offer = Offer(id: id, host: from, title: Wire.cleanName(envelope["title"] as? String ?? ""), kind: kind, since: Date())
            offers[from] = offer
            if fresh { onAnnounce(offer) }
        case "live-end":
            if offers[from]?.id == id { offers[from] = nil }
            if watching?.id == id { end("\(nameOf(from)) ended the stream", tell: false) }
        default:
            break
        }
    }

    func watch(_ id: String) {
        guard let offer = offers.values.first(where: { $0.id == id }), watching?.id != id else { return }
        if watching != nil { end("", tell: true) }
        watching = offer
        image = nil
        message = ""
        wire.reset()
        target.set(id: offer.id, host: offer.host)
        audio.start()
        _ = send(offer.host, ["t": "live-join", "live": offer.id])
        timeout?.cancel()
        timeout = Task { [weak self] in
            try? await Task.sleep(for: .seconds(10))
            guard !Task.isCancelled, let self, self.watching?.id == id, self.image == nil, !self.target.heard else { return }
            self.end("Couldn't connect to the stream", tell: true)
        }
    }

    func leave() {
        if watching != nil { end("", tell: true) }
    }

    func mediaClosed(_ from: String, _ id: String) {
        if watching?.id == id, watching?.host == from { end("The stream stopped", tell: false) }
    }

    func peerGone(_ id: String) {
        offers[id] = nil
        if watching?.host == id { end("\(nameOf(id)) went away", tell: false) }
    }

    private func end(_ text: String, tell: Bool) {
        if tell, let w = watching { _ = send(w.host, ["t": "live-leave", "live": w.id]) }
        timeout?.cancel()
        target.set(id: "", host: "")
        audio.stop()
        watching = nil
        image = nil
        message = text
    }

    // From the network queue. Pictures are decoded off the main thread, one
    // at a time; sound goes straight to the speaker.
    nonisolated func frame(_ from: String, _ id: String, _ type: UInt8, _ data: Data) {
        guard target.matches(id: id, host: from) else { return }
        if type == 3 {
            audio.play(data)
        } else if type == 2, wire.beginDecode() {
            CallWire.decoder.async { [wire] in
                let image = UIImage(data: data)?.preparingForDisplay()
                wire.endDecode()
                guard let image else { return }
                DispatchQueue.main.async {
                    MainActor.assumeIsolated {
                        guard self.watching?.id == id else { return }
                        self.image = image
                    }
                }
            }
        }
    }
}

// Which stream is being watched, readable from the network queue.
final class LiveTarget: @unchecked Sendable {
    private let lock = NSLock()
    private var id = ""
    private var host = ""
    private(set) var heard = false

    func set(id: String, host: String) { lock.withLock { self.id = id; self.host = host; heard = false } }
    func matches(id: String, host: String) -> Bool {
        lock.withLock {
            let ok = !self.id.isEmpty && self.id == id && self.host == host
            if ok { heard = true }
            return ok
        }
    }
}

// Stereo playback with a little buffering: after running dry, wait for a
// few pieces before starting again, so Wi‑Fi hiccups don't crackle.
final class LiveAudio: @unchecked Sendable {
    private let engine = AVAudioEngine()
    private let player = AVAudioPlayerNode()
    private let format = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 2)!
    private let lock = NSLock()
    private var running = false
    private var queued = 0
    private var priming: [AVAudioPCMBuffer] = []

    func start() {
        let session = AVAudioSession.sharedInstance()
        // During a call the session already plays and records; leave it be.
        if session.category != .playAndRecord {
            try? session.setCategory(.playback, mode: .moviePlayback, options: [.mixWithOthers])
        }
        try? session.setActive(true)
        if !engine.attachedNodes.contains(player) {
            engine.attach(player)
            engine.connect(player, to: engine.mainMixerNode, format: format)
        }
        try? engine.start()
        player.play()
        lock.withLock { running = true; queued = 0; priming.removeAll() }
    }

    func stop() {
        lock.withLock { running = false; priming.removeAll(); queued = 0 }
        player.stop()
        engine.stop()
    }

    func play(_ data: Data) {
        let frames = AVAudioFrameCount(data.count / 4)
        guard frames > 0, lock.withLock({ running && queued < 25 }),
              let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: frames),
              let out = buffer.floatChannelData else { return }
        buffer.frameLength = frames
        data.withUnsafeBytes { raw in
            let samples = raw.bindMemory(to: Int16.self)
            for i in 0..<Int(frames) {
                out[0][i] = Float(Int16(littleEndian: samples[2 * i])) / 32768
                out[1][i] = Float(Int16(littleEndian: samples[2 * i + 1])) / 32768
            }
        }
        let ready: [AVAudioPCMBuffer] = lock.withLock {
            if queued > 0 { return [buffer] }
            priming.append(buffer)
            guard priming.count >= 6 else { return [] }
            defer { priming.removeAll() }
            return priming
        }
        for buffer in ready {
            lock.withLock { queued += 1 }
            player.scheduleBuffer(buffer) { [weak self] in
                guard let self else { return }
                self.lock.withLock { self.queued -= 1 }
            }
        }
    }
}

// "Lavi is live" at the top of Chats, with a Watch button.
struct LiveRow: View {
    @Environment(AppModel.self) private var model
    let offer: LiveManager.Offer

    var body: some View {
        HStack(spacing: 12) {
            Text("LIVE").font(.caption2.bold()).foregroundStyle(.white)
                .padding(.horizontal, 6).padding(.vertical, 3)
                .background(Color.red, in: .rect(cornerRadius: 4))
            VStack(alignment: .leading, spacing: 1) {
                Text("\(model.peers[offer.host]?.name ?? "Someone") is live").font(.subheadline.bold())
                Text(offer.title).font(.caption).foregroundStyle(.secondary).lineLimit(1)
            }
            Spacer()
            Button("Watch") { model.live.watch(offer.id) }.buttonStyle(.glassProminent)
        }
        .padding(12)
        .glassEffect(.regular, in: .rect(cornerRadius: 18))
    }
}

// Watching: their picture fills the screen (turn the phone for a movie);
// tap to show or hide the controls.
struct LiveView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        let live = model.live
        ZStack {
            Color.black.ignoresSafeArea()
            if let image = live.image, live.watching?.kind != "music" {
                Image(uiImage: image).resizable().scaledToFit().ignoresSafeArea()
            } else {
                VStack(spacing: 14) {
                    Image(systemName: live.watching?.kind == "music" ? "music.note" : "play.tv")
                        .font(.system(size: 64)).foregroundStyle(Color.sandesh)
                        .symbolEffect(.pulse, options: .repeating)
                    Text(live.watching?.title ?? "").font(.title2.bold()).foregroundStyle(.white)
                    Text(live.image == nil && live.watching?.kind != "music" ? "Connecting…"
                         : model.peers[live.watching?.host ?? ""]?.name ?? "")
                        .foregroundStyle(.secondary)
                }
            }
            VStack {
                HStack(spacing: 10) {
                    Text("LIVE").font(.caption.bold()).foregroundStyle(.white)
                        .padding(.horizontal, 8).padding(.vertical, 4)
                        .background(Color.red, in: .rect(cornerRadius: 5))
                    Text("\(live.watching?.title ?? "") · \(model.peers[live.watching?.host ?? ""]?.name ?? "")")
                        .font(.subheadline.bold()).foregroundStyle(.white).lineLimit(1)
                    Spacer()
                    Button { live.leave() } label: {
                        Image(systemName: "xmark").font(.headline).frame(width: 40, height: 40).contentShape(.circle)
                    }
                    .buttonStyle(.plain)
                    .glassEffect(.regular.interactive(), in: .circle)
                }
                .padding(.horizontal, 16)
                .padding(.top, 8)
                Spacer()
            }
        }
        .preferredColorScheme(.dark)
        .persistentSystemOverlays(.hidden)
    }
}
