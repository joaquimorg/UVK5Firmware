# UVKx-FW

New firmware for the Quansheng UV-K5 / K6 / 5R Plus (DP32G030). A radio that remembers what it heard.

This is not another fork of the egzumer / F4HWN line: the application, the interface and the radio state machine were
written from scratch. The low-level drivers and the BK4819 register recipes come from earlier open work, see [NOTICE](NOTICE).

> **Status: 0.10, in testing.** Reception and message exchange with a UV-KX V1.0 are verified on real radios.
> Back up your EEPROM first: `python tools/k5link.py backup backups/eeprom.bin`

## What is different

- **Find anything.** Type digits and they are read at once as a frequency, a channel number and T9 letters.
  `1455` offers 145.500, `446006` gives 446.00625, `778` finds Squelch. No numbered menus to memorise.
- **Every choice in view.** Opening a setting shows all its values at once, the one in use marked, with a line that says what it does.
- **A main screen that changes with what you do.** Waiting, it shows the last minute of signal history, so you can see that somebody called
  while you looked away. Receiving, the same place is a meter. Transmitting, your microphone level.
- **Two main screens.** *Focus* shows just the channel. *A / B* shows both VFOs, the selected one open with all its details. Pick one in MENU, Radio, *Main screen*.
- **Heard log.** Everything received: who, how long ago, for how long and how strong. MENU goes back there.
- **Channel radar.** Memory channels side by side like a spectrum. It stops where there is a real carrier, not just noise.
- **Messages with a report.** Checksummed, with a receipt that says how strongly the other side heard you, and a "who is there?" call.
  Compatible with the UV-KX V1.0 messenger.

Also: spectrum with waterfall, frequency and tone finder, broadcast FM, CTCSS/DCS, repeater offsets, dual watch, AM and USB reception.

## Keys on the main screen

| Key | Tap | Hold |
|---|---|---|
| 0-9 | search, starting with that digit | see below |
| MENU | search: apps, actions, settings | heard log |
| Up / Down | frequency or channel | repeats |
| EXIT | swap A / B | |
| * | channel radar | spectrum |
| F | channel / frequency mode | lock the keys |
| Side 1 | monitor | torch |
| Side 2 | heard log | messages |

Hold a digit: 0 FM radio, 1 heard log, 2 dual watch, 3 channel/frequency, 4 find frequency, 5 spectrum, 6 power,
7 radar, 8 reverse, 9 messages. *Roger beep* offers twelve signals, including Morse K and your callsign in Morse; each one plays on the speaker as you move over it.
While transmitting, Side 1 sends a 1750 Hz burst.

**Menu:** Up/Down scroll, * next tab (Apps, Do, Channel, Radio), digits search everything, MENU opens.
**Choosing a value:** Up/Down or 4/6 previous and next, 2/8 a row up and down, MENU save, EXIT cancel. For *Offset*, type it: `600` kHz or `7*6` MHz.
**Spectrum:** Up/Down move, 2/8 zoom, 4/6 cursor, 5 centre, MENU listen, hold MENU to keep the frequency, * stop on signals, 0 follow the peak.
**Radar:** MENU listen, * skip a channel, F hold, 0-3 scan list, hold MENU to keep the channel.
**Messages:** type with the keypad (the letters of each key appear as you press it), * numbers, F erase, MENU send, Down ready-made texts, hold MENU to ask who is there.

## Safety

- Transmits only inside the chosen *TX bands*: RX only, HAM (144-146 and 430-440 MHz, the default), HAM+PMR or PMR.
  Never above the 500 mW setting on PMR446. You are responsible for your licence and local rules.
- Message receipts are sent automatically inside those bands. Turn them off with *Msg receipts*.
- Calibration data (0x1E00 and up) is never written, not even from a PC, without an explicit unlock command.
- Its own settings live only in 0x1C00-0x1CFF. Channels and names keep the usual format, and another firmware finds its settings untouched.

## Build, test, program

    make                                             # build/uvkx-fw.bin and build/uvkx-fw.packed.bin
    python tests/test_app.py                         # the real application on a virtual radio (gcc; through WSL on Windows)
    python tests/test_flash.py                       # the programmer
    python tools/k5link.py flash build/uvkx-fw.bin   # radio switched on with PTT held
    python tools/k5link.py shot screen.png           # picture of the radio's display

Needs arm-none-eabi-gcc 13, make, Python 3 with pyserial and Pillow. The mirror and remote control of uv-kx-tools work, at 115200 baud.

## Layout

- `src/` portable application, talks to the hardware only through `hal.h`
- `src/hw/` DP32G030 layer
- `sim/` virtual radio
- `tools/` programmer, simulator runner, font generator
- `tests/`

The name, version and copyright are defined in `src/version.h`.

## Licence

Copyright (c) 2026 [joaquim.org](https://joaquim.org). Apache License 2.0.
