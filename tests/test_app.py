#!/usr/bin/env python3
# Copyright (c) 2026 joaquim.org
# SPDX-License-Identifier: Apache-2.0
"""End-to-end tests of the real application code on the simulator.
python tests/test_app.py"""
import os, random, re, struct, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import sim
from k5link import crc16, xor

def make_eeprom():
    e = bytearray(b"\xff" * 8192)
    def ch(i, f, name, typ=0, code=0, attr=0x25, mod=0):
        e[i*16:i*16+16] = struct.pack("<IIBBBBBBBB", f, 0, code, code, typ | typ << 4, mod << 4, 1 << 2 | 2, 0, 4, 0)
        e[0xD60+i] = attr
        e[0xF50+i*16:0xF50+i*16+16] = name.encode().ljust(16, b"\0")
    ch(0, 14550000, "CHARLIE"); ch(1, 14560000, "REPEATER", 1, 8); ch(2, 44600625, "PMR-1"); ch(3, 43350000, "UHF")
    ch(4, 11810000, "LX TWR", mod=1)
    e[0xE70:0xE78] = bytes([0, 3, 0, 0, 0, 0, 0, 0]); e[0xE80:0xE88] = bytes([0, 0, 0, 3, 0, 0, 0, 0])
    e[0xEB0:0xEC0] = b"CT1AAA".ljust(16, b"\0")
    for base in (0x1E00, 0x1E60):
        for lv in range(10):
            for r, v in enumerate((60+lv*3, 56+lv*3, 45-lv*2, 50-lv*2, 20-lv, 22-lv)): e[base+r*16+lv] = v
    for b in range(7): e[0x1ED0+b*16:0x1ED0+b*16+9] = bytes([50]*3+[100]*3+[140]*3)
    e[0x1F40:0x1F4C] = struct.pack("<6H", 1262, 1755, 1886, 1913, 2070, 2300)
    e[0x1F80:0x1F85] = bytes([3, 8, 14, 19, 24]); e[0x1F88:0x1F90] = bytes([5, 0, 70, 0, 80, 0, 44, 14])
    return bytes(e)

EE = make_eeprom()
TMP = tempfile.mkdtemp()
EEF = os.path.join(TMP, "ee.bin"); open(EEF, "wb").write(EE)
SHOTS = []
FAILS = []

def run(script, ee=EEF):
    L = sim.run(script, ee); SHOTS.extend(l for l in L if l.startswith("SHOT")); return L
def states(L): return [dict(kv.split("=") for kv in l.split()[1:]) for l in L if l.startswith("STATE")]
def last(L): return {k: int(v) for k, v in states(L)[-1].items()}
def typ(s): return "".join("tap %s\n" % c for c in s)
def fsk(L): return [l.split()[1] for l in L if l.startswith("FSK")]
def frame(text, who, v=True, seq=9):
    f = (b"MS" + text).ljust(32, b"\0") + who.ljust(16, b"\0") + (bytes([ord("E"), seq]) if v else b"\0\0")
    return f + (struct.pack("<H", crc16(f)) if v else b"\0\0")
def pkt(cmd, body): p = struct.pack("<HH", cmd, len(body)) + body; return (b"\xab\xcd" + struct.pack("<H", len(p)) + xor(p + struct.pack("<H", crc16(p))) + b"\xdc\xba").hex()
def replies(L):
    b = b"".join(bytes.fromhex(l.split()[1]) for l in L if l.startswith("UART ")); out = []
    while b[:2] == b"\xab\xcd":
        n = struct.unpack_from("<H", b, 2)[0]; out.append(xor(b[4:4+n])); b = b[8+n:]
    return out

# --- receiving -------------------------------------------------------------------------
def test_first_boot_uses_existing_channels_and_writes_nothing():
    s = last(run("wait 5000\nstate\n")); assert s["ch"] == 0 and s["rx"] == 14550000 and s["writes"] == 0

def test_squelch_opens_and_closes_and_is_logged():
    L = run("sig 145.5 -90\nwait 1000\nstate\nnosig\nwait 500\nstate\n"); a, b = states(L)
    assert a["rs"] == "1" and a["spk"] == "1" and b["rs"] == "0" and b["spk"] == "0" and b["diary"] == "1"

def test_ctcss_gates_audio():
    s = states(run("tap UP\nsig 145.6 -80\nwait 800\nstate\nnosig\nsig 145.6 -80 885\nwait 800\nstate\n"))
    assert s[0]["spk"] == "0" and s[1]["spk"] == "1", s

def test_power_save_sleeps_and_still_hears():
    s = states(run("wait 15000\nstate\nsig 145.5 -90\nwait 700\nstate\n"))
    assert int(s[0]["sleeps"]) > 3 and s[1]["rs"] == "1"

def test_dual_watch_hears_the_other_vfo():
    assert last(run("long 2\nsig 433.5 -90\nwait 1500\nstate\n"))["reg"] == 43350000

def delays(setup, sig, n=14):
    """Time from a signal appearing to audio, for signals arriving at different moments."""
    out = []
    for i in range(n):
        L = run(setup + "wait %d\nsig %s -80\n" % (12000 + i * 37, sig) + "wait 10\nstate\n" * 60)
        s = [x["spk"] for x in states(L)]; out.append(10 * (s.index("1") + 1) if "1" in s else 9999)
    return out
