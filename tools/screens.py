#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""Draws the pictures used by README.md into docs/screens, from the real application on the simulator
with made-up channels. Run it again after changing the interface."""
import os, struct, sys, tempfile
import sim, aprs
from k5link import crc16
OUT = os.path.join(sim.ROOT, "docs", "screens")

CHANNELS = [("CALLING", 145.5, 0, 0, 1), ("REPEATER", 145.7125, .6, 8, 1), ("SIMPLEX 1", 145.525, 0, 0, 1), ("SIMPLEX 2", 145.55, 0, 0, 1),
            ("UHF CALL", 433.5, 0, 0, 2), ("UHF 2", 433.55, 0, 0, 2), ("UHF REP", 438.925, 7.6, 12, 2), ("HOTSPOT", 434.5, 0, 0, 2)] + \
           [("PMR-%d" % (i + 1), 446.00625 + i * .0125, 0, 0, 3) for i in range(16)]

def eeprom():
    e = bytearray(b"\xff" * 8192)
    for i, (name, mhz, shift, tone, lst) in enumerate(CHANNELS):
        f = round(mhz * 1e5); typ = 1 if tone else 0
        e[i*16:i*16+16] = struct.pack("<IIBBBBBBBB", f, round(shift * 1e5), 0, tone, typ << 4, 2 if shift else 0, 4 << 2 | 2, 0, 4, 0)
        e[0xD60 + i] = 1 << (4 + lst) | (2 if mhz < 174 else 5)
        e[0xF50 + i*16:0xF60 + i*16] = name.encode().ljust(16, b"\0")
    e[0xE70:0xE78] = bytes([0, 3, 0, 0, 0, 0, 0, 0]); e[0xE80:0xE88] = bytes([0, 0, 0, 4, 0, 0, 0, 0])
    e[0xEB0:0xEC0] = b"BOB".ljust(16, b"\0")
    for base in (0x1E00, 0x1E60):
        for lv in range(10):
            for r, v in enumerate((60+lv*3, 56+lv*3, 45-lv*2, 50-lv*2, 20-lv, 22-lv)): e[base+r*16+lv] = v
    e[0x1C28:0x1C30] = b"IM58KR\0\0"; e[0x1C50:0x1C60] = b"N0CALL".ljust(16, b"\0")
    for b in range(7): e[0x1ED0+b*16:0x1ED0+b*16+9] = bytes([50]*3+[100]*3+[140]*3)
    e[0x1F40:0x1F4C] = struct.pack("<6H", 1262, 1755, 1886, 1913, 2070, 2300)
    e[0x1F80:0x1F85] = bytes([3, 8, 14, 19, 24]); e[0x1F88:0x1F90] = bytes([5, 0, 70, 0, 80, 0, 44, 14])
    return bytes(e)

def frame(text, who, seq):
    f = (b"MS" + text).ljust(32, b"\0") + who.ljust(16, b"\0") + bytes([ord("E"), seq])
    return (f + struct.pack("<H", crc16(f))).hex()

AB = "".join("tap %s\n" % k for k in "6246") + "tap DOWN\ntap MENU\ntap DOWN\ntap MENU\n" + "tap EXIT\n" * 5
TALK = "sig 145.5 -84\nwait 2600\nnosig\nwait 6000\nsig 145.5 -92\nwait 1500\nnosig\n"
def heard(level, *a, **k): return "sig 144.8 %d\nwait 100\nbits %s\nnosig\nwait 1500\n" % (level, aprs.pack_bits(aprs.line_bits(aprs.ui(*a, **k))).hex())
SCENES = {
    "aprs": "tap MENU\n" + "tap DOWN\n" * 6 + "tap MENU\nwait 300\n" + heard(-97, "BOB-10", "!3926.40N/00812.10W#Hill top repeater") + "wait 65000\n" + heard(-104, "CAROL-9", "=3911.20N/00902.35W>214/042On the way home", path=("BOB-10*", "WIDE2-1"))
          + "wait 9000\n" + heard(-81, "ALICE-7", "!3848.10N/00917.60W[Walking the dog") + "shot aprs\ntap DOWN\ntap MENU\nshot aprs-station\ntap MENU\nshot aprs-menu\ntap EXIT\n"
          + heard(-90, "CAROL-9", ":N0CALL-7 :Traffic on the bridge, home at eight{1") + "shot aprs-message\n",
    "focus": TALK + "wait 9000\nshot focus\nsig 145.5 -74\nwait 900\nshot focus-receive\n",
    "ab": AB + TALK + "wait 7000\nshot ab\nsig 145.5 -74\nwait 900\nshot ab-receive\nnosig\nwait 500\nptt 1\nwait 4200\nshot ab-transmit\nptt 0\n"
          "tap 2\ntap MENU\nwait 1500\nshot ab-repeater\n",
    "menu": "tap MENU\nshot menu\ntap *\ntap *\nshot menu-channel\n" + "tap DOWN\n" * 4 + "tap MENU\n" + "tap 8\n" * 3 + "shot choose-tone\n",
    "roger": "".join("tap %s\n" % k for k in "76437") + "tap MENU\n" + "tap DOWN\n" * 6 + "shot choose-roger\n",
    "find": "tap 1\ntap 4\ntap 5\ntap 5\nshot find-frequency\ntap EXIT\ntap EXIT\ntap EXIT\ntap EXIT\ntap 7\ntap 3\nshot find-name\n",
    "radar": "tap *\nwait 1500\nwait 1500\nsig 446.05625 -88\nwait 1500\nshot radar\n",
    "spectrum": "sig 145.3 -72\nsig 145.4875 -95\nsig 145.6 -83\nsig 145.7125 -100\nsig 145.95 -90\nlong 5\nwait 4000\nnosig\nsig 145.3 -72\nsig 145.6 -83\nwait 5000\nshot spectrum\n",
    "heard": "sig 145.525 -98\ntap *\nwait 4500\nnosig\nwait 9000\nsig 433.5 -80\nwait 9000\nnosig\nwait 31000\nsig 446.08125 -70\nwait 6500\nnosig\nwait 4000\ntap EXIT\nlong 1\nshot heard\n",
    "messages": "sig 145.5 -79\nfsk %s\nnosig\nwait 3000\nlong 9\ntap DOWN\ntap DOWN\ntap MENU\nwait 400\nsig 145.5 -79\nfsk %s\nnosig\nwait 1200\nshot messages\ntap 7\ntap 7\ntap 7\nshot messages-keys\n"
                % (frame(b"ARE YOU COMING?", b"ALICE", 3), frame(b"\x1b\x1b\x1bRCVD" + bytes([1, 81]), b"ALICE", 1)),
    "finder": "long 4\nsig 446.00625 -40 885\nwait 4000\nshot finder\n",
    "fm": "long 0\nwait 300\nshot fm\n",
}

def main():
    from PIL import Image, ImageOps
    os.makedirs(OUT, exist_ok=True)
    ee = os.path.join(tempfile.mkdtemp(), "ee.bin")
    with open(ee, "wb") as f: f.write(eeprom())
    sim.build()
    n = 0
    for name, script in SCENES.items():
        for l in sim.run(script, ee):
            if not l.startswith("SHOT"): continue
            _, shot, hx = l.split(); fb = bytes.fromhex(hx)
            im = Image.new("P", (128, 64)); im.putpalette([246, 160, 64, 34, 24, 16]); px = im.load()
            for y in range(64):
                for x in range(128): px[x, y] = fb[y // 8 * 128 + x] >> (y & 7) & 1
            ImageOps.expand(im.resize((512, 256), Image.NEAREST), 12, 0).save(os.path.join(OUT, shot + ".png"), optimize=True); n += 1
    print(n, "pictures in", OUT)

if __name__ == "__main__":
    main()
