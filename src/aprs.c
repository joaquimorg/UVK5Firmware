// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// APRS: who is on the air, where, how far and in which direction; my position and messages, when asked.
// Nothing is sent by itself but the answer to a message, and only with Msg receipts on.
//
// APRS is AFSK at 1200 Bd with 1200 and 2200 Hz, which the FFSK modem of the BK4819 does not offer.
// Measured on a radio: its 1200/2400 detector copes with 2200 Hz when it is given the bandwidth
// meant for 1200/1800; every other combination stays silent. The modem is told to take a run of HDLC
// flags for its sync word and hands over everything after it, the rest is done in ax25.c.
#include "ax25.h"
#include "link.h"
#include "radio.h"
#include "ui.h"
#include "util.h"

enum { HEARD_N = 10, ROWS = 3, LEN = 400, TURN = 120, EE_LOCATOR = 0x1C28, EE_CALL = 0x1C50 };
typedef struct {
    report_t r;
    uint32_t at;
    uint16_t count;
    uint8_t  rssi;
    bool     mended;                     // one wrong bit was found and put right, or so it seems
} station_t;

static station_t heard[HEARD_N];
static uint8_t   heard_n, sel, top, flip, level;
static bool      own_vfo, sound, detail, open_now, homed;
static uint16_t  bad;
static uint32_t  armed_at, told_at;
static uint16_t  syncs, good, mended;
static ax25_t    ax;
static char      locator[9], mine[10];         // my callsign for APRS
static place_t   home;

// Waiting to be sent: [MINE] a position or a message, repeated until it is acknowledged, [ANSWER] an acknowledgement.
enum { MINE, ANSWER, MESSAGE = 36 };
static struct { char info[MESSAGE + 20]; uint32_t at, since; uint8_t left; } out[2];
static char      to[REP_NAME + 1], message[MESSAGE + 1];
static uint8_t   number;                  // of my last message, 1..99

static uint32_t freq(void) { return own_vfo ? radio_rx_freq(&vfo[cfg.cur]) : 14480000; }

// --- modem -----------------------------------------------------------------------------------

// Receiver settings tried from a PC (tools/aprs.py): only registers that cannot start a transmission,
// put back as they were afterwards.
static struct { uint8_t reg; uint16_t val, was; } tries[8];
static uint8_t tries_n;
static void untry(void) { while (tries_n) { tries_n--; bk_write(tries[tries_n].reg, tries[tries_n].was); } }

// After NRZI a run of flags is seven bits of one level and one of the other, whatever the byte
// alignment. Which level depends on the sender, so both are tried in turns.
static void arm(void)
{
    const uint16_t sync = flip ? 0xFEFE : 0x0101;
    bk_write(0x70, 1u << 7 | 96);
    bk_write(0x72, 0x3065);
    bk_write(0x58, 4u << 10 | 3u << 8 | 1u << 1 | 1);
    bk_write(0x5A, sync);
    bk_write(0x5B, sync);
    bk_write(0x5C, 0x5625);
    bk_write(0x5D, (LEN & 0xFF) << 8 | (LEN >> 8) << 5);
    bk_write(0x5E, 64u << 3 | 1);
    for (int i = 0; i < tries_n; i++) bk_write(tries[i].reg, tries[i].val);
    bk_write(0x59, 3u << 14 | 1u << 3);
    bk_write(0x59, 1u << 12 | 1u << 3);
    bk_write(0x02, 0);
    armed_at = hal_ms();
}

static void tune(void)
{
    vfo_t v;
    vfo_defaults(&v, freq());
    v.mod = MOD_FM;
    v.bw = 0;                                            // wide
    v.rx_type = 0;
    radio_listen(&v);
    radio_listen_quiet();
    open_now = false;
    arm();
}

// --- sending ---------------------------------------------------------------------------------

// The callsign on the air is an amateur one, apart from the name used in Messages: one or two characters,
// a digit, and up to four more that end in a letter. Then an SSID, 7 (a handheld) unless it has one.
static bool me(char *b)
{
    char *p = s_str(b, mine);
    uint8_t n = 0, ssid = 0;
    while (b[n] && b[n] != '-') { if (!((b[n] >= '0' && b[n] <= '9') || (b[n] >= 'A' && b[n] <= 'Z'))) return false; n++; }
    if (n < 4 || n > 6 || b[n - 1] < 'A' || !((b[1] <= '9' && b[0] >= 'A') || b[2] <= '9')) return false;
    if (!b[n]) { s_str(p, "-7"); return true; }
    for (const char *c = b + n + 1; *c; c++) { if (*c < '0' || *c > '9' || ssid > 15) return false; ssid = ssid * 10 + *c - '0'; }
    return b[n + 1] && ssid && ssid < 16;
}

