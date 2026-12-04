# Modelo de ciclos exacto: 68000 de MAME 0.289 en 1944 (CPS2)

Resultado: **100 % de instrucciones exactas** (1 617 062 instrucciones del juego + 271 857 de una prueba sintética
con operandos aleatorios), y **costo y fase de la IRQ exactos** en todas las comprobadas: 28 030 IRQs registradas con
breakpoint en tres partidas + 38 seguidas instrucción a instrucción en trazas, incluidas las dos del borrado
de 0x7206/0x7218 (cuadros N=2483 y 2484).

## 1. Reloj y fase

| Dato | Valor | Origen |
|---|---|---|
| Reloj del 68000 | `16_MHz_XTAL`, `set_clock_scale(0.7375)` en `init_cps2nc` → 11 800 000 ciclos/s | cps2.cpp:1740, 10952 |
| Unidad de `totalcycles` | ciclos del 68000 **sin escalar** (cada acceso de bus = 4, sin wait states) | diexec.cpp `total_cycles()` |
| 1 ciclo | `P = 10^18 / 11 800 000 = 84 745 762 711` attosegundos (división entera de MAME) | diexec.cpp:479 |
| Pantalla | pixel clock 8 MHz, 512 × 262, vblank en la línea 240 | cps1.h:39-47 |
| 1 cuadro | `F = 262·512·125 ns = 16 768 000 000 000 000` as = **197 862,4000020 ciclos** | |

El clock scale no cambia cómo se cuentan los ciclos: solo hace que cada ciclo dure 1/11,8 MHz en vez de 1/16 MHz.

**Fase.** En MAME el tiempo 0 es el *inicio* del vblank (no la línea 0), así que la línea 240 del cuadro N cae en `t = N·F`.
La IPL1 (IRQ 2) se levanta en el ciclo:

```
C_assert(N) = floor(N · F / P) = 197862·N + floor(N · 33898476118 / 84745762711)     N = 1, 2, 3...
```
(la segunda forma no desborda 64 bits). Ej.: N=2484 → 491 490 201.
El runtime actual usa `frame_cyc()*240/262` para el primer vblank: está desfasado 22 líneas (~16 615 ciclos);
también `frame_cyc()` en double sin redondeo de MAME.

**Arranque.** La primera instrucción (0x6D0) empieza con `totalcycles = 34` (el reset cuesta 34). `rt_cyc` debe partir de 34
para que la fase y el `mod 10` del IACK coincidan con MAME.

**Cuándo se toma la IRQ** (generado por microcódigo, m68000-sdf.cpp): cada instrucción copia `m_next_state = m_int_next_state`
en un punto fijo, `irq_k` ciclos antes de su final (antes del último ciclo de bus/interno). Por tanto:

> La IRQ se toma justo después de la instrucción I si `fin(I) − irq_k(I) ≥ C_assert(N)` (y la máscara del SR al final de I la deja pasar),
> y no se tomó después de la instrucción anterior. El caso de igualdad cuenta como "vista" (verificado: N=2478).

La línea queda alta hasta el IACK (`irqack_r` la baja), así que si está enmascarada se toma en el primer punto de muestreo tras desenmascarar.

**Costo de la IRQ** (desde el fin de I hasta el primer ciclo de la instrucción en 0x652). El ciclo IACK pasa por
`vpa_sync` (sincronía con el reloj E de 6800, periodo 10) + `vpa_after` (1 ciclo):
```
t    = fin(I) + 10                  // itlx1..4: 2+2+2 + escritura de 4
mod  = t % 10
wait = (mod < 7) ? 10 - mod : 20 - mod
costo = 10 + wait + 4 + 1 + 30 = 45 + wait          // 49..58 ciclos
entrada(0x652) = t + wait + 35      // siempre ≡ 5 (mod 10)
```
Por eso los intervalos entre entradas a 0x652 son múltiplos de 10: 197 860 / 197 870 / 197 850 / 197 880 / 197 840
(media 197 862,4). `mod` usa `totalcycles` absoluto, de ahí que el reloj del port deba ser idéntico desde el arranque.

**STOP** (no visto en las trazas): cuesta 4 y se re-ejecuta cada 4 ciclos con muestreo a los 2; con inicio S0 la IRQ se toma tras
la iteración j = max(0, ceil((C_assert − S0 − 2)/4)), fin = S0 + 4(j+1), y luego el costo normal.

## 2. Ciclos por instrucción: `ciclos68k.py`

