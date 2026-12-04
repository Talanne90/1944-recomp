// Runtime minimo para codigo 68000 recompilado a C. Semantica de flags copiada de MAME (m68k).
#pragma once
#include <stdint.h>
typedef struct { uint32_t d[8], a[8]; uint8_t x, n, z, v, c; uint16_t srhi; uint32_t ret; } CPU;
extern CPU R;
uint8_t rd8(uint32_t a); uint16_t rd16(uint32_t a); uint32_t rd32(uint32_t a);
void wr8(uint32_t a, uint8_t v); void wr16(uint32_t a, uint16_t v); void wr32(uint32_t a, uint32_t v);
void rt_fatal(const char *msg, uint32_t pc);     // instruccion/estado no soportado
void rt_stop(uint16_t sr);                       // STOP: esperar interrupcion
void rt_call(uint32_t addr);                     // jsr/jmp indirecto
// HIT(pc, ciclos) va antes de cada instruccion.
#include "ciclos/ciclos68k.h"
// HIT(pc, ciclos, irq_k): antes de cada instruccion. Modelo exacto de MAME (recomp/ciclos/LEEME.md): la IRQ se
// muestrea irq_k ciclos antes del fin de la instruccion ANTERIOR, por eso se comprueba antes de sumar los ciclos propios.
#ifdef RT_COVER
void rt_hit(uint32_t pc);
#define HIT(p, c, k) rt_hit(p)
#define CYC(n) ((void)0)
#define RTK(k) ((void)0)
#elif defined(RT_RUNTIME)
extern int64_t rt_cyc, rt_next_event; extern int rt_k; extern uint32_t rt_pc; void rt_event(uint32_t pc);
#ifdef RT_CYCLOG
void rt_cyclog(uint32_t pc);   // registra "pc ciclo" de cada instruccion en los cuadros CYCLOG=a,b (comparar con MAME)
#define TRC(p) rt_cyclog(p)
#elif defined(RT_TRACE)
extern uint32_t rt_cnt[];   // instrucciones ejecutadas por PC/2 (solo build de trazado para el visor)
#define TRC(p) (rt_cnt[(p) >> 1]++)
#else
#define TRC(p) ((void)0)
#endif
#define HIT(p, c, k) do { TRC(p); rt_pc = (p); if (rt_cyc - rt_k >= rt_next_event) rt_event(p); rt_cyc += (c); rt_k = (k); } while (0)
#define CYC(n) (rt_cyc += (n))
#define RTK(k) (rt_k = (k))
#else
#define HIT(p, c, k)
#define CYC(n) ((void)0)
#define RTK(k) ((void)0)
#endif

#define MSK(s) ((s) == 1 ? 0xFFu : (s) == 2 ? 0xFFFFu : 0xFFFFFFFFu)
#define MSB(s) ((s) == 1 ? 0x80u : (s) == 2 ? 0x8000u : 0x80000000u)
static inline uint32_t sx8(uint32_t v) { return (uint32_t)(int32_t)(int8_t)v; }
static inline uint32_t sx16(uint32_t v) { return (uint32_t)(int32_t)(int16_t)v; }
static inline uint32_t rdz(uint32_t a, int s) { return s == 1 ? rd8(a) : s == 2 ? rd16(a) : rd32(a); }
// Lecturas de operando (d16,PC)/(d8,PC,Xn): en CPS2 van por el espacio de programa = ROM DESCIFRADA (como en MAME).
// (lea/jmp con PC solo calculan la direccion; las lecturas via registro van a la ROM cruda.)
extern uint8_t *rt_romop;
static inline uint32_t rdpc(uint32_t a, int s) {
    a &= 0xFFFFFF;
    if (!rt_romop || a + s > 0x180000) return rdz(a, s);
    uint32_t v = 0; for (int i = 0; i < s; i++) v = v << 8 | rt_romop[a + i]; return v;
}
static inline void wrz(uint32_t a, uint32_t v, int s) { if (s == 1) wr8(a, v); else if (s == 2) wr16(a, v); else wr32(a, v); }
static inline void setd(int r, uint32_t v, int s) { uint32_t m = MSK(s); R.d[r] = (R.d[r] & ~m) | (v & m); }
static inline uint16_t get_sr(void) { return R.srhi | R.x << 4 | R.n << 3 | R.z << 2 | R.v << 1 | R.c; }
static inline void set_ccr(uint16_t s) { R.x = s >> 4 & 1; R.n = s >> 3 & 1; R.z = s >> 2 & 1; R.v = s >> 1 & 1; R.c = s & 1; }
static inline void set_sr(uint16_t s) { R.srhi = s & 0xA700; set_ccr(s); }
static inline void f_logic(uint32_t r, int s) { R.n = (r & MSB(s)) != 0; R.z = (r & MSK(s)) == 0; R.v = R.c = 0; }
static inline uint32_t f_add(uint32_t src, uint32_t dst, int s) {
    uint32_t m = MSK(s), h = MSB(s); src &= m; dst &= m; uint32_t r = (src + dst) & m;
    R.n = (r & h) != 0; R.z = r == 0; R.v = ((src ^ r) & (dst ^ r) & h) != 0;
    R.c = R.x = (((src & dst) | (~r & dst) | (src & ~r)) & h) != 0; return r; }
