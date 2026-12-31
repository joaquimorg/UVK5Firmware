// Copyright (c) 2026 joaquim.org
// Portions Copyright (c) 2023 Dual Tachyon and the UV-K5 open firmware contributors, see NOTICE
// SPDX-License-Identifier: Apache-2.0
// Radio core for the BK4819. Register recipes follow the open firmware lineage
// (DualTachyon, OneOfEleven, fagci, egzumer, F4HWN); the state machine is new.
#include "radio.h"
#include "battery.h"
#include "dcs.h"
#include "hal.h"
#include "link.h"
#include "msg.h"
#include "roger.h"
#include "util.h"

vfo_t    vfo[2];
uint8_t  rxv, radio_state;
static uint8_t txv;                     // VFO of the transmission in progress
bool     radio_monitor, radio_owned;
int16_t  radio_level = -130;
uint32_t radio_tx_since, radio_sleeps;

static uint16_t gpio_out;
static uint8_t  path;              // front end filter in use: 1 UHF, 2 VHF, 0 neither
static bool     wrong[2];          // the VFO is held by a carrier that is not for us (other tone)
static uint32_t busy_at;           // since when, 0 if not
static uint8_t  sql_tab[2][6];     // [vhf][open rssi, close rssi, open noise, close noise, close glitch, open glitch]
static uint8_t  af_vol = 58, af_dac = 14, mic_gain[5];
static uint32_t quiet_since, hop_at, sleep_at;
static bool     tail, heard;       // heard: stay on a VFO for a while after it was active
static uint8_t  am_idx;
static const uint8_t *lim = sql_tab[0];   // squelch limits for the tuned band
static uint8_t  strong;
static uint16_t vox_on[10], vox_off[10];
static uint32_t hold;

enum { G_RX = 0, G_PA = 1, G_UHF = 3, G_VHF = 4, G_RED = 5, G_GREEN = 6 };
enum { AF_MUTE = 0, AF_FM = 1, AF_BEEP = 3, AF_USB = 5, AF_AM = 7 };

static const uint32_t band_lo[7] = {1800000, 10800000, 13700000, 17400000, 35000000, 40000000, 47000000};
static const int8_t   band_corr[7] = {-15, -25, -20, -4, -7, -6, -1};
#define F_TOP 130000000u

uint8_t radio_band(uint32_t f) { int b = 6; while (b && f < band_lo[b]) b--; return b; }
bool radio_freq_ok(uint32_t f) { return (f >= 1800000 && f < 63000000) || (f >= 84000000 && f <= F_TOP); }
int16_t radio_dbm(uint32_t f) { return (int16_t)(bk_read(0x67) & 0x1FF) / 2 - 160 + band_corr[radio_band(f)]; }

uint32_t radio_rx_freq(const vfo_t *v)
{
    if (!v->rev || !v->dir) return v->rx;
    return v->dir == 1 ? v->rx + v->offset : v->rx - v->offset;
}
uint32_t radio_tx_freq(const vfo_t *v)
{
    if (v->rev || !v->dir) return v->rx;
    return v->dir == 1 ? v->rx + v->offset : v->rx - v->offset;
}

static bool is_pmr(uint32_t f) { return f >= 44600000 && f <= 44620000; }

bool radio_tx_allowed(uint32_t f)
{
    const bool ham = (f >= 14400000 && f < 14600000) || (f >= 43000000 && f < 44000000);
    switch (cfg.txplan) {
        case TXP_HAM:     return ham;
        case TXP_HAM_PMR: return ham || is_pmr(f);
        case TXP_PMR:     return is_pmr(f);
        default:          return false;
    }
}

// --- chip helpers -----------------------------------------------------------

