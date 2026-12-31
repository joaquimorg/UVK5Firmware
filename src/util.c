// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "util.h"

char *s_str(char *p, const char *s) { while ((*p = *s++)) p++; return p; }

char *s_pad(char *p, uint32_t v, uint8_t d)
{
    p[d] = 0;
    for (int i = d - 1; i >= 0; i--) { p[i] = '0' + v % 10; v /= 10; }
    return p + d;
}

char *s_int(char *p, int32_t v)
{
    uint32_t u = v;
    if (v < 0) { *p++ = '-'; u = -v; }
    uint8_t d = 1;
    for (uint32_t t = u; t >= 10; t /= 10) d++;
    return s_pad(p, u, d);
}

char *s_freq(char *p, uint32_t f, uint8_t dec)
{
    p = s_int(p, f / 100000);
    *p++ = '.';
    s_pad(p, f % 100000, 5);
    p[dec] = 0;
    return p + dec;
}

char *s_age(char *p, uint32_t ms)
{
    uint32_t s = ms / 1000;
    if (s < 60)   { p = s_int(p, s);        return s_str(p, "s"); }
    if (s < 3600) { p = s_int(p, s / 60);   return s_str(p, "m"); }
    p = s_int(p, s / 3600);
    return s_str(p, "h");
}

uint16_t crc16(const void *buf, uint32_t n)
{
    const uint8_t *b = buf;
    uint16_t c = 0;
    while (n--) {
        c ^= (uint16_t)*b++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1;
    }
    return c;
}
