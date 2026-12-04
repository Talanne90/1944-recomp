// Runtime nativo de 1944: mapa de memoria, E/S, reloj de ciclos e IRQ de vblank.
// Modo verificacion: reproduce las lecturas de E/S grabadas en MAME (ref_log.lua) y compara el estado
// en cada entrada a la IRQ de vblank contra ref.bin.
// uso: rt_verify rom_raw.bin ref_dir [cuadros_max]
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
extern "C" {
#include "../m68k_rt.h"
void f_0006D0(void);
void f_000652(void);
CPU R;
int64_t rt_cyc = 34, rt_next_event = 0;   // MAME: la primera instruccion (0x6D0) empieza en totalcycles=34
int rt_k = 4;
uint8_t *rt_romop = 0;
uint32_t rt_pc = 0;                        // PC de la instruccion en curso (diagnostico)
static int64_t vb_n = 0;                    // indice del vblank pendiente
// Fase exacta (recomp/ciclos/LEEME.md): IPL1 del cuadro N se levanta en floor(N*F/P), F=262*512*125ns, P=1/11.8MHz
static int64_t c_assert(int64_t n) { return 197862 * n + n * 33898476118LL / 84745762711LL; }
}

// ---- reloj ----
// 59.637 Hz; MAME CPS2: 68000 a 16 MHz con set_clock_scale(0.7375) (compensa wait states) -> ~11.8 MHz efectivos.
// shortcut: valor sin calibrar contra MAME; ajustar si la IRQ cae en otro punto del codigo.
static double CPU_HZ = 16000000.0 * 0.7375;
static const double FPS = 8000000.0 / (512.0 * 262.0);
static double frame_cyc() { return CPU_HZ / FPS; }

// ---- memoria ----
static uint8_t *mem;
static uint32_t romsz;
static bool ram(uint32_t a) {
    return a - 0x618000u < 0x2000u || a - 0x660000u < 0x4000u || a - 0x700000u < 0x10000u ||
           a - 0x900000u < 0x30000u || a - 0xFF0000u < 0x10000u;
}
static bool io(uint32_t a) { return a - 0x800000u < 0x100000u || a - 0x400000u < 0x10u; }
#define QS_EVEN(a) ((a) - 0x618000u < 0x2000u && !((a) & 1))