static void bk_gpio(uint8_t pin, bool on)
{
    const uint16_t b = 0x40u >> pin;
    gpio_out = on ? gpio_out | b : gpio_out & ~b;
    bk_write(0x33, gpio_out);
}
static void bk_freq(uint32_t f) { bk_write(0x38, f); bk_write(0x39, f >> 16); }
static void bk_af(uint8_t af) { bk_write(0x47, 6u << 12 | af << 8 | 1u << 6); }
static uint8_t path_for(uint32_t f) { return f < 28000000 ? 2 : 1; }
static void bk_path(uint32_t f) { path = path_for(f); bk_gpio(G_VHF, path == 2); bk_gpio(G_UHF, path == 1); }
static void bk_pa(uint8_t bias, uint32_t f) { bk_write(0x36, bias << 8 | 1u << 7 | (f < 28000000 ? 0x08 : 0x22)); }
static void bk_rx_on(void) { bk_write(0x37, 0x1F0F); bk_write(0x30, 0); bk_write(0x30, 0xBFF1); }
static uint16_t tone_word(uint16_t hz) { return (hz * 1353245u + 65536u) >> 17; }

static void bk_agc(bool am)
{
    bk_write(0x7E, (bk_read(0x7E) & 0x0FFF) | (am ? 0xB000 : 0x3000));   // AM: fixed index 3, driven by am_agc()
    bk_write(0x13, 0x03FF);
    bk_write(0x12, 0x039C);
    bk_write(0x11, 0x0273);
    bk_write(0x10, 0x0231);
    bk_write(0x14, 0x0019);
    bk_write(0x49, 84u << 7 | 56);
    bk_write(0x7B, 0x8420);
    am_idx = 0;
}

// Coarse RF gain ladder for AM: the demodulator distorts above about -89 dBm,
// a finding by OneOfEleven. Gains are {REG_13 value, attenuation in dB}.
static const struct { uint16_t reg; uint8_t att; } am_gain[] = {
    {0x03FF, 0}, {0x03BF, 4}, {0x037F, 9}, {0x035F, 14}, {0x02FF, 19}, {0x01FF, 24}, {0x00FF, 28}, {0x00BF, 32},
    {0x007F, 37}, {0x005F, 42}, {0x003F, 47}, {0x001F, 52}, {0x001D, 58}, {0x000D, 64}, {0x0013, 70}, {0x0012, 76},
};
static void am_agc(void)
{
    static uint8_t hold;
    const int16_t d = (bk_read(0x67) & 0x1FF) / 2 - 160;     // at the demodulator
    uint8_t i = am_idx;
    if (hold) hold--;
    if (d > -89 && i + 1u < N_OF(am_gain)) { i += d > -79 && i + 2u < N_OF(am_gain) ? 2 : 1; hold = 30; }
    else if (d > -96) hold = 30;
    else if (!hold && i) i--;
    if (i != am_idx) { am_idx = i; bk_write(0x13, am_gain[i].reg); }
}

void radio_squelch_reload(void)
{
    for (int vhf = 0; vhf < 2; vhf++) {
        uint8_t *t = sql_tab[vhf];
        if (!cfg.squelch) { t[0] = t[1] = 0; t[2] = t[3] = 127; t[4] = t[5] = 255; continue; }
        for (int i = 0; i < 6; i++) hal_ee_read((vhf ? 0x1E60 : 0x1E00) + i * 16 + cfg.squelch, &t[i], 1);
        // A quarter more sensitive than the factory tables. Doubling them, as is common,
        // opens on plain noise: measured idle noise is 72-80 and glitch 28-71, while the
        // doubled VHF level 1 limits are 100 and 60.
        t[0] /= 2;
        t[2] = clampi(t[2] * 5 / 4, 0, 68);
        t[5] = t[5] * 5 / 4;
        if (t[1] >= t[0] && t[0] >= 2) t[1] = t[0] - 2;
        if (t[3] <= t[2]) t[3] = clampi(t[2] + 2, 0, 127);
        if (t[4] <= t[5]) t[4] = clampi(t[5] + 2, 0, 255);
    }
}