static void queue(uint8_t slot, uint8_t times, uint16_t wait) { out[slot].left = times; out[slot].since = hal_ms(); out[slot].at = hal_ms() + wait; }

static ax25_tx_t sending;
static int next_level(void) { return ax25_next(&sending); }

static void send(uint8_t slot)
{
    static uint8_t f[AX25_BUILT];
    char call[12];
    vfo_t v;
    if (!me(call)) { out[slot].left = 0; return; }
    vfo_defaults(&v, freq());
    v.mod = MOD_FM;
    v.bw = v.dir = v.rev = v.tx_type = v.rx_type = 0;
    v.pwr = vfo[cfg.cur].pwr;
    sending = (ax25_tx_t){.f = f, .n = ax25_build(f, call, out[slot].info)};
    ui_toast(slot == ANSWER ? "Answering" : "Sending");
    ui_draw_now();
    const uint8_t no = radio_tx_afsk(&v, next_level);
    tune();
    if (no) { out[slot].left = 0; ui_toast(no == TXE_BATTERY ? "Low battery" : no == TXE_PC ? "PC is writing" : "TX not allowed"); return; }
    if (--out[slot].left) queue(slot, out[slot].left, out[slot].left == 2 ? 8000 : 16000);
    else if (slot == MINE) { if (to[0]) { queue(MINE, 1, 16000); out[MINE].info[0] = 0; } else ui_toast("Position sent"); }       // an empty one waits for the last answer
}

static void send_tick(bool busy)
{
    const uint32_t now = hal_ms();
    for (int i = ANSWER; i >= MINE; i--) {
        if (!out[i].left || (int32_t)(now - out[i].at) < 0) continue;
        if (!out[i].info[0]) { out[i].left = 0; to[0] = 0; ui_toast("No answer"); continue; }
        if (now - out[i].since > 40000) { out[i].left = 0; to[0] = 0; ui_toast("Channel busy"); continue; }
        if (busy) { out[i].at = now + 200 + (bk_read(0x67) ^ now) % 16 * 50; continue; }       // everybody waits a different while
        send(i);
        return;
    }
}

static void call_done(void)
{
    char b[16];
    const bool ok = !mine[0] || me(b);
    if (ok) {
        memset(b, 0, sizeof(b));
        memcpy(b, mine, strlen(mine));
        store_write(EE_CALL, b);
        store_write(EE_CALL + 8, b + 8);
    }
    ui_go(&scr_aprs);                                      // loads what is stored
    ui_toast(!ok ? "Not a callsign" : mine[0] ? "Callsign saved" : "Callsign erased");
}
static void ask_call(void) { edit_open("APRS CALLSIGN", mine, 9, call_done); }

static void send_position(void)
{
    char call[12];
    if (!me(call)) { ask_call(); return; }
    if (!homed) { ui_toast("F: set my locator"); return; }
    to[0] = 0;
    out[MINE].info[0] = '=';
    s_str(place_aprs(out[MINE].info + 1, &home, '['), "UVKx-FW");
    queue(MINE, 1, 0);
}

static void message_done(void)
{
    char call[12], *p;
    ui_go(&scr_aprs);
    if (!message[0]) return;
    if (!me(call)) { ask_call(); return; }
    number = number % 99 + 1;
    p = s_str(out[MINE].info, ":");
    p = s_str(p, to);
    while (p < out[MINE].info + 10) *p++ = ' ';
    p = s_str(s_str(p, ":"), message);
    s_pad(s_str(p, "{"), number, 2);
    queue(MINE, 3, 0);
}