def test_squelch_opens_quickly():
    for name, setup, sig, limit in (("plain", "tap MENU\n" + "tap *\n"*3 + "tap DOWN\n"*5 + "tap MENU\ntap UP\ntap MENU\ntap EXIT\n", "145.5", 60),
                                    ("power save", "", "145.5", 260), ("dual watch, this VFO", "long 2\n", "145.5", 160), ("dual watch, other VFO", "long 2\n", "433.5", 160)):
        d = delays(setup, sig); print("     %-22s %d to %d ms" % (name, min(d), max(d))); assert max(d) <= limit, (name, d)
def test_radar_stops_on_busy_channel_and_menu_long_keeps_it():
    s = states(run("tap *\nwait 1500\nsig 433.5 -80\nwait 1500\nstate\nshot radar_listen\nlong MENU\nwait 200\nstate\n"))
    assert s[0]["spk"] == "1" and s[0]["reg"] == "43350000" and s[1]["ch"] == "3" and s[1]["scr"] == "0"

def test_radar_ignores_local_noise_but_hears_through_it():
    s = states(run("noise 118 146 -88\ntap *\nwait 6000\nstate\nsig 145.6 -60\nwait 1500\nstate\nnosig\nwait 300\nstate\nwait 4000\nstate\n"))
    assert [x["spk"] for x in s] == ["0", "1", "0", "0"] and s[1]["reg"] == "14560000" and s[0]["diary"] == "0" and s[3]["diary"] == "1", s
def test_spectrum_finds_the_peak():
    s = states(run("sig 145.6 -70\nsig 145.525 -95\nsig 145.3 -60\nlong 5\nwait 12000\nshot spectrum\ntap MENU\nwait 500\nstate\nshot spectrum_listen\n"))
    assert abs(int(s[0]["reg"]) - 14530000) <= 1250 and s[0]["spk"] == "1", s

def test_finder_reads_frequency_and_tone():
    s = last(run("long 4\nsig 446.00625 -40 885\nwait 4000\nshot finder\ntap MENU\nwait 300\nstate\n"))
    assert s["rx"] == 44600625 and s["spk"] == 1

# --- palette ------------------------------------------------------------------------------
def test_palette_frequencies():
    for q, f in (("1455", 14550000), ("145500", 14550000), ("446006", 44600625), ("43350", 43350000), ("28*5", 2850000),
                 ("1296*2", 129620000), ("145562", 14556250), ("145600", 14560000), ("145587", 14558750)):
        s = last(run(typ(q) + "tap MENU\nwait 100\nstate\n")); assert s["rx"] == f and s["scr"] == 0, (q, s["rx"])
def test_three_digits_prefer_names_over_frequencies():
    assert last(run(typ("869") + "tap MENU\nstate\n"))["scr"] == 10 and last(run(typ("446") + "tap MENU\nwait 100\nstate\n"))["rx"] == 44600000
def test_palette_channel_number_and_name():
    assert last(run(typ("4") + "tap MENU\nwait 100\nstate\n"))["ch"] == 3
    assert last(run(typ("242") + "tap MENU\nwait 100\nstate\n"))["ch"] == 0     # CHA...
def test_palette_setting_by_name_and_persistence():
    out = os.path.join(TMP, "p.bin").replace("\\", "/")
    L = run(typ("778") + "shot find_778\ntap MENU\ntap DOWN\nshot find_edit\ntap MENU\ntap EXIT\ntap EXIT\ntap EXIT\ntap EXIT\nwait 3000\nstate\nsave %s\n" % sim.wslpath(out))
    assert last(L)["foreign"] == 0
    b = open(out, "rb").read(); assert b[0x1C00:0x1C02] == b"ES" and b[0x1C03] == 4
    assert b[:0x1C00] == EE[:0x1C00] and b[0x1D00:] == EE[0x1D00:]
    assert last(run("wait 100\nstate\n", out))["rx"] == 14550000

# --- choosing values --------------------------------------------------------------------------
def test_picker_sets_a_tone_and_cancel_keeps_the_old_one():
    go = typ("79866") + "tap MENU\n"                                        # "RX tone"
    L = run("tap UP\ntap UP\n" + go + "tap 8\ntap 8\ntap 8\nshot pick\ntap EXIT\ntap EXIT\n" + "tap EXIT\n"*5 + "sig 446.00625 -70\nwait 700\nstate\n")
    assert last(L)["spk"] == 1
    L = run("tap UP\ntap UP\n" + go + "tap 8\ntap 8\ntap 8\ntap MENU\n" + "tap EXIT\n"*6 + "sig 446.00625 -70\nwait 700\nstate\nnosig\nsig 446.00625 -70 885\nwait 700\nstate\n")
    assert [s["spk"] for s in states(L)] == ["0", "1"], states(L)            # tenth tone is 88.5 Hz
def test_typed_offset():
    L = run(typ("14575") + "tap MENU\n" + typ("6337") + "tap DOWN\ntap MENU\n" + "tap 6\ntap 0\ntap 0\nshot offset\ntap MENU\n" + "tap EXIT\n"*4 + typ("6337") + "tap MENU\ntap DOWN\ntap DOWN\ntap MENU\n" + "tap EXIT\n"*4 + "wait 100\nshot repeater\nstate\n")
    s = last(L); assert s["rx"] == 14575000 and s["tx"] == 14515000, s
