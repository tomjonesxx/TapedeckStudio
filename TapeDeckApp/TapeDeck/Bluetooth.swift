import CoreBluetooth
import Foundation
import Observation

/// A way of talking to a TapeDeck: the real one over Bluetooth, or the demo device.
/// Both speak the same bytes, so the app's parsing is exercised either way.
@MainActor
protocol DeviceTransport: AnyObject {
    var onStatus: ((Data) -> Void)? { get set }
    var onEvent: ((Data) -> Void)? { get set }
    var onDisconnect: ((String?) -> Void)? { get set }
    func send(_ data: Data)
    func disconnect()
}

struct DiscoveredDevice: Identifiable {
    let id: UUID
    let name: String
    var rssi: Int
    let peripheral: CBPeripheral
}

/// Finds TapeDecks nearby and connects to them.
@MainActor
@Observable
final class BluetoothCentral: NSObject {
    private(set) var state: CBManagerState = .unknown
    private(set) var devices: [DiscoveredDevice] = []
    private(set) var scanning = false

    @ObservationIgnored private var manager: CBCentralManager!
    @ObservationIgnored private var pending: [UUID: (BLEConnection?) -> Void] = [:]
    @ObservationIgnored private var connections: [UUID: BLEConnection] = [:]
    @ObservationIgnored private var wantsScan = false

    override init() {
        super.init()
        manager = CBCentralManager(delegate: self, queue: .main)
    }

    func startScan() {
        wantsScan = true
        guard state == .poweredOn, !scanning else { return }
        devices.removeAll()
        manager.scanForPeripherals(withServices: [TapeDeckProtocol.service],
                                   options: [CBCentralManagerScanOptionAllowDuplicatesKey: true])
        scanning = true
    }

    func stopScan() {
        wantsScan = false
        if scanning { manager.stopScan() }
        scanning = false
    }

    /// Connects and sets up the TapeDeck service. The completion gets nil on failure.
    func connect(_ device: DiscoveredDevice, completion: @escaping (BLEConnection?) -> Void) {
        stopScan()
        pending[device.id] = completion
        manager.connect(device.peripheral)
    }

    func cancel(_ peripheral: CBPeripheral) {
        manager.cancelPeripheralConnection(peripheral)
    }
}

extension BluetoothCentral: CBCentralManagerDelegate {
    nonisolated func centralManagerDidUpdateState(_ central: CBCentralManager) {
        MainActor.assumeIsolated {
            state = central.state
            if state == .poweredOn, wantsScan { startScan() }
            if state != .poweredOn { scanning = false }
        }
    }

    nonisolated func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral,
                                    advertisementData: [String: Any], rssi RSSI: NSNumber) {
        MainActor.assumeIsolated {
            let name = advertisementData[CBAdvertisementDataLocalNameKey] as? String
                ?? peripheral.name ?? TapeDeckProtocol.deviceName
            if let i = devices.firstIndex(where: { $0.id == peripheral.identifier }) {
                devices[i].rssi = RSSI.intValue
            } else {
                devices.append(DiscoveredDevice(id: peripheral.identifier, name: name,
                                                rssi: RSSI.intValue, peripheral: peripheral))
            }
        }
    }

    nonisolated func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        MainActor.assumeIsolated {
            let connection = BLEConnection(peripheral: peripheral, central: self)
            connections[peripheral.identifier] = connection
            connection.setUp { [weak self] ready in
                guard let self else { return }
                let completion = self.pending.removeValue(forKey: peripheral.identifier)
                if !ready { self.cancel(peripheral) }
                completion?(ready ? connection : nil)
            }
        }
    }

    nonisolated func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral,
                                    error: Error?) {
        MainActor.assumeIsolated {
            pending.removeValue(forKey: peripheral.identifier)?(nil)
        }
    }

    nonisolated func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral,
                                    error: Error?) {
        MainActor.assumeIsolated {
            pending.removeValue(forKey: peripheral.identifier)?(nil)
            if let connection = connections.removeValue(forKey: peripheral.identifier) {
                connection.onDisconnect?(error == nil ? nil : "Lost connection to the TapeDeck.")
            }
        }
    }
}

/// One connected TapeDeck over Bluetooth.
@MainActor
final class BLEConnection: NSObject, DeviceTransport {
    var onStatus: ((Data) -> Void)?
    var onEvent: ((Data) -> Void)?
    var onDisconnect: ((String?) -> Void)?

    let peripheral: CBPeripheral
    private weak var central: BluetoothCentral?
    private var commandChar: CBCharacteristic?
    private var statusChar: CBCharacteristic?
    private var eventsChar: CBCharacteristic?
    private var ready: ((Bool) -> Void)?
    private var notifying = Set<CBUUID>()

    init(peripheral: CBPeripheral, central: BluetoothCentral) {
        self.peripheral = peripheral
        self.central = central
        super.init()
        peripheral.delegate = self
    }

    func setUp(_ done: @escaping (Bool) -> Void) {
        ready = done
        peripheral.discoverServices([TapeDeckProtocol.service])
        // Give up if the TapeDeck doesn't finish setting up within 10 s.
        DispatchQueue.main.asyncAfter(deadline: .now() + 10) { [weak self] in self?.finish(false) }
    }

    private func finish(_ ok: Bool) {
        guard let ready else { return }
        self.ready = nil
        ready(ok)
    }

    func send(_ data: Data) {
        guard let commandChar else { return }
        peripheral.writeValue(data, for: commandChar, type: .withResponse)
    }

    func disconnect() {
        central?.cancel(peripheral)
    }
}

extension BLEConnection: CBPeripheralDelegate {
    nonisolated func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        MainActor.assumeIsolated {
            guard let service = peripheral.services?.first(where: { $0.uuid == TapeDeckProtocol.service }) else {
                return finish(false)
            }
            peripheral.discoverCharacteristics(
                [TapeDeckProtocol.status, TapeDeckProtocol.command, TapeDeckProtocol.events], for: service)
        }
    }

    nonisolated func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService,
                                error: Error?) {
        MainActor.assumeIsolated {
            for c in service.characteristics ?? [] {
                switch c.uuid {
                case TapeDeckProtocol.status: statusChar = c
                case TapeDeckProtocol.command: commandChar = c
                case TapeDeckProtocol.events: eventsChar = c
                default: break
                }
            }
            guard let statusChar, let eventsChar, commandChar != nil else { return finish(false) }
            peripheral.setNotifyValue(true, for: statusChar)
            peripheral.setNotifyValue(true, for: eventsChar)
            peripheral.readValue(for: statusChar)
        }
    }

    nonisolated func peripheral(_ peripheral: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic,
                                error: Error?) {
        MainActor.assumeIsolated {
            guard error == nil else { return finish(false) }
            notifying.insert(characteristic.uuid)
            if notifying.contains(TapeDeckProtocol.status), notifying.contains(TapeDeckProtocol.events) {
                finish(true)
            }
        }
    }

    nonisolated func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic,
                                error: Error?) {
        MainActor.assumeIsolated {
            guard let value = characteristic.value else { return }
            switch characteristic.uuid {
            case TapeDeckProtocol.status: onStatus?(value)
            case TapeDeckProtocol.events: onEvent?(value)
            default: break
            }
        }
    }
}
