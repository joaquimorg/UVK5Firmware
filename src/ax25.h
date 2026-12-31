// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// AX.25 frames out of a stream of line bits (NRZI, bit stuffing, FCS), and the APRS reports in them.
// Pure code, no hardware.
#ifndef AX25_H
#define AX25_H
#include <stdbool.h>
#include <stdint.h>

enum { AX25_MAX = 330, AX25_LINE = 1200 };
typedef struct {
    uint8_t  buf[AX25_MAX];
    uint16_t bits, n;                  // bits collected; bytes of the last good frame, FCS not counted
    uint8_t  prev, ones, open;
    uint16_t bad;                      // frames of plausible length with a wrong FCS
    bool     led;                      // this one follows a run of flags, so it is no figment of noise
    uint8_t  line[AX25_LINE / 8], hurt[AX25_LINE / 8];      // levels since the last flag, and those of a damaged frame
    uint8_t  line_from, hurt_from;     // the level before them
    uint16_t line_n, hurt_n;
} ax25_t;
void ax25_reset(ax25_t *a);
bool ax25_bit(ax25_t *a, bool level);  // true: buf[0..n) holds a good frame, valid until the next call
// Looks for the one wrong level that explains the last damaged frame. True: buf[0..n) holds the frame.
// About one in a hundred of these is still wrong, so say so. Takes up to half a second on the radio.
bool ax25_repair(ax25_t *a);

// Positions are in thousandths of a minute, north and east positive.
typedef struct { int32_t lat, lon; } place_t;
enum { REP_NAME = 9, REP_TEXT = 90 };
typedef struct {
    char     name[REP_NAME + 1];       // station, or the object or item it reports
    char     via[REP_NAME + 1];        // last repeater it came through, empty when heard directly
    char     to[REP_NAME + 1];         // a message: for whom
    char     text[REP_TEXT + 1];
    place_t  at;
    bool     placed, moving;
    uint16_t course, speed;            // degrees and km/h, when moving
} report_t;
bool aprs_parse(report_t *r, const uint8_t *frame, uint16_t n);     // false when it is not an APRS frame

bool     place_locator(place_t *p, const char *s);                  // Maidenhead, 4 to 8 characters
uint32_t place_distance(const place_t *a, const place_t *b, uint16_t *bearing);    // metres; good for a few hundred km
#endif
