// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "options.h"
#include "dcs.h"
#include "hal.h"
#include "radio.h"
#include "roger.h"
#include "store.h"
#include "util.h"

#define V (vfo[cfg.cur])

static const char *const on_off[] = {"off", "on"};
static const char *const mods[] = {"FM", "AM", "USB"};
static const char *const bws[] = {"25", "12.5"};
static const char *const pwrs[] = {"", "20mW", "125mW", "250mW", "500mW", "1W", "2W", "5W"};
static const char *const dirs[] = {"none", "+ up", "- down"};
static const char *const lights[] = {"off", "5 s", "10 s", "20 s", "1 min", "always"};
static const char *const saves[] = {"off", "normal", "max"};
static const char *const plans[] = {"RX only", "HAM", "HAM+PMR", "PMR"};
static const char *const homes[] = {"Focus", "A / B"};
static const char *const voxes[] = {"off", "1", "2", "3", "4", "5"};
static const char *const holds[] = {"0.5", "1", "2"};
static const char *const lists[] = {"all", "1", "2", "3"};

// Plain byte settings; anything unusual is handled in the functions below.
static const struct { const char *name; uint8_t *p; uint8_t lo, hi; const char *const *txt; const char *unit, *help; } opts[O_N] = {
    [O_STEP]   = {"Step", 0, 0, 23, 0, "kHz", "Tuning step in frequency mode"},
    [O_MOD]    = {"Mode", &vfo[0].mod, 0, 2, mods, 0, "How to demodulate"},
    [O_BW]     = {"Bandwidth", &vfo[0].bw, 0, 1, bws, "kHz", "12.5 narrow, 25 wide"},
    [O_PWR]    = {"TX power", &vfo[0].pwr, 1, 7, pwrs, 0, "More power, less battery"},
    [O_RXT]    = {"RX tone", 0, 0, 0, 0, "Hz", "Only hear stations with this tone"},
    [O_TXT]    = {"TX tone", 0, 0, 0, 0, "Hz", "Tone sent, opens repeaters"},
    [O_DIR]    = {"Offset", &vfo[0].dir, 0, 2, dirs, 0, "Transmit above or below receive"},
    [O_OFS]    = {"Offset size", 0, 0, 0, 0, "MHz", "Type any value, e.g. 7*6"},
    [O_REV]    = {"Reverse", &vfo[0].rev, 0, 1, on_off, 0, "Swap receive and transmit"},
    [O_BUSY]   = {"Busy lockout", &vfo[0].busy, 0, 1, on_off, 0, "No transmit while in use"},
    [O_L1]     = {"In list 1", 0, 0, 1, on_off, 0, "Radar key 1 scans this list"},
    [O_L2]     = {"In list 2", 0, 0, 1, on_off, 0, "Radar key 2 scans this list"},
    [O_L3]     = {"In list 3", 0, 0, 1, on_off, 0, "Radar key 3 scans this list"},
    [O_SQL]    = {"Squelch", &cfg.squelch, 0, 9, 0, 0, "0 open, 9 strong signals only"},
    [O_DUAL]   = {"Dual watch", &cfg.dual, 0, 1, on_off, 0, "Listen to A and B in turns"},
    [O_REPLY]  = {"Dual reply", &ext.reply, 0, 1, on_off, 0, "PTT answers the VFO just heard"},
    [O_LIGHT]  = {"Backlight", &cfg.light, 0, 5, lights, 0, "How long the display stays lit"},
    [O_BRIGHT] = {"Brightness", &cfg.bright, 1, 10, 0, 0, "Backlight level"},
    [O_SAVE]   = {"Power save", &cfg.save, 0, 2, saves, 0, "Sleep between short listens"},
    [O_TOT]    = {"TX limit", &cfg.tot, 1, 5, 0, "min", "Stops a stuck transmission"},
    [O_TXPLAN] = {"TX bands", &cfg.txplan, 0, 3, plans, 0, "Where transmitting is allowed"},
    [O_MIC]    = {"Mic gain", &cfg.mic, 0, 4, 0, 0, "Raise if you sound quiet"},
    [O_VOX]    = {"VOX", &ext.vox, 0, 5, voxes, 0, "Talk to transmit. 5 hears whispers"},
    [O_VOXT]   = {"VOX hold", &ext.vox_hold, 0, 2, holds, "s", "Keeps sending between words"},
    [O_BVOL]   = {"Beep volume", &ext.beep_vol, 1, 5, 0, 0, "Keys, alerts and previews"},
    [O_ROGER]  = {"Roger beep", &cfg.roger, 0, ROGER_N - 1, roger_names, 0, "Sent when you release PTT"},
    [O_BEEP]   = {"Alert sound", &cfg.beep, 0, 1, on_off, 0, "Sound for new messages"},
    [O_KEYS]   = {"Key beep", 0, 0, 1, on_off, 0, "Higher when a hold counts"},
    [O_ACK]    = {"Msg receipts", &cfg.ack, 0, 1, on_off, 0, "Tell senders you got it"},
    [O_RESUME] = {"Radar resume", &cfg.resume, 1, 10, 0, "s", "Wait after a call ends"},
    [O_LIST]   = {"Radar list", &cfg.list, 0, 3, lists, 0, "Channels the radar covers"},
    [O_HOME]   = {"Main screen", &cfg.home, 0, 1, homes, 0, "Layout of the main screen"},
    [O_LOCK]   = {"Key lock", &cfg.lock, 0, 1, on_off, 0, "Hold F to unlock"},
};

