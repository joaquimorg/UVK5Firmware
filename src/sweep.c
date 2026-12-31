// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Two views of the same idea, sweeping the receiver and drawing what is there:
//   Spectrum  128 bins around a frequency, with a dithered waterfall
//   Radar     the memory channels side by side; stops where someone is talking
#include "radio.h"
#include "ui.h"
#include "util.h"

static uint8_t lev[CH_MAX];           // dBm + 160
static uint8_t wf[3][128];            // waterfall, newest line on top
static uint8_t i_now, floor_lv, hot, cursor;
static bool    listening, held, autostop, gated, open_now;
static uint8_t quiet[CH_MAX];         // radar: lowest level seen, so bars show activity and not local noise
static uint8_t base[CH_MAX];          // what each radar channel sounds like when nobody talks
static uint32_t quiet_at, meter_at;
static int16_t live = -130;

static uint8_t to_lv(int16_t d) { return clampi(d + 160, 0, 200); }

static uint8_t find_floor(int n)      // lower quartile
{
    uint8_t h[51] = {0};
    for (int i = 0; i < n; i++) h[lev[i] / 4]++;
    int c = 0, b = 0;
    while (b < 50 && (c += h[b]) < (n + 3) / 4) b++;
    return b * 4 + 2;
}

static void bars(int n, int y, int h, uint8_t top_lv, const uint8_t *ref)
{
    const int range = clampi(top_lv - floor_lv + 6, 30, 120);
    for (int x = 0; x < 128; x++) {
        const int i = x * n / 128;
        const int v = clampi((lev[i] - (ref ? ref[i] : floor_lv) + 3) * h / range, 0, h);
        const bool gap = n <= 42 && x + 1 < 128 && (x + 1) * n / 128 != i;
        if (!gap) gfx_box(x, y + h - v, 1, v, SET);
    }
    gfx_box(0, y + h, 128, 1, SET);
}

static void live_meter(int y)
{
    char b[16];
    const int n = clampi((live + 141) * 92 / 96, 0, 92);
    gfx_box(0, y, n, 4, SET);
    gfx_dots(y + 5, 8);
    s_smeter(b, live);
    gfx_right(127, y - 1, b);
}

// --- Spectrum ---------------------------------------------------------------------

static const uint16_t steps[] = {100, 250, 500, 625, 1250, 2500, 5000, 10000, 25000};
static uint32_t center;

static uint32_t s_step(void) { return steps[cfg.spstep < N_OF(steps) ? cfg.spstep : 4]; }
static uint32_t s_bin(int i) { return center + (i - 64) * (int32_t)s_step(); }

static void s_restart(void)
{
    i_now = 0;
    held = false;
    memset(wf, 0, sizeof(wf));
    radio_sweep_bw(s_step());
}

static void s_enter(void)
{
    center = radio_rx_freq(&vfo[cfg.cur]);
    listening = autostop = false;
    memset(lev, 30, sizeof(lev));
    floor_lv = 30;
    cursor = 64;
    radio_take();
    s_restart();
}

static void sweep_leave(void) { if (listening) radio_listen(0); listening = false; radio_give(); }

static void listen_at(uint32_t f, uint8_t ch)
{
    vfo_t v;
    if (ch == CH_NONE || !ch_load(ch, &v)) {
        vfo_defaults(&v, f);
        if (radio_band(f) == radio_band(vfo[cfg.cur].rx)) { v.mod = vfo[cfg.cur].mod; v.bw = vfo[cfg.cur].bw; }
    }
    radio_listen(&v);
    listening = open_now = true;
    gated = false;
    quiet_at = hal_ms();
}

static void listen_stop(void) { radio_listen(0); listening = false; }

static void live_tick(uint32_t f, uint8_t ch)
{
    const uint32_t now = hal_ms();
    if (now - meter_at < 60) return;
    meter_at = now;
    live = radio_dbm(f);
    const bool c = radio_carrier();
    if (c) quiet_at = now;
    if (gated && c != open_now) { open_now = c; radio_listen_gate(c); }
    diary_feed(f, ch, live, c);
    if (c || !gated) ui_light();
    ui_redraw();
}

static void waterfall_line(void)
{
    static uint8_t phase;
    static const uint8_t bayer[2][2] = {{0, 2}, {3, 1}};
    for (int x = 0; x < 128; x++) {
        uint32_t c = wf[0][x] | wf[1][x] << 8 | (uint32_t)wf[2][x] << 16;
        c <<= 1;
        if ((lev[x] - floor_lv) / 7 > bayer[phase & 1][x & 1]) c |= 1;
        wf[0][x] = c; wf[1][x] = c >> 8; wf[2][x] = c >> 16;
    }
    phase++;
}

