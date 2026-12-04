# Modelo de ciclos del 68000 tal como lo cuenta el nucleo m68000 (microcodigo) de MAME 0.289.
# Unidad: ciclos de CPU de MAME (los de `totalcycles`); en CPS2 1 ciclo = 1/11.8 MHz (16 MHz * 0.7375).
# CPS2 no tiene wait states en MAME: solo el ciclo IACK de la IRQ tiene espera (sincronia con el reloj E, ver LEEME).
#
# cycles(w, pc) -> dict
#   'base'      ciclos totales de la instruccion cuando no hay parte dinamica.
#   'taken' / 'not_taken'   Bcc: rama tomada / no tomada.  Scc Dn: condicion verdadera / falsa.
#               DBcc: 'base' = condicion verdadera (sale sin decrementar, 12), 'taken' = salta (contador != -1, 10),
#               'not_taken' = contador expiro (-1, 14).
#   'extra_c'   expresion C que se SUMA a 'base' en tiempo de ejecucion (shifts por registro, MUL, DIV, bit dinamico).
#               '{src}' = valor del operando fuente de 16 bits (MUL/DIV con fuente en memoria); '{dst}' = Dn destino.
#   'extra_py'  lo mismo en Python: f(d, src) con d = lista D0..D7 (lo usa el validador).
#   'irq_k'     la IRQ se muestrea 'irq_k' ciclos antes del fin de la instruccion (4 casi siempre, 2 en algunas;
#               Scc Dn verdadera usa 'irq_k_taken' = 2).
import struct

# tiempo de calculo de direccion efectiva (byte/word, long) -- igual a las tablas de Motorola
_EA = {'Dn': (0, 0), 'An': (0, 0), '(An)': (4, 8), '(An)+': (4, 8), '-(An)': (6, 10), 'd16': (8, 12), 'd8x': (10, 14),
       'absw': (8, 12), 'absl': (12, 16), 'pc16': (8, 12), 'pcx': (10, 14), 'imm': (4, 8)}

def kind(m, r):
    return ['Dn', 'An', '(An)', '(An)+', '-(An)', 'd16', 'd8x'][m] if m < 7 else \
           ['absw', 'absl', 'pc16', 'pcx', 'imm', '?', '?', '?'][r]

def ea(m, r, lng=False): return _EA[kind(m, r)][1 if lng else 0]

def ext_words(m, r, sz):
    """palabras de extension de una EA (sz 1/2/4)"""
    k = kind(m, r)
    return {'d16': 1, 'd8x': 1, 'absw': 1, 'pc16': 1, 'pcx': 1, 'absl': 2, 'imm': 2 if sz == 4 else 1}.get(k, 0)

def popcount(x): return bin(x).count('1')

def divu_cyc(dividend, divisor):
    """DIVU <ea>,Dn sin la EA (algoritmo de J. Cwik; el microcodigo de MAME lo reproduce). divisor != 0"""
    dividend &= 0xFFFFFFFF; divisor &= 0xFFFF
    if (dividend >> 16) >= divisor: return 10
    mc = 38; hd = divisor << 16
    for _ in range(15):
        t = dividend; dividend = (dividend << 1) & 0xFFFFFFFF
        if t & 0x80000000: dividend = (dividend - hd) & 0xFFFFFFFF
        else:
            mc += 2
            if dividend >= hd: dividend = (dividend - hd) & 0xFFFFFFFF; mc -= 1
    return mc * 2

def divs_cyc(dividend, divisor):
    dividend = struct.unpack('>i', struct.pack('>I', dividend & 0xFFFFFFFF))[0]
    divisor = struct.unpack('>h', struct.pack('>H', divisor & 0xFFFF))[0]
    mc = 6 + (1 if dividend < 0 else 0)
    if (abs(dividend) >> 16) >= abs(divisor): return (mc + 2) * 2
    mc += 55
    if divisor >= 0: mc += -1 if dividend >= 0 else 1
    aq = abs(dividend) // abs(divisor)
    for _ in range(15):
        if not (aq & 0x8000): mc += 1
        aq = (aq << 1) & 0xFFFF
    return mc * 2

MULS_C = '2*__builtin_popcount((({S}) ^ (({S}) << 1)) & 0xFFFF)'

