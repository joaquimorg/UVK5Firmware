// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Runs the unmodified application on a PC against a virtual radio.
// Commands are read from stdin, results are printed; see tools/sim.py.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app.h"
#include "gfx.h"
#include "hal.h"
#include "msg.h"
#include "radio.h"
#include "store.h"
#include "ui.h"

static uint64_t now_us;
static uint8_t  ee[8192];
static int      ee_writes, ee_foreign, lcd_frames;
static uint16_t reg[128];
static uint32_t freq;
static uint16_t irq, irq_latched, ctc_word;
static uint8_t  fifo[64]; static int fifo_n, fifo_r;
static uint8_t  txf[64];  static int tx_n;
static uint8_t  key = K_NONE; static bool ptt, spk, torch, voice;
static uint8_t  light; static uint16_t fmf;
static uint8_t  ub[4096]; static int ub_r, ub_w;
static int      tx_illegal;
static uint64_t tuned_at;               // the squelch output of the real chip needs 90-155 ms after this
static uint64_t fsk_at, air_at;           // when our last frame started, when the one on the air did
static int      air_n;
static uint8_t  air[64];
static double   air_mhz;                 // 0: delivered no matter what the receiver does
static uint64_t armed_at;
static int      bat = 1990, fm_cuts, path_bad;       // battery reading, FM interruptions, sweeps through the wrong filter
static bool     fm_quiet;
static double   nz_lo, nz_hi, nz_db;

typedef struct { double mhz, dbm; int ctcss; uint64_t at; } sig_t;
static sig_t sig[16]; static int sig_n;

void hal_init(void) {}
uint32_t hal_ms(void) { return now_us / 10000 * 10; }
// Same rule as on the radio: 5 s without a sign of life from the main loop restarts it.
static uint64_t alive_at;
static void alive(void) { alive_at = now_us; }
static void watchdog(void) { if (now_us - alive_at > 5000000) { printf("WATCHDOG\n"); fflush(stdout); exit(3); } }
void hal_delay_ms(uint32_t ms) { alive(); now_us += ms * 1000ull; }
static char txline[4096]; static int txline_n;           // levels sent as AFSK
static void afsk_bit(void);
void hal_bits_start(void) { txline_n = 0; }
void hal_bit_wait(void) { alive(); afsk_bit(); now_us += 833; }
void hal_delay_us(uint32_t us) { now_us += us; }
void hal_idle(void) { alive(); now_us = (now_us / 10000 + 1) * 10000; }
void hal_reset(void) { printf("RESET\n"); }
void hal_crash(void) { printf("CRASH\n"); }