// The chip's own squelch output takes 90 to 155 ms to open after tuning, but its noise and
// glitch readings are settled within 10 ms (measured). They tell an empty channel at once.
enum { NOTHING, MAYBE, STRONG };
static uint8_t glance(void)
{
    const uint8_t noise = bk_read(0x65) & 0x7F;
    if (noise > lim[3]) return NOTHING;
    return noise <= lim[2] * 3 / 4 && (bk_read(0x63) & 0xFF) <= lim[5] ? STRONG : MAYBE;
}

// Squelch: a clear carrier opens after two glances 10 ms apart, anything weaker is left to the chip.
static bool carrier(uint16_t status, uint8_t seen)
{
    const uint32_t now = hal_ms();
    if (status & 2) { hold = 0; return true; }
    strong = seen == STRONG ? strong < 9 ? strong + 1 : 9 : 0;
    if (strong >= 2) hold = now + 150;                // bridges the gap until the chip agrees
    return hold && (int32_t)(hold - now) > 0;
}

static void rx_program(const vfo_t *v)
{
    strong = 0;
    hold = 0;
    busy_at = 0;
    const uint32_t f = radio_rx_freq(v);
    hal_speaker(false);
    bk_gpio(G_GREEN, false);
    bk_gpio(G_RED, false);
    bk_pa(0, 0);
    bk_gpio(G_PA, false);
    bk_write(0x43, v->bw ? 0x3648 : 0x3628);
    bk_write(0x3F, 0);
    bk_write(0x02, 0);
    bk_write(0x7D, 0xE940 | (mic_gain[cfg.mic] & 0x1F));
    bk_freq(f);
    const uint8_t *t = lim = sql_tab[radio_band(f) < 3];
    bk_write(0x70, 0);
    bk_write(0x4D, 0xA000 | t[4]);
    bk_write(0x4E, 1u << 14 | 3u << 11 | 2u << 9 | t[5]);     // open delay 3 of 7, was 5
    bk_write(0x4F, t[3] << 8 | t[2]);
    bk_write(0x78, t[0] << 8 | t[1]);
    bk_af(AF_MUTE);
    bk_rx_on();
    bk_path(f);
    bk_gpio(G_RX, true);
    bk_write(0x48, 11u << 12 | af_vol << 4 | af_dac);
    if (v->mod == MOD_FM && v->rx_type == CODE_TYPE_CONTINUOUS_TONE) {
        bk_write(0x51, 0x904A);
        bk_write(0x07, (CTCSS_Options[v->rx_code] * 206488u + 50000u) / 100000u);
    } else if (v->mod == MOD_FM && v->rx_type) {
        const uint32_t w = DCS_GetGolayCodeWord(v->rx_type, v->rx_code);
        bk_write(0x51, 0x8033);
        bk_write(0x07, 2775);
        bk_write(0x08, w & 0xFFF);
        bk_write(0x08, 0x8000 | (w >> 12 & 0xFFF));
    } else {
        bk_write(0x51, 0x904A);
        bk_write(0x07, (550 * 206488u + 50000u) / 100000u);
    }
    if (v->rx_type != CODE_TYPE_DIGITAL && v->rx_type != CODE_TYPE_REVERSE_DIGITAL)
        bk_write(0x07, 1u << 13 | 462);              // CTC2: 55 Hz squelch tail
    bk_write(0x31, bk_read(0x31) & ~0x000E);         // no scrambler, VOX or compander
    if (ext.vox) {                                   // voice detector, thresholds from the factory calibration
        const uint8_t i = (5 - ext.vox) * 2;
        bk_write(0x46, 0xA000 | (vox_on[i] & 0x7FF));
        bk_write(0x79, 0x1800 | (vox_off[i] & 0x7FF));
        bk_write(0x7A, 0x289A);
        bk_write(0x31, bk_read(0x31) | 4);
    }
    bk_write(0x24, 0);                               // no DTMF decoder
    bk_agc(v->mod == MOD_AM);
    bk_write(0x3D, v->mod == MOD_USB ? 0 : 0x2AAB);
    bk_write(0x73, (bk_read(0x73) & ~0x10) | (v->mod != MOD_FM ? 0x10 : 0));
    msg_modem_rx();
    bk_write(0x3F, 1u << 10 | 1u << 13 | 1u << 12 | 1u << 1);   // tail + FSK events
    tail = false;
}