static void s_tick(void)
{
    const uint32_t f = s_bin(cursor);
    if (listening) {
        live_tick(f, CH_NONE);
        if (autostop && hal_ms() - quiet_at > 1500) { listen_stop(); s_restart(); }
        return;
    }
    for (int n = 0; n < 6; n++) {
        const uint32_t b = s_bin(i_now);
        lev[i_now] = radio_freq_ok(b) ? to_lv(radio_measure(b)) : 0;
        if (++i_now < 128) continue;
        i_now = 0;
        floor_lv = find_floor(128);
        hot = 0;
        for (int i = 1; i < 128; i++) if (lev[i] > lev[hot]) hot = i;
        if (!held) cursor = hot;
        waterfall_line();
        ui_redraw();
        if (autostop && lev[hot] > floor_lv + 14) {
            vfo_t v;
            vfo_defaults(&v, s_bin(hot));
            if (radio_confirm(&v)) { cursor = hot; listen_at(s_bin(hot), CH_NONE); gated = true; } else radio_sweep_bw(s_step());
        }
        return;
    }
}

static void s_key(uint8_t k, uint8_t ev)
{
    if (k == K_EXIT) { if (listening && ev == EV_TAP) { listen_stop(); s_restart(); } else ui_go(&scr_home); return; }
    if (k == K_MENU && ev == EV_LONG) {                   // keep this frequency
        vfo_t *v = &vfo[cfg.cur];
        const uint32_t f = s_bin(cursor);
        if (v->ch != CH_NONE) vfo_defaults(v, f);
        v->rx = f;
        store_dirty();
        ui_go(&scr_home);
        return;
    }
    if (k == K_4 || k == K_6) {
        if (ev == EV_LONG) return;
        cursor = clampi(cursor + (k == K_6 ? 1 : -1), 0, 127);
        held = true;
        if (listening) listen_at(s_bin(cursor), CH_NONE);
        return;
    }
    if (k == K_UP || k == K_DOWN) {
        const uint32_t c = center + (k == K_UP ? 32 : -32) * (int32_t)s_step();
        if (listening) listen_stop();
        if (ev != EV_LONG && radio_freq_ok(c)) { center = c; s_restart(); }
        return;
    }
    if (ev != EV_TAP) return;
    if (listening && k != K_MENU && k != K_STAR) listen_stop();
    switch (k) {
        case K_2: case K_8:                               // zoom around the cursor
            center = s_bin(cursor);
            cfg.spstep = clampi(cfg.spstep + (k == K_8 ? 1 : -1), 0, N_OF(steps) - 1);
            cursor = 64;
            store_dirty();
            s_restart();
            break;
        case K_5: center = s_bin(cursor); cursor = 64; s_restart(); break;
        case K_0: held = false; break;
        case K_STAR: autostop ^= 1; ui_toast(autostop ? "Stops on signals" : "Free sweep"); break;
        case K_MENU: if (listening) { listen_stop(); s_restart(); } else listen_at(s_bin(cursor), CH_NONE); break;
    }
}

static void s_draw(void)
{
    char b[32], *p;
    ui_status(listening ? "LISTENING" : autostop ? "SPECTRUM *" : "SPECTRUM");
    p = s_freq(b, s_bin(cursor), 5);
    gfx_text(0, 9, b);
    p = s_int(b, 128 * s_step() / 100);
    s_str(p, "k");
    gfx_small_right(127, 12, b);
    if (listening) live_meter(21);
    bars(128, listening ? 29 : 18, listening ? 10 : 21, clampi(lev[hot], floor_lv + 24, 200), 0);
    for (int x = 0; x < 128; x++) {
        const uint32_t c = wf[0][x] | wf[1][x] << 8 | (uint32_t)wf[2][x] << 16;
        for (int y = 0; y < 16; y++) if (c >> y & 1) gfx_px(x, 41 + y, SET);
    }
    if (!listening) {
        for (int y = 21; y < 39; y += 3) gfx_px(cursor, y, SET);
        for (int j = 0; j < 3; j++) gfx_box(cursor - 2 + j, 18 + j, 5 - 2 * j, 1, SET);
    }
    const int c = ch_find(s_bin(cursor));
    if (c >= 0) gfx_small(0, 58, ch_name(c)); else { p = s_int(b, lev[cursor] - 160); s_str(p, " dBm"); gfx_small(0, 58, b); }
    gfx_small_right(127, 58, "2/8 zoom 4/6 move");
}

const screen_t scr_spectrum = {s_enter, sweep_leave, s_key, s_tick, s_draw};

// --- Radar ------------------------------------------------------------------------

static uint8_t list[CH_MAX], list_n;
static uint8_t skip[CH_MAX / 8];

static void r_build(void)
{
    list_n = 0;
    for (int i = 0; i < CH_MAX; i++) if (ch_in_list(i, cfg.list)) list[list_n++] = i;
    i_now = 0;
    cursor = 0;
    for (int i = 0; i < list_n; i++) if (list[i] == vfo[cfg.cur].ch) cursor = i;
    memset(lev, 30, sizeof(lev));
    memset(base, 0, sizeof(base));
    memset(quiet, 200, sizeof(quiet));
    floor_lv = 30;
}

