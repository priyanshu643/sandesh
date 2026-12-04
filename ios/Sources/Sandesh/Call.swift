import AVFoundation
import CoreImage
import Foundation
import Observation
import UIKit

// A voice or video call with one person, the same way the Linux app does
// it: ringing and answering travel as envelopes, then each side opens its
// own connection to the other and streams frames of
//   1 = 20 ms of 48 kHz mono 16-bit PCM audio
//   2 = one JPEG video frame
@MainActor
@Observable
final class CallManager {
    var state = "idle"          // idle, calling, ringing, connecting, live
    var peer = ""
    var peerName = ""
    var video = false
    var muted = false
    var cameraOn = false
    var speaker = false
    var remoteImage: UIImage?
    var startedAt: Date?
    var message = ""
    // Shrunk to a small card so you can use the rest of the app.
    var minimized = false

    @ObservationIgnored var send: (String, [String: Any]) -> Bool = { _, _ in false }
    @ObservationIgnored var open: (String, String, @escaping () -> Void) -> MediaOut? = { _, _, _ in nil }
    @ObservationIgnored var nameOf: (String) -> String = { $0 }
    @ObservationIgnored var onRing: (String, String, Bool) -> Void = { _, _, _ in }
    @ObservationIgnored var onEnd: () -> Void = {}
    @ObservationIgnored private var id = ""
    @ObservationIgnored private var out: MediaOut?
    @ObservationIgnored private let audio = CallAudio()
    @ObservationIgnored let camera = CallCamera()
    @ObservationIgnored private var timeout: Task<Void, Never>?
    @ObservationIgnored private let wire = CallWire()

    var isActive: Bool { state != "idle" }

    func start(_ peer: String, video: Bool) {
        guard state == "idle" else { return }
        id = UUID().uuidString.lowercased()
        self.peer = peer
        peerName = nameOf(peer)
        self.video = video
        muted = false
        cameraOn = video
        speaker = video
        remoteImage = nil
        message = ""
        minimized = false
        guard send(peer, ["t": "call", "call": id, "video": video]) else {
            self.peer = ""
            message = "\(peerName) isn't around right now"
            return
        }
        state = "calling"
        expire(after: 45, "No answer")
        if video { camera.start() }
    }

    func accept() {
        guard state == "ringing" else { return }
        _ = send(peer, ["t": "call-accept", "call": id])
        state = "connecting"
        expire(after: 15, "Couldn't connect the call")
        connect()
    }

    func hangUp() {
        guard state != "idle" else { return }
        end(state == "ringing" ? "Declined" : "Call ended", tell: true)
    }

    func toggleMute() {
        muted.toggle()
        audio.muted = muted
    }

    func toggleCamera() {
        cameraOn.toggle()
        if cameraOn { camera.start() } else { camera.stop() }
    }

    func toggleSpeaker() {
        speaker.toggle()
        audio.route(speaker: speaker)
    }

    func signal(_ from: String, _ envelope: [String: Any]) {
        let type = envelope["t"] as? String ?? ""
        let call = String((envelope["call"] as? String ?? "").prefix(64))
        if type == "call" {
            guard state == "idle" else {
                if call != id { _ = send(from, ["t": "call-end", "call": call, "reason": "busy"]) }
                return
            }
            id = call
            peer = from
            peerName = nameOf(from)
            video = envelope["video"] as? Bool ?? false
            muted = false
            cameraOn = video
            speaker = video
            remoteImage = nil
            message = ""
            minimized = false
            state = "ringing"
            expire(after: 45, "Missed call")
            onRing(from, peerName, video)
            return
        }
        guard call == id, from == peer else { return }
        if type == "call-accept", state == "calling" {
            state = "connecting"
            expire(after: 15, "Couldn't connect the call")
            connect()
        } else if type == "call-end" {
            end(envelope["reason"] as? String == "busy" ? "\(peerName) is on another call"
                : state == "ringing" ? "Missed call" : "Call ended", tell: false)
        }
    }

    // Frames from them, on the network queue. Audio goes straight to the
    // speaker; video is decoded off the main thread, and a frame that comes
    // while the last is still decoding is skipped, so the picture never lags.
    nonisolated func frame(_ from: String, _ call: String, _ type: UInt8, _ data: Data) {
        if type == 1 {
            audio.play(data, call: call)
        } else if type == 2, wire.beginDecode() {
            CallWire.decoder.async { [wire] in
                let image = UIImage(data: data)?.preparingForDisplay()
                wire.endDecode()
                guard let image else { return }
                DispatchQueue.main.async {
                    MainActor.assumeIsolated {
                        guard call == self.id, from == self.peer else { return }
                        self.remoteImage = image
                    }
                }
            }
        }
        // Only the first frame needs the main thread, to mark the call live.
        if wire.markLive(call) {
            DispatchQueue.main.async {
                MainActor.assumeIsolated { if call == self.id, from == self.peer { self.goLive() } }
            }
        }
    }

