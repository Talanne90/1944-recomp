// Interprete 68000 de respaldo: corre el codigo que gen68k no tradujo en vez de morir en rt_call.
// Espejo de gen68k.py (mismo subconjunto de instrucciones, mismo orden de efectos, mismos helpers de m68k_rt.h)
// y ciclos de interp_cyc.bin (mismo ciclos68k.cycles) -> lo interpretado es identico a lo traducido.
// Cada entrada nueva se anota en faltantes.txt: semillas para batch.py y volver a traducir.
// INTERP_ALL=1: rt_call siempre interpreta; =2: ademas nunca salta a codigo traducido (prueba de exactitud).
// Se incluye desde rt_core.cpp dentro de extern "C".
typedef void (*FnPtr)(void);
FnPtr rt_find(uint32_t a);
static const uint32_t IC_END = 0x60000;      // = CODE_END de interp_cyc.py
static uint8_t *ic_tab;
static int ic_all = -1;

static inline uint32_t ic_w(uint32_t a) { return (uint32_t)rt_romop[a] << 8 | rt_romop[a + 1]; }
static inline int32_t ic_s16(uint32_t v) { return (int16_t)v; }
static inline int32_t ic_s8(uint32_t v) { return (int8_t)v; }

static int ic_mode(void) { if (ic_all < 0) { const char *e = getenv("INTERP_ALL"); ic_all = e ? atoi(e) : 0; } return ic_all; }
static void ic_init(void) {
    FILE *f = fopen("interp_cyc.bin", "rb");
    if (!f) rt_fatal("falta interp_cyc.bin (interprete de respaldo)", 0);
    ic_tab = (uint8_t *)malloc(IC_END / 2 * 8);
    if (fread(ic_tab, 1, IC_END / 2 * 8, f) != IC_END / 2 * 8) rt_fatal("interp_cyc.bin corto", 0);
    fclose(f);
}

static void ic_log(uint32_t a) {   // una linea por direccion nueva (en esta corrida)
    static uint8_t *seen; if (!seen) seen = (uint8_t *)calloc(IC_END / 2, 1);
    if (a >= IC_END || seen[a >> 1]) return;
    seen[a >> 1] = 1;
    if (ic_all) return;            // en la prueba INTERP_ALL todo pasa por aqui: no ensuciar faltantes.txt
    fprintf(stderr, "interprete: funcion sin traducir %06X (cuadro %d)\n", a, frame);
    if (FILE *o = fopen("faltantes.txt", "a")) { fprintf(o, "%06X\n", a); fclose(o); }
}

// ---- direccionamiento (espejo de Gen.ea) ----
enum { E_D, E_A, E_M, E_I };
typedef struct { int k, reg, pcrel; uint32_t a; } EA;
static uint32_t ic_brief(uint32_t *p) {
    uint32_t e = ic_w(*p); *p += 2;
    if (e & 0x100) rt_fatal("interprete: ext completo (68020)", *p - 4);
    uint32_t x = (e & 0x8000) ? R.a[(e >> 12) & 7] : R.d[(e >> 12) & 7];
    if (!(e & 0x800)) x = sx16(x);
    return x + ic_s8(e & 0xFF);
}
static EA ic_ea(int m, int r, int sz, uint32_t *p, uint32_t pc) {
    EA E = {E_M, r, 0, 0};
    switch (m) {
    case 0: E.k = E_D; return E;
    case 1: E.k = E_A; return E;
    case 2: E.a = R.a[r]; return E;
    case 3: E.a = R.a[r]; R.a[r] += (r == 7 && sz == 1) ? 2 : sz; return E;
    case 4: R.a[r] -= (r == 7 && sz == 1) ? 2 : sz; E.a = R.a[r]; return E;
    case 5: E.a = R.a[r] + ic_s16(ic_w(*p)); *p += 2; return E;
    case 6: E.a = R.a[r] + ic_brief(p); return E;
    }
    switch (r) {
    case 0: E.a = (uint32_t)ic_s16(ic_w(*p)); *p += 2; return E;
    case 1: E.a = ic_w(*p) << 16 | ic_w(*p + 2); *p += 4; return E;
    case 2: E.a = *p + ic_s16(ic_w(*p)); *p += 2; E.pcrel = 1; return E;
    case 3: { uint32_t b = *p; E.a = b + ic_brief(p); E.pcrel = 1; return E; }
    case 4: E.k = E_I;
        if (sz == 4) { E.a = ic_w(*p) << 16 | ic_w(*p + 2); *p += 4; } else { E.a = ic_w(*p) & MSK(sz); *p += 2; }
        return E;
    }
    rt_fatal("interprete: modo de direccionamiento", pc); return E;
}
static inline uint32_t ic_rd(const EA *E, int sz) {
    switch (E->k) {
    case E_D: return R.d[E->reg] & MSK(sz);
    case E_A: return R.a[E->reg] & MSK(sz);
    case E_I: return E->a;
    }
    return E->pcrel ? rdpc(E->a, sz) : rdz(E->a, sz);
}
static inline void ic_wr(const EA *E, uint32_t v, int sz, uint32_t pc) {
    switch (E->k) {
    case E_D: setd(E->reg, v, sz); return;
    case E_A: R.a[E->reg] = v; return;
    case E_I: rt_fatal("interprete: escritura a inmediato", pc); return;
    }
    wrz(E->a, v, sz);
}
static uint32_t ic_addr(int m, int r, uint32_t *p, uint32_t pc) {   // Gen.addr_only
    EA E = ic_ea(m, r, 4, p, pc);
    if (E.k != E_M) rt_fatal("interprete: ea sin direccion", pc);
    return E.a;
}