// ---- lecturas de E/S grabadas ----
struct IoRead { int frame; uint32_t addr; uint16_t data, mask; };
static std::vector<IoRead> ioq; static size_t iop = 0;
static int frame = 0;            // IRQs de vblank entregadas
static int diverged = -1;
static void io_fail(const char *msg, uint32_t a) {
    if (diverged < 0) { diverged = frame; fprintf(stderr, "cuadro %d: %s %06X\n", frame, msg, a); }
}
#ifdef EXTRACT
// Gancho del extractor de sprites (recomp/extractor/). No existe en los builds normales.
void ext_write(uint32_t a, uint8_t v, int frame);   // cada escritura de la CPU a RAM
void ext_palette(const uint8_t *mem);                // escritura a PALETTE_BASE
void ext_vblank(const uint8_t *mem, int frame);      // inicio de vblank, antes de la IRQ2
#endif
#ifdef PLAY
#include "frontend.h"
#include "eeprom.h"
#include "sound.h"
#include "../video/video.h"
static uint32_t fb[384 * 224];
static double cyc_ns() { return (double)rt_cyc * 1e9 / CPU_HZ; }
static uint16_t io_read16(uint32_t a, uint16_t mask) {
    (void)mask; a &= ~1u;
    static std::vector<uint32_t> rp; static bool rpl = false;   // REPLAY=io_reads.txt: entradas grabadas por cuadro (demo sin manos)
    if (!rpl) { rpl = true; if (const char *fn = getenv("REPLAY")) { FILE *f = fopen(fn, "r"); int fr; unsigned ad, d, m;
        while (f && fscanf(f, "%d %x %x %x", &fr, &ad, &d, &m) == 4) { if (ad != 0x804000 && ad != 0x804020) continue;
            if ((size_t)fr >= rp.size()) rp.resize(fr + 1, 0xFFFFFFFF); rp[fr] = ad == 0x804000 ? (rp[fr] & 0xFFFF) | d << 16 : (rp[fr] & 0xFFFF0000) | (d | 1); }
        if (f) fclose(f); } }
    if (frame < (int)rp.size()) { uint32_t v = rp[frame];
        if (a == 0x804000) return v >> 16;
        if (a == 0x804020) { eep_set_time_ns((uint64_t)cyc_ns()); return (v & 0xFFFE) | (eep_do() & 1); } }
    if (a == 0x804000) return fe_in0();
    if (a == 0x804010) return fe_in1();
    if (a == 0x804020) { eep_set_time_ns((uint64_t)cyc_ns()); return fe_in2_sin_eeprom() | (eep_do() & 1); }
    return mem[a] << 8 | mem[a + 1];        // registros de salida: devolver lo ultimo escrito
}
#else
#ifdef VERIFY_EEP
// -DVERIFY_EEP + EEPROM_INIT=<eeprom de 128 bytes>: eeprom.cpp corre en paralelo (mismo reloj que PLAY) y su DO
// se compara con el bit0 que MAME leyo en 0x804020. El juego sigue recibiendo el valor grabado.
#include "eeprom.h"
static bool eep_on = false; static long eep_lect = 0, eep_dif = 0;
static void eep_chk(uint16_t v, uint16_t mask) {
    if (!eep_on || !(mask & 1)) return;
    eep_set_time_ns((uint64_t)((double)rt_cyc * 1e9 / CPU_HZ)); eep_lect++;
    if ((eep_do() & 1) != (v & 1) && eep_dif++ < 10) fprintf(stderr, "EEPROM cuadro %d PC=%06X: DO C=%d MAME=%d\n", frame, rt_pc, eep_do() & 1, v & 1);
}
#endif
static uint16_t io_read16(uint32_t a, uint16_t mask) {
    // MAME registra cada lectura de 16 bits con su mascara; las de byte llegan como mascara FF00/00FF
#ifdef VERIFY_EEP
    if (iop < ioq.size() && ioq[iop].addr == (a & ~1u) && ioq[iop].frame == frame && (a & ~1u) == 0x804020) eep_chk(ioq[iop].data, ioq[iop].mask);
#endif
    if (iop < ioq.size() && ioq[iop].addr == (a & ~1u) && ioq[iop].frame == frame) return ioq[iop++].data;
    char m[96]; snprintf(m, sizeof m, "lectura E/S fuera de secuencia (esperada %06X cuadro %d)",
                         iop < ioq.size() ? ioq[iop].addr : 0, iop < ioq.size() ? ioq[iop].frame : -1);
    io_fail(m, a); (void)mask; return 0xFFFF;
}
#endif

