// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
#include "ax25.h"
#include "util.h"

void ax25_reset(ax25_t *a) { a->bits = a->n = 0; a->prev = a->ones = a->open = 0; a->bad = a->line_n = a->hurt_n = 0; a->led = false; }

static bool fcs_ok(const uint8_t *p, uint16_t n)
{
    uint16_t c = 0xFFFF;
    while (n--) { c ^= *p++; for (int i = 0; i < 8; i++) c = c & 1 ? c >> 1 ^ 0x8408 : c >> 1; }
    return c == 0xF0B8;
}

static void put(ax25_t *a, bool b)
{
    if (!a->open) return;
    if (a->bits >= AX25_MAX * 8) { a->open = false; return; }
    uint8_t *p = &a->buf[a->bits >> 3];
    const uint8_t m = 1u << (a->bits & 7);
    *p = b ? *p | m : *p & ~m;
    a->bits++;
}

bool ax25_bit(ax25_t *a, bool level)
{
    if (a->line_n < AX25_LINE) {
        uint8_t *q = &a->line[a->line_n >> 3];
        const uint8_t m = 1u << (a->line_n & 7);
        *q = level ? *q | m : *q & ~m;
    }
    if (a->line_n <= AX25_LINE) a->line_n++;
    const bool d = level == a->prev;                 // NRZI: no change is a one
    a->prev = level;
    if (d) {
        if (++a->ones > 6) { a->ones = 7; a->open = false; }
        put(a, true);
        return false;
    }
    const uint8_t ones = a->ones;
    a->ones = 0;
    if (ones == 5) return false;                     // stuffed
    if (ones != 6) { put(a, false); return false; }
    // The flag's first zero and six ones are already in the buffer
    const int bits = a->open ? a->bits - 7 : 0;
    const bool led = a->led;
    const uint16_t line_n = a->line_n;
    const uint8_t from = a->line_from;
    a->led = a->open && bits <= 0;
    a->open = true;
    a->bits = a->line_n = 0;
    a->line_from = level;
    if (bits < 17 * 8) return false;
    if (bits & 7 || !fcs_ok(a->buf, bits >> 3)) {
        if (!led) return false;
        a->bad++;
        if (line_n <= AX25_LINE) { memcpy(a->hurt, a->line, sizeof(a->hurt)); a->hurt_n = line_n; a->hurt_from = from; }
        return false;
    }
    a->n = (bits >> 3) - 2;
    return true;
}

// --- repair --------------------------------------------------------------------------------

typedef struct { uint16_t crc, bits; uint8_t ones, prev; } walk_t;

static bool step(walk_t *w, bool level)              // false: this cannot be the inside of a frame
{
    const bool d = level == w->prev;
    w->prev = level;
    if (d) { if (++w->ones > 6) return false; }
    else { const uint8_t ones = w->ones; w->ones = 0; if (ones >= 5) return ones == 5; }
    w->crc = (w->crc ^ d) & 1 ? w->crc >> 1 ^ 0x8408 : w->crc >> 1;
    w->bits++;
    return true;
}