def test_roger_beeps_preview_on_the_speaker_and_play_on_the_air():
    go, counts = typ("76437") + "tap MENU\n", []                           # "ROGER"
    for i in range(13):
        L = run(go + "tap DOWN\n" * i + "wait 100\n" + ("shot roger\n" if i == 7 else "") + "tap MENU\n" + "tap EXIT\n" * 6 + "wait 300\nptt 1\nwait 400\nptt 0\nwait 200\nstate\n")
        pre, air = ([int(l.split()[1]) for l in L if l.startswith("TONE") and l.endswith(w)] for w in ("speaker", "air"))
        first = next((n for n, l in enumerate(L) if l.startswith("PA")), 0)
        assert not any(l.endswith("speaker") for l in L[first:]) and last(L)["pa"] == 0 and last(L)["rs"] == 0, i
        assert not air or pre[-len(air):] == air, (i, pre, air)
        counts.append(len(air))
    assert counts == [0, 2, 1, 2, 3, 3, 1, 2, 2, 6, 4, 3, 16], counts        # Morse K is -.-, CT1AAA has 16 elements
def test_key_beep():
    on = typ("5392") + "tap DOWN\ntap MENU\ntap DOWN\ntap MENU\n" + "tap EXIT\n" * 5
    tones = lambda L: [int(l.split()[1]) for l in L if l.startswith("TONE")]
    assert tones(run("tap 1\ntap 4\nlong 5\n")) == []
    base = len(tones(run(on))); a = tones(run(on + "tap UP\nlong 1\n")); assert a[base:] == [1000, 1000, 1500], a
    L = run(on + "sig 145.5 -80\nwait 500\ntap MENU\nwait 200\nstate\n"); assert len(tones(L)) == base and last(L)["spk"] == 1      # not over a conversation
    L = run(on + typ("145525") + "tap MENU\nwait 300\nstate\nsig 145.525 -80\nwait 100\nstate\n"); assert last(L)["rx"] == 14552500 and last(L)["spk"] == 1
    L = run(on + "hold 1 30\nhold 4 30\nhold 5 30\nhold 5 30\nhold 2 30\nhold 5 30\ntap MENU\nstate\n"); assert last(L)["rx"] == 14552500, last(L)["rx"]   # quick typing
    L = run(on + "wait 15000\ntap UP\nstate\n"); assert len(tones(L)) == base + 1                                             # also from sleep
    assert not any(l.startswith("PA") for l in L)
REPLY = typ("3825") + "tap DOWN\n" * 1 + "tap DOWN\ntap MENU\ntap DOWN\ntap MENU\n" + "tap EXIT\n" * 5
def test_dual_reply():
    call = "long 2\nwait 4000\nsig 433.5 -80\nwait 1500\nnosig\n"
    pa = lambda L: [int(l.split("f=")[1]) for l in L if l.startswith("PA")]
    ptt = "ptt 1\nwait 400\nptt 0\nwait 200\nstate\n"
    assert pa(run(call + "wait 500\n" + ptt)) == [14550000]                                       # off: the selected VFO, as always
    L = run(REPLY + call + "wait 500\nshot reply_b\n" + ptt + "wait 300\n" + ptt); assert pa(L) == [43350000] * 2 and last(L)["cur"] == 1   # and it stays there
    L = run(REPLY + call + "wait 6000\nshot standby\n" + ptt); assert pa(L) == [14550000] and last(L)["cur"] == 0                       # too late
    L = run(REPLY + call + "wait 500\ntap EXIT\ntap EXIT\n" + ptt); assert pa(L) == [14550000]                                          # the user moved on
    L = run(REPLY + "tap EXIT\n" + typ("446006") + "tap MENU\ntap EXIT\n" + call.replace("433.5", "446.00625") + "wait 500\n" + ptt)
    assert pa(L) == [14550000] and last(L)["cur"] == 0                                             # not allowed there: never promised, never sent
    L = run(REPLY + call + "wait 500\nlong 9\ntap DOWN\ntap MENU\n"); assert fsk(L) and pa(L) == [14550000]                              # messages go to the selected VFO
VOX = typ("869") + "tap MENU\n" + "tap DOWN\n" * 3 + "tap MENU\n" + "tap EXIT\n" * 4
def test_vox_transmits_while_talking_and_stops_after():
    s = states(run(VOX + "wait 1000\nstate\nvoice 1\nwait 300\nstate\nshot vox\nwait 1500\nvoice 0\nwait 300\nstate\nvoice 1\nwait 200\nvoice 0\nwait 300\nstate\nwait 700\nstate\n"))
    assert [x["rs"] for x in s] == ["0", "2", "2", "2", "0"] and s[4]["pa"] == "0", [x["rs"] for x in s]
def test_vox_stays_quiet_when_it_should():
    off = states(run("wait 1000\nvoice 1\nwait 900\nstate\n")); assert off[0]["pa"] == "0"                               # not enabled
    for name, s in (("over a conversation", "sig 145.5 -80\nwait 500\nvoice 1\nwait 900\nstate\n"), ("in the menu", "tap MENU\nwait 1000\nvoice 1\nwait 900\nstate\n"),
                    ("right after a conversation", "sig 145.5 -80\nwait 900\nvoice 1\nnosig\nwait 400\nstate\n"), ("in the radar", "tap *\nwait 1500\nvoice 1\nwait 900\nstate\n"),
                    ("outside the bands", typ("446006") + "tap MENU\nwait 1000\nvoice 1\nwait 900\nstate\n"), ("keys locked", "long F\nwait 1000\nvoice 1\nwait 900\nstate\n")):
        L = run(VOX + s); assert last(L)["pa"] == 0 and not any(l.startswith("PA") for l in L), name
    s = states(run(VOX + "wait 1000\nvoice 1\nwait 125000\nstate\nwait 3000\nstate\n")); assert [x["pa"] for x in s] == ["0", "0"]    # stuck open: the time limit ends it for good
