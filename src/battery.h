// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef BATTERY_H
#define BATTERY_H
#include <stdbool.h>
#include <stdint.h>
void     battery_init(void);
void     battery_tick(void);       // every 500 ms
uint16_t battery_mv(void);
uint8_t  battery_percent(void);
bool     battery_low(void);
bool     battery_critical(void);
bool     battery_charging(void);
#endif