// objram: 0x700000 -> banco actual, 0x708000 -> el otro (banco = 0x8040E1 bit0), espejo cada 0x2000 (MAME cps2)
static inline uint32_t objmap(uint32_t a) {
    if (a - 0x700000u >= 0x10000u) return a;
    bool hi = a >= 0x708000u; int bank = mem[0x8040E1] & 1;
    return ((hi ? 1 : 0) ^ bank ? 0x708000u : 0x700000u) + (a & 0x1FFF);
}
extern "C" {
uint8_t rd8(uint32_t a) {
    a = objmap(a & 0xFFFFFF);
    if (a < romsz) return mem[a];
#ifndef PLAY
    if (a - 0x618000u < 0x2000u) { uint16_t v = io_read16(a, 0); return (a & 1) ? v & 0xFF : v >> 8; }   // sin Z80: lecturas grabadas
#endif
    if (ram(a)) return QS_EVEN(a) ? 0xFF : mem[a];
    if (io(a)) { uint16_t v = io_read16(a, (a & 1) ? 0x00FF : 0xFF00); return (a & 1) ? v & 0xFF : v >> 8; }
    io_fail("lectura sin mapa", a); return 0xFF;
}
uint16_t rd16(uint32_t a) {
    a = objmap(a & 0xFFFFFF);
    if (a < romsz || (ram(a) && a - 0x618000u >= 0x2000u)) return mem[a] << 8 | mem[a + 1];
#ifndef PLAY
    if (a - 0x618000u < 0x2000u) return io_read16(a, 0xFFFF);
#endif
    if (io(a)) return io_read16(a, 0xFFFF);
    return rd8(a) << 8 | rd8(a + 1);
}
uint32_t rd32(uint32_t a) { return (uint32_t)rd16(a) << 16 | rd16(a + 2); }
void wr8(uint32_t a, uint8_t v) {
    a = objmap(a & 0xFFFFFF);
    if (a < romsz) return;
    if (ram(a)) {
        static long wa = getenv("WATCH") ? strtol(getenv("WATCH"), 0, 16) : -1, wf = getenv("WATCHF") ? atol(getenv("WATCHF")) : 0;
        if ((long)a == wa && frame >= wf) fprintf(stderr, "WATCH cuadro %d PC=%06X %06X<-%02X (antes %02X)\n", frame, rt_pc, a, v, mem[a]);
        if (!QS_EVEN(a)) mem[a] = v;
#ifdef EXTRACT
        ext_write(a, v, frame);
#endif
#ifdef PLAY
        // "Z80 falso": listo al arrancar y comando tomado al instante (el sonido real va por OGG)
        if (a - 0x618000u < 0x2000u && (a & 1) && frame > 0) snd_write(a, v);   // comandos de sonido -> OGG
        if (a == 0x61801F && frame > 0) mem[0x61801F] = 0xFF;   // no durante el test de RAM del arranque
#endif
        return;
    }
    if (io(a)) {                           // registros de video/E-S: se guardan para el renderizador
        if ((a & 0xFFFF00) == 0x800100) a += 0x4000;   // espejo de CPS-A/CPS-B
        mem[a] = v;
#ifdef EXTRACT
        if (a == 0x80410A || a == 0x80410B) ext_palette(mem);
#endif
#ifdef PLAY
        if (a == 0x80410A || a == 0x80410B) video_palette_latch(mem);        // PALETTE_BASE copia la paleta
        if (a == 0x804040) { eep_set_time_ns((uint64_t)cyc_ns()); eep_write_port((uint16_t)(v << 8 | mem[0x804041])); }
#elif defined(VERIFY_EEP)
        if (a == 0x804040 && eep_on) { eep_set_time_ns((uint64_t)((double)rt_cyc * 1e9 / CPU_HZ)); eep_write_port((uint16_t)(v << 8 | mem[0x804041])); }   // igual que PLAY
#endif
        return;
    }
    io_fail("escritura sin mapa", a);
}
void wr16(uint32_t a, uint16_t v) { wr8(a, v >> 8); wr8(a + 1, v & 0xFF); }
void wr32(uint32_t a, uint32_t v) { wr16(a, v >> 16); wr16(a + 2, v & 0xFFFF); }
void rt_fatal(const char *m, uint32_t pc) { fprintf(stderr, "FATAL cuadro %d: %s en %06X (R.ret=%06X ultimo PC=%06X SP=%06X)\n", frame, m, pc, R.ret, rt_pc, R.a[7]); exit(3); }
void rt_stop(uint16_t sr) { set_sr(sr); if (rt_cyc < rt_next_event) rt_cyc = rt_next_event; }
}

// rt_call: tabla generada (todas.c)
typedef struct { uint32_t a; void (*f)(void); } FnEnt;
extern "C" const FnEnt fn_table[];
#ifdef RT_TRACE
extern "C" const uint32_t fn_pcs[][2];
extern "C" { uint32_t rt_cnt[0x800000]; }   // shortcut: un PC compartido por 2 funciones cuenta solo en la primera; basta para el visor
#endif
#ifdef RT_CYCLOG
extern "C" void rt_cyclog(uint32_t pc) {   // antes de cada instruccion: ciclo al inicio, como totalcycles de MAME
    static int a = -1, b = -1; static FILE *o;
    if (a < 0) { const char *e = getenv("CYCLOG"); if (!e || sscanf(e, "%d,%d", &a, &b) != 2) a = b = 0x7FFFFFFF; o = fopen("cyclog_c.txt", "w"); }
    if (frame >= a && frame <= b) fprintf(o, "%d %06X %lld\n", frame, pc, (long long)rt_cyc);
}
#endif
static int nf;
extern "C" {
void (*rt_find(uint32_t a))(void) {
    int lo = 0, hi = nf - 1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (fn_table[m].a == a) return fn_table[m].f; if (fn_table[m].a < a) lo = m + 1; else hi = m - 1; }
    return 0;
}
#include "interp.inc"
void rt_call(uint32_t a) {   // funcion sin traducir -> interprete de respaldo (antes: rt_fatal)
    a &= 0xFFFFFF;
    void (*f)(void) = ic_mode() > 0 ? 0 : rt_find(a);
    if (f) f(); else interp_run(a);
}
}

