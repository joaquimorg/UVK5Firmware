// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "app.h"
#include "battery.h"
#include "hal.h"
#include "keys.h"
#include "link.h"
#include "msg.h"
#include "radio.h"
#include "store.h"
#include "ui.h"

void app_init(void)
{
    battery_init();
    store_init();
    radio_init();
    ui_init();
}

void app_step(void)
{
    static uint32_t last;
    const uint32_t now = hal_ms();
    link_poll();
    if (now != last) {
        last = now;
        keys_poll();
        radio_poll();
        if (!radio_owned) msg_tick();
        store_tick();
    }
    ui_tick();
}
