import Foundation

/// A pretend TapeDeck for the Simulator (which has no Bluetooth) and for trying the app
/// without the hardware. It answers in exactly the bytes the real Audio Kit sends.
@MainActor
final class DemoDevice: DeviceTransport {
    var onStatus: ((Data) -> Void)?
    var onEvent: ((Data) -> Void)?
    var onDisconnect: ((String?) -> Void)?

    private var status = DeviceStatus()
    private var files: [Recording]
    private var recordingStarted: Date?
    private var currentFile: String?
    private var timer: Timer?
    private var phase = 0.0

    init() {
        status.sdOK = true
        status.sdTotalMB = 60_853
        let now = Date()
        func rec(_ n: Int, minutes: Double, hoursAgo: Double) -> Recording {
            Recording(name: String(format: "REC_%04d.wav", n),
                      bytes: TapeDeckProtocol.wavHeaderBytes + Int(minutes * 60) * TapeDeckProtocol.bytesPerSecond,
                      modified: now.addingTimeInterval(-hoursAgo * 3600))
        }
        files = [rec(1, minutes: 0.1, hoursAgo: 50), rec(2, minutes: 1, hoursAgo: 49),
                 rec(3, minutes: 12.5, hoursAgo: 26), rec(4, minutes: 3.2, hoursAgo: 3),
                 Recording(name: "Bassline idea.wav", bytes: 44 + 95 * TapeDeckProtocol.bytesPerSecond,
                           modified: now.addingTimeInterval(-1800))]
        updateFree()
        timer = Timer.scheduledTimer(withTimeInterval: 0.2, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.tick() }
        }
    }

    private func updateFree() {
        let used = files.reduce(0) { $0 + $1.bytes } / (1024 * 1024)
        status.sdFreeMB = status.sdTotalMB - 120 - used
    }

    private func tick() {
        // Something musical-looking on the meters: a slow swell with a bit of jitter.
        phase += 0.2
        let base = 0.55 + 0.25 * sin(phase * 1.3)
        status.levelLeft = min(1, max(0, base + Double.random(in: -0.12...0.12)))
        status.levelRight = min(1, max(0, base + Double.random(in: -0.12...0.12)))
        if let started = recordingStarted {
            status.recordingSeconds = Int(Date().timeIntervalSince(started))
        }
        onStatus?(status.encoded())
    }

    private func reply(_ event: DeviceEvent, after delay: Double = 0.15) {
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            self?.onEvent?(event.encoded())
        }
    }

    func send(_ data: Data) {
        guard let command = DeviceCommand(data: data) else { return }
        let op = command.opcode.rawValue
        switch command {
        case .start:
            guard recordingStarted == nil else { return reply(.result(command: op, ok: false, message: "Already recording")) }
            let next = (files.compactMap { Int($0.name.dropFirst(4).prefix(4)) }.max() ?? 0) + 1
            currentFile = String(format: "REC_%04d.wav", next)
            recordingStarted = Date()
            status.recording = true
            status.recordingSeconds = 0
            reply(.result(command: op, ok: true, message: "Recording"))
        case .stop:
            guard let started = recordingStarted, let name = currentFile else {
                return reply(.result(command: op, ok: false, message: "Wasn't recording"))
            }
            let seconds = Int(Date().timeIntervalSince(started))
            files.append(Recording(name: name, bytes: 44 + seconds * TapeDeckProtocol.bytesPerSecond, modified: Date()))
            recordingStarted = nil
            currentFile = nil
            status.recording = false
            status.recordingSeconds = 0
            updateFree()
            reply(.result(command: op, ok: true, message: "Stopped"))
        case .setTime:
            break
        case .list:
            var all = files
            if let name = currentFile, let started = recordingStarted {
                all.append(Recording(name: name, bytes: 44 + Int(Date().timeIntervalSince(started)) * TapeDeckProtocol.bytesPerSecond,
                                     modified: Date()))
            }
            for (i, f) in all.enumerated() { reply(.file(f), after: 0.1 + Double(i) * 0.02) }
            reply(.listEnd(count: all.count), after: 0.15 + Double(all.count) * 0.02)
        case .delete(let name):
            let ok = name != currentFile && files.contains { $0.name == name }
            files.removeAll { $0.name == name && ok }
            updateFree()
            reply(.result(command: op, ok: ok, message: ok ? "Deleted" : "Couldn't delete that recording"))
        case .rename(let from, let to):
            let ok = from != currentFile && !files.contains { $0.name == to }
            if ok, let i = files.firstIndex(where: { $0.name == from }) { files[i].name = to }
            reply(.result(command: op, ok: ok, message: ok ? "Renamed" : "Couldn't rename (name taken or invalid)"))
        }
    }

    func disconnect() {
        timer?.invalidate()
        timer = nil
        onDisconnect?(nil)
    }
}
