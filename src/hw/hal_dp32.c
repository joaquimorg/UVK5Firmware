// Copyright (c) 2026 joaquim.org
// Portions Copyright (c) 2023 Dual Tachyon and the UV-K5 open firmware contributors, see NOTICE
// SPDX-License-Identifier: Apache-2.0
// Hardware layer for the UV-K5 (DP32G030 + BK4819 + BK1080 + ST7565).
#include <string.h>
#include "ARMCM0.h"
#include "app.h"
#include "adc.h"
#include "bk1080.h"
#include "board.h"
#include "dp32g030/dma.h"
#include "dp32g030/gpio.h"
#include "dp32g030/portcon.h"
#include "dp32g030/pwmplus.h"
#include "dp32g030/spi.h"
#include "dp32g030/syscon.h"
#include "dp32g030/uart.h"
#include "eeprom.h"
#include "gpio.h"
#include "hal.h"
#include "keyboard.h"
#include "radio.h"
#include "spi.h"
#include "system.h"
#include "systick.h"

static volatile uint32_t ticks;
static volatile uint16_t stuck;
static void alive(void) { stuck = 0; }

// A crash must never leave the transmitter on: the BK4819 keeps doing what it was last told
// while the processor restarts. Reached from every unexpected exception (start.S, which
// restores the stack first) and from the tick when the main loop has not run for 5 s.
__attribute__((noreturn, used)) void hal_panic(void)
{
    __disable_irq();
    PORTCON_PORTC_IE &= ~PORTCON_PORTC_IE_C2_MASK;       // it may have happened in the middle of a read
    GPIOC->DIR |= GPIO_DIR_2_BITS_OUTPUT;
    bk_write(0x36, 0);
    bk_write(0x30, 0);
    bk_write(0x33, 0x9000);
    GPIO_ClearBit(&GPIOC->DATA, GPIOC_PIN_AUDIO_PATH);
    while (hal_ptt()) {}                       // PTT during a reset would start the boot loader
    NVIC_SystemReset();
}
void SystickHandler(void) { ticks++; if (++stuck > 500) hal_panic(); }
void hal_crash(void) { __asm volatile("udf #0"); }
uint32_t hal_ms(void) { return ticks * 10; }

// --- UART: DMA ring for reception, software ring for transmission ----------------

#define TXN 1536
static uint8_t  rxb[256], txb[TXN];
static uint16_t rx_i, tx_r, tx_w;

static void uart_pump(void)
{
    while (tx_r != tx_w && !(UART1->IF & UART_IF_TXFIFO_FULL_MASK)) {
        UART1->TDR = txb[tx_r];
        tx_r = tx_r + 1u < TXN ? tx_r + 1 : 0;
    }
}
uint32_t hal_uart_space(void) { return TXN - 1 - (tx_w >= tx_r ? tx_w - tx_r : TXN - tx_r + tx_w); }
void hal_uart_put(const void *buf, uint32_t n)
{
    const uint8_t *b = buf;
    while (n--) {
        while (!hal_uart_space()) uart_pump();
        txb[tx_w] = *b++;
        tx_w = tx_w + 1u < TXN ? tx_w + 1 : 0;
    }
    uart_pump();
}
int hal_uart_get(void)
{
    if (rx_i == (DMA_CH0->ST & 0xFFu)) return -1;
    const uint8_t b = rxb[rx_i];
    rx_i = (rx_i + 1) & 0xFF;
    return b;
}

