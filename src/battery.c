// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "battery.h"
#include "hal.h"
#include "util.h"

static uint16_t cal = 1900, raw, cur;
static uint32_t acc;

void battery_init(void)
{
    uint16_t c[4], v;
    hal_ee_read(0x1F40, c, 8);
    if (c[3] > 1000 && c[3] < 3000) cal = c[3];
    hal_battery(&v, &cur);
    acc = v * 8;
    raw = v;
}

void battery_tick(void)
{
    uint16_t v;
    hal_battery(&v, &cur);
    acc += v - acc / 8;
    raw = acc / 8;
}

uint16_t battery_mv(void) { return (uint32_t)raw * 7600 / cal; }
bool battery_charging(void) { return cur >= 501; }
bool battery_critical(void) { return battery_mv() < 6300; }

bool battery_low(void) { return battery_mv() < 6820 && !battery_charging(); }      // 5 %

uint8_t battery_percent(void)
{
    static const uint16_t c[6][2] = {{8320, 100}, {8130, 95}, {7400, 60}, {7070, 21}, {6820, 5}, {6300, 0}};
    const uint16_t mv = battery_mv();
    if (mv >= c[0][0]) return 100;
    for (unsigned i = 1; i < N_OF(c); i++)
        if (mv >= c[i][0]) return c[i][1] + (mv - c[i][0]) * (c[i - 1][1] - c[i][1]) / (c[i - 1][0] - c[i][0]);
    return 0;
}