static uint8_t direct_mod;             // modulation of the station a sweeping app listens to

static void audio(const vfo_t *v, bool on)
{
    static const uint8_t af[MOD_N] = {AF_FM, AF_AM, AF_USB};
    bk_gpio(G_GREEN, on);
    if (on) { hal_fm_mute(true); bk_af(af[v->mod]); hal_speaker(true); }
    else    { hal_speaker(false); bk_af(AF_MUTE); hal_fm_mute(radio_owned); }
}

void radio_init(void)
{
    uint8_t c[8];
    bk_write(0x00, 0x8000);
    bk_write(0x00, 0);
    bk_write(0x37, 0x1D0F);
    bk_write(0x36, 0x0022);
    bk_agc(false);
    bk_write(0x19, 0x1041);
    static const uint8_t coef[16] = {111, 107, 103, 98, 80, 71, 58, 44, 65, 55, 37, 23, 228, 203, 181, 159};
    for (int i = 0; i < 16; i++) bk_write(0x09, i << 12 | coef[i]);
    bk_write(0x1F, 0x5454);
    bk_write(0x3E, 0xA037);
    gpio_out = 0x9000;
    path = 0;
    bk_write(0x33, gpio_out);
    bk_write(0x3F, 0);
    hal_ee_read(0x1F80, c, 5);
    static const uint8_t mic_def[5] = {3, 8, 16, 24, 31};
    for (int i = 0; i < 5; i++) mic_gain[i] = c[i] < 32 ? c[i] : mic_def[i];
    hal_ee_read(0x1F88, c, 8);
    if (c[6] < 64) af_vol = c[6];
    if (c[7] < 16) af_dac = c[7];
    for (int i = 0; i < 10; i++) {
        hal_ee_read(0x1F50 + i * 2, &vox_on[i], 2);
        hal_ee_read(0x1F68 + i * 2, &vox_off[i], 2);
        if (vox_on[i] > 0x7FF || vox_off[i] > vox_on[i]) { vox_on[i] = 30 + i * 20; vox_off[i] = 20 + i * 20; }
    }
    radio_squelch_reload();
    rxv = cfg.cur;
    radio_retune();
}

void radio_wake(void)
{
    quiet_since = hal_ms();
    if (radio_state == RS_SLEEP) radio_retune();
}

void radio_retune(void)
{
    if (radio_owned) return;
    radio_state = RS_IDLE;
    wrong[0] = wrong[1] = false;
    rxv = cfg.cur;
    rx_program(&vfo[rxv]);
    audio(&vfo[rxv], false);
    quiet_since = hop_at = hal_ms();
}

static bool tone_ok(uint16_t s)
{
    const vfo_t *v = &vfo[rxv];
    if (v->mod != MOD_FM || !v->rx_type) return true;
    return v->rx_type == CODE_TYPE_CONTINUOUS_TONE ? s >> 10 & 1 : (s >> 14 & 3) != 0;
}