```python
from ciclos68k import cycles        # w(addr) -> word big-endian del ROM descifrado
c = cycles(w, pc)
```
| Clave | Significado |
|---|---|
| `base` | ciclos totales (incluye EA) cuando no hay parte dinámica |
| `taken` / `not_taken` | Bcc: 10 / 8 (.s) o 12 (.w). Scc Dn: verdadera 6 / falsa 4 |
| DBcc | `base` = condición verdadera 12, `taken` = salta 10, `not_taken` = contador llega a −1, 14 |
| `extra_c` | expresión C que se **suma** a `base` en ejecución. `{src}` = operando fuente de 16 bits cuando viene de memoria |
| `extra_py` | lo mismo en Python `f(d, src)` (lo usa el validador) |
| `irq_k` | ciclos antes del fin en que se muestrea la IRQ (4 casi siempre; 2 en: shifts/rotaciones de registro, MUL, ADDQ/SUBQ a An, ops .L <ea>,Dn (ADD/SUB/AND/OR/CMP), ADDA/SUBA/CMPA, ORI/ANDI/…/CMPI .L a Dn, NEG/NOT/CLR/NEGX .L Dn, ADDX/SUBX .L Dn, ABCD/SBCD Dn, NBCD Dn, EXG, MOVE from SR Dn, bits sobre Dn) |
| `irq_k_taken` | Scc Dn verdadera: 2 (falsa: 4) |

Partes dependientes del dato (todas verificadas contra MAME):
- Shift/rotación por registro: `extra_c = '2*(R.d[x] & 63)'` sobre base 6 (.b/.w) / 8 (.l).
- MULU: `38 + EA + 2·popcount(src)`; MULS: `38 + EA + 2·popcount((src ^ (src<<1)) & 0xFFFF)`. Con `#imm` sale todo en `base`.
- DIVU/DIVS: `base = EA`, `extra_c = 'divu68k_cyc(R.d[x], src)'` / `divs68k_cyc` → `ciclos68k.h` (algoritmo de J. Cwik;
  overflow = 10 en DIVU). Probado C = Python en 200 000 pares.
- BCHG/BSET/BCLR Dn,Dn: +2 si `(R.d[x] & 31) >= 16`. Con `#n` el número de bit está en la extensión y va en `base`.
- MOVEM: `base` ya cuenta los registros de la máscara (4 por registro .w, 8 por .l).

CPS2 en MAME **no** tiene wait states (el comentario "HACK: RAM access waitstates etc. aren't emulated" es justo el clock scale):
el único acceso con espera es el IACK.

### Integración sugerida (no toqué gen68k.py ni el runtime)
Hoy `HIT` comprueba el evento **después** de sumar los ciclos de la instrucción que empieza. Lo exacto es comprobar al inicio de
cada instrucción J con el fin de la anterior (con sus extras ya sumados) y su `irq_k`:
```c
#define HIT(p, c, k) do { if (rt_cyc - rt_k >= rt_next_event) rt_event(p); rt_cyc += (c); rt_k = (k); } while (0)
// rt_next_event = C_assert(N); rt_event: si la máscara deja pasar, rt_cyc += 45 + wait(rt_cyc + 10) y llama a 0x652.
// En la rama tomada de Bcc/DBcc/Scc sumar la diferencia (taken - base); Scc verdadera además rt_k = 2.
// Shift/MUL/DIV/bit: rt_cyc += extra_c dentro de la instrucción.
```
Tras RTE/`move #,sr` se evalúa la máscara con el SR nuevo (MAME llama a `update_interrupt()` al escribir SR, antes del muestreo).

## 3. Validación

Herramientas (en esta carpeta):
- `captura/run.sh <dir> <inp> "a-b,c-d" <max>` + `captura/cyctrace.lua`: traza MAME en ventanas de cuadros con
  `trace archivo,maincpu,noloop,{tracelog "%d %X ... |",totalcycles,d0..d7,a0..a6,sp,sr}` (sin `noloop` MAME colapsa los bucles)
  y un `bpset 652,1,{printf "I %d %d %X %X",totalcycles,lastinstructioncycles,d@(sp+2),w@sp; g}` para cada IRQ
  (salida en `irq.txt` vía `debugger.consolelog`). Símbolos confirmados en debugcpu.cpp:549-551:
  `cycles` (= ciclos restantes del slice), `totalcycles`, `lastinstructioncycles` (= totalcycles − el de la instrucción anterior).
- `validar.py 1944_dec.bin trazas...`: ciclos de cada instrucción (modelo vs diferencia de `totalcycles`) y costo de cada IRQ.
- `fase.py 1944_dec.bin trazas...` y `fase.py --irq irq.txt`: regla de fase/muestreo.
- `captura/inject.lua` + `mkpatched.py`: prueba sintética (inyecta en el espacio de opcodes un bucle de DIVU/DIVS/MULU/MULS/
  LSL/ASR/BSET/BCLR/BCHG/BTST con operandos aleatorios; ejecutar con `LUA=inject.lua captura/run.sh ...`).
- `estatico/`: enumera todos los caminos de cada manejador de `m68000-sdf.cpp` (MAME 0.289) y compara con el modelo
  para los 65 536 opcodes (requiere las fuentes de MAME).

Trazas usadas (no incluidas, 180 MB): arranque (cuadros 1-40, 1 M instrucciones), partida 1 cuadros
800-801, 1500-1503, 2000-2001, 2326-2332, 2478-2490 (incluye el borrado de 44 KB y la IRQ dentro de él);
partida 3 cuadros 3000, 6502-6506, 8000, 13686-13690, 15000, 22000 (los 6504 y 13688 son los de más carga: la IRQ cae
fuera del bucle ocioso); partida 2 cuadros 1200, 2500, 4000.

