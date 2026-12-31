// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "ui.h"
#include "battery.h"
#include "link.h"
#include "msg.h"
#include "radio.h"
#include "store.h"
#include "util.h"
#include "version.h"

static const screen_t *cur = &scr_home;
static bool     dirty = true, lit;
static uint32_t drawn_at, toast_until, light_at;
static const char *toast;

heard_t diary[DIARY_N];
uint8_t diary_n;

void ui_redraw(void) { dirty = true; }

void ui_light(void)
{
    light_at = hal_ms();
    if (!lit && cfg.light) { lit = true; hal_backlight(cfg.bright); }
}

static void light_tick(void)
{
    static const uint8_t secs[6] = {0, 5, 10, 20, 60, 0};
    if (lit && (cfg.light == 0 || (cfg.light < 5 && hal_ms() - light_at > secs[cfg.light] * 1000u))) {
        lit = false;
        hal_backlight(0);
    }
}

void ui_toast(const char *s) { toast = s; toast_until = hal_ms() + 1400; dirty = true; }

void ui_go(const screen_t *s)
{
    if (s == cur) return;
    if (cur->leave) cur->leave();
    cur = s;
    if (s->enter) s->enter();
    dirty = true;
}

uint8_t ui_screen_id(void)
{
    static const screen_t *const all[] = {&scr_home, &scr_palette, &scr_spectrum, &scr_radar, &scr_msg, &scr_diary, &scr_find, &scr_fm, &scr_edit, &scr_about, &scr_pick, &scr_aprs};
    for (unsigned i = 0; i < N_OF(all); i++) if (all[i] == cur) return i;
    return 0;
}

int list_top(int top, int sel, int count, int rows, int dir)
{
    if (dir > 0 && sel - top > rows / 2) top = sel - rows / 2;
    if (dir < 0 && sel - top < (rows - 1) / 2) top = sel - (rows - 1) / 2;
    if (sel < top) top = sel;
    if (sel >= top + rows) top = sel - rows + 1;
    return clampi(top, 0, count > rows ? count - rows : 0);
}

int list_bar(int y, int h, int top, int count, int rows)
{
    if (count <= rows) return 128;
    const int len = clampi(h * rows / count, 5, h);
    for (int i = y; i < y + h; i += 2) gfx_px(126, i, SET);
    gfx_box(125, y + (h - len) * top / (count - rows), 3, len, SET);
    return 124;
}

char *s_smeter(char *p, int16_t d)
{
    // IARU region 1 above 30 MHz: S9 = -93 dBm, 6 dB per unit
    if (d >= -93) {
        p = s_str(p, "S9");
        const int over = (d + 93) / 10 * 10;
        if (over) { *p++ = '+'; p = s_int(p, over); }
        return p;
    }
    const int s = 9 - (-93 - d + 5) / 6;
    *p++ = 'S';
    return s_int(p, s < 0 ? 0 : s);
}

void ui_status(const char *title)
{
    char b[16];
    const int w = gfx_small_width(title);
    gfx_small(2, 1, title);
    gfx_box(0, 0, w + 4, 7, XOR);
    int x = 127;
    const uint8_t pc = battery_percent();
    if (!battery_low() || hal_ms() / 500 & 1) {         // blinks when it needs charging
        gfx_box(x - 12, 1, 12, 5, SET);
        gfx_box(x - 11, 2, 10, 3, CLR);
        gfx_box(x - 11, 2, (pc * 10 + 50) / 100, 3, SET);
        gfx_box(x, 2, 1, 3, SET);
    }
    x -= 15;
    s_int(b, pc);
    if (battery_charging()) s_str(b, "+");
    gfx_small_right(x, 1, b);
    x -= gfx_small_width(b) + 4;
    if (msg_unread) {                                   // envelope
        gfx_box(x - 8, 1, 9, 5, SET);
        gfx_px(x - 7, 2, CLR); gfx_px(x - 6, 3, CLR); gfx_px(x - 5, 3, CLR); gfx_px(x - 4, 4, CLR);
        gfx_px(x - 3, 3, CLR); gfx_px(x - 2, 3, CLR); gfx_px(x - 1, 2, CLR);
        x -= 12;
    }
    if (cfg.lock) { gfx_box(x - 4, 3, 5, 3, SET); gfx_box(x - 3, 1, 3, 1, SET); gfx_px(x - 3, 2, SET); gfx_px(x - 1, 2, SET); x -= 8; }
    if (link_active()) { gfx_small_right(x, 1, "PC"); x -= gfx_small_width("PC") + 4; }
    if (ext.vox) { gfx_small_right(x, 1, "VOX"); x -= gfx_small_width("VOX") + 4; }
    if (cfg.dual) { gfx_small_right(x, 1, "A+B"); x -= gfx_small_width("A+B") + 4; }
}

