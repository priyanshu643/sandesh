import PhotosUI
import SwiftUI
import UniformTypeIdentifiers

extension Color {
    static let sandesh = Color(red: 1, green: 0.839, blue: 0.039)   // #FFD60A, the icon's yellow
    static let ink = Color(red: 0.102, green: 0.106, blue: 0.149)   // #1a1b26
}

@main
struct SandeshApp: App {
    private let model = AppModel.shared
    @Environment(\.scenePhase) private var phase

    var body: some Scene {
        WindowGroup {
            RootView()
                .environment(model)
                .tint(.sandesh)
                .onChange(of: phase, initial: true) { _, phase in
                    if phase == .active { model.wake() } else if phase == .background { model.background() }
                }
        }
    }
}

struct RootView: View {
    @Environment(AppModel.self) private var model

    private var callShown: Bool { model.call.isActive && !(model.call.minimized && model.call.state != "ringing") }

    var body: some View {
        @Bindable var ui = model.ui
        Group {
            if model.myName.isEmpty {
                OnboardingView()
            } else {
                TabView(selection: $ui.tab) {
                    Tab("Chats", systemImage: "bubble.left.and.bubble.right.fill", value: "chats") { ChatsView() }
                        .badge(model.unreadPeople)
                    Tab("Groups", systemImage: "person.3.fill", value: "groups") { GroupsView() }
                        .badge(model.unreadGroups)
                    Tab("Files", systemImage: "arrow.up.arrow.down", value: "files") { FilesView() }
                        .badge(model.incomingCount)
                    Tab("Account", systemImage: "person.crop.circle.fill", value: "account") { AccountView() }
                        .badge(model.update != nil ? Text("New") : nil)
                }
                .tabBarMinimizeBehavior(.onScrollDown)
            }
        }
        .overlay(alignment: .topTrailing) {
            if model.call.isActive && model.call.minimized && model.call.state != "ringing" {
                MiniCallView()
                    .transition(.scale(scale: 0.6, anchor: .topTrailing).combined(with: .opacity))
            }
        }
        .animation(.spring(duration: 0.35), value: model.call.minimized)
        .fullScreenCover(isPresented: Binding(get: { callShown || model.live.watching != nil || model.remote.state != "idle" },
                                              set: { if !$0 { model.live.leave(); model.remote.end() } })) {
            // A call (ringing or open) comes first; then someone's screen; then a stream.
            Group {
                if callShown { CallView() } else if model.remote.state != "idle" { RemoteView() } else { LiveView() }
            }
            .environment(model)
        }
        .alert("Sandesh", isPresented: Binding(get: { model.problem != nil }, set: { if !$0 { model.problem = nil } })) {
            Button("OK", role: .cancel) {}
        } message: {
            Text(model.problem ?? "")
        }
        .alert(model.remote.message, isPresented: Binding(get: { !model.remote.message.isEmpty && model.remote.state == "idle" },
                                                          set: { if !$0 { model.remote.message = "" } })) {
            Button("OK", role: .cancel) {}
        }
    }
}

// MARK: - First launch

struct OnboardingView: View {
    @Environment(AppModel.self) private var model
    @FocusState private var focused: Bool

    var body: some View {
        @Bindable var ui = model.ui
        ZStack {
            Backdrop()
            VStack(spacing: 28) {
                Spacer()
                Image(systemName: "bubble.left.fill")
                    .font(.system(size: 64, weight: .semibold))
                    .foregroundStyle(Color.ink)
                    .overlay(Image(systemName: "arrow.down").font(.system(size: 24, weight: .heavy)).foregroundStyle(Color.sandesh).offset(y: -4))
                    .frame(width: 120, height: 120)
                    .glassEffect(.regular.tint(.sandesh), in: .rect(cornerRadius: 32))
                VStack(spacing: 8) {
                    Text("Sandesh").font(.largeTitle.bold())
                    Text("Chat, call and send files to people on the same Wi‑Fi. No internet, no account.")
                        .multilineTextAlignment(.center)
                        .foregroundStyle(.secondary)
                }
                GlassEffectContainer(spacing: 12) {
                    VStack(spacing: 12) {
                        TextField("What should friends call you?", text: $ui.onboardingName)
                            .textContentType(.name)
                            .submitLabel(.go)
                            .focused($focused)
                            .onSubmit(done)
                            .padding(.horizontal, 20)
                            .frame(height: 54)
                            .glassEffect(.regular.interactive(), in: .capsule)
                        Button(action: done) {
                            Text("Continue").font(.headline).frame(maxWidth: .infinity).frame(height: 40)
                        }
                        .buttonStyle(.glassProminent)
                        .disabled(Wire.cleanName(ui.onboardingName).isEmpty)
                    }
                }
                Spacer()
                Spacer()
            }
            .padding(28)
        }
        .onAppear { focused = true }
    }

