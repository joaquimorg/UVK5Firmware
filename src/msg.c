// Copyright (c) 2026 joaquim.org
// Portions Copyright (c) 2023 Dual Tachyon and the UV-K5 open firmware contributors, see NOTICE
// SPDX-License-Identifier: Apache-2.0
#include "msg.h"
#include "hal.h"
#include "radio.h"
#include "store.h"
#include "ui.h"
#include "util.h"

msg_t   msg_log[MSG_KEEP];
uint8_t msg_unread;

static uint8_t  rx[MSG_FRAME + 2], rx_n;
static bool     rx_on;
static uint32_t wait_at, ack_at, ping_at;
static uint8_t  seq, ack_seq, ack_rssi, ack_vfo;     // answer on the VFO the message came in
static uint16_t ack_delay;
static uint32_t ack_freq;
static bool     pinging, ack_ping;
static uint8_t  seen_seq, seen_sum;       // drops repeats of the frame just heard

#define EE_MSG 0x1C60                     // 4 x 40 bytes
#define ACK_TIMEOUT 6000
#define PING_TIMEOUT 10000                 // several stations answer a ping, one after the other

static const char ESC3[] = "\x1b\x1b\x1b";

// --- modem ---------------------------------------------------------------------

#define R59 (15u << 4 | 1u << 3)          // 16 byte preamble, 4 byte sync

static void modem_common(uint8_t rx_gain, uint8_t size)
{
    bk_write(0x70, 1u << 7 | 96);
    bk_write(0x72, 0x3065);
    bk_write(0x58, 1u << 13 | 7u << 10 | rx_gain << 8 | 1u << 1 | 1);
    bk_write(0x5A, 0x5555);
    bk_write(0x5B, 0x55AA);
    bk_write(0x5C, 0x5625);
    bk_write(0x5D, size << 8);
    bk_write(0x59, 1u << 15 | 1u << 14 | R59);
}

void msg_modem_rx(void)
{
    modem_common(3, MSG_FRAME + 2);
    bk_write(0x5E, 64u << 3 | 1);
    bk_write(0x59, 1u << 12 | R59);
    rx_on = false;
}

bool msg_receiving(void)
{
    return rx_on;
}

static void take_word(void)
{
    const uint16_t w = bk_read(0x5F);
    if (rx_n < sizeof(rx)) rx[rx_n++] = w;
    if (rx_n < sizeof(rx)) rx[rx_n++] = w >> 8;
}

void msg_modem_event(uint16_t ev)
{
    // Words come every 13 ms and the chip drops what was not collected when the frame ends.
    // The main loop can be late (display, EEPROM, PC), so stay here until the frame is complete.
    if (!(ev & 1u << 1)) return;
    rx_on = true;
    rx_n = 0;
    memset(rx, 0, sizeof(rx));
    hal_speaker(false);                               // spare the listener the modem noise
    const uint32_t start = hal_ms();
    while (hal_ms() - start < 500) {
        if (ev & 1u << 12) take_word();
        if (ev & 1u << 13 || rx_n >= MSG_FRAME) break;
        hal_delay_ms(1);
        ev = 0;
        if (bk_read(0x0C) & 1) { bk_write(0x02, 0); ev = bk_read(0x02); }
    }
    rx_on = false;
    if (rx_n >= 2 + MSG_TEXT) msg_frame_in(rx);       // a V1.0 frame that lost its end still has its text
    radio_retune();
}

static bool send_frame(const uint8_t f[MSG_FRAME], uint8_t which)
{
    if (radio_tx_start_on(which) != TXE_OK) return false;
    ui_draw_now();
    hal_delay_ms(700);                                // wakes receivers that are saving power
    const uint16_t r40 = bk_read(0x40), r2b = bk_read(0x2B), r51 = bk_read(0x51);
    bk_write(0x51, 0);
    bk_write(0x40, (r40 & 0xF000) | (vfo[which].bw ? 850 : 1050));
    bk_write(0x2B, 5);
    modem_common(0, MSG_FRAME);
    bk_write(0x59, R59);
    bk_write(0x3F, 1u << 15);
    hal_delay_ms(100);
    for (int i = 0; i < MSG_FRAME; i += 2) bk_write(0x5F, f[i + 1] << 8 | f[i]);
    bk_write(0x59, 1u << 11 | R59);
    for (int t = 0; t < 200; t++) {
        hal_delay_ms(5);
        if (bk_read(0x0C) & 1) {
            bk_write(0x02, 0);
            if (bk_read(0x02) & 1u << 15) break;
        }
    }
    hal_delay_ms(10);
    bk_write(0x59, R59);
    bk_write(0x58, 0);
    bk_write(0x70, 0);
    bk_write(0x40, r40);
    bk_write(0x2B, r2b);
    bk_write(0x51, r51);
    radio_tx_cut();                                   // V1.0 acknowledges within about 60 ms
    return true;
}

