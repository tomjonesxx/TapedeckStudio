import SwiftUI

struct DeviceView: View {
    @Environment(DeviceStore.self) private var store

    var body: some View {
        NavigationStack {
            Form {
                Section("Connection") {
                    LabeledContent("Device", value: store.deviceName)
                    LabeledContent("Link", value: store.isDemo ? "Demo (no hardware)" : "Bluetooth")
                    LabeledContent("Clock", value: "Set from this phone")
                }

                Section {
                    if store.status.sdOK {
                        VStack(alignment: .leading, spacing: 8) {
                            let total = max(1, store.status.sdTotalMB)
                            let used = total - store.status.sdFreeMB
                            ProgressView(value: Double(used), total: Double(total))
                            HStack {
                                Text("\(Format.megabytes(used)) used")
                                Spacer()
                                Text("\(Format.megabytes(store.status.sdFreeMB)) free")
                            }
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                        }
                        .padding(.vertical, 4)
                        LabeledContent("Recording time left", value: Format.hoursLeft(freeMB: store.status.sdFreeMB))
                    } else {
                        Label("No SD card", systemImage: "sdcard")
                            .foregroundStyle(.orange)
                    }
                } header: {
                    Text("SD card")
                } footer: {
                    Text("Recordings are 44.1 kHz, 16-bit stereo WAV files: about 10 MB a minute.")
                }

                Section {
                    Button("Disconnect", role: .destructive) { store.disconnect() }
                }
            }
            .navigationTitle("Device")
        }
    }
}