static inline uint32_t f_sub(uint32_t src, uint32_t dst, int s) {   // dst - src
    uint32_t m = MSK(s), h = MSB(s); src &= m; dst &= m; uint32_t r = (dst - src) & m;
    R.n = (r & h) != 0; R.z = r == 0; R.v = ((src ^ dst) & (r ^ dst) & h) != 0;
    R.c = R.x = (((src & ~dst) | (r & ~dst) | (src & r)) & h) != 0; return r; }
static inline void f_cmp(uint32_t src, uint32_t dst, int s) { uint8_t x = R.x; f_sub(src, dst, s); R.x = x; }
static inline uint32_t f_addx(uint32_t src, uint32_t dst, int s) {
    uint32_t m = MSK(s), h = MSB(s); src &= m; dst &= m; uint32_t r = (src + dst + R.x) & m;
    R.n = (r & h) != 0; if (r) R.z = 0; R.v = ((src ^ r) & (dst ^ r) & h) != 0;
    R.c = R.x = (((src & dst) | (~r & dst) | (src & ~r)) & h) != 0; return r; }
static inline uint32_t f_subx(uint32_t src, uint32_t dst, int s) {
    uint32_t m = MSK(s), h = MSB(s); src &= m; dst &= m; uint32_t r = (dst - src - R.x) & m;
    R.n = (r & h) != 0; if (r) R.z = 0; R.v = ((src ^ dst) & (r ^ dst) & h) != 0;
    R.c = R.x = (((src & ~dst) | (r & ~dst) | (src & r)) & h) != 0; return r; }
// desplazamientos: cnt ya reducido (mod 64 o 1..8); semantica 68000
static inline uint32_t f_shift(int op, int left, uint32_t v, int cnt, int s) {
    uint32_t m = MSK(s), h = MSB(s); int bits = s * 8; v &= m; R.v = 0;
    if (cnt == 0) { R.c = (op == 2) ? R.x : 0; f_logic(v, s); R.c = (op == 2) ? R.x : 0; return v; }
    for (int i = 0; i < cnt; i++) {
        uint32_t out;
        if (left) {
            out = (v & h) != 0;
            uint32_t in = op == 3 ? out : op == 2 ? R.x : 0;
            uint32_t nv = ((v << 1) | in) & m;
            if (op == 0 && ((nv ^ v) & h)) R.v = 1;
            v = nv;
        } else {
            out = v & 1;
            uint32_t in = op == 3 ? out : op == 2 ? R.x : op == 0 ? (v & h) != 0 : 0;
            v = (v >> 1) | (in ? h : 0);
        }
        R.c = out; if (op != 3) R.x = out;
    }
    (void)bits; uint8_t c = R.c, vv = R.v; f_logic(v, s); R.c = c; R.v = vv; return v;
}
// BCD (puntaje). Flags V/N "indefinidos" segun Musashi; se valida contra MAME.
static inline uint32_t f_abcd(uint32_t src, uint32_t dst) {
    uint32_t r = (src & 0xF) + (dst & 0xF) + R.x, v = ~r;
    if (r > 9) r += 6;
    r += (src & 0xF0) + (dst & 0xF0);
    R.x = R.c = r > 0x99; if (R.c) r -= 0xA0;
    R.v = ((v & r) & 0x80) != 0; R.n = (r & 0x80) != 0; r &= 0xFF; if (r) R.z = 0; return r; }
static inline uint32_t f_sbcd(uint32_t src, uint32_t dst) {
    uint32_t r = (dst & 0xF) - (src & 0xF) - R.x, v = ~r;
    if (r > 9) r -= 6;
    r += (dst & 0xF0) - (src & 0xF0);
    R.x = R.c = r > 0x99; if (R.c) r += 0xA0;
    r &= 0xFF; R.v = ((v & r) & 0x80) != 0; R.n = (r & 0x80) != 0; if (r) R.z = 0; return r; }
static inline int cc(int c) {
    switch (c) {
    case 0: return 1; case 1: return 0; case 2: return !R.c && !R.z; case 3: return R.c || R.z;
    case 4: return !R.c; case 5: return R.c; case 6: return !R.z; case 7: return R.z;
    case 8: return !R.v; case 9: return R.v; case 10: return !R.n; case 11: return R.n;
    case 12: return R.n == R.v; case 13: return R.n != R.v; case 14: return !R.z && R.n == R.v;
    default: return R.z || R.n != R.v; }
}
#define PUSH32(v) do { R.a[7] -= 4; wr32(R.a[7], (v)); } while (0)
#define RTE() do { uint16_t s_ = rd16(R.a[7]); R.ret = rd32(R.a[7] + 2); R.a[7] += 6; set_sr(s_); return; } while (0)
#define RTS() do { R.ret = rd32(R.a[7]); R.a[7] += 4; return; } while (0)
#define CHECK_RET(exp, pc) do { if (R.ret != (exp)) rt_fatal("rts a direccion inesperada", pc); } while (0)
