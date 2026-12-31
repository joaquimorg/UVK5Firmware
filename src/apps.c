// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Messages, diary, text editor, frequency finder, broadcast FM and about.
#include "battery.h"
#include "dcs.h"
#include "msg.h"
#include "radio.h"
#include "ui.h"
#include "util.h"
#include "version.h"

// --- multi-tap input -----------------------------------------------------------------

// Capitals only: easier to read on this display, and all the V1.0 messenger can show.
static const char *const taps[10] = {" 0", ".,?!-/:()1", "ABC2", "DEF3", "GHI4", "JKL5", "MNO6", "PQRS7", "TUV8", "WXYZ9"};
enum { TAP_MS = 1000 };

bool input_pending(const input_t *in) { return in->last != K_NONE && hal_ms() - in->at < TAP_MS; }

void input_key(input_t *in, uint8_t k, uint8_t ev)
{
    uint8_t n = strlen(in->buf);
    if (k == K_STAR && ev == EV_TAP) { in->numbers = !in->numbers; in->last = K_NONE; return; }
    if (k == K_F) { if (ev == EV_LONG) in->buf[0] = 0; else if (n && ev == EV_TAP) in->buf[n - 1] = 0; in->last = K_NONE; return; }
    if (k > K_9 || ev == EV_REP) return;
    char c;
    if (ev == EV_LONG || in->numbers) c = '0' + k, in->last = K_NONE;
    else {
        const bool again = k == in->last && input_pending(in);
        in->idx = again ? (in->idx + 1) % strlen(taps[k]) : 0;
        if (again && n) in->buf[--n] = 0;
        if (n >= in->max) return;
        c = taps[k][in->idx];
        in->last = k;
        in->at = hal_ms();
    }
    if (n >= in->max) return;
    in->buf[n] = c;
    in->buf[n + 1] = 0;
}

// What the key just pressed can give: one box per character, the chosen one solid,
// over a line that shrinks until the choice is final.
static void draw_keys(const input_t *in, int y)
{
    if (!input_pending(in)) return;
    const char *t = taps[in->last];
    const int n = strlen(t), cell = n > 5 ? 12 : 17, w = n * cell + 1, x0 = (128 - w) / 2;
    gfx_box(0, y - 1, 128, 17, CLR);
    for (int i = 0; i < n; i++) {
        const char s[2] = {t[i], 0};
        const int x = x0 + i * cell;
        gfx_box(x, y, cell + 1, 11, SET);
        gfx_box(x + 1, y + 1, cell - 1, 9, CLR);
        if (t[i] == ' ') gfx_box(x + 5, y + 6, cell - 9, 2, SET);
        else gfx_text(x + (cell + 1 - gfx_width(s)) / 2, y + 2, s);
        if (i == in->idx) gfx_box(x + 1, y + 1, cell - 1, 9, XOR);
    }
    gfx_box(x0, y + 12, w - w * (hal_ms() - in->at) / TAP_MS, 2, SET);
}

static void draw_input(input_t *in, int y)
{
    char b[16];
    const int w = gfx_width(in->buf), x0 = w > 104 ? 104 - w : 2;
    const int x = gfx_text(x0, y + 2, in->buf);
    if (input_pending(in)) {
        const char s[2] = {in->buf[strlen(in->buf) - 1], 0};
        const int cw = s[0] == ' ' ? 4 : gfx_width(s);
        gfx_box(x - cw - 1, y + 10, cw, 2, SET);
    } else if (hal_ms() / 500 & 1) gfx_box(x, y + 2, 1, 7, SET);
    gfx_box(107, y, 21, 12, CLR);
    gfx_small_right(127, y, in->numbers ? "123" : "ABC");
    s_int(b, in->max - strlen(in->buf));
    gfx_small_right(127, y + 6, b);
    gfx_box(0, y - 1, 128, 1, SET);
}

// --- text editor ----------------------------------------------------------------------

static input_t ed;
static char ed_buf[40], *ed_dst;
static const char *ed_title;
static const screen_t *ed_back;
static void (*ed_done)(void);

void edit_open(const char *t, char *buf, uint8_t max, void (*done)(void))
{
    ed_title = t; ed_dst = buf; ed_done = done;
    strcpy(ed_buf, buf);
    ed = (input_t){ed_buf, max, K_NONE, 0, false, 0};
    ed_back = &scr_home;
    ui_go(&scr_edit);
}
void edit_back(const screen_t *s) { ed_back = s; }
static void e_key(uint8_t k, uint8_t ev)
{
    if (k == K_EXIT && ev == EV_TAP) ui_go(ed_back);
    else if (k == K_MENU && ev == EV_TAP) { strcpy(ed_dst, ed_buf); ed_done(); ui_go(ed_back); }
    else input_key(&ed, k, ev);
}
static void e_draw(void)
{
    ui_status(ed_title);
    draw_input(&ed, 26);
    gfx_box(0, 38, 128, 1, SET);
    if (input_pending(&ed)) { draw_keys(&ed, 44); return; }
    gfx_small(0, 47, ed_title[1] == 'O' ? "MENU send    F erase" : "MENU save    F erase");      // "TO ..."
    gfx_small(0, 57, "* numbers    EXIT cancel");
}
const screen_t scr_edit = {0, 0, e_key, ui_redraw, e_draw};

