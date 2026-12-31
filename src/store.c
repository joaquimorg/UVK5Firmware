// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "store.h"
#include "dcs.h"
#include "hal.h"
#include "link.h"
#include "radio.h"
#include "roger.h"
#include "util.h"

#define EE_OWN      0x1C00
#define EE_OWN_END  0x1D00
#define EE_VFO(i)   (0x1C30 + (i) * 16)
#define EE_CALIB    0x1E00

cfg_t cfg;
ext_t ext = {.beep_vol = 3};
bool store_unlocked;
static uint32_t dirty_at;
static uint8_t  attrs[CH_MAX];
static uint32_t freqs[CH_MAX];
static char     names[CH_MAX][NAME_LEN + 1];

// Index order is fixed by the on-EEPROM format shared with other firmwares.
const uint16_t step_table[24] = {250, 500, 625, 1000, 1250, 2500, 833, 1, 5, 10, 25, 50, 100, 125,
                                 900, 1500, 2000, 3000, 5000, 10000, 12500, 20000, 25000, 50000};
const uint8_t step_order[24] = {7, 8, 9, 10, 11, 12, 13, 0, 1, 2, 6, 14, 3, 4, 15, 16, 5, 17, 18, 19, 20, 21, 22, 23};

bool store_write(uint16_t addr, const void *buf)
{
    if ((addr & 7) || addr >= 0x2000 || (addr >= EE_CALIB && !store_unlocked)) return false;
    hal_ee_write8(addr, buf);
    return true;
}

static void write_n(uint16_t addr, const void *buf, uint8_t n)
{
    uint8_t b[8];
    for (uint8_t i = 0; i < n; i += 8) { memcpy(b, (const uint8_t *)buf + i, 8); store_write(addr + i, b); }
}

void vfo_defaults(vfo_t *v, uint32_t f)
{
    memset(v, 0, sizeof(*v));
    v->rx = f;
    v->mod = f >= 10800000 && f < 13700000 ? MOD_AM : MOD_FM;
    v->bw = 1;
    v->pwr = 1;
    v->step = 4;
    v->ch = CH_NONE;
}

static void code_fix(uint8_t *type, uint8_t *code)
{
    const uint8_t n = *type == CODE_TYPE_CONTINUOUS_TONE ? CTCSS_COUNT : *type == CODE_TYPE_OFF || *type > 3 ? 0 : DCS_COUNT;
    if (*code >= n) *type = *code = 0;
}

static void unpack(vfo_t *v, const uint8_t r[16])
{
    memset(v, 0, sizeof(*v));
    memcpy(&v->rx, r, 4);
    memcpy(&v->offset, r + 4, 4);
    if (v->offset >= 100000000) v->offset = 0;
    v->rx_code = r[8]; v->tx_code = r[9];
    v->rx_type = r[10] & 15; v->tx_type = r[10] >> 4;
    code_fix(&v->rx_type, &v->rx_code);
    code_fix(&v->tx_type, &v->tx_code);
    v->dir = (r[11] & 15) > 2 ? 0 : r[11] & 15;
    v->mod = (r[11] >> 4) >= MOD_N ? MOD_FM : r[11] >> 4;
    const uint8_t f = r[12] == 0xFF ? 1 << 2 : r[12];
    v->rev = f & 1; v->bw = f >> 1 & 1; v->pwr = f >> 2 & 7; v->busy = f >> 5 & 1;
    if (!v->pwr) v->pwr = 1;
    v->step = r[14] < 24 ? r[14] : 4;
    v->ch = CH_NONE;
}

static void pack(const vfo_t *v, uint8_t r[16])
{
    memcpy(r, &v->rx, 4);
    memcpy(r + 4, &v->offset, 4);
    r[8] = v->rx_code; r[9] = v->tx_code;
    r[10] = v->tx_type << 4 | v->rx_type;
    r[11] = v->mod << 4 | v->dir;
    r[12] = 1 << 6 | v->busy << 5 | v->pwr << 2 | v->bw << 1 | v->rev;
    r[13] = 0; r[14] = v->step; r[15] = 0;
}

void ch_reload(void)
{
    for (int i = 0; i < CH_MAX; i += 8) hal_ee_read(0x0D60 + i, attrs + i, 8);
    for (int i = 0; i < CH_MAX; i++) {
        names[i][0] = 0;
        freqs[i] = 0;
        if ((attrs[i] & 7) == 7) continue;
        hal_ee_read(i * 16, &freqs[i], 4);
        if (!radio_freq_ok(freqs[i])) { freqs[i] = 0; continue; }
        hal_ee_read(0x0F50 + i * 16, names[i], NAME_LEN);
        int n = 0;
        while (n < NAME_LEN && names[i][n] >= ' ' && names[i][n] <= '~') n++;
        while (n && names[i][n - 1] == ' ') n--;
        names[i][n] = 0;
    }
}

bool ch_valid(uint8_t ch) { return ch < CH_MAX && freqs[ch]; }
uint32_t ch_freq(uint8_t ch) { return ch < CH_MAX ? freqs[ch] : 0; }
const char *ch_name(uint8_t ch) { return ch < CH_MAX ? names[ch] : ""; }
bool ch_in_list(uint8_t ch, uint8_t l) { return ch_valid(ch) && (!l || attrs[ch] >> (4 + l) & 1); }

int ch_find(uint32_t f)
{
    for (int i = 0; i < CH_MAX; i++) if (freqs[i] == f) return i;
    return -1;
}

