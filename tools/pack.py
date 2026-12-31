#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""Packs a raw image the way the stock updater and web flashers expect it."""
import os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from k5link import crc16
KEY = bytes.fromhex("4722c0525d574894b16060db6fe34c7cd84ad68b30ec25e04cd9007fbfe35405e93a976bb06e0cfbb11ae2c9c15647e9"
                    "baf142b6675f0f96f7c93c841b26e14e3b6f66e6a06ab0bfc6a5703aba189e271a535b71b1941e18f2d6810222fd5a28"
                    "91dbba5d64c6fe86839c501c730311d6af30f42c77b27dbb3f29285722d6928b")
raw = open(sys.argv[1], "rb").read()
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "version.h")).read()
ver = ("*" + " ".join(re.search(r'%s "(.*)"' % k, src).group(1) for k in ("NAME", "VERSION_NUMBER"))).encode()[:16].ljust(16, b"\0")
if len(raw) > 0xF000:
    sys.exit("image too large: %d bytes" % len(raw))
data = raw[:0x2000] + ver + raw[0x2000:]
data = bytes(b ^ KEY[i % 128] for i, b in enumerate(data))
crc = crc16(data)
open(sys.argv[2], "wb").write(data + bytes([crc & 255, crc >> 8]))
print("%s: %d bytes, %.1f%% of flash" % (ver.strip(b"*\0").decode(), len(raw), len(raw) * 100 / 0xF000))