// --- protocol -------------------------------------------------------------------

void msg_frame_build(uint8_t f[MSG_FRAME], const char *text, uint8_t len, uint8_t sq)
{
    memset(f, 0, MSG_FRAME);
    f[0] = 'M'; f[1] = 'S';
    memcpy(f + 2, text, len > MSG_TEXT ? MSG_TEXT : len);
    memcpy(f + 32, cfg.call, strlen(cfg.call));
    f[48] = 'E';
    f[49] = sq;
    const uint16_t c = crc16(f, 50);
    f[50] = c; f[51] = c >> 8;
}

static void persist(void)
{
    uint8_t b[40];
    for (int i = 0; i < 4; i++) {
        memset(b, 0, sizeof(b));
        if (msg_log[i].flags & MF_USED) {
            memcpy(b, msg_log[i].who, MSG_ID);
            memcpy(b + 8, msg_log[i].text, 30);
            b[38] = msg_log[i].flags & ~MF_WAIT;
            b[39] = msg_log[i].rssi;
        }
        for (int j = 0; j < 40; j += 8) {
            uint8_t w[8];
            memcpy(w, b + j, 8);
            store_write(EE_MSG + i * 40 + j, w);
        }
    }
}

void msg_init(void)
{
    uint8_t b[40];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 40; j += 8) hal_ee_read(EE_MSG + i * 40 + j, b + j, 8);
        if (b[38] == 0xFF || !(b[38] & MF_USED)) continue;
        memcpy(msg_log[i].who, b, MSG_ID);
        memcpy(msg_log[i].text, b + 8, MSG_TEXT);
        msg_log[i].flags = b[38];
        msg_log[i].rssi = b[39];
    }
}

static msg_t *push(const char *who, const char *text, uint8_t flags)
{
    memmove(&msg_log[1], &msg_log[0], sizeof(msg_t) * (MSG_KEEP - 1));
    msg_t *m = &msg_log[0];
    memset(m, 0, sizeof(*m));
    strncpy(m->who, who, MSG_ID);
    strncpy(m->text, text, MSG_TEXT);
    m->flags = flags | MF_USED;
    m->at = hal_ms();
    return m;
}

static bool send_text(const char *text, uint8_t len, const char *shown, uint8_t flags)
{
    uint8_t f[MSG_FRAME];
    msg_frame_build(f, text, len, ++seq);
    if (!send_frame(f, cfg.cur)) return false;
    push("", shown, flags | MF_MINE | MF_WAIT);
    pinging = flags & MF_PING;
    wait_at = hal_stamp();
    persist();
    ui_redraw();
    return true;
}

bool msg_send(const char *t) { return *t && send_text(t, strlen(t), t, 0); }
bool msg_ping(void) { return send_text("\x1b\x1b\x1bPING", 7, "Ping", MF_PING); }
bool msg_busy(void) { return wait_at || ack_at; }
bool msg_expecting(void) { return (ack_at && ack_ping) || (wait_at && hal_ms() - wait_at < (pinging ? PING_TIMEOUT : 2500)); }

// Every station that hears a ping answers it, so each picks its own moment.
static uint16_t dice(void)
{
    const uint32_t now = hal_ms();
    uint8_t b[sizeof(cfg.call) + 6];
    const uint16_t n1 = bk_read(0x67), n2 = bk_read(0x65);
    memcpy(b, cfg.call, sizeof(cfg.call));
    memcpy(b + sizeof(cfg.call), &now, 4);
    b[sizeof(b) - 2] = n1; b[sizeof(b) - 1] = n2;
    return crc16(b, sizeof(b)) >> 4;
}

uint8_t msg_turn(void) { return ack_at && ack_ping ? ack_vfo : 2; }

