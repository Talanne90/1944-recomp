// Parche de region sobre la ROM cruda (big-endian). Solo modo jugable. Ver region.txt.
// shortcut: ASIA/HISPANIC/BRAZIL solo cambian 0xC2 (sin ROM de referencia) y dejan el letrero EURO; upgrade: si se obtiene el volcado de esas regiones.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cctype>
// devuelve codigo 0..0xA, o -1 si el texto no es una region valida
static inline int region_parse(const char *s) {
    static const char *n[] = {"JPN", "", "USA", "", "EUR", "", "ASIA", "", "HISPANIC", "", "BRAZIL"};
    char t[16] = {0}; int k = 0;
    while (*s && isspace((unsigned char)*s)) s++;
    while (*s && !isspace((unsigned char)*s) && k < 15) t[k++] = (char)toupper((unsigned char)*s++);
    for (int i = 0; i <= 10; i += 2) if (n[i][0] && !strcmp(t, n[i])) return i;
    if (k == 1 && strchr("0 2 4 6 8 A", t[0]) && t[0] != ' ') return t[0] <= '9' ? t[0] - '0' : 10;
    return -1;
}
static inline void region_apply(uint8_t *m, int r) {
    m[0xC2] = 0; m[0xC3] = (uint8_t)r;
    if (r == 4 || r > 4) return;                       // EUR (y las sin referencia): letrero actual
    m[0x14BDE3] = m[0x14BE1D] = m[0x14BE31] = (uint8_t)(r == 2 ? 3 : 0);   // colores del letrero
    memcpy(m + 0x14BE0A, r == 2 ? "USA  " : "JAPAN", 5);
}
