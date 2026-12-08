import PhotosUI
import SwiftUI
import UniformTypeIdentifiers

// A conversation with a person or a group. The + opens a little tray of
// Photos, Files and Folder; a person's chat also has call buttons on top.
struct ChatView: View {
    let chatId: String
    @Environment(AppModel.self) private var model

    private var draft: String {
        get { model.ui.drafts[chatId] ?? "" }
        nonmutating set { model.ui.drafts[chatId] = newValue }
    }

    var body: some View {
        @Bindable var ui = model.ui
        let messages = model.chats[chatId] ?? []
        let person = model.peers[chatId] ?? Peer(id: chatId, name: "Someone")
        let online = model.isOnline(chatId)
        ScrollView {
            LazyVStack(spacing: 3) {
                ForEach(Array(messages.enumerated()), id: \.element.id) { i, message in
                    let prev = i > 0 ? messages[i - 1] : nil
                    let grouped = prev.map { $0.out == message.out && $0.from == message.from && !$0.isNote
                        && message.ts - $0.ts < 120_000 } ?? false
                    Bubble(message: message, chatId: chatId, grouped: grouped,
                           transfer: message.offer.flatMap { id in model.transfers.first { $0.id == id } })
                        .padding(.top, grouped ? 0 : 8)
                        .transition(.asymmetric(insertion: .scale(scale: 0.85, anchor: message.out ? .bottomTrailing : .bottomLeading)
                                                    .combined(with: .opacity), removal: .opacity))
                }
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
            .animation(.spring(duration: 0.35, bounce: 0.25), value: messages.count)
        }
        .defaultScrollAnchor(.bottom)
        .scrollDismissesKeyboard(.interactively)
        .safeAreaInset(edge: .bottom) { composer }
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItem(placement: .principal) {
                VStack(spacing: 1) {
                    Text(person.name).font(.headline)
                    Group {
                        if person.isGroup {
                            Text(model.memberNames(chatId))
                        } else if person.isBlocked {
                            Text("Blocked")
                        } else {
                            Text("\(Image(systemName: "lock.fill")) ") + Text(online ? "Here now · Encrypted" : "Away · Encrypted")
                        }
                    }
                    .font(.caption2).foregroundStyle(.secondary).lineLimit(1)
                }
            }
            if person.isGroup {
                ToolbarItem(placement: .topBarTrailing) {
                    Menu {
                        Button("Add People", systemImage: "person.badge.plus") {
                            ui.newGroupPicked = []
                            ui.addingTo = chatId
                        }
                        Button("Delete Chat", systemImage: "trash") { ui.deletingChat = chatId }
                        Button("Leave Group", systemImage: "rectangle.portrait.and.arrow.right", role: .destructive) {
                            ui.leaving = chatId
                        }
                    } label: { Image(systemName: "ellipsis") }
                }
            } else {
                ToolbarItemGroup(placement: .topBarTrailing) {
                    Button { model.call.start(chatId, video: false) } label: { Image(systemName: "phone.fill") }
                        .disabled(!online)
                    Button { model.call.start(chatId, video: true) } label: { Image(systemName: "video.fill") }
                        .disabled(!online)
                    Menu {
                        if !person.isBlocked {
                            Button("See Their Screen", systemImage: "display") { model.remote.ask(chatId, "screen") }
                                .disabled(!online)
                            Button("Control Their Screen", systemImage: "cursorarrow.click.2") { model.remote.ask(chatId, "control") }
                                .disabled(!online)
                            Divider()
                        }
                        Button("Encryption", systemImage: "lock.fill") { ui.showingCode = chatId }
                        if person.isBlocked {
                            Button("Unblock", systemImage: "hand.raised.slash") { model.setBlocked(chatId, false) }
                        } else {
                            Button("Block", systemImage: "hand.raised.fill", role: .destructive) { ui.blocking = chatId }
                        }
                        Button("Delete Chat", systemImage: "trash", role: .destructive) { ui.deletingChat = chatId }
                    } label: { Image(systemName: "ellipsis") }
                }
            }
        }
        .onAppear { model.open(chatId) }
        .onDisappear { model.close(chatId) }
        .fileImporter(isPresented: Binding(get: { ui.pickingFiles || ui.pickingFolder },
                                           set: { if !$0 { ui.pickingFiles = false; ui.pickingFolder = false } }),
                      allowedContentTypes: ui.pickingFolder ? [.folder] : [.item],
                      allowsMultipleSelection: !ui.pickingFolder) { result in
            if case .success(let urls) = result, !urls.isEmpty { model.offer(urls: urls, to: chatId) }
        }
        .photosPicker(isPresented: $ui.pickingPhotos, selection: $ui.photos, maxSelectionCount: 100, matching: .any(of: [.images, .videos]),
                      preferredItemEncoding: .current)
        .onChange(of: ui.photos) { _, items in
            guard !items.isEmpty else { return }
            ui.photos = []
            sendPhotos(items)
        }
        .sheet(isPresented: Binding(get: { ui.addingTo == chatId }, set: { if !$0 { ui.addingTo = nil } })) {
            PeoplePicker(adding: chatId)
        }
        .confirmationDialog("Leave \(person.name)?", isPresented: Binding(get: { ui.leaving == chatId }, set: { if !$0 { ui.leaving = nil } }),
                            titleVisibility: .visible) {
            Button("Leave Group", role: .destructive) { model.leaveGroup(chatId) }
        } message: {
            Text("You'll stop getting its messages, and its chat is removed from this phone.")
        }
        .confirmationDialog("Block \(person.name)?", isPresented: Binding(get: { ui.blocking == chatId }, set: { if !$0 { ui.blocking = nil } }),
                            titleVisibility: .visible) {
            Button("Block", role: .destructive) { model.setBlocked(chatId, true) }
        } message: {
            Text("Their messages, files, calls and streams won't reach you. They aren't told.")
        }
        .confirmationDialog("Delete this chat?", isPresented: Binding(get: { ui.deletingChat == chatId }, set: { if !$0 { ui.deletingChat = nil } }),
                            titleVisibility: .visible) {
            Button("Delete for Me", role: .destructive) { model.deleteChat(chatId, forBoth: false) }
            if !person.isGroup {
                Button("Delete for Me and \(person.name)", role: .destructive) { model.deleteChat(chatId, forBoth: true) }
            }
        }
        .sheet(isPresented: Binding(get: { ui.showingCode == chatId }, set: { if !$0 { ui.showingCode = nil } })) {
            SafetyCodeView(name: person.name, code: model.safetyCode(chatId))
                .presentationDetents([.medium])
        }
    }