static void answer(uint8_t on, uint8_t sq, uint8_t rssi, bool ping)
{
    ack_seq = sq; ack_rssi = rssi; ack_vfo = on; ack_ping = ping;
    ack_freq = radio_tx_freq(&vfo[on]);
    ack_delay = ping ? 400 + dice() % 16 * 100 : 400;
    ack_at = ping_at = hal_stamp();
}

static bool already(const char *who)          // answered our last ping before
{
    for (int i = 0; i < MSG_KEEP; i++) {
        if (!strcmp(msg_log[i].who, who)) return true;
        if (msg_log[i].flags & MF_MINE) break;
    }
    return false;
}

static void clean(char *d, const uint8_t *s, int n)
{
    int i = 0;
    for (; i < n && s[i] && s[i] != 0xFF; i++) d[i] = s[i] >= 32 && s[i] < 127 ? s[i] : ' ';
    while (i && d[i - 1] == ' ') i--;
    d[i] = 0;
}

void msg_frame_in(const uint8_t f[MSG_FRAME])
{
    char who[MSG_ID + 1], text[MSG_TEXT + 1];
    if (f[0] != 'M' || f[1] != 'S') return;
    const bool ours = f[48] == 'E';
    if (ours && crc16(f, 50) != (f[50] | f[51] << 8)) return;
    clean(who, f + 32, MSG_ID);
    const uint8_t on = rxv;                           // the sound of a message brings the receiver back to the selected VFO
    const uint8_t rssi = clampi(-radio_dbm(radio_rx_freq(&vfo[rxv])), 0, 255);

    if (!memcmp(f + 2, ESC3, 3)) {
        if (!memcmp(f + 5, "RCVD", 4)) {
            for (int i = 0; i < MSG_KEEP; i++) {
                msg_t *m = &msg_log[i];
                if (!(m->flags & MF_MINE)) continue;
                if (ours && f[9] != seq) break;        // acknowledges something older
                if (m->flags & MF_PING && m->flags & MF_ACKED) {       // one more station heard the ping
                    if (!wait_at || already(*who ? who : "?")) break;
                    push(*who ? who : "?", "Heard your ping", 0)->rssi = rssi;
                    persist();
                    ui_redraw();
                    break;
                }
                strcpy(m->who, *who ? who : "?");
                m->flags = (m->flags | MF_ACKED) & ~MF_WAIT;
                m->rssi = ours ? f[10] : 0;
                if (!(m->flags & MF_PING)) wait_at = 0;
                persist();
                ui_redraw();
                break;
            }
        } else if (!memcmp(f + 5, "PING", 4) && cfg.ack) {
            answer(on, f[49], rssi, true);
        }
        return;
    }
    clean(text, f + 2, MSG_TEXT);
    const uint8_t sum = crc16(f, 48);
    const bool repeat = ours && f[49] == seen_seq && sum == seen_sum && msg_log[0].flags & MF_USED;
    seen_seq = f[49]; seen_sum = sum;
    if (!repeat) {
        push(*who ? who : "?", text, ours ? 0 : MF_LEGACY)->rssi = rssi;
        if (msg_unread < 9) msg_unread++;
        persist();
        ui_message_arrived();
    }
    if (cfg.ack) answer(on, f[49], rssi, false);
}

void msg_tick(void)
{
    const uint32_t now = hal_ms();
    if (wait_at && now - wait_at > (pinging ? PING_TIMEOUT : ACK_TIMEOUT)) {
        wait_at = 0;
        for (int i = 0; i < MSG_KEEP; i++) msg_log[i].flags &= ~MF_WAIT;
        ui_redraw();
    }
    // Too late (the radio was sweeping) or tuned elsewhere meanwhile: no answer is better than a stray one.
    if (ack_at && (now - ack_at > 5000 || radio_tx_freq(&vfo[ack_vfo]) != ack_freq)) ack_at = 0;
    if (ack_at && ack_ping && radio_occupied()) {       // another station answers first: take a new turn after it
        ack_delay = 100 + dice() % 12 * 100;
        ack_at = now - ping_at > PING_TIMEOUT - 2500 ? 0 : hal_stamp();
    } else if (ack_at && now - ack_at > ack_delay && radio_state != RS_RX && radio_state != RS_TX) {
        char t[9];
        uint8_t f[MSG_FRAME];
        memcpy(t, "\x1b\x1b\x1bRCVD", 7);
        t[7] = ack_seq; t[8] = ack_rssi;
        ack_at = 0;
        msg_frame_build(f, t, 9, ack_seq);
        send_frame(f, ack_vfo);
    }
}