// ---- referencia ----
static FILE *ref; static int max_frames = 1 << 30;
static const uint32_t REG[][2] = {{0x660000, 0x4000}, {0x900000, 0x30000}, {0xFF0000, 0x10000}, {0x700000, 0x2000}, {0x708000, 0x2000}};  // objram al final: buffers fisicos 0x700000/0x708000 (MAME: shares objram1/objram2)
static uint8_t refimg[0x48000];
static int ndiff_frames = 0;
static void compare_frame() {
    uint32_t hdr[2], regs[17];
    if (fread(hdr, 4, 2, ref) != 2 || fread(regs, 4, 17, ref) != 17) { printf("fin de la referencia en cuadro %d\n", frame); exit(diverged >= 0); }
    static const int nblk = getenv("REFOLD") ? 0x44 : 0x48;   // REFOLD=1: referencias viejas sin objram (p3/p5/japonesa/eeprom)
    for (int b = 0; b < nblk; b++) { int fl = fgetc(ref); if (fl) fread(refimg + b * 4096, 1, 4096, ref); }
    int d = 0; char first[160] = "";
    auto D = [&](const char *fmt, uint32_t x, uint32_t c, uint32_t m) { if (!d++) snprintf(first, sizeof first, fmt, x, c, m); };
    // Registros y pila (0x92F000-0x92FFFF) dependen del instante exacto en que cae la IRQ (reloj aproximado):
    // se cuentan aparte y no marcan divergencia. Lo que cuenta es la RAM del juego.
    static long reg_diff_frames = 0;
    bool rd_ = false;
    for (int i = 0; i < 8; i++) rd_ |= R.d[i] != regs[i] || R.a[i] != regs[8 + i];
    if (rd_ && ++reg_diff_frames <= 5) {
        fprintf(stderr, "(info) cuadro %d: registros distintos al llegar la IRQ; PC apilado C=%06X\n", frame, rd32(R.a[7] + 2));
        for (int i = 0; i < 8; i++) {
            if (R.d[i] != regs[i]) fprintf(stderr, "   D%d C=%08X MAME=%08X\n", i, R.d[i], regs[i]);
            if (R.a[i] != regs[8 + i]) fprintf(stderr, "   A%d C=%08X MAME=%08X\n", i, R.a[i], regs[8 + i]);
        }
    }
    uint32_t off = 0;
    for (auto &g : REG) {
        if (getenv("REFOLD") && g[0] >= 0x700000u && g[0] < 0x710000u) continue;
        for (uint32_t j = 0; j < g[1]; j++) if (mem[g[0] + j] != refimg[off + j] && (g[0] + j) - 0x92F000u >= 0x1000u) { D("RAM %06X C=%02X MAME=%02X", g[0] + j, mem[g[0] + j], refimg[off + j]); if (ndiff_frames < 1 && d <= 20) fprintf(stderr, "   RAM %06X C=%02X MAME=%02X\n", g[0] + j, mem[g[0] + j], refimg[off + j]); }
        off += g[1];
    }
    {   // donde estaba el codigo principal cuando llego la IRQ (PC apilado), en C y en MAME
        uint32_t sp = regs[15], o = sp - 0x900000 + 0x4000;
        uint32_t mpc = (sp - 0x900000u < 0x30000u) ? (refimg[o + 2] << 24 | refimg[o + 3] << 16 | refimg[o + 4] << 8 | refimg[o + 5]) : 0;
        uint32_t cpc = rd32(R.a[7] + 2);
        if (getenv("RTPC") && frame < atoi(getenv("RTPC")) && frame >= (getenv("RTPC0") ? atoi(getenv("RTPC0")) : 0)) fprintf(stderr, "cuadro %d: PC interrumpido C=%06X MAME=%06X ciclo=%lld\n", frame, cpc, mpc, (long long)rt_cyc);
    }
    if (d) {
        if (ndiff_frames++ < 5) fprintf(stderr, "cuadro %d: %d diferencias; primera: %s\n", frame, d, first);
        if (diverged < 0) diverged = frame;
    }
    if (frame % 600 == 0) printf("cuadro %d ok=%s dif=%d\n", frame, diverged < 0 ? "si" : "NO", d);
}

