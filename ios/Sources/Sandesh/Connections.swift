import SwiftUI

// How Sandesh reaches people. Every way can be on at once: the local
// network, Tailscale, a relay server, and addresses typed in by hand.
struct ConnectionsView: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        @Bindable var ui = model.ui
        Form {
            Section {
                Toggle("Local network", isOn: Binding(get: { model.lanOn }, set: { model.setLan($0) }))
            } footer: {
                Text("People on the same Wi‑Fi or hotspot show up on their own.")
            }
            Section {
                Toggle("Tailscale", isOn: Binding(get: { model.tailscaleOn }, set: { model.setTailscale($0) }))
            } footer: {
                Text("Everyone on your tailnet who runs Sandesh, wherever they are. Turn on Tailscale on this iPhone. A Linux computer with Sandesh finds this phone by itself; to reach a phone, add its 100.x address below."
                     + (model.tailscaleOn && !model.tailnet.isEmpty ? " Looking again on \(model.tailnet.count) Tailscale address\(model.tailnet.count == 1 ? "" : "es") Sandesh was found on." : ""))
            }
            Section {
                Toggle("Relay server", isOn: Binding(get: { model.relayOn }, set: { model.setRelayOn($0) }))
                    .disabled(model.relayLink.isEmpty)
                TextField("sandesh://relay?host=…", text: $ui.relayDraft, axis: .vertical)
                    .font(.footnote.monospaced())
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .lineLimit(1...3)
                HStack {
                    Button("Paste") { ui.relayDraft = UIPasteboard.general.string?.trimmingCharacters(in: .whitespacesAndNewlines) ?? "" }
                    Spacer()
                    if ui.relayDraft.trimmingCharacters(in: .whitespacesAndNewlines) != model.relayLink {
                        Button(ui.relayDraft.isEmpty ? "Remove" : "Use this relay") {
                            ui.connectionsProblem = model.setRelayLink(ui.relayDraft)
                        }
                        .buttonStyle(.glassProminent)
                    }
                }
                if model.relayOn && !model.relayStatus.isEmpty {
                    Text(model.relayStatus).font(.footnote).foregroundStyle(Color.sandesh)
                }
            } footer: {
                Text("For people on other networks. Run sandesh-relay on a server everyone can reach (it comes with the Linux app) and paste the link it prints.")
            }
            Section {
                HStack {
                    TextField("100.101.102.103 or laptop", text: $ui.addressDraft)
                        .textInputAutocapitalization(.never)
                        .autocorrectionDisabled()
                        .keyboardType(.URL)
                        .onSubmit(add)
                    Button("Add", action: add).disabled(ui.addressDraft.trimmingCharacters(in: .whitespaces).isEmpty)
                }
                ForEach(model.addresses, id: \.self) { address in
                    Text(address)
                        .swipeActions { Button("Remove", role: .destructive) { model.removeAddress(address) } }
                }
            } header: {
                Text("Addresses")
            } footer: {
                Text("Computers and phones to look for directly: another subnet, a VPN, or a Tailscale device by name or 100.x address. Swipe one to remove it.")
            }
            if let problem = ui.connectionsProblem {
                Section { Text(problem).foregroundStyle(.red) }
            }
            Section {
            } footer: {
                Text("Messages, calls and files are end-to-end encrypted whichever way they go. A relay only passes them along.")
            }
        }
        .navigationTitle("Connections")
        .onAppear {
            ui.relayDraft = model.relayLink
            ui.connectionsProblem = nil
        }
    }

    private func add() {
        model.ui.connectionsProblem = model.addAddress(model.ui.addressDraft)
        if model.ui.connectionsProblem == nil { model.ui.addressDraft = "" }
    }
}