| Prueba | Resultado |
|---|---|
| Instrucciones del juego | **1 617 062 / 1 617 062 exactas** |
| Prueba sintética MUL/DIV/shift/bit (operandos aleatorios) | **271 857 / 271 857 exactas** (+2 522 MUL/DIV con fuente en memoria no deducible del resultado, no comparadas) |
| Costo de IRQ en trazas | 44 / 44 |
| Fase (instrucción exacta donde cae la IRQ) en trazas | 38 / 38 (incl. N=2483 en `move.w d1,(a0)+` @7218 y N=2484 en `dbra` @721A, N=6504 en `dbra` @14238, N=13688 en `move.w (a,A6),d2` @1C0F2) |
| Costo + fase, IRQs del bucle ocioso en todo el recorrido (bp) | 28 030 / 28 030 (partida 1: 2 342, partida 3: 21 843, partida 2: 3 845) |
| Estático (todos los opcodes, caminos del microcódigo) | todos coinciden salvo bucles (MUL/DIV/shift/MOVEM: los cubren trazas). TAS corregido a 10+EA |

Por tipo (instrucciones del juego, todas exactas): tst 286 441, move 327 315, beq tomada 272 274, cmpi 114 647,
dbra 111 293 saltando / 21 242 expirando, lea 102 589, cmp 43 959, moveq 43 617, bne 38 294 T / 43 390 NT, addq 42 890,
movea 42 315, cmpa 19 830, bpl 16 368 T, addi 13 230, andi 9 051, bcc 8 839 T, rts 5 597, add 5 923, swap 5 431,
btst 3 657, bsr 3 080, asl 2 801, movem 2 417, adda 2 324, jsr 2 502, subi 2 009, bra 1 963, subq 1 209, rol 1 128,
jmp 1 079, ror 979, neg 802, or 795, sub 721, clr 708, bset 637, lsl 432, bclr 350, lsr 190, ori 176, not 217, nop 158,
muls 98, st 98, rte 54, mulu 32, exg 29, bchg 24, ext 22, pea 19, abcd 16, divu 15, y todas las variantes de Bcc.

Censo del código del juego (63 060 instrucciones de `fns_all.txt`): 53 987 de costo fijo, 8 805 ramas, 268 con parte dinámica
(MUL 126, DIV 129, shift por registro 5, bit dinámico 8).

## 4. Lo que no quedó verificado / riesgos
- Excepciones no vistas: división por cero, TRAP/line-A/F, CHK con trap, errores de bus/dirección, TRACE, STOP.
  Sus tiempos salen solo del análisis estático o de la tabla de Motorola.
- IRQ 4/6 (raster de CPS-B-21): 1944 no las usó en ninguna partida (todas las entradas fueron a 0x652); si aparecieran,
  su instante depende de los contadores raster, no de `C_assert`.
- El planificador de MAME convierte tiempo a ciclos con `(delta >> 6) / 1324152542` (no exactamente `/P`); en teoría podría
  adelantar la parada 1 ciclo en algún cuadro raro. No ocurrió en 28 074 IRQs; si el port diverge por 1 ciclo, mirar ahí.
- `{src}` de MUL/DIV con operando en memoria: el generador tiene que pasar el valor leído (en la prueba sintética esos casos
  no se pudieron comparar cuando el resultado no permite deducir el operando; los de registro sí, todos exactos).

## Muestreo EFECTIVO de la IRQ (2026-12-03) — cierra los ultimos desfases
MAME solo "se entera" de una IRQ nueva cuando la CPU cede el paso, y eso ocurre solo en un acceso al bus (si su fin >= fin
del timeslice; `read_interruptible` + `m_icount <= 0`) o entre instrucciones (`while(m_icount > 0)` en execute_run).
Por eso el punto efectivo NO es la linea `m_next_state = m_int_next_state`, sino el fin del ultimo acceso al bus antes de
ella (o el inicio de la instruccion si no hubo). Cambia en bucles internos sin bus (shifts: `irq = total - 4`, dinamico
con `RTK(rt_k + extra)` en shifts por registro) y en caminos de Bcc sin acceso previo (Bcc.b no tomado: 8).
- `estatico/mcu_static2.py` (caminos del microcodigo con ultimo acceso) -> `irq_eff.py` -> `irq_eff.json` (por opcode).
- `ciclos68k.cycles()` aplica la capa encima del modelo validado (`IRQ_EFF=0` la quita); gen68k emite RTK por camino.
- MUL/DIV/CHK: el desplazamiento depende del dato; sin cambio (shortcut: modelar si algun dia aparece un desfase ahi).
- Medida: "PC interrumpido distinto" de `rt_verify` con `RTPC0=0 RTPC=999999`. partida6: 56 -> 0; avisos p3/p5/p6 -> 0.
- Diagnostico usado: `rt_cyclog` (-DRT_CYCLOG, CYCLOG=a,b) vs `herramientas/cyctrace.lua` (totalcycles). Ojo: el
  cuadro de rt_verify cuenta IRQs entregadas; el de MAME cuenta cuadros de video (N de c_assert).