static void rx_poll(void)
{
    const uint32_t now = hal_ms();
    if (radio_state == RS_SLEEP) {
        // A glance of 40 ms between naps: hears sooner than long listens and costs less battery.
        if (now - sleep_at < (cfg.save == 2 ? 500u : 120u)) return;
        bk_gpio(G_RX, true);
        bk_rx_on();
        radio_state = RS_IDLE;
        hop_at = now;
        quiet_since = now - 10000 + 40;
        strong = 0;
        hold = 0;
        busy_at = 0;
        return;
    }
    if (!cfg.dual && rxv != cfg.cur) { radio_retune(); return; }            // only dual watch may leave the selected VFO
    if (cfg.dual && msg_turn() < 2 && msg_turn() != rxv && radio_state != RS_RX) {      // an answer is due there: listen for a gap
        rxv = msg_turn();
        rx_program(&vfo[rxv]);
        audio(&vfo[rxv], false);
        quiet_since = hop_at = now;
        return;
    }
    const uint16_t st = bk_read(0x0C);
    const uint8_t seen = glance();
    const bool sq = carrier(st, seen);
    if (st & 1) {
        bk_write(0x02, 0);
        const uint16_t ev = bk_read(0x02);
        if (ev & 1u << 10) tail = true;
        msg_modem_event(ev);
        if (ev & 2) return;                                             // a frame came in and the receiver was tuned again
    }
    if (!sq) tail = false;
    const bool open = radio_monitor || (sq && tone_ok(st) && !tail && !msg_receiving());
    if (now - hop_at >= 40) radio_level = radio_dbm(radio_rx_freq(&vfo[rxv])) + (vfo[rxv].mod == MOD_AM ? am_gain[am_idx].att : 0);
    if (vfo[rxv].mod == MOD_AM) am_agc();
    if (open != (radio_state == RS_RX)) {
        radio_state = open ? RS_RX : RS_IDLE;
        audio(&vfo[rxv], open);
        quiet_since = now;
        heard = true;
    }
    if (open || msg_receiving()) { busy_at = 0; quiet_since = now; return; }
    if (sq) {
        // A carrier without our tone: wait long enough for the tone, or for a message that follows
        // its carrier by almost a second. After that it must not keep us from the other VFO or from
        // saving power, and as long as it stays there it only gets short visits.
        if (!busy_at) busy_at = hal_stamp();
        if (now - busy_at < (wrong[rxv] ? 500u : 1200u)) { if (!wrong[rxv]) quiet_since = now; return; }
    } else busy_at = 0;
    if (!sq && seen != NOTHING && now - hop_at < 250) return;                 // something there: give the chip time to decide
    if (ext.vox && st & 4) return;                                      // somebody talks into this radio
    if (cfg.dual && !msg_expecting() && now - hop_at >= (ext.vox ? 120u : 40u) && now - quiet_since >= (!heard ? 40u : ext.reply ? 5000u : 3000u)) {
        heard = false;
        wrong[rxv] = sq;
        rxv ^= 1;
        rx_program(&vfo[rxv]);
        audio(&vfo[rxv], false);
        hop_at = now;
        return;
    }
    if (cfg.save && !ext.vox && !cfg.dual && !link_active() && !msg_busy() && now - quiet_since >= 10000) {
        bk_write(0x30, 0);
        bk_write(0x37, 0x1D00);
        bk_gpio(G_RX, false);
        radio_state = RS_SLEEP;
        wrong[rxv] = sq;
        radio_sleeps++;
        sleep_at = now;
    }
}

void radio_poll(void)
{
    if (radio_state == RS_TX) {
        if (hal_ms() - radio_tx_since > cfg.tot * 60000u) radio_tx_stop();
        return;
    }
    if (!radio_owned) rx_poll();
}

// --- transmit ----------------------------------------------------------------

uint8_t radio_tx_bias(uint32_t f, uint8_t pwr)
{
    static const uint16_t top[7] = {1080, 1370, 1740, 3500, 4000, 4700, 6000};
    static const uint8_t div[5] = {25, 19, 13, 10, 7};
    const uint8_t b = radio_band(f);
    uint8_t c[3];
    if (is_pmr(f) && pwr > 4) pwr = 4;               // never above 500 mW on PMR446
    pwr = clampi(pwr, 1, 7) - 1;
    hal_ee_read(0x1ED0 + b * 16 + (pwr == 6 ? 6 : pwr == 5 ? 3 : 0), c, 3);
    const int32_t lo = band_lo[b], hi = top[b] * 10000, mid = (lo + hi) / 2, x = clampi(f, lo, hi);
    int32_t v = x < mid ? c[0] + (c[1] - c[0]) * (x - lo) / (mid - lo) : c[1] + (c[2] - c[1]) * (x - mid) / (hi - mid);
    if (pwr < 5) v = v * 4 / div[pwr];
    else if (pwr == 5) v = v * 3 / 4;
    else v += 30;
    return clampi(v, 0, 255);
}