// --- messages --------------------------------------------------------------------------

static char    compose[MSG_TEXT + 1];
static input_t in_msg = {compose, MSG_TEXT, K_NONE, 0, false, 0};
static uint8_t m_scroll, m_quick;
static const char *const quick[] = {"OK", "ON MY WAY", "WHERE ARE YOU?", "CALL ME", "ALL GOOD?", "THANKS, 73"};

static void m_enter(void) { msg_unread = 0; m_scroll = 0; m_quick = 0; }

static void m_key(uint8_t k, uint8_t ev)
{
    if (k == K_EXIT) { if (ev == EV_TAP) ui_go(&scr_home); return; }
    if (k == K_MENU && ev != EV_REP) {
        const char *busy = radio_tx_allowed(radio_tx_freq(&vfo[cfg.cur])) ? "Could not send" : "TX not allowed";
        if (ev == EV_LONG) { if (!msg_ping()) ui_toast(busy); }
        else if (compose[0]) { if (msg_send(compose)) { compose[0] = 0; m_scroll = 0; } else ui_toast(busy); }
        else if (msg_log[m_scroll].flags & MF_MINE && !(msg_log[m_scroll].flags & (MF_PING | MF_ACKED))) strcpy(compose, msg_log[m_scroll].text);
        return;
    }
    if (k == K_UP && ev != EV_LONG) { if (m_scroll + 1 < MSG_KEEP && msg_log[m_scroll + 1].flags) m_scroll++; return; }
    if (k == K_DOWN && ev != EV_LONG) {
        if (m_scroll) m_scroll--;
        else { strcpy(compose, quick[m_quick]); m_quick = (m_quick + 1) % N_OF(quick); }     // ready-made answers
        return;
    }
    input_key(&in_msg, k, ev);
}

// Splits text at spaces into lines of at most w pixels; returns the line count.
static uint8_t wrap(const char *s, int w, char out[3][MSG_TEXT + 1])
{
    uint8_t n = 0;
    while (*s && n < 3) {
        int len = 0, cut = 0;
        while (s[len]) {
            memcpy(out[n], s, len + 1);
            out[n][len + 1] = 0;
            if (gfx_width(out[n]) > w) break;
            len++;
            if (s[len] == ' ' || !s[len]) cut = len;
        }
        if (!cut) cut = len;
        out[n][cut] = 0;
        s += cut;
        while (*s == ' ') s++;
        n++;
    }
    return n;
}

static void m_draw(void)
{
    char b[40], lines[3][MSG_TEXT + 1], *p;
    p = s_freq(b, radio_tx_freq(&vfo[cfg.cur]), 3);
    ui_status(radio_state == RS_TX ? "SENDING" : "MESSAGES");
    int y = 51;
    if (!(msg_log[0].flags & MF_USED)) {
        gfx_center(16, "No messages");
        gfx_center(26, b);
        gfx_small((128 - gfx_small_width("Hold MENU: who is there?")) / 2, 40, "Hold MENU: who is there?");
    }
    for (int i = m_scroll; i < MSG_KEEP && msg_log[i].flags & MF_USED && y > 16; i++) {
        const msg_t *m = &msg_log[i];
        const bool mine = m->flags & MF_MINE;
        const uint8_t n = wrap(m->text, 104, lines);
        int w = 0;
        for (int j = 0; j < n; j++) if (gfx_width(lines[j]) > w) w = gfx_width(lines[j]);
        const int h = n * 9 + 1;
        y -= h;
        if (y < 14) break;
        const int x = mine ? 127 - w - 4 : 0;
        for (int j = 0; j < n; j++) gfx_text(x + 2, y + 1 + j * 9, lines[j]);
        if (mine) gfx_box(x, y, w + 4, h, XOR); else { gfx_box(x, y, 1, h, SET); }
        // header: who, how strong, how long ago, or what became of it
        p = b;
        if (!mine) { p = s_str(p, m->who); *p++ = ' '; p = s_str(s_int(p, -m->rssi), " dBm "); if (m->at) s_age(p, hal_ms() - m->at); }
        else if (m->flags & MF_ACKED) { p = s_str(p, m->who); if (m->rssi) { p = s_str(p, " heard you "); s_str(s_int(p, -m->rssi), " dBm"); } else s_str(p, " got it"); }
        else s_str(p, m->flags & MF_WAIT ? "waiting..." : "no answer");
        y -= 8;
        if (mine) gfx_small_right(127, y + 1, b); else gfx_small(0, y + 1, b);
    }
    gfx_box(0, 51, 128, 13, CLR);
    draw_input(&in_msg, 52);
    draw_keys(&in_msg, 35);
}
const screen_t scr_msg = {m_enter, 0, m_key, ui_redraw, m_draw};

