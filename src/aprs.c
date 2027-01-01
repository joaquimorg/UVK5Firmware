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
static bool      own_vfo, sound, open_now, homed, ring;
static enum { LIST, STATION, MENU, MAIL } view;
static uint8_t   item, item_top;               // in the menu
static uint32_t  sent_at;                      // my position
static char      helper[REP_NAME + 1];         // the repeater that passed it on

// Messages for me, newest first: the next packet of that station must not wipe them.
enum { MAIL_N = 3, MAIL_TEXT = 67 };
static struct { char from[REP_NAME + 1], text[MAIL_TEXT + 1]; uint32_t at; } mail[MAIL_N];
static uint8_t   mail_n, letter;
static uint16_t  bad;
static uint32_t  armed_at, told_at;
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
    v.bw = v.dir = v.rev = v.tx_type = v.rx_type = 0;      // 25 kHz, no shift, no tones
    v.pwr = PWR_N - 1;                                     // whatever the VFO has: a packet has one chance
    sending = (ax25_tx_t){.f = f, .n = ax25_build(f, call, out[slot].info)};
    if (slot == MINE) ui_toast(to[0] ? "Sending message" : "Sending position");      // an answer must not cover what is being read
    ui_draw_now();
    const uint8_t no = radio_tx_afsk(&v, next_level);
    tune();
    if (no) { out[slot].left = 0; ui_toast(no == TXE_BATTERY ? "Low battery" : no == TXE_PC ? "PC is writing" : "TX not allowed"); return; }
    if (--out[slot].left) queue(slot, out[slot].left, out[slot].left == 2 ? 8000 : 16000);
    else if (slot == MINE) { if (to[0]) { queue(MINE, 1, 16000); out[MINE].info[0] = 0; } else { sent_at = hal_stamp(); helper[0] = 0; ui_toast("Position sent"); } }       // an empty one waits for the last answer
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
    ui_toast(!ok ? "Not a callsign" : mine[0] ? "Callsign saved" : "Callsign erased");
}
static void ask_call(void) { edit_open("APRS CALLSIGN", mine, 9, call_done); edit_back(&scr_aprs); }

static void message_done(void);
static void write_to(const char *who)
{
    static char title[14];
    char call[12];
    if (!me(call)) { ask_call(); return; }
    out[MINE].left = 0;
    strcpy(to, who);
    s_str(s_str(title, "TO "), to);
    message[0] = 0;
    edit_open(title, message, MESSAGE, message_done);
    edit_back(&scr_aprs);
}

static void ask_locator(void);

static void send_position(void)
{
    char call[12];
    if (!me(call)) { ask_call(); return; }
    if (!homed) { ask_locator(); return; }
    to[0] = 0;
    out[MINE].info[0] = '=';
    s_str(place_aprs(out[MINE].info + 1, &home, '['), "UVKx-FW");
    queue(MINE, 1, 0);
}

static void message_done(void)
{
    char *p;
    if (!message[0]) { to[0] = 0; return; }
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
    if (!strcmp(r->name, call) && r->via[0]) {           // a repeater heard me; heard directly it is another radio of mine
        static char b[24];
        strcpy(helper, r->via);
        s_str(s_str(b, "Heard by "), helper);
        ui_toast(b);
        return true;
    }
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
        if (!r.placed && o->r.placed) { s.r.placed = true; s.r.at = o->r.at; s.r.symbol = o->r.symbol; }        // a status does not move it
    } else if (heard_n < HEARD_N) heard_n++;
    else i = HEARD_N - 1;
    memmove(&heard[1], &heard[0], i * sizeof(station_t));
    s.at = hal_ms();
    s.count++;
    s.rssi = level;
    heard[0] = s;
    // the newest goes on top; whoever is being read stays selected
    if (sel == i && (view == STATION || i)) sel = 0;
    else if (sel < i && (sel || view == STATION)) sel++;
    sel = clampi(sel, 0, heard_n - 1);
    top = list_top(top, sel, heard_n, ROWS, 0);
    const uint8_t n = strcspn(mine, "-");
    if (n && !strncmp(r.to, mine, n) && (!r.to[n] || r.to[n] == '-')) {
        char *id = strrchr(r.text, '{');
        if (id) *id = 0;
        r.text[MAIL_TEXT] = 0;
        view = MAIL;
        letter = 0;
        if (mail_n && !strcmp(mail[0].from, r.name) && !strcmp(mail[0].text, r.text)) return;       // sent again, our answer was lost
        memmove(&mail[1], &mail[0], sizeof(mail[0]) * (MAIL_N - 1));
        strcpy(mail[0].from, r.name);
        strcpy(mail[0].text, r.text);
        mail[0].at = hal_ms();
        if (mail_n < MAIL_N) mail_n++;
        ring = true;
    }
}