// A message for me: say so and acknowledge it. True when there is nothing to show in the list.
static bool for_me(const report_t *r)
{
    char call[12], ack[8];
    if (!me(call)) return false;
    if (!strcmp(r->name, call)) { if (r->via[0]) ui_toast("Repeated for you"); return true; }      // a repeater heard me
    if (strcmp(r->to, call)) return false;
    s_pad(s_str(ack, "ack"), number, 2);
    if (!strncmp(r->text, "ack", 3) || !strncmp(r->text, "rej", 3)) {
        if (to[0] && !strncmp(r->text, ack, 5)) { out[MINE].left = 0; to[0] = 0; ui_toast("Message received"); }
        return true;
    }
    const char *id = strrchr(r->text, '{');
    if (id && id[1] && cfg.ack) {
        char *p = s_str(out[ANSWER].info, ":");
        p = s_str(p, r->name);
        while (p < out[ANSWER].info + 10) *p++ = ' ';
        p = s_str(p, ":ack");
        for (int i = 1; i <= 5 && id[i] && id[i] != '}'; i++) *p++ = id[i];
        *p = 0;
        queue(ANSWER, 1, 500);
    }
    return false;
}

static void took_frame(bool guessed)
{
    report_t r;
    if (guessed) mended++; else good++;
    if (ax.n <= 150) {                                   // for a PC that listens in: level, then the frame
        uint8_t b[151] = {level | (guessed ? 0x80 : 0)};
        memcpy(b + 1, ax.buf, ax.n);
        link_send(0x0621, b, ax.n + 1);
    }
    if (!aprs_parse(&r, ax.buf, ax.n) || for_me(&r)) return;
    int i = 0;
    while (i < heard_n && strcmp(heard[i].r.name, r.name)) i++;
    station_t s = {r, 0, 0, 0, guessed};
    if (i < heard_n) {
        const station_t *o = &heard[i];
        s.count = o->count;
        if (!r.placed && o->r.placed) { s.r.placed = true; s.r.at = o->r.at; }        // a status does not move it
    } else if (heard_n < HEARD_N) heard_n++;
    else i = HEARD_N - 1;
    memmove(&heard[1], &heard[0], i * sizeof(station_t));
    s.at = hal_ms();
    s.count++;
    s.rssi = level;
    heard[0] = s;
    // the newest goes on top; whoever is being read stays selected
    if (sel == i && (detail || i)) sel = 0;
    else if (sel < i && (sel || detail)) sel++;
    sel = clampi(sel, 0, heard_n - 1);
    top = list_top(top, sel, heard_n, ROWS, 0);
    const uint8_t n = strcspn(mine, "-");
    if (n && !strncmp(r.to, mine, n) && (!r.to[n] || r.to[n] == '-')) ui_toast("Message for you");
}

static void tell(void)
{
    const uint16_t c[4] = {syncs, good, mended, bad};
    link_send(0x0622, c, sizeof(c));
}

// Words come every 13 ms and wait for nobody: stay here until the station stops.
static void capture(uint16_t ev)
{
    uint32_t alive = hal_ms(), word = alive;
    uint8_t idle = 0;
    level = clampi(-radio_dbm(freq()), 0, 127);
    syncs++;
    ax25_reset(&ax);
    for (uint16_t n = 0;;) {
        const uint32_t now = hal_ms();
        if (ev & 1u << 12) {
            const uint16_t w = bk_read(0x5F);
            word = now;
            n += 2;
            for (int i = 0; i < 16; i++) if (ax25_bit(&ax, w >> (i < 8 ? 7 - i : 23 - i) & 1)) took_frame(false);
            idle = ax.open ? 0 : idle + 1;
        }
        if (radio_carrier()) alive = now;
        // The squelch only decides when nothing sensible arrives: the modem hears weaker signals than it does.
        if (ev & 1u << 13 || n >= LEN || idle > 20 || (idle > 3 && now - alive > 60) || now - word > 150 || hal_key() == K_EXIT || hal_ptt()) break;
        hal_delay_ms(1);
        ev = 0;
        if (bk_read(0x0C) & 1) { bk_write(0x02, 0); ev = bk_read(0x02); }
    }
    if (ax25_repair(&ax)) { took_frame(true); ax.bad--; }
    bad += ax.bad;
    tell();
    ui_light();
    ui_redraw();
}

// --- screen ----------------------------------------------------------------------------------

