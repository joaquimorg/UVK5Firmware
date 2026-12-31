// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef OPTIONS_H
#define OPTIONS_H
#include <stdbool.h>
#include <stdint.h>
enum {
    // of the selected VFO
    O_STEP, O_MOD, O_BW, O_PWR, O_RXT, O_TXT, O_DIR, O_OFS, O_REV, O_BUSY, O_L1, O_L2, O_L3,
    // of the radio
    O_SQL, O_DUAL, O_REPLY, O_LIGHT, O_BRIGHT, O_SAVE, O_TOT, O_TXPLAN, O_MIC, O_VOX, O_VOXT, O_ROGER, O_BEEP, O_KEYS, O_BVOL, O_ACK, O_RESUME, O_LIST, O_LOCK, O_HOME,
    O_N
};
const char *opt_name(uint8_t o);
const char *opt_unit(uint8_t o);
const char *opt_help(uint8_t o);
int  opt_count(uint8_t o);                   // number of choices
int  opt_index(uint8_t o);                   // current choice, -1 for a typed value
void opt_set(uint8_t o, int i);
void opt_label(uint8_t o, int i, char *buf); // one choice
void opt_text(uint8_t o, char *buf);         // current value with its unit
#endif