// --- diary -------------------------------------------------------------------------------

static uint8_t d_sel;
static void d_enter(void) { d_sel = 0; }
static void d_key(uint8_t k, uint8_t ev)
{
    if (k == K_EXIT) { ui_go(&scr_home); return; }
    if (!diary_n) return;
    if ((k == K_UP || k == K_DOWN) && ev != EV_LONG) d_sel = clampi(d_sel + (k == K_DOWN ? 1 : -1), 0, diary_n - 1);
    if (k == K_F && ev == EV_LONG) { diary_n = 0; d_sel = 0; }
    if (k == K_MENU && ev == EV_TAP) {
        vfo_t *v = &vfo[cfg.cur];
        if (!ch_load(diary[d_sel].ch, v)) { vfo_defaults(v, diary[d_sel].f); }
        radio_retune(); store_dirty();
        ui_go(&scr_home);
    }
}
static void d_draw(void)
{
    char b[32], *p;
    ui_status("HEARD");
    if (!diary_n) { gfx_center(24, "Nothing heard yet"); gfx_center(36, "Still listening"); return; }
    const int top = clampi(d_sel - 1, 0, diary_n > 3 ? diary_n - 3 : 0);
    const int right = list_bar(10, 53, top, diary_n, 3) - 3;
    for (int i = 0; i < 3 && top + i < diary_n; i++) {
        const heard_t *h = &diary[top + i];
        const int y = 10 + i * 18;
        s_freq(b, h->f, 5);
        gfx_text(2, y + 1, h->ch != CH_NONE && ch_name(h->ch)[0] ? ch_name(h->ch) : b);
        p = s_age(b, hal_ms() - h->at);
        s_str(p, " ago");
        gfx_right(right, y + 1, b);
        s_freq(b, h->f, 5);
        gfx_small(2, y + 11, b);
        p = s_str(b, "for ");
        p = s_age(p, h->dur);
        p = s_str(p, "  ");
        s_smeter(p, h->peak);
        gfx_small_right(right, y + 11, b);
        if (top + i == d_sel) gfx_box(0, y, right + (right < 125 ? 2 : 3), 18, XOR);
    }
}
const screen_t scr_diary = {d_enter, 0, d_key, 0, d_draw};

// --- frequency finder ----------------------------------------------------------------------

static uint8_t  f_stage, f_hits, f_type, f_code;
static uint32_t f_freq, f_at, f_poll;

static void f_enter(void) { f_stage = f_hits = f_type = 0; f_freq = 0; radio_find_start(); }
static void f_leave(void) { radio_find_stop(); }
static void f_tick(void)
{
    uint32_t f;
    if (hal_ms() - f_poll < 210) return;
    f_poll = hal_ms();
    if (f_stage == 0 && radio_find_freq(&f)) {
        const uint32_t d = f > f_freq ? f - f_freq : f_freq - f;
        f_hits = d < 100 ? f_hits + 1 : 0;
        f_freq = f;
        if (f_hits >= 3) {
            const uint32_t g = f % 1250 < 100 || f % 1250 > 1150 ? 1250 : 625;       // nearest usual channel
            f_freq = (f + g / 2) / g * g;
            if (radio_freq_ok(f_freq)) { f_stage = 1; f_at = hal_ms(); radio_find_code_start(f_freq); } else f_hits = 0;
        }
    } else if (f_stage == 1) {
        if (radio_find_code(&f_type, &f_code) || hal_ms() - f_at > 5000) f_stage = 2;
    }
    ui_redraw();
}
static void f_key(uint8_t k, uint8_t ev)
{
    if (ev != EV_TAP) return;
    if (k == K_EXIT) ui_go(&scr_home);
    if (k == K_STAR) { f_leave(); f_enter(); }
    if (k == K_MENU && f_stage) {
        vfo_t *v = &vfo[cfg.cur];
        vfo_defaults(v, f_freq);
        v->rx_type = v->tx_type = f_type;
        v->rx_code = v->tx_code = f_code;
        store_dirty();
        ui_go(&scr_home);
    }
}
static void f_draw(void)
{
    static const char *const st[] = {"Transmit close to me", "Looking for a tone...", "MENU use   * again"};
    char b[16];
    ui_status("FIND FREQUENCY");
    if (f_stage) { s_freq(b, f_freq, 3); gfx_big(14, 16, b); }
    else for (int i = 0; i < 3; i++) {
        const int r = (hal_ms() / 100 + i * 10) % 30;
        gfx_box(64 - r * 2, 25, 1, 3, SET); gfx_box(64 + r * 2, 25, 1, 3, SET);
    }
    if (f_stage == 2) {
        if (!f_type) s_str(b, "No tone");
        else if (f_type == CODE_TYPE_CONTINUOUS_TONE) { char *p = s_int(b, CTCSS_Options[f_code] / 10); *p++ = '.'; s_str(s_pad(p, CTCSS_Options[f_code] % 10, 1), " Hz"); }
        else { const uint16_t d = DCS_Options[f_code]; b[0] = 'D'; b[1] = '0' + (d >> 6 & 7); b[2] = '0' + (d >> 3 & 7); b[3] = '0' + (d & 7); b[4] = 'N'; b[5] = 0; }
        gfx_center(40, b);
    }
    gfx_center(54, st[f_stage]);
}
const screen_t scr_find = {f_enter, f_leave, f_key, f_tick, f_draw};