def _r(**kw): kw.setdefault('irq_k', 4); return kw

def _cycles_raw(w, pc):
    op = w(pc); hi = op >> 12; m = (op >> 3) & 7; r = op & 7; sz = (op >> 6) & 3; lng = sz == 2
    rx = (op >> 9) & 7; opm = (op >> 6) & 7
    if hi == 0:
        if op & 0x100:
            if m == 1: return _r(base=24 if op & 0x40 else 16)                      # MOVEP
            t = sz                                                                    # BTST/BCHG/BCLR/BSET Dn,<ea>
            if m == 0:
                b = {0: 6, 1: 6, 2: 8, 3: 6}[t]
                if t == 0: return _r(base=b, irq_k=2)
                return _r(base=b, extra_c='(((R.d[%d] & 31) >= 16) ? 2 : 0)' % rx,
                          extra_py=lambda d, s, x=rx: 2 if (d[x] & 31) >= 16 else 0, irq_k=2)
            if t == 0: return _r(base=4 + ea(m, r) + (2 if kind(m, r) == 'imm' else 0), irq_k=2 if kind(m, r) == 'imm' else 4)
            return _r(base=8 + ea(m, r))
        if (op >> 8) & 15 == 8:                                                       # bit #n,<ea>
            t = sz
            if m == 0:
                bit = w(pc + 2) & 31
                b = {0: 10, 1: 10, 2: 12, 3: 10}[t] + (2 if t and bit >= 16 else 0)
                return _r(base=b, irq_k=2)
            return _r(base=(8 if t == 0 else 12) + ea(m, r))
        if op in (0x003C, 0x007C, 0x023C, 0x027C, 0x0A3C, 0x0A7C): return _r(base=20)
        sub = (op >> 9) & 7                                                           # ORI ANDI SUBI ADDI EORI CMPI
        if m == 0:
            if sub == 6: return _r(base=14 if lng else 8, irq_k=2 if lng else 4)
            return _r(base=16 if lng else 8, irq_k=2 if lng else 4)
        if sub == 6: return _r(base=(12 if lng else 8) + ea(m, r, lng))
        return _r(base=(20 if lng else 12) + ea(m, r, lng))
    if hi in (1, 2, 3):                                                               # MOVE / MOVEA
        L = hi == 2; dm, dr = (op >> 6) & 7, (op >> 9) & 7
        dk = kind(dm, dr)
        dst = 0 if dk in ('Dn', 'An') else (8 if L else 4) if dk == '-(An)' else ea(dm, dr, L)
        return _r(base=4 + ea(m, r, L) + dst)
    if hi == 4:
        if (op & 0xF1C0) == 0x41C0: return _r(base={'(An)': 4, 'd16': 8, 'd8x': 12, 'absw': 8, 'absl': 12, 'pc16': 8, 'pcx': 12}[kind(m, r)])
        if (op & 0xF1C0) == 0x4180: return _r(base=10 + ea(m, r))                     # CHK sin trap
        if (op & 0xFFC0) == 0x40C0: return _r(base=6 if m == 0 else 8 + ea(m, r), irq_k=2 if m == 0 else 4)   # MOVE from SR
        if (op & 0xFFC0) in (0x44C0, 0x46C0): return _r(base=12 + ea(m, r))         # MOVE to CCR/SR
        if (op & 0xF900) == 0x4000 and sz < 3:                                        # NEGX CLR NEG NOT
            if m == 0: return _r(base=6 if lng else 4, irq_k=2 if lng else 4)
            return _r(base=(12 if lng else 8) + ea(m, r, lng))
        if (op & 0xFFC0) == 0x4800: return _r(base=6 if m == 0 else 8 + ea(m, r), irq_k=2 if m == 0 else 4)  # NBCD
        if (op & 0xFFF8) == 0x4840: return _r(base=4)                                 # SWAP
        if (op & 0xFFC0) == 0x4840:
            return _r(base={'(An)': 12, 'd16': 16, 'd8x': 20, 'absw': 16, 'absl': 20, 'pc16': 16, 'pcx': 20}[kind(m, r)])
        if (op & 0xFFB8) == 0x4880: return _r(base=4)                                 # EXT
        if (op & 0xFB80) == 0x4880:                                                   # MOVEM
            n = popcount(w(pc + 2)); per = 8 if op & 0x40 else 4
            if op & 0x400:
                b = {'(An)': 12, '(An)+': 12, 'd16': 16, 'd8x': 18, 'absw': 16, 'absl': 20, 'pc16': 16, 'pcx': 18}[kind(m, r)]
            else:
                b = {'(An)': 8, '-(An)': 8, 'd16': 12, 'd8x': 14, 'absw': 12, 'absl': 16}[kind(m, r)]
            return _r(base=b + per * n)
        if (op & 0xFF00) == 0x4A00 and sz < 3: return _r(base=4 + ea(m, r, lng))     # TST
        if (op & 0xFFC0) == 0x4AC0: return _r(base=4 if m == 0 else 10 + ea(m, r))  # TAS
        if (op & 0xFFF0) == 0x4E40: return _r(base=34)                                # TRAP
        if (op & 0xFFF8) == 0x4E50: return _r(base=16)                                # LINK
        if (op & 0xFFF8) == 0x4E58: return _r(base=12)                                # UNLK
        if (op & 0xFFF0) == 0x4E60: return _r(base=4)                                 # MOVE USP
        if op == 0x4E70: return _r(base=132)
        if op in (0x4E71, 0x4E72, 0x4E76): return _r(base=4)                          # NOP STOP TRAPV
        if op in (0x4E73, 0x4E77): return _r(base=20)                                 # RTE RTR
        if op == 0x4E75: return _r(base=16)                                           # RTS
        if (op & 0xFFC0) == 0x4E80:
            return _r(base={'(An)': 16, 'd16': 18, 'd8x': 22, 'absw': 18, 'absl': 20, 'pc16': 18, 'pcx': 22}[kind(m, r)])
        if (op & 0xFFC0) == 0x4EC0:
            return _r(base={'(An)': 8, 'd16': 10, 'd8x': 14, 'absw': 10, 'absl': 12, 'pc16': 10, 'pcx': 14}[kind(m, r)])
    if hi == 5:
        if sz == 3:
            if m == 1: return _r(base=12, taken=10, not_taken=14)                     # DBcc
            if m == 0: return _r(base=4, taken=6, not_taken=4, irq_k=4, irq_k_taken=2)  # Scc Dn (verdadera/falsa)
            return _r(base=8 + ea(m, r))
        if m == 0: return _r(base=8 if lng else 4, irq_k=2 if lng else 4)            # ADDQ/SUBQ Dn
        if m == 1: return _r(base=8, irq_k=2)                                         # ADDQ/SUBQ An
        return _r(base=(12 if lng else 8) + ea(m, r, lng))
    if hi == 6:
        cond = (op >> 8) & 15
        if cond == 0: return _r(base=10)
        if cond == 1: return _r(base=18)
        return _r(base=10, taken=10, not_taken=12 if (op & 0xFF) == 0 else 8)
    if hi == 7: return _r(base=4)
    if hi in (8, 0xC) and opm in (3, 7):                                              # DIVU/DIVS, MULU/MULS
        e = ea(m, r); k = kind(m, r)
        src_c = 'R.d[%d]' % r if k == 'Dn' else str(w(pc + 2)) if k == 'imm' else '{src}'
        if hi == 0xC:
            if k == 'imm':                                                            # operando conocido: todo fijo
                v = w(pc + 2)
                n = popcount(v) if opm == 3 else popcount((v ^ (v << 1)) & 0xFFFF)
                return _r(base=38 + e + 2 * n, irq_k=2)
            if opm == 3:
                ex = '2*__builtin_popcount(%s & 0xFFFF)' % src_c
                fpy = lambda d, s: 2 * popcount(s & 0xFFFF)
            else:
                ex = MULS_C.format(S='(%s & 0xFFFF)' % src_c)
                fpy = lambda d, s: 2 * popcount(((s & 0xFFFF) ^ ((s & 0xFFFF) << 1)) & 0xFFFF)
            return _r(base=38 + e, extra_c=ex, extra_py=fpy, irq_k=2, src=k)
        fn = 'divu68k_cyc' if opm == 3 else 'divs68k_cyc'
        f = divu_cyc if opm == 3 else divs_cyc
        return _r(base=e, extra_c='%s(R.d[%d], %s)' % (fn, rx, src_c),
                  extra_py=lambda d, s, x=rx, f=f: f(d[x], s), src=k)
    if hi in (8, 0xC) and (op & 0x1F0) == 0x100: return _r(base=18 if op & 8 else 6, irq_k=2 if not op & 8 else 4)  # SBCD/ABCD
    if hi == 0xC and (op & 0x1F8) in (0x140, 0x148, 0x188): return _r(base=6, irq_k=2)  # EXG
    if hi in (8, 0xC):                                                                # OR/AND
        if opm < 3:
            x = 2 if lng and kind(m, r) in ('Dn', 'imm') else 0
            return _r(base=(6 if lng else 4) + ea(m, r, lng) + x, irq_k=2 if lng else 4)
        return _r(base=(12 if lng else 8) + ea(m, r, lng))
    if hi in (9, 0xD):                                                                # SUB/ADD
        if opm == 3: return _r(base=8 + ea(m, r), irq_k=2)
        if opm == 7:
            x = 2 if kind(m, r) in ('Dn', 'An', 'imm') else 0
            return _r(base=6 + ea(m, r, True) + x, irq_k=2)
        if (op & 0x130) == 0x100:                                                     # ADDX/SUBX
            if op & 8: return _r(base=30 if lng else 18)
            return _r(base=8 if lng else 4, irq_k=2 if lng else 4)
        if opm < 3:
            x = 2 if lng and kind(m, r) in ('Dn', 'An', 'imm') else 0
            return _r(base=(6 if lng else 4) + ea(m, r, lng) + x, irq_k=2 if lng else 4)
        return _r(base=(12 if lng else 8) + ea(m, r, lng))
    if hi == 0xB:
        if opm < 3: return _r(base=(6 if lng else 4) + ea(m, r, lng), irq_k=2 if lng else 4)
        if opm in (3, 7): return _r(base=6 + ea(m, r, opm == 7), irq_k=2)
        if m == 1: return _r(base=20 if lng else 12)                                  # CMPM
        if m == 0: return _r(base=8 if lng else 4, irq_k=2 if lng else 4)            # EOR Dn,Dn
        return _r(base=(12 if lng else 8) + ea(m, r, lng))
    if hi == 0xE:
        if sz == 3: return _r(base=8 + ea(m, r))                                      # shift memoria (1 bit)
        b = 8 if lng else 6
        if op & 0x20:
            return _r(base=b, extra_c='2*(R.d[%d] & 63)' % rx, extra_py=lambda d, s, x=rx: 2 * (d[x] & 63), irq_k=2)
        return _r(base=b + 2 * (rx or 8), irq_k=2)
    return _r(base=34)                                                                # line A/F / ilegal (excepcion)

