#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""Talks to a Quansheng UV-K5 over its serial cable.
  hello                    firmware version
  backup FILE              save the EEPROM (never overwrites a file)
  state                    live radio state
  key K [K...]             press keys: 0-9 MENU UP DOWN EXIT STAR F SIDE1 SIDE2, prefix L for a long press
  shot FILE.png            picture of the radio's display
  tone HZ MS [SETTLE [GAIN]]   a tone on the speaker, to tune beeps by ear
  flash FILE.bin           program a raw image; the radio must be in its bootloader (PTT held while switching on)"""
import argparse, struct, sys, time

XOR = bytes.fromhex("166c14e62e910d402135d5401303e980")

def crc16(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xFFFF
    return crc

def xor(data):
    return bytes(b ^ XOR[i % 16] for i, b in enumerate(data))

class Link:
    def __init__(self, port, baud=38400):
        import serial
        self.s = serial.Serial(port, baud, timeout=0.05)
        self.buf = b""

    def send(self, cmd, body=b""):
        p = struct.pack("<HH", cmd, len(body)) + body
        self.s.write(b"\xab\xcd" + struct.pack("<H", len(p)) + xor(p + struct.pack("<H", crc16(p))) + b"\xdc\xba")

    def recv(self, want, timeout=1.0):
        end = time.time() + timeout
        while time.time() < end:
            self.buf += self.s.read(256)
            while True:
                i = self.buf.find(b"\xab\xcd")
                if i < 0 or len(self.buf) < i + 4:
                    break
                n = struct.unpack_from("<H", self.buf, i + 2)[0]
                if n > 0x200:
                    self.buf = self.buf[i + 2:]
                    continue
                if len(self.buf) < i + n + 8:
                    break
                pkt = self.buf[i:i + n + 8]
                self.buf = self.buf[i + n + 8:]
                if pkt[-2:] != b"\xdc\xba":
                    continue
                p = xor(pkt[4:4 + n])
                if struct.unpack_from("<H", p)[0] == want:
                    return p
        return None

    def hello(self):
        self.send(0x0514, b"\xff\xff\xff\xff")
        p = self.recv(0x0515)
        return p and p[4:20].split(b"\0")[0].decode("latin1")

    def read(self, addr, n):
        for _ in range(4):
            self.send(0x051B, struct.pack("<HBBI", addr, n, 0, 0xFFFFFFFF))
            p = self.recv(0x051C)
            if p and struct.unpack_from("<H", p, 4)[0] == addr and len(p) >= 8 + n:
                return p[8:8 + n]
        raise IOError("EEPROM read failed at 0x%04x" % addr)

    KEYS = {**{str(i): i for i in range(10)}, "MENU": 10, "UP": 11, "DOWN": 12, "EXIT": 13, "STAR": 14, "F": 15, "SIDE2": 17, "SIDE1": 18}

    def key(self, name):
        long = len(name) > 1 and name[0] == "L"
        k = self.KEYS[name[1:] if long else name]
        self.send(0x0B01, bytes([k, 1])); self.recv(0x0B81)
        time.sleep(0.6 if long else 0.08)
        self.send(0x0B01, bytes([k, 0])); self.recv(0x0B81)
        time.sleep(0.12)

    def state(self):
        self.send(0x0B02)
        p = self.recv(0x0B82)
        if not p:
            return None
        v = struct.unpack_from("<BBBBIIBBBBBBHH", p, 4)
        return dict(zip("vfo screen function tx rx_freq tx_freq mod bw power channel squelch sleeps rssi mv".split(), v))

    def screen(self, timeout=3.0):
        """One mirrored frame, 1024 bytes."""
        self.s.reset_input_buffer(); self.buf = b""
        self.send(0x0A03)
        b, end = b"", time.time() + timeout
        while time.time() < end:
            b += self.s.read(2048)
            i = b.find(b"\xab\xed")
            if i >= 0 and len(b) >= i + 1026:
                self.send(0x0A04); time.sleep(0.15); self.s.reset_input_buffer()
                return b[i + 2:i + 1026]
        self.send(0x0A04)
        return None

def flash(port, image):
    data = open(image, "rb").read()
    sp, pc = struct.unpack_from("<II", data)
    if len(data) > 0xF000 or not (0x20000000 < sp <= 0x20004000) or pc >= len(data) or not pc & 1:
        sys.exit("%s is not a raw UV-K5 image" % image)
    link = Link(port, 38400)
    print("waiting for the bootloader: hold PTT while switching the radio on...", flush=True)
    p = link.recv(0x0518, 300)
    if not p:
        sys.exit("no bootloader seen; nothing was written")
    print("bootloader", p[20:36].split(b"\0")[0].decode("latin1"), flush=True)
    link.send(0x0530, b"*OEFW-LOSEHU".ljust(16, b"\0"))
    if not link.recv(0x0518, 3):
        sys.exit("bootloader did not accept the version; nothing was written")
    end = (len(data) + 0xFF) & ~0xFF
    for a in range(0, len(data), 0x100):
        body = b"\x8a\x8d\x9f\x1d" + struct.pack(">HHHH", a, end, 0x0100, 0) + data[a:a + 0x100].ljust(0x100, b"\0")
        for attempt in range(3):
            link.send(0x0519, body)
            r = link.recv(0x051A, 3)
            if r and struct.unpack_from(">H", r, 8)[0] == a and not (r[10] | r[11]):
                break
            print("block 0x%04x: retry (%s)" % (a, r and r.hex()), flush=True)
        else:
            sys.exit("block 0x%04x FAILED: switch the radio off and flash again, the bootloader is intact" % a)
    print("programmed %d bytes; switch the radio off and on" % len(data))

def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--port", default="COM3")
    a.add_argument("--baud", type=int, default=115200)
    a.add_argument("cmd", choices="hello backup state key shot tone flash".split())
    a.add_argument("args", nargs="*")
    o = a.parse_args()
    if o.cmd == "flash":
        return flash(o.port, o.args[0])
    link = Link(o.port, o.baud)
    v = link.hello()
    if v is None:
        sys.exit("no reply from radio on %s @ %d" % (o.port, o.baud))
    print("version:", v)
    if o.cmd == "backup":
        data = b"".join(link.read(x, 0x40) for x in range(0, 0x2000, 0x40))
        with open(o.args[0], "xb") as f:
            f.write(data)
        print("saved", len(data), "bytes to", o.args[0])
    elif o.cmd == "state":
        print(link.state())
    elif o.cmd == "key":
        for k in o.args:
            link.key(k)
    elif o.cmd == "tone":
        v = [int(x) for x in o.args] + [40, 28][max(0, len(o.args) - 2):]
        link.send(0x0B11, struct.pack("<HHHB", *v)); p = link.recv(0x0B81, 4)
        print("played" if p and p[6] else "refused, the radio is busy")
    elif o.cmd == "shot":
        fb = link.screen()
        if not fb:
            sys.exit("no picture received")
        import sim
        sim.sheet(["SHOT radio " + fb.hex()], o.args[0], 1, 4)

if __name__ == "__main__":
    main()
