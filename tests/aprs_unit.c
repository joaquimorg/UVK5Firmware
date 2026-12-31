// Copyright (c) 2026 joaquim.org
// SPDX-License-Identifier: Apache-2.0
// Lines in, lines out, for tests/test_aprs.py:  F <hex frame>   D <lat> <lon> <lat> <lon>   L <locator>   Z <seed> (fuzz)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ax25.h"
int main(void)
{
    static char l[2000];
    while (fgets(l, sizeof(l), stdin)) {
        report_t r; place_t a, b; uint16_t deg;
        if (l[0] == 'F') {
            uint8_t *f = malloc(400); int n = 0; unsigned v;               // from the heap, so that reading past the end is noticed
            for (char *p = l + 2; sscanf(p, "%2x", &v) == 1; p += 2) f[n++] = v;
            f = realloc(f, n ? n : 1);
            if (aprs_parse(&r, f, n)) printf("%s|%s|%s|%s|%d|%d|%d|%d|%d|%d\n", r.name, r.via, r.to, r.text, r.placed, r.at.lat, r.at.lon, r.moving, r.course, r.speed); else puts("-");
            free(f);
        } else if (l[0] == 'D') {
            sscanf(l + 2, "%d %d %d %d", &a.lat, &a.lon, &b.lat, &b.lon);
            const uint32_t m = place_distance(&a, &b, &deg); printf("%u %u\n", m, deg);
        } else if (l[0] == 'L') {
            l[strcspn(l, "\n")] = 0;
            if (place_locator(&a, l + 2)) printf("%d %d\n", a.lat, a.lon); else puts("-");
        } else if (l[0] == 'R') {
            static ax25_t x; ax25_reset(&x);
            for (char *p = l + 2; *p == '0' || *p == '1'; p++) ax25_bit(&x, *p == '1');
            if (ax25_repair(&x)) { for (int i = 0; i < x.n; i++) printf("%02x", x.buf[i]); puts(""); } else puts("-");
        } else if (l[0] == 'T') {
            static uint8_t f[AX25_BUILT]; char call[12]; l[strcspn(l, "\n")] = 0; sscanf(l + 2, "%11s", call);
            ax25_tx_t t = {.f = f, .n = ax25_build(f, call, strchr(l + 2, ' ') + 1)};
            for (int b; (b = ax25_next(&t)) >= 0;) putchar('0' + b);
            puts("");
        } else if (l[0] == 'Z') {
            srand(atoi(l + 2));
            static ax25_t x; ax25_reset(&x); int k = 0;
            for (int i = 0; i < 3000000; i++) k += ax25_bit(&x, rand() >> 7 & 1);
            for (int i = 0; i < 300000; i++) {
                const int n = rand() % 60; uint8_t *f = malloc(n + 1);
                for (int j = 0; j < n; j++) f[j] = rand();
                if (n > 16 && rand() & 1) { for (int j = 0; j < 14; j++) f[j] &= 0xFE; f[13] |= 1; f[14] = 3; f[15] = 0xF0; f[16] = "!=/@`';):>\x1c"[rand() % 11]; }
                uint8_t *g = malloc(n ? n : 1); memcpy(g, f, n); if (aprs_parse(&r, g, n)) k += strlen(r.text) > REP_TEXT || strlen(r.name) > REP_NAME ? 1000000 : 0;
                free(f); free(g);
            }
            printf("%d\n", k);
        }
    }
}
