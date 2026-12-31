// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// The palette: one place to reach everything. Type digits and they are read at
// the same time as a frequency, a channel number and T9 letters, so 8-7-3 finds
// "TRE...", 1-4-5-5 offers 145.500 MHz and 7-7-8 finds Squelch.
#include "options.h"
#include "radio.h"
#include "ui.h"
#include "util.h"

void home_save_channel(bool rename);

enum { P_FREQ, P_CH, P_APP, P_OPT, P_ACT };
enum { ROWS = 5, PITCH = 11, TOP = 10 };       // a row holds capitals, tails and a margin on both sides
typedef struct { uint8_t type, id; } hit_t;

static char    q[10];
static uint8_t qn, sel, top, hits_n;
static uint8_t last_sel, last_top;       // where the browsing was left, until the radio is switched off
static hit_t   hits[96];
static uint32_t qfreq;

static const struct { const char *name; const screen_t *s; } apps[] = {
    {"Channel radar", &scr_radar}, {"Spectrum", &scr_spectrum}, {"Messages", &scr_msg}, {"Heard log", &scr_diary},
    {"Find frequency", &scr_find}, {"FM radio", &scr_fm}, {"APRS", &scr_aprs}, {"About", &scr_about},
};
static const char *const acts[] = {"Save channel", "Rename channel", "Delete channel", "My callsign", "My locator", "Swap A and B"};

static char t9(char c)
{
    if (c >= '0' && c <= '9') return c;
    if (c >= 'A' && c <= 'Z') c += 32;
    return c >= 'a' && c <= 'z' ? "22233344455566677778889999"[c - 'a'] : 0;
}

// Matches the query at the start of any word. Spaces and symbols are skipped.
static bool match(const char *s)
{
    bool start = true;
    while (*s) {
        const char *here = s;
        const char c = *s++;
        if (start && t9(c)) {
            const char *p = here;
            int i = 0;
            while (i < qn && *p) {
                const char d = t9(*p++);
                if (!d) continue;
                if (d != q[i]) break;
                i++;
            }
            if (i == qn) return true;
        }
        start = !t9(c);
    }
    return false;
}

// "1455" is 145.5 MHz; '*' types an explicit point for anything unusual.
static uint32_t parse_freq(void)
{
    uint32_t mhz = 0, frac = 0, w = 10000;
    int i = 0;
    const char *dot = strchr(q, '.');
    if (qn < 2 || (!dot && qn < 3)) return 0;
    const int m = dot ? dot - q : 3;
    for (; i < m && i < qn; i++) mhz = mhz * 10 + q[i] - '0';
    if (dot) i++;
    for (; i < qn && w; i++, w /= 10) frac += (q[i] - '0') * w;
    if (mhz > 1300) return 0;
    uint32_t f = mhz * 100000 + frac;
    if (qn - (dot != 0) - m == 3) {                      // 446006 means 446.00625: complete the 6.25 kHz grid
        const uint32_t g = (f + 624) / 625 * 625;
        if (g - f < 100) f = g;
    }
    return radio_freq_ok(f) ? f : 0;
}

static void add(uint8_t t, uint8_t id) { if (hits_n < N_OF(hits)) hits[hits_n++] = (hit_t){t, id}; }

static void search(void)
{
    hits_n = sel = top = 0;
    qfreq = parse_freq();
    const bool dot = strchr(q, '.');
    if (qfreq && qn != 3) add(P_FREQ, 0);                // three digits are more often a name or a number
    if (qn && qn <= 3 && !dot) {
        int c = 0;
        for (int i = 0; i < qn; i++) c = c * 10 + q[i] - '0';
        if (c && ch_valid(c - 1)) add(P_CH, c - 1);
    }
    if (dot) return;
    for (unsigned i = 0; i < N_OF(apps); i++) if (match(apps[i].name)) add(P_APP, i);
    if (qn >= 2) for (int i = 0; i < CH_MAX; i++) if (ch_valid(i) && ch_name(i)[0] && match(ch_name(i))) add(P_CH, i);
    if (!qn) for (unsigned i = 0; i < N_OF(acts); i++) add(P_ACT, i);
    for (int i = 0; i < O_N; i++) if (match(opt_name(i))) add(P_OPT, i);
    if (qn) for (unsigned i = 0; i < N_OF(acts); i++) if (match(acts[i])) add(P_ACT, i);
    if (qfreq && qn == 3) add(P_FREQ, 0);
    if (!qn && last_sel < hits_n) { sel = last_sel; top = last_top; }
}

void palette_open(uint8_t d)
{
    qn = 0; q[0] = 0;
    if (d != K_NONE) { q[qn++] = '0' + d; q[qn] = 0; }
    search();
    ui_go(&scr_palette);
}

static void call_done(void) { store_dirty(); ui_toast("Callsign saved"); }

