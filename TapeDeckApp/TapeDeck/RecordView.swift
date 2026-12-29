import SwiftUI

struct RecordView: View {
    @Environment(DeviceStore.self) private var store

    private var status: DeviceStatus { store.status }

    var body: some View {
        VStack(spacing: 0) {
            DeviceHeader()
                .padding(.horizontal, 20)
                .padding(.top, 8)

            Spacer(minLength: 20)

            VStack(spacing: 10) {
                Text(Format.clock(status.recording ? status.recordingSeconds : 0))
                    .font(.system(size: 56, weight: .semibold, design: .monospaced))
                    .foregroundStyle(status.recording ? .primary : .secondary)
                    .contentTransition(.numericText())
                    .animation(.default, value: status.recordingSeconds)
                stateLine
            }

            Spacer(minLength: 24)

            VStack(spacing: 10) {
                LevelMeter(label: "L", level: status.levelLeft)
                LevelMeter(label: "R", level: status.levelRight)
            }
            .padding(.horizontal, 28)

            Spacer(minLength: 24)

            RecordButton(recording: status.recording, enabled: status.sdOK && !store.commandInFlight) {
                status.recording ? store.stopRecording() : store.startRecording()
            }

            Spacer(minLength: 20)

            if status.sdOK {
                Text("\(Format.megabytes(status.sdFreeMB)) free · \(Format.hoursLeft(freeMB: status.sdFreeMB))")
                    .font(.footnote)
                    .foregroundStyle(.secondary)
                    .padding(.bottom, 16)
            }
        }
    }

    @ViewBuilder
    private var stateLine: some View {
        if !status.sdOK {
            Label("No SD card in the TapeDeck", systemImage: "sdcard")
                .foregroundStyle(.orange)
        } else if status.recording {
            HStack(spacing: 8) {
                Circle().fill(Theme.record).frame(width: 10, height: 10)
                    .symbolEffect(.pulse)
                Text("Recording").foregroundStyle(Theme.record)
            }
            .font(.headline)
        } else {
            Text("Ready to record").font(.headline).foregroundStyle(.secondary)
        }
    }
}

struct DeviceHeader: View {
    @Environment(DeviceStore.self) private var store

    var body: some View {
        HStack(spacing: 8) {
            Circle().fill(.green).frame(width: 8, height: 8)
            Text(store.deviceName)
                .font(.subheadline.weight(.semibold))
            Spacer()
            if store.isDemo {
                Text("DEMO")
                    .font(.caption2.weight(.bold))
                    .padding(.horizontal, 6)
                    .padding(.vertical, 2)
                    .background(Theme.accent.opacity(0.25), in: Capsule())
                    .foregroundStyle(Theme.accent)
            }
        }
    }
}

/// Segmented meter: green, amber from -12 dBFS, red from -3 dBFS.
struct LevelMeter: View {
    let label: String
    let level: Double  // 0...1 over -60...0 dBFS

    private let segments = 30

    var body: some View {
        HStack(spacing: 10) {
            Text(label)
                .font(.caption.weight(.bold).monospaced())
                .foregroundStyle(.secondary)
                .frame(width: 12)
            HStack(spacing: 3) {
                ForEach(0..<segments, id: \.self) { i in
                    let position = Double(i + 1) / Double(segments)
                    RoundedRectangle(cornerRadius: 2)
                        .fill(position <= level ? color(at: position) : Theme.meterOff)
                }
            }
            .frame(height: 14)
            .animation(.linear(duration: 0.12), value: level)
        }
        .accessibilityElement()
        .accessibilityLabel("\(label == "L" ? "Left" : "Right") level")
        .accessibilityValue("\(Int(level * 60 - 60)) dB")
    }

    private func color(at position: Double) -> Color {
        let db = position * 60 - 60
        if db > -3 { return .red }
        if db > -12 { return .yellow }
        return .green
    }
}

struct RecordButton: View {
    let recording: Bool
    let enabled: Bool
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            ZStack {
                Circle()
                    .strokeBorder(Color.white.opacity(0.85), lineWidth: 5)
                    .frame(width: 132, height: 132)
                RoundedRectangle(cornerRadius: recording ? 10 : 50)
                    .fill(Theme.record)
                    .frame(width: recording ? 52 : 100, height: recording ? 52 : 100)
            }
            .animation(.spring(duration: 0.35), value: recording)
        }
        .buttonStyle(.plain)
        .disabled(!enabled)
        .opacity(enabled ? 1 : 0.4)
        .sensoryFeedback(.impact, trigger: recording)
        .accessibilityLabel(recording ? "Stop recording" : "Start recording")
    }
}