static const int corr[7] = {-15, -25, -20, -4, -7, -6, -1};
static double level(int *ct)
{
    double best = -119 + rand() % 40 / 10.0;
    if (freq / 1e5 >= nz_lo && freq / 1e5 <= nz_hi) best = nz_db + rand() % 30 / 10.0;
    if (ct) *ct = -1;
    for (int i = 0; i < sig_n; i++) {
        const double d = fabs(freq / 100.0 - sig[i].mhz * 1000);     // kHz
        const double l = sig[i].dbm - (d > 5 ? (d - 5) * 5 : 0);
        if (l > best) { best = l; if (ct && d < 6) *ct = i; }
    }
    return best;
}
static uint16_t raw_rssi(int *ct)
{
    if (!(reg[0x30] & 1)) { if (ct) *ct = -1; return 0; }
    const double v = (level(ct) - corr[radio_band(freq)] + 160) * 2;
    return v < 0 ? 0 : v > 511 ? 511 : v;
}
// A frame arrives at 1200 bit/s: one word every 13.3 ms. The radio showed that words not
// collected by the time the frame ends are gone, so the FIFO is dropped with "finished".
static void air_step(void)
{
    // A real frame is only caught by a receiver tuned and awake before the sync word, and until the end.
    if (air_mhz && air_at && now_us >= air_at) {
        const bool deaf = fabs(freq / 1e5 - air_mhz) > .006 || !(reg[0x30] & 1) || !(reg[0x59] & 0x1000);
        if (deaf || tuned_at + 25000 > air_at || armed_at + 10000 > air_at) { air_at = 0; return; }
    }
    while (air_at && now_us >= air_at + (uint64_t)(air_n + 1) * 13333) {
        const int words = 27;                                        // 54 bytes, the last word is noise
        if (air_n == 0) { irq |= 1 << 1; fifo_n = fifo_r = 0; }
        if (air_n < words && fifo_n < 62) { fifo[fifo_n++] = air[air_n * 2]; fifo[fifo_n++] = air[air_n * 2 + 1]; irq |= 1 << 12; }
        if (++air_n > words) { irq |= 1 << 13; fifo_n = fifo_r = 0; air_at = 0; }
    }
}
// A continuous bit stream on the air, for the APRS experiment: the modem hands over what follows its sync word.
static uint8_t  line[2048]; static int line_n, line_i, line_k; static uint32_t line_sh; static bool line_sync; static uint8_t line_b; static uint64_t line_at;
static int      line_lo;
static uint8_t *lineb(void) { return line; }
static void line_step(void)
{
    for (; line_i < line_n && now_us >= line_at + line_i * 833ull; line_i++) {
        const int b = line[line_i >> 3] >> (7 - (line_i & 7)) & 1;
        if (!(reg[0x59] & 0x1000) || !(reg[0x30] & 1) || (reg[0x47] >> 8 & 15) != 1) { line_sync = false; line_sh = 0; continue; }
        if (!line_sync) {
            line_sh = line_sh << 1 | b;
            if (line_sh == ((uint32_t)reg[0x5A] << 16 | reg[0x5B])) { line_sync = true; line_k = 0; line_lo = -1; irq |= 2; fifo_n = fifo_r = 0; }
            continue;
        }
        line_b = line_b << 1 | b;
        if (++line_k & 7) continue;
        if (line_lo < 0) { line_lo = line_b; continue; }
        if (fifo_r) { memmove(fifo, fifo + fifo_r, fifo_n - fifo_r); fifo_n -= fifo_r; fifo_r = 0; }
        if (fifo_n < 16) { fifo[fifo_n++] = line_lo; fifo[fifo_n++] = line_b; irq |= 1 << 12; }
        line_lo = -1;
    }
}
uint16_t bk_read(uint8_t r)
{
    now_us += 60;
    watchdog();
    air_step();
    line_step();
    int s;
    switch (r) {
        case 0x02: return irq_latched;
        case 0x0C: {
            const uint16_t v = raw_rssi(&s);
            const uint64_t from = s >= 0 && sig[s].at > tuned_at ? sig[s].at : tuned_at;
            const bool open = s >= 0 && v >= reg[0x78] >> 8 && now_us - from >= 130000;
            uint16_t o = (irq != 0) | open << 1 | (voice && reg[0x31] & 4) << 2;
            if (open && sig[s].ctcss && abs(ctc_word - (int)(sig[s].ctcss * 2.0649 + .5)) <= 2) o |= 1 << 10;
            return o;
        }
        case 0x0D: { double b = -80; int k = -1; for (int i = 0; i < sig_n; i++) if (sig[i].dbm > b) { b = sig[i].dbm; k = i; }
                     if (!(reg[0x32] & 1) || k < 0) return 0x8000;
                     const uint32_t f = sig[k].mhz * 1e5 + .5; reg[0x0E] = f; return f >> 16; }
        case 0x67: return raw_rssi(0);
        case 0x68: for (int i = 0; i < sig_n; i++) if (sig[i].ctcss && fabs(freq / 1e5 - sig[i].mhz) < .006) return (int)(sig[i].ctcss * 2.0649 + .5); return 0x8000;
        case 0x69: return 0x8000;
        case 0x63: level(&s); return s >= 0 && reg[0x30] & 1 ? 9 : 90 + rand() % 40;
        case 0x65: level(&s); return s >= 0 && reg[0x30] & 1 ? 24 + rand() % 10 : 74 + rand() % 6;
        case 0x64: return 900;
        case 0x5F: { uint16_t w = 0; if (fifo_r < fifo_n) { w = fifo[fifo_r] | fifo[fifo_r + 1] << 8; fifo_r += 2; } return w; }
        default: return reg[r & 127];
    }
}
void bk_write(uint8_t r, uint16_t v)
{
    now_us += 60;
    reg[r & 127] = v;
    if (r == 0x30 || r == 0x38) tuned_at = now_us;
    if (r == 0x30 && v == 0xBFF1 && radio_owned && !(reg[0x33] & (freq < 28000000 ? 0x04 : 0x08))) path_bad++;
    if (r == 0x59 && v & 0x1000) { armed_at = now_us; line_sync = false; line_sh = 0; }
    if (r == 0x38) freq = (freq & 0xFFFF0000u) | v;
    if (r == 0x39) freq = (freq & 0xFFFF) | (uint32_t)v << 16;
    if (r == 0x07 && !(v >> 13)) ctc_word = v;
    if (r == 0x02) { irq_latched = irq; irq = 0; }
    if (r == 0x59 && v & 0x8000) tx_n = 0;
    if (r == 0x59 && v & 0x4000) fifo_n = fifo_r = 0;
    if (r == 0x5F && tx_n < 63) { txf[tx_n++] = v; txf[tx_n++] = v >> 8; }
    if (r == 0x59 && v & 0x0800) { printf("FSK "); for (int i = 0; i < tx_n; i++) printf("%02x", txf[i]); printf(" @%u\n", freq); irq |= 0x8000; fsk_at = now_us; }
    if (r == 0x59 && v & 0x1000 && fsk_at) { printf("TURN %d\n", (int)((now_us - fsk_at) / 1000)); fsk_at = 0; }
    // The data sheet wants tone 1 enabled before the audio path that carries it is switched on.
    static bool tone_path;
    if (r == 0x30) tone_path = (v == 0x0302 || v == 0xC3FA) && reg[0x70] & 0x8000;
    if (r == 0x70 && !(v & 0x8000)) tone_path = false;
    if (r == 0x50 && !(v & 0x8000) && tone_path && (reg[0x36] >> 8 || spk)) printf("TONE %d gain %d %s\n", (int)(reg[0x71] / 10.32444 + .5), reg[0x70] >> 8 & 127, reg[0x36] >> 8 ? "air" : "speaker");
    if (r == 0x50 && v & 0x8000 && txline_n) { txline[txline_n] = 0; txline_n = 0; printf("AFSK %s @%u\n", txline, freq); }
    if (r == 0x36 && v >> 8) {                                       // amplifier biased: a real transmission
        printf("PA bias=%d bw=%04x f=%u\n", v >> 8, reg[0x43], freq);
        if (!radio_tx_allowed(freq)) { tx_illegal++; printf("ILLEGAL TX\n"); }
    }
}
static void afsk_bit(void)
{
    const int hz = reg[0x71] / 10.32444 + .5; const bool on = reg[0x36] >> 8 && reg[0x30] == 0xC3FA && !(reg[0x50] & 0x8000) && reg[0x70] & 0x8000;
    if (txline_n < 4095) txline[txline_n++] = !on ? '-' : abs(hz - 1200) < 3 ? '1' : abs(hz - 2200) < 3 ? '0' : '?';
}
void hal_ee_read(uint16_t a, void *b, uint8_t n) { now_us += n * 30 + 100; memcpy(b, ee + (a & 8191), n); }
void hal_ee_write8(uint16_t a, const void *b)
{
    if (!memcmp(ee + a, b, 8)) return;
    now_us += 8000; ee_writes++;
    if (a < 0x1C00 || a >= 0x1D00) { ee_foreign++; printf("EEW %04x\n", a); }
    memcpy(ee + a, b, 8);
}
void hal_lcd(const uint8_t f[8][128]) { (void)f; now_us += 3000; lcd_frames++; }
uint8_t hal_key(void) { return key; }
static bool pc_talks;                    // the PTT line is shared with the serial cable, whose data pulls it low for a moment
bool hal_ptt(void) { return ptt || (pc_talks && now_us / 1000 % 9 < 2); }
void hal_battery(uint16_t *v, uint16_t *i) { *v = bat; *i = 0; }
void hal_backlight(uint8_t l) { light = l; }
static bool     bk_audio;
static void amplifier(void) { const bool on = bk_audio || (fmf && !fm_quiet); if (fmf && spk && !on) fm_cuts++; spk = on; }
void hal_speaker(bool on) { bk_audio = on; amplifier(); }
void hal_torch(bool on) { torch = on; }
void hal_fm(uint16_t f) { fmf = f; amplifier(); }
void hal_fm_mute(bool on) { fm_quiet = on; amplifier(); }
bool hal_fm_locked(void) { return fmf == 957 || fmf == 1034; }
int hal_uart_get(void) { return ub_r < ub_w ? ub[ub_r++] : -1; }
uint32_t hal_uart_space(void) { return 1500; }
void hal_uart_put(const void *b, uint32_t n) { printf("UART "); for (uint32_t i = 0; i < n; i++) printf("%02x", ((const uint8_t *)b)[i]); printf("\n"); }

