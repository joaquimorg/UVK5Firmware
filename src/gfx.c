// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "gfx.h"
#include "fonts.h"
#include "util.h"

uint8_t fb[8][128];

void gfx_clear(void) { memset(fb, 0, sizeof(fb)); }

void gfx_px(int x, int y, uint8_t m)
{
    if ((unsigned)x > 127 || (unsigned)y > 63) return;
    const uint8_t b = 1u << (y & 7);
    uint8_t *p = &fb[y >> 3][x];
    if (m == SET) *p |= b; else if (m == CLR) *p &= ~b; else *p ^= b;
}

void gfx_box(int x, int y, int w, int h, uint8_t m)
{
    const int x0 = clampi(x, 0, 128), x1 = clampi(x + w, 0, 128), y0 = clampi(y, 0, 64), y1 = clampi(y + h, 0, 64);
    for (int j = y0; j < y1; j = (j | 7) + 1) {                      // one display page at a time
        const uint8_t b = 0xFFu << (j & 7) & (y1 > (j | 7) ? 0xFFu : 0xFFu >> (8 - (y1 & 7)));
        for (uint8_t *p = &fb[j >> 3][x0], *e = &fb[j >> 3][0] + x1; p < e; p++)
            if (m == SET) *p |= b; else if (m == CLR) *p &= ~b; else *p ^= b;
    }
}

void gfx_dots(int y, uint8_t step) { for (int x = 0; x < 128; x += step) gfx_px(x, y, SET); }

static void col(int x, int y, uint32_t bits)
{
    for (; bits; bits >>= 1, y++) if (bits & 1) gfx_px(x, y, SET);
}

typedef struct { const uint16_t *off, *cols; const uint8_t *w; } face_t;
static const face_t text_face = {text_off, text_col, text_w}, small_face = {small_off, small_col, small_w};

static int run(const face_t *f, int x, int y, const char *s, uint8_t k, bool draw)
{
    for (; *s; s++) {
        const uint8_t c = *s < ' ' || *s > '~' ? '?' - ' ' : *s - ' ';
        for (int i = 0; draw && i < f->w[c]; i++) {
            const uint16_t bits = f->cols[f->off[c] + i];
            if (k == 1) { col(x + i, y - 1, bits); continue; }
            for (int j = 0; j < 12; j++) if (bits >> j & 1) gfx_box(x + i * k, y + (j - 1) * k, k, k, SET);
        }
        x += f->w[c] * k;
    }
    return x;
}

// Glyph cells include one blank column on the right, not counted in widths.
int  gfx_text(int x, int y, const char *s) { return run(&text_face, x, y, s, 1, true); }
int  gfx_width(const char *s) { const int w = run(&text_face, 0, 0, s, 1, false); return w ? w - 1 : 0; }
void gfx_right(int xr, int y, const char *s) { gfx_text(xr - gfx_width(s), y, s); }
void gfx_center(int y, const char *s) { gfx_text((128 - gfx_width(s)) / 2, y, s); }
int  gfx_scaled(int x, int y, const char *s, uint8_t k) { return run(&text_face, x, y, s, k, true); }
int  gfx_small(int x, int y, const char *s) { return run(&small_face, x, y, s, 1, true); }
int  gfx_small_width(const char *s) { const int w = run(&small_face, 0, 0, s, 1, false); return w ? w - 1 : 0; }
void gfx_small_right(int xr, int y, const char *s) { gfx_small(xr - gfx_small_width(s), y, s); }

int gfx_big(int x, int y, const char *s)
{
    for (; *s; s++) {
        if (*s == '.') { gfx_box(x + 1, y + BIG_H - 3, 3, 3, SET); x += 6; continue; }
        if (*s == ' ') { x += BIG_W + 1; continue; }
        const uint8_t (*g)[3] = font_big[*s == '-' ? 10 : *s - '0'];
        for (int i = 0; i < BIG_W; i++) col(x + i, y, g[i][0] | g[i][1] << 8 | (uint32_t)g[i][2] << 16);
        x += BIG_W + 1;
    }
    return x;
}

int gfx_mid(int x, int y, const char *s)
{
    for (; *s; s++) {
        if (*s == '.') { gfx_box(x, y + MID_H - 2, 2, 2, SET); x += 3; continue; }
        const uint16_t *g = font_mid[*s == '-' ? 10 : *s - '0'];
        for (int i = 0; i < MID_W; i++) col(x + i, y, g[i]);
        x += MID_W + 1;
    }
    return x;
}
