# Notes for developers

## Structure

`src/` is the whole application and knows the hardware only through `hal.h`. `src/hw/hal_dp32.c` implements it on the
radio, `sim/hal_sim.c` on a PC. So the same code runs in both, and the tests drive the real application: they press keys,
put signals on the air and look at the screen, the EEPROM and what was transmitted.

| File | What it does |
|---|---|
| `radio.c` | receive and transmit state machine, squelch, dual watch, power save, tones |
| `ui.c`, `home.c`, `palette.c`, `pick.c`, `apps.c` | screens |
| `sweep.c` | spectrum and radar |
| `msg.c` | messages over the FFSK modem |
| `aprs.c`, `ax25.c` | APRS: the modem and the screen; the frames and the reports, with no hardware |
| `store.c`, `options.c` | channels and settings |
| `link.c` | serial commands |

## Memory

| | Size | Used in 1.3.1 |
|---|---|---|
| Flash | 60 KB | 60,212 bytes, 98 % |
| RAM | 16 KB | 12.4 KB, the rest is stack |

A new feature needs room first. Candidates: one of the two main screens, broadcast FM, or some of the roger beeps. For
translations, one firmware file per language costs nothing.

## EEPROM

Everything of its own is in 0x1C00-0x1CFF, which other firmwares do not use. Channels (0x0000), attributes (0x0D60) and
names (0x0F50) keep the usual format. Calibration starts at 0x1E00 and needs command 0x0B10 to be written.

| Address | Bytes | Content |
|---|---|---|
| 0x1C00 | 34 + 6 | settings with CRC, then later additions, where zero means the default |
| 0x1C28 | 8 | Maidenhead locator |
| 0x1C30 | 2 x 16 | VFO A and B |
| 0x1C50 | 16 | APRS callsign |
| 0x1C60 | 4 x 40 | last messages |

## Serial commands

115200 baud, the framing and obfuscation of the stock protocol. The bootloader uses 38400.

| Command | Does |
|---|---|
| 0x0514, 0x051B, 0x051D, 0x05DD | stock: hello, read and write EEPROM, restart |
| 0x0A03, 0x0A04 | display mirror on, off |
| 0x0B01 - 0x0B05 | UV-KX: key, state, power, bandwidth, modulation |
| 0x0601 | read a BK4819 register |
| 0x0B10 | allow calibration to be written ("!CAL") |
| 0x0B11 | a tone on the speaker |
| 0x0B12 | crash on purpose, to see that the radio recovers ("BUG!") |
| 0x0621 | sent by the radio: level, then an APRS frame it decoded. Bit 7 of the level marks a mended one |

The display mirror stops power save for 60 seconds after the last command, and a key held from the PC is released after
5 seconds of silence.

## What was measured on the radio

None of this is in the data sheet, and each cost a bug.

- **Squelch.** The output of the BK4819 needs 92 to 156 ms after tuning. Its noise (0x65) and glitch (0x63) readings are
  settled within 10 ms, which is what opens the audio in 15 to 64 ms.
- **FSK receiver.** It gets nothing while the audio is muted inside the chip (0x47). To be silent, switch the amplifier
  off and leave the audio on.
- **FSK words** come every 13 ms, and those not collected when a frame ends are gone. Stay in the loop until it is over.
- **APRS.** The chip knows 1200/1800 and 1200/2400 Hz, not 1200/2200. Its 1200/2400 detector with the bandwidth of
  1200/1800 (0x58 = 0x1303) receives APRS; the other combinations tried stay silent. The sync word is a run of HDLC
  flags after NRZI, 0x01010101 or 0xFEFEFEFE, and both have to be tried.
- **Tones.** Tone 1 has to be enabled before the audio path that carries it. For APRS its frequency is changed at every bit
  that differs, and the result decodes on other radios.
- **Clock.** The processor runs 0.57 % faster than its trim value says. The serial port and the APRS bit clock both need
  that correction.
- **PTT** shares its line with the serial cable. Never act on a single reading.
- **PTT during a restart** starts the bootloader, so a restart waits until it is released. The BK4819 goes on
  transmitting while the processor restarts: switch it off first.
- **Power.** At the lowest setting the amplifier gets so little drive that a radio in the same room heard nothing.
- **Noise.** On 144.9 MHz indoors the level was -98 dBm with the antenna and -122 dBm without. Measure this before looking
  for sensitivity in the firmware.

Testing with a PC attached can itself disturb the radio. When something fails, try it once without the cable.

## Making a release

1. Change `src/version.h`, the version in `README.md` and `CHANGELOG.md`.
2. Run the three tests, then `python tools/screens.py` if a screen changed.
3. Build from scratch and try that very file on a radio. The build is reproducible, so compare it with what was tested.
4. Commit and push, then create the release `v<version>` with `uvkx-fw-<version>.packed.bin`, the plain `.bin`,
   `SHA256SUMS`, `LICENSE` and `NOTICE`.
5. A workflow copies the packed file to `firmware/v<version>/`, where the web tools read it, and commits that to main. Pull
   afterwards.

## Ideas left for later

Translations, reading the tone of a caller, a priority channel in the radar, fox hunting, copying channels over the air,
display contrast and automatic switch-off.