// --- broadcast FM -----------------------------------------------------------------------------

static bool    fm_on;
static int8_t  fm_seek;
static uint32_t fm_at;

bool fm_playing(void) { return fm_on; }
static void fm_enter(void) { fm_on = true; fm_seek = 0; if (cfg.fm < 875 || cfg.fm > 1080) cfg.fm = 1000; hal_fm(cfg.fm); }
static void fm_step(int8_t d) { cfg.fm = cfg.fm + d > 1080 ? 875 : cfg.fm + d < 875 ? 1080 : cfg.fm + d; hal_fm(cfg.fm); store_dirty(); }
static void fm_tick(void)
{
    if (!fm_seek || hal_ms() - fm_at < 80) return;
    fm_at = hal_ms();
    if (hal_fm_locked()) { fm_seek = 0; ui_redraw(); return; }
    fm_step(fm_seek);
    ui_redraw();
}
static void fm_key(uint8_t k, uint8_t ev)
{
    if (k == K_EXIT) {                                   // tap keeps playing in the background, long turns it off
        if (ev != EV_TAP) { hal_fm(0); fm_on = false; }
        fm_seek = 0;
        ui_go(&scr_home);
        return;
    }
    if (k == K_0 && ev == EV_TAP) { hal_fm(0); fm_on = false; ui_go(&scr_home); return; }
    if (k == K_UP || k == K_DOWN) {
        const int8_t d = k == K_UP ? 1 : -1;
        if (ev == EV_LONG) { fm_seek = d; fm_step(d); fm_at = hal_ms(); }
        else if (ev == EV_TAP) { fm_seek = 0; fm_step(d); }
    }
}
static void fm_draw(void)
{
    char b[16], *p;
    ui_status("FM RADIO");
    p = s_int(b, cfg.fm / 10); *p++ = '.'; s_pad(p, cfg.fm % 10, 1);
    const int x = gfx_big(cfg.fm >= 1000 ? 28 : 40, 14, b);
    gfx_text(x + 3, 25, "MHz");
    for (int i = 0; i <= 41; i++) gfx_box(2 + i * 3, i % 10 == 5 ? 40 : 43, 1, i % 10 == 5 ? 6 : 3, SET);
    gfx_box(1 + (cfg.fm - 875) * 123 / 205, 37, 3, 10, SET);
    gfx_center(53, fm_seek ? "Seeking..." : "Hold: seek    0: off");
}
const screen_t scr_fm = {fm_enter, 0, fm_key, fm_tick, fm_draw};

// --- about --------------------------------------------------------------------------------------

static void a_key(uint8_t k, uint8_t ev) { (void)k; if (ev == EV_TAP) ui_go(&scr_home); }
static void a_draw(void)
{
    char b[28], *p;
    int n = 0;
    ui_status("ABOUT");
    gfx_text(0, 10, VERSION);
    const uint16_t mv = battery_mv();
    p = s_int(b, mv / 1000); *p++ = '.'; s_str(s_pad(p, mv % 1000 / 10, 2), " V");
    gfx_right(127, 10, b);
    for (int i = 0; i < CH_MAX; i++) n += ch_valid(i);
    s_int(s_str(b, "Channels "), n);
    gfx_text(0, 21, b);
    s_age(s_str(b, "Up "), hal_ms());
    gfx_right(127, 21, b);
    s_str(s_str(b, "Callsign "), cfg.call[0] ? cfg.call : "not set");
    gfx_text(0, 32, b);
    gfx_box(0, 45, 128, 1, SET);
    gfx_center(50, COPYRIGHT);
}
const screen_t scr_about = {0, 0, a_key, 0, a_draw};