    private func done() {
        withAnimation(.spring(duration: 0.5)) { _ = model.setName(model.ui.onboardingName) }
    }
}

// A soft, slowly drifting wash of the app's colors for the glass to sit on.
struct Backdrop: View {
    var body: some View {
        TimelineView(.animation(minimumInterval: 1 / 15)) { context in
            let t = Float(context.date.timeIntervalSinceReferenceDate.truncatingRemainder(dividingBy: 60) / 60 * 2 * .pi)
            MeshGradient(width: 3, height: 3, points: [
                [0, 0], [0.5, 0], [1, 0],
                [0, 0.5], [0.5 + 0.15 * sin(t), 0.5 + 0.15 * cos(t)], [1, 0.5],
                [0, 1], [0.5, 1], [1, 1],
            ], colors: [
                .sandesh.opacity(0.55), .orange.opacity(0.25), .sandesh.opacity(0.35),
                .orange.opacity(0.2), Color(.systemBackground), .yellow.opacity(0.2),
                Color(.systemBackground), .sandesh.opacity(0.25), Color(.systemBackground),
            ])
        }
        .ignoresSafeArea()
    }
}

// MARK: - People and groups

struct Avatar: View {
    let peer: Peer
    var online = false
    var size: CGFloat = 46

    private static let hues: [Color] = [.orange, .pink, .purple, .blue, .teal, .green, .indigo, .mint, .red, .cyan]

    var body: some View {
        let hue = Self.hues[peer.id.unicodeScalars.prefix(8).reduce(0) { $0 + Int($1.value) } % Self.hues.count]
        Group {
            if peer.isGroup {
                Image(systemName: "person.3.fill").font(.system(size: size * 0.34, weight: .semibold))
            } else {
                Text(initials).font(.system(size: size * 0.38, weight: .semibold, design: .rounded))
            }
        }
        .foregroundStyle(.white)
        .frame(width: size, height: size)
        .background(hue.gradient, in: peer.isGroup ? AnyShape(.rect(cornerRadius: size * 0.3)) : AnyShape(.circle))
        .overlay(alignment: .bottomTrailing) {
            if online && !peer.isGroup {
                Circle().fill(.green).frame(width: size * 0.28, height: size * 0.28)
                    .overlay(Circle().stroke(Color(.systemBackground), lineWidth: 2.5))
            }
        }
    }

    private var initials: String {
        let words = peer.name.split(separator: " ")
        let letters = words.prefix(2).compactMap(\.first).map(String.init).joined()
        return letters.isEmpty ? "?" : letters.uppercased()
    }
}

struct ChatRow: View {
    @Environment(AppModel.self) private var model
    let peer: Peer

    var body: some View {
        HStack(spacing: 14) {
            Avatar(peer: peer, online: model.online.contains(peer.id))
            VStack(alignment: .leading, spacing: 3) {
                HStack {
                    Text(peer.name).font(.headline).lineLimit(1)
                    Spacer()
                    if peer.lastTime > 0 {
                        Text(Format.time(peer.lastTime)).font(.caption).foregroundStyle(.secondary)
                    }
                }
                HStack {
                    Text(subtitle).font(.subheadline).foregroundStyle(.secondary).lineLimit(1)
                    Spacer()
                    if peer.unread > 0 {
                        Text("\(peer.unread)")
                            .font(.caption.bold()).foregroundStyle(Color.ink)
                            .padding(.horizontal, 7).frame(minWidth: 22, minHeight: 22)
                            .background(Color.sandesh, in: .capsule)
                    }
                }
            }
        }
        .padding(.vertical, 4)
    }

