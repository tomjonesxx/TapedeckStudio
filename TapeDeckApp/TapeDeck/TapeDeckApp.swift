import SwiftUI

@main
struct TapeDeckApp: App {
    @State private var store = DeviceStore()

    var body: some Scene {
        WindowGroup {
            RootView()
                .environment(store)
                .tint(Theme.accent)
        }
    }
}

enum Theme {
    static let accent = Color(red: 0.165, green: 0.333, blue: 1.0)
    static let record = Color(red: 0.92, green: 0.16, blue: 0.12)
    static let panel = Color(white: 0.11)
    static let meterOff = Color(white: 0.18)
}

struct RootView: View {
    @Environment(DeviceStore.self) private var store

    var body: some View {
        @Bindable var store = store
        Group {
            if store.isConnected {
                MainView()
            } else {
                ConnectView()
            }
        }
        .animation(.default, value: store.isConnected)
        .overlay(alignment: .top) {
            if let notice = store.notice {
                NoticeBanner(notice: notice)
                    .padding(.top, 8)
                    .transition(.move(edge: .top).combined(with: .opacity))
                    .task(id: notice.id) {
                        try? await Task.sleep(for: .seconds(2.5))
                        if store.notice?.id == notice.id { store.notice = nil }
                    }
            }
        }
        .animation(.spring(duration: 0.3), value: store.notice)
    }
}

struct NoticeBanner: View {
    let notice: DeviceStore.Notice

    var body: some View {
        Label(notice.text, systemImage: notice.isError ? "exclamationmark.triangle.fill" : "checkmark.circle.fill")
            .font(.subheadline.weight(.semibold))
            .foregroundStyle(notice.isError ? Color.orange : Color.green)
            .padding(.horizontal, 16)
            .padding(.vertical, 10)
            .background(.regularMaterial, in: Capsule())
    }
}

struct MainView: View {
    var body: some View {
        TabView {
            RecordView()
                .tabItem { Label("Record", systemImage: "record.circle") }
            RecordingsView()
                .tabItem { Label("Recordings", systemImage: "waveform") }
            DeviceView()
                .tabItem { Label("Device", systemImage: "slider.horizontal.3") }
        }
    }
}

// MARK: Formatting

enum Format {
    static func clock(_ seconds: Int) -> String {
        String(format: "%02d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60)
    }

    static func duration(_ t: TimeInterval) -> String {
        let s = Int(t.rounded())
        return s >= 3600 ? String(format: "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60)
                         : String(format: "%d:%02d", s / 60, s % 60)
    }

    static func megabytes(_ mb: Int) -> String {
        mb >= 1024 ? String(format: "%.1f GB", Double(mb) / 1024) : "\(mb) MB"
    }

    static func bytes(_ b: Int) -> String {
        ByteCountFormatter.string(fromByteCount: Int64(b), countStyle: .file)
    }

    /// Hours of stereo recording that fit in the free space.
    static func hoursLeft(freeMB: Int) -> String {
        let hours = Double(freeMB) * 1024 * 1024 / Double(TapeDeckProtocol.bytesPerSecond) / 3600
        return hours >= 10 ? "about \(Int(hours)) hours" : String(format: "about %.1f hours", hours)
    }
}
