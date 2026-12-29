import Foundation
import Observation

/// Everything the app knows about the connected TapeDeck.
@MainActor
@Observable
final class DeviceStore {
    enum Connection: Equatable {
        case disconnected
        case connecting(String)
        case connected
    }

    struct Notice: Identifiable, Equatable {
        let id = UUID()
        let text: String
        let isError: Bool
    }

    let bluetooth = BluetoothCentral()

    private(set) var connection: Connection = .disconnected
    private(set) var deviceName = TapeDeckProtocol.deviceName
    private(set) var isDemo = false
    private(set) var status = DeviceStatus()
    private(set) var recordings: [Recording] = []
    private(set) var loadingList = false
    private(set) var commandInFlight = false
    var notice: Notice?
    var disconnectReason: String?

    @ObservationIgnored private var transport: DeviceTransport?
    @ObservationIgnored private var incoming: [Recording] = []
    @ObservationIgnored private var lastDeviceID: UUID? {
        get { UserDefaults.standard.string(forKey: "lastDevice").flatMap(UUID.init) }
        set { UserDefaults.standard.set(newValue?.uuidString, forKey: "lastDevice") }
    }

    var isConnected: Bool { connection == .connected }

    /// The TapeDeck this phone used last time, if it's nearby: connect without asking.
    func autoConnectIfKnown() {
        guard connection == .disconnected, let id = lastDeviceID,
              let device = bluetooth.devices.first(where: { $0.id == id }) else { return }
        connect(device)
    }

    func connect(_ device: DiscoveredDevice) {
        connection = .connecting(device.name)
        disconnectReason = nil
        bluetooth.connect(device) { [weak self] link in
            guard let self else { return }
            guard let link else {
                self.connection = .disconnected
                self.disconnectReason = "Couldn't connect to \(device.name). Is it switched on and nearby?"
                self.bluetooth.startScan()
                return
            }
            self.lastDeviceID = device.id
            self.attach(link, name: device.name, demo: false)
        }
    }

    func startDemo() {
        disconnectReason = nil
        bluetooth.stopScan()
        attach(DemoDevice(), name: "TapeDeck (demo)", demo: true)
    }

    func disconnect() {
        // Choosing to disconnect means "don't jump straight back in".
        if !isDemo { lastDeviceID = nil }
        transport?.disconnect()
    }

    private func attach(_ link: DeviceTransport, name: String, demo: Bool) {
        transport = link
        deviceName = name
        isDemo = demo
        link.onStatus = { [weak self] data in self?.receiveStatus(data) }
        link.onEvent = { [weak self] data in self?.receiveEvent(data) }
        link.onDisconnect = { [weak self] reason in self?.detached(reason) }
        connection = .connected
        send(.setTime(Date(), .current))  // so new recordings get real dates
        refreshList()
    }

    private func detached(_ reason: String?) {
        transport = nil
        connection = .disconnected
        status = DeviceStatus()
        recordings = []
        loadingList = false
        commandInFlight = false
        disconnectReason = reason
        isDemo = false
    }

    // MARK: Commands

    func startRecording() { send(.start, busy: true) }
    func stopRecording() { send(.stop, busy: true) }
    func delete(_ r: Recording) { send(.delete(r.name), busy: true) }

    func rename(_ r: Recording, to newTitle: String) {
        let clean = Self.cleanTitle(newTitle)
        guard !clean.isEmpty, clean != r.title else { return }
        send(.rename(from: r.name, to: clean + ".wav"), busy: true)
    }

    func refreshList() {
        guard isConnected else { return }
        incoming = []
        loadingList = true
        send(.list)
    }

    /// The SD card only takes simple names: letters, numbers, spaces, dashes and underscores.
    static func cleanTitle(_ s: String) -> String {
        let allowed = CharacterSet.alphanumerics.union(CharacterSet(charactersIn: " -_"))
        let filtered = String(s.unicodeScalars.filter { allowed.contains($0) && $0.isASCII })
        return String(filtered.trimmingCharacters(in: .whitespaces).prefix(50))
    }

    private func send(_ command: DeviceCommand, busy: Bool = false) {
        if busy { commandInFlight = true }
        transport?.send(command.encoded())
    }

    // MARK: Incoming

    private func receiveStatus(_ data: Data) {
        guard let new = DeviceStatus(data: data) else { return }
        let finishedRecording = status.recording && !new.recording
        status = new
        if finishedRecording { refreshList() }
    }

    private func receiveEvent(_ data: Data) {
        guard let event = DeviceEvent(data: data) else { return }
        switch event {
        case .file(let r):
            incoming.append(r)
        case .listEnd:
            recordings = incoming.sorted { ($0.modified ?? .distantPast, $0.name) > ($1.modified ?? .distantPast, $1.name) }
            loadingList = false
        case .result(let command, let ok, let message):
            commandInFlight = false
            let op = TapeDeckProtocol.Opcode(rawValue: command)
            if !ok || op == .delete || op == .rename { notice = Notice(text: message, isError: !ok) }
            if op == .start || op == .delete || op == .rename { refreshList() }
            if op == .list, !ok { loadingList = false }
        }
    }
}