static void uart_init(void)
{
    const uint32_t d = SYSCON_RC_FREQ_DELTA;
    const uint32_t x = (d & SYSCON_RC_FREQ_DELTA_RCHF_DELTA_MASK) >> SYSCON_RC_FREQ_DELTA_RCHF_DELTA_SHIFT;
    const uint32_t f = d & SYSCON_RC_FREQ_DELTA_RCHF_SIG_MASK ? 48000000u + x : 48000000u - x;
    UART1->CTRL &= ~UART_CTRL_UARTEN_MASK;
    UART1->BAUD = f / 115853u;
    UART1->CTRL = UART_CTRL_RXEN_BITS_ENABLE | UART_CTRL_TXEN_BITS_ENABLE | UART_CTRL_RXDMAEN_BITS_ENABLE;
    UART1->RXTO = 4;
    UART1->FC = 0;
    UART1->FIFO = UART_FIFO_RF_LEVEL_BITS_8_BYTE | UART_FIFO_RF_CLR_BITS_ENABLE | UART_FIFO_TF_CLR_BITS_ENABLE;
    UART1->IE = 0;
    DMA_CTR &= ~DMA_CTR_DMAEN_MASK;
    DMA_CH0->MSADDR = (uint32_t)(uintptr_t)&UART1->RDR;
    DMA_CH0->MDADDR = (uint32_t)(uintptr_t)rxb;
    DMA_CH0->MOD = DMA_CH_MOD_MS_ADDMOD_BITS_NONE | DMA_CH_MOD_MS_SIZE_BITS_8BIT | DMA_CH_MOD_MS_SEL_BITS_HSREQ_MS1
                 | DMA_CH_MOD_MD_ADDMOD_BITS_INCREMENT | DMA_CH_MOD_MD_SIZE_BITS_8BIT | DMA_CH_MOD_MD_SEL_BITS_SRAM;
    DMA_INTEN = 0;
    DMA_INTST = DMA_INTST_CH0_TC_INTST_BITS_SET | DMA_INTST_CH1_TC_INTST_BITS_SET | DMA_INTST_CH2_TC_INTST_BITS_SET
              | DMA_INTST_CH3_TC_INTST_BITS_SET | DMA_INTST_CH0_THC_INTST_BITS_SET | DMA_INTST_CH1_THC_INTST_BITS_SET
              | DMA_INTST_CH2_THC_INTST_BITS_SET | DMA_INTST_CH3_THC_INTST_BITS_SET;
    DMA_CH0->CTR = DMA_CH_CTR_CH_EN_BITS_ENABLE | ((0xFFu << DMA_CH_CTR_LENGTH_SHIFT) & DMA_CH_CTR_LENGTH_MASK)
                 | DMA_CH_CTR_LOOP_BITS_ENABLE | DMA_CH_CTR_PRI_BITS_MEDIUM;
    UART1->IF = UART_IF_RXTO_BITS_SET;
    DMA_CTR |= DMA_CTR_DMAEN_BITS_ENABLE;
    UART1->CTRL |= UART_CTRL_UARTEN_BITS_ENABLE;
}

// --- time ----------------------------------------------------------------------------

void hal_delay_us(uint32_t us)
{
    for (; us > 300; us -= 300) { uart_pump(); SYSTICK_DelayUs(300); }   // keeps the mirror flowing during sweeps
    SYSTICK_DelayUs(us);
}
static uint32_t bit_prev, bit_len;
static int32_t  bit_left;
void hal_bits_start(void)
{
    const uint32_t d = SYSCON_RC_FREQ_DELTA;
    const uint32_t x = (d & SYSCON_RC_FREQ_DELTA_RCHF_DELTA_MASK) >> SYSCON_RC_FREQ_DELTA_RCHF_DELTA_SHIFT;
    bit_len = (d & SYSCON_RC_FREQ_DELTA_RCHF_SIG_MASK ? 48000000u + x : 48000000u - x) * 5 / 5966;
    // 1193.2 for 1200: the clock runs 0.57 % faster than its trim value says. The serial port needs the same
    // correction, and a packet recorded off the air was fast by just that.
    bit_left = 0;
    bit_prev = SysTick->VAL;
}
void hal_bit_wait(void)
{
    const uint32_t period = SysTick->LOAD + 1;
    alive();
    for (bit_left += bit_len; bit_left > 0;) {
        const uint32_t now = SysTick->VAL;
        bit_left -= bit_prev >= now ? bit_prev - now : bit_prev + period - now;
        bit_prev = now;
    }
}
void hal_delay_ms(uint32_t ms) { alive(); while (ms--) { uart_pump(); SYSTICK_DelayUs(1000); } }
void hal_idle(void) { alive(); if (tx_r != tx_w) uart_pump(); else __WFI(); }
void hal_reset(void) { hal_panic(); }       // the transmitter off first, and never into the boot loader

// --- display ---------------------------------------------------------------------------

static void lcd_a0(bool data) { if (data) GPIO_SetBit(&GPIOB->DATA, GPIOB_PIN_ST7565_A0); else GPIO_ClearBit(&GPIOB->DATA, GPIOB_PIN_ST7565_A0); }
static void lcd_byte(uint8_t b)
{
    while ((SPI0->FIFOST & SPI_FIFOST_TFF_MASK) != SPI_FIFOST_TFF_BITS_NOT_FULL) {}
    SPI0->WDR = b;
}
static void lcd_cmds(const uint8_t *c, uint8_t n)
{
    lcd_a0(false);
    while (n--) lcd_byte(*c++);
    SPI_WaitForUndocumentedTxFifoStatusBit();
}