// Words come every 13 ms and wait for nobody: stay here until the station stops.
static void capture(uint16_t ev)
{
    uint32_t alive = hal_ms(), word = alive;
    uint8_t idle = 0, stop = 0;
    level = clampi(-radio_dbm(freq()), 0, 127);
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
        if (ev & 1u << 13 || n >= LEN || idle > 20 || (idle > 3 && now - alive > 60) || now - word > 150) break;
        // The PTT line is shared with the serial cable: what a PC sends looks like short presses.
        stop = hal_ptt() || hal_key() == K_EXIT ? stop + 1 : 0;
        if (stop > 40) break;
        hal_delay_ms(1);
        ev = 0;
        if (bk_read(0x0C) & 1) { bk_write(0x02, 0); ev = bk_read(0x02); }
    }
    if (ax25_repair(&ax)) { took_frame(true); ax.bad--; }
    bad += ax.bad;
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
static void ask_locator(void) { edit_open("MY LOCATOR", locator, 8, locator_done); edit_back(&scr_aprs); }
void aprs_locator(void) { home_load(); edit_open("MY LOCATOR", locator, 8, locator_done); }

static void a_enter(void)
{
    home_load();
    view = LIST;
    bad = 0;
    radio_take();
    tune();
}
static void a_leave(void) { out[MINE].left = out[ANSWER].left = 0; radio_listen_gate(false); radio_give(); }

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
    if (ring) {                                            // the sound of a message needs the radio for a moment
        ring = false;
        if (cfg.beep & 1) { radio_owned = false; radio_beep(880, 80); radio_beep(1320, 120); radio_take(); tune(); }
        return;
    }
    send_tick(busy);
    if (now - told_at >= 500) { told_at = now; level = clampi(-radio_dbm(freq()), 0, 255); ui_redraw(); }
}

// Everything that can be done, with what is set now at the right.
enum { I_WRITE, I_SEND, I_MAIL, I_CALL, I_LOC, I_FREQ, I_SOUND, I_CLEAR, I_N, I_ROWS = 5, I_PITCH = 11 };

static void choose(void)
{
    switch (item) {
        case I_WRITE: if (heard_n) write_to(heard[sel].r.name); else ui_toast("Nobody heard yet"); break;
        case I_SEND:  view = LIST; send_position(); break;
        case I_MAIL:  if (mail_n) { view = MAIL; letter = 0; } else ui_toast("No messages"); break;
        case I_CALL:  ask_call(); break;
        case I_LOC:   ask_locator(); break;
        case I_FREQ:  own_vfo ^= 1; tune(); break;
        case I_SOUND: sound ^= 1; break;
        case I_CLEAR: heard_n = sel = top = 0; view = LIST; break;
    }
}

static void a_key(uint8_t k, uint8_t ev)
{
    if (k == K_UP || k == K_DOWN) {
        const int dir = k == K_DOWN ? 1 : -1;
        if (ev == EV_LONG) return;
        if (view == MENU) { item = (item + dir + I_N) % I_N; item_top = list_top(item_top, item, I_N, I_ROWS, dir); }
        else if (view == MAIL) letter = clampi(letter + dir, 0, mail_n - 1);
        else if (heard_n) { sel = clampi(sel + dir, 0, heard_n - 1); top = list_top(top, sel, heard_n, ROWS, dir); }
        return;
    }
    if (k == K_MENU && ev == EV_LONG) { view = LIST; send_position(); return; }
    if (ev != EV_TAP) return;
    if (k == K_EXIT) { if (view) view = LIST; else ui_go(&scr_home); }
    else if (k == K_STAR) view = view == MENU ? LIST : MENU;
    else if (k == K_9 && heard_n) write_to(heard[sel].r.name);
    else if (k == K_SIDE1) { sound ^= 1; ui_toast(sound ? "Sound on" : "Sound off"); }
    else if (k == K_MENU) {
        if (view == MENU) choose();
        else if (view == MAIL) write_to(mail[letter].from);
        else view = view == LIST && heard_n ? STATION : MENU;
    }
}

// --- drawing ---------------------------------------------------------------------------------

