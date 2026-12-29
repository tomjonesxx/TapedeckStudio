# TapeDeck Studio

A plug-in recorder and sampler for a small home studio, in a cassette-shaped case, with an iPhone app over Bluetooth.

- **Record:** press one button; it saves WAV files to a microSD card, and survives having the plug pulled.
- **Sample:** grab the last 5 seconds, trim it, and play it from the pads or keys of an Akai MPK Mini Play mk3.

It runs on two boards: a Raspberry Pi Pico (screen, controls, MPK, SD card) and an ESP32-A1S Audio Kit (sound, sampler, Bluetooth).

| Folder | What's in it |
|---|---|
| `SPEC.md` | How everything works |
| `firmware/pico-panel-test` | The Pico's program |
| `firmware/esp32-bench` | The Audio Kit's program |
| `firmware/common` | The messages between the boards and the phone |
| `firmware/tools` | Tests that run on the real device, and the scripts that draw the screen artwork |
| `firmware/pico-bench`, `firmware/old-esp32-recorder` | Early versions, kept for reference |
| `TapeDeckApp` | The iPhone app (open in Xcode and choose your own team) |
| `wiring` | Wiring guide and table |
| `designs` | Screen mock-ups: open in a browser |

## Loading the firmware

With [PlatformIO](https://platformio.org) installed and both boards plugged in:

```bash
cd firmware/esp32-bench && pio run -t upload
```

```bash
cd firmware/pico-panel-test && pio run -t upload
```

Load both whenever `firmware/common` changes.
