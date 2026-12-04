# Genera 1944_gfx.bin: la region "gfx" de CPS2 (0x1400000 bytes) tal como la tiene MAME
# despues de ROM_LOAD64_WORD (nff.13m..20m) + cps2_gfx_decode (unshuffle por banco de 0x200000).
# video_init() decodifica los pixeles (4bpp planar, planos {24,16,8,0}) al cargar.
# uso: python -I mkgfx.py <1944.zip> <salida.bin>
import sys, zipfile, hashlib, numpy as np

zf = zipfile.ZipFile(sys.argv[1])
reg = np.zeros(0x1400000, np.uint8)
for base, names in ((0, ('13m', '15m', '17m', '19m')), (0x1000000, ('14m', '16m', '18m', '20m'))):
    for slot, n in enumerate(names):          # ROM_LOAD64_WORD: palabra de cada chip cada 8 bytes
        w = np.frombuffer(zf.read(f'nff.{n}'), np.uint8).reshape(-1, 2)
        reg[base:base + len(w) * 8].reshape(-1, 8)[:, slot * 2:slot * 2 + 2] = w

def perm(n):  # permutacion equivalente a cps2_state::unshuffle(buf, n) sobre uint64
    idx = np.arange(n)
    def u(a):
        L = len(a)
        if L == 2: return
        L //= 2; u(a[:L]); u(a[L:]); h = L // 2
        t = a[h:h + h].copy(); a[h:h + h] = a[L:L + h]; a[L:L + h] = t
    u(idx); return idx

p = perm(0x200000 // 8)
q = reg.view(np.uint64)
for b in range(0, len(q), len(p)): q[b:b + len(p)] = q[b:b + len(p)][p]
reg.tofile(sys.argv[2])
print(sys.argv[2], len(reg), hashlib.sha1(reg.tobytes()).hexdigest())