static uint8_t tx_refused(const vfo_t *v)
{
    const uint32_t f = radio_tx_freq(v);
    if (!radio_freq_ok(f) || !radio_tx_allowed(f)) return TXE_PLAN;
    if (v->mod != MOD_FM) return TXE_MODE;
    if (battery_critical()) return TXE_BATTERY;
    return link_writing() ? TXE_PC : TXE_OK;
}

static void tx_key(const vfo_t *v);

uint8_t radio_tx_start(void) { return radio_tx_start_on(cfg.cur); }

uint8_t radio_tx_start_on(uint8_t which)
{
    const vfo_t *v = &vfo[which];
    const uint8_t no = radio_owned ? TXE_PLAN : tx_refused(v);
    if (no) return no;
    if (v->busy && radio_state == RS_RX) return TXE_BUSY;

    txv = which;
    if (rxv != which || radio_state == RS_SLEEP) { rxv = which; rx_program(v); }
    tx_key(v);
    return TXE_OK;
}

static void tx_key(const vfo_t *v)
{
    const uint32_t f = radio_tx_freq(v);
    audio(v, false);
    hal_fm_mute(true);
    radio_monitor = false;
    bk_write(0x3F, 0);
    bk_write(0x58, 0);
    bk_gpio(G_RX, false);
    bk_write(0x43, v->bw ? 0x3648 : 0x3628);
    bk_freq(f);
    bk_af(AF_MUTE);
    bk_write(0x7E, (bk_read(0x7E) & ~0x38) | 5u << 3);
    bk_write(0x50, 0x3B20);
    bk_write(0x37, 0x1D0F);
    bk_write(0x52, 0x028F);
    bk_write(0x30, 0);
    bk_write(0x30, 0xC1FE);
    hal_delay_ms(10);
    bk_path(f);
    bk_gpio(G_PA, true);
    hal_delay_ms(5);
    bk_pa(radio_tx_bias(f, v->pwr), f);
    hal_delay_ms(10);
    if (v->tx_type == CODE_TYPE_CONTINUOUS_TONE) {
        bk_write(0x51, 0x904A);
        bk_write(0x07, (CTCSS_Options[v->tx_code] * 206488u + 50000u) / 100000u);
    } else if (v->tx_type) {
        const uint32_t w = DCS_GetGolayCodeWord(v->tx_type, v->tx_code);
        bk_write(0x51, 0x8033);
        bk_write(0x07, 2775);
        bk_write(0x08, w & 0xFFF);
        bk_write(0x08, 0x8000 | (w >> 12 & 0xFFF));
    } else bk_write(0x51, 0);
    bk_gpio(G_RED, true);
    radio_state = RS_TX;
    radio_tx_since = hal_ms();
}

// Notes, on the air while transmitting or on the speaker only. The chip needs its tone
// generator running before the path that carries it, so notes are keyed with the mute.
enum { MUTE = 0xBB20, UNMUTE = 0x3B20, GAIN_AIR = 66, SETTLE = 40 };
static uint8_t speaker_gain(uint8_t vol) { static const uint8_t g[6] = {28, 6, 14, 28, 56, 110}; return g[vol > 5 ? 0 : vol]; }

static bool notes_begin(bool air, uint8_t gain, uint16_t settle)
{
    if (air ? radio_state != RS_TX : radio_owned || radio_state == RS_RX || radio_state == RS_TX || msg_receiving()) return false;
    bk_write(0x50, MUTE);
    bk_write(0x71, tone_word(1000));
    bk_write(0x70, 0x8000 | gain << 8);
    bk_af(AF_BEEP);
    bk_write(0x30, 0);
    bk_write(0x30, air ? 0xC3FA : 0x0302);                // on the air: TX link, tones instead of the microphone
    if (!air) { hal_delay_ms(2); hal_speaker(true); }
    hal_delay_ms(settle);                                 // the audio amplifier needs time to wake up
    return true;
}
bool radio_notes_begin(bool air) { return notes_begin(air, air ? GAIN_AIR : speaker_gain(ext.beep_vol), air ? 20 : SETTLE); }