def total(c, d, src=0, taken=None):
    """ciclos de una ejecucion concreta (para el validador). taken: True/False/None (DBcc: None=cond verdadera)"""
    if taken is not None and 'taken' in c: n = c['taken'] if taken else c['not_taken']
    else: n = c['base']
    if 'extra_py' in c: n += c['extra_py'](d, src)
    return n

# ---- capa de muestreo EFECTIVO de IRQ (irq_eff.py, del microcodigo de MAME). IRQ_EFF=0 la desactiva ----
import os, json
_EFF = None
def cycles(w, pc):
    global _EFF
    c = _cycles_raw(w, pc)
    if os.getenv('IRQ_EFF', '1') == '0': return c
    if _EFF is None:
        f = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'irq_eff.json')
        _EFF = json.load(open(f)) if os.path.exists(f) else {}
    e = _EFF.get('%04X' % w(pc))
    if not e: return c
    tk, D = e
    if 'extra_c' in c:                      # bucle con conteo en ejecucion: irq = total - D (D constante) o sin cambio
        if D is not None and 'src' not in c: c['irq_k'] = c['base'] - D; c['irq_dyn'] = True
        return c
    v = tk.get(str(c['base']))
    if v is not None: c['irq_k'] = v
    for key in ('taken', 'not_taken'):
        if key in c and tk.get(str(c[key])) is not None: c['irq_k_' + key] = tk[str(c[key])]
    return c
