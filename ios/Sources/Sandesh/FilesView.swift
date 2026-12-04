import SwiftUI

// Every file sent and received, newest first, with live speed.
struct FilesView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        NavigationStack {
            List(model.transfers) { t in
                TransferRow(transfer: t, speed: model.speeds[t.id] ?? 0)
            }
            .listStyle(.plain)
            .animation(.spring(duration: 0.35), value: model.transfers.map(\.state))
            .overlay {
                if model.transfers.isEmpty {
                    ContentUnavailableView("No files yet", systemImage: "arrow.up.arrow.down",
                                           description: Text("Files you send or receive show up here, with their speed."))
                }
            }
            .navigationTitle("Files")
            .toolbar {
                ToolbarItem(placement: .topBarLeading) {
                    if model.transfers.contains(where: \.isFinal) {
                        Button("Clear") { withAnimation { model.clearFinished() } }
                    }
                }
                ToolbarItem(placement: .topBarTrailing) {
                    Button { openFilesApp(model.store.documents) } label: { Image(systemName: "folder") }
                }
            }
        }
    }
}

struct TransferRow: View {
    @Environment(AppModel.self) private var model
    let transfer: Transfer
    let speed: Double

    var body: some View {
        let t = transfer
        VStack(alignment: .leading, spacing: 10) {
            HStack(spacing: 12) {
                Image(systemName: t.out ? "arrow.up.circle.fill" : "arrow.down.circle.fill")
                    .font(.system(size: 30))
                    .foregroundStyle(t.state == "done" ? Color.green : Color.sandesh)
                    .contentTransition(.symbolEffect(.replace))
                VStack(alignment: .leading, spacing: 2) {
                    Text(t.name).font(.headline).lineLimit(1)
                    Text("\(t.out ? "To" : "From") \(t.who) · \(Format.size(t.total))")
                        .font(.subheadline).foregroundStyle(.secondary).lineLimit(1)
                }
            }
            if t.state == "active" || t.state == "paused" || (t.state == "failed" && !t.out && t.done > 0) {
                ProgressView(value: t.fraction)
                    .tint(t.state == "active" ? Color.sandesh : .secondary)
                    .animation(.linear(duration: 0.25), value: t.fraction)
                HStack {
                    Text(t.state == "active" ? (speed > 0 ? Format.speed(speed) : "Connecting…") : stateText)
                    Spacer()
                    Text(t.state == "active" ? Format.eta(remaining: t.total - t.done, speed: speed)
                                             : "\(Format.size(t.done)) of \(Format.size(t.total))")
                }
                .font(.caption.monospacedDigit())
                .foregroundStyle(.secondary)
            } else {
                Text(stateText).font(.caption).foregroundStyle(t.state == "failed" ? Color.red : .secondary)
            }
            buttons
        }
        .padding(.vertical, 6)
    }

    private var stateText: String {
        let t = transfer
        switch t.state {
        case "incoming": return "Wants to send you this"
        case "waiting": return "Waiting for \(t.peerName) to accept"
        case "paused": return "Paused"
        case "done": return t.out ? "Sent" : "Saved in Files › On My iPhone › Sandesh"
        case "declined": return t.out ? "\(t.peerName) declined" : "Declined"
        case "cancelled": return "Cancelled"
        case "failed": return t.error.isEmpty ? "Stopped" : t.error
        default: return t.error
        }
    }

    @ViewBuilder private var buttons: some View {
        let t = transfer
        GlassEffectContainer {
            HStack(spacing: 8) {
                switch t.state {
                case "incoming":
                    Button("Accept") { model.accept(t.id) }.buttonStyle(.glassProminent)
                    Button("Decline") { model.decline(t.id) }.buttonStyle(.glass)
                case "active":
                    if !t.out { Button("Pause") { model.pause(t.id) }.buttonStyle(.glass) }
                    Button("Cancel", role: .destructive) { model.cancel(t.id) }.buttonStyle(.glass)
                case "waiting":
                    Button("Cancel", role: .destructive) { model.cancel(t.id) }.buttonStyle(.glass)
                case "paused", "failed":
                    if !t.out {
                        Button("Resume") { model.resume(t.id) }.buttonStyle(.glassProminent)
                        Button("Cancel", role: .destructive) { model.cancel(t.id) }.buttonStyle(.glass)
                    }
                case "done":
                    if !t.out, let url = model.fileURL(t) {
                        if t.entries.count == 1 {
                            ShareLink(item: url) { Label("Open", systemImage: "square.and.arrow.up") }.buttonStyle(.glass)
                        }
                        Button("Show in Files", systemImage: "folder") { openFilesApp(url.deletingLastPathComponent()) }
                            .buttonStyle(.glass)
                    }
                default:
                    EmptyView()
                }
            }
            .controlSize(.small)
        }
    }
}
