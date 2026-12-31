// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Main screen, in two layouts to choose from.
#include "battery.h"
#include "msg.h"
#include "options.h"
#include "radio.h"
#include "ui.h"
#include "util.h"

#define V (vfo[cfg.cur])

static uint8_t  ribbon[128];          // height 0..10, bit 7 = squelch was open
static uint32_t rib_at;
static uint8_t  rib_max;
static uint8_t  naming_ch;

static void to_vfo(uint8_t ch) { if (ch_load(ch, &V)) { radio_retune(); store_dirty(); } }

static void tune(int8_t dir)
{
    if (V.ch != CH_NONE) { const uint8_t n = ch_next(V.ch, dir); if (n != CH_NONE) to_vfo(n); return; }
    const uint16_t st = step_table[V.step];
    uint32_t f = V.rx;
    if (st == 833) { const uint32_t n = (f * 3u + 1250) / 2500 + dir; f = (n * 2500 + 1) / 3; }   // exact 8.33 kHz grid
    else { const uint32_t r = f % st; f = r ? f - r + (dir > 0 ? st : 0) : f + dir * st; }
    if (!radio_freq_ok(f)) return;
    V.rx = f;
    radio_retune();
    store_dirty();
}

static void toggle_memory(void)
{
    if (V.ch != CH_NONE) { V.ch = CH_NONE; V.name[0] = 0; ui_toast("Frequency mode"); }
    else {
        const int c = ch_find(V.rx);
        const uint8_t n = c >= 0 ? c : ch_next(CH_MAX - 1, 1);
        if (n == CH_NONE) { ui_toast("No channels"); return; }
        ch_load(n, &V);
        ui_toast("Channel mode");
    }
    radio_retune();
    store_dirty();
}

static void h_key(uint8_t k, uint8_t ev)
{
    if (k <= K_9 && ev == EV_TAP) { palette_open(k); return; }
    if (ev == EV_LONG) switch (k) {
        case K_0: ui_go(&scr_fm); return;
        case K_1: ui_go(&scr_diary); return;
        case K_2: cfg.dual ^= 1; radio_retune(); store_dirty(); ui_toast(cfg.dual ? "Dual watch on" : "Dual watch off"); return;
        case K_3: toggle_memory(); return;
        case K_4: ui_go(&scr_find); return;
        case K_5: ui_go(&scr_spectrum); return;
        case K_6: pick_open(O_PWR, &scr_home); return;
        case K_7: ui_go(&scr_radar); return;
        case K_8: opt_set(O_REV, !V.rev); ui_toast(V.rev ? "Reverse on" : "Reverse off"); return;
        case K_9: ui_go(&scr_msg); return;
        case K_SIDE1: { static bool on; on = !on; hal_torch(on); return; }
        case K_SIDE2: ui_go(&scr_msg); return;
        case K_MENU: ui_go(&scr_diary); return;
        case K_STAR: ui_go(&scr_spectrum); return;
    }
    if ((k == K_UP || k == K_DOWN) && ev != EV_LONG) { tune(k == K_UP ? 1 : -1); return; }
    if (ev != EV_TAP) return;
    switch (k) {
        case K_MENU: palette_open(K_NONE); break;
        case K_EXIT: cfg.cur ^= 1; radio_retune(); store_dirty(); break;
        case K_STAR: ui_go(&scr_radar); break;
        case K_F: toggle_memory(); break;
        case K_SIDE1: radio_monitor ^= 1; break;
        case K_SIDE2: ui_go(&scr_diary); break;
    }
}

static void h_tick(void)
{
    const uint32_t now = hal_ms();
    if (radio_state == RS_IDLE || radio_state == RS_RX) {
        // measured from the quietest level lately, so a noisy place still gives a flat line
        static int16_t quiet = -100;
        static uint32_t f0, up_at;
        const uint32_t f = radio_rx_freq(&vfo[rxv]);
        if (f != f0) { f0 = f; quiet = radio_level; }
        if (radio_level < quiet) quiet = radio_level;
        else if (now - up_at > 5000 && radio_state == RS_IDLE) { up_at = now; quiet++; }
        const uint8_t h = clampi((radio_level - quiet - 4) / 4, 0, 10);
        if (h > (rib_max & 0x7F)) rib_max = h | (rib_max & 0x80);
        if (radio_state == RS_RX) rib_max |= 0x80;
    }
    if (now - rib_at < 500) return;
    rib_at = now;
    memmove(ribbon, ribbon + 1, 127);
    ribbon[127] = rib_max;
    rib_max = 0;
    ui_redraw();
}