    @ViewBuilder private var composer: some View {
        if model.peers[chatId]?.isBlocked == true {
            HStack {
                Text("You blocked \(model.peers[chatId]?.name ?? "them").").foregroundStyle(.secondary)
                Spacer()
                Button("Unblock") { model.setBlocked(chatId, false) }.buttonStyle(.glass)
            }
            .padding(.horizontal, 18)
            .frame(minHeight: 52)
            .glassEffect(.regular, in: .capsule)
            .padding(.horizontal, 12)
            .padding(.bottom, 8)
        } else {
            messageComposer
        }
    }

    private var messageComposer: some View {
        @Bindable var ui = model.ui
        return GlassEffectContainer(spacing: 10) {
            VStack(alignment: .leading, spacing: 10) {
                if ui.attachOpen {
                    HStack(spacing: 10) {
                        attachButton("Photos", "photo.on.rectangle.angled") { ui.pickingPhotos = true }
                        attachButton("Files", "doc.fill") { ui.pickingFiles = true }
                        attachButton("Folder", "folder.fill") { ui.pickingFolder = true }
                    }
                    .transition(.move(edge: .bottom).combined(with: .opacity))
                }
                HStack(alignment: .bottom, spacing: 10) {
                    Button {
                        withAnimation(.spring(duration: 0.35, bounce: 0.3)) { ui.attachOpen.toggle() }
                    } label: {
                        Group {
                            if ui.preparing { ProgressView() } else {
                                Image(systemName: "plus").font(.title2.weight(.semibold))
                                    .rotationEffect(.degrees(ui.attachOpen ? 45 : 0))
                            }
                        }
                        .frame(width: 52, height: 52)
                        .contentShape(.circle)
                    }
                    .buttonStyle(.plain)
                    .glassEffect(.regular.interactive(), in: .circle)

                    TextField("Message", text: Binding(get: { draft }, set: { draft = $0 }), axis: .vertical)
                        .lineLimit(1...6)
                        .padding(.horizontal, 18)
                        .padding(.vertical, 14)
                        .frame(minHeight: 52)
                        .glassEffect(.regular.interactive(), in: .rect(cornerRadius: 26))

                    if !draft.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
                        Button(action: send) {
                            Image(systemName: "arrow.up").font(.title3.weight(.bold)).foregroundStyle(Color.ink)
                                .frame(width: 52, height: 52)
                                .contentShape(.circle)
                        }
                        .buttonStyle(.plain)
                        .glassEffect(.regular.tint(.sandesh).interactive(), in: .circle)
                        .transition(.scale(scale: 0.4).combined(with: .opacity))
                    }
                }
            }
            .padding(.horizontal, 12)
            .padding(.bottom, 8)
        }
        .animation(.spring(duration: 0.3, bounce: 0.3), value: draft.isEmpty)
        .sensoryFeedback(.impact(weight: .light), trigger: (model.chats[chatId] ?? []).filter(\.out).count)
    }

    private func attachButton(_ title: String, _ symbol: String, action: @escaping () -> Void) -> some View {
        Button {
            withAnimation(.spring(duration: 0.3)) { model.ui.attachOpen = false }
            action()
        } label: {
            Label(title, systemImage: symbol)
                .font(.subheadline.weight(.semibold))
                .padding(.horizontal, 16)
                .frame(height: 44)
                .contentShape(.capsule)
        }
        .buttonStyle(.plain)
        .glassEffect(.regular.interactive(), in: .capsule)
    }

    private func send() {
        model.send(draft, to: chatId)
        draft = ""
    }

    // Photos come out of the library as files copied into an outbox folder,
    // which goes away once they're sent.
    private func sendPhotos(_ items: [PhotosPickerItem]) {
        model.ui.preparing = true
        Task {
            let outbox = FileManager.default.temporaryDirectory.appendingPathComponent("outbox-" + UUID().uuidString)
            try? FileManager.default.createDirectory(at: outbox, withIntermediateDirectories: true)
            var urls: [URL] = []
            for item in items {
                guard let picked = try? await item.loadTransferable(type: PickedFile.self) else { continue }
                var target = outbox.appendingPathComponent(picked.url.lastPathComponent)
                var n = 2
                while FileManager.default.fileExists(atPath: target.path) {
                    let base = picked.url.deletingPathExtension().lastPathComponent
                    target = outbox.appendingPathComponent("\(base) (\(n)).\(picked.url.pathExtension)")
                    n += 1
                }
                if (try? FileManager.default.moveItem(at: picked.url, to: target)) != nil { urls.append(target) }
                try? FileManager.default.removeItem(at: picked.url.deletingLastPathComponent())
            }
            model.ui.preparing = false
            if urls.isEmpty {
                try? FileManager.default.removeItem(at: outbox)
                model.problem = "Couldn't read those photos"
            } else {
                model.offer(urls: urls, to: chatId, outbox: outbox)
            }
        }
    }
}