static void draw(void)
{
    dirty = false;
    drawn_at = hal_ms();
    gfx_clear();
    cur->draw();
    if (toast) {
        const int w = gfx_width(toast) + 12, x = (128 - w) / 2;
        gfx_box(x - 1, 23, w + 2, 17, CLR);
        gfx_box(x, 24, w, 15, SET);
        gfx_box(x + 1, 25, w - 2, 13, CLR);
        gfx_text(x + 6, 27, toast);
    }
    hal_lcd(fb);
    link_mirror(fb);
}
void ui_draw_now(void) { draw(); }

void ui_message_arrived(void)
{
    ui_light();
    dirty = true;
    if (cur == &scr_msg) msg_unread = 0; else ui_toast("New message");
    if (cfg.beep & 1) { radio_beep(880, 80); radio_beep(1320, 120); }
}

void diary_feed(uint32_t f, uint8_t ch, int16_t dbm, bool open)
{
    static bool was;
    static uint32_t since;
    const uint32_t now = hal_ms();
    if (open && (!was || diary[0].f != f)) {
        int i = 0;
        while (i < diary_n && !(diary[i].f == f && now - diary[i].at < 60000)) i++;   // same conversation
        heard_t h = {f, now, 0, dbm, ch};
        if (i < diary_n) { h.dur = diary[i].dur; h.peak = diary[i].peak; }
        else if (diary_n < DIARY_N) diary_n++;
        else i = DIARY_N - 1;
        memmove(&diary[1], &diary[0], i * sizeof(heard_t));
        diary[0] = h;
        since = now;
    }
    if (open) {
        diary[0].at = now;
        diary[0].dur += now - since;
        since = now;
        if (dbm > diary[0].peak) diary[0].peak = dbm;
    }
    was = open;
}

static const char *const why[] = {"", "TX not allowed", "TX is FM only", "Low battery", "Channel busy", "PC is writing"};
static bool     voxing;               // this transmission was started by voice
static uint32_t noisy_at;             // when our own speaker last made a sound

// The answer goes where the call came from, and the conversation stays there.
static uint8_t talk(void)
{
    if (radio_answering()) { cfg.cur = rxv; store_dirty(); }
    return radio_tx_start();
}

static void vox_tick(void)
{
    static const uint16_t hold[3] = {500, 1000, 2000};
    static uint32_t voice_at;
    static bool armed;
    const uint32_t now = hal_ms();
    if (radio_state != RS_TX) voxing = false;
    if (!ext.vox) return;
    if (voxing) {
        if (radio_voice()) voice_at = now;
        else if (now - voice_at > hold[ext.vox_hold]) { radio_tx_stop(); voxing = false; dirty = true; }
        return;
    }
    if (radio_state != RS_IDLE) noisy_at = now;
    // only on the main screen, and never because the radio heard itself
    if (cur != &scr_home || cfg.lock || fm_playing() || msg_busy() || now - noisy_at < 700) { armed = false; return; }
    if (!radio_voice()) { armed = true; return; }
    if (!armed) return;
    armed = false;
    ui_light();
    const uint8_t e = talk();
    if (e) ui_toast(why[e]);
    else { voxing = true; voice_at = hal_ms(); }
    dirty = true;
}

