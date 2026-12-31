#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""The programmer against a pretend bootloader: every byte must land where it belongs."""
import os, struct, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import k5link
IMG = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "earshot.bin"), "rb").read()
mem, log = {}, []
class Fake:
    def __init__(self, port, baud): assert baud == 38400; self.q = [self.beacon()]; self.fail = 1
    def beacon(self): return struct.pack("<HH", 0x0518, 32) + b"\1\2\2\x0b\x0c\x53\x46\x4a\x53\x47\x36\xff\xff\xff\x8b\0" + b"2.00.06".ljust(16, b"\0")
    def send(self, cmd, b):
        log.append(cmd)
        if cmd == 0x0530: self.q.append(self.beacon())
        if cmd == 0x0519:
            assert b[:4] == b"\x8a\x8d\x9f\x1d"; a, end, ln, _ = struct.unpack_from(">HHHH", b, 4)
            assert ln == 256 and len(b) == 268 and end == (len(IMG) + 255) & ~255 and a < end <= 0xF000
            if a == 0x500 and self.fail: self.fail = 0; return          # one lost block
            mem[a] = b[12:]; self.q.append(struct.pack("<HH", 0x051A, 8) + b"\x8a\x8d\x9f\x1d" + struct.pack(">HH", a, 0))
    def recv(self, want, timeout=1): return self.q.pop(0) if self.q else None
k5link.Link = Fake
k5link.flash("X", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "earshot.bin"))
got = b"".join(mem[a] for a in sorted(mem))
assert got[:len(IMG)] == IMG and len(got) - len(IMG) < 256 and log.count(0x0519) == len(mem) + 1
bad = os.path.join(tempfile.mkdtemp(), "x.bin"); open(bad, "wb").write(b"\xff" * 1000)
try: k5link.flash("X", bad); raise AssertionError("accepted garbage")
except SystemExit as e: assert "not a raw" in str(e)
print("ok   programmer")
