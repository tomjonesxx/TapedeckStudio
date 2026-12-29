import CoreBluetooth
import SwiftUI

struct ConnectView: View {
    @Environment(DeviceStore.self) private var store

    var body: some View {
        NavigationStack {
            VStack(spacing: 0) {
                header
                    .padding(.top, 40)
                    .padding(.bottom, 28)

                if let reason = store.disconnectReason {
                    Label(reason, systemImage: "exclamationmark.triangle.fill")
                        .font(.footnote)
                        .foregroundStyle(.orange)
                        .padding(.horizontal)
                        .padding(.bottom, 12)
                }

                content
                    .frame(maxHeight: .infinity, alignment: .top)

                Button {
                    store.startDemo()
                } label: {
                    Text("Try the demo TapeDeck")
                        .font(.subheadline.weight(.semibold))
                        .frame(maxWidth: .infinity)
                        .padding(.vertical, 6)
                }
                .buttonStyle(.bordered)
                .padding(.horizontal, 24)
                .padding(.bottom, 24)
            }
            .toolbar(.hidden, for: .navigationBar)
        }
        .onAppear { store.bluetooth.startScan() }
        .onDisappear { store.bluetooth.stopScan() }
        .onChange(of: store.bluetooth.devices.map(\.id)) { store.autoConnectIfKnown() }
    }

    private var header: some View {
        VStack(spacing: 10) {
            Image(systemName: "recordingtape")
                .font(.system(size: 54, weight: .light))
                .foregroundStyle(Theme.accent)
            Text("TapeDeck")
                .font(.largeTitle.weight(.bold))
            Text("Switch on your TapeDeck Studio and keep the phone nearby.")
                .font(.subheadline)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
                .padding(.horizontal, 40)
        }
    }

    @ViewBuilder
    private var content: some View {
        switch store.bluetooth.state {
        case .poweredOff:
            message("Bluetooth is off", detail: "Turn on Bluetooth in Control Center to find your TapeDeck.",
                    icon: "antenna.radiowaves.left.and.right.slash")
        case .unauthorized:
            message("Bluetooth not allowed", detail: "Allow Bluetooth for TapeDeck in Settings → Privacy & Security → Bluetooth.",
                    icon: "hand.raised")
        case .unsupported:
            message("No Bluetooth here", detail: "This device can't use Bluetooth (the Simulator can't). Try the demo TapeDeck instead.",
                    icon: "antenna.radiowaves.left.and.right.slash")
        default:
            deviceList
        }
    }

    private var deviceList: some View {
        VStack(spacing: 12) {
            if case .connecting(let name) = store.connection {
                HStack(spacing: 10) {
                    ProgressView()
                    Text("Connecting to \(name)…")
                }
                .padding()
            } else if store.bluetooth.devices.isEmpty {
                HStack(spacing: 10) {
                    ProgressView()
                    Text("Looking for TapeDecks…")
                        .foregroundStyle(.secondary)
                }
                .padding()
            } else {
                ForEach(store.bluetooth.devices) { device in
                    Button {
                        store.connect(device)
                    } label: {
                        HStack {
                            Image(systemName: "recordingtape")
                                .foregroundStyle(Theme.accent)
                            Text(device.name)
                                .font(.headline)
                            Spacer()
                            SignalBars(rssi: device.rssi)
                            Image(systemName: "chevron.right")
                                .font(.footnote.weight(.semibold))
                                .foregroundStyle(.tertiary)
                        }
                        .padding()
                        .background(Theme.panel, in: RoundedRectangle(cornerRadius: 14))
                    }
                    .buttonStyle(.plain)
                }
                .padding(.horizontal, 24)
            }
        }
    }

    private func message(_ title: String, detail: String, icon: String) -> some View {
        VStack(spacing: 8) {
            Image(systemName: icon).font(.title2).foregroundStyle(.secondary)
            Text(title).font(.headline)
            Text(detail)
                .font(.footnote)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
        }
        .padding(.horizontal, 40)
        .padding(.top, 20)
    }
}

/// Rough signal strength from the RSSI, as phone-style bars.
struct SignalBars: View {
    let rssi: Int

    private var bars: Int {
        switch rssi {
        case (-60)...: 4
        case (-70)...: 3
        case (-80)...: 2
        default: 1
        }
    }

    var body: some View {
        HStack(alignment: .bottom, spacing: 2) {
            ForEach(0..<4) { i in
                RoundedRectangle(cornerRadius: 1)
                    .fill(i < bars ? Color.primary : Color.secondary.opacity(0.3))
                    .frame(width: 3, height: CGFloat(5 + i * 3))
            }
        }
        .accessibilityLabel("Signal \(bars) of 4")
    }
}
