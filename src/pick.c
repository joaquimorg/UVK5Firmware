// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Choosing a value: every choice on screen at once, the one in use marked,
// and a line that says what the setting does.
#include "options.h"
#include "radio.h"
#include "roger.h"
#include "ui.h"
#include "util.h"

enum { TOP = 9 };
static uint8_t  ROWS, PITCH;          // 5 rows of 9 for numbers, 4 of 11 when letters have tails
static uint8_t  opt, cols, typed_n;
static int      cur_i, was, count, top_row;
static char     typed[8];
static const screen_t *back;

void pick_open(uint8_t o, const screen_t *from)
{
    char b[16];
    int w = 0;
    opt = o;
    back = from;
    count = opt_count(o);
    was = opt_index(o);
    cur_i = was < 0 ? 0 : was;
    typed_n = 0;
    typed[0] = 0;
    bool tails = false;
    for (int i = 0; i < count; i++) {
        opt_label(o, i, b);
        const int x = gfx_width(b);
        if (x > w) w = x;
        if (strpbrk(b, "gjpqy")) tails = true;
    }
    ROWS = tails ? 4 : 5;
    PITCH = tails ? 11 : 9;
    cols = clampi(124 / (w + 10), 1, 4);
    if (count <= ROWS) cols = 1;                          // a short list reads better than a row
    while (cols > 1 && (count + cols - 2) / (cols - 1) <= ROWS) cols--;
    top_row = list_top(cur_i / cols - (ROWS - 1) / 2, cur_i / cols, (count + cols - 1) / cols, ROWS, 0);
    ui_go(&scr_pick);
}

static uint32_t typed_offset(void)                        // "7*6" or "7.6" MHz, "600" kHz
{
    const char *dot = strchr(typed, '.');
    uint32_t v = 0, w = 10000;
    for (const char *p = typed; *p && p != dot; p++) v = v * 10 + *p - '0';
    if (!dot) return v * 100;
    v *= 100000;
    for (const char *p = dot + 1; *p && w; p++, w /= 10) v += (*p - '0') * w;
    return v;
}

static void leave(void) { if (opt == O_BRIGHT) hal_backlight(cfg.bright); ui_go(back); }

static void k_key(uint8_t k, uint8_t ev)
{
    if (ev == EV_LONG && k != K_EXIT) return;
    if (k == K_EXIT) { if (typed_n) { typed[--typed_n] = 0; return; } leave(); return; }
    if (opt == O_OFS && ev == EV_TAP && (k <= K_9 || k == K_STAR || k == K_F)) {
        if (k == K_F) { if (typed_n) typed[--typed_n] = 0; }
        else if (typed_n < 7 && !(k == K_STAR && (strchr(typed, '.') || !typed_n))) { typed[typed_n++] = k == K_STAR ? '.' : '0' + k; typed[typed_n] = 0; }
        return;
    }
    if (k == K_MENU) {
        if (typed_n) {
            const uint32_t o = typed_offset();
            if (o >= 10000000) { ui_toast("Below 100 MHz"); return; }
            vfo[cfg.cur].offset = o;
            radio_retune();
            store_dirty();
        } else opt_set(opt, cur_i);
        ui_go(back);
        return;
    }
    const int step = k == K_UP || k == K_4 ? -1 : k == K_DOWN || k == K_6 ? 1 : k == K_2 ? -cols : k == K_8 ? cols : 0;
    if (!step) return;
    const int n = cur_i + step;
    if (n >= 0 && n < count) cur_i = n;
    else if (step == 1) cur_i = 0;
    else if (step == -1) cur_i = count - 1;
    top_row = list_top(top_row, cur_i / cols, (count + cols - 1) / cols, ROWS, step);
    if (opt == O_BRIGHT) hal_backlight(cur_i + 1);        // see it before choosing it
    if (opt == O_BVOL && ev == EV_TAP) { ui_draw_now(); radio_volume_sample(cur_i + 1); }
    if (opt == O_ROGER && ev == EV_TAP) { ui_draw_now(); roger_play(cur_i, false); }        // and hear it
}

// Every choice has a button, only the one in use is filled. The solid bar is just the cursor.
static void button(int x, int y, bool on)
{
    gfx_box(x + 1, y, 5, 1, SET); gfx_box(x + 1, y + 6, 5, 1, SET);
    gfx_box(x, y + 1, 1, 5, SET); gfx_box(x + 6, y + 1, 1, 5, SET);
    if (on) gfx_box(x + 2, y + 2, 3, 3, SET);
}

static void k_draw(void)
{
    char b[24];
    s_str(b, opt_name(opt));
    ui_status(b);
    const int xt = gfx_small_width(b) + 8;
    opt_text(opt, b);                                     // what is in use, also when it is scrolled away
    gfx_small(xt, 1, b);
    if (typed_n) {
        const int x = gfx_text(14, 26, typed);
        gfx_box(x + 1, 26, 1, 7, SET);
        gfx_text(x + 6, 26, strchr(typed, '.') ? "MHz" : "kHz");
        gfx_box(8, 21, 112, 1, SET); gfx_box(8, 38, 112, 1, SET);
        gfx_small(8, 58, "MENU save    EXIT erase");
        return;
    }
    const int rows = (count + cols - 1) / cols;
    const int w = list_bar(TOP + 1, ROWS * PITCH - 2, top_row, rows, ROWS) / cols;
    for (int i = top_row * cols; i < count && i < (top_row + ROWS) * cols; i++) {
        const int x = i % cols * w, y = TOP + (i / cols - top_row) * PITCH;
        opt_label(opt, i, b);
        gfx_text(x + (cols > 2 ? 9 : 11), y + 1, b);
        button(x + 1, y + 1, i == was);
        if (i == cur_i) gfx_box(x, y, w - (cols > 1), PITCH, XOR);
    }
    gfx_small(0, 58, opt_help(opt));
}

const screen_t scr_pick = {0, 0, k_key, 0, k_draw};
