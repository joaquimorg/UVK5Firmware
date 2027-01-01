# UVKx-FW

New firmware for the Quansheng UV-K5 / K6 / 5R Plus (DP32G030). A radio that remembers what it heard.

This is not another fork of the egzumer / F4HWN line: the application, the interface and the radio state machine were
written from scratch. The low-level drivers and the BK4819 register recipes come from earlier open work, see [NOTICE](NOTICE).

> **Version 1.3.1.** Reception, voice transmission, APRS and message exchange with a UV-KX V1.0 are verified on
> real radios, so far on two UV-K5 (bootloader 2.00.06). It is not for the UV-K5 V3 or UV-K1, which use another chip.
> Back up your EEPROM before anything else: `python tools/k5link.py backup backups/eeprom.bin`

## Main screen

There are two, chosen in MENU, *Radio*, *Main screen*.

**Focus** shows the channel and little else. When somebody talks the block turns solid, and afterwards the bottom line
says who it was and how long ago.

| Waiting | Receiving |
|:---:|:---:|
| <img src="docs/screens/focus.png" width="260" alt="Waiting"> | <img src="docs/screens/focus-receive.png" width="260" alt="Receiving"> |

**A / B** shows both VFOs. A is always above B. The selected one opens with its details, each in a fixed place: mode,
bandwidth, power, tone, repeater shift and scan list (or tuning step). The other folds into one line. EXIT swaps them.

| Waiting | Receiving | Transmitting |
|:---:|:---:|:---:|
| <img src="docs/screens/ab.png" width="260" alt="Waiting"> | <img src="docs/screens/ab-receive.png" width="260" alt="Receiving"> | <img src="docs/screens/ab-transmit.png" width="260" alt="Transmitting"> |

The strip at the bottom changes with what you do. Waiting, it is the last minute of signal, so a call you missed is
still visible. Receiving, it is a meter. Transmitting, your microphone level.

## Find anything

There are no numbered menus. Type digits on the main screen and they are read at once as a frequency, a channel number
and T9 letters: `1455` offers 145.500, `446006` gives 446.00625, `73` finds REPEATER and Reverse. `*` types a decimal
point. MENU with nothing typed shows everything in four tabs, and `*` moves to the next tab.
The menu opens where you left it.

| Search | Menu | Settings of the channel |
|:---:|:---:|:---:|
| <img src="docs/screens/find-name.png" width="260" alt="Search"> | <img src="docs/screens/menu.png" width="260" alt="Menu"> | <img src="docs/screens/menu-channel.png" width="260" alt="Settings of the channel"> |

Opening a setting shows its values together, with the one in use marked and a line that says what it does. Roger beeps
play on the speaker as you move over them, without transmitting.

| CTCSS and DCS | Roger beeps |
|:---:|:---:|
| <img src="docs/screens/choose-tone.png" width="260" alt="CTCSS and DCS"> | <img src="docs/screens/choose-roger.png" width="260" alt="Roger beeps"> |

| Key | While choosing a value |
|---|---|
| Up / Down, or 4 / 6 | previous, next |
| 2 / 8 | one row up, down |
| MENU | save |
| EXIT | cancel |

*Offset size* can also be typed: `600` for 600 kHz or `7*6` for 7.6 MHz.

## Hearing things

| Channel radar | Spectrum | Heard log |
|:---:|:---:|:---:|
| <img src="docs/screens/radar.png" width="260" alt="Channel radar"> | <img src="docs/screens/spectrum.png" width="260" alt="Spectrum"> | <img src="docs/screens/heard.png" width="260" alt="Heard log"> |

- **Channel radar** sweeps the memory channels and draws them side by side. It stops where there is a real carrier, not
  just noise. MENU listens, `*` skips a channel, F holds, 0-3 pick the scan list, hold MENU to keep the channel.
- **Spectrum** shows 128 points and a waterfall. Up/Down move, 2/8 zoom, 4/6 cursor, 5 centre, 0 follow the peak,
  `*` stop on signals, MENU listens, hold MENU to keep the frequency.
- **Heard log** lists everything received: who, how long ago, for how long and how strong. MENU goes back there.

A clear signal opens the squelch 15 to 64 ms after tuning (measured on a radio), because the noise readings of the
BK4819 settle long before its own squelch output does. This is also what keeps dual watch and power save responsive.

