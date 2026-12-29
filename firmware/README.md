# TapeDeck Studio — bench tests

Two small programs to check that the parts work before anything goes in a box.
Install PlatformIO first (VS Code extension, or `pip install platformio`).

## 1. ESP32 Audio Kit: line-in, headphones, recording

1. Set the DIP switches in the middle of the board: **2 and 3 ON**, 1, 4 and 5 OFF (this connects the SD card).
2. Put a microSD card in the board (FAT32).
3. Plug the board into the Mac with the upper micro-USB socket, marked **UART**, then from `esp32-bench`:
   ```bash
   pio run -t upload -t monitor
   ```
   The first line tells you which audio chip it found. If the board doesn't power up, also plug the lower **POWER** socket into a USB charger.
4. Plug a phone or the RC-505 into **LINE IN** and headphones into **PHONE**. You should hear the input,
   and the monitor shows levels moving.
5. Press **KEY1**: it prints `REC /REC_0001.wav`. Press again to stop. Put the card in the Mac and play the file.
6. **Crash test:** start a recording, wait 20 seconds, pull the power. The file should still play, at most ~3 seconds short.

If it says `No audio chip found`, send Claude the output.
If `SD mount FAILED` appears, check the card is FAT32 and the DIP switches are set as in step 1.
If the monitor shows `dropped` going above 0, the SD card is too slow: use an A1 or faster card.

## 2. Pico: Akai keyboard, buttons, LED

Wiring (breadboard is fine):

| Part | Connect to |
|---|---|
| USB-A breakout D+ | GP2 |
| USB-A breakout D- | GP3 |
| USB-A breakout VBUS | Pico VBUS (pin 40) |
| USB-A breakout GND | GND |
| RECORD button | GP14 and GND |
| SAMPLE button | GP15 and GND |
| LED transistor | GP16 through 1 kΩ to the base of an NPN (S8050/2N2222/BC547); emitter to GND |
| Arcade LED | + to 5 V, − to the transistor collector |

Flash: hold BOOTSEL, plug the Pico into the Mac, then from `pico-bench`:
```bash
pio run -t upload -t monitor
```

Plug the MPK Mini Play into the USB-A breakout. The monitor should print `MIDI keyboard connected`,
then every key (`NOTE ON C4 vel 100`), pad (`ch 10 (pad)`) and knob.
RECORD toggles the LED; SAMPLE prints down/up.

If the arcade LED is very dim on 5 V, it's a 12 V LED: it needs the MT3608 boost module.

## Link between the boards

`common/link_protocol.h` is the message format the Pico uses to send notes and buttons to the ESP32.
The Pico bench already sends it on GP0 (TX). On the Audio Kit it arrives on IO19 (RX), and IO22 (TX) goes back to Pico GP1; the ESP32 side comes in the next stage.