static void lcd_init(void)
{
    static const uint8_t seq[] = {0xA2, 0xC0, 0xA1, 0xA6, 0xA4, 0x24, 0x81, 31, 0x2B, 0x2E, 0x2F, 0x40, 0xAF};
    SPI0_Init();
    GPIO_SetBit(&GPIOB->DATA, GPIOB_PIN_ST7565_RES);
    SYSTEM_DelayMs(1);
    GPIO_ClearBit(&GPIOB->DATA, GPIOB_PIN_ST7565_RES);
    SYSTEM_DelayMs(20);
    GPIO_SetBit(&GPIOB->DATA, GPIOB_PIN_ST7565_RES);
    SYSTEM_DelayMs(120);
    SPI_ToggleMasterMode(&SPI0->CR, false);
    static const uint8_t rst = 0xE2;
    lcd_cmds(&rst, 1);
    SYSTEM_DelayMs(120);
    lcd_cmds(seq, 8);
    lcd_cmds(seq + 8, 1); SYSTEM_DelayMs(1);
    lcd_cmds(seq + 9, 1); SYSTEM_DelayMs(1);
    lcd_cmds(seq + 10, 1); SYSTEM_DelayMs(40);
    lcd_cmds(seq + 11, 2);
    SPI_ToggleMasterMode(&SPI0->CR, true);
}

void hal_lcd(const uint8_t f[8][128])
{
    SPI_ToggleMasterMode(&SPI0->CR, false);
    for (int p = 0; p < 8; p++) {
        const uint8_t pos[3] = {0xB0 + p, 0x10, 0x04};      // visible columns start at 4
        lcd_cmds(pos, 3);
        lcd_a0(true);
        for (int x = 0; x < 128; x++) lcd_byte(f[p][x]);
        SPI_WaitForUndocumentedTxFifoStatusBit();
        uart_pump();
    }
    SPI_ToggleMasterMode(&SPI0->CR, true);
}

// --- small things ------------------------------------------------------------------------

void hal_ee_read(uint16_t a, void *b, uint8_t n) { EEPROM_ReadBuffer(a, b, n); }
void hal_ee_write8(uint16_t a, const void *b) { EEPROM_WriteBuffer(a, b); }
uint8_t hal_key(void) { return KEYBOARD_Poll(); }
bool hal_ptt(void) { return !GPIO_CheckBit(&GPIOC->DATA, GPIOC_PIN_PTT); }
void hal_battery(uint16_t *v, uint16_t *i) { BOARD_ADC_GetBatteryInfo(v, i); }

// Both receivers share one amplifier: it is on while either of them has something to say.
static bool fm_on, fm_muted, bk_audio;
static void amplifier(void)
{
    if (bk_audio || (fm_on && !fm_muted)) GPIO_SetBit(&GPIOC->DATA, GPIOC_PIN_AUDIO_PATH); else GPIO_ClearBit(&GPIOC->DATA, GPIOC_PIN_AUDIO_PATH);
}
void hal_speaker(bool on) { bk_audio = on; amplifier(); }
void hal_torch(bool on) { if (on) GPIO_SetBit(&GPIOC->DATA, GPIOC_PIN_FLASHLIGHT); else GPIO_ClearBit(&GPIOC->DATA, GPIOC_PIN_FLASHLIGHT); }

static void light_init(void)
{
    PWM_PLUS0_CLKSRC |= (48000000 / 1024 / 25000) << 16;
    PWM_PLUS0_PERIOD = 1023;
    PORTCON_PORTB_SEL0 = (PORTCON_PORTB_SEL0 & ~PORTCON_PORTB_SEL0_B6_MASK) | PORTCON_PORTB_SEL0_B6_BITS_PWMP0_CH0;
    PWM_PLUS0_GEN = PWMPLUS_GEN_CH0_OE_BITS_ENABLE | PWMPLUS_GEN_CH0_OUTINV_BITS_ENABLE;
    PWM_PLUS0_CFG = PWMPLUS_CFG_CNT_REP_BITS_ENABLE | PWMPLUS_CFG_COUNTER_EN_BITS_ENABLE;
}
void hal_backlight(uint8_t l)
{
    static const uint8_t v[11] = {0, 3, 6, 9, 15, 24, 38, 62, 100, 159, 255};
    PWM_PLUS0_CH0_COMP = v[l > 10 ? 10 : l] * 4;
}