static void home_load(void)
{
    hal_ee_read(EE_LOCATOR, locator, 8);
    homed = place_locator(&home, locator);
    if (!homed) locator[0] = 0;
    char b[12];
    hal_ee_read(EE_CALL, mine, 9);
    mine[9] = 0;
    if (!me(b)) { strcpy(mine, cfg.call); if (!me(b)) mine[0] = 0; }
}

static void locator_done(void)
{
    char b[8] = {0};
    place_t p;
    if (locator[0] && !place_locator(&p, locator)) ui_toast("Like IM58JR");
    else { memcpy(b, locator, strlen(locator)); store_write(EE_LOCATOR, b); ui_toast(locator[0] ? "Locator saved" : "Locator erased"); }
    home_load();
}
void aprs_locator(void) { home_load(); edit_open("MY LOCATOR", locator, 8, locator_done); }

static void a_enter(void)
{
    home_load();
    detail = false;
    out[MINE].left = out[ANSWER].left = 0;
    bad = syncs = good = mended = 0;
    radio_take();
    tune();
}
static void a_leave(void) { untry(); radio_listen_gate(false); radio_give(); }

static void a_tick(void)
{
    const uint32_t now = hal_ms();
    if (bk_read(0x0C) & 1) {
        bk_write(0x02, 0);
        const uint16_t ev = bk_read(0x02);
        if (ev & 1u << 1) { capture(ev); arm(); return; }
    }
    const bool busy = radio_carrier(), c = busy && sound;
    if (c != open_now) { open_now = c; if (c) radio_listen_gate(true); else radio_listen_quiet(); }
    if (now - armed_at >= TURN) { flip ^= 1; arm(); }
    send_tick(busy);
    if (now - told_at >= 500) { told_at = now; level = clampi(-radio_dbm(freq()), 0, 255); ui_redraw(); }
}

static void a_key(uint8_t k, uint8_t ev)
{
    if (k == K_UP || k == K_DOWN) {
        if (!heard_n || ev == EV_LONG) return;
        const int dir = k == K_DOWN ? 1 : -1;
        sel = clampi(sel + dir, 0, heard_n - 1);
        top = list_top(top, sel, heard_n, ROWS, dir);
        return;
    }
    if (k == K_F && ev == EV_LONG) { heard_n = sel = top = 0; detail = false; return; }
    if (k == K_MENU && ev == EV_LONG) { send_position(); return; }
    if (ev != EV_TAP) return;
    if (k == K_EXIT) { if (detail) detail = false; else ui_go(&scr_home); }
    else if (k == K_MENU && heard_n) detail ^= 1;
    else if (k == K_F) aprs_locator();
    else if (k == K_0) ask_call();
    else if (k == K_9 && heard_n) {
        static char title[14];
        strcpy(to, heard[sel].r.name);
        s_str(s_str(title, "TO "), to);
        message[0] = 0;
        edit_open(title, message, MESSAGE, message_done);
    }
    else if (k == K_STAR) { own_vfo ^= 1; tune(); ui_toast(own_vfo ? "VFO frequency" : "144.800 MHz"); }
    else if (k == K_SIDE1) { sound ^= 1; ui_toast(sound ? "Sound on" : "Sound off"); }
}

