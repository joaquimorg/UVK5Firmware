# Change log

Only the current version is kept as a release. The code of every version is in the history of the repository.

## 1.3.1 - 01/01/2027

- APRS packets are no longer lost while a PC talks to the radio over the cable. The PTT line is shared with it, and data
  looked like short presses

## 1.3 - 31/12/2026

- APRS menu with everything that can be done, instead of hidden keys. `*` opens it
- APRS messages for you open by themselves, sound, and are kept until the radio is switched off. MENU replies
- Pictures for the kind of station, arrows, a compass, and weather reports in words
- The top line shows how far a message got, and the radio names the repeater that passed your position on
- APRS always sends at full power on 25 kHz
- A second radio with your callsign is listed

## 1.2 - 31/12/2026

- APRS sends your position and messages, and acknowledges messages for you
- Its own callsign, apart from the name used in Messages

## 1.1 - 31/12/2026

- APRS receiver: stations, distance and direction, text, level and repeater
- Packets with one wrong bit are put right and marked with `~`

## 1.0 - 31/12/2026

- A crash or a hang switches the transmitter off and restarts the radio
- Low battery warning, and a countdown before *TX limit*
- Every station that hears a ping answers in its turn
- Dual watch and power save are not held by a carrier with another tone
- Saving a frequency takes a free channel instead of replacing one
- The radar uses the right filter on each band, and broadcast FM is not cut by dual watch
- A receipt goes out where the message came in, or not at all if it is too late
- A mirror or a remote key left on by a PC that went away is released

## 0.21 - 31/12/2026

- The menu opens where it was left, with a scroll bar and the cursor in the middle
- Deleting a channel takes a second press

## 0.17 - 31/12/2026

- VOX, dual reply and beep volume
- Three digits find names and settings before frequencies

## 0.15 - 31/12/2026

- Key beep. Roger beeps can be heard, on the air and in the preview
- Messages are acknowledged on the VFO they came in

## 0.11 - 31/12/2026

- First release: fast squelch, two main screens, search instead of menus, messages, radar, spectrum, heard log