static const char *const winds[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
static const uint8_t arrows[8][7] = {              // columns, top at bit 0
    {0x08, 0x0C, 0x06, 0x7F, 0x06, 0x0C, 0x08}, {0x40, 0x20, 0x11, 0x09, 0x05, 0x03, 0x1F}, {0x08, 0x08, 0x08, 0x49, 0x2A, 0x1C, 0x08},
    {0x01, 0x02, 0x44, 0x48, 0x50, 0x60, 0x7C}, {0x08, 0x18, 0x30, 0x7F, 0x30, 0x18, 0x08}, {0x7C, 0x60, 0x50, 0x48, 0x44, 0x02, 0x01},
    {0x08, 0x1C, 0x2A, 0x49, 0x08, 0x08, 0x08}, {0x1F, 0x03, 0x05, 0x09, 0x11, 0x20, 0x40}};
static const struct { char symbol; uint8_t c[7]; } icons[] = {
    {'[', {0x00, 0x48, 0x2B, 0x1F, 0x2B, 0x48, 0x00}}, {'>', {0x18, 0x7C, 0x3E, 0x3A, 0x3E, 0x7C, 0x18}}, {'-', {0x08, 0x7C, 0x7E, 0x1F, 0x7E, 0x7C, 0x08}},
    {'#', {0x07, 0x02, 0x44, 0x7F, 0x44, 0x02, 0x07}}, {'_', {0x18, 0x3E, 0x1F, 0x5F, 0x1F, 0x3E, 0x18}}, {0, {0x00, 0x1C, 0x36, 0x63, 0x36, 0x1C, 0x00}}};

static void picture(int x, int y, const uint8_t c[7])
{
    for (int i = 0; i < 7; i++) for (int j = 0; j < 7; j++) if (c[i] >> j & 1) gfx_px(x + i, y + j, SET);
}

static void icon(int x, int y, char symbol)
{
    unsigned i = 0;
    while (icons[i].symbol && icons[i].symbol != symbol) i++;
    picture(x, y, icons[i].c);
}

static char *s_dist(char *p, uint32_t m)
{
    if (m < 99950) { p = s_int(p, (m + 50) / 1000); *p++ = '.'; p = s_int(p, (m + 50) / 100 % 10); } else p = s_int(p, (m + 500) / 1000);
    return s_str(p, " km");
}

static const char *s_text(char *b, const station_t *s)
{
    const report_t *r = &s->r;
    char *p = b;
    if (s->mended) *p++ = '~';
    if (r->to[0]) p = s_str(s_str(s_str(p, "to "), r->to), ": ");
    s_str(p, r->text);
    if (r->to[0] && strrchr(p, '{')) *strrchr(p, '{') = 0;
    return b;
}

static void draw_text(const char *s, int y, int lines, bool big)      // broken at spaces
{
    while (*s && lines--) {
        char l[40];
        int n = 0, cut = 0;
        while (s[n] && n < 39) {
            l[n] = s[n]; l[n + 1] = 0;
            if ((big ? gfx_width(l) : gfx_small_width(l)) > 127) break;
            n++;
            if (s[n] == ' ' || !s[n]) cut = n;
        }
        if (!cut) cut = n;
        l[cut] = 0;
        if (big) gfx_text(0, y, l); else gfx_small(0, y, l);
        for (s += cut; *s == ' '; s++) {}
        y += big ? 11 : 8;
    }
}

static void small_center(int y, const char *s) { gfx_small((128 - gfx_small_width(s)) / 2, y, s); }

// A dial with north up and a needle to the station.
static void compass(int cx, int cy, uint16_t deg)
{
    enum { R = 13 };
    for (int a = 0; a < 360; a += 5) gfx_px(cx + (place_cos(a + 270) * R + 8192) / 16384, cy - (place_cos(a) * R + 8192) / 16384, SET);
    gfx_box(cx, cy - R - 1, 1, 3, SET);
    for (int i = -5; i < 11; i++) {
        const int x = cx + (place_cos(deg + 270) * i + 8192) / 16384, y = cy - (place_cos(deg) * i + 8192) / 16384;
        if (i < 3) gfx_px(x, y, SET); else gfx_box(x - (i < 8), y - (i < 8), i < 8 ? 3 : 1, i < 8 ? 3 : 1, SET);
    }
}

static void draw_menu(void)
{
    static const char *const names[I_N] = {"Write to", "Send position", "Messages", "Callsign", "Locator", "Frequency", "Sound", "Clear list"};
    char b[16];
    ui_status("APRS MENU");
    const int right = list_bar(10, I_ROWS * I_PITCH - 2, item_top, I_N, I_ROWS);
    for (int i = 0; i < I_ROWS; i++) {
        const uint8_t n = item_top + i;
        b[0] = 0;
        switch (n) {
            case I_WRITE: if (heard_n) s_str(b, heard[sel].r.name); break;
            case I_SEND:  if (helper[0]) s_str(b, helper); else if (sent_at) s_str(s_age(b, hal_ms() - sent_at), " ago"); break;
            case I_MAIL:  s_int(b, mail_n); break;
            case I_CALL:  s_str(b, mine[0] ? mine : "not set"); break;
            case I_LOC:   s_str(b, homed ? locator : "not set"); break;
            case I_FREQ:  s_freq(b, freq(), 3); break;
            case I_SOUND: s_str(b, sound ? "on" : "off"); break;
        }
        gfx_text(2, 10 + i * I_PITCH, names[n]);
        gfx_right(right - 3, 10 + i * I_PITCH, b);
    }
    gfx_box(0, 9 + (item - item_top) * I_PITCH, right - (right < 128), I_PITCH, XOR);
}

static void draw_mail(void)
{
    char b[24];
    ui_status(mail[letter].from);
    draw_text(mail[letter].text, 11, 4, true);
    s_str(s_age(b, hal_ms() - mail[letter].at), " ago");
    gfx_small(0, 57, b);
    if (mail_n > 1) { s_int(s_str(s_int(b, letter + 1), " of "), mail_n); small_center(57, b); }
    gfx_small_right(127, 57, "MENU reply");
}

static void draw_station(void)
{
    const station_t *s = &heard[sel];
    char b[REP_TEXT + 20], *p;
    uint16_t deg;
    ui_status(s->r.name);
    int y = 13;
    if (s->r.placed && homed) {
        s_dist(b, place_distance(&home, &s->r.at, &deg));
        gfx_scaled(0, 11, b, gfx_width(b) > 47 ? 1 : 2);
        compass(112, 24, deg);
        p = s_str(s_pad(s_str(s_str(b, winds[(deg * 2 + 45) / 90 & 7]), " "), deg, 3), "  ");
        if (s->r.moving) s_str(s_int(p, s->r.speed), " km/h");
        gfx_small(0, 31, b);
        gfx_box(0, 39, 96, 1, SET);
        y = 42;
    } else if (s->r.placed) { gfx_small(0, 11, "Set my locator for distances"); y = 21; }
    draw_text(s_text(b, s), y, y > 40 ? 2 : 5, false);
    p = s_str(s_age(b, hal_ms() - s->at), "  ");
    if (s->r.via[0]) s_str(s_str(p, "via "), s->r.via); else s_str(p, "direct");
    gfx_small(0, 58, b);
    s_str(s_int(s_str(b, "-"), s->rssi), " dBm");
    gfx_small_right(127, 58, b);
}

static void draw_waiting(void)
{
    char b[32];
    s_freq(b, freq(), 3);
    gfx_mid(36, 11, b);
    s_str(s_int(s_str(b, "Listening  -"), level), level < 105 ? " dBm, noisy" : " dBm");
    small_center(27, b);
    if (bad) { s_str(s_int(b, bad), " damaged"); small_center(34, b); }
    gfx_dots(41, 3);
    gfx_small(0, 44, mine[0] ? mine : "No callsign");
    gfx_small_right(127, 44, homed ? locator : "No locator");
    gfx_small(0, 57, "MENU options");
    gfx_small_right(127, 57, "hold: send position");
}

static void a_draw(void)
{
    char b[REP_TEXT + 20], *p;
    if (view == MENU) { draw_menu(); return; }
    if (view == MAIL && mail_n) { draw_mail(); return; }
    if (view == STATION && heard_n) { draw_station(); return; }
    if (out[MINE].left) {                                  // what is still on its way
        if (to[0]) { p = s_str(s_str(b, to), " "); s_str(s_int(p, out[MINE].info[0] ? 4 - out[MINE].left : 3), " OF 3"); } else s_str(b, "WAITING");
    } else { p = s_str(b, "APRS"); if (heard_n) { *p++ = ' '; s_int(p, heard_n); } }
    ui_status(b);
    if (!heard_n) { draw_waiting(); return; }
    const int right = list_bar(10, 53, top, heard_n, ROWS) - 3;
    for (int i = 0; i < ROWS && top + i < heard_n; i++) {
        const station_t *s = &heard[top + i];
        const int y = 10 + i * 18;
        uint16_t deg;
        icon(2, y + 2, s->r.symbol);
        gfx_text(12, y + 1, s->r.name);
        if (s->r.placed && homed) {
            s_dist(b, place_distance(&home, &s->r.at, &deg));
            picture(right - 7, y + 2, arrows[(deg * 2 + 45) / 90 & 7]);
            gfx_right(right - 10, y + 1, b);
        }
        s_age(b, hal_ms() - s->at);
        const int w = gfx_small_width(b);
        gfx_small_right(right, y + 11, b);
        s_text(b, s);
        while (b[0] && gfx_small_width(b) > right - w - 18) b[strlen(b) - 1] = 0;
        gfx_small(12, y + 11, b);
        if (top + i == sel) gfx_box(0, y, right + (right < 125 ? 2 : 3), 18, XOR);
    }
}
const screen_t scr_aprs = {a_enter, a_leave, a_key, a_tick, a_draw};