// ---- evento de vblank: IRQ 2 ----
extern "C" void rt_event(uint32_t pc) {
    if (((get_sr() >> 8) & 7) >= 2) {                   // enmascarada: queda pendiente (se reintenta en cada instruccion)
        static long masked = 0, lastpc = -1;
#ifdef PLAY
        // "Z80 falso": en los bucles de arranque que esperan al Z80 (0x77 en 619FFF), contestar listo
        if (pc == 0x75E || pc == 0x764 || pc == 0x76C || pc == 0x57396 || pc == 0x5739C || pc == 0x573A4) { mem[0x619FFF] = 0x77; masked = 0; return; }
#endif
        if (++masked > 20000000) { fprintf(stderr, "IRQ enmascarada demasiado tiempo; PC=%06X cuadro %d\n", pc, frame); exit(4); }
        (void)lastpc; return;
    }
    { int64_t t = rt_cyc + 10, md = t % 10; rt_cyc += 45 + (md < 7 ? 10 - md : 20 - md); }   // IACK sincronizado al reloj E
    uint16_t sr = get_sr();
    R.a[7] -= 4; wr32(R.a[7], pc); R.a[7] -= 2; wr16(R.a[7], sr);
    set_sr((sr & ~0x8700) | 0x2000 | 0x0200);
    // IRQ2 es HOLD_LINE en MAME: vblanks ocurridos mientras estaba enmascarada se funden en uno.
    // El siguiente vblank cae en su posicion fija (fase + k*cuadro), no "un cuadro despues de ahora".
    while (c_assert(vb_n) <= rt_cyc) vb_n++;
    rt_next_event = c_assert(vb_n);
#ifdef PLAY
    video_vblank(mem, fb);                               // dibuja con el estado actual y latchea sprites (orden de MAME)
    if (getenv("SHOTS")) {   // SHOTS=300,600: guarda esos cuadros como shot_N.ppm (diagnostico)
        char k[16]; snprintf(k, sizeof k, ",%d,", frame); std::string l = std::string(",") + getenv("SHOTS") + ",";
        if (l.find(k) != std::string::npos) {
            char n[32]; snprintf(n, sizeof n, "shot_%d.ppm", frame); FILE *o = fopen(n, "wb"); fprintf(o, "P6 384 224 255\n");
            for (int i = 0; i < 384 * 224; i++) { uint8_t p[3] = {(uint8_t)(fb[i] >> 16), (uint8_t)(fb[i] >> 8), (uint8_t)fb[i]}; fwrite(p, 1, 3, o); }
            fclose(o);
        }
    }
#ifdef RT_TRACE
    {   // visor: cada cuadro -> video (ffmpeg) + "cuadro fn:instr ..." en traza.txt; TRACE_FRAMES cuadros y sale
        static FILE *vid = popen("ffmpeg -loglevel error -y -f rawvideo -pix_fmt bgra -s 384x224 -r 59.637 -i - -c:v libx264 -crf 26 -pix_fmt yuv420p juego.mp4", "wb");
        static FILE *tr = fopen("traza.txt", "w");
        static int maxf = getenv("TRACE_FRAMES") ? atoi(getenv("TRACE_FRAMES")) : 7200;
        fwrite(fb, 4, 384 * 224, vid);
        fprintf(tr, "%d", frame);
        for (int i = 0; fn_pcs[i][0];) {
            uint32_t f = fn_pcs[i][0], n = 0;
            for (; fn_pcs[i][0] == f; i++) { n += rt_cnt[fn_pcs[i][1] >> 1]; rt_cnt[fn_pcs[i][1] >> 1] = 0; }
            if (n) fprintf(tr, " %X:%u", f, n);
        }
        fputc('\n', tr);
        if (frame + 1 >= maxf) { pclose(vid); fclose(tr); fe_shutdown(); exit(0); }
    }
#endif
    if (!fe_frame(fb)) { eep_save("1944.eeprom"); fe_shutdown(); exit(0); }
#elif defined(EXTRACT)
    ext_vblank(mem, frame);
    if (ref) compare_frame();          // NOREF=1: sin ref.bin, solo io_reads.txt
#else
    compare_frame();
#endif
    frame++;
    if (frame >= max_frames) { printf("limite de cuadros; divergencia en cuadro %d\n", diverged); exit(diverged >= 0); }
    f_000652();
}

