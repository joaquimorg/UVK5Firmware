// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef GFX_H
#define GFX_H
#include <stdbool.h>
#include <stdint.h>
extern uint8_t fb[8][128];
enum { CLR, SET, XOR };
void gfx_clear(void);
void gfx_px(int x, int y, uint8_t mode);
void gfx_box(int x, int y, int w, int h, uint8_t mode);
void gfx_dots(int y, uint8_t step);
// y is the top of the capitals. Drawing functions return the x that follows.
int  gfx_text(int x, int y, const char *s);          // 8 pixel capitals, bold
int  gfx_width(const char *s);
void gfx_right(int xr, int y, const char *s);        // right aligned
void gfx_center(int y, const char *s);
int  gfx_scaled(int x, int y, const char *s, uint8_t k);
int  gfx_small(int x, int y, const char *s);         // 6 pixel capitals, for labels
int  gfx_small_width(const char *s);
void gfx_small_right(int xr, int y, const char *s);
int  gfx_big(int x, int y, const char *s);           // frequency digits, '-', '.'
int  gfx_mid(int x, int y, const char *s);           // the same, 12 pixels tall
#endif
