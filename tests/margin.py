#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""How much carrier before the sync word a message needs to be received, per mode. Prints a table."""
from test_app import *
if __name__ == "__main__":
    sim.build()
    for name, setup, mhz in (("plain", "", "145.5"), ("power save", "", "145.5"), ("dual watch, this VFO", "long 2\n", "145.5"), ("dual watch, other VFO", "long 2\n", "433.5")):
        row = []
        for lead in (60, 80, 100, 120, 140, 160, 200, 240, 300):
            got = sum(last(run(setup + "wait %d\nair %s %d %s\nwait 200\nstate\n" % ((3000 if name == "plain" else 12500) + i * 23, mhz, lead, frame(b"HELLO", b"OLD", v=False).hex())))["unread"] for i in range(12))
            row.append("%d:%d%%" % (lead, got * 100 // 12))
        print("%-22s" % name, " ".join(row), flush=True)
