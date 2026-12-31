// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#ifndef RADIO_H
#define RADIO_H
#include <stdbool.h>
#include <stdint.h>
#include "store.h"

enum { RS_IDLE, RS_RX, RS_TX, RS_SLEEP };
enum { TXE_OK, TXE_PLAN, TXE_MODE, TXE_BATTERY, TXE_BUSY, TXE_PC };

extern vfo_t    vfo[2];
extern uint8_t  rxv;               // VFO being listened to (dual watch moves it)
extern uint8_t  radio_state;
extern bool     radio_monitor;
extern bool     radio_owned;       // an app drives the receiver directly
extern int16_t  radio_level;       // last RSSI in dBm
extern uint32_t radio_tx_since;
extern uint32_t radio_sleeps;

void radio_init(void);
void radio_retune(void);           // re-apply the selected VFO, back to idle
void radio_poll(void);             // every 10 ms
bool radio_freq_ok(uint32_t f);
uint8_t radio_band(uint32_t f);
uint32_t radio_tx_freq(const vfo_t *v);
uint32_t radio_rx_freq(const vfo_t *v);
bool radio_tx_allowed(uint32_t f);
uint8_t radio_tx_afsk(const vfo_t *v, int (*next)(void));     // a packet in 1200/2200 Hz tones, levels from next() until it gives -1
uint8_t radio_tx_start(void);      // on the selected VFO, returns TXE_xxx
uint8_t radio_tx_start_on(uint8_t which);
void radio_tx_stop(void);
void radio_tx_cut(void);           // end at once, no tail: the answer to a message comes quickly
void radio_beep(uint16_t hz, uint16_t ms);
void radio_tone(uint16_t hz, uint16_t ms);   // over the air, while transmitting
bool radio_notes_begin(bool air);  // air: while transmitting, else speaker only
bool radio_note(uint16_t hz, uint16_t ms, bool air);     // false when a key cut a preview short
void radio_notes_end(bool air);
bool radio_answering(void);        // PTT now goes to the other VFO, the one just heard
bool radio_voice(void);            // the voice detector hears the microphone
void radio_volume_sample(uint8_t vol);
bool radio_try_tone(uint16_t hz, uint16_t ms, uint16_t settle, uint8_t gain);
void radio_click(uint16_t hz);     // key beep, silent whenever it would disturb reception
void radio_wake(void);             // postpone power save
void radio_squelch_reload(void);
uint8_t radio_tx_bias(uint32_t f, uint8_t pwr);

// Direct receiver control for the sweeping apps.
void     radio_take(void);
void     radio_give(void);
int16_t  radio_measure(uint32_t f);          // tune, settle, dBm
void     radio_sweep_bw(uint32_t step);
void     radio_listen(const vfo_t *v);       // squelch bypassed
void     radio_listen_gate(bool open);       // mute or unmute while listening
void     radio_listen_quiet(void);               // speaker off, modem on
bool     radio_carrier(void);                // is there a signal? ask every 10 ms or slower
bool     radio_occupied(void);
bool     radio_confirm(const vfo_t *v);      // tunes silently, up to 250 ms
int16_t  radio_dbm(uint32_t f);
bool     radio_find_start(void);
bool     radio_find_freq(uint32_t *f);
void     radio_find_code_start(uint32_t f);
bool     radio_find_code(uint8_t *type, uint8_t *code);
void     radio_find_stop(void);
#endif
