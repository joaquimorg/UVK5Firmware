#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""APRS: the decoder on its own, then the whole receiver on the simulator, whose modem is ideal.
What the modem of the real chip does was measured on a radio and is described in src/aprs.c."""
import math, os, random, struct, sys, wave
from test_app import *
import aprs

def unit(lines):
    r = sim.sh("mkdir -p build && gcc -std=gnu2x -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Isrc tests/aprs_unit.c src/ax25.c src/util.c -o build/aprs-unit && ./build/aprs-unit", input="".join(l + "\n" for l in lines).encode())
    assert r.returncode == 0 and not r.stderr, r.stderr.decode()[-2000:]
    return r.stdout.decode().splitlines()
def parse(src, info, **kw):
    v = unit(["F " + aprs.ui(src, info, **kw)[:-2].hex()])[0]
    if v == "-": return None
    k = v.split("|"); return dict(name=k[0], via=k[1], to=k[2], text="|".join(k[3:-6]), placed=int(k[-6]), lat=int(k[-5]) / 60000, lon=int(k[-4]) / 60000, moving=int(k[-3]), course=int(k[-2]), speed=int(k[-1]))
near = lambda a, b, e=2e-4: abs(a - b) < e
def test_positions():
    r = parse("CT1AAA-9", "!3843.12N/00908.50W-Lisbon", path=("CQ0PRP-3*", "WIDE2-1")); assert r["name"] == "CT1AAA-9" and r["via"] == "CQ0PRP-3" and r["text"] == "Lisbon" and near(r["lat"], 38.71867) and near(r["lon"], -9.14167), r
    r = parse("CT1AAA", "@092345z3346.50S/15112.30E>088/036 going"); assert near(r["lat"], -33.775) and near(r["lon"], 151.205) and (r["moving"], r["course"], r["speed"], r["text"]) == (1, 88, 66, " going"), r
    r = parse("WX1", "!4903.50N/07201.75W_220/004g005t077"); assert r["placed"] and not r["moving"] and r["text"] == "25 C, 6 km/h from 220", r
    for code, want in (("220/004g005t032", "0 C, 6 km/h from 220"), (".../...g...t-04h50", "-20 C"), ("220/004g005t...", "220/004g005t..."), ("t077", "t077"), ("", "")): assert parse("WX1", "!4903.50N/07201.75W_" + code)["text"] == want, code
    r = parse("N0CALL", "=/5L!!<*e7>7P[comp"); assert near(r["lat"], 49.5, 1e-3) and near(r["lon"], -72.75, 1e-3) and r["text"] == "comp", r          # example of the APRS specification
    r = parse("N0CALL", "!49  .  N/072  .  Wx"); assert r["placed"] and near(r["lat"], 49), r                                                   # deliberately vague
    r = parse("CT1AAA", ";LEADER   *092345z4903.50N/07201.75W>088/036"); assert r["name"] == "LEADER" and near(r["lon"], -72.02917) and r["speed"] == 66, r
    r = parse("CT1AAA", ")AID #2!4903.50N/07201.75WA"); assert r["name"] == "AID #2" and r["placed"], r
def test_mic_e():
    # specification example: 33 25.64 N, 12 07.74 W, 20 knots, 251 degrees
    r = parse("N0CALL", '`(_fn"Oj/hello', dst="S32U6T"); assert near(r["lat"], 33 + 25.64 / 60) and near(r["lon"], -(12 + 7.74 / 60)) and (r["speed"], r["course"]) == (37, 251) and r["text"] == "hello", r
    r = parse("N0CALL", '`(_fn"Oj/>"4T}hi', dst="33RUUT"); assert r["text"] == "hi" and near(r["lon"], -(112 + 7.74 / 60)) and near(r["lat"], 33 + 25.54 / 60), r
    r = parse("CT1AAA", "'%rTl!->/", dst="SXTQ30"); assert r["lat"] > 0 and r["lon"] > 0, r          # east
def test_other_reports():
    r = parse("CT1AAA", ":CT2BBB-7 :hello there{12"); assert r["to"] == "CT2BBB-7" and r["text"] == "hello there{12" and not r["placed"], r
    assert parse("CT1AAA", ">on the hill")["text"] == "on the hill"; assert parse("CT1AAA", "T#005,199")["text"] == "T#005,199"
    for bad in ("!", "!38", "/1234567", "!9943.12N/00908.50W-", "!3843.12X/00908.50W-", "`ab", ";x", ")ab", ":x", "="): r = parse("CT1AAA", bad); assert r and not r["placed"], (bad, r)
def test_distance_and_bearing():
    rnd = random.Random(3); P = []
    for _ in range(400):
        la, lo = rnd.uniform(-65, 65), rnd.uniform(-180, 180); d = 10 ** rnd.uniform(2.3, 5.5); b = rnd.uniform(0, 2 * math.pi)
        P.append((la, lo, la + d * math.cos(b) / 111195, (lo + d * math.sin(b) / 111195 / math.cos(math.radians(la)) + 540) % 360 - 180))
    worst = [0, 0]
    for p, l in zip(P, unit(["D %d %d %d %d" % tuple(round(v * 60000) for v in p) for p in P])):
        a, o, c, q = map(math.radians, p); m, deg = map(int, l.split())
        h = math.sin((c - a) / 2) ** 2 + math.cos(a) * math.cos(c) * math.sin((q - o) / 2) ** 2; true = 2 * 6371000 * math.asin(math.sqrt(h))
        br = math.degrees(math.atan2(math.sin(q - o) * math.cos(c), math.cos(a) * math.sin(c) - math.sin(a) * math.cos(c) * math.cos(q - o))) % 360
        worst = [max(worst[0], abs(m - true) / true), max(worst[1], abs((deg - br + 180) % 360 - 180))]
    print("     distance within %.1f %%, bearing within %.1f degrees" % (worst[0] * 100, worst[1])); assert worst[0] < .02 and worst[1] < 2.5, worst
    assert unit(["D 0 0 0 0"]) == ["0 0"]
def test_locators():
    v = [l.split() for l in unit(["L IM58KR", "L IM58", "L IM58KR55", "L IM5", "L ZZ58", "L IM58K", "L ", "L IM58KRA1"])]
    assert near(int(v[0][0]) / 60000, 38.72917, 1e-3) and near(int(v[0][1]) / 60000, -9.125, 1e-3) and v[1] == ["2310000", "-540000"] and len(v[2]) == 2 and all(x == ["-"] for x in v[3:]), v
def test_noise_and_nonsense():
    assert all(int(x) < 100 for x in unit(["Z %d" % i for i in range(4)]))

def test_one_wrong_bit_is_mended():
    r = random.Random(5); fr = [aprs.ui("CT1AAA-9", "!3850.12N/00915.50W>Packet %d " % i + "~\x7f" * (i % 9), path=("CQ0PRP-3*", "WIDE2-1")) for i in range(40)]; L = []
    for f in fr:
        b = aprs.line_bits(f, head=5, level=r.randrange(2)); b[r.randrange(41, len(b) - 48)] ^= 1; L.append("R " + "".join(map(str, b)))
    out = unit(L); ok = sum(o == f[:-2].hex() for o, f in zip(out, fr)); print("     %d of 40 mended" % ok); assert ok >= 34 and all(o in ("-", f[:-2].hex()) for o, f in zip(out, fr)), out
    b = aprs.line_bits(fr[0], head=5); assert unit(["R " + "".join(map(str, b))]) == ["-"]; b[60] ^= 1; b[200] ^= 1; b[333] ^= 1; assert unit(["R " + "".join(map(str, b))]) == ["-"]
# --- the whole receiver --------------------------------------------------------------------------
OPEN = typ("277") + "tap MENU\nwait 300\n"
def menu(n): return "tap *\n" + ("tap DOWN\n" * n if n < 5 else "tap UP\n" * (8 - n)) + "tap MENU\nwait 200\n"          # 0 write 1 send 2 messages 3 callsign 4 locator 5 frequency 6 sound 7 clear
def bits(*fr, level=0, lead=(), head=45):
    b = list(lead)
    for f in fr: b += aprs.line_bits(f, head=head, level=level)
    return "bits %s\n" % aprs.pack_bits(b).hex()
def on_air(b, mhz=144.8): return "sig %s -80\nwait 100\n%snosig\nwait 400\n" % (mhz, b)
def texts(L): return [aprs.text(p[5:]) for p in replies(L) if p[:2] == b"\x21\x06"]
PC = "uart %s\n" % HELLO
F = aprs.ui("CT1AAA-9", "!3850.12N/00915.50W>088/036Test {1} ~~~~\x7f", path=("CQ0PRP-3*", "WIDE2-1"))
def test_receives_every_alignment_and_level():
    for level in (0, 1):
        for shift in range(0, 8, 3):
            L = run(PC + OPEN + on_air(bits(F, level=level, lead=[0, 1] * 20 + [1] * shift)) + "state\n"); assert texts(L) == [aprs.text(F[:-2])] and last(L)["scr"] == 11 and last(L)["pa"] == 0, (level, shift, texts(L))
def test_several_frames_in_one_transmission():
    assert len(texts(run(PC + OPEN + on_air(bits(F, aprs.ui("CT2BBB", ">second"), aprs.ui("CT3CCC", ">third"), head=8, lead=[0, 0, 0, 0, 0, 0, 0, 1] * 40))))) == 3
def test_works_below_the_squelch():
    assert len(texts(run(PC + OPEN + ("uart %s\nwait 100\n%swait 400\n" % (HELLO, bits(F))) * 5))) == 5
def test_damaged_frame_is_mended_and_marked():
    b = aprs.line_bits(F); b[600] ^= 1; L = run(PC + OPEN + on_air("bits %s\n" % aprs.pack_bits(b).hex()) + "shot mended\n"); p = [p for p in replies(L) if p[:2] == b"\x21\x06"]
    assert len(p) == 1 and p[0][4] & 0x80 and aprs.text(p[0][5:]) == aprs.text(F[:-2])
def test_damaged_frames_are_dropped():
    b = aprs.line_bits(F); b[600] ^= 1; b[700] ^= 1; b[450] ^= 1; assert texts(run(PC + OPEN + on_air("bits %s\n" % aprs.pack_bits(b).hex()))) == []
def test_list_order_and_selection():
    who = lambda i: aprs.ui("CT%dAA" % i, ">number %d" % i); s = "".join(on_air(bits(who(i))) for i in range(1, 5))
    img = lambda s: [l.split()[2][2048:] for l in run(OPEN + s) if l.startswith("SHOT")]
    a = img(s + "tap DOWN\ntap DOWN\ntap MENU\nshot a\n" + on_air(bits(who(9))) + "wait 5000\nshot b\n"); assert a[0][:1200] == a[1][:1200]          # what is being read stays
    run(OPEN + "".join(on_air(bits(who(i))) for i in range(1, 16)) + "tap UP\n" + "tap DOWN\nshot l\n" * 12 + menu(7) + "shot m\n")
def test_a_status_keeps_place_and_picture():
    row = lambda s: next(l.split()[2] for l in run(OPEN + s + "shot a\n", with_home()) if l.startswith("SHOT")); fb = lambda h: [h[2 * (p * 128):2 * (p * 128 + 11)] for p in (1, 2)]
    assert fb(row(on_air(bits(F)))) == fb(row(on_air(bits(F)) + on_air(bits(aprs.ui("CT1AAA-9", ">parked")))))
def test_locator_is_kept_and_checked():
    out = os.path.join(TMP, "loc.bin"); keys = "tap 4\ntap 4\ntap 4\nwait 1100\ntap 6\nwait 1100\nlong 5\nlong 8\ntap 5\ntap 5\nwait 1100\ntap 7\ntap 7\ntap 7\nwait 1100\n"      # IM58KR
    L = run(OPEN + menu(4) + keys + "shot locator\ntap MENU\nwait 300\nstate\nsave %s\n" % sim.wslpath(out)); b = open(out, "rb").read()
    assert b[0x1C28:0x1C30] == b"IM58KR\0\0" and b[:0x1C28] == EE[:0x1C28] and b[0x1C30:] == EE[0x1C30:], b[0x1C20:0x1C30]
    run(OPEN + menu(4) + "tap 2\ntap MENU\nsave %s\n" % sim.wslpath(out)); assert open(out, "rb").read() == EE                                    # nonsense is refused
    e = bytearray(EE); e[0x1C28:0x1C30] = b"IM58KR\0\0"; p = os.path.join(TMP, "home.bin"); open(p, "wb").write(e)
    others = [aprs.ui("CT2BBB", "=4109.00N/00836.50W-Porto, on the hill since the morning with a new antenna and a flask of coffee"), aprs.ui("CQ0PRP-3", ">Repeater, no position"), aprs.ui("CT3CCC", ":CT1AAA-7 :see you at eight{3")]
    L = run(OPEN + "shot waiting\n" + "".join(on_air(bits(f)) for f in [others[0], F, others[1]]) + "wait 2000\nshot list\ntap DOWN\ntap MENU\nshot station\ntap MENU\ntap DOWN\ntap MENU\nshot far\ntap MENU\n" + on_air(bits(others[2]))[:-9] + "shot message\n", p)
    sim.sheet([l for l in L if l.startswith("SHOT")], os.path.join(ROOT, "build", "aprs.png"), 3, 3)
def test_never_transmits_and_ignores_noise():
    r = random.Random(1); s = "".join("sig 144.8 -80\nbits %s\nnosig\n" % bytes(r.randrange(256) for _ in range(1100)).hex() for _ in range(6))
    L = run(PC + OPEN + s + "wait 20000\nptt 1\nwait 300\nstate\nptt 0\nwait 200\nstate\n"); assert texts(L) == [] and last(L)["scr"] == 0 and not any(l.startswith("PA") for l in L)
def test_data_on_the_cable_does_not_stop_a_packet():
    L = run(PC + OPEN + "talk 1\n" + ("uart %s\nwait 100\n" % HELLO + on_air(bits(F))) * 5 + "talk 0\nstate\n"); assert len(texts(L)) == 5 and last(L)["scr"] == 11 and not any(l.startswith("PA") for l in L), len(texts(L))
def test_ptt_still_stops_a_packet_and_leaves():
    L = run(OPEN + "sig 144.8 -80\nptt 1\nbits %s\nstate\nptt 0\nwait 200\nstate\n" % aprs.pack_bits(aprs.line_bits(F) * 3).hex()); assert states(L)[-1]["scr"] == "0"
def test_leaving_gives_the_radio_back():
    s = states(run(OPEN + on_air(bits(F)) + "tap EXIT\nwait 300\nsig 145.5 -80\nwait 200\nstate\n" + "fsk %s\nwait 1500\nstate\n" % frame(b"HI", b"X1").hex())); assert s[0]["spk"] == "1" and s[1]["unread"] == "1", s
def sent(L):
    """What went out on the air: (frequency, text), after checking the frame bit by bit."""
    out = []
    for l in L:
        if not l.startswith("AFSK"): continue
        _, b, f = l.split(); assert set(b) <= {"0", "1"}, b; good, flags, bad = aprs.frames([int(c) for c in b]); assert len(good) == 1 and not bad and flags >= 40, (flags, bad)
        out.append((int(f[1:]), aprs.text(good[0])))
    return out
def with_home(call=b"CT1AAA", loc=b"IM58KR\0\0"):
    e = bytearray(EE); e[0x1C28:0x1C30] = loc; e[0xEB0:0xEC0] = call.ljust(16, b"\0"); p = os.path.join(TMP, "tx.bin"); open(p, "wb").write(e); return p
def test_position_is_sent_when_asked():
    L = run(OPEN + "wait 60000\n", with_home()); assert sent(L) == []
    L = run(OPEN + "shot aprs_wait\nlong MENU\nwait 3000\nstate\n" + on_air(bits(F)) + "shot aprs_after\n", with_home()); assert sent(L) == [(14480000, "CT1AAA-7>APZUVK,WIDE1-1,WIDE2-1:=3843.75N/00907.50W[UVKx-FW")], sent(L)
    s = last(L); assert s["scr"] == 11 and s["pa"] == 0 and s["illegal"] == 0
    r = parse("CT1AAA-7", "=3843.75N/00907.50W[UVKx-FW"); assert near(r["lat"], 38.72917) and near(r["lon"], -9.125)
    assert sent(run(OPEN + "long MENU\nwait 3000\n", with_home(b"CT1AAA-", b"\xff" * 8))) == [] and sent(run(OPEN + "long MENU\nwait 3000\n", with_home(loc=b"\xff" * 8))) == []      # no locator
    for call in (b"NOCALL", b"123456", b"CT1", b"\xff", b"PMR123", b"PMR-3", b"CT1AAA1", b"CT1A--7", b"CT1AA-0", b"CT1A-16"): assert sent(run(OPEN + "long MENU\nwait 3000\n", with_home(call))) == [], call
def test_aprs_has_its_own_callsign():
    out = os.path.join(TMP, "call.bin"); one = lambda *k: "".join("tap %s\nwait 1100\n" % x for x in k)
    keys = one("2").replace("tap 2\n", "tap 2\ntap 2\ntap 2\n") + one("8") + "long 2\n" + one("2", "3")                   # CT2AD
    L = run(OPEN + "long MENU\nwait 300\nshot aprs_call\n" + keys + "tap MENU\nwait 300\nstate\nshot aprs_ready\nlong MENU\nwait 3000\nsave %s\n" % sim.wslpath(out), with_home(b"PMR123")); b = open(out, "rb").read()
    assert [t[:18] for f, t in sent(L)] == ["CT2AD-7>APZUVK,WID"] and b[0x1C50:0x1C60] == b"CT2AD".ljust(16, b"\0") and b[0xEB0:0xEB6] == b"PMR123" and b[0x1C60:0x1D00] == EE[0x1C60:0x1D00], (sent(L), b[0x1C50:0x1C60])
    assert [t[:7] for f, t in sent(run(OPEN + "long MENU\nwait 3000\n", out))] == ["CT2AD-7"]                                          # after switching off and on
    for call in (b"W1AW", b"G0ABC-10", b"4X1AB", b"CT1AAA-15", b"M0A-1", b"9A1BCD"): e = bytearray(open(out, "rb").read()); e[0x1C50:0x1C60] = call.ljust(16, b"\0"); p = os.path.join(TMP, "c2.bin"); open(p, "wb").write(e); w = call.decode() + ("" if b"-" in call else "-7"); assert [t.split(">")[0] for f, t in sent(run(OPEN + "long MENU\nwait 3000\n", p))] == ([w] if len(call.split(b"-")[0]) > 3 else []), call
def test_sends_wide_and_at_full_power_whatever_the_vfo_has():
    pa = lambda L: [l for l in L if l.startswith("PA")]; low = "uart %s\nuart %s\nuart %s\nwait 200\n" % (HELLO, pkt(0x0B03, bytes([1])), pkt(0x0B04, bytes([1])))
    L = run(low + "state\nptt 1\nwait 300\nptt 0\nwait 1000\n" + OPEN + "long MENU\nwait 3000\ntap EXIT\nstate\n", with_home()); a, b = states(L); assert (a["pwr"], a["bw"]) == ("1", "1") == (b["pwr"], b["bw"])
    voice, packet = pa(L); assert "bw=3648" in voice and "bw=3628" in packet; bias = [int(x.split("=")[1].split()[0]) for x in (voice, packet)]; full = pa(run("uart %s\nuart %s\nwait 200\nptt 1\nwait 300\nptt 0\n" % (HELLO, pkt(0x0B03, bytes([7])))))[0]
    assert bias[1] > 10 * bias[0] and bias[1] == int(full.split("=")[1].split()[0]), (voice, packet, full)
def test_another_radio_with_my_callsign_is_listed():
    f = aprs.ui("CT1AAA-7", "=3843.75N/00907.50W[UVKx-FW", path=("WIDE1-1", "WIDE2-1")); a, b = [l.split()[2][:80] for l in run(OPEN + "shot a\n" + on_air(bits(f)) + "wait 3000\nshot b\n", with_home()) if l.startswith("SHOT")]; assert a != b
def test_receives_again_after_sending():
    assert len(texts(run(PC + OPEN + "long MENU\nwait 2500\nuart %s\n" % HELLO + on_air(bits(F)), with_home()))) == 1
def test_position_waits_for_a_free_channel():
    L = run(OPEN + "sig 144.8 -80\nwait 300\nlong MENU\nwait 5000\nstate\nnosig\nwait 4000\nstate\n", with_home()); k = [l[:4] for l in L if l.startswith(("STATE", "AFSK"))]; assert k == ["STAT", "AFSK", "STAT"], k
    assert sent(run(OPEN + "sig 144.8 -80\nwait 300\nlong MENU\nwait 60000\nnosig\nwait 9000\n", with_home())) == []                                        # gives up
def test_no_aprs_outside_the_band_plan():
    out = os.path.join(TMP, "plan.bin"); e = bytearray(open(with_home(), "rb").read()); p = os.path.join(TMP, "plan0.bin"); open(p, "wb").write(e)
    L = run(typ("446100") + "tap MENU\nwait 300\n" + OPEN + menu(5) + "long MENU\nwait 3000\nstate\n", p); assert sent(L) == [] and last(L)["illegal"] == 0 and not any(l.startswith("PA") for l in L)
WRITE = on_air(bits(F)) + "tap 9\ntap 4\ntap 4\nwait 1100\ntap 4\ntap 4\ntap 4\nwait 1100\nshot aprs_write\ntap MENU\n"                                     # HI
ACK = lambda t, src="CT1AAA-9", to="CT1AAA-7": bits(aprs.ui(src, ":%-9s:%s" % (to, t)))
def test_message_is_repeated_until_acknowledged():
    L = run(OPEN + WRITE + "wait 60000\nshot aprs_noanswer\n", with_home()); assert sent(L) == [(14480000, "CT1AAA-7>APZUVK,WIDE1-1,WIDE2-1::CT1AAA-9 :HI{01")] * 3, sent(L)
    L = run(OPEN + WRITE + "wait 3000\n" + on_air(ACK("ack01")) + "shot aprs_acked\nwait 60000\n", with_home()); assert len(sent(L)) == 1
    L = run(OPEN + WRITE + "wait 3000\n" + on_air(ACK("ack77")) + "wait 60000\n", with_home()); assert len(sent(L)) == 3                                         # somebody else's
def test_messages_for_me_are_acknowledged():
    L = run(OPEN + on_air(ACK("Hello there{4B", "CT2BBB-1")) + "wait 3000\nshot aprs_msg\n", with_home()); assert sent(L) == [(14480000, "CT1AAA-7>APZUVK,WIDE1-1,WIDE2-1::CT2BBB-1 :ack4B")], sent(L)
    for x in (ACK("no number", "CT2BBB-1"), ACK("ack01", "CT2BBB-1"), ACK("other{1", "CT2BBB-1", "CT1AAA-5"), ACK("other{1", "CT2BBB-1", "CT1AAAA")): assert sent(run(OPEN + on_air(x) + "wait 9000\n", with_home())) == []
    assert sent(run(typ("7323") + "tap MENU\ntap UP\ntap MENU\n" + "tap EXIT\n" * 5 + OPEN + on_air(ACK("Hello{1", "CT2BBB-1")) + "wait 5000\n", with_home())) == []         # Msg receipts off
def test_messages_for_me_are_kept_and_shown():
    img = lambda L: [l.split()[2] for l in L if l.startswith("SHOT")]; beacon = on_air(bits(aprs.ui("CT2BBB-1", ">just a beacon"))) + "wait 3000\n"
    say = on_air(ACK("Hello there{4B", "CT2BBB-1")) + "wait 3000\n"
    a = img(run(OPEN + say + "shot a\n" + beacon + "tap EXIT\n" + menu(2) + "shot b\n", with_home())); assert a[0][256:1500] == a[1][256:1500]                 # a beacon does not wipe it
    L = run(OPEN + say + "tap MENU\ntap 6\ntap MENU\nwait 2500\nstate\n", with_home()); assert sent(L)[-1][1].endswith(":CT2BBB-1 :M{01") and last(L)["scr"] == 11          # MENU replies
    b = img(run(OPEN + say + say + menu(2) + "shot c\n", with_home())) + img(run(OPEN + say + menu(2) + "shot c\n", with_home())); assert b[0][256:1500] == b[1][256:1500]        # repeated, kept once
    t = lambda on: len([l for l in run((ALERT if on else "") + OPEN + say + on_air(bits(F)) + "state\n", with_home()) if l.startswith("TONE") and l.endswith("speaker")]); assert t(False) == 0 and t(True) >= 2
    assert len(texts(run(ALERT + PC + OPEN + say + "uart %s\n" % HELLO + on_air(bits(F)), with_home()))) == 2                                                        # hears on after the sound
def test_editors_return_to_the_aprs_screen():
    for n in (3, 4): s = states(run(OPEN + menu(n) + "state\ntap EXIT\nwait 100\nstate\n", with_home())); assert [x["scr"] for x in s] == ["8", "11"], (n, s)
    s = states(run(OPEN + on_air(bits(F)) + "tap 9\nstate\ntap EXIT\nwait 100\nstate\ntap EXIT\nstate\n", with_home())); assert [x["scr"] for x in s] == ["8", "11", "0"], s
def test_every_view_can_be_reached_and_drawn():
    r = random.Random(2); keys = ["UP", "DOWN", "MENU", "EXIT", "*", "9", "SIDE1", "5"]
    for seed in range(4): run(OPEN + on_air(bits(F)) + on_air(ACK("A long message with many words to read, all the way to the end{1", "CT2BBB-1")) + "".join("%s %s\nshot x\n" % ("tap" if r.random() < .93 else "long", r.choice(keys)) + ("tap *\n" if i % 9 == 0 else "") for i in range(120)), with_home())
def test_own_packets_from_a_repeater_are_not_listed():
    f = aprs.ui("CT1AAA-7", "=3843.75N/00907.50W[", path=("CQ0PRP-3*",)); a, b = [l.split()[2][:80] for l in run(OPEN + "shot a\n" + on_air(bits(f)) + "wait 3000\nshot b\n", with_home()) if l.startswith("SHOT")]; assert a == b
def test_every_length_and_content_is_framed_right():
    r = random.Random(9); L = []
    for i in range(300): t = "".join(chr(r.choice([r.randrange(32, 127), 126, 63])) for _ in range(r.randrange(0, 81))); L.append(t)
    for t, o in zip(L, unit(["T CT1AAA-%d %s" % (i % 16, t) for i, t in enumerate(L)])): assert [f[f.index(b"\x03\xf0") + 2:].decode() for f in aprs.frames([int(c) for c in o])[0]] == [t], (t, o)
def test_pc_decodes_recorded_audio():
    r = random.Random(4); b = aprs.line_bits(F, head=30); x = [0] * 3000; ph = 0.0
    for i in range(len(b) * 20): ph += 2 * math.pi * (1200.4 if b[i // 20] else 2199) / 24000; x.append(int((6000 if b[i // 20] else 3500) * math.sin(ph)) + r.randrange(-1500, 1500))
    x += [0] * 3000; assert aprs.decode(x, 24000) == [F[:-2]]
def test_audio_for_another_radio():
    p = os.path.join(TMP, "a.wav"); aprs.wav(p, "CT1AAA", "hello"); w = wave.open(p); x = struct.unpack("<%dh" % w.getnframes(), w.readframes(w.getnframes()))
    e = lambda i, f: abs(sum(x[i+k] * complex(math.cos(2 * math.pi * f * k / 48000), math.sin(2 * math.pi * f * k / 48000)) for k in range(40)))
    assert [aprs.text(q) for q in aprs.frames([int(e(i, 1200) > e(i, 2200)) for i in range(0, 48000, 40)])[0]] == ["CT1AAA>APZUVK:>hello"]

if __name__ == "__main__":
    sim.build(); bad = 0; mine = [(n, f) for n, f in list(globals().items()) if n.startswith("test_") and f.__code__.co_filename == __file__]
    for n, f in mine:
        if sys.argv[1:] and not any(w in n for w in sys.argv[1:]): continue
        try: f(); print("ok  ", n[5:].replace("_", " "))
        except (Exception, SystemExit) as e: bad += 1; print("FAIL", n[5:].replace("_", " "), "|", type(e).__name__, str(e)[:500])
    print("failed:", bad); sys.exit(bad != 0)