struct PickedFile: Transferable {
    let url: URL

    static var transferRepresentation: some TransferRepresentation {
        FileRepresentation(importedContentType: .item) { received in
            let folder = FileManager.default.temporaryDirectory.appendingPathComponent("pick-" + UUID().uuidString)
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let copy = folder.appendingPathComponent(received.file.lastPathComponent)
            try FileManager.default.copyItem(at: received.file, to: copy)
            return PickedFile(url: copy)
        }
    }
}

struct Bubble: View {
    @Environment(AppModel.self) private var model
    let message: Message
    let chatId: String
    let grouped: Bool
    let transfer: Transfer?

    var body: some View {
        if message.isNote {
            Text("\(message.out ? "You" : model.memberName(chatId, message.from ?? "")) \(message.text) · \(Format.time(message.ts))")
                .font(.caption2)
                .foregroundStyle(.secondary)
                .frame(maxWidth: .infinity)
                .padding(.vertical, 4)
        } else {
            HStack(alignment: .bottom, spacing: 4) {
                if message.out { Spacer(minLength: 56) }
                VStack(alignment: message.out ? .trailing : .leading, spacing: 2) {
                    if let from = message.from, !message.out, !grouped {
                        Text(model.memberName(chatId, from)).font(.caption.weight(.semibold)).foregroundStyle(.orange)
                            .padding(.leading, 12)
                    }
                    Group {
                        if message.offer != nil { fileCard } else { textBubble }
                    }
                    .contextMenu {
                        if !message.isDeleted {
                            if message.offer == nil {
                                Button("Copy", systemImage: "doc.on.doc") { UIPasteboard.general.string = message.text }
                            }
                            Button("Delete for Me", systemImage: "trash", role: .destructive) {
                                withAnimation { model.deleteMessage(message.id, in: chatId, forEveryone: false) }
                            }
                            if message.out && message.offer == nil {
                                Button("Delete for Everyone", systemImage: "trash.fill", role: .destructive) {
                                    withAnimation { model.deleteMessage(message.id, in: chatId, forEveryone: true) }
                                }
                            }
                        }
                    }
                    if message.out, message.status == "pending" {
                        Label(waitingText, systemImage: "clock").font(.caption2).foregroundStyle(.secondary)
                            .labelStyle(.titleAndIcon)
                    }
                }
                if !message.out { Spacer(minLength: 56) }
            }
        }
    }