static const char *title_of(const vfo_t *v, char *b)       // the name if there is one, else the frequency
{
    if (v->ch == CH_NONE) s_freq(b, radio_rx_freq(v), 3);
    else if (v->name[0]) s_str(b, v->name);
    else s_pad(s_str(b, "CH "), v->ch + 1, 3);
    return b;
}

// One strip for what matters now: microphone while talking, a meter while receiving,
// the last minute of signal while waiting. Eight pixels tall, y is the bottom row.
static void strip(int y)
{
    const bool tx = radio_state == RS_TX;
    if (tx || radio_state == RS_RX) {
        const int n = tx ? clampi((bk_read(0x64) & 0x7FFF) / 60, 0, 32) : clampi((radio_level + 141) / 3, 0, 32);
        for (int i = 0; i < 32; i++) {
            const int h = tx || i < 16 ? 5 : 7;                          // taller above S9
            if (i < n) gfx_box(i * 4, y + 1 - h, 3, h, SET); else gfx_box(i * 4, y, 3, 1, SET);
        }
        return;
    }
    for (int i = 0; i < 128; i++) {
        const int h = clampi(ribbon[i] & 0x7F, 0, 7);
        if (ribbon[i] & 0x80) gfx_box(i, y - clampi(h, 3, 7), 1, clampi(h, 3, 7), SET);
        else if (h > 1) gfx_px(i, y - h, SET);
    }
    gfx_box(0, y, 128, 1, SET);
}

static void talk_time(char *b)
{
    const uint32_t s = (hal_ms() - radio_tx_since) / 1000;
    char *p = s_int(b, s / 60);
    *p++ = ':';
    s_pad(p, s % 60, 2);
}

// Status bar: which VFO and channel, or what is going on, plus marks for anything unusual that is set.
static void home_status(void)
{
    char b[24], *p;
    if (radio_state == RS_TX) { p = s_str(b, "TRANSMIT "); talk_time(p); }
    else if (radio_state == RS_RX) { p = s_str(b, radio_monitor ? "MONITOR " : "RECEIVE "); s_smeter(p, radio_level); }
    else if (radio_answering()) s_str(b, cfg.cur ? "REPLY A" : "REPLY B");
    else {
        p = s_str(b, cfg.cur ? "B" : "A");
        if (V.ch != CH_NONE) { *p++ = ' '; p = s_int(p, V.ch + 1); }
        if (V.mod != MOD_FM) p = s_str(p, V.mod == MOD_AM ? " AM" : " USB");
        if (V.rx_type || V.tx_type) p = s_str(p, " TONE");
        if (V.dir) p = s_str(p, V.rev ? " REV" : V.dir == 1 ? " +" : " -");
    }
    ui_status(b);
}

static void last_heard(int y)
{
    char b[32], *p;
    if (!diary_n) return;
    const heard_t *h = &diary[0];
    if (h->ch != CH_NONE && ch_name(h->ch)[0]) s_str(b, ch_name(h->ch)); else s_freq(b, h->f, 3);
    gfx_small(0, y, b);
    p = s_age(b, hal_ms() - h->at);
    s_str(p, " ago");
    gfx_small_right(127, y, b);
}

// Focus: the channel and nothing else. The other VFO shows up only when it is being watched.
static void draw_focus(void)
{
    char b[24];
    const bool other = (rxv != cfg.cur && radio_state == RS_RX) || radio_answering(), busy = radio_state == RS_RX || radio_state == RS_TX;
    const vfo_t *v = &vfo[other ? !cfg.cur : cfg.cur];
    const uint32_t f = radio_state == RS_TX ? radio_tx_freq(v) : radio_rx_freq(v);
    if (v->ch == CH_NONE) s_freq(b, f, 5); else title_of(v, b);
    const int w = gfx_width(b), k = w * 2 <= 126 ? 2 : 1;
    gfx_scaled((128 - w * k) / 2, k == 2 ? 13 : 16, b, k);
    if (v->ch != CH_NONE) s_str(s_freq(b, f, 5), " MHz");
    else if (radio_state == RS_TX || other) s_str(b, "MHz");
    else opt_text(O_STEP, s_str(b, "step "));
    gfx_center(33, b);
    if (busy) gfx_box(0, 9, 128, 34, XOR);                              // somebody is talking: impossible to miss
    strip(53);
    if (!busy) last_heard(58);
    else if (other) gfx_small(0, 58, cfg.cur ? "on VFO A" : "on VFO B");
}

// A/B: an accordion. A is always above B; the selected one opens with its details,
// each in a fixed place, and the other folds into one line.
static void tone_slot(char *b, const vfo_t *v)
{
    const bool same = v->rx_type == v->tx_type && v->rx_code == v->tx_code;
    if (!v->rx_type && !v->tx_type) s_str(b, "no tone");
    else if (same) opt_label(O_RXT, opt_index(O_RXT), s_str(b, "T "));
    else if (!v->rx_type) opt_label(O_TXT, opt_index(O_TXT), s_str(b, "tx "));
    else if (!v->tx_type) opt_label(O_RXT, opt_index(O_RXT), s_str(b, "rx "));
    else s_str(b, "2 tones");
}

