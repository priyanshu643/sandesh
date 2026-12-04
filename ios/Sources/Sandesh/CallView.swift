import AVFoundation
import SwiftUI

// A call, full screen: their video (or their initials), yours in a corner,
// and glass buttons to answer, mute, switch the camera or speaker, and hang up.
struct CallView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        let call = model.call
        ZStack {
            Color.black.ignoresSafeArea()
            if let image = call.remoteImage {
                Image(uiImage: image)
                    .resizable()
                    .scaledToFill()
                    .ignoresSafeArea()
            } else {
                Backdrop().opacity(0.6)
                VStack(spacing: 16) {
                    Avatar(peer: Peer(id: call.peer, name: call.peerName), size: 120)
                        .phaseAnimator([1.0, 1.06]) { view, scale in
                            view.scaleEffect(call.state == "live" ? 1 : scale)
                        } animation: { _ in .easeInOut(duration: 0.9) }
                    Text(call.peerName).font(.largeTitle.bold())
                    status
                }
            }

            VStack {
                if call.state != "ringing" {
                    HStack {
                        Button { call.minimized = true } label: {
                            Image(systemName: "chevron.down")
                                .font(.title3.weight(.semibold))
                                .frame(width: 48, height: 48)
                                .contentShape(.circle)
                        }
                        .buttonStyle(.plain)
                        .glassEffect(.regular.interactive(), in: .circle)
                        .accessibilityLabel("Minimize")
                        Spacer()
                    }
                    .padding(.horizontal, 16)
                }
                if call.remoteImage != nil {
                    status.padding(.horizontal, 16).padding(.vertical, 8).glassEffect(.regular, in: .capsule).padding(.top, 12)
                }
                HStack {
                    Spacer()
                    if call.video && call.cameraOn && call.state != "ringing" {
                        CameraPreview(session: call.camera.session)
                            .frame(width: 110, height: 160)
                            .clipShape(.rect(cornerRadius: 18))
                            .overlay(RoundedRectangle(cornerRadius: 18).stroke(.white.opacity(0.3)))
                            .padding(.trailing, 16)
                    }
                }
                Spacer()
                controls
                    .padding(.bottom, 30)
            }
        }
        .preferredColorScheme(.dark)
    }

    private var status: some View {
        let call = model.call
        return TimelineView(.periodic(from: .now, by: 1)) { context in
            Text(statusText(call, now: context.date))
                .font(.headline.monospacedDigit())
                .foregroundStyle(.secondary)
        }
    }

    private func statusText(_ call: CallManager, now: Date) -> String {
        switch call.state {
        case "calling": return "Calling…"
        case "ringing": return call.video ? "Video call" : "Voice call"
        case "connecting": return "Connecting…"
        case "live":
            let s = Int(now.timeIntervalSince(call.startedAt ?? now))
            return String(format: "%d:%02d", s / 60, s % 60)
        default: return call.message
        }
    }

    private var controls: some View {
        let call = model.call
        return GlassEffectContainer(spacing: 24) {
            HStack(spacing: 24) {
                if call.state == "ringing" {
                    round(call.video ? "video.fill" : "phone.fill", tint: .green) { call.accept() }
                    round("phone.down.fill", tint: .red) { call.hangUp() }
                } else {
                    round(call.muted ? "mic.slash.fill" : "mic.fill", tint: call.muted ? .white : nil) { call.toggleMute() }
                    if call.video {
                        round(call.cameraOn ? "video.fill" : "video.slash.fill", tint: nil) { call.toggleCamera() }
                    }
                    round(call.speaker ? "speaker.wave.3.fill" : "speaker.fill", tint: call.speaker ? .white : nil) { call.toggleSpeaker() }
                    round("phone.down.fill", tint: .red) { call.hangUp() }
                }
            }
        }
    }

    private func round(_ symbol: String, tint: Color?, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.title2.weight(.semibold))
                .foregroundStyle(tint == .white ? Color.black : Color.white)
                .frame(width: 68, height: 68)
                .contentShape(.circle)
        }
        .buttonStyle(.plain)
        .glassEffect(tint.map { .regular.tint($0).interactive() } ?? .regular.interactive(), in: .circle)
    }
}

// The front camera, live, for the corner preview.
struct CameraPreview: UIViewRepresentable {
    let session: AVCaptureSession

    final class PreviewView: UIView {
        override class var layerClass: AnyClass { AVCaptureVideoPreviewLayer.self }
        var preview: AVCaptureVideoPreviewLayer { layer as! AVCaptureVideoPreviewLayer }
    }

    func makeUIView(context: Context) -> PreviewView {
        let view = PreviewView()
        view.preview.session = session
        view.preview.videoGravity = .resizeAspectFill
        return view
    }

    func updateUIView(_ view: PreviewView, context: Context) {}
}

// A call shrunk to a small floating card, so you can chat while you talk.
// Drag it anywhere; tap it to open the call again.
struct MiniCallView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        let call = model.call
        let ui = model.ui
        VStack(spacing: 0) {
            if let image = call.remoteImage {
                Image(uiImage: image)
                    .resizable()
                    .scaledToFill()
                    .frame(width: 130, height: 175)
                    .clipped()
            }
            HStack(spacing: 10) {
                VStack(alignment: .leading, spacing: 1) {
                    Text(call.peerName).font(.subheadline.bold()).lineLimit(1)
                    TimelineView(.periodic(from: .now, by: 1)) { context in
                        Text(elapsed(call, now: context.date)).font(.caption.monospacedDigit()).foregroundStyle(.secondary)
                    }
                }
                if call.remoteImage == nil { Spacer(minLength: 4) }
                Button { call.hangUp() } label: {
                    Image(systemName: "phone.down.fill")
                        .font(.footnote.weight(.bold))
                        .foregroundStyle(.white)
                        .frame(width: 34, height: 34)
                        .background(Color.red, in: .circle)
                }
                .buttonStyle(.plain)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
        }
        .frame(width: call.remoteImage == nil ? 200 : 130)
        .glassEffect(.regular.interactive(), in: .rect(cornerRadius: 20))
        .clipShape(.rect(cornerRadius: 20))
        .offset(x: ui.miniOffset.width + ui.miniDrag.width, y: ui.miniOffset.height + ui.miniDrag.height)
        .gesture(DragGesture()
            .onChanged { ui.miniDrag = $0.translation }
            .onEnded { value in
                ui.miniOffset.width += value.translation.width
                ui.miniOffset.height += value.translation.height
                ui.miniDrag = .zero
            })
        .onTapGesture { call.minimized = false }
        .padding(.top, 56)
        .padding(.trailing, 12)
    }

    private func elapsed(_ call: CallManager, now: Date) -> String {
        guard call.state == "live", let start = call.startedAt else { return call.state == "calling" ? "Calling…" : "Connecting…" }
        let s = Int(now.timeIntervalSince(start))
        return String(format: "%d:%02d", s / 60, s % 60)
    }
}
