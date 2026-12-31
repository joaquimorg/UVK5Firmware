#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""Drive the simulator: python tools/sim.py script.txt [-e eeprom.bin] [-o sheet.png]
Builds it with gcc (through WSL on Windows). Prints everything but screenshots, which go to a contact sheet."""
import argparse, os, subprocess, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def sh(cmd, **kw):
    if os.name == "nt":
        cmd = ["wsl.exe", "-d", "Ubuntu", "--cd", ROOT, "--", "bash", "-c", cmd]
    else:
        cmd = ["bash", "-c", cmd]; kw.setdefault("cwd", ROOT)
    return subprocess.run(cmd, capture_output=True, **kw)

def build():
    r = sh("mkdir -p build && gcc -std=gnu2x -O1 -g -fshort-enums -fsanitize=address,undefined -fno-sanitize-recover=all "
           "-Wall -Wextra -Wno-format-truncation -Isrc sim/hal_sim.c src/*.c -lm -o build/earshot-sim")
    if r.returncode or r.stderr:
        sys.stderr.write(r.stderr.decode())
    if r.returncode:
        sys.exit(1)

def wslpath(p):
    p = os.path.abspath(p)
    return "/mnt/" + p[0].lower() + p[2:].replace("\\", "/") if os.name == "nt" else p

def run(script, eeprom=None):
    r = sh("./build/earshot-sim " + ("'%s'" % wslpath(eeprom) if eeprom else ""), input=script.encode())
    lines = r.stdout.decode().splitlines()
    if r.returncode:
        sys.stderr.write(r.stderr.decode()[-4000:])
        raise SystemExit("simulator exited with %d after: %s" % (r.returncode, lines[-1:] and lines[-1][:80]))
    return lines

def sheet(lines, out, cols=4, k=3):
    from PIL import Image, ImageDraw
    shots = [l.split()[1:] for l in lines if l.startswith("SHOT")]
    if not shots:
        return
    w, h = 128 * k + 12, 64 * k + 24
    im = Image.new("RGB", (w * min(cols, len(shots)), h * -(-len(shots) // cols)), "white")
    d = ImageDraw.Draw(im)
    for n, (name, hx) in enumerate(shots):
        fb = bytes.fromhex(hx); ox, oy = n % cols * w + 6, n // cols * h + 18
        d.text((ox, oy - 14), name, fill="black")
        s = Image.new("RGB", (128, 64), (199, 222, 150)); p = s.load()
        for y in range(64):
            for x in range(128):
                if fb[y // 8 * 128 + x] >> (y & 7) & 1: p[x, y] = (24, 32, 16)
        im.paste(s.resize((128 * k, 64 * k), Image.NEAREST), (ox, oy))
    im.save(out)

if __name__ == "__main__":
    a = argparse.ArgumentParser(); a.add_argument("script"); a.add_argument("-e"); a.add_argument("-o", default="build/sheet.png")
    o = a.parse_args(); build()
    L = run(open(o.script, encoding="utf8").read(), o.e)
    print("\n".join(l for l in L if not l.startswith("SHOT"))); sheet(L, o.o)