    private var subtitle: String {
        if !peer.lastText.isEmpty { return peer.lastText }
        if peer.isGroup { return model.memberNames(peer.id) }
        return model.online.contains(peer.id) ? "Here now" : "Away"
    }
}

struct UpdateBanner: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        if let update = model.update {
            HStack(spacing: 12) {
                Image(systemName: "arrow.down.app.fill").font(.title2).foregroundStyle(Color.sandesh)
                VStack(alignment: .leading, spacing: 2) {
                    Text("Sandesh \(update.version) is out").font(.subheadline.weight(.semibold))
                    Text("Plug in your iPhone and reinstall it from your laptop.").font(.caption).foregroundStyle(.secondary)
                }
                Spacer()
                if let url = URL(string: update.url) { Link("See", destination: url).font(.subheadline.weight(.semibold)) }
            }
            .padding(14)
            .glassEffect(.regular, in: .rect(cornerRadius: 20))
        }
    }
}

struct ChatsView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        @Bindable var ui = model.ui
        NavigationStack(path: $ui.chatPath) {
            List {
                if model.update != nil {
                    UpdateBanner().listRowSeparator(.hidden).listRowInsets(EdgeInsets(top: 6, leading: 16, bottom: 6, trailing: 16))
                }
                ForEach(model.live.available) { offer in
                    LiveRow(offer: offer).listRowSeparator(.hidden).listRowInsets(EdgeInsets(top: 6, leading: 16, bottom: 6, trailing: 16))
                }
                if !model.live.message.isEmpty {
                    Text(model.live.message).font(.footnote).foregroundStyle(.secondary)
                        .onTapGesture { model.live.message = "" }
                        .listRowSeparator(.hidden)
                }
                ForEach(model.people) { peer in
                    NavigationLink(value: peer.id) { ChatRow(peer: peer) }
                }
            }
            .listStyle(.plain)
            .overlay {
                if model.people.isEmpty {
                    ContentUnavailableView {
                        Label("Looking for friends", systemImage: "wifi")
                    } description: {
                        Text("Anyone on this Wi‑Fi who opens Sandesh shows up here.\nIf nobody does, check Settings › Sandesh › Local Network is on.")
                    }
                    .symbolEffect(.variableColor.iterative, options: .repeating)
                }
            }
            .navigationTitle("Chats")
            .navigationDestination(for: String.self) { ChatView(chatId: $0) }
        }
    }
}

struct GroupsView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        @Bindable var ui = model.ui
        NavigationStack(path: $ui.groupPath) {
            List(model.groups) { group in
                NavigationLink(value: group.id) { ChatRow(peer: group) }
            }
            .listStyle(.plain)
            .overlay {
                if model.groups.isEmpty {
                    ContentUnavailableView {
                        Label("No groups yet", systemImage: "person.3")
                    } description: {
                        Text("Make one to chat and share files with a few people at once.")
                    } actions: {
                        Button("New Group") { startNewGroup() }.buttonStyle(.glassProminent)
                    }
                }
            }
            .navigationTitle("Groups")
            .navigationDestination(for: String.self) { ChatView(chatId: $0) }
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button { startNewGroup() } label: { Image(systemName: "plus") }
                }
            }
            .sheet(isPresented: $ui.newGroupOpen) { PeoplePicker(adding: nil) }
        }
    }

    private func startNewGroup() {
        model.ui.newGroupName = ""
        model.ui.newGroupPicked = []
        model.ui.newGroupOpen = true
    }
}

// Picking people: for a new group (with its name), or to add to one.
struct PeoplePicker: View {
    @Environment(AppModel.self) private var model
    @Environment(\.dismiss) private var dismiss
    let adding: String?

