# TapeDeck Studio — Spec

A plug-in-and-go recorder and sampler for a small home studio. The device stays dead simple;
anything fiddly lives in the iPhone app.

## Hardware split

| Pico (RP2040) — front panel | ESP32-A1S Audio Kit — engine |
|---|---|
| USB host for the Akai MPK Mini Play mk3 (USB-A socket, PIO-USB) | Line-in capture (the only input: the Audio Kit's onboard mics are removed), streamed to the Pico |
| 2.8" TFT screen (ST7789, 240×320, SPI) | Sampler: 5 s rolling buffer, auto-trim, pitched playback, 24 samples on pads and keys |
| **WAV recording to its own microSD board** (SPI: MISO GP4, CS GP5, SCK GP6, MOSI GP7) | Its own card slot stays empty: card writes there made the codec hiss |
| RECORD arcade button + LED (straight from Pico GP16) | Up to 6 voices mixed |
| SAMPLE button, rotary encoder, volume pot | BLE control link to iPhone |
| Sends events to the ESP32 over UART | WiFi (station mode) for file transfer |

Pico ↔ ESP32, 3.3 V with a common ground, two one-way links at different speeds:

- Audio Kit IO22 → Pico GP1, 2 Mbaud: all the audio, levels and phone commands (`firmware/common/audio_link.h`).
- Pico GP0 → Audio Kit IO23, 2 Mbaud: keys, pads, controls, recorder state, replies for the phone, and recordings being played back (`firmware/common/link_protocol.h`). Not IO19: its capacitor blurs anything faster than 38,400.

## Audio routing

TapeDeck sits on both sides of the RC-505 mk2, so its samples can be looped:

- Drums → INST 1. TapeDeck's PHONE socket → INST 2, L and R.
- MAIN OUT → speaker. SUB OUT 1, L and R → TapeDeck's LINE IN.

TapeDeck sends out only its own sounds (samples, and recordings being played), never line-in: passing that on would howl.
It records line-in alone, which has its samples in it already. Tests: `tools/routetest.py`; the Audio Kit's bench key `l` pretends to be the RC-505.

## Recorder

- Press RECORD: start. LED on, screen shows timer and level meter. Press again: stop.
- Recording always works, whatever the sampler is doing.
- If the card stalls or the link has a hiccup, the Pico asks the Audio Kit for the missing audio again. The Audio Kit remembers the last 7 seconds.
- A new file starts every hour, with nothing lost in between.
- Format: WAV, 44.1 kHz, 16-bit stereo (~10.6 MB/min).
- Crash-safe: WAV header rewritten every few seconds, so pulling the plug loses seconds, not the take.
- Files split automatically every 60 minutes.
- Filenames use the date and time set by the phone when it connects; without the phone, files are numbered.

## Controls and screens

The top of the screen is always the recorder and the bottom is always the status bar. The middle changes.

**The ready screen** is two big choices, Recordings (red, left) and Samples (teal, right): `designs/ready-screen-simple.html` no. 2, artwork made by `tools/halves_art.py`. One is always chosen; turn to switch, click to open. The heading has notices, problems, the time left and the loudness of LINEIN.

**While recording it's a cassette** (`cassette.cpp`, artwork from `tools/cassette_art.py`, picked from `designs/recording-screen.html`, option C). The tape winds from left to right as the card fills. Turning the selector outlines the label (recordings) or the reels (samples) for 6 s.

**Assign and Move show the MPK's pads** with the sound on each taken one (the Audio Kit sends the shapes, SAMPLE_SHAPES), and the free ones glowing. `PAD_NOTES` in `ui.cpp` says which note each pad sends: 36-43 and 44-51 is a guess, only 36 has been seen. Check with the real MPK.

**Every other screen** (lists, player, sampling, trim, assign, messages) is the paper card from a cassette case: four thin stripes, a handwritten title, and solid ink on whatever the selector is on. While recording, a red dot and the time are always top right. Pong and the selector test keep a black middle. Lettering: `pen.cpp`.

**Sound chip's late top bit** (`esp32-bench/src/topbit.h`): about one power-up in 75, one channel's top bit arrived a sample late and near-silence became full-volume crackle (REC_0223). The Kit checks for this before any sound is let through and restarts the chip; if it ever happens later, it repairs the samples. Test: `tools/topbittest.py`.

The case hides the first 15 and last 13 rows, so everything is laid out in the 320×212 that shows (`SEEN_TOP`, `SEEN_END` in `screen.h`). To measure again, send the Pico `E` over USB for a box whose edges the selector moves.

- **Home:** turn the knob to highlight the recorder or the sampler, click to go in.
- **In every menu:** turning moves through the options from top left to bottom right and stops at each end, never wrapping. The last option, bottom right, is always the back arrow.
- **Recordings:** newest first, 5 to a page, then Prev, Next and back. Not while recording; starting a recording stops playback.
- **Playing a recording:** the waveform (click to scrub with the knob, click to let go), Play/Pause, 2x (an octave up, like tape), back.
- **Samples:** every assigned sample. Hit a key or pad to find it. Click one to play, move or delete it.
- **Hold the knob:** back to home, from anywhere.

## Sampler

- **Tap SAMPLE:** the last 5 seconds, ready to trim.
- **Hold SAMPLE:** records the next 5 seconds. You can let go; press again (or click the knob) to stop early.
- **Trim:** opens on Done, so one click moves on. Turn to choose Start, End, Done or back. Click Start or End, turn to move it (faster = bigger steps), click again. Keys play the sample while trimming.
- **Assign:** after Done, press any key to put it on all the keys, or tap a pad to put it on that pad only. The screen confirms it.
- A pad plays its sample at the original pitch, right through.
- One sample covers all the keys, and a new one replaces it. The key pressed when assigning plays it at the original pitch, the others higher or lower. Velocity sets volume.
- Up to 24 samples, about 27 seconds in all, kept in the Audio Kit's flash (44.1 kHz mono). They're saved once it's quiet and nothing is recording.
- The MPK's own sounds: the Pico tells it to turn them off. If it ignores that, use its Internal Sounds button.

## iPhone app (SwiftUI)

- **Recordings:** list (date, length, waveform), play/stream, rename, star, delete, export (Files, AirDrop, share).
- **Pads:** 8-pad grid, preview, trim with drag handles, root note, clear, make a pad from part of a recording.
- **Device:** status, SD space, input gain, sampler-into-recording switch, WiFi setup, clock sync.
- Transport: BLE for control and status; HTTP over WiFi for audio files (BLE is too slow for audio).

## Open items

- Audio Kit V2.2 arrived. The codec is inside the module, so the firmware detects it. Link pins: Pico GP0 → IO23, IO22 → Pico GP1. No other wire is needed between the boards.
- The RECORD button's 12 V LED runs straight from Pico GP16 (3.3 V): faint but workable. For more light, fit a red LED with a 220 Ω resistor on the same two wires.
- Buy: microSD card (32 GB, A1), 5 V 3 A USB-C supply, 6.35 mm to 3.5 mm stereo cable.
- Apple developer account (£99/yr) so the app doesn't expire every 7 days.

## Build order

1. Bench tests: ESP32 line-in to headphones, WAV to SD; Pico reads MPK notes.
2. Recorder MVP.
3. Pico ↔ ESP32 link, front panel on the Pico.
4. Sampler.
5. App v1 (BLE).
6. App v2 (WiFi transfer, pad editing).
7. Enclosure, wiring, polish.

## Easter egg

Pong. From the main screen, play "shave and a haircut, two bits" on the MPK's keys (C, G, G, A, G, B, C, or in any other key). The first two MPK knobs turned are the paddles; with one player, the Pico plays the right. Tap a pad or key to start, first to 11, hold the selector to leave. It won't start during a recording, and pressing RECORD ends it and starts recording.