    func mediaClosed(_ from: String, _ call: String) {
        if from == peer, call == id, state == "live" { end("Call ended", tell: false) }
    }

    func peerGone(_ id: String) {
        if id == peer, state != "idle" { end("\(peerName) went away", tell: false) }
    }

    private func goLive() {
        guard state == "connecting" else { return }
        timeout?.cancel()
        startedAt = Date()
        state = "live"
    }

    private func connect() {
        let call = id
        out = open(peer, call) { [weak self] in
            MainActor.assumeIsolated {
                guard let self, self.id == call, self.state == "live" || self.state == "connecting" else { return }
                self.end("Call dropped", tell: true)
            }
        }
        guard let out else { end("Couldn't reach \(peerName)", tell: true); return }
        wire.reset()
        audio.call = call
        audio.muted = muted
        audio.onFrame = { [weak out] pcm in out?.send(1, pcm) }
        do {
            try audio.start(video: video, speaker: speaker)
        } catch {
            message = "The microphone isn't available"
        }
        camera.onFrame = { [weak out] jpeg in out?.send(2, jpeg) }
        if video && cameraOn { camera.start() }
    }

    private func expire(after seconds: Double, _ text: String) {
        timeout?.cancel()
        let call = id
        timeout = Task { [weak self] in
            try? await Task.sleep(for: .seconds(seconds))
            guard !Task.isCancelled, let self, self.id == call, self.state != "live", self.state != "idle" else { return }
            self.end(text, tell: true)
        }
    }

    private func end(_ text: String, tell: Bool) {
        guard state != "idle" else { return }
        if tell, !peer.isEmpty { _ = send(peer, ["t": "call-end", "call": id]) }
        timeout?.cancel()
        out?.close()
        out = nil
        audio.stop()
        camera.stop()
        camera.onFrame = nil
        id = ""
        peer = ""
        remoteImage = nil
        startedAt = nil
        message = text
        minimized = false
        state = "idle"
        onEnd()
    }
}

// The microphone (with the iPhone's echo cancellation) and the speaker.
final class CallAudio: @unchecked Sendable {
    var onFrame: ((Data) -> Void)?
    var muted = false
    var call = ""