static bool skipped(uint8_t ch) { return skip[ch >> 3] >> (ch & 7) & 1; }

static void r_enter(void)
{
    listening = false;
    held = false;
    r_build();
    radio_take();
    radio_sweep_bw(1250);
    floor_lv = 0;                                         // unknown until the first full pass
}

static void r_stop_listen(void) { listen_stop(); radio_sweep_bw(1250); i_now = (cursor + 1) % list_n; }

static void r_tick(void)
{
    if (!list_n) return;
    const uint8_t ch = list[cursor];
    if (listening) {
        live_tick(ch_freq(ch), ch);
        lev[cursor] = to_lv(live);
        if (!held && hal_ms() - quiet_at > cfg.resume * 1000u) r_stop_listen();
        return;
    }
    for (int n = 0; n < 6; n++) {
        const uint8_t c = list[i_now];
        lev[i_now] = skipped(c) ? 0 : to_lv(radio_measure(ch_freq(c)));
        if (lev[i_now] < quiet[i_now]) quiet[i_now] = lev[i_now];
        if (lev[i_now] < base[i_now]) base[i_now] = lev[i_now];
        if (floor_lv && !skipped(c) && lev[i_now] > clampi(base[i_now], floor_lv + 4, 200) + 10) {
            vfo_t v;
            if (ch_load(c, &v) && radio_confirm(&v)) {
                cursor = i_now;
                if (quiet[i_now] + 6 > lev[i_now]) quiet[i_now] = floor_lv;    // never heard it silent
                listen_at(ch_freq(c), c);
                gated = true;
                ui_redraw();
                return;
            }
            base[i_now] = lev[i_now];                     // just noisy here: remember it
            radio_sweep_bw(1250);
        }
        if (++i_now >= list_n) { i_now = 0; floor_lv = find_floor(list_n); ui_redraw(); return; }
    }
}

static void r_key(uint8_t k, uint8_t ev)
{
    if (k == K_EXIT) { if (listening && ev == EV_TAP) r_stop_listen(); else ui_go(&scr_home); return; }
    if (k <= K_3 && ev == EV_TAP) { if (listening) listen_stop(); cfg.list = k; store_dirty(); r_build(); radio_sweep_bw(1250); floor_lv = 0; return; }
    if (!list_n) return;
    const uint8_t ch = list[cursor];
    if (k == K_UP || k == K_DOWN) {
        if (ev == EV_LONG) return;
        cursor = k == K_UP ? (cursor + 1) % list_n : (cursor + list_n - 1) % list_n;
        if (listening) listen_at(ch_freq(list[cursor]), list[cursor]);
        return;
    }
    if (k == K_MENU && ev == EV_LONG) { ch_load(ch, &vfo[cfg.cur]); store_dirty(); ui_go(&scr_home); return; }
    if (ev != EV_TAP) return;
    if (k == K_MENU) { if (listening) { held = false; r_stop_listen(); } else { held = true; listen_at(ch_freq(ch), ch); } }
    if (k == K_STAR) {
        skip[ch >> 3] ^= 1 << (ch & 7);
        ui_toast(skipped(ch) ? "Channel skipped" : "Channel back");
        if (listening) r_stop_listen();
    }
    if (k == K_F) { held ^= 1; ui_toast(held ? "Holding channel" : "Moves on by itself"); }
}

static void r_draw(void)
{
    char b[16];
    ui_status(listening ? "LISTENING" : "RADAR");
    if (!list_n) { gfx_center(28, "No channels here"); gfx_center(40, "0-3 picks a list"); return; }
    const uint8_t ch = list[cursor];
    s_pad(b, ch + 1, 3);
    int x = gfx_small(0, 13, b) + 2;
    gfx_text(x, 10, ch_name(ch)[0] ? ch_name(ch) : "Channel");
    s_freq(b, ch_freq(ch), 4);
    gfx_right(127, 10, b);
    if (listening) live_meter(21);
    uint8_t m = 0;
    for (int i = 0; i < list_n; i++) if (lev[i] > quiet[i] + m) m = lev[i] - quiet[i];
    bars(list_n, listening ? 29 : 20, listening ? 24 : 33, floor_lv + clampi(m, 24, 90), quiet);
    const int x0 = cursor * 128 / list_n, x1 = clampi((cursor + 1) * 128 / list_n, x0 + 2, 128);
    gfx_box(x0, 55, x1 - x0 - (list_n <= 42), 2, SET);
    char *p = s_str(b, "List ");
    if (cfg.list) s_int(p, cfg.list); else s_str(p, "all");
    gfx_small(0, 58, b);
    gfx_small_right(127, 58, held ? "HOLD" : "* skip  F hold");
}

const screen_t scr_radar = {r_enter, sweep_leave, r_key, r_tick, r_draw};