// Characters and control bytes that a real frame would have.
static bool sane(const uint8_t *f, uint16_t n)
{
    uint16_t i = 0;
    for (; i < 14; i++) {
        const uint8_t c = f[i] >> 1;
        if (i % 7 != 6 && (f[i] & 1 || !(c == ' ' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z')))) return false;
    }
    for (i = 13; i + 2 < n && !(f[i] & 1); i += 7) {}
    return i + 2 < n && (f[i + 1] & 0xEF) == 0x03 && f[i + 2] == 0xF0;
}

bool ax25_repair(ax25_t *a)
{
    #define LEVEL(i) (a->hurt[(i) >> 3] >> ((i) & 7) & 1)
    const uint16_t n = a->hurt_n;
    a->hurt_n = 0;
    if (n < 2) return false;
    const bool last = LEVEL(n - 1);                  // the zero that ends the closing flag
    walk_t before = {0xFFFF, 0, 0, a->hurt_from};
    // What a good FCS becomes after the first seven bits of the flag.
    uint16_t want = 0xF0B8;
    for (int i = 0; i < 7; i++) want = (want ^ (i > 0)) & 1 ? want >> 1 ^ 0x8408 : want >> 1;
    for (uint16_t i = 0; i + 1 < n; i++) {
        walk_t w = before;
        bool ok = step(&w, !LEVEL(i));
        for (uint16_t j = i + 1; ok && j + 1 < n; j++) ok = step(&w, LEVEL(j));
        if (ok && w.ones == 6 && w.prev != last && (w.bits & 7) == 7 && w.crc == want) {
            a->bits = 0; a->open = true; a->ones = 0; a->prev = a->hurt_from; a->led = false; a->line_n = AX25_LINE + 1;
            bool done = false;
            for (uint16_t j = 0; j < n; j++) done = ax25_bit(a, LEVEL(j) ^ (i == j));
            if (done && sane(a->buf, a->n)) return true;
        }
        if (!step(&before, LEVEL(i))) return false;      // nothing after an impossible bit can explain it
    }
    return false;
}

// --- addresses ---------------------------------------------------------------------------

static void call(char *p, const uint8_t *a)
{
    for (int i = 0; i < 6; i++) { const char c = a[i] >> 1; if (c > ' ' && c < 127) *p++ = c; }
    *p = 0;
    const uint8_t ssid = a[6] >> 1 & 15;
    if (ssid) { *p++ = '-'; s_int(p, ssid); }
}

// --- sending -----------------------------------------------------------------------------

static uint8_t *addr(uint8_t *f, const char *s, bool last)
{
    int i = 0, ssid = 0;
    for (; i < 6 && *s && *s != '-'; i++) *f++ = *s++ << 1;
    for (; i < 6; i++) *f++ = ' ' << 1;
    while (*s && *s != '-') s++;
    if (*s) while (*++s) ssid = ssid * 10 + *s - '0';
    *f++ = 0x60 | (ssid & 15) << 1 | last;
    return f;
}

uint16_t ax25_build(uint8_t *f, const char *from, const char *info)
{
    uint8_t *p = addr(f, "APZUVK", false);           // APZ: experimental software
    p = addr(p, from, false);
    p = addr(p, "WIDE1-1", false);
    p = addr(p, "WIDE2-1", true);
    *p++ = 0x03;
    *p++ = 0xF0;
    for (int i = 0; i < 80 && info[i]; i++) *p++ = info[i];
    uint16_t c = 0xFFFF;
    for (const uint8_t *q = f; q < p; q++) { c ^= *q; for (int i = 0; i < 8; i++) c = c & 1 ? c >> 1 ^ 0x8408 : c >> 1; }
    c = ~c;
    *p++ = c;
    *p++ = c >> 8;
    return p - f;
}

int ax25_next(ax25_tx_t *t)
{
    enum { HEAD = 45, TAIL = 3 };                    // 300 ms for the receivers to wake up
    bool one;
    if (t->stage != 1) {
        if (t->stage > 2) return -1;
        one = 0x7E >> t->bit & 1;
        if (++t->bit == 8) {
            t->bit = 0;
            if (++t->flags >= (t->stage ? TAIL : HEAD)) { t->flags = t->ones = 0; t->stage++; }
        }
    } else if (t->ones == 5) { one = false; t->ones = 0; if (t->i >= t->n) t->stage++; }
    else {
        one = t->f[t->i] >> t->bit & 1;
        t->ones = one ? t->ones + 1 : 0;
        if (++t->bit == 8) { t->bit = 0; if (++t->i >= t->n && t->ones != 5) t->stage++; }
    }
    if (!one) t->level ^= 1;
    return t->level;
}

// --- places --------------------------------------------------------------------------------

enum { DEG = 60000 };

bool place_locator(place_t *p, const char *s)
{
    static const struct { uint8_t base, count; int32_t lon, lat; } step[4] = {
        {'A', 18, 20 * DEG, 10 * DEG}, {'0', 10, 2 * DEG, DEG}, {'A', 24, 5000, 2500}, {'0', 10, 500, 250}};
    const int n = strlen(s) / 2;
    if (strlen(s) & 1 || n < 2 || n > 4) return false;
    p->lon = -180 * DEG; p->lat = -90 * DEG;
    for (int i = 0; i < n; i++) {
        const unsigned x = s[i * 2] - step[i].base, y = s[i * 2 + 1] - step[i].base;
        if (x >= step[i].count || y >= step[i].count) return false;
        p->lon += x * step[i].lon; p->lat += y * step[i].lat;
    }
    p->lon += step[n - 1].lon / 2; p->lat += step[n - 1].lat / 2;       // its middle
    return true;
}

static char *angle(char *p, int32_t v, uint8_t digits, const char *signs)
{
    const uint32_t a = v < 0 ? -v : v;
    p = s_pad(p, a / DEG, digits);
    p = s_pad(p, a % DEG / 1000, 2);
    *p++ = '.';
    p = s_pad(p, a % 1000 / 10, 2);
    *p++ = signs[v < 0];
    return p;
}
char *place_aprs(char *p, const place_t *a, char symbol)
{
    p = angle(p, a->lat, 2, "NS");
    *p++ = '/';
    p = angle(p, a->lon, 3, "EW");
    *p++ = symbol;
    *p = 0;
    return p;
}

static uint32_t root(uint64_t v)
{
    uint32_t r = 0;
    for (int i = 31; i >= 0; i--) { const uint32_t t = r | 1u << i; if ((uint64_t)t * t <= v) r = t; }
    return r;
}

static const uint16_t cosine[19] = {16384, 16322, 16135, 15826, 15396, 14849, 14189, 13421, 12551, 11585, 10531, 9397, 8192, 6924, 5604, 4240, 2845, 1428, 0};
int32_t place_cos(int deg)
{
    deg = (deg + 2) % 360;
    if (deg > 180) deg = 360 - deg;
    return deg > 90 ? -(int32_t)cosine[(180 - deg) / 5] : cosine[deg / 5];
}

uint32_t place_distance(const place_t *a, const place_t *b, uint16_t *bearing)
{
    int32_t dlon = b->lon - a->lon;
    if (dlon > 180 * DEG) dlon -= 360 * DEG;
    if (dlon < -180 * DEG) dlon += 360 * DEG;
    int32_t mid = (a->lat + b->lat) / 2;
    if (mid < 0) mid = -mid;
    const int k = clampi(mid / (5 * DEG), 0, 17);
    const int32_t c = cosine[k] - (int64_t)(cosine[k] - cosine[k + 1]) * (mid - k * 5 * DEG) / (5 * DEG);
    const int32_t x = ((int64_t)dlon * c >> 14) * 1852 / 1000, y = (int64_t)(b->lat - a->lat) * 1852 / 1000;
    const uint32_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, big = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
    const uint32_t z = big ? (uint64_t)small * 1024 / big : 0;
    int deg = (z * (450 + 156 * (1024 - z) / 1024) / 1024 + 5) / 10;       // atan, within half a degree
    if (ax > ay) deg = 90 - deg;                                           // from the north, clockwise
    if (y < 0) deg = 180 - deg;
    if (x < 0) deg = 360 - deg;
    *bearing = deg % 360;
    return root((uint64_t)ax * ax + (uint64_t)ay * ay);
}

// --- reports -------------------------------------------------------------------------------

typedef struct { const uint8_t *p, *end; } cut_t;                          // what is left of the information field

static int num(const uint8_t *p, int n)            // decimal, a space counts as 0 (position ambiguity); -1 if not a number
{
    int v = 0;
    while (n--) { const uint8_t c = *p++; if ((c < '0' || c > '9') && c != ' ') return -1; v = v * 10 + (c == ' ' ? 0 : c - '0'); }
    return v;
}

static bool set_place(report_t *r, int32_t lat, int32_t lon)
{
    if (lat < -90 * DEG || lat > 90 * DEG || lon < -180 * DEG || lon > 180 * DEG) return false;
    r->at = (place_t){lat, lon};
    return r->placed = true;
}

static void set_motion(report_t *r, int course, int kmh)
{
    if (course < 0 || course > 360 || kmh <= 0) return;
    r->course = course; r->speed = kmh; r->moving = true;
}

// DDMM.hhN/DDDMM.hhW$ or the 13 byte compressed form
static void position(report_t *r, cut_t *c)
{
    const uint8_t *p = c->p;
    if (c->end - p >= 19 && ((p[0] >= '0' && p[0] <= '9') || p[0] == ' ')) {
        const int a = num(p, 2), b = num(p + 2, 2), d = num(p + 5, 2), e = num(p + 9, 3), f = num(p + 12, 2), g = num(p + 15, 2);
        const uint8_t ns = p[7] & 0xDF, ew = p[17] & 0xDF;
        if ((a | b | d | e | f | g) < 0 || p[4] != '.' || p[14] != '.' || (ns != 'N' && ns != 'S') || (ew != 'E' && ew != 'W')) return;
        const int32_t lat = a * DEG + b * 1000 + d * 10, lon = e * DEG + f * 1000 + g * 10;
        if (!set_place(r, ns == 'S' ? -lat : lat, ew == 'W' ? -lon : lon)) return;
        r->symbol = p[18];
        c->p += 19;
        if (c->end - c->p >= 7 && c->p[3] == '/' && num(c->p, 3) >= 0 && num(c->p + 4, 3) >= 0 && p[18] != '_') {   // course/speed, not wind
            set_motion(r, num(c->p, 3), num(c->p + 4, 3) * 1852 / 1000);
            c->p += 7;
        }
    } else if (c->end - p >= 13) {
        uint32_t y = 0, x = 0;
        for (int i = 1; i < 9; i++) if (p[i] < '!' || p[i] > '{') return;
        for (int i = 0; i < 4; i++) { y = y * 91 + p[1 + i] - 33; x = x * 91 + p[5 + i] - 33; }
        if (set_place(r, 90 * DEG - (int32_t)((uint64_t)y * DEG / 380926), (int32_t)((uint64_t)x * DEG / 190463) - 180 * DEG)) { r->symbol = p[9]; c->p += 13; }
    }
}

// Mic-E: half of the position hides in the destination address.
static void mic_e(report_t *r, cut_t *c, const uint8_t *dest)
{
    int d[6];
    const uint8_t *p = c->p;
    if (c->end - p < 8) return;
    for (int i = 0; i < 6; i++) {
        const uint8_t a = dest[i] >> 1;
        if (a >= '0' && a <= '9') d[i] = a - '0';
        else if (a >= 'A' && a <= 'J') d[i] = a - 'A';
        else if (a >= 'P' && a <= 'Y') d[i] = a - 'P';
        else if (a == 'K' || a == 'L' || a == 'Z') d[i] = 0;
        else return;
    }
    for (int i = 0; i < 6; i++) if (p[i] < 28) return;
    #define HIGH(i) (dest[i] >> 1 >= 'P')
    int deg = p[0] - 28 + (HIGH(4) ? 100 : 0), min = p[1] - 28, kn = (p[3] - 28) * 10 + (p[4] - 28) / 10, crs = (p[4] - 28) % 10 * 100 + p[5] - 28;
    if (deg >= 180 && deg <= 189) deg -= 80; else if (deg >= 190 && deg <= 199) deg -= 190;
    if (min >= 60) min -= 60;
    if (kn >= 800) kn -= 800;
    if (crs >= 400) crs -= 400;
    const int32_t lat = (d[0] * 10 + d[1]) * DEG + (d[2] * 10 + d[3]) * 1000 + (d[4] * 10 + d[5]) * 10;
    const int32_t lon = deg * DEG + min * 1000 + (p[2] - 28) * 10;
    if (!set_place(r, HIGH(3) ? lat : -lat, HIGH(5) ? -lon : lon)) return;
    set_motion(r, crs, kn * 1852 / 1000);
    r->symbol = p[6];
    c->p += 8;
    if (c->p < c->end && (*c->p == '`' || *c->p == '\'' || *c->p == '>' || *c->p == ']' || *c->p == ' ')) c->p++;    // kind of radio
    if (c->end - c->p >= 4 && c->p[3] == '}') c->p += 4;                                              // altitude
}

// A weather station speaks in codes: 220/004g005t077 is wind from 220 at 4 mph, gusts, 77 F.
static bool weather(char *d, const cut_t *c)
{
    const uint8_t *p = c->p;
    if (c->end - p < 7 || p[3] != '/') return false;
    const int from = num(p, 3), mph = num(p + 4, 3);
    int f = -1000;
    for (const uint8_t *q = p + 7; q + 4 <= c->end && f == -1000; q++) if (*q == 't') {
        if (q[1] == '-') { f = num(q + 2, 2); f = f < 0 ? -1000 : -f; } else { f = num(q + 1, 3); if (f < 0) f = -1000; }
    }
    if (f == -1000) return false;
    const int t = (f - 32) * 50 / 9;                       // tenths
    if (t < 0) *d++ = '-';
    d = s_int(d, (t < 0 ? 5 - t : t + 5) / 10);
    d = s_str(d, " C");
    if (from >= 0 && mph >= 0) { d = s_int(s_str(d, ", "), mph * 1609 / 1000); d = s_pad(s_str(d, " km/h from "), from, 3); }
    return true;
}

static void copy(char *d, const uint8_t *s, int n, int max)
{
    if (n > max) n = max;
    while (n > 0 && s[n - 1] <= ' ') n--;
    for (int i = 0; i < n; i++) *d++ = s[i] >= ' ' && s[i] < 127 ? s[i] : '.';
    *d = 0;
}

bool aprs_parse(report_t *r, const uint8_t *f, uint16_t n)
{
    memset(r, 0, sizeof(*r));
    if (n < 16) return false;
    call(r->name, f + 7);
    uint16_t i = 13;
    while (!(f[i] & 1)) {                              // repeaters; the high bit says it has passed there
        i += 7;
        if (i >= n) return false;
        if (f[i] & 0x80) call(r->via, f + i - 6);
    }
    if (i + 4 > n || (f[i + 1] & 0xEF) != 0x03 || f[i + 2] != 0xF0) return false;
    cut_t c = {f + i + 4, f + n};
    const uint8_t kind = f[i + 3];
    switch (kind) {
        case '!': case '=': position(r, &c); break;
        case '/': case '@': if (c.end - c.p > 7) { const uint8_t *const was = c.p; c.p += 7; position(r, &c); if (!r->placed) c.p = was; } break;
        case '`': case '\'': case 0x1C: case 0x1D: mic_e(r, &c, f); break;
        case ';':
            if (c.end - c.p > 17) { copy(r->name, c.p, 9, REP_NAME); c.p += 17; position(r, &c); }
            break;
        case ')': {
            int k = 0;
            while (k < 9 && c.p + k < c.end && c.p[k] != '!' && c.p[k] != '_') k++;
            if (k >= 3 && c.p + k < c.end) { copy(r->name, c.p, k, REP_NAME); c.p += k + 1; position(r, &c); }
            break;
        }
        case ':':
            if (c.end - c.p > 10 && c.p[9] == ':') { copy(r->to, c.p, 9, REP_NAME); c.p += 10; }
            break;
        case '>': break;
        default: c.p--;                                // telemetry and all the rest: as it is
    }
    if (r->symbol != '_' || !weather(r->text, &c)) copy(r->text, c.p, c.end - c.p, REP_TEXT);
    return r->name[0];
}