const char *opt_name(uint8_t o) { return opts[o].name; }

static uint8_t *ptr(uint8_t o) { return o < O_SQL && opts[o].p ? opts[o].p + cfg.cur * sizeof(vfo_t) : opts[o].p; }

// Tones form one line: off, 50 CTCSS, 104 DCS normal, 104 DCS inverted.
static int tone_get(uint8_t t, uint8_t c)
{
    return t == CODE_TYPE_OFF ? 0 : t == CODE_TYPE_CONTINUOUS_TONE ? 1 + c : t == CODE_TYPE_DIGITAL ? 51 + c : 155 + c;
}
static void tone_set(uint8_t *t, uint8_t *c, int v)
{
    if (!v) { *t = CODE_TYPE_OFF; *c = 0; }
    else if (v < 51) { *t = CODE_TYPE_CONTINUOUS_TONE; *c = v - 1; }
    else if (v < 155) { *t = CODE_TYPE_DIGITAL; *c = v - 51; }
    else { *t = CODE_TYPE_REVERSE_DIGITAL; *c = v - 155; }
}

const char *opt_unit(uint8_t o) { return opts[o].unit ? opts[o].unit : ""; }
const char *opt_help(uint8_t o) { return opts[o].help; }

static const uint32_t offsets[] = {0, 60000, 160000, 460000, 500000, 760000, 940000};

int opt_count(uint8_t o)
{
    switch (o) {
        case O_RXT: case O_TXT: return 1 + CTCSS_COUNT + 2 * DCS_COUNT;
        case O_OFS: return N_OF(offsets);
        default: return opts[o].hi - opts[o].lo + 1;
    }
}

int opt_index(uint8_t o)
{
    switch (o) {
        case O_STEP: for (int i = 0; i < 24; i++) if (step_order[i] == V.step) return i; return 0;
        case O_RXT: return tone_get(V.rx_type, V.rx_code);
        case O_TXT: return tone_get(V.tx_type, V.tx_code);
        case O_OFS: for (unsigned i = 0; i < N_OF(offsets); i++) if (offsets[i] == V.offset) return i; return -1;
        case O_L1: case O_L2: case O_L3: return V.lists >> (o - O_L1) & 1;
        case O_BEEP: return cfg.beep & 1;
        case O_KEYS: return cfg.beep >> 1 & 1;
        default: return *ptr(o) - opts[o].lo;
    }
}

void opt_set(uint8_t o, int i)
{
    switch (o) {
        case O_STEP: V.step = step_order[i]; break;
        case O_RXT: tone_set(&V.rx_type, &V.rx_code, i); break;
        case O_TXT: tone_set(&V.tx_type, &V.tx_code, i); break;
        case O_OFS: V.offset = offsets[i]; break;
        case O_BEEP: cfg.beep = (cfg.beep & ~1) | i; break;
        case O_KEYS: cfg.beep = (cfg.beep & ~2) | i << 1; break;
        case O_L1: case O_L2: case O_L3:
            V.lists = (V.lists & ~(1 << (o - O_L1))) | i << (o - O_L1);
            if (V.ch != CH_NONE) ch_set_lists(V.ch, V.lists);
            break;
        default: *ptr(o) = opts[o].lo + i;
    }
    if (o == O_SQL) radio_squelch_reload();
    if (o < O_SQL || o == O_SQL || o == O_DUAL || o == O_MIC || o == O_VOX) radio_retune();
    if (o == O_BRIGHT) hal_backlight(cfg.bright);
    store_dirty();
}

// Label of one choice, without its unit.
void opt_label(uint8_t o, int i, char *p)
{
    switch (o) {
        case O_STEP: {
            const uint32_t s = step_table[step_order[i]];
            p = s_int(p, s / 100);
            if (s % 100) { *p++ = '.'; p = s_pad(p, s % 100, 2); if (p[-1] == '0') *--p = 0; }
            break;
        }
        case O_RXT: case O_TXT: {
            uint8_t t, c;
            tone_set(&t, &c, i);
            if (!t) s_str(p, "none");
            else if (t == CODE_TYPE_CONTINUOUS_TONE) { p = s_int(p, CTCSS_Options[c] / 10); *p++ = '.'; s_pad(p, CTCSS_Options[c] % 10, 1); }
            else {
                const uint16_t d = DCS_Options[c];
                *p++ = '0' + (d >> 6 & 7); *p++ = '0' + (d >> 3 & 7); *p++ = '0' + (d & 7);
                *p++ = t == CODE_TYPE_DIGITAL ? 'N' : 'I'; *p = 0;
            }
            break;
        }
        case O_OFS: s_freq(p, offsets[i], 3); break;
        default: if (opts[o].txt) s_str(p, opts[o].txt[opts[o].lo + i]); else s_int(p, opts[o].lo + i);
    }
}

void opt_text(uint8_t o, char *p)
{
    const int i = opt_index(o);
    if (o == O_OFS) s_freq(p, V.offset, 3); else opt_label(o, i, p);
    if ((o == O_RXT || o == O_TXT) && (!i || i > CTCSS_COUNT)) return;     // no unit for "none" and DCS
    if (opts[o].unit) s_str(s_str(p + strlen(p), " "), opts[o].unit);
}