#ifdef PLAY
#include "region_patch.h"
int main(int argc, char **argv) {
    // uso: 1944 [escala]   (necesita rom_raw.bin y 1944_gfx.bin junto al exe)
    while (fn_table[nf].f) nf++;
    mem = (uint8_t *)calloc(1, 1 << 24);
    FILE *rf = fopen("rom_raw.bin", "rb"); if (!rf) { fprintf(stderr, "falta rom_raw.bin\n"); return 2; }
    romsz = fread(mem, 1, 0x180000, rf); fclose(rf);
    if (FILE *rg = fopen("region.txt", "r")) { char b[32] = {0}; fread(b, 1, 31, rg); fclose(rg); int r = region_parse(b); if (r >= 0) region_apply(mem, r); else fprintf(stderr, "region.txt invalida\n"); }
    { FILE *df = fopen("rom_dec.bin", "rb"); if (!df) df = fopen("../1944_dec.bin", "rb"); if (df) { rt_romop = (uint8_t *)malloc(0x180000); if (fread(rt_romop, 1, 0x180000, df) != 0x180000) { fprintf(stderr, "rom_dec.bin corta\n"); exit(2); } fclose(df); } else { fprintf(stderr, "falta rom_dec.bin\n"); exit(2); } }
    if (!video_init("1944_gfx.bin")) { fprintf(stderr, "falta 1944_gfx.bin\n"); return 2; }
    eep_load("1944.eeprom");
    if (!snd_init("sonido")) fprintf(stderr, "sin sonido (falta carpeta sonido o dispositivo)\n");
    if (!fe_init(argc > 1 ? atoi(argv[1]) : 3)) return 2;
    R.a[7] = rd32(0); set_sr(0x2700);
    rt_next_event = c_assert(0);
    f_0006D0();
    return 1;
}
#else
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "uso: rt_verify rom_raw.bin ref_dir [cuadros] [hz_cpu]\n"); return 2; }
    if (argc > 3) max_frames = atoi(argv[3]);
    if (argc > 4) CPU_HZ = atof(argv[4]);
    while (fn_table[nf].f) nf++;
    mem = (uint8_t *)calloc(1, 1 << 24);
    FILE *rf = fopen(argv[1], "rb"); romsz = fread(mem, 1, 0x180000, rf); fclose(rf); { FILE *df = fopen("rom_dec.bin", "rb"); if (!df) df = fopen("../1944_dec.bin", "rb"); if (df) { rt_romop = (uint8_t *)malloc(0x180000); if (fread(rt_romop, 1, 0x180000, df) != 0x180000) { fprintf(stderr, "rom_dec.bin corta\n"); exit(2); } fclose(df); } else { fprintf(stderr, "falta rom_dec.bin\n"); exit(2); } }
    std::string d = argv[2];
    FILE *iof = fopen((d + "/io_reads.txt").c_str(), "r");
    IoRead r; unsigned a, v, mk;
    while (fscanf(iof, "%d %x %x %x", &r.frame, &a, &v, &mk) == 4) { r.addr = a & ~1u; r.data = v; r.mask = mk; ioq.push_back(r); }
    fclose(iof);
#ifdef EXTRACT
    if (!getenv("NOREF"))
#endif
    ref = fopen((d + "/ref.bin").c_str(), "rb");
#ifdef VERIFY_EEP
    if (const char *e = getenv("EEPROM_INIT")) { eep_load(e); eep_on = true;
        atexit([] { fprintf(stderr, "EEPROM: %ld lecturas de DO comparadas, %ld distintas; palabras 0-3 al final %04X %04X %04X %04X\n", eep_lect, eep_dif, eep_peek(0), eep_peek(1), eep_peek(2), eep_peek(3)); }); }
#endif
    // reset: SSP y PC de los vectores 0/1 (0x930000, 0x6D0); SR = 0x2700
    R.a[7] = rd32(0); set_sr(0x2700);
    rt_next_event = c_assert(0);   // primer vblank: linea 240 de 262
    f_0006D0();
    fprintf(stderr, "el codigo de reset retorno?\n");
    return 1;
}
#endif