    private var waitingText: String {
        if let waiting = message.waiting, !waiting.isEmpty, model.peers[chatId]?.isGroup == true {
            return "Waiting for \(waiting.count)"
        }
        return ""
    }

    @ViewBuilder private var textBubble: some View {
        if message.isDeleted {
            Label(message.out ? "You deleted this message" : "This message was deleted", systemImage: "nosign")
                .font(.subheadline.italic())
                .foregroundStyle(.secondary)
                .padding(.horizontal, 14)
                .padding(.vertical, 9)
                .overlay(RoundedRectangle(cornerRadius: 20).stroke(Color.secondary.opacity(0.4)))
        } else {
            plainBubble
        }
    }

    private var plainBubble: some View {
        Text(message.text)
            .textSelection(.enabled)
            .padding(.horizontal, 14)
            .padding(.vertical, 9)
            .foregroundStyle(message.out ? Color.ink : Color.primary)
            .background(message.out ? AnyShapeStyle(Color.sandesh) : AnyShapeStyle(Color(.secondarySystemBackground)),
                        in: .rect(cornerRadius: 20))
    }

    private var fileCard: some View {
        HStack(spacing: 12) {
            Image(systemName: isFolder ? "folder.fill" : "doc.fill")
                .font(.title2)
                .foregroundStyle(message.out ? Color.ink : Color.sandesh)
                .frame(width: 40, height: 40)
                .background(message.out ? Color.ink.opacity(0.1) : Color.sandesh.opacity(0.15), in: .rect(cornerRadius: 10))
            VStack(alignment: .leading, spacing: 2) {
                Text(message.text).font(.subheadline.weight(.semibold)).lineLimit(2)
                Text(status).font(.caption).opacity(0.7)
            }
        }
        .padding(10)
        .frame(maxWidth: 280, alignment: .leading)
        .foregroundStyle(message.out ? Color.ink : Color.primary)
        .background(message.out ? AnyShapeStyle(Color.sandesh) : AnyShapeStyle(Color(.secondarySystemBackground)),
                    in: .rect(cornerRadius: 18))
    }

    private var isFolder: Bool { transfer?.entries.contains { $0.p.contains("/") } ?? false }

    private var status: String {
        guard let t = transfer else { return "" }
        let size = Format.size(t.total)
        if let offers = message.offers, offers.count > 1 {
            let done = model.transfers.filter { offers.contains($0.id) && $0.state == "done" }.count
            return "\(size) · Sent to \(done) of \(offers.count) — see Files"
        }
        switch t.state {
        case "incoming": return "\(size) · Accept it in Files"
        case "waiting": return "\(size) · Waiting for them"
        case "active": return "\(size) · Moving — see Files"
        case "paused": return "\(size) · Paused"
        case "done": return "\(size) · \(t.out ? "Sent" : "Received")"
        case "declined": return "\(size) · Declined"
        case "cancelled": return "\(size) · Cancelled"
        default: return "\(size) · Stopped"
        }
    }
}

// The code two people compare to be sure nobody is in between.
struct SafetyCodeView: View {
    let name: String
    let code: String

    var body: some View {
        VStack(spacing: 18) {
            Image(systemName: "lock.shield.fill").font(.system(size: 44)).foregroundStyle(Color.sandesh)
            Text("End-to-end encrypted").font(.title2.bold())
            Text("Messages, files, calls and streams with \(name) go straight between your devices, locked with keys only the two of you hold.")
                .multilineTextAlignment(.center)
                .foregroundStyle(.secondary)
            Text(code)
                .font(.system(.title3, design: .monospaced))
                .multilineTextAlignment(.center)
                .padding()
                .frame(maxWidth: .infinity)
                .glassEffect(.regular, in: .rect(cornerRadius: 20))
            Text("If \(name) sees the same code, nobody is in between.")
                .font(.footnote)
                .foregroundStyle(.secondary)
        }
        .padding(24)
    }
}