bool radio_note(uint16_t hz, uint16_t ms, bool air)
{
    bool ok = true;
    if (hz) { bk_write(0x71, tone_word(hz)); bk_write(0x50, UNMUTE); }
    for (; ms && ok; ms -= ms < 10 ? ms : 10) {
        hal_delay_ms(ms < 10 ? ms : 10);
        if (!air && (hal_key() != K_NONE || hal_ptt())) ok = false;       // any key stops a preview
    }
    bk_write(0x50, MUTE);
    return ok;
}

void radio_notes_end(bool air)
{
    bk_write(0x50, MUTE);
    if (!air) { hal_delay_ms(5); hal_speaker(false); }
    bk_write(0x70, 0);
    bk_af(AF_MUTE);
    if (air) bk_write(0x30, 0xC1FE);
    bk_write(0x50, UNMUTE);
    if (!air) radio_retune();
}

// For a screen that has taken the radio; it has to tune again afterwards.
uint8_t radio_tx_afsk(const vfo_t *v, int (*next)(void))
{
    const uint8_t no = !radio_owned || radio_state == RS_TX ? TXE_PLAN : tx_refused(v);
    if (no) return no;
    tx_key(v);
    if (radio_notes_begin(true)) {
        const uint16_t tone[2] = {tone_word(2200), tone_word(1200)};
        int last = -1;
        hal_bits_start();
        for (int b; (b = next()) >= 0; last = b) {
            if (b != last) bk_write(0x71, tone[b]);
            if (last < 0) bk_write(0x50, UNMUTE);
            hal_bit_wait();
        }
        radio_notes_end(true);
    }
    rx_program(v);                                        // switches the amplifier off
    radio_state = RS_IDLE;
    return TXE_OK;
}

// One tone on the speaker with everything adjustable, to tune the numbers above by ear from a PC.
bool radio_try_tone(uint16_t hz, uint16_t ms, uint16_t settle, uint8_t gain)
{
    if (!notes_begin(false, gain & 127, settle)) return false;
    bk_write(0x71, tone_word(hz));
    bk_write(0x50, UNMUTE);
    hal_delay_ms(ms);
    radio_notes_end(false);
    return true;
}

void radio_tone(uint16_t hz, uint16_t ms)
{
    if (!radio_notes_begin(true)) return;
    radio_note(hz, ms, true);
    radio_notes_end(true);
}

void radio_tx_stop(void)
{
    if (radio_state != RS_TX) return;
    const vfo_t *v = &vfo[txv];
    roger_play(cfg.roger, true);
    if (v->tx_type >= CODE_TYPE_DIGITAL) { bk_write(0x52, 0x828F); bk_write(0x51, 0x804A); }
    else { bk_write(0x07, 0x046F); bk_write(0x51, 0x904A); }     // 55 Hz tail mutes the far squelch
    hal_delay_ms(200);
    bk_write(0x52, 0x028F);
    radio_retune();
}

void radio_tx_cut(void) { if (radio_state == RS_TX) radio_retune(); }

void radio_beep(uint16_t hz, uint16_t ms)
{
    if (!radio_notes_begin(false)) return;
    radio_note(hz, ms, false);
    radio_notes_end(false);
}

void radio_click(uint16_t hz)
{
    if (msg_expecting()) return;
    radio_wake();
    radio_try_tone(hz, 60, SETTLE, speaker_gain(ext.beep_vol));       // chosen by ear: 25 ms cannot be heard on the radio
}

void radio_volume_sample(uint8_t vol) { radio_try_tone(1000, 120, SETTLE, speaker_gain(vol)); }

// --- direct control ----------------------------------------------------------

void radio_take(void)
{
    if (radio_state == RS_TX) radio_tx_stop();
    radio_monitor = false;
    radio_retune();
    radio_owned = true;
    hal_fm_mute(true);
}

void radio_give(void) { radio_owned = false; hal_fm_mute(false); radio_retune(); }

