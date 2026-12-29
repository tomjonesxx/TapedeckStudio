import CoreBluetooth
import Foundation

/// The Bluetooth protocol spoken by the TapeDeck's Audio Kit.
/// Mirrors firmware/common/ble_protocol.h: change both together. All integers are little-endian.
enum TapeDeckProtocol {
    static let deviceName = "TapeDeck"
    static let service = CBUUID(string: "4DAAFC9F-1818-4F61-AECE-C7A3829C4975")
    static let status = CBUUID(string: "4827D53A-1B85-4F3A-AE32-5ECE2F578403")
    static let command = CBUUID(string: "918401AA-4DF6-4A81-B527-6C387E182EA0")
    static let events = CBUUID(string: "46B3485D-533D-4431-8D1A-F50EDDACC5D3")

    enum Opcode: UInt8 {
        case start = 0x01, stop = 0x02, setTime = 0x03
        case list = 0x10, delete = 0x11, rename = 0x12
    }

    enum EventType: UInt8 {
        case file = 0x10, listEnd = 0x11, result = 0x20
    }

    /// Bytes per second of the recorder's WAV files (44.1 kHz, 16-bit, stereo).
    static let bytesPerSecond = 44_100 * 2 * 2
    static let wavHeaderBytes = 44
}

struct DeviceStatus: Equatable {
    var recording = false
    var sdOK = false
    var recordingSeconds: Int = 0
    /// Peak levels, 0...1 on a -60...0 dBFS scale.
    var levelLeft: Double = 0
    var levelRight: Double = 0
    var sdFreeMB: Int = 0
    var sdTotalMB: Int = 0

    init() {}

    /// Parses the 16-byte STATUS characteristic.
    init?(data: Data) {
        let b = [UInt8](data)
        guard b.count >= 16, b[0] == 1 else { return nil }
        recording = b[1] & 0x01 != 0
        sdOK = b[1] & 0x02 != 0
        recordingSeconds = Int(b.u32(at: 2))
        levelLeft = Double(b[6]) / 255
        levelRight = Double(b[7]) / 255
        sdFreeMB = Int(b.u32(at: 8))
        sdTotalMB = Int(b.u32(at: 12))
    }

    func encoded() -> Data {
        var b = [UInt8](repeating: 0, count: 16)
        b[0] = 1
        b[1] = (recording ? 0x01 : 0) | (sdOK ? 0x02 : 0)
        b.put32(UInt32(recordingSeconds), at: 2)
        b[6] = UInt8(max(0, min(255, levelLeft * 255)))
        b[7] = UInt8(max(0, min(255, levelRight * 255)))
        b.put32(UInt32(sdFreeMB), at: 8)
        b.put32(UInt32(sdTotalMB), at: 12)
        return Data(b)
    }
}

struct Recording: Identifiable, Equatable {
    var name: String
    var bytes: Int
    var modified: Date?

    var id: String { name }
    var title: String { name.hasSuffix(".wav") || name.hasSuffix(".WAV") ? String(name.dropLast(4)) : name }
    var duration: TimeInterval {
        Double(max(0, bytes - TapeDeckProtocol.wavHeaderBytes)) / Double(TapeDeckProtocol.bytesPerSecond)
    }
}

/// Something that came back on the EVENTS characteristic.
enum DeviceEvent {
    case file(Recording)
    case listEnd(count: Int)
    case result(command: UInt8, ok: Bool, message: String)

    init?(data: Data) {
        let b = [UInt8](data)
        guard let first = b.first, let type = TapeDeckProtocol.EventType(rawValue: first) else { return nil }
        switch type {
        case .file:
            guard b.count >= 9 else { return nil }
            let size = Int(b.u32(at: 1))
            let stamp = b.u32(at: 5)
            let name = String(decoding: b[9...], as: UTF8.self)
            self = .file(Recording(name: name, bytes: size,
                                   modified: stamp == 0 ? nil : Date(timeIntervalSince1970: TimeInterval(stamp))))
        case .listEnd:
            guard b.count >= 3 else { return nil }
            self = .listEnd(count: Int(b[1]) | Int(b[2]) << 8)
        case .result:
            guard b.count >= 3 else { return nil }
            self = .result(command: b[1], ok: b[2] == 1, message: String(decoding: b[3...], as: UTF8.self))
        }
    }

    func encoded() -> Data {
        switch self {
        case .file(let r):
            var b: [UInt8] = [TapeDeckProtocol.EventType.file.rawValue, 0, 0, 0, 0, 0, 0, 0, 0]
            b.put32(UInt32(r.bytes), at: 1)
            b.put32(UInt32(r.modified?.timeIntervalSince1970 ?? 0), at: 5)
            return Data(b + Array(r.name.utf8))
        case .listEnd(let count):
            return Data([TapeDeckProtocol.EventType.listEnd.rawValue, UInt8(count & 0xFF), UInt8(count >> 8)])
        case .result(let command, let ok, let message):
            return Data([TapeDeckProtocol.EventType.result.rawValue, command, ok ? 1 : 0] + Array(message.utf8))
        }
    }
}

/// Commands written to the COMMAND characteristic.
enum DeviceCommand {
    case start, stop, list
    case setTime(Date, TimeZone)
    case delete(String)
    case rename(from: String, to: String)

    var opcode: TapeDeckProtocol.Opcode {
        switch self {
        case .start: .start
        case .stop: .stop
        case .list: .list
        case .setTime: .setTime
        case .delete: .delete
        case .rename: .rename
        }
    }

    func encoded() -> Data {
        var b: [UInt8] = [opcode.rawValue]
        switch self {
        case .start, .stop, .list:
            break
        case .setTime(let date, let zone):
            var seconds = Int64(date.timeIntervalSince1970).littleEndian
            var offset = Int16(zone.secondsFromGMT(for: date) / 60).littleEndian
            b += withUnsafeBytes(of: &seconds) { Array($0) }
            b += withUnsafeBytes(of: &offset) { Array($0) }
        case .delete(let name):
            b += Array(name.utf8)
        case .rename(let from, let to):
            b += Array(from.utf8) + [0] + Array(to.utf8)
        }
        return Data(b)
    }

    init?(data: Data) {
        let b = [UInt8](data)
        guard let first = b.first, let op = TapeDeckProtocol.Opcode(rawValue: first) else { return nil }
        let text = String(decoding: b.dropFirst(), as: UTF8.self)
        switch op {
        case .start: self = .start
        case .stop: self = .stop
        case .list: self = .list
        case .setTime: self = .setTime(Date(), .current)
        case .delete: self = .delete(text)
        case .rename:
            let parts = text.split(separator: "\0", maxSplits: 1, omittingEmptySubsequences: false)
            guard parts.count == 2 else { return nil }
            self = .rename(from: String(parts[0]), to: String(parts[1]))
        }
    }
}

extension Array where Element == UInt8 {
    func u32(at i: Int) -> UInt32 {
        UInt32(self[i]) | UInt32(self[i + 1]) << 8 | UInt32(self[i + 2]) << 16 | UInt32(self[i + 3]) << 24
    }

    mutating func put32(_ v: UInt32, at i: Int) {
        self[i] = UInt8(v & 0xFF)
        self[i + 1] = UInt8((v >> 8) & 0xFF)
        self[i + 2] = UInt8((v >> 16) & 0xFF)
        self[i + 3] = UInt8((v >> 24) & 0xFF)
    }
}
