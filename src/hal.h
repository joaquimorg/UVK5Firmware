// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Everything the application needs from the hardware. Implemented by
// src/hw/hal_dp32.c on the radio and by sim/hal_sim.c on a PC.
#ifndef HAL_H
#define HAL_H
#include <stdbool.h>
#include <stdint.h>

enum {
    K_0, K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9,
    K_MENU, K_UP, K_DOWN, K_EXIT, K_STAR, K_F, K_PTT, K_SIDE2, K_SIDE1, K_NONE
};

void     hal_init(void);
uint32_t hal_ms(void);                 // 10 ms resolution
static inline uint32_t hal_stamp(void) { const uint32_t t = hal_ms(); return t ? t : (uint32_t)-1; }  // never 0, which means "not set"
void     hal_delay_ms(uint32_t ms);
void     hal_delay_us(uint32_t us);
void     hal_bits_start(void);         // paces 1200 bit/s, exactly: each wait ends one bit after the last one did
void     hal_bit_wait(void);
void     hal_idle(void);               // sleep until something may have happened
void     hal_reset(void);
void     hal_crash(void);              // tests the recovery from a fault

uint16_t bk_read(uint8_t reg);
void     bk_write(uint8_t reg, uint16_t val);

void     hal_ee_read(uint16_t addr, void *buf, uint8_t n);
void     hal_ee_write8(uint16_t addr, const void *buf);

void     hal_lcd(const uint8_t fb[8][128]);
uint8_t  hal_key(void);                // K_xxx, PTT excluded
bool     hal_ptt(void);
void     hal_battery(uint16_t *v, uint16_t *i);
void     hal_backlight(uint8_t level); // 0..10
void     hal_speaker(bool on);
void     hal_torch(bool on);

int      hal_uart_get(void);           // -1 when empty
uint32_t hal_uart_space(void);
void     hal_uart_put(const void *buf, uint32_t n);

void     hal_fm(uint16_t freq100k);    // 0 = off
void     hal_fm_mute(bool on);
bool     hal_fm_locked(void);
#endif