| Find frequency | Broadcast FM |
|:---:|:---:|
| <img src="docs/screens/finder.png" width="260" alt="Find frequency"> | <img src="docs/screens/fm.png" width="260" alt="Broadcast FM"> |

**Find frequency** reads the frequency and tone of a radio transmitting close by.

## APRS

| Stations | One of them |
|:---:|:---:|
| <img src="docs/screens/aprs.png" width="260" alt="Stations heard"> | <img src="docs/screens/aprs-station.png" width="260" alt="One station"> |

| A message for me | Options |
|:---:|:---:|
| <img src="docs/screens/aprs-message.png" width="260" alt="A message"> | <img src="docs/screens/aprs-menu.png" width="260" alt="Options"> |

The radio receives and sends APRS by itself, without a PC or extra hardware: MENU, *APRS*. It listens on 144.800 MHz and
shows who is there, how far, in which direction, and the last text. The pictures tell a person, a car, a house, a
repeater and a weather station apart. It understands plain, compressed and Mic-E positions, objects, messages, weather and
status texts. It works only while this screen is open.

| Key | Does |
|---|---|
| Up / Down | choose a station |
| MENU | open it, and once more for the options |
| hold MENU | send my position, once |
| 9 | write to the chosen station |
| `*` | options: messages, callsign, locator, frequency, sound, clear list |
| EXIT | back |

Set your amateur callsign (SSID 7 unless you give one) and your Maidenhead locator (4 to 8 characters, such as IM58KR) in
the options first. The callsign is apart from the name used in Messages.

A message goes out up to three times until the other side acknowledges it, and the top line says how far it got. One for
you opens by itself, sounds if *Alert sound* is on, and is acknowledged if *Msg receipts* is on; the last three are kept
until the radio is switched off. Nothing else is ever sent unasked.

The radio waits for a free channel, stays inside your *TX bands*, and sends on 25 kHz at full power whatever the VFO has.
When a repeater passes your packet on, it says which one. You need an amateur licence to transmit APRS. **Your position is public:** it is the middle of your locator square, and other stations put it on the internet.

A packet with one wrong bit is put right when possible and marked with `~`, because about one in a hundred of those is
still wrong. `python tools/aprs.py listen` prints and logs the packets on a PC.

> Two radios with this firmware, a few metres apart, decoded 20 of 22 packets from each other. The sensitivity has not been
> measured. Indoors the antenna often picks up more noise than a distant station can overcome: the level shown while
> waiting should be near -115 dBm or lower.

## Messages

| Conversation | Typing |
|:---:|:---:|
| <img src="docs/screens/messages.png" width="260" alt="Conversation"> | <img src="docs/screens/messages-keys.png" width="260" alt="Typing"> |

Text messages over the air, compatible with the UV-KX V1.0 messenger. Between radios with this firmware they are
checksummed, and the receipt says how strongly the other side heard you. While typing, the letters of the key appear
with the chosen one solid.

MENU sends, Down brings ready-made texts, `*` switches to numbers, F erases, and holding MENU asks who is there: every
station that hears it answers in its own turn, and the answers are listed for ten seconds. A
message is answered on the VFO it came in, so dual watch works too. With *Power save* on *max* some messages from a V1.0
may be missed, because it gives little warning before them.

## Keys on the main screen

| Key | Tap | Hold |
|---|---|---|
| 0-9 | search, starting with that digit | see below |
| MENU | menu | heard log |
| Up / Down | frequency or channel | repeats |
| EXIT | swap A / B | |
| * | channel radar | spectrum |
| F | channel / frequency mode | lock the keys |
| Side 1 | monitor | torch |
| Side 2 | heard log | messages |

| Hold | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 |
|---|---|---|---|---|---|---|---|---|---|---|
| | FM radio | heard log | dual watch | channel / frequency | find frequency | spectrum | power | radar | reverse | messages |

*Key beep* sounds when a key goes down, and higher when a hold counts. It stays silent while the radio is receiving or
sweeping, so it never costs you a word. *Beep volume* sets the level of every beep on the speaker. While transmitting, Side 1 sends a 1750 Hz burst.

## Dual watch

*Dual watch* listens to both VFOs in turns and stays for a few seconds where it heard somebody. PTT transmits on the
selected VFO, whichever you heard. A carrier with another tone does not hold it. With *Dual reply* on, PTT within five seconds of a call answers it on the VFO it came
from, which becomes the selected one. While that is so, the top line says REPLY A or REPLY B.

