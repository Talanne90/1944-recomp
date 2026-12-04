// Partes de ciclos dependientes del dato (68000, nucleo de microcodigo de MAME 0.289).
// DIVU/DIVS: algoritmo de J. Cwik, que reproduce el microcodigo; devuelve ciclos SIN la EA (sumar 'base').
// Division por cero no esta modelada (el juego no la usa en lo trazado): trap 38 + EA en el 68000 real.
#pragma once
#include <stdint.h>
static inline int divu68k_cyc(uint32_t dividend, uint32_t divisor) {
    divisor &= 0xFFFF;
    if ((dividend >> 16) >= divisor) return 10;                 // overflow
    int mc = 38; uint32_t hd = divisor << 16;
    for (int i = 0; i < 15; i++) {
        uint32_t t = dividend; dividend <<= 1;
        if ((int32_t)t < 0) dividend -= hd;
        else { mc += 2; if (dividend >= hd) { dividend -= hd; mc--; } }
    }
    return mc * 2;
}
static inline int divs68k_cyc(uint32_t dividend_u, uint32_t divisor_u) {
    int32_t dividend = (int32_t)dividend_u; int16_t divisor = (int16_t)divisor_u;
    int mc = 6 + (dividend < 0);
    uint32_t ad = dividend < 0 ? 0u - (uint32_t)dividend : (uint32_t)dividend;
    uint32_t av = divisor < 0 ? (uint32_t)(-(int32_t)divisor) : (uint32_t)divisor;
    if ((ad >> 16) >= av) return (mc + 2) * 2;                   // overflow
    mc += 55;
    if (divisor >= 0) mc += dividend >= 0 ? -1 : 1;
    uint32_t aq = ad / av;
    for (int i = 0; i < 15; i++) { if (!(aq & 0x8000)) mc++; aq = (aq << 1) & 0xFFFF; }
    return mc * 2;
}