def test_ptt_takes_over_from_vox():
    s = states(run(VOX + "wait 1000\nvoice 1\nwait 300\nptt 1\nvoice 0\nwait 1500\nstate\nptt 0\nwait 100\nstate\n")); assert [x["rs"] for x in s] == ["2", "0"]
def test_vox_with_dual_watch():
    assert last(run(VOX + "long 2\nwait 5000\nvoice 1\nwait 400\nstate\n"))["rs"] == 2
def test_beep_volume_is_heard_kept_and_defaults_for_older_settings():
    out = os.path.join(TMP, "vol.bin"); go = typ("233") + "tap DOWN\ntap DOWN\ntap MENU\n"
    L = run(go + "tap DOWN\ntap DOWN\ntap MENU\n" + "tap EXIT\n" * 6 + "wait 3000\nsave %s\n" % sim.wslpath(out)); g = [int(l.split()[3]) for l in L if l.startswith("TONE")]
    b = bytearray(open(out, "rb").read()); assert g == [56, 110] and b[0x1C22] == 5, (g, b[0x1C22])
    b[0x1C22:0x1C28] = bytes(6); old = os.path.join(TMP, "old.bin"); open(old, "wb").write(b)
    assert [int(l.split()[3]) for l in run(go + "tap UP\n", old) if l.startswith("TONE")] == [14]
def test_every_setting_opens_and_every_choice_can_be_reached():
    s = "tap MENU\ntap *\ntap *\n"
    for i in range(33): s += "tap MENU\n" + ("tap UP\n" if i % 2 else "tap DOWN\n" * 3) + "shot set%d\ntap EXIT\ntap DOWN\n" % i
    L = run(s + "state\n"); assert last(L)["scr"] == 1 and last(L)["writes"] == 0
    del SHOTS[-33:]; sim.sheet([l for l in L if l.startswith("SHOT")], os.path.join(ROOT, "build", "settings.png"), 6, 2)

# --- transmitting ----------------------------------------------------------------------------
def test_ptt_transmits_only_inside_the_band_plan():
    L = run("ptt 1\nwait 1500\nshot tx\nstate\nptt 0\nwait 600\nstate\n"); s = states(L)
    assert s[0]["rs"] == "2" and int(s[0]["pa"]) > 0 and s[1]["rs"] == "0" and s[1]["pa"] == "0"
    for q in ("446006", "162400", "1181", "1465", "460", "2225"):
        L = run(typ(q) + "tap MENU\nptt 1\nwait 500\nshot tx_%s\nstate\nptt 0\n" % q); assert last(L)["rs"] != 2 and not any(l.startswith("PA") for l in L), q
def test_time_limit_ends_transmission():
    s = states(run("ptt 1\nwait 125000\nstate\nptt 0\nwait 100\nstate\n")); assert s[0]["rs"] != "2" and s[0]["pa"] == "0"
def test_ptt_in_a_sweep_never_transmits():
    for app in ("long 5", "long 7", "long 4"):
        L = run(app + "\nwait 500\nptt 1\nwait 300\nstate\nptt 0\n"); assert last(L)["pa"] == 0 and last(L)["scr"] == 0

# --- messages -----------------------------------------------------------------------------------
def test_conversation_between_two_radios():
    A = run("long 9\ntap DOWN\ntap DOWN\ntap MENU\nwait 200\nshot msg_sent\n"); sent = fsk(A); assert len(sent) == 1 and len(sent[0]) == 104
    assert [int(l.split()[1]) < 50 for l in A if l.startswith("TURN")] == [True], "must be receiving before V1.0 answers"
    B = run("sig 145.5 -84\nfsk %s\nnosig\nwait 200\nshot msg_new\nlong 9\nwait 1500\nshot msg_received\nstate\n" % sent[0]); ack = fsk(B)
    assert len(ack) == 1, ack
    assert bytes.fromhex(ack[0])[2:9] == b"\x1b\x1b\x1bRCVD" and bytes.fromhex(ack[0])[10] in range(80, 90), ack
    C = run("long 9\ntap DOWN\ntap DOWN\ntap MENU\nwait 500\nfsk %s\nwait 200\nshot msg_receipt\nsave %s\n" % (ack[0], sim.wslpath(os.path.join(TMP, "c.bin"))))
    b = open(os.path.join(TMP, "c.bin"), "rb").read(); assert b[0x1C60:0x1C66] == b"CT1AAA" and b[0x1C68:0x1C71] == b"ON MY WAY" and b[0x1C86] & 2
def test_v1_messenger_interoperates():
    L = run("fsk %s\nwait 1500\nstate\n" % frame(b"HI FROM V1", b"LX9OLD", v=False).hex()); f = bytes.fromhex(fsk(L)[0])
    assert last(L)["unread"] == 1 and f[:9] == b"MS\x1b\x1b\x1bRCVD" and f[31] == 0 and f[32:38] == b"CT1AAA"