static char *s_where(char *p, const report_t *r, bool full)
{
    static const char *const names[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    uint16_t deg;
    *p = 0;
    if (!r->placed || !homed) return p;
    const uint32_t m = place_distance(&home, &r->at, &deg);
    if (m < 99950) { p = s_int(p, (m + 50) / 1000); *p++ = '.'; p = s_int(p, (m + 50) / 100 % 10); } else p = s_int(p, (m + 500) / 1000);
    p = s_str(s_str(p, " km "), names[(deg * 2 + 45) / 90 & 7]);
    if (full) { *p++ = ' '; p = s_pad(p, deg, 3); }
    return p;
}

static const char *s_text(char *b, const station_t *s)
{
    const report_t *r = &s->r;
    char *p = b;
    if (s->mended) *p++ = '~';
    if (r->to[0]) p = s_str(s_str(s_str(p, "to "), r->to), ": ");
    s_str(p, r->text);
    return b;
}

static void draw_text(const char *s, int y, int lines)      // small, broken at spaces
{
    while (*s && lines--) {
        char l[40];
        int n = 0, cut = 0;
        while (s[n] && n < 39) {
            l[n] = s[n]; l[n + 1] = 0;
            if (gfx_small_width(l) > 127) break;
            n++;
            if (s[n] == ' ' || !s[n]) cut = n;
        }
        if (!cut) cut = n;
        l[cut] = 0;
        gfx_small(0, y, l);
        for (s += cut; *s == ' '; s++) {}
        y += 8;
    }
}

static void a_draw(void)
{
    char b[REP_TEXT + 20], *p;
    if (!heard_n) {
        ui_status("APRS");
        s_freq(b, freq(), 3);
        gfx_center(14, b);
        gfx_center(26, "Listening...");
        p = s_str(s_int(s_str(b, "-"), level), " dBm");
        if (bad) s_str(s_int(s_str(p, "   damaged "), bad), "");
        gfx_small((128 - gfx_small_width(b)) / 2, 39, b);
        if (homed) s_str(s_str(b, "F my locator "), locator); else s_str(b, "F set my locator for distances");
        gfx_small(0, 57, b);
        s_str(s_str(b, "0 "), mine[0] ? mine : "set my callsign");
        gfx_small(0, 49, b);
        if (mine[0] && homed) gfx_small_right(127, 49, "hold MENU sends");
        return;
    }
    if (detail) {
        const station_t *s = &heard[sel];
        ui_status(s->r.name);
        if (!s->r.placed) s_str(b, "No position");
        else if (!homed) s_str(b, "F set my locator");
        else s_where(b, &s->r, true);
        gfx_text(0, 10, b);
        if (s->mended) gfx_small_right(127, 12, "mended");
        p = b;
        if (s->r.moving) { p = s_str(s_int(p, s->r.speed), " km/h to "); p = s_str(s_pad(p, s->r.course, 3), "   "); }
        if (s->r.via[0]) s_str(s_str(p, "via "), s->r.via); else s_str(p, "heard directly");
        gfx_small(0, 21, b);
        if (!s->r.moving) gfx_small_right(127, 21, "9 write");
        gfx_box(0, 27, 128, 1, SET);
        draw_text(s_text(b, s), 30, 3);
        p = s_str(s_age(b, hal_ms() - s->at), " ago   ");
        s_str(s_int(p, s->count), s->count == 1 ? " packet" : " packets");
        gfx_small(0, 57, b);
        s_str(s_int(s_str(b, "-"), s->rssi), " dBm");
        gfx_small_right(127, 57, b);
        return;
    }
    s_int(s_str(b, "APRS "), heard_n);
    ui_status(b);
    const int right = list_bar(10, 53, top, heard_n, ROWS) - 3;
    for (int i = 0; i < ROWS && top + i < heard_n; i++) {
        const station_t *s = &heard[top + i];
        const int y = 10 + i * 18;
        gfx_text(2, y + 1, s->r.name);
        s_where(b, &s->r, false);
        gfx_right(right, y + 1, b);
        s_age(b, hal_ms() - s->at);
        const int w = gfx_small_width(b);
        gfx_small_right(right, y + 11, b);
        s_text(b, s);
        while (b[0] && gfx_small_width(b) > right - w - 8) b[strlen(b) - 1] = 0;
        gfx_small(2, y + 11, b);
        if (top + i == sel) gfx_box(0, y, right + (right < 125 ? 2 : 3), 18, XOR);
    }
}
bool aprs_try(const uint8_t *p, uint16_t n)               // {register, value, value >> 8} each
{
    static const uint8_t safe[] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x2B, 0x43, 0x49, 0x54, 0x55, 0x58, 0x5A, 0x5B, 0x5C, 0x72, 0x73, 0x7B, 0x7E};
    if (ui_screen_id() != 11 || n / 3 > N_OF(tries)) return false;
    for (uint16_t i = 0; i + 2 < n; i += 3) if (!memchr(safe, p[i], sizeof(safe))) return false;
    untry();
    syncs = good = mended = bad = 0;
    for (; n >= 3; n -= 3, p += 3) {
        tries[tries_n].reg = p[0];
        tries[tries_n].val = (p[1] | p[2] << 8) & (p[0] == 0x58 ? 0x1FFF : 0xFFFF);       // no transmit mode
        tries[tries_n++].was = bk_read(p[0]);
    }
    arm();
    return true;
}
const screen_t scr_aprs = {a_enter, a_leave, a_key, a_tick, a_draw};