// --- broadcast receiver --------------------------------------------------------------------

static void fm_apply(void) { if (fm_on) BK1080_Mute(fm_muted); amplifier(); }
void hal_fm(uint16_t f)
{
    if (!f) { const bool was = fm_on; fm_on = false; amplifier(); if (was) BK1080_Init0(); return; }
    if (!fm_on) BK1080_Init(f, 0); else BK1080_SetFrequency(f, 0);
    fm_on = true;
    fm_apply();
}
void hal_fm_mute(bool on) { if (fm_muted != on) { fm_muted = on; fm_apply(); } }
bool hal_fm_locked(void)
{
    const uint16_t s = BK1080_ReadRegister(BK1080_REG_07), r = BK1080_ReadRegister(BK1080_REG_10);
    const int16_t dev = (int16_t)s >> 4;
    return (s & 15) > 2 && (r & 0xFF) > 12 && !(r & 0x1000) && dev > -280 && dev < 280;
}

// --- BK4819 three wire bus -------------------------------------------------------------------

#define SCN (1u << GPIOC_PIN_BK4819_SCN)
#define SCL (1u << GPIOC_PIN_BK4819_SCL)
#define SDA (1u << GPIOC_PIN_BK4819_SDA)
static inline void pause(void) { for (int i = 0; i < 4; i++) __NOP(); }

static void bk_out(uint32_t v, int bits)
{
    for (int i = bits - 1; i >= 0; i--) {
        if (v >> i & 1) GPIOC->DATA |= SDA; else GPIOC->DATA &= ~SDA;
        pause(); GPIOC->DATA |= SCL;
        pause(); GPIOC->DATA &= ~SCL;
    }
}
static void bk_begin(void)
{
    GPIOC->DATA |= SCN; GPIOC->DATA &= ~SCL;
    SYSTICK_DelayUs(1);
    GPIOC->DATA &= ~SCN;
}
static void bk_end(void)
{
    SYSTICK_DelayUs(1);
    GPIOC->DATA |= SCN;
    SYSTICK_DelayUs(1);
    GPIOC->DATA |= SCL | SDA;
}
void bk_write(uint8_t r, uint16_t v)
{
    bk_begin();
    bk_out((uint32_t)r << 16 | v, 24);
    bk_end();
}
uint16_t bk_read(uint8_t r)
{
    uint16_t v = 0;
    bk_begin();
    bk_out(r | 0x80, 8);
    PORTCON_PORTC_IE |= PORTCON_PORTC_IE_C2_BITS_ENABLE;
    GPIOC->DIR &= ~GPIO_DIR_2_MASK;
    SYSTICK_DelayUs(1);
    for (int i = 0; i < 16; i++) {
        v = v << 1 | (GPIOC->DATA >> GPIOC_PIN_BK4819_SDA & 1);
        GPIOC->DATA |= SCL;
        SYSTICK_DelayUs(1);
        GPIOC->DATA &= ~SCL;
        SYSTICK_DelayUs(1);
    }
    PORTCON_PORTC_IE &= ~PORTCON_PORTC_IE_C2_MASK;
    GPIOC->DIR |= GPIO_DIR_2_BITS_OUTPUT;
    bk_end();
    return v;
}

// --- boot --------------------------------------------------------------------------------------

void hal_init(void)
{
    SYSCON_DEV_CLK_GATE = SYSCON_DEV_CLK_GATE_GPIOA_BITS_ENABLE | SYSCON_DEV_CLK_GATE_GPIOB_BITS_ENABLE
        | SYSCON_DEV_CLK_GATE_GPIOC_BITS_ENABLE | SYSCON_DEV_CLK_GATE_UART1_BITS_ENABLE | SYSCON_DEV_CLK_GATE_SPI0_BITS_ENABLE
        | SYSCON_DEV_CLK_GATE_SARADC_BITS_ENABLE | SYSCON_DEV_CLK_GATE_PWM_PLUS0_BITS_ENABLE;
    SYSTICK_Init();
    BOARD_PORTCON_Init();
    BOARD_GPIO_Init();
    hal_speaker(false);
    light_init();
    BOARD_ADC_Init();
    lcd_init();
    uart_init();
    BK1080_Init0();
    GPIOC->DATA |= SCN | SCL | SDA;
}

void Main(void)
{
    hal_init();
    app_init();
    for (;;) {
        app_step();
        if (radio_owned) { alive(); uart_pump(); } else hal_idle();       // sweeps run flat out
    }
}