uint8_t ch_next(uint8_t ch, int8_t dir)
{
    int c = ch;
    for (int i = 0; i < CH_MAX; i++) {
        c += dir;
        if (c < 0) c = CH_MAX - 1;
        if (c >= CH_MAX) c = 0;
        if (freqs[c]) return c;
    }
    return CH_NONE;
}

uint8_t ch_free(void)
{
    for (int i = 0; i < CH_MAX; i++) if (!freqs[i]) return i;
    return CH_NONE;
}

bool ch_load(uint8_t ch, vfo_t *v)
{
    uint8_t r[16];
    if (!ch_valid(ch)) return false;
    hal_ee_read(ch * 16, r, 16);
    unpack(v, r);
    v->ch = ch;
    v->lists = attrs[ch] >> 5;
    strcpy(v->name, names[ch]);
    return true;
}

static void write_attr(uint8_t ch, uint8_t a)
{
    attrs[ch] = a;
    store_write(0x0D60 + (ch & ~7), attrs + (ch & ~7));
}

void ch_save(uint8_t ch, vfo_t *v)
{
    uint8_t r[16], n[16] = {0};
    if (ch >= CH_MAX) return;
    pack(v, r);
    write_n(ch * 16, r, 16);
    memcpy(n, v->name, strlen(v->name));
    write_n(0x0F50 + ch * 16, n, 16);
    freqs[ch] = v->rx;
    strcpy(names[ch], v->name);
    v->ch = ch;
    write_attr(ch, v->lists << 5 | radio_band(v->rx));
}

void ch_set_lists(uint8_t ch, uint8_t l) { if (ch_valid(ch)) write_attr(ch, (attrs[ch] & 0x1F) | l << 5); }

void ch_erase(uint8_t ch)
{
    uint8_t ff[16];
    if (ch >= CH_MAX) return;
    memset(ff, 0xFF, 16);
    write_attr(ch, 0xFF);
    write_n(ch * 16, ff, 16);
    write_n(0x0F50 + ch * 16, ff, 16);
    freqs[ch] = 0;
    names[ch][0] = 0;
}

_Static_assert(sizeof(cfg_t) == 34 && sizeof(ext_t) == 6, "cfg layout");

static void import_defaults(void)
{
    static const cfg_t d = {.magic = {'E', 'S'}, .ver = 1, .squelch = 4, .light = 2, .bright = 8, .tot = 2, .save = 1,
        .txplan = TXP_HAM, .mic = 2, .resume = 3, .ack = 1, .vch = {CH_NONE, CH_NONE}, .fm = 1000, .spstep = 4};
    uint8_t b[16];
    cfg = d;
    ext = (ext_t){.beep_vol = 3};
    hal_ee_read(0x0E70, b, 8);                       // squelch of the previous firmware
    if (b[1] <= 9) cfg.squelch = b[1];
    hal_ee_read(0x0EB0, b, 8);                       // its station id
    for (int i = 0; i < 7 && b[i] > ' ' && b[i] < 127; i++) cfg.call[i] = b[i];
    hal_ee_read(0x0E80, b, 8);                       // and its VFO channels
    vfo_defaults(&vfo[0], 14550000);
    vfo_defaults(&vfo[1], 43350000);
    ch_load(b[0], &vfo[0]);
    ch_load(b[3], &vfo[1]);
}

void store_init(void)
{
    dirty_at = 0;                                    // what the PC wrote wins over a change still to be saved
    uint8_t b[40], r[16];
    ch_reload();
    for (int i = 0; i < 40; i += 8) hal_ee_read(EE_OWN + i, b + i, 8);
    memcpy(&cfg, b, sizeof(cfg));
    if (cfg.magic[0] != 'E' || cfg.magic[1] != 'S' || cfg.ver != 1 || cfg.crc != crc16(b, sizeof(cfg) - 2)) {
        import_defaults();
        return;                                      // nothing written until the user changes something
    }
    cfg.call[7] = 0;
    memcpy(&ext, b + sizeof(cfg), sizeof(ext));
    if (!ext.beep_vol || ext.beep_vol > 5) ext.beep_vol = 3;
    if (ext.vox > 5) ext.vox = 0;
    if (ext.vox_hold > 2) ext.vox_hold = 0;
    if (ext.reply > 1) ext.reply = 0;
    cfg.cur &= 1;
    if (cfg.home > 1) cfg.home = 0;
    if (cfg.roger >= ROGER_N) cfg.roger = 0;
    for (int i = 0; i < 2; i++) {
        hal_ee_read(EE_VFO(i), r, 16);
        unpack(&vfo[i], r);
        if (!radio_freq_ok(vfo[i].rx)) vfo_defaults(&vfo[i], i ? 43350000 : 14550000);
        if (ch_valid(cfg.vch[i])) {
            vfo[i].ch = cfg.vch[i];
            vfo[i].lists = attrs[cfg.vch[i]] >> 5;
            strcpy(vfo[i].name, names[cfg.vch[i]]);
        }
    }
}

void store_dirty(void) { dirty_at = hal_stamp(); }

void store_tick(void)
{
    if (!dirty_at || hal_ms() - dirty_at < 2000 || radio_state == RS_TX || link_writing()) return;
    uint8_t b[40] = {0}, r[16];
    dirty_at = 0;
    for (int i = 0; i < 2; i++) {
        cfg.vch[i] = vfo[i].ch;
        pack(&vfo[i], r);
        write_n(EE_VFO(i), r, 16);
    }
    memcpy(b, &cfg, sizeof(cfg));
    cfg.crc = crc16(b, sizeof(cfg) - 2);
    memcpy(b, &cfg, sizeof(cfg));
    memcpy(b + sizeof(cfg), &ext, sizeof(ext));
    write_n(EE_OWN, b, 40);
}
