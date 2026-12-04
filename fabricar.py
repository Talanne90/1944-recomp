# Fabrica el port nativo de 1944 a partir de TU set de MAME (rom/1944.zip). No se reparte ningun dato del juego:
# todo lo que viene del juego (programa descifrado, graficos, codigo traducido) se genera aqui, en tu maquina.
# uso: python fabricar.py [ruta/a/1944.zip]      -> juego/1944.exe
# Necesita: Python 3 + numpy, g++ (MinGW-w64) en el PATH, SDL2 para MinGW (ver README).
import sys, os, zipfile, subprocess, shutil, hashlib

AQUI = os.path.dirname(os.path.abspath(__file__))
REC = os.path.join(AQUI, 'recomp'); RT = os.path.join(REC, 'runtime')
OBRA = os.path.join(AQUI, 'obra'); JUEGO = os.path.join(AQUI, 'juego')
SDL = os.path.join(AQUI, 'third_party', 'SDL2-2.30.12', 'x86_64-w64-mingw32')

# MAME "1944" (Europe 000620). Solo esta revision: el codigo se tradujo y verifico contra ella.
CRC = {'1944.key': 0x5f22140e, 'nffe.03': 0x7544b926, 'nffe.04': 0xdba1c66e, 'nffe.05': 0xd78d31d3,
       'nff.13m': 0xc9fca741, 'nff.14m': 0x3fe3a54b, 'nff.15m': 0xf809d898, 'nff.16m': 0x565cd231,
       'nff.17m': 0x15ba4507, 'nff.18m': 0x63ca5988, 'nff.19m': 0x3dd41b8c, 'nff.20m': 0x21eb8f3b}
# Huellas de lo que debe salir (iguales a la version verificada contra MAME)
SHA1 = {'rom_dec.bin': '5f404ea937fc', 'rom_raw.bin': 'a6c645864ea7', '1944_gfx.bin': '8b7d2833806d'}

def paso(t): print('\n== ' + t, flush=True)
def falla(t): sys.exit('ERROR: ' + t)
def run(cmd, **kw):
    print('  $ ' + ' '.join(cmd)[:160], flush=True)
    if subprocess.run(cmd, **kw).returncode: falla('fallo: ' + cmd[0])
def sha(p): return hashlib.sha1(open(p, 'rb').read()).hexdigest()[:12]
def swap(b): a = bytearray(b); a[0::2], a[1::2] = b[1::2], b[0::2]; return bytes(a)

def main():
    zp = sys.argv[1] if len(sys.argv) > 1 else os.path.join(AQUI, 'rom', '1944.zip')
    if not os.path.exists(zp): falla('no encuentro %s: copia ahi tu 1944.zip de MAME' % zp)
    for exe in ('g++', 'gcc'):
        if not shutil.which(exe): falla('%s no esta en el PATH (instala MinGW-w64, ver README)' % exe)
    if not os.path.isdir(SDL): falla('falta SDL2 para MinGW en %s (ver README)' % SDL)
    os.makedirs(OBRA, exist_ok=True); os.makedirs(JUEGO, exist_ok=True)

    paso('1/6 revisar el set (CRC-32 de cada archivo)')
    z = zipfile.ZipFile(zp); porcrc = {i.CRC: i for i in z.infolist()}
    for n, c in CRC.items():
        if c not in porcrc: falla('al set le falta %s (CRC %08x); se necesita el set "1944" Europe 000620' % (n, c))
        open(os.path.join(OBRA, n), 'wb').write(z.read(porcrc[c]))
    print('  set correcto')

    paso('2/6 descifrar el programa (con la llave de TU set)')
    dec = os.path.join(OBRA, 'cps2dec.exe')
    if not os.path.exists(dec): run(['g++', '-O2', '-static', '-o', dec, os.path.join(AQUI, 'tools', 'cps2dec.cpp')])
    run([dec, os.path.join(OBRA, '1944.key'), os.path.join(OBRA, 'dec_le.bin')] + [os.path.join(OBRA, 'nffe.0%d' % i) for i in (3, 4, 5)])
    open(os.path.join(OBRA, 'rom_dec.bin'), 'wb').write(swap(open(os.path.join(OBRA, 'dec_le.bin'), 'rb').read()))
    open(os.path.join(OBRA, 'rom_raw.bin'), 'wb').write(swap(b''.join(open(os.path.join(OBRA, 'nffe.0%d' % i), 'rb').read() for i in (3, 4, 5))))

    paso('3/6 graficos')
    run([sys.executable, '-I', os.path.join(AQUI, 'tools', 'mkgfx.py'), zp, os.path.join(OBRA, '1944_gfx.bin')])
    for n, h in SHA1.items():
        if sha(os.path.join(OBRA, n)) != h: falla('%s no coincide con la version verificada' % n)
    print('  programa y graficos identicos a la version verificada')

    paso('4/6 traducir el 68000 a C (gen68k) y tabla de ciclos del interprete')
    run([sys.executable, '-I', os.path.join(REC, 'batch.py'), os.path.join(OBRA, 'rom_dec.bin'), os.path.join(REC, 'cobertura_1944.json'),
         os.path.join(OBRA, 'todas.c')], cwd=OBRA)
    run([sys.executable, '-I', os.path.join(REC, 'interp_cyc.py'), os.path.join(OBRA, 'rom_dec.bin'), os.path.join(OBRA, 'interp_cyc.bin')])

    paso('5/6 compilar el codigo traducido (unos 15 minutos, una sola vez)')
    obj = os.path.join(OBRA, 'todas_rt.o')
    run(['gcc', '-O1', '-w', '-DRT_RUNTIME', '-I', REC, '-c', os.path.join(OBRA, 'todas.c'), '-o', obj])

    paso('6/6 enlazar el juego')
    vorbis = os.path.join(OBRA, 'stb_vorbis.o')
    run(['gcc', '-O2', '-w', '-c', os.path.join(RT, 'third_party', 'stb_vorbis.c'), '-o', vorbis])
    run(['g++', '-std=c++17', '-O2', '-w', '-DRT_RUNTIME', '-DPLAY', '-I' + os.path.join(SDL, 'include', 'SDL2'),
         os.path.join(RT, 'rt_core.cpp'), os.path.join(RT, 'frontend.cpp'), os.path.join(RT, 'eeprom.cpp'), os.path.join(RT, 'sound.cpp'),
         os.path.join(REC, 'video', 'video.cpp'), vorbis, obj, '-o', os.path.join(JUEGO, '1944.exe'),
         '-L' + os.path.join(SDL, 'lib'), '-lSDL2', '-static', '-lm', '-ldinput8', '-ldxguid', '-ldxerr8', '-luser32', '-lgdi32', '-lwinmm',
         '-limm32', '-lole32', '-loleaut32', '-lshell32', '-lsetupapi', '-lversion', '-luuid', '-lcfgmgr32'])
    for n in ('rom_dec.bin', 'rom_raw.bin', '1944_gfx.bin', 'interp_cyc.bin'): shutil.copy(os.path.join(OBRA, n), JUEGO)
    print('\nListo: %s\\1944.exe  (la carpeta "obra" se puede borrar)' % JUEGO)

if __name__ == '__main__': main()
