// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef BOARD_H
#define BOARD_H
#include <stdint.h>
void BOARD_GPIO_Init(void);
void BOARD_PORTCON_Init(void);
void BOARD_ADC_Init(void);
void BOARD_ADC_GetBatteryInfo(uint16_t *pVoltage, uint16_t *pCurrent);
#endif
