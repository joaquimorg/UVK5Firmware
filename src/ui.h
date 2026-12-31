// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef UI_H
#define UI_H
#include <stdbool.h>
#include <stdint.h>
#include "gfx.h"
#include "hal.h"
#include "keys.h"

typedef struct {
    void (*enter)(void);
    void (*leave)(void);
    void (*key)(uint8_t k, uint8_t ev);
    void (*tick)(void);
    void (*draw)(void);
} screen_t;

extern const screen_t scr_home, scr_palette, scr_spectrum, scr_radar, scr_msg, scr_diary, scr_find, scr_fm, scr_edit, scr_about, scr_pick, scr_aprs;
void aprs_locator(void);
void ui_init(void);
void ui_tick(void);
void ui_go(const screen_t *s);
void ui_redraw(void);
void ui_draw_now(void);
void ui_toast(const char *s);
void ui_status(const char *title);
void ui_message_arrived(void);
uint8_t ui_screen_id(void);
void ui_light(void);

bool fm_playing(void);
void palette_open(uint8_t digit);            // K_NONE for an empty query
void pick_open(uint8_t option, const screen_t *from);
void edit_open(const char *title, char *buf, uint8_t max, void (*done)(void));
void edit_back(const screen_t *s);           // where the editor just opened returns to, unless it is the main screen

// Multi-tap text entry shared by messages and the editor.
typedef struct { char *buf; uint8_t max, last, idx; bool numbers; uint32_t at; } input_t;
void input_key(input_t *in, uint8_t k, uint8_t ev);
bool input_pending(const input_t *in);

// Diary of everything heard.
typedef struct { uint32_t f, at, dur; int16_t peak; uint8_t ch; } heard_t;
enum { DIARY_N = 16 };
extern heard_t diary[DIARY_N];
extern uint8_t diary_n;
void diary_feed(uint32_t f, uint8_t ch, int16_t dbm, bool open);

char *s_smeter(char *p, int16_t dbm);

// First visible row of a list after the cursor moved to sel. The list runs under a cursor that
// stays in the middle, so what comes next is always in view; only at the ends does it reach the edge.
// dir is the way it moved, 0 for a jump.
int list_top(int top, int sel, int count, int rows, int dir);
// Where the visible rows are in the whole list, at the right edge. Returns the width left for the list.
int list_bar(int y, int h, int top, int count, int rows);
#endif
