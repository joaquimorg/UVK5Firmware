// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// End of transmission signals.
#include "roger.h"
#include "radio.h"
#include "store.h"
#include "util.h"

typedef struct { uint16_t hz, ms; } note_t;               // 0 Hz is a pause, 0 ms ends the tune

static const note_t classic[] = {{1540, 80}, {1310, 80}, {0, 0}};
static const note_t beep[]    = {{1000, 130}, {0, 0}};
static const note_t two[]     = {{1000, 70}, {0, 50}, {1000, 70}, {0, 0}};
static const note_t up[]      = {{900, 60}, {1200, 60}, {1600, 100}, {0, 0}};
static const note_t down[]    = {{1600, 60}, {1200, 60}, {900, 100}, {0, 0}};
static const note_t apollo[]  = {{2475, 250}, {0, 0}};    // the closing Quindar tone
static const note_t coin[]    = {{988, 80}, {1319, 260}, {0, 0}};
static const note_t cuckoo[]  = {{1175, 140}, {0, 40}, {932, 220}, {0, 0}};
static const note_t phone[]   = {{1400, 40}, {1100, 40}, {1400, 40}, {1100, 40}, {1400, 40}, {1100, 40}, {0, 0}};
static const note_t fanfare[] = {{784, 90}, {0, 20}, {784, 60}, {0, 20}, {784, 60}, {1047, 240}, {0, 0}};

enum { R_MORSE_K = 11, R_CALL = 12 };
static const note_t *const tunes[] = {0, classic, beep, two, up, down, apollo, coin, cuckoo, phone, fanfare};
const char *const roger_names[ROGER_N] = {"off", "Classic", "Beep", "Double", "Up", "Down", "Apollo", "Coin", "Cuckoo", "Phone",
                                          "Fanfare", "Morse K", "My call"};

// Morse, a leading 1 marks the start: then 0 is a dot and 1 a dash.
static const uint8_t morse_az[26] = {5, 24, 26, 12, 2, 18, 14, 16, 4, 23, 13, 20, 7, 6, 15, 22, 29, 10, 8, 3, 9, 17, 11, 25, 27, 28};
static const uint8_t morse_09[10] = {63, 47, 39, 35, 33, 32, 48, 56, 60, 62};

static bool morse(char c, bool air)
{
    enum { HZ = 800, DOT = 50 };                          // 24 words per minute
    const uint8_t m = c >= 'A' && c <= 'Z' ? morse_az[c - 'A'] : c >= 'a' && c <= 'z' ? morse_az[c - 'a']
                    : c >= '0' && c <= '9' ? morse_09[c - '0'] : c == '/' ? 50 : 0;
    if (!m) return radio_note(0, 4 * DOT, air);
    int bit = 7;
    while (!(m >> bit)) bit--;
    while (bit--) if (!radio_note(HZ, m >> bit & 1 ? 3 * DOT : DOT, air) || !radio_note(0, DOT, air)) return false;
    return radio_note(0, 2 * DOT, air);
}

void roger_play(uint8_t id, bool air)
{
    if (!id || id >= ROGER_N || !radio_notes_begin(air)) return;
    if (id == R_MORSE_K) morse('K', air);
    else if (id == R_CALL) { for (const char *p = cfg.call; *p; p++) if (!morse(*p, air)) break; }
    else for (const note_t *n = tunes[id]; n->ms; n++) if (!radio_note(n->hz, n->ms, air)) break;
    radio_notes_end(air);
}