## VOX

With *VOX* on, talking is enough to transmit. 1 needs a loud voice, 5 hears whispers. *VOX hold* is how long it keeps
transmitting after the last word. Leave a moment before the first one, because it takes a voice to open. PTT works as
usual and takes over at any time.

It only acts on the main screen with the keys unlocked, inside the chosen *TX bands*, and never while the radio is
receiving or has just made a sound, so it cannot answer itself. *TX limit* ends a transmission that noise keeps open, and it
starts again only after a silence. While VOX is on the radio does not go into power save.

## Safety

- Transmits only inside the chosen *TX bands*: RX only, HAM (144-146 and 430-440 MHz, the default), HAM+PMR or PMR.
  Never above the 500 mW setting on PMR446. You are responsible for your licence and local rules.
- The last ten seconds before *TX limit* are counted down on the screen, and the light blinks.
- If the firmware ever crashes, or hangs for five seconds, it switches the transmitter off and restarts.
- A battery at 5 % is announced on the screen, with a sound if *Alert sound* is on.
- Saving a frequency always takes a free channel, whose number is shown. It never replaces one.
- Message receipts, in Messages and in APRS, are sent automatically inside those bands. Turn them off with *Msg receipts*.
- Calibration data (0x1E00 and up) is never written, not even from a PC, without an explicit unlock command.
- Its own settings live only in 0x1C00-0x1CFF. Channels and names keep the usual format, and another firmware finds its
  settings untouched.
- Use it at your own risk.

## Known limits

- APRS and its list live only while its screen is open, and power save does not work there. There is no GPS and no
  periodic beacon.
- Messages (not APRS) on a channel with a receive tone have not been tested, and may be lost.
- Transmitting at full power next to the PC can hang some USB programming cables. Unplug the cable and plug it in again;
  the radio is not affected.
- The program memory is 98 % full.

What changed in each version is in the [change log](CHANGELOG.md).

## Install

1. Download `uvkx-fw-<version>.packed.bin` from the [releases](https://github.com/joaquimorg/UVK5Firmware/releases).
2. Back up the EEPROM of your radio, calibration included, and keep the file somewhere safe.
3. Switch the radio on with PTT held and program the file with [UV-Kx Web tools](https://home.joaquim.org/k5/) or any
   other K5 programmer that takes packed files. Switch it off and on again.

To go back, program your previous firmware the same way. Channels and settings are where it left them.

## Build, test, program

    make                                             # build/uvkx-fw.bin and build/uvkx-fw.packed.bin
    python tests/test_app.py                         # the real application on a virtual radio
    python tests/test_aprs.py                        # APRS, receiving and sending
    python tests/test_flash.py                       # the programmer
    python tests/margin.py                           # how much warning a message needs, per mode
    python tools/screens.py                          # draws the pictures on this page

    python tools/k5link.py backup backups/eeprom.bin
    python tools/k5link.py flash build/uvkx-fw.bin   # then switch the radio on with PTT held
    python tools/k5link.py shot screen.png           # picture of the radio's display
    python tools/aprs.py listen                      # packets the radio decodes, with its APRS screen open

The port is COM3 unless you add `--port`. Building needs arm-none-eabi-gcc 13, make and Python 3 with pyserial and Pillow.
The simulator needs gcc 13 or newer, on Windows through WSL (Ubuntu). The display mirror and remote control of
[uv-kx-tools](https://github.com/joaquimorg/uv-kx-tools) use the same protocol, at 115200 baud.

## Layout

- `src/` portable application, talks to the hardware only through `hal.h`
- `src/hw/` DP32G030 layer
- `sim/` virtual radio
- `tools/` programmer, simulator runner, APRS on the PC, fonts and pictures
- `tests/`
- `firmware/` copy of the current release for the web tools, kept by a workflow

[Notes for developers](docs/DEVELOPING.md) has the memory map, the serial commands, how to make a release, and what was
measured about the radio that no data sheet says.

The name, version and copyright are defined in `src/version.h`.

## Not included

DTMF, scrambling, voice prompts and alarms. The interface is in English only.

## Licence

Copyright (c) 2026 [joaquim.org](https://joaquim.org). Apache License 2.0, see [LICENSE](LICENSE) and [NOTICE](NOTICE).