static void run(uint32_t ms) { const uint64_t e = now_us + ms * 1000ull; while (now_us < e) { app_step(); if (radio_owned) { alive(); now_us += 100; } else hal_idle(); } }

static int key_of(const char *s)
{
    static const char *const n[] = {"0","1","2","3","4","5","6","7","8","9","MENU","UP","DOWN","EXIT","*","F","PTT","SIDE2","SIDE1"};
    for (int i = 0; i < 19; i++) if (!strcmp(s, n[i])) return i;
    fprintf(stderr, "bad key %s\n", s); exit(2);
}
static int unhex(const char *s, uint8_t *o) { int n = 0; unsigned v; while (sscanf(s, "%2x", &v) == 1) { o[n++] = v; s += 2; } return n; }

int main(int argc, char **argv)
{
    char line[4200], a[32], b[4100];
    memset(ee, 0xFF, sizeof(ee));
    if (argc > 1) { FILE *f = fopen(argv[1], "rb"); if (!f || fread(ee, 1, 8192, f) != 8192) { fprintf(stderr, "eeprom?\n"); return 2; } fclose(f); }
    srand(7);
    app_init();
    while (fgets(line, sizeof(line), stdin)) {
        double x, y; int c = 0;
        line[strcspn(line, "\r\n")] = 0;
        if (sscanf(line, "tap %31s", a) == 1) { key = key_of(a); run(80); key = K_NONE; run(80); }
        else if (sscanf(line, "long %31s", a) == 1) { key = key_of(a); run(500); key = K_NONE; run(80); }
        else if (sscanf(line, "hold %31s %d", a, &c) == 2) { key = key_of(a); run(c); key = K_NONE; run(80); }
        else if (sscanf(line, "wait %d", &c) == 1) run(c);
        else if (sscanf(line, "ptt %d", &c) == 1) { ptt = c; run(100); }
        else if (sscanf(line, "sig %lf %lf %d", &x, &y, &c) >= 2) sig[sig_n++] = (sig_t){x, y, c, now_us};
        else if (sscanf(line, "noise %lf %lf %lf", &nz_lo, &nz_hi, &nz_db) == 3) {}
        else if (sscanf(line, "voice %d", &c) == 1) { voice = c; run(20); }
        else if (sscanf(line, "bat %d", &c) == 1) bat = c;
        else if (sscanf(line, "talk %d", &c) == 1) pc_talks = c;
        else if (!strcmp(line, "nosig")) sig_n = 0;
        else if (sscanf(line, "fsk %1000s", b) == 1) {
            memset(air, 0, sizeof(air)); unhex(b, air); air_n = 0; air_mhz = 0; air_at = now_us; run(420);
        }
        else if (sscanf(line, "air %lf %d %1000s", &x, &c, b) == 3) {      // carrier now, sync word c ms later
            sig_n = 0;
            sig[sig_n++] = (sig_t){x, -80, 0, now_us};
            memset(air, 0, sizeof(air)); unhex(b, air); air_n = 0; air_mhz = x; air_at = now_us + c * 1000ull;
            run(c + 400);
            sig_n = 0;
        }
        else if (sscanf(line, "bits %4000s", b) == 1) { line_n = 8 * unhex(b, (uint8_t *)lineb()); line_i = 0; line_sync = false; line_at = now_us; run(line_n * 5 / 6 + 200); }
        else if (sscanf(line, "uart %1000s", b) == 1) { ub_r = 0; ub_w = unhex(b, ub); run(50); }
        else if (sscanf(line, "ee %x %d", (unsigned *)&c, &sig[15].ctcss) == 2) { printf("EE %04x ", c); for (int i = 0; i < sig[15].ctcss; i++) printf("%02x", ee[c + i]); printf("\n"); }
        else if (sscanf(line, "save %1000s", b) == 1) { FILE *f = fopen(b, "wb"); fwrite(ee, 1, 8192, f); fclose(f); }
        else if (sscanf(line, "shot %31s", a) == 1) {
            ui_draw_now();
            printf("SHOT %s ", a);
            for (int p = 0; p < 8; p++) for (int i = 0; i < 128; i++) printf("%02x", fb[p][i]);
            printf("\n");
        }
        else if (!strcmp(line, "state")) {
            printf("STATE rs=%d scr=%d cur=%d rx=%u tx=%u ch=%d mod=%d bw=%d pwr=%d lvl=%d spk=%d light=%d fm=%d reg=%u unread=%d sleeps=%u writes=%d foreign=%d illegal=%d pa=%d diary=%d cuts=%d badpath=%d\n",
                radio_state, ui_screen_id(), cfg.cur, radio_rx_freq(&vfo[cfg.cur]), radio_tx_freq(&vfo[cfg.cur]), vfo[cfg.cur].ch, vfo[cfg.cur].mod,
                vfo[cfg.cur].bw, vfo[cfg.cur].pwr, radio_level, spk, light, fmf, freq, msg_unread, radio_sleeps, ee_writes, ee_foreign, tx_illegal, reg[0x36] >> 8, diary_n, fm_cuts, path_bad);
        }
        else if (line[0] && line[0] != '#') { fprintf(stderr, "bad command: %s\n", line); return 2; }
        fflush(stdout);
    }
    return 0;
}
