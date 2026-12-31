// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef KEYS_H
#define KEYS_H
#include <stdbool.h>
#include <stdint.h>
enum { EV_TAP, EV_LONG, EV_REP };
void keys_poll(void);                          // every 10 ms
bool keys_next(uint8_t *key, uint8_t *ev);
uint8_t keys_click(void);                       // 1 a key just went down, 2 it became a long press
bool keys_ptt(void);
bool keys_remote(uint8_t key, uint8_t flags);  // from the PC
#endif
