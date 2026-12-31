// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef UTIL_H
#define UTIL_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define N_OF(a) (sizeof(a) / sizeof((a)[0]))
static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
// All of these append at p, NUL-terminate and return the new end.
char *s_str(char *p, const char *s);
char *s_int(char *p, int32_t v);
char *s_pad(char *p, uint32_t v, uint8_t digits);     // zero padded
char *s_freq(char *p, uint32_t f10, uint8_t decimals); // f in 10 Hz units
char *s_age(char *p, uint32_t ms);
uint16_t crc16(const void *buf, uint32_t n);          // CCITT, init 0
#endif
