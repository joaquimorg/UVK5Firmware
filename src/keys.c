// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "keys.h"
#include "hal.h"
#include "link.h"

static uint8_t  q[16][2], head, tail;
static uint8_t  raw_prev = K_NONE, down = K_NONE, remote = K_NONE;
static bool     held, ptt_remote, ptt;
static uint8_t  click;
static uint8_t  ptt_n;
static uint32_t t0;

static void push(uint8_t k, uint8_t ev)
{
    const uint8_t h = (head + 1) & 15;
    if (h == tail) return;
    q[head][0] = k; q[head][1] = ev;
    head = h;
}

bool keys_next(uint8_t *k, uint8_t *ev)
{
    if (head == tail) return false;
    *k = q[tail][0]; *ev = q[tail][1];
    tail = (tail + 1) & 15;
    return true;
}

uint8_t keys_click(void) { const uint8_t c = click; click = 0; return c; }

bool keys_ptt(void) { return ptt || ptt_remote; }

static void change(uint8_t k)
{
    if (down != K_NONE && !held) push(down, EV_TAP);
    down = k;
    if (k != K_NONE) click = 1;
    held = false;
    t0 = hal_ms();
}

bool keys_remote(uint8_t k, uint8_t f)
{
    if (k >= K_NONE) return false;
    if (k == K_PTT) { ptt_remote = f & 1; return true; }
    if (f & 1) {
        if (remote != k) { remote = k; change(k); }
        if (f & 2 && !held) { held = true; t0 = hal_ms(); push(k, EV_LONG); click = 2; }
    } else if (remote == k) { remote = K_NONE; change(K_NONE); }
    return true;
}

void keys_poll(void)
{
    if ((ptt_remote || remote != K_NONE) && link_quiet()) {        // the PC went away with a key down
        ptt_remote = false;
        if (remote != K_NONE) keys_remote(remote, 0);
    }
    const bool p = hal_ptt();
    if (p == ptt) ptt_n = 0; else if (++ptt_n >= 3) { ptt = p; ptt_n = 0; }

    const uint8_t k = hal_key();
    if (remote == K_NONE && k == raw_prev && k != down) change(k);
    raw_prev = k;
    if (down == K_NONE) return;
    const uint32_t d = hal_ms() - t0;
    if (!held && d >= 450) { held = true; t0 = hal_ms(); push(down, EV_LONG); click = 2; }
    else if (held && d >= 90) { t0 = hal_ms(); push(down, EV_REP); }
}