    private let engine = AVAudioEngine()
    private let player = AVAudioPlayerNode()
    private let wire = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: 48000, channels: 1, interleaved: true)!
    private let playback = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 1)!
    private var converter: AVAudioConverter?
    private var pending = Data()
    private var queued = 0
    // After the speaker runs dry, wait for a few frames before starting
    // again, so small Wi-Fi hiccups don't turn into crackles.
    private var priming: [AVAudioPCMBuffer] = []
    private static let primeFrames = 3
    private let lock = NSLock()
    private var running = false

    func start(video: Bool, speaker: Bool) throws {
        let session = AVAudioSession.sharedInstance()
        try session.setCategory(.playAndRecord, mode: video ? .videoChat : .voiceChat, options: speaker ? [.defaultToSpeaker] : [])
        try session.setActive(true)
        let input = engine.inputNode
        try? input.setVoiceProcessingEnabled(true)
        let format = input.outputFormat(forBus: 0)
        converter = AVAudioConverter(from: format, to: wire)
        input.installTap(onBus: 0, bufferSize: 1024, format: format) { [weak self] buffer, _ in self?.captured(buffer) }
        engine.attach(player)
        engine.connect(player, to: engine.mainMixerNode, format: playback)
        try engine.start()
        player.play()
        lock.withLock { running = true }
    }

    func route(speaker: Bool) {
        try? AVAudioSession.sharedInstance().overrideOutputAudioPort(speaker ? .speaker : .none)
    }

    func stop() {
        lock.withLock { running = false }
        engine.inputNode.removeTap(onBus: 0)
        player.stop()
        engine.stop()
        if engine.attachedNodes.contains(player) { engine.detach(player) }
        pending = Data()
        lock.withLock { priming.removeAll(); queued = 0 }
        try? AVAudioSession.sharedInstance().setActive(false, options: .notifyOthersOnDeactivation)
    }

    private func captured(_ buffer: AVAudioPCMBuffer) {
        guard let converter else { return }
        let ratio = wire.sampleRate / buffer.format.sampleRate
        let capacity = AVAudioFrameCount(Double(buffer.frameLength) * ratio) + 32
        guard let converted = AVAudioPCMBuffer(pcmFormat: wire, frameCapacity: capacity) else { return }
        var given = false
        _ = converter.convert(to: converted, error: nil) { _, status in
            if given { status.pointee = .noDataNow; return nil }
            given = true
            status.pointee = .haveData
            return buffer
        }
        guard let samples = converted.int16ChannelData else { return }
        let bytes = Int(converted.frameLength) * 2
        pending.append(Data(bytes: samples[0], count: bytes))
        while pending.count >= 1920 {
            var chunk = pending.prefix(1920)
            pending = Data(pending.dropFirst(1920))
            if muted { chunk = Data(count: 1920) }
            onFrame?(Data(chunk))
        }
    }

    // Their audio, on the network queue. If it piles up, drop a frame
    // rather than let the call fall further behind.
    func play(_ data: Data, call: String) {
        let ok = lock.withLock { running && queued < 12 && call == self.call }
        guard ok else { return }
        let frames = AVAudioFrameCount(data.count / 2)
        guard frames > 0, let buffer = AVAudioPCMBuffer(pcmFormat: playback, frameCapacity: frames),
              let out = buffer.floatChannelData else { return }
        buffer.frameLength = frames
        data.withUnsafeBytes { raw in
            let samples = raw.bindMemory(to: Int16.self)
            for i in 0..<Int(frames) { out[0][i] = Float(Int16(littleEndian: samples[i])) / 32768 }
        }
        let ready: [AVAudioPCMBuffer] = lock.withLock {
            if queued > 0 { return [buffer] }
            priming.append(buffer)
            guard priming.count >= CallAudio.primeFrames else { return [] }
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

// The front camera, as JPEGs about 15 times a second.
final class CallCamera: NSObject, AVCaptureVideoDataOutputSampleBufferDelegate, @unchecked Sendable {
    let session = AVCaptureSession()
    var onFrame: ((Data) -> Void)?
    private let queue = DispatchQueue(label: "sandesh.camera")
    private let context = CIContext()
    private var configured = false
    private var last: TimeInterval = 0

    func start() {
        queue.async { [self] in
            if !configured {
                session.beginConfiguration()
                session.sessionPreset = .vga640x480
                if let device = AVCaptureDevice.default(.builtInWideAngleCamera, for: .video, position: .front),
                   let input = try? AVCaptureDeviceInput(device: device), session.canAddInput(input) {
                    session.addInput(input)
                }
                let output = AVCaptureVideoDataOutput()
                output.videoSettings = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA]
                output.alwaysDiscardsLateVideoFrames = true
                output.setSampleBufferDelegate(self, queue: queue)
                if session.canAddOutput(output) { session.addOutput(output) }
                if let connection = output.connection(with: .video) {
                    if connection.isVideoRotationAngleSupported(90) { connection.videoRotationAngle = 90 }
                    if connection.isVideoMirroringSupported { connection.isVideoMirrored = true }
                }
                session.commitConfiguration()
                configured = true
            }
            if !session.isRunning { session.startRunning() }
        }
    }

    func stop() {
        queue.async { [self] in
            if session.isRunning { session.stopRunning() }
        }
    }

    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer, from connection: AVCaptureConnection) {
        let now = ProcessInfo.processInfo.systemUptime
        guard now - last >= 1.0 / 15, let onFrame, let pixels = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        last = now
        let image = CIImage(cvPixelBuffer: pixels)
        guard let space = CGColorSpace(name: CGColorSpace.sRGB),
              let jpeg = context.jpegRepresentation(of: image, colorSpace: space,
                                                    options: [CIImageRepresentationOption(rawValue: kCGImageDestinationLossyCompressionQuality as String): 0.55])
        else { return }
        onFrame(jpeg)
    }
}

// Bookkeeping shared with the network queue: whether a video frame is
// already being decoded, and whether this call has had its first frame.
final class CallWire: @unchecked Sendable {
    static let decoder = DispatchQueue(label: "sandesh.video-decode", qos: .userInteractive)
    private let lock = NSLock()
    private var decoding = false
    private var live = ""

    func beginDecode() -> Bool { lock.withLock { if decoding { return false }; decoding = true; return true } }
    func endDecode() { lock.withLock { decoding = false } }
    func reset() { lock.withLock { live = ""; decoding = false } }
    func markLive(_ call: String) -> Bool { lock.withLock { if live == call { return false }; live = call; return true } }
}
