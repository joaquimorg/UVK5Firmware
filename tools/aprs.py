#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""APRS on the PC side.
  listen               prints and logs (aprs.log) every packet the radio decodes on its APRS screen
  compare [ROUNDS]     receiver settings against each other, in turns, while another radio sends packets that
                       arrive weakly; its APRS screen must be open. Nothing is kept in the radio
  hear SECONDS         records from the microphone, next to a radio that receives the packets, and decodes
  hear FILE.wav        the same from a recording
  wav FILE CALL [TEXT] writes AFSK 1200 audio of an APRS status packet, to play into another radio"""
import argparse, math, struct, sys, time, wave
from k5link import Link

# --- AX.25 -----------------------------------------------------------------------------------
def fcs(b):
    c = 0xFFFF
    for x in b:
        c ^= x
        for _ in range(8): c = c >> 1 ^ 0x8408 if c & 1 else c >> 1
    return c ^ 0xFFFF
def addr(call, last=False):
    c, _, s = call.upper().partition("-")
    return bytes(ord(x) << 1 for x in c.ljust(6)) + bytes([0x60 | int(s or 0) << 1 | last])
def ui(src, text, dst="APZUVK", path=()):
    """A star after a repeater in the path: it has passed there."""
    a = [dst, src, *path]
    f = b"".join(bytes([*addr(c.rstrip("*"), i == len(a) - 1)[:6], addr(c.rstrip("*"), i == len(a) - 1)[6] | 0x80 * c.endswith("*")]) for i, c in enumerate(a))
    f += b"\x03\xf0" + text.encode("latin1")
    return f + struct.pack("<H", fcs(f))
def line_bits(frame, head=45, tail=5, level=0):
    """Flags, stuffing and NRZI: the levels on the air."""
    flag, bits, ones = [0, 1, 1, 1, 1, 1, 1, 0], [], 0
    for x in frame:
        for i in range(8):
            b = x >> i & 1; bits.append(b); ones = ones + 1 if b else 0
            if ones == 5: bits.append(0); ones = 0
    out = []
    for b in flag * head + bits + flag * tail:
        if not b: level ^= 1
        out.append(level)
    return out
def pack_bits(b): b = b + [0] * (-len(b) % 8); return bytes(sum(v << (7 - i) for i, v in enumerate(b[k:k+8])) for k in range(0, len(b), 8))
def frames(bits):
    """Every frame with a good FCS, and how many flags and wrong frames there were."""
    prev, ones, buf, good, flags, bad = bits[0] if bits else 0, 0, None, [], 0, []
    for l in bits:
        d = l == prev; prev = l
        if d:
            ones += 1
            if ones > 6: buf = None
            if buf is not None: buf.append(1)
            continue
        n, ones = ones, 0
        if n == 5: continue
        if n != 6:
            if buf is not None: buf.append(0)
            continue
        flags += 1; body, buf = (buf or [])[:-7], []
        if len(body) >= 136:
            by = bytes(sum(v << i for i, v in enumerate(body[k:k+8])) for k in range(0, len(body) & ~7, 8))
            if len(body) % 8 == 0 and struct.unpack("<H", by[-2:])[0] == fcs(by[:-2]): good.append(by[:-2])
            else: bad.append(by)
    return good, flags, bad
def text(f):
    def call(a): s = a[6] >> 1 & 15; return bytes(x >> 1 for x in a[:6]).decode("latin1").strip() + ("-%d" % s if s else "")
    n = next((i for i in range(6, len(f), 7) if f[i] & 1), len(f) - 1) + 1
    a = [call(f[i:i+7]) for i in range(0, n, 7)]
    return "%s>%s:%s" % (a[1], ",".join([a[0]] + a[2:]), f[n+2:].decode("latin1"))
def unpack_bits(b, lsb=False): return [x >> (i if lsb else 7 - i) & 1 for x in b for i in range(8)]

def listen(port):
    """Prints what the radio decodes while its APRS screen is open."""
    l = Link(port, 115200); print(l.hello()); beat = 0
    while True:
        if time.time() - beat > 2: beat = time.time(); l.send(0x0B02)      # keeps the link open
        p = l.recv(0x0621, .5)
        if p: s = "%s %4d dBm %s%s" % (time.strftime("%d/%m/%Y %H:%M:%S"), -(p[4] & 127), " ~"[p[4] >> 7], text(p[5:])); print(s, flush=True); open("aprs.log", "a", encoding="utf8").write(s + "\n")

def decode(x, rate):
    """Frames in audio samples. Two tone filters, then the bit clock is recovered from the changes."""
    n = round(rate / 1200); best = {}
    def power(hz):
        c = [v * math.cos(2 * math.pi * hz * i / rate) for i, v in enumerate(x)]; s = [v * math.sin(2 * math.pi * hz * i / rate) for i, v in enumerate(x)]; a = b = 0.0; o = []
        for i in range(len(x)):
            a += c[i] - (c[i - n] if i >= n else 0); b += s[i] - (s[i - n] if i >= n else 0); o.append(math.hypot(a, b))
        return o
    lo, hi = power(1200), power(2200)
    for twist in (1, .8, 1.25, .65, 1.5, 2, .5, 4, .25):                                                     # one tone may arrive stronger
        lv = [int(p > q * twist) for p, q in zip(lo, hi)]; phase, bits = 0.0, []
        for i in range(1, len(lv)):
            phase += 1200 / rate
            if lv[i] != lv[i - 1]: phase += (0.5 - phase % 1) * .3 if phase % 1 else 0
            if phase >= 1: phase -= 1; bits.append(lv[i])
        for f in frames(bits)[0]: best[f] = best.get(f, 0) + 1
    return list(best)
def hear(seconds, path=None):
    """Records from the default microphone (Windows) and decodes; or decodes a WAV file."""
    if path is None:
        import ctypes, os, tempfile
        path = os.path.join(tempfile.mkdtemp(), "a.wav"); mci = lambda s: ctypes.windll.winmm.mciSendStringW(s, None, 0, None)
        mci("open new type waveaudio alias rec"); mci("set rec bitspersample 16 channels 1 samplespersec 24000 bytespersec 48000 alignment 2")
        if mci("record rec"): sys.exit("cannot record from the microphone")
        time.sleep(seconds); mci("stop rec"); mci('save rec "%s"' % path); mci("close rec")
    with wave.open(path) as w: k, rate = w.getnchannels(), w.getframerate(); assert w.getsampwidth() == 2, "16 bit WAV, please"; x = struct.unpack("<%dh" % (w.getnframes() * k), w.readframes(w.getnframes()))[::k]
    print("%.1f s, peak %d of 32767" % (len(x) / rate, max(map(abs, x), default=0)))
    for f in decode(x, rate): print("  ", text(f))

# REG_43 is the receive filter (<14:12> width, <11:9> width on weak signals, <5:4> 2 = 25 kHz, 0 = 12.5 kHz),
# REG_58 <9:8> the modem's gain, REG_2B the audio filters after the discriminator, REG_7E <15> a fixed gain.
SETTINGS = {
    "as it is":            [],
    "narrower when weak":  [(0x43, 0x3428)],
    "narrower always":     [(0x43, 0x2428)],
    "12.5 kHz filter":     [(0x43, 0x3648)],
    "12.5 kHz, widest":    [(0x43, 0x7E48)],
    "modem gain 0":        [(0x58, 4 << 10 | 0 << 8 | 1 << 1 | 1)],
    "no de-emphasis":      [(0x2B, 0xC100)],
    "no audio filters":    [(0x2B, 0xC700)],
    "front end at most":   [(0x7E, 0xB7EE)],
}
def compare(port, rounds, seconds=6):
    l = Link(port, 115200); print(l.hello())
    if (l.state() or {}).get("screen") != 11: sys.exit("open the APRS screen first")
    tab = {n: [0, 0, 0, 0, []] for n in SETTINGS}; names = list(SETTINGS)
    try:
        for r in range(rounds):
            for n in names[r % len(names):] + names[:r % len(names)]:                 # another order every time: the signal fades
                l.send(0x0620, b"".join(struct.pack("<BH", *x) for x in SETTINGS[n])); a = l.recv(0x0B81, 2)
                if not a or not a[6]: sys.exit("refused by the radio: " + n)
                end = time.time() + seconds; c = (0, 0, 0, 0)
                while time.time() < end:
                    p = l.recv(0x0622, .4)
                    if p: c = struct.unpack_from("<4H", p, 4)
                    else:
                        l.send(0x0601, b"\x67"); q = l.recv(0x0601, .3)
                        if q: tab[n][4].append(((q[5] | q[6] << 8) & 511) / 2 - 180)
                for i in range(4): tab[n][i] += c[i]
            print("round %d of %d" % (r + 1, rounds), {n: tab[n][1] for n in names}, flush=True)
    finally: l.send(0x0620, b""); l.recv(0x0B81, 1)
    print("%-20s %6s %6s %6s %6s  dBm" % ("", "sync", "good", "mended", "bad"))
    for n in sorted(names, key=lambda n: -tab[n][1]): t = tab[n]; print("%-20s %6d %6d %6d %6d  %.0f" % (n, *t[:4], sorted(t[4] or [0])[len(t[4]) // 2]))

def wav(path, call, msg, rate=48000, packets=4):
    s = []; ph = 0.0
    for _ in range(packets):
        bits = line_bits(ui(call, ">" + msg)); n = len(bits) * rate // 1200
        for i in range(n): ph += 2 * math.pi * (1200 if bits[i * 1200 // rate] else 2200) / rate; s.append(int(16000 * math.sin(ph)))
        s += [0] * (rate * 3 // 2)
    with wave.open(path, "wb") as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(struct.pack("<%dh" % len(s), *s))
    print("wrote", path, "%d packets, %.1f s" % (packets, len(s) / rate))

if __name__ == "__main__":
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--port", default="COM3"); a.add_argument("cmd", choices="listen compare hear wav".split()); a.add_argument("args", nargs="*"); o = a.parse_args()
    if o.cmd == "listen": listen(o.port)
    elif o.cmd == "hear": hear(float(o.args[0]) if not o.args[0].endswith(".wav") else 0, o.args[0] if o.args[0].endswith(".wav") else None)
    elif o.cmd == "compare": compare(o.port, int(o.args[0]) if o.args else 4)
    else: wav(o.args[0], o.args[1], " ".join(o.args[2:]) or "UVKx-FW reception test")