def test_whole_frame_arrives_while_the_radio_is_busy():
    f = frame(b"TWENTY NINE CHARACTERS LONG !", b"CT9XYZ/3", v=False).hex()
    for where in ("", "long 9\n", "tap MENU\n", "uart %s\nuart %s\n" % (HELLO, pkt(0x0A03, b"")), "wait 14000\nsig 145.5 -80\nwait 700\n"):
        out = os.path.join(TMP, "whole.bin"); L = run(where + "fsk %s\nwait 3000\nstate\nsave %s\n" % (f, sim.wslpath(out)))
        b = open(out, "rb").read(); assert b[0x1C60:0x1C68] == b"CT9XYZ/3" and b[0x1C68:0x1C85] == b"TWENTY NINE CHARACTERS LONG !", (where[:9], b[0x1C60:0x1C88])
def test_messages_with_dual_watch_and_power_save():
    # V1.0 keys up about 200 ms before the sync word, this firmware 800 ms
    for name, setup, mhz, lead in (("plain", "", "145.5", 200), ("power save", "", "145.5", 200), ("dual watch, this VFO", "long 2\n", "145.5", 200),
                                   ("dual watch, other VFO", "long 2\n", "433.5", 200), ("other VFO, long lead", "long 2\n", "433.5", 800)):
        got = good = 0
        for i in range(16):
            L = run(setup + "wait %d\nair %s %d %s\nwait 2500\nstate\n" % ((3000 if name == "plain" else 12500) + i * 23, mhz, lead, frame(b"HELLO", b"OLD", v=lead > 500).hex()))
            got += last(L)["unread"]; good += [l.split("@")[1] for l in L if l.startswith("FSK")] == [str(round(float(mhz) * 1e5))]
        print("     %-22s %d of 16 received, %d answered where they came from" % (name, got, good))
        FAILS.append(name) if got < 16 or good < 16 else None
    assert not FAILS, FAILS
def test_receipt_is_heard_with_dual_watch_on():
    L = run("long 2\nwait 4000\nlong 9\ntap DOWN\ntap MENU\nwait 120\nair 145.5 200 %s\nwait 500\nsave %s\n" % (frame(b"\x1b\x1b\x1bRCVD", b"OLD", v=False).hex(), sim.wslpath(os.path.join(TMP, "r.bin"))))
    assert open(os.path.join(TMP, "r.bin"), "rb").read()[0x1C86] & 2
def test_corrupt_and_repeated_frames():
    f = bytearray(frame(b"test", b"X1")); f[4] ^= 1
    assert last(run("fsk %s\nwait 1500\nstate\n" % f.hex()))["unread"] == 0
    g = frame(b"test", b"X1").hex(); L = run("fsk %s\nwait 3000\nfsk %s\nwait 3000\nstate\n" % (g, g)); assert last(L)["unread"] == 1 and len(fsk(L)) == 2
def test_ping_is_answered_quietly():
    L = run("fsk %s\nwait 1500\nstate\n" % frame(b"\x1b\x1b\x1bPING", b"X1").hex()); assert last(L)["unread"] == 0 and len(fsk(L)) == 1
def test_no_automatic_answer_outside_the_band_plan():
    L = run(typ("446006") + "tap MENU\nfsk %s\nwait 3000\nstate\n" % frame(b"hi", b"X1").hex()); assert last(L)["unread"] == 1 and not fsk(L)

# --- PC link --------------------------------------------------------------------------------------
HELLO = pkt(0x0514, b"\x01\0\0\0")
def test_link_hello_read_write_and_calibration_guard():
    L = run("uart %s\nuart %s\n" % (HELLO, pkt(0x051B, struct.pack("<HBBI", 0xF50, 16, 0, 1)))); r = replies(L)
    assert r[0][4:11] == b"UVKx-FW" and r[1][8:15] == b"CHARLIE"
    w = lambda a: pkt(0x051D, struct.pack("<HBBI", a, 8, 1, 1) + b"ABCDEFGH")
    out = sim.wslpath(os.path.join(TMP, "w.bin"))
    r = replies(run("uart %s\nuart %s\nuart %s\nsave %s\n" % (HELLO, w(0xF50), w(0x1E00), out))); b = open(os.path.join(TMP, "w.bin"), "rb").read()
    assert len(r) == 2 and b[0xF50:0xF58] == b"ABCDEFGH" and b[0x1E00:] == EE[0x1E00:]
    run("uart %s\nuart %s\nuart %s\nsave %s\n" % (HELLO, pkt(0x0B10, struct.pack("<I", 0x4C414321)), w(0x1E00), out)); assert open(os.path.join(TMP, "w.bin"), "rb").read()[0x1E00:0x1E08] == b"ABCDEFGH"
def test_link_remote_keys_even_when_press_and_release_arrive_together():
    k = lambda key, f: pkt(0x0B01, bytes([key, f]))
    assert last(run("uart %s\nuart %s%s\nwait 100\nstate\n" % (HELLO, k(11, 1), k(11, 0))))["ch"] == 1
def test_link_survives_garbage():
    rnd = random.Random(3); s = "".join("uart %s\n" % bytes(rnd.choice([0xAB, 0xCD, 0xDC, 0xBA, 0, 4, 255, rnd.randrange(256)]) for _ in range(200)).hex() for _ in range(40))
    assert replies(run(s + "wait 100\nuart %s\n" % HELLO + "uart %s\n" % HELLO))

def test_link_upload_reloads_only_when_finished():
    w = pkt(0x051D, struct.pack("<HBBI", 0xF50, 8, 1, 1) + b"NEW NAME")
    s = states(run("uart %s\nuart %s\nptt 1\nwait 100\nstate\nptt 0\nwait 3500\nptt 1\nwait 200\nstate\nshot after_pc\nptt 0\n" % (HELLO, w)))
    assert s[0]["pa"] == "0" and s[1]["pa"] != "0", s