static void ptt_edge(bool on)
{
    ui_light();
    if (on && voxing) { voxing = false; return; }         // the key takes over a transmission started by voice
    if (!on) { radio_tx_stop(); dirty = true; return; }
    if (radio_owned) { ui_go(&scr_home); return; }        // leave the sweep first, transmit on the next press
    const uint8_t e = talk();
    if (e) ui_toast(why[e]);
    if (cur != &scr_msg) ui_go(&scr_home);
    dirty = true;
}

// Counts down the last seconds of the transmission time limit, on the screen and with the light.
static void limit_tick(void)
{
    static char b[16];
    static uint8_t shown;
    if (radio_state != RS_TX) {
        if (shown && keys_ptt()) ui_toast("TX time limit");
        if (shown && lit) hal_backlight(cfg.bright);
        shown = 0;
        return;
    }
    const int32_t left = (int32_t)(cfg.tot * 60000u - (hal_ms() - radio_tx_since)) / 1000 + 1;
    if (left > 10 || left < 1 || left == shown) return;
    shown = left;
    s_str(s_int(s_str(b, "TX ends in "), left), " s");
    ui_toast(b);
    if (lit) hal_backlight(left & 1 ? cfg.bright : 1);
}

// Says so when the battery is nearly empty, and again every five minutes. Transmitting pulls
// the voltage down, so it is not judged until a while after that.
static void battery_warn(void)
{
    static uint32_t tx_at, warned_at;
    const uint32_t now = hal_ms();
    if (radio_state == RS_TX) tx_at = hal_stamp();
    if (!battery_low() || radio_state == RS_TX || radio_state == RS_RX || msg_busy() || (tx_at && now - tx_at < 10000)) return;
    if (warned_at && now - warned_at < 300000) return;
    warned_at = hal_stamp();
    ui_toast("Battery low");
    if (cfg.beep & 1 && !radio_owned && !fm_playing()) { radio_wake(); radio_beep(880, 120); radio_beep(587, 200); }
}

void ui_init(void)
{
    msg_init();
    ui_light();
    gfx_scaled((128 - 2 * gfx_width(NAME)) / 2, 14, NAME, 2);
    gfx_center(36, VERSION_NUMBER);
    gfx_center(52, COPYRIGHT);
    hal_lcd(fb);
    hal_delay_ms(1200);
}

void ui_tick(void)
{
    static bool ptt;
    static uint32_t bat_at, feed_at;
    uint8_t k, ev;
    const uint32_t now = hal_ms();

    if (keys_ptt() != ptt) { ptt = !ptt; ptt_edge(ptt); }
    const uint8_t click = keys_click();
    if (click) noisy_at = now;
    if (click && cfg.beep & 2 && !cfg.lock) radio_click(click == 2 ? 1500 : 1000);
    while (keys_next(&k, &ev)) {
        ui_light();
        radio_wake();
        dirty = true;
        if (cfg.lock && !(k == K_F && ev == EV_LONG)) { if (ev == EV_TAP) ui_toast("Hold F to unlock"); continue; }
        if (k == K_F && ev == EV_LONG && (cur == &scr_home || cfg.lock)) {
            cfg.lock ^= 1;
            ui_toast(cfg.lock ? "Keys locked" : "Unlocked");
            store_dirty();
            continue;
        }
        if (radio_state == RS_TX) { if (k == K_SIDE1 && ev == EV_TAP) radio_tone(1750, 500); continue; }
        cur->key(k, ev);
    }
    vox_tick();
    limit_tick();
    if (cur->tick) cur->tick();
    if (!radio_owned && now - feed_at >= 100) {
        feed_at = now;
        diary_feed(radio_rx_freq(&vfo[rxv]), vfo[rxv].ch, radio_level, radio_state == RS_RX && !radio_monitor);
    }
    if (radio_state == RS_RX && !radio_monitor) ui_light();
    if (now - bat_at >= 500) { bat_at = now; battery_tick(); battery_warn(); dirty = true; }
    if (toast && (int32_t)(now - toast_until) > 0) { toast = 0; dirty = true; }
    light_tick();
    if (dirty && now - drawn_at >= 40) draw();
}
