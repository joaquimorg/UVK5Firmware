// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Serial link to a PC. Speaks the stock framed protocol plus the display mirror
// and remote control commands of UV-KX, so uv-kx-tools and CHIRP keep working.
#include "link.h"
#include "battery.h"
#include "hal.h"
#include "keys.h"
#include "radio.h"
#include "store.h"
#include "ui.h"
#include "util.h"
#include "version.h"

static const uint8_t key[16] = {0x16,0x6C,0x14,0xE6,0x2E,0x91,0x0D,0x40,0x21,0x35,0xD5,0x40,0x13,0x03,0xE9,0x80};
static uint8_t  in[4 + 256 + 4];
static uint16_t n;
static bool     crypt = true, mirror, reload;
static uint32_t session, last_at, write_at;
static union { uint32_t align; uint8_t b[160]; } out;

// A mirror nobody talks to any more keeps running, but no longer keeps the radio from saving power.
bool link_active(void)  { return last_at && hal_ms() - last_at < (mirror ? 60000u : 6000u); }
bool link_quiet(void)   { return !last_at || hal_ms() - last_at > 5000; }
bool link_writing(void) { return write_at && hal_ms() - write_at < 3000; }

static uint16_t u16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }

static void reply(uint16_t id, uint16_t size)       // payload already at out.b + 4
{
    uint8_t h[4] = {0xAB, 0xCD, size + 4, (size + 4) >> 8}, t[4] = {0xFF, 0xFF, 0xDC, 0xBA};
    out.b[0] = id; out.b[1] = id >> 8; out.b[2] = size; out.b[3] = size >> 8;
    size += 4;
    if (crypt) {
        for (int i = 0; i < size; i++) out.b[i] ^= key[i & 15];
        t[0] ^= key[size & 15]; t[1] ^= key[(size + 1) & 15];
    }
    hal_uart_put(h, 4);
    hal_uart_put(out.b, size);
    hal_uart_put(t, 4);
}

static void ack(uint16_t cmd, bool ok) { out.b[4] = cmd; out.b[5] = cmd >> 8; out.b[6] = ok; reply(0x0B81, 3); }

