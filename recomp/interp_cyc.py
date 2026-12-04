# Tabla de ciclos por PC para el interprete de respaldo (runtime/interp.inc), del MISMO modelo que usa gen68k
# (ciclos68k.cycles, con la capa irq_eff), asi el codigo interpretado cuenta los ciclos igual que el traducido.
# uso: python -I interp_cyc.py ../1944_dec.bin runtime/interp_cyc.bin
# Registro de 8 bytes por PC par en [0, CODE_END): base, irq_k, taken, not_taken, irq_k_taken, irq_k_not_taken,
# flags (bit0 valido, bit1 irq_dyn, bits2-4 tipo de extra), 0.   0xFF = no existe.
import sys, os, struct
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'ciclos'))
import ciclos68k

CODE_END = 0x60000   # igual que estatico.py: el programa vive en los primeros ~380 KB
rom = open(sys.argv[1], 'rb').read()
w = lambda a: struct.unpack_from('>H', rom, a)[0]

def xkind(e):
    if e is None: return 0
    if '>= 16' in e: return 1          # btst/bchg/bclr/bset Dn,Dn
    if '& 63' in e: return 2           # shift por registro
    if 'divu68k' in e: return 5
    if 'divs68k' in e: return 6
    if '^' in e: return 4              # muls
    if 'popcount' in e: return 3       # mulu
    raise ValueError(e)

out = bytearray(CODE_END // 2 * 8); ok = 0
for pc in range(0, CODE_END, 2):
    try: c = ciclos68k.cycles(w, pc)
    except Exception: continue
    g = lambda k: c[k] if k in c else 0xFF
    vals = [c['base'], c['irq_k'], g('taken'), g('not_taken'), g('irq_k_taken'), g('irq_k_not_taken')]
    assert all(0 <= v <= 0xFF for v in vals), (hex(pc), c)
    fl = 1 | (2 if c.get('irq_dyn') else 0) | xkind(c.get('extra_c')) << 2
    out[pc // 2 * 8: pc // 2 * 8 + 8] = bytes(vals + [fl, 0]); ok += 1
open(sys.argv[2], 'wb').write(out)
print('PCs', ok, 'bytes', len(out))