void interp_run(uint32_t entry) {
    if (!ic_tab) ic_init();
    ic_mode(); ic_log(entry);
    const uint32_t sp0 = R.a[7];
    uint32_t pc = entry & 0xFFFFFF;
// Profundidad = jsr/bsr interpretados pendientes. Un rts a profundidad 0 vuelve al codigo traducido que nos llamo
// (como el RTS de una funcion traducida), salvo que saque algo empujado aqui (truco pea X; rts) -> se sigue en X.
// Por profundidad y no por SP: el juego reinicia la pila (SP=0x930000) al volver del menu de servicio.
    int depth = 0;
#define IC_RET() do { if (depth > 0) depth--; else if ((int32_t)(R.a[7] - sp0) > 0) return; pc = R.ret & 0xFFFFFF; goto next; } while (0)
#define IC_CALL(t) do { uint32_t t_ = (t) & 0xFFFFFF; FnPtr f_ = ic_all >= 2 ? 0 : rt_find(t_);         if (f_) { f_(); pc = R.ret & 0xFFFFFF; } else { depth++; pc = t_; } goto next; } while (0)
#define IC_JMP(t) do { uint32_t t_ = (t) & 0xFFFFFF; FnPtr f_ = ic_all >= 2 ? 0 : rt_find(t_);         if (f_) { f_(); IC_RET(); } pc = t_; goto next; } while (0)
#define IC_DCY(tk, kk) do { if (C[tk] != 0xFF) { int n_ = C[tk] - C[0]; if (n_) CYC(n_); } \
        if (C[kk] != 0xFF && C[kk] != C[1]) RTK(C[kk]); } while (0)
    for (;;) {
    next:
        if (pc >= IC_END || !(ic_tab[pc / 2 * 8 + 6] & 1)) rt_fatal("interprete: PC fuera del codigo", pc);
        const uint8_t *C = ic_tab + pc / 2 * 8;
        const int xk = C[6] >> 2 & 7, dyn = C[6] & 2;
        HIT(pc, C[0], C[1]);
        uint32_t op = ic_w(pc), p = pc + 2;
        const int hi = op >> 12, m = (op >> 3) & 7, r = op & 7;
        static const int SZ[4] = {1, 2, 4, 0}; const int sz2 = SZ[(op >> 6) & 3];
        if (op == 0x4E75) { R.ret = rd32(R.a[7]); R.a[7] += 4; IC_RET(); }
        if (op == 0x4E73) { uint16_t s_ = rd16(R.a[7]); R.ret = rd32(R.a[7] + 2); R.a[7] += 6; set_sr(s_); IC_RET(); }
        if (op == 0x4E71) { pc = p; continue; }
        if (op == 0x4E72) { rt_stop(ic_w(p)); pc = p + 2; continue; }
        if (hi == 0 && ((op & 0xFF) == 0x3C || (op & 0xFF) == 0x7C) && ((op >> 9) & 7) <= 5 && ((op >> 9) & 7) != 2 && ((op >> 9) & 7) != 3 && ((op >> 9) & 7) != 4) {
            int k = (op >> 9) & 7; uint32_t v = ic_w(p); p += 2;
            uint32_t s = (op & 0x40) ? get_sr() : (get_sr() & 0xFF), iv = (op & 0x40) ? v : (v & 0xFF);
            uint32_t x = k == 0 ? (s | iv) : k == 1 ? (s & iv) : (s ^ iv);
            if (op & 0x40) set_sr(x); else set_ccr(x);
        } else if (hi == 0 && (op & 0x100) && m == 1) rt_fatal("interprete: movep", pc);
        else if (hi == 0 && ((op & 0x100) || ((op >> 8) & 0xF) == 8)) {          // operaciones de bit
            uint32_t bit; if (op & 0x100) bit = R.d[(op >> 9) & 7]; else { bit = ic_w(p) & 0xFF; p += 2; }
            if (xk == 1) { int e_ = ((R.d[(op >> 9) & 7] & 31) >= 16) ? 2 : 0; CYC(e_); if (dyn) RTK(rt_k + e_); }
            int k = (op >> 6) & 3, size = m == 0 ? 4 : 1;
            EA E = ic_ea(m, r, size, &p, pc);
            uint32_t b = 1u << (bit & (m == 0 ? 31 : 7)), v = ic_rd(&E, size); R.z = (v & b) == 0;
            if (k) ic_wr(&E, k == 1 ? v ^ b : k == 2 ? v & ~b : v | b, size, pc);
        } else if (hi == 0) {                                                     // ori/andi/subi/addi/eori/cmpi #imm
            int k = (op >> 9) & 7, size = sz2;
            if (!size || k == 4 || k == 7) rt_fatal("interprete: grupo0", pc);
            uint32_t im; if (size == 4) { im = ic_w(p) << 16 | ic_w(p + 2); p += 4; } else { im = ic_w(p) & MSK(size); p += 2; }
            EA E = ic_ea(m, r, size, &p, pc);
            if (k == 6) f_cmp(im, ic_rd(&E, size), size);
            else if (k == 0 || k == 1 || k == 5) {
                uint32_t v = ic_rd(&E, size); v = k == 0 ? v | im : k == 1 ? v & im : v ^ im; ic_wr(&E, v, size, pc); f_logic(v, size);
            } else { uint32_t v = ic_rd(&E, size); ic_wr(&E, k == 2 ? f_sub(im, v, size) : f_add(im, v, size), size, pc); }
        } else if (hi >= 1 && hi <= 3) {                                          // move / movea
            int size = hi == 1 ? 1 : hi == 3 ? 2 : 4, dm = (op >> 6) & 7, dr = (op >> 9) & 7;
            EA S = ic_ea(m, r, size, &p, pc); uint32_t v = ic_rd(&S, size);
            if (dm == 1) R.a[dr] = size == 2 ? sx16(v) : v;
            else { EA D = ic_ea(dm, dr, size, &p, pc); ic_wr(&D, v, size, pc); f_logic(v, size); }
        } else if (hi == 4) {
            const int sz = sz2;
            if ((op & 0xFFC0) == 0x4E80 || (op & 0xFFC0) == 0x4EC0) {             // jsr / jmp
                int jsr = (op & 0xFFC0) == 0x4E80; uint32_t t;
                if (m == 7 && r == 0) { t = (uint32_t)ic_s16(ic_w(p)) & 0xFFFFFF; p += 2; }
                else if (m == 7 && r == 1) { t = (ic_w(p) << 16 | ic_w(p + 2)) & 0xFFFFFF; p += 4; }
                else t = ic_addr(m, r, &p, pc);
                if (jsr) { PUSH32(p); IC_CALL(t); }
                IC_JMP(t);
            } else if ((op & 0xF1C0) == 0x41C0) R.a[(op >> 9) & 7] = ic_addr(m, r, &p, pc);   // lea
            else if ((op & 0xFFC0) == 0x4840 && m == 0) { R.d[r] = (R.d[r] << 16) | (R.d[r] >> 16); f_logic(R.d[r], 4); }
            else if ((op & 0xFFC0) == 0x4840) { uint32_t t = ic_addr(m, r, &p, pc); PUSH32(t); }  // pea
            else if ((op & 0xFFB8) == 0x4880) {                                    // ext
                if (op & 0x40) { R.d[r] = sx16(R.d[r]); f_logic(R.d[r], 4); } else { setd(r, sx8(R.d[r]), 2); f_logic(R.d[r], 2); }
            } else if ((op & 0xFB80) == 0x4880) {                                  // movem
                int tomem = !(op & 0x400), size = (op & 0x40) ? 4 : 2; uint32_t mask = ic_w(p); p += 2;
                uint32_t *regs[16]; for (int i = 0; i < 8; i++) { regs[i] = &R.d[i]; regs[8 + i] = &R.a[i]; }
                if (tomem && m == 4) {
                    uint32_t a_ = R.a[r];
                    for (int i = 0; i < 16; i++) if (mask >> i & 1) { a_ -= size; wrz(a_, *regs[15 - i], size); }
                    R.a[r] = a_;
                } else {
                    if ((m == 3 && tomem) || m == 4) rt_fatal("interprete: movem modo", pc);
                    uint32_t a_ = m == 3 ? R.a[r] : ic_addr(m, r, &p, pc);
                    for (int i = 0; i < 16; i++) if (mask >> i & 1) {
                        if (tomem) wrz(a_, *regs[i], size); else *regs[i] = size == 2 ? sx16(rd16(a_)) : rd32(a_);
                        a_ += size;
                    }
                    if (m == 3) R.a[r] = a_;
                }
            } else if ((op & 0xFFF8) == 0x4E50) { int32_t d = ic_s16(ic_w(p)); p += 2; PUSH32(R.a[r]); R.a[r] = R.a[7]; R.a[7] += d; }  // link
            else if ((op & 0xFFF8) == 0x4E58) { R.a[7] = R.a[r]; R.a[r] = rd32(R.a[7]); R.a[7] += 4; }                                 // unlk
            else if ((op & 0xFFC0) == 0x40C0) { EA E = ic_ea(m, r, 2, &p, pc); ic_wr(&E, get_sr(), 2, pc); }
            else if ((op & 0xFFC0) == 0x44C0 || (op & 0xFFC0) == 0x46C0) {
                EA E = ic_ea(m, r, 2, &p, pc); uint32_t v = ic_rd(&E, 2); if (op & 0x200) set_sr(v); else set_ccr(v);
            } else if ((op & 0xFF00) == 0x4200 && sz) { EA E = ic_ea(m, r, sz, &p, pc); ic_wr(&E, 0, sz, pc); R.n = R.v = R.c = 0; R.z = 1; }
            else if ((op & 0xFF00) == 0x4400 && sz) { EA E = ic_ea(m, r, sz, &p, pc); uint32_t v = ic_rd(&E, sz); ic_wr(&E, f_sub(v, 0, sz), sz, pc); }
            else if ((op & 0xFF00) == 0x4000 && sz) { EA E = ic_ea(m, r, sz, &p, pc); uint32_t v = ic_rd(&E, sz); ic_wr(&E, f_subx(v, 0, sz), sz, pc); }
            else if ((op & 0xFF00) == 0x4600 && sz) { EA E = ic_ea(m, r, sz, &p, pc); uint32_t v = ~ic_rd(&E, sz); ic_wr(&E, v, sz, pc); f_logic(v, sz); }
            else if ((op & 0xFFC0) == 0x4AC0) { EA E = ic_ea(m, r, 1, &p, pc); uint32_t v = ic_rd(&E, 1); f_logic(v, 1); ic_wr(&E, v | 0x80, 1, pc); }
            else if ((op & 0xFF00) == 0x4A00 && sz) { EA E = ic_ea(m, r, sz, &p, pc); f_logic(ic_rd(&E, sz), sz); }
            else rt_fatal("interprete: grp4", pc);
        } else if (hi == 5) {
            int c = (op >> 8) & 0xF;
            if ((op & 0xC0) == 0xC0 && m == 1) {                                  // DBcc
                uint32_t t = p + ic_s16(ic_w(p)); p += 2;
                if (!cc(c)) { uint16_t w = (R.d[r] - 1) & 0xFFFF; setd(r, w, 2);
                    if (w != 0xFFFF) { IC_DCY(2, 4); pc = t & 0xFFFFFF; continue; }
                    IC_DCY(3, 5); }
            } else if ((op & 0xC0) == 0xC0) {                                     // Scc
                EA E = ic_ea(m, r, 1, &p, pc);
                uint32_t t_ = cc(c);
                if (C[2] != 0xFF) { if (t_) { IC_DCY(2, 4); RTK(C[4] != 0xFF ? C[4] : C[1]); } else IC_DCY(3, 5); }
                ic_wr(&E, t_ ? 0xFF : 0, 1, pc);
            } else {                                                              // addq/subq
                uint32_t q = ((op >> 9) & 7) ? (op >> 9) & 7 : 8; int sub = op & 0x100;
                if (m == 1) { if (sub) R.a[r] -= q; else R.a[r] += q; }
                else { EA E = ic_ea(m, r, sz2, &p, pc); uint32_t v = ic_rd(&E, sz2); ic_wr(&E, sub ? f_sub(q, v, sz2) : f_add(q, v, sz2), sz2, pc); }
            }
        } else if (hi == 6) {                                                     // bra/bsr/bcc
            int c = (op >> 8) & 0xF; int32_t d = ic_s8(op & 0xFF);
            if (d == 0) { d = ic_s16(ic_w(p)); p += 2; }
            uint32_t t = pc + 2 + d;
            if (c == 1) { PUSH32(p); IC_CALL(t); }
            if (c == 0) { pc = t & 0xFFFFFF; continue; }
            if (cc(c)) { IC_DCY(2, 4); pc = t & 0xFFFFFF; continue; }
            IC_DCY(3, 5);
        } else if (hi == 7) { uint32_t v = sx8(op & 0xFF); R.d[(op >> 9) & 7] = v; f_logic(v, 4); }   // moveq
        else if ((hi == 8 || hi == 0xC) && (op & 0x1F0) == 0x100) {               // abcd/sbcd
            int x = (op >> 9) & 7;
            if (!(op & 8)) setd(x, hi == 0xC ? f_abcd(R.d[r], R.d[x]) : f_sbcd(R.d[r], R.d[x]), 1);
            else { R.a[r] -= r == 7 ? 2 : 1; uint32_t s_ = rd8(R.a[r]); R.a[x] -= x == 7 ? 2 : 1; uint32_t a_ = R.a[x];
                   wr8(a_, hi == 0xC ? f_abcd(s_, rd8(a_)) : f_sbcd(s_, rd8(a_))); }
        } else if ((hi == 8 || hi == 0xC) && (op & 0xC0) == 0xC0) {               // mul/div
            int dn = (op >> 9) & 7, sgn = op & 0x100;
            EA E = ic_ea(m, r, 2, &p, pc); uint16_t src_ = ic_rd(&E, 2);
            uint32_t sc = m == 0 ? R.d[r] : src_;      // gen68k: extra_c usa R.d[r] completo si la fuente es Dn
            if (xk == 3) CYC(2 * __builtin_popcount(sc & 0xFFFF));
            else if (xk == 4) CYC(2 * __builtin_popcount(((sc & 0xFFFF) ^ ((sc & 0xFFFF) << 1)) & 0xFFFF));
            else if (xk == 5) CYC(divu68k_cyc(R.d[dn], sc));
            else if (xk == 6) CYC(divs68k_cyc(R.d[dn], sc));
            if (hi == 0xC) {
                uint32_t v = sgn ? (uint32_t)((int32_t)(int16_t)R.d[dn] * (int16_t)src_) : (R.d[dn] & 0xFFFF) * src_;
                R.d[dn] = v; f_logic(v, 4);
            } else if (sgn) {
                int32_t sv = (int16_t)src_, dv = (int32_t)R.d[dn]; if (!sv) rt_fatal("div0", pc);
                if (dv == (int32_t)0x80000000 && sv == -1) { R.n = R.v = R.c = 0; R.z = 1; R.d[dn] = 0; }
                else { int32_t q = dv / sv, rm = dv % sv; if (q == (int16_t)q) { R.d[dn] = ((uint32_t)rm << 16) | (q & 0xFFFF); f_logic(q, 2); } else { R.v = 1; R.n = 1; R.c = 0; } }
            } else {
                uint32_t sv = src_, dv = R.d[dn]; if (!sv) rt_fatal("div0", pc);
                uint32_t q = dv / sv, rm = dv % sv; if (q < 0x10000) { R.d[dn] = (rm << 16) | q; f_logic(q, 2); } else { R.v = 1; R.n = 1; R.c = 0; }
            }
        } else if (hi == 0xC && (op & 0x130) == 0x100) {                          // exg
            int x = (op >> 9) & 7, k = (op >> 3) & 0x1F; uint32_t *a, *b;
            if (k == 8) { a = &R.d[x]; b = &R.d[r]; } else if (k == 9) { a = &R.a[x]; b = &R.a[r]; }
            else if (k == 0x11) { a = &R.d[x]; b = &R.a[r]; } else { rt_fatal("interprete: exg", pc); a = b = 0; }
            uint32_t t = *a; *a = *b; *b = t;
        } else if (hi == 8 || hi == 9 || hi == 0xB || hi == 0xC || hi == 0xD) {   // Gen.arith
            int dn = (op >> 9) & 7, opm = (op >> 6) & 7;
            if ((hi == 9 || hi == 0xD || hi == 0xB) && (opm == 3 || opm == 7)) {  // suba/adda/cmpa
                int size = opm == 3 ? 2 : 4; EA E = ic_ea(m, r, size, &p, pc); uint32_t v = ic_rd(&E, size); if (size == 2) v = sx16(v);
                if (hi == 0xB) f_cmp(v, R.a[dn], 4); else if (hi == 9) R.a[dn] -= v; else R.a[dn] += v;
            } else {
                static const int S3[4] = {1, 2, 4, 4}; int size = S3[opm & 3], todst = opm & 4;
                if ((hi == 9 || hi == 0xD) && todst && m <= 1) {                  // addx/subx
                    if (m == 0) setd(dn, hi == 9 ? f_subx(R.d[r], R.d[dn], size) : f_addx(R.d[r], R.d[dn], size), size);
                    else { R.a[r] -= (r == 7 && size == 1) ? 2 : size; uint32_t s_ = rdz(R.a[r], size);
                           R.a[dn] -= (dn == 7 && size == 1) ? 2 : size; uint32_t a_ = R.a[dn];
                           wrz(a_, hi == 9 ? f_subx(s_, rdz(a_, size), size) : f_addx(s_, rdz(a_, size), size), size); }
                } else if (hi == 0xB) {
                    if (todst && m == 1) rt_fatal("interprete: cmpm", pc);
                    EA E = ic_ea(m, r, size, &p, pc);
                    if (todst) { uint32_t v = ic_rd(&E, size) ^ R.d[dn]; ic_wr(&E, v, size, pc); f_logic(v, size); }
                    else f_cmp(ic_rd(&E, size), R.d[dn], size);
                } else {
                    EA E = ic_ea(m, r, size, &p, pc);
                    if (hi == 8 || hi == 0xC) {
                        uint32_t v = hi == 8 ? (ic_rd(&E, size) | R.d[dn]) : (ic_rd(&E, size) & R.d[dn]);
                        if (todst) ic_wr(&E, v, size, pc); else setd(dn, v, size);
                        f_logic(v, size);
                    } else if (todst) ic_wr(&E, hi == 9 ? f_sub(R.d[dn], ic_rd(&E, size), size) : f_add(R.d[dn], ic_rd(&E, size), size), size, pc);
                    else setd(dn, hi == 9 ? f_sub(ic_rd(&E, size), R.d[dn], size) : f_add(ic_rd(&E, size), R.d[dn], size), size);
                }
            }
        } else if (hi == 0xE) {
            if ((op & 0xC0) == 0xC0) {                                            // shift de memoria (1 bit)
                EA E = ic_ea(m, r, 2, &p, pc); uint32_t v = ic_rd(&E, 2);
                ic_wr(&E, f_shift((op >> 9) & 3, (op >> 8) & 1, v, 1, 2), 2, pc);
            } else {
                int c = (op >> 9) & 7;
                if (xk == 2) { int e_ = 2 * (R.d[c] & 63); CYC(e_); if (dyn) RTK(rt_k + e_); }
                int cnt = (op & 0x20) ? (int)(R.d[c] & 63) : (c ? c : 8);
                setd(r, f_shift((op >> 3) & 3, (op >> 8) & 1, R.d[r], cnt, sz2), sz2);
            }
        } else rt_fatal("interprete: instruccion no soportada", pc);
        pc = p;
    }
#undef IC_RET
#undef IC_CALL
#undef IC_JMP
#undef IC_DCY
}