    var body: some View {
        @Bindable var ui = model.ui
        let existing = Set(adding.map(model.members) ?? [])
        let choices = model.people.filter { !existing.contains($0.id) }
        NavigationStack {
            Form {
                if adding == nil {
                    Section("Name") {
                        TextField("Like Trip or Project", text: $ui.newGroupName)
                    }
                }
                Section(choices.isEmpty ? "Nobody else here yet" : "Who's in it?") {
                    ForEach(choices) { peer in
                        Button {
                            if ui.newGroupPicked.contains(peer.id) { ui.newGroupPicked.remove(peer.id) } else { ui.newGroupPicked.insert(peer.id) }
                        } label: {
                            HStack(spacing: 12) {
                                Avatar(peer: peer, online: model.online.contains(peer.id), size: 34)
                                Text(peer.name).foregroundStyle(.primary)
                                Spacer()
                                Image(systemName: ui.newGroupPicked.contains(peer.id) ? "checkmark.circle.fill" : "circle")
                                    .font(.title3)
                                    .foregroundStyle(ui.newGroupPicked.contains(peer.id) ? Color.sandesh : .secondary)
                            }
                        }
                    }
                }
            }
            .navigationTitle(adding == nil ? "New Group" : "Add People")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) {
                    Button(adding == nil ? "Create" : "Add") {
                        if let adding {
                            model.addToGroup(adding, people: ui.newGroupPicked)
                        } else if let group = model.createGroup(name: ui.newGroupName, people: ui.newGroupPicked) {
                            ui.groupPath = [group]
                        }
                        dismiss()
                    }
                    .disabled(ui.newGroupPicked.isEmpty || (adding == nil && Wire.cleanName(ui.newGroupName).isEmpty))
                }
            }
        }
        .presentationDetents([.medium, .large])
    }
}

@MainActor
func openFilesApp(_ url: URL) {
    var components = URLComponents(url: url, resolvingAgainstBaseURL: false)
    components?.scheme = "shareddocuments"
    if let target = components?.url { UIApplication.shared.open(target) }
}

// MARK: - Account

struct AccountView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        @Bindable var ui = model.ui
        NavigationStack {
            Form {
                if model.update != nil {
                    Section { UpdateBanner() }.listRowBackground(Color.clear).listRowInsets(EdgeInsets())
                }
                Section {
                    HStack(spacing: 16) {
                        Avatar(peer: Peer(id: model.myId, name: model.myName), size: 64)
                        VStack(alignment: .leading, spacing: 4) {
                            Text(model.myName).font(.title2.bold())
                            Text("\(model.online.count) online").font(.subheadline).foregroundStyle(.secondary)
                        }
                    }
                    .padding(.vertical, 6)
                }
                Section("Your name") {
                    HStack {
                        TextField("Name", text: $ui.accountName).textContentType(.name).submitLabel(.done)
                            .onSubmit { _ = model.setName(ui.accountName) }
                        if Wire.cleanName(ui.accountName) != model.myName && !Wire.cleanName(ui.accountName).isEmpty {
                            Button("Save") { _ = model.setName(ui.accountName) }.buttonStyle(.glassProminent)
                        }
                    }
                }
                Section {
                    NavigationLink {
                        ConnectionsView()
                    } label: {
                        LabeledContent("Connections", value: [model.lanOn ? "Local" : nil, model.tailscaleOn ? "Tailscale" : nil,
                                                              model.relayOn ? "Relay" : nil].compactMap { $0 }.joined(separator: " · "))
                    }
                }
                Section {
                    Toggle("Keep running in the background", isOn: Binding(get: { model.keepAwake }, set: { model.setKeepAwake($0) }))
                } footer: {
                    Text("So messages, files and calls still reach you after you leave Sandesh. It plays silence to stay awake, which uses some battery.")
                }
                Section {
                    LabeledContent("Received files", value: "Files › On My iPhone › Sandesh")
                    Button("Open in Files") { openFilesApp(model.store.documents) }
                    Button("Notification settings") {
                        if let url = URL(string: UIApplication.openNotificationSettingsURLString) { UIApplication.shared.open(url) }
                    }
                } footer: {
                    Text("Your chats stay on this phone. Sandesh talks to people directly, or through your own relay if you set one up, always encrypted end to end. It also asks GitHub whether a new version is out.")
                }
                Section("About") {
                    LabeledContent("Version", value: Updates.current)
                    LabeledContent("Your key", value: String(model.myId.prefix(16)) + "…")
                        .font(.footnote.monospaced())
                }
            }
            .navigationTitle("Account")
            .onAppear { ui.accountName = model.myName }
        }
    }
}
