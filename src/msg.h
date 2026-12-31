// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Text messages over the BK4819 FFSK 1200/1800 modem.
//
// Air frame, always 52 bytes, a superset of the UV-KX V1.0 messenger so both
// firmwares can talk to each other:
//   0  'M' 'S'
//   2  text, up to 29 chars, zero padded (byte 31 is 0)
//   32 sender id, zero padded (16)
//   48 'E' marks a UVKx-FW frame (V1.0 sends zeros here: no checksum)
//   49 sequence number
//   50 CRC-16 of bytes 0..49, little endian
// Service frames start their text with ESC ESC ESC:
//   "RCVD" seq rssi   acknowledgement, rssi = -dBm as heard by the other side
//   "PING"            asks every UVKx-FW in range for an acknowledgement
#ifndef MSG_H
#define MSG_H
#include <stdbool.h>
#include <stdint.h>

enum { MSG_FRAME = 52, MSG_TEXT = 29, MSG_ID = 8, MSG_KEEP = 8 };
enum { MF_MINE = 1, MF_ACKED = 2, MF_WAIT = 4, MF_PING = 8, MF_LEGACY = 16, MF_USED = 128 };

typedef struct {
    char    who[MSG_ID + 1];          // sender, or who acknowledged mine
    char    text[MSG_TEXT + 1];
    uint8_t flags, rssi;              // rssi as -dBm: received level, or reported by the peer
    uint32_t at;
} msg_t;

extern msg_t   msg_log[MSG_KEEP];     // 0 = newest
extern uint8_t msg_unread;

void msg_init(void);
bool msg_send(const char *text);      // false when transmitting is not possible
bool msg_ping(void);
void msg_tick(void);
bool msg_busy(void);                  // expecting or preparing an acknowledgement
uint8_t msg_turn(void);                 // VFO on which a ping waits for its answer, 2 if none
bool msg_expecting(void);             // just sent one: stay on its VFO for the receipt
bool msg_receiving(void);
void msg_modem_rx(void);              // called by the radio core
void msg_modem_event(uint16_t ev);
void msg_frame_in(const uint8_t f[MSG_FRAME]);
void msg_frame_build(uint8_t f[MSG_FRAME], const char *text, uint8_t len, uint8_t seq);
#endif
