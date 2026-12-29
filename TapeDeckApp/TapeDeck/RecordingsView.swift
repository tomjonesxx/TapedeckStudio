import SwiftUI

struct RecordingsView: View {
    @Environment(DeviceStore.self) private var store
    @State private var renaming: Recording?
    @State private var newTitle = ""
    @State private var deleting: Recording?

    var body: some View {
        NavigationStack {
            Group {
                if store.recordings.isEmpty && !store.loadingList {
                    ContentUnavailableView("No recordings yet", systemImage: "waveform",
                                           description: Text("Press the big red button on the TapeDeck, or on the Record tab."))
                } else {
                    list
                }
            }
            .navigationTitle("Recordings")
            .toolbar {
                if store.loadingList {
                    ToolbarItem(placement: .topBarTrailing) { ProgressView() }
                }
            }
            .refreshable { store.refreshList() }
            .alert("Rename recording", isPresented: renameShown) {
                TextField("Name", text: $newTitle)
                    .textInputAutocapitalization(.sentences)
                Button("Rename") {
                    if let r = renaming { store.rename(r, to: newTitle) }
                }
                Button("Cancel", role: .cancel) {}
            } message: {
                Text("Letters, numbers, spaces, - and _ only.")
            }
            .confirmationDialog("Delete \(deleting?.title ?? "")?", isPresented: deleteShown, titleVisibility: .visible) {
                Button("Delete", role: .destructive) {
                    if let r = deleting { store.delete(r) }
                }
            } message: {
                Text("It will be erased from the TapeDeck's SD card. This can't be undone.")
            }
        }
    }

    private var list: some View {
        List {
            Section {
                ForEach(store.recordings) { r in
                    let live = isLive(r)
                    RecordingRow(recording: r, live: live)
                        .swipeActions(edge: .trailing) {
                            if !live {
                                Button(role: .destructive) { deleting = r } label: {
                                    Label("Delete", systemImage: "trash")
                                }
                                Button { startRename(r) } label: {
                                    Label("Rename", systemImage: "pencil")
                                }
                                .tint(Theme.accent)
                            }
                        }
                        .contextMenu {
                            if !live {
                                Button { startRename(r) } label: { Label("Rename", systemImage: "pencil") }
                                Button(role: .destructive) { deleting = r } label: { Label("Delete", systemImage: "trash") }
                            }
                        }
                }
            } footer: {
                if !store.recordings.isEmpty {
                    let total = store.recordings.reduce(0) { $0 + $1.duration }
                    Text("\(store.recordings.count) recordings · \(Format.duration(total)) in total. Playing and sharing recordings comes in the next version, over WiFi.")
                }
            }
        }
    }

    /// The newest file while the TapeDeck is recording is the one being written.
    private func isLive(_ r: Recording) -> Bool {
        guard store.status.recording else { return false }
        return r.name == store.recordings.map(\.name).filter { $0.hasPrefix("REC_") }.max()
    }

    private func startRename(_ r: Recording) {
        newTitle = r.title
        renaming = r
    }

    private var renameShown: Binding<Bool> {
        Binding(get: { renaming != nil }, set: { if !$0 { renaming = nil } })
    }

    private var deleteShown: Binding<Bool> {
        Binding(get: { deleting != nil }, set: { if !$0 { deleting = nil } })
    }
}

struct RecordingRow: View {
    let recording: Recording
    let live: Bool

    var body: some View {
        HStack(spacing: 12) {
            Image(systemName: live ? "record.circle.fill" : "waveform")
                .font(.title3)
                .foregroundStyle(live ? Theme.record : Theme.accent)
                .frame(width: 28)
            VStack(alignment: .leading, spacing: 3) {
                Text(recording.title)
                    .font(.body.weight(.medium))
                Text(subtitle)
                    .font(.footnote)
                    .foregroundStyle(.secondary)
            }
            Spacer()
            Text(live ? "recording" : Format.duration(recording.duration))
                .font(.subheadline.monospacedDigit())
                .foregroundStyle(live ? Theme.record : .secondary)
        }
        .padding(.vertical, 2)
    }

    private var subtitle: String {
        let size = Format.bytes(recording.bytes)
        guard let date = recording.modified else { return size }
        return "\(date.formatted(.relative(presentation: .named))) · \(size)"
    }
}
