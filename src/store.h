// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Settings, channels and the EEPROM map.
//
// UVKx-FW keeps the channel, name and attribute layout of the stock-derived
// firmwares, so existing channels and PC tools keep working. Its own data lives
// only in 0x1C00-0x1CFF (the never used DTMF contact list), which means going
// back to another firmware finds its settings untouched. Calibration
// (0x1E00 and up) is never written unless a PC explicitly unlocks it.
#ifndef STORE_H
#define STORE_H
#include <stdbool.h>
#include <stdint.h>

enum { CH_MAX = 200, NAME_LEN = 10, CH_NONE = 0xFF };
enum { MOD_FM, MOD_AM, MOD_USB, MOD_N };
enum { PWR_N = 8 };                                  // index 0 unused ("user")

typedef struct {
    uint32_t rx, offset;                             // 10 Hz units
    uint8_t  dir;                                    // 0 none, 1 +, 2 -
    uint8_t  rx_type, rx_code, tx_type, tx_code;     // CODE_TYPE_xxx
    uint8_t  mod, bw, pwr, step, busy, rev;
    uint8_t  lists;                                  // bit n = scan list n+1
    uint8_t  ch;                                     // memory channel or CH_NONE
    char     name[NAME_LEN + 1];
} vfo_t;

typedef struct {
    uint8_t  magic[2], ver;
    uint8_t  squelch;       // 0..9
    uint8_t  light;         // index: 0 off 1=5s 2=10s 3=20s 4=60s 5 always
    uint8_t  bright;        // 1..10
    uint8_t  tot;           // minutes 1..5
    uint8_t  dual;
    uint8_t  save;          // power save 0..2
    uint8_t  beep;          // bit 0 alerts, bit 1 keys
    uint8_t  roger;
    uint8_t  txplan;        // TXP_xxx
    uint8_t  mic;           // 0..4
    uint8_t  resume;        // radar resume seconds 1..10
    uint8_t  list;          // 0 all, 1..3
    uint8_t  ack;
    uint8_t  cur;
    uint8_t  lock;
    uint8_t  vch[2];
    uint16_t fm;            // 100 kHz units
    char     call[8];
    uint8_t  spstep;
    uint8_t  home;          // main screen layout
    uint16_t crc;
} cfg_t;                    // 34 -> stored in 40 bytes

// Later additions, in the bytes after cfg. Zero, as older versions left them, means "default".
typedef struct {
    uint8_t beep_vol;       // 1..5
    uint8_t vox;            // 0 off, 1..5, higher hears softer voices
    uint8_t vox_hold;       // index: 0.5 s, 1 s, 2 s
    uint8_t reply;          // with dual watch, PTT answers the VFO just heard
    uint8_t spare[2];
} ext_t;                    // 6
extern ext_t ext;

enum { TXP_OFF, TXP_HAM, TXP_HAM_PMR, TXP_PMR, TXP_N };

extern cfg_t cfg;
extern bool  store_unlocked;    // calibration writes allowed (PC only)

void store_init(void);
void store_dirty(void);         // save settings and VFOs soon
void store_tick(void);
bool store_write(uint16_t addr, const void *buf8);

void ch_reload(void);           // rebuild the RAM index
bool ch_valid(uint8_t ch);
bool ch_in_list(uint8_t ch, uint8_t list);
uint32_t ch_freq(uint8_t ch);
const char *ch_name(uint8_t ch);    // may be empty
bool ch_load(uint8_t ch, vfo_t *v);
void ch_save(uint8_t ch, vfo_t *v);
void ch_erase(uint8_t ch);
void ch_set_lists(uint8_t ch, uint8_t lists);
uint8_t ch_next(uint8_t ch, int8_t dir);
uint8_t ch_free(void);
int  ch_find(uint32_t freq);        // -1 when no channel uses it
void vfo_defaults(vfo_t *v, uint32_t freq);

extern const uint16_t step_table[24];
extern const uint8_t  step_order[24];
#endif