static void choose(void)
{
    if (!hits_n) return;
    const hit_t h = hits[sel];
    vfo_t *v = &vfo[cfg.cur];
    switch (h.type) {
        case P_FREQ: {
            const uint8_t step = v->step, pwr = v->pwr;
            if (v->ch != CH_NONE || radio_band(v->rx) != radio_band(qfreq)) { vfo_defaults(v, qfreq); v->step = step; v->pwr = pwr; }
            v->rx = qfreq;
            radio_retune(); store_dirty();
            ui_go(&scr_home);
            break;
        }
        case P_CH: ch_load(h.id, v); radio_retune(); store_dirty(); ui_go(&scr_home); break;
        case P_APP: ui_go(apps[h.id].s); break;
        case P_OPT: pick_open(h.id, &scr_palette); break;
        case P_ACT:
            if (h.id == 2 && v->ch != CH_NONE) {          // losing a channel takes a second press
                static uint32_t asked;
                static uint8_t which;
                const bool sure = asked && which == v->ch && hal_ms() - asked < 3000;
                asked = sure ? 0 : hal_stamp();
                which = v->ch;
                if (!sure) { ui_toast("MENU again: delete"); return; }
            }
            ui_go(&scr_home);
            if (h.id == 0) home_save_channel(false);
            else if (h.id == 1) home_save_channel(true);
            else if (h.id == 2) {
                if (v->ch == CH_NONE) { ui_toast("Not a channel"); break; }
                ch_erase(v->ch); v->ch = CH_NONE; v->name[0] = 0; store_dirty(); ui_toast("Channel deleted");
            } else if (h.id == 3) edit_open("MY CALLSIGN", cfg.call, 7, call_done);
            else if (h.id == 4) aprs_locator();
            else { const vfo_t t = vfo[0]; vfo[0] = vfo[1]; vfo[1] = t; radio_retune(); store_dirty(); }
            break;
    }
}

// With nothing typed the list is grouped, and the groups show as tabs.
static const char *const tabs[] = {"Apps", "Do", "Channel", "Radio"};
static uint8_t tab_of(uint8_t i) { const hit_t h = hits[i]; return h.type == P_APP ? 0 : h.type == P_ACT ? 1 : h.id < O_SQL ? 2 : 3; }

static void p_key(uint8_t k, uint8_t ev)
{
    if (k == K_UP || k == K_DOWN) {
        if (!hits_n) return;
        sel = k == K_DOWN ? (sel + 1) % hits_n : (sel + hits_n - 1) % hits_n;
        top = list_top(top, sel, hits_n, ROWS, k == K_DOWN ? 1 : -1);
        return;
    }
    if (ev != EV_TAP) { if (k == K_EXIT) ui_go(&scr_home); return; }
    if (k <= K_9 && qn < 9) { q[qn++] = '0' + k; q[qn] = 0; search(); }
    else if (k == K_STAR && !qn) {                        // next tab
        const uint8_t t = tab_of(sel);
        while (sel < hits_n && tab_of(sel) == t) sel++;
        if (sel >= hits_n) sel = 0;
        top = list_top(sel, sel, hits_n, ROWS, 0);
    }
    else if (k == K_STAR && qn && qn < 8 && !strchr(q, '.')) { q[qn++] = '.'; q[qn] = 0; search(); }
    else if (k == K_MENU) choose();
    else if (k == K_EXIT || k == K_F) { if (!qn) ui_go(&scr_home); else { q[--qn] = 0; search(); } }
}

static void row(int i, int y, int right)
{
    char b[28];
    const hit_t h = hits[i];
    const char *name = "";
    b[0] = 0;
    switch (h.type) {
        case P_FREQ: s_freq(b, qfreq, 5); name = "Tune"; break;
        case P_CH:   s_freq(b, ch_freq(h.id), 3); name = ch_name(h.id)[0] ? ch_name(h.id) : "Channel"; break;
        case P_APP:  name = apps[h.id].name; break;
        case P_ACT:  name = acts[h.id]; break;
        case P_OPT:  opt_text(h.id, b); name = opt_name(h.id); break;
    }
    gfx_text(2, y, name);
    const int w = gfx_width(b);
    if (w) { gfx_box(right - 6 - w, y - 1, w + 6, 10, CLR); gfx_right(right - 3, y, b); }
}

static void remember(void) { if (!qn) { last_sel = sel; last_top = top; } }

static void p_draw(void)
{
    char b[28];
    if (qn) {
        const int x = gfx_text(2, 1, q);
        gfx_box(x + 1, 0, 1, 8, SET);
        s_str(s_int(b, hits_n), hits_n == 1 ? " match" : " matches");
        gfx_small_right(127, 2, b);
        if (!hits_n) { gfx_center(28, "Nothing found"); return; }
    } else {
        int x = 2;
        for (int t = 0; t < 4; t++) {
            const int w = gfx_small_width(tabs[t]);
            gfx_small(x, 1, tabs[t]);
            if (t == tab_of(sel)) gfx_box(x - 2, 0, w + 4, 8, XOR);
            x += w + 8;
        }
        gfx_small_right(127, 1, "*");
    }
    gfx_box(0, 8, 128, 1, SET);
    const int right = list_bar(TOP, ROWS * PITCH - 2, top, hits_n, ROWS);
    remember();
    for (int i = 0; i < ROWS && top + i < hits_n; i++) row(top + i, TOP + i * PITCH, right);
    gfx_box(0, TOP + (sel - top) * PITCH - 1, right - (right < 128), PITCH, XOR);
}

const screen_t scr_palette = {0, 0, p_key, 0, p_draw};