void link_send(uint16_t id, const void *data, uint8_t n)
{
    if (!link_active() || n > sizeof(out.b) - 8u) return;
    memcpy(out.b + 4, data, n);
    reply(id, n);
}

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static void handle(const uint8_t *c, uint16_t len)
{
    const uint16_t id = u16(c);
    uint8_t *d = out.b + 4;
    memset(out.b, 0, sizeof(out.b));
    last_at = hal_stamp();
    if (radio_state == RS_SLEEP) radio_wake();
    switch (id) {
        case 0x0514:
            session = u32(c + 4);
            strcpy((char *)d, VERSION);
            reply(0x0515, 36);
            break;
        case 0x051B: {
            const uint8_t sz = c[6];
            if (u32(c + 8) != session || sz > 128) break;
            d[0] = c[4]; d[1] = c[5]; d[2] = sz;
            for (int i = 0; i < sz; i += 32) hal_ee_read(u16(c + 4) + i, d + 4 + i, sz - i > 32 ? 32 : sz - i);
            reply(0x051C, sz + 4);
            break;
        }
        case 0x051D: {
            const uint16_t a = u16(c + 4);
            if (u32(c + 8) != session || c[6] > len - 12) break;
            bool ok = true;
            for (int i = 0; i + 8 <= c[6]; i += 8) {
                uint8_t b[8];
                memcpy(b, c + 12 + i, 8);
                ok &= store_write(a + i, b);
            }
            write_at = last_at;
            reload = true;
            if (!ok) break;                          // refused: the PC sees a timeout, not a false success
            d[0] = a; d[1] = a >> 8;
            reply(0x051E, 2);
            break;
        }
        case 0x05DD: hal_reset(); break;
        case 0x0601:                                 // read a BK4819 register (diagnostics)
            d[0] = c[4];
            d[1] = bk_read(c[4] & 0x7F); d[2] = bk_read(c[4] & 0x7F) >> 8;
            reply(0x0601, 3);
            break;
        case 0x0A03: mirror = true; ui_redraw(); break;
        case 0x0A04: mirror = false; break;
        case 0x0B01: ack(id, keys_remote(c[4], c[5])); break;
        case 0x0B02: {
            const vfo_t *v = &vfo[cfg.cur];
            d[0] = cfg.cur;
            d[1] = ui_screen_id();
            d[2] = radio_state == RS_TX ? 1 : radio_state == RS_RX ? 4 : radio_state == RS_SLEEP ? 5 : 0;
            d[3] = radio_state == RS_TX;
            put32(d + 4, radio_rx_freq(&vfo[rxv]));
            put32(d + 8, radio_tx_freq(v));
            d[12] = v->mod; d[13] = v->bw; d[14] = v->pwr; d[15] = v->ch; d[16] = cfg.squelch; d[17] = radio_sleeps;
            const uint16_t r = bk_read(0x67) & 0x1FF, mv = battery_mv();
            d[18] = r; d[19] = r >> 8; d[20] = mv; d[21] = mv >> 8;
            reply(0x0B82, 22);
            break;
        }
        case 0x0B03: case 0x0B04: case 0x0B05: {
            const uint8_t x = c[4];
            const bool ok = id == 0x0B03 ? x >= 1 && x < PWR_N : id == 0x0B04 ? x < 2 : x < MOD_N;
            if (ok && radio_state != RS_TX) {
                vfo_t *v = &vfo[cfg.cur];
                *(id == 0x0B03 ? &v->pwr : id == 0x0B04 ? &v->bw : &v->mod) = x;
                radio_retune(); store_dirty(); ui_redraw();
            }
            ack(id, ok);
            break;
        }
        case 0x0B11:                                 // UVKx-FW: a tone on the speaker {hz, ms, settle ms, gain}
            ack(id, len >= 11 && u16(c + 6) <= 2000 && u16(c + 8) <= 500 && radio_try_tone(u16(c + 4), u16(c + 6), u16(c + 8), c[10]));
            break;
        case 0x0620: ack(id, len >= 4 && aprs_try(c + 4, len - 4)); break;       // UVKx-FW: APRS receiver settings to try
        case 0x0B12:                                 // UVKx-FW: crash on purpose, to see that the radio recovers
            if (len >= 8 && u32(c + 4) == 0x21475542) hal_crash();   // "BUG!"
            break;
        case 0x0B10:                                 // UVKx-FW: calibration writes on/off
            store_unlocked = len >= 8 && u32(c + 4) == 0x4C414321;   // "!CAL"
            ack(id, store_unlocked);
            break;
    }
}

void link_poll(void)
{
    int b;
    while ((b = hal_uart_get()) >= 0) {
        if (n == 0 && b != 0xAB) continue;
        if (n == 1 && b != 0xCD) { n = b == 0xAB; continue; }
        in[n++] = b;
        if (n < 4) continue;
        const uint16_t len = u16(in + 2);
        if (len < 4 || len > 256) { n = 0; continue; }
        if (n < len + 8) continue;
        n = 0;
        if (in[len + 6] != 0xDC || in[len + 7] != 0xBA) continue;
        uint8_t *c = in + 4;
        if (u16(c) == 0x0514) crypt = false;         // same convention as the stock protocol
        if (u16(c) == 0x6902) crypt = true;
        if (crypt) for (int i = 0; i < len + 2; i++) c[i] ^= key[i & 15];
        if (crc16(c, len) == u16(c + len)) handle(c, len);
    }
    if (reload && !link_writing()) {
        reload = false;
        store_init();
        radio_squelch_reload();
        radio_retune();
        ui_redraw();
    }
}

void link_mirror(const uint8_t f[8][128])
{
    static const uint8_t h[2] = {0xAB, 0xED};
    if (!mirror || hal_uart_space() < 1026) return;  // skip the frame, never stall the radio
    hal_uart_put(h, 2);
    hal_uart_put(f, 1024);
}
