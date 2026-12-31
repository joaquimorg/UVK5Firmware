// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef ROGER_H
#define ROGER_H
#include <stdbool.h>
#include <stdint.h>
enum { ROGER_N = 13 };
extern const char *const roger_names[ROGER_N];
// On the air at the end of a transmission, or on the speaker only, to choose one.
void roger_play(uint8_t id, bool air);
#endif