void radio_sweep_bw(uint32_t step)
{
    bk_write(0x43, step <= 625 ? 0x0058 : step <= 833 ? 0x2458 : step <= 1250 ? 0x7F08 : 0x3628);
}

int16_t radio_measure(uint32_t f)
{
    bk_freq(f);
    if (path != path_for(f)) bk_path(f);
    bk_write(0x30, 0);
    bk_write(0x30, 0xBFF1);
    hal_delay_us(700);
    for (int i = 0; i < 25 && (bk_read(0x63) & 0xFF) >= 255; i++) hal_delay_us(100);
    return radio_dbm(f);
}

void radio_listen(const vfo_t *v)
{
    if (!v) { audio(&vfo[rxv], false); return; }
    rx_program(v);
    direct_mod = v->mod;
    audio(v, true);
}

void radio_listen_gate(bool open)
{
    vfo_t v = {.mod = direct_mod};
    audio(&v, open);
}

// Silent for the listener but not for the modem: measured on a radio, the FSK receiver gets nothing
// while the audio is muted inside the chip, so only the amplifier is switched off.
void radio_listen_quiet(void)
{
    radio_listen_gate(false);
    bk_af(AF_FM);
}

// Parked on the other VFO after a call, and allowed to transmit there.
bool radio_answering(void)
{
    return ext.reply && cfg.dual && !radio_owned && rxv != cfg.cur && heard && radio_state != RS_TX
        && vfo[rxv].mod == MOD_FM && radio_tx_allowed(radio_tx_freq(&vfo[rxv]));
}

bool radio_voice(void) { return ext.vox && bk_read(0x0C) & 4; }

// Somebody else is on the frequency, whatever the tone.
bool radio_occupied(void) { return radio_state == RS_RX || busy_at; }

bool radio_carrier(void) { return carrier(bk_read(0x0C), glance()); }

// Is somebody really there? Strength alone cannot tell a signal from local noise.
bool radio_confirm(const vfo_t *v)
{
    rx_program(v);
    for (int i = 0; i < 25; i++) {
        hal_delay_ms(10);
        const uint8_t seen = glance();
        if (carrier(bk_read(0x0C), seen)) return true;
        if (i >= 3 && seen == NOTHING) return false;
    }
    return false;
}

bool radio_find_start(void)
{
    radio_take();
    bk_write(0x3F, 0);
    bk_gpio(G_VHF, false);                           // both filters off: only strong, nearby signals
    bk_gpio(G_UHF, false);
    path = 0;
    bk_write(0x32, 0x0245);
    return true;
}
bool radio_find_freq(uint32_t *f)
{
    const uint16_t h = bk_read(0x0D);
    if (h & 0x8000) return false;
    *f = (uint32_t)(h & 0x7FF) << 16 | bk_read(0x0E);
    bk_write(0x32, 0x0244);
    bk_write(0x32, 0x0245);
    return true;
}
void radio_find_code_start(uint32_t f)
{
    bk_write(0x32, 0x0244);
    bk_freq(f);
    bk_path(f);
    bk_write(0x51, 0x0300);
    bk_rx_on();
}
bool radio_find_code(uint8_t *type, uint8_t *code)
{
    const uint16_t h = bk_read(0x69);
    if (!(h & 0x8000)) {
        const uint8_t c = DCS_GetCdcssCode((uint32_t)(h & 0xFFF) << 12 | (bk_read(0x6A) & 0xFFF));
        if (c != 0xFF) { *type = CODE_TYPE_DIGITAL; *code = c; return true; }
    }
    const uint16_t l = bk_read(0x68);
    if (!(l & 0x8000)) {
        const uint8_t c = DCS_GetCtcssCode((l & 0x1FFF) * 4843 / 10000);
        if (c != 0xFF) { *type = CODE_TYPE_CONTINUOUS_TONE; *code = c; return true; }
    }
    return false;
}
void radio_find_stop(void) { bk_write(0x32, 0x0244); bk_write(0x30, 0); radio_give(); }