static void open_card(int y)
{
    enum { C1 = 14, C2 = 53, C3 = 92 };                  // detail columns
    char b[24], *p;
    const vfo_t *v = &V;
    const bool tx = radio_state == RS_TX, rx = radio_state == RS_RX && rxv == cfg.cur;
    const char tab[2] = {'A' + cfg.cur, 0};

    if (v->ch == CH_NONE) gfx_text(C1, y + 1, "VFO");
    else {
        gfx_text(C1, y + 1, title_of(v, b));
        s_int(s_str(b, "CH "), v->ch + 1);
        gfx_small_right(126, y + 3, b);
    }
    s_freq(b, tx ? radio_tx_freq(v) : radio_rx_freq(v), 5);
    gfx_mid(C1, y + 10, b);
    if (tx) talk_time(b); else s_smeter(b, rxv == cfg.cur ? radio_level : -141);
    char *plus = strchr(b, '+');
    if (plus) { gfx_small_right(126, y + 17, plus); *plus = 0; }
    if (tx || rxv == cfg.cur) gfx_right(126, y + 10, b);
    if (tx || rx) gfx_box(11, y, 117, 23, XOR);

    opt_text(O_MOD, b);  gfx_small(C1, y + 25, b);
    opt_text(O_BW, b);   gfx_small(C2, y + 25, b);
    opt_text(O_PWR, b);  gfx_small(C3, y + 25, b);
    tone_slot(b, v);     gfx_small(C1, y + 32, b);
    if (!v->dir) s_str(b, "simplex");
    else if (v->rev) s_str(b, "reverse");
    else { b[0] = v->dir == 1 ? '+' : '-'; s_freq(b + 1, v->offset, 3); }
    gfx_small(C2, y + 32, b);
    if (v->ch == CH_NONE) opt_label(O_STEP, opt_index(O_STEP), s_str(b, "step "));
    else {
        p = s_str(b, v->lists ? "list" : "no list");
        for (int i = 0; i < 3; i++) if (v->lists >> i & 1) { *p++ = ' '; *p++ = '1' + i; *p = 0; }
    }
    const int w = gfx_small_width(b);
    gfx_small(C3 + w > 126 ? 126 - w : C3, y + 32, b);

    gfx_text(2, y + 15, tab);
    gfx_box(0, y, 10, 38, XOR);
}

static void folded_card(int i, int y)
{
    char b[24];
    const vfo_t *v = &vfo[i];
    const char tab[2] = {'A' + i, 0};
    gfx_text(2, y + 1, tab);
    s_freq(b, radio_rx_freq(v), 3);
    if (v->ch == CH_NONE) gfx_text(14, y + 1, "VFO"); else gfx_text(14, y + 1, title_of(v, b));
    s_freq(b, radio_rx_freq(v), 3);
    if (rxv == i && radio_state == RS_RX) s_smeter(b, radio_level);
    gfx_right(126, y + 1, b);
    if (rxv == i && radio_state == RS_RX) gfx_box(11, y, 117, 11, XOR);
}

static void draw_cards(void)
{
    if (cfg.cur == 0) { open_card(8); folded_card(1, 46); }
    else { folded_card(0, 8); open_card(19); }
    strip(63);
}

static void h_draw(void)
{
    if (cfg.home == 1) {                                  // the card already says which channel and how strong
        ui_status(radio_state == RS_TX ? "TRANSMIT" : radio_state == RS_RX ? radio_monitor ? "MONITOR" : "RECEIVE" : radio_answering() ? cfg.cur ? "REPLY A" : "REPLY B" : "STANDBY");
        draw_cards();
    } else { home_status(); draw_focus(); }
}

static void naming_done(void) { ch_save(naming_ch, &V); store_dirty(); ui_toast("Channel saved"); }

void home_save_channel(bool rename)
{
    static char title[16];
    if (rename && V.ch == CH_NONE) { ui_toast("Not a channel"); return; }
    naming_ch = V.ch != CH_NONE ? V.ch : ch_free();       // a frequency never replaces a channel
    if (naming_ch == CH_NONE) { ui_toast("Memory full"); return; }
    s_int(s_str(title, rename ? "RENAME CH " : "SAVE AS CH "), naming_ch + 1);
    edit_open(title, V.name, NAME_LEN, naming_done);
}

const screen_t scr_home = {0, 0, h_key, h_tick, h_draw};
