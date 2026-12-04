# Genera C para todas las funciones conocidas; reporta instrucciones no soportadas y clasifica hojas.
# uso: python batch.py ../1944_dec.bin ../cobertura/cobertura_1944.json todas.c
import sys, os, json, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen68k import Gen, Unsupported
rom = open(sys.argv[1], 'rb').read(); cov = json.load(open(sys.argv[2]))
fns = [int(x, 16) for x in cov['funciones']] + [0x6D0, 0x652, 0x1FE60]   # reset, IRQ y destino indirecto visto en rt_verify cuadro 2909 e IRQ de vblank (no se "llaman")
fns += sorted({int(t, 16) for v in cov['indirectos'].values() for t in v} - set(fns))   # destinos de jsr/jmp indirectos
# destinos de tablas de punteros en ROM que la cobertura vio ejecutarse (saltos indirectos no registrados como tales)
sem = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'semillas_tablas.txt')
if os.path.exists(sem): fns += sorted({int(t, 16) for t in open(sem).read().split()} - set(fns))
# funciones halladas por analisis estatico (estatico.py), nunca vistas correr: traducidas pero SIN verificar contra MAME
est = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'semillas_estaticas.txt')
if os.path.exists(est): fns += sorted({int(t, 16) for t in open(est).read().split()} - set(fns))
g = Gen(rom); pcsets = {}; ok, bad, why, calls, ind = {}, {}, collections.Counter(), {}, set()
work = list(fns); seen = set(fns)
while work:
    f = work.pop()
    try:
        out, _, pcs = g.function(f); ok[f] = out; pcsets[f] = sorted(pcs); calls[f] = set(g.calls)
        if any('rt_call' in l for l in out): ind.add(f)
        for c in g.calls - seen: seen.add(c); work.append(c)
    except (Unsupported, KeyError, IndexError) as e:
        bad[f] = str(e); why[str(e).split(' ')[0]] += 1
# solo emitir funciones cuyos llamados (transitivos) tambien se generaron
good = set(ok); changed = True
while changed:
    changed = False
    for f in list(good):
        if not calls[f] <= good: good.discard(f); changed = True
leaves = sorted(f for f in good if not calls[f] and f not in ind)
print('funciones', len(seen), 'generadas', len(ok), 'con dependencias completas', len(good), 'hojas', len(leaves), 'con salto indirecto', len(ind & good))
print('no soportadas:', why.most_common())
protos = set(good) | set().union(*(calls[f] for f in good))
body = []
for f in sorted(good): body += ok[f] + ['']
lines = ['#include "m68k_rt.h"'] + ['void f_%06X(void);' % p for p in sorted(protos)] + [''] + body
srt = sorted(good)
lines += ['typedef struct { uint32_t a; void (*f)(void); } FnEnt;', 'const FnEnt fn_table[] = {']
lines += ['    {0x%06X, f_%06X},' % (f, f) for f in srt] + ['    {0, 0}};']
lines += ['const uint32_t fn_pcs[][2] = {'] + ['    {0x%06X, 0x%06X},' % (f, p) for f in srt for p in pcsets[f]] + ['    {0, 0}};']
open(sys.argv[3], 'w').write('\n'.join(lines) + '\n')
json.dump({'hojas': ['%06X' % f for f in leaves], 'buenas': ['%06X' % f for f in sorted(good)],
           'fallidas': {'%06X' % k: v for k, v in bad.items()}}, open('batch.json', 'w'), indent=0)