# --- robustness -------------------------------------------------------------------------------------
def test_save_and_rename_channel():
    L = run(typ("14525") + "tap MENU\ntap MENU\n" + "tap DOWN\n"*8 + "shot find_actions\ntap MENU\n" + "tap 2\nwait 1000\ntap 3\nshot save\ntap MENU\nwait 3000\nstate\n")
    s = last(L); assert s["ch"] == 5 and s["rx"] == 14525000, s
def test_selection_bar_holds_the_whole_text():
    s = "tap MENU\n" + "".join("shot m%d\ntap DOWN\n" % i for i in range(45))
    for l in (l for l in sim.run(s, EEF) if l.startswith("SHOT")):
        fb = bytes.fromhex(l.split()[2]); px = lambda x, y: fb[y // 8 * 128 + x] >> (y & 7) & 1
        bars = [y for y in range(9, 64) if px(0, y) and px(1, y)]; assert len(bars) == 11 and bars[-1] - bars[0] == 10, (l[:9], bars)
        assert not any(px(x, bars[0]) == 0 or px(x, bars[-1]) == 0 for x in range(122)), l[:9]                   # a margin above and below
def test_cursor_stays_in_the_middle_of_long_lists():
    def rows(script, n, x=0):
        out = []
        for l in sim.run(script, EEF):
            if l.startswith("SHOT"):
                fb = bytes.fromhex(l.split()[2]); ys = [y for y in range(9, 64) if fb[y // 8 * 128 + x] >> (y & 7) & 1 and fb[y // 8 * 128 + x + 1] >> (y & 7) & 1]
                out.append((ys[0] - 9) // 11)
        return out
    n = 8 + 6 + 33                                                          # apps, actions, settings
    down = rows("tap MENU\n" + "shot a\ntap DOWN\n" * n, n); assert down == [0, 1] + [2] * (n - 4) + [3, 4], down
    up = rows("tap MENU\ntap UP\n" + "shot a\ntap UP\n" * n, n); assert up == down[::-1], up
    assert rows("tap MENU\ntap *\nshot a\ntap DOWN\nshot b\ntap DOWN\nshot c\ntap DOWN\nshot d\ntap UP\nshot e\n", 5) == [0, 1, 2, 2, 2]      # a tab opens at its first entry
def test_menu_opens_where_it_was_left():
    img = lambda s: [l.split()[2] for l in run(s) if l.startswith("SHOT")]
    go = "tap MENU\n" + "tap DOWN\n" * 9 + "wait 1000\nshot a\n"
    a = img(go + "tap EXIT\nwait 500\ntap MENU\nwait 1000\nshot b\n"); assert a[0] == a[1]                      # after leaving
    a = img(go + "tap 7\ntap 7\ntap EXIT\ntap EXIT\nwait 1000\nshot b\n"); assert a[0] == a[1]                 # after a search in between
    n = "tap MENU\n" + "tap DOWN\n" * 13 + "wait 1000\n"
    a = img(n + "shot a\ntap MENU\ntap EXIT\ntap EXIT\ntap MENU\nwait 1000\nshot b\n"); assert a[0] == a[1]       # after opening a setting
def test_deleting_a_channel_takes_two_presses():
    go = "tap MENU\n" + "tap DOWN\n" * 10 + "tap MENU\n"
    L = run(go + "shot ask\nwait 4000\ntap MENU\nwait 100\nstate\n"); assert last(L)["ch"] == 0 and last(L)["foreign"] == 0          # too slow: asks again
    L = run(go + "tap EXIT\ntap MENU\ntap EXIT\nwait 3000\nstate\n"); assert last(L)["ch"] == 0 and last(L)["foreign"] == 0
    assert last(run(go + "tap MENU\nwait 100\nstate\n"))["ch"] == 255
def test_other_tone_does_not_hold_dual_watch():
    go = "tap EXIT\n" + typ("2") + "tap MENU\nwait 200\ntap EXIT\nlong 2\nwait 3000\n"       # REPEATER needs 88.5 Hz
    s = states(run(go + "sig 145.6 -70\nwait 4000\nstate\nsig 145.5 -70\n" + "wait 10\nstate\n" * 80))
    assert s[0]["spk"] == "0"; t = next(i for i, x in enumerate(s) if x["spk"] == "1"); assert t < 70 and s[t]["reg"] == "14550000", t
    s = states(run(go + "sig 145.6 -70\nwait 4000\nnosig\nsig 145.6 -70 885\nwait 700\nstate\n")); assert s[0]["spk"] == "1" and s[0]["reg"] == "14560000"
def test_other_tone_does_not_stop_power_save():
    go = "tap UP\nsig 145.6 -70\nwait 14000\nstate\nwait 20000\nstate\n"
    s = states(run(go + "nosig\nsig 145.6 -70 885\nwait 700\nstate\n")); assert int(s[1]["sleeps"]) - int(s[0]["sleeps"]) > 20 and s[2]["spk"] == "1", s
def test_radar_uses_the_filter_of_each_band():
    e = bytearray(EE)
    for i in (0, 1, 4): e[i*16:i*16+16] = b"\xff" * 16; e[0xD60+i] = 0xff
    p = os.path.join(TMP, "uhf.bin"); open(p, "wb").write(e)
    for f in ("145500", "433500"): assert last(run(typ(f) + "tap MENU\nwait 300\ntap *\nwait 3000\nstate\n", p))["badpath"] == 0
def test_fm_plays_on_with_dual_watch_and_yields_to_a_call():
    s = states(run("long 2\nwait 3000\nlong 0\nwait 500\ntap EXIT\nwait 100\nstate\nwait 5000\nstate\nsig 145.5 -80\nwait 500\nstate\nnosig\nwait 5000\nstate\n"))
    assert s[0]["fm"] != "0" and s[1]["spk"] == "1" and s[1]["cuts"] == s[0]["cuts"] and s[2]["rs"] == "1" and s[3]["spk"] == "1", s
def test_forgotten_mirror_does_not_stop_power_save():
    s = states(run("uart %s\nuart %s\nwait 50000\nstate\nwait 30000\nstate\n" % (HELLO, pkt(0x0A03, b"")))); assert s[0]["sleeps"] == "0" and int(s[1]["sleeps"]) > 50, s
def test_saving_a_frequency_never_replaces_a_channel():
    out = os.path.join(TMP, "sv.bin"); go = typ("145600") + "tap MENU\nwait 200\n"
    L = run(go + typ("7283") + "tap DOWN\ntap MENU\nshot save_as\ntap MENU\nwait 3000\nstate\nsave %s\n" % sim.wslpath(out)); b = open(out, "rb").read()
    assert last(L)["ch"] == 5 and b[16:32] == EE[16:32] and b[0xF60:0xF70] == EE[0xF60:0xF70] and struct.unpack_from("<I", b, 80)[0] == 14560000
    L = run(go + typ("7362") + "tap MENU\ntap MENU\nwait 3000\nstate\n"); assert last(L)["foreign"] == 0 and last(L)["ch"] == 255
def test_low_battery_is_announced_but_not_after_transmitting():
    on = typ("25378") + "tap DOWN\ntap MENU\ntap DOWN\ntap MENU\n" + "tap EXIT\n" * 6
    run0 = lambda s: run(on + s); tones = lambda L: len([l for l in L if l.startswith("TONE")])
    assert tones(run0("wait 20000\n")) == 0
    L = run0("bat 1700\nwait 20000\nshot battery_low\nwait 100000\n"); assert tones(L) == 2, tones(L)
    assert tones(run0("bat 1700\nwait 700000\n")) == 6
    assert tones(run0("ptt 1\nbat 1650\nwait 20000\nbat 1990\nptt 0\nwait 20000\n")) == 0
def test_time_limit_counts_down():
    img = lambda L: [l.split()[2] for l in L if l.startswith("SHOT")]
    L = run("ptt 1\nwait 105000\nshot early\nwait 8000\nstate\nshot limit_near\nwait 1000\nshot limit_next\nwait 10000\nstate\nshot limit_over\n"); s = states(L)
    assert s[0]["rs"] != s[1]["rs"] and s[1]["pa"] == "0" and len(set(img(L))) == 4
def test_ping_collects_every_answer():
    answer = lambda who, sq: frame(b"\x1b\x1b\x1bRCVD" + bytes([sq, 90]), who, seq=sq).hex()
    out = os.path.join(TMP, "pg.bin"); go = "long 9\nlong MENU\nwait 300\n"; sq = bytes.fromhex(fsk(run(go))[0])[49]
    run(go + "".join("fsk %s\nwait 900\n" % answer(w, sq) for w in (b"ONE", b"TWO", b"ONE", b"THREE")) + "wait 9000\nshot ping_all\nsave %s\n" % sim.wslpath(out))
    b = open(out, "rb").read(); assert [b[0x1C60+i*40:0x1C68+i*40].rstrip(b"\0") for i in range(3)] == [b"THREE", b"TWO", b"ONE"], b[0x1C60:0x1D00]
def test_ping_answers_spread_out_and_wait_for_each_other():
    ping = frame(b"\x1b\x1b\x1bPING", b"X1").hex(); when = set()
    for i in range(12):
        L = run("wait %d\nfsk %s\n" % (3000 + 130 * i, ping) + "wait 50\nstate\n" * 60); k = [j for j, l in enumerate(L) if l.startswith("FSK")]; assert len(k) == 1
        when.add(sum(l.startswith("STATE") for l in L[:k[0]]))
    assert len(when) >= 5, when
    L = run("fsk %s\nsig 145.5 -70\nwait 3000\nstate\nnosig\nwait 3500\nstate\n" % ping); a = [j for j, l in enumerate(L) if l.startswith(("STATE", "FSK"))]
    assert [L[j][:3] for j in a] == ["STA", "FSK", "STA"], [L[j][:3] for j in a]
ALERT = typ("25378") + "tap DOWN\ntap MENU\ntap DOWN\ntap MENU\n" + "tap EXIT\n" * 6
B_TONE = "tap EXIT\n" + typ("2") + "tap MENU\nwait 200\ntap EXIT\nlong 2\nwait 3000\n"          # B on 145.600 with a tone, A selected
def test_sweeps_keep_running():
    for go in ("tap *\n", "long *\n", "long 4\n"): s = last(run(go + "wait 20000\nstate\nsig 145.5 -60\nwait 9000\nstate\n")); assert s["scr"] in (2, 3, 6), s
def test_receipt_goes_back_where_the_message_came_from_even_with_the_alert_sound():
    L = run(ALERT + B_TONE + "air 145.6 800 %s\nwait 3000\n" % frame(b"HI", b"X1").hex()); assert any(l.startswith("TONE") for l in L)
    assert [l.split("@")[1] for l in L if l.startswith("FSK")] == ["14560000"]
def test_no_late_or_misplaced_answers():
    ping = frame(b"\x1b\x1b\x1bPING", b"X1").hex(); msg = frame(b"HI", b"X1").hex()
    for f in (ping, msg): assert fsk(run("fsk %s\ntap *\nwait 30000\ntap EXIT\nwait 5000\n" % f)) == []
    assert fsk(run("fsk %s\ntap UP\nwait 12000\n" % ping)) == []
def test_ping_on_the_other_vfo_waits_for_that_vfo():
    ping = frame(b"\x1b\x1b\x1bPING", b"X1").hex()
    go = B_TONE + "air 145.6 800 %s\n" % ping; L = run(go + "sig 145.6 -70\nwait 3500\nstate\nnosig\nwait 3500\nstate\n")
    assert [l[:3] for l in L if l.startswith(("STATE", "FSK"))] == ["STA", "FSK", "STA"] and [l.split("@")[1] for l in L if l.startswith("FSK")] == ["14560000"]
    s = states(run(go + "wait 6000\nstate\nsig 145.5 -70\nwait 300\nstate\n")); assert s[1]["spk"] == "1", s
def test_an_answer_that_is_not_sent_does_not_leave_the_receiver_behind():
    ping = frame(b"\x1b\x1b\x1bPING", b"X1").hex()
    s = last(run(typ("160000") + "tap MENU\nwait 500\nfsk %s\ntap EXIT\nwait 10000\nsig 433.5 -60\nwait 800\nstate\n" % ping)); assert s["cur"] == 1 and s["reg"] == 43350000 and s["spk"] == 1, s
    s = last(run(B_TONE + "air 145.6 800 %s\nsig 145.6 -70\nwait 1000\nlong 2\nwait 9000\nsig 145.5 -60\nwait 800\nstate\n" % ping)); assert s["cur"] == 0 and s["reg"] == 14550000 and s["spk"] == 1, s
def test_keys_are_released_when_the_pc_goes_away():
    k = lambda key: "uart %s\nuart %s\n" % (HELLO, pkt(0x0B01, bytes([key, 1])))
    s = states(run(k(16) + "wait 1000\nstate\nwait 6000\nstate\nptt 1\nwait 200\nstate\nptt 0\n")); assert [x["rs"] for x in s] == ["2", "0", "2"], s
    s = states(run(k(11) + "wait 7000\nstate\nwait 3000\nstate\ntap UP\nwait 100\nstate\n")); assert s[0]["reg"] == s[1]["reg"] != s[2]["reg"], s
def test_message_on_the_other_vfo_does_not_open_this_one():
    L = run("long 2\nwait 3000\nair 433.5 800 %s\nwait 100\nstate\nwait 3000\nstate\n" % frame(b"HI", b"X1").hex()); assert last(L)["unread"] == 1 and states(L)[0]["spk"] == "0" and last(L)["diary"] <= 1, states(L)
def test_pc_restore_wins_over_unsaved_settings():
    out = os.path.join(TMP, "rs.bin"); w = pkt(0x051D, struct.pack("<HBBI", 0x1C00, 8, 0, 1) + b"\xff" * 8)
    run("uart %s\ntap UP\nuart %s\nwait 800\nsave %s\n" % (HELLO, w, sim.wslpath(out))); assert open(out, "rb").read()[0x1C00:0x1C08] == b"\xff" * 8
    L = run("uart %s\ntap UP\nuart %s\nwait 2500\nsave %s\n" % (HELLO, w, sim.wslpath(out))); assert open(out, "rb").read()[0x1C00:0x1C08] == b"\xff" * 8
def test_random_keys_never_break_anything():
    keys = [str(i) for i in range(10)] + ["MENU", "UP", "DOWN", "EXIT", "*", "F", "SIDE1", "SIDE2"]
    for seed in range(6):
        r = random.Random(seed); s = "sig 145.5 -80\nsig 446.00625 -60\n"
        for i in range(1500):
            s += "%s %s\n" % ("long" if r.random() < .15 else "tap", r.choice(keys))
            if r.random() < .04: s += "ptt 1\nwait %d\nptt 0\n" % r.randrange(50, 600)
            if r.random() < .03: s += "nosig\n" if r.random() < .5 else "sig %.3f -70\n" % r.uniform(144, 146) if s.count("\nsig") < 12 else ""
        out = os.path.join(TMP, "f%d.bin" % seed); L = run(s + "ptt 0\nwait 4000\nstate\nsave %s\n" % sim.wslpath(out))
        assert last(L)["illegal"] == 0 and last(L)["pa"] == 0; b = open(out, "rb").read(); assert b[0x1D00:] == EE[0x1D00:] and b[0xE00:0xF50] == EE[0xE00:0xF50]

if __name__ == "__main__":
    sim.build(); bad = 0; want = sys.argv[1:]
    for n, f in list(globals().items()):
        if n.startswith("test_") and (not want or any(w in n for w in want)):
            try: f(); print("ok  ", n[5:].replace("_", " "))
            except (Exception, SystemExit) as e: bad += 1; print("FAIL", n[5:].replace("_", " "), "|", type(e).__name__, str(e)[:300])
    sim.sheet(SHOTS, os.path.join(ROOT, "build", "tests.png")); print("failed:", bad); sys.exit(bad != 0)
