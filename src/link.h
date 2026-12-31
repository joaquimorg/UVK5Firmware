// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef LINK_H
#define LINK_H
#include <stdbool.h>
#include <stdint.h>
void link_poll(void);
bool link_active(void);     // a PC spoke to us recently
bool link_quiet(void);                 // nothing from the PC for 5 s
bool link_writing(void);    // EEPROM upload in progress: no transmitting
void link_send(uint16_t id, const void *data, uint8_t n);     // only while a PC is there
void link_mirror(const uint8_t fb[8][128]);
#endif
