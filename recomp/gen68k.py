# Recompilador estatico 68000 -> C (decodificador propio; capstone no se usa para semantica).
# Opcodes y operandos inmediatos se leen de 1944_dec.bin (espacio de opcodes descifrado);
# las lecturas de datos van por rd*() en tiempo de ejecucion (ROM cruda).
# uso: python gen68k.py ../1944_dec.bin out.c 6CA2 61B2 ...
import sys, struct, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "ciclos"))
import ciclos68k   # modelo de ciclos exacto de MAME 0.289 (recomp/ciclos/LEEME.md)

class Unsupported(Exception): pass

class Gen:
    def __init__(s, rom): s.rom = rom; s.cyd = {}
    def w(s, a): return struct.unpack_from('>H', s.rom, a)[0]

    # ---------- direccionamiento ----------
    def ea(s, mode, reg, size, tag):
        """devuelve (setup[], leer, escribir(v)->str, direccion|None). Avanza s.p por extensiones."""
        S = []
        if mode == 0:
            return S, '(R.d[%d] & %s)' % (reg, hex(mskv(size))), lambda v: 'setd(%d, %s, %d);' % (reg, v, size), None
        if mode == 1:
            return S, '(R.a[%d] & %s)' % (reg, hex(mskv(size))), lambda v: 'R.a[%d] = %s;' % (reg, v), None
        if mode == 2: addr = 'R.a[%d]' % reg
        elif mode == 3:
            inc = 2 if (reg == 7 and size == 1) else size
            S.append('uint32_t %s = R.a[%d]; R.a[%d] += %d;' % (tag, reg, reg, inc)); addr = tag
        elif mode == 4:
            inc = 2 if (reg == 7 and size == 1) else size
            S.append('R.a[%d] -= %d; uint32_t %s = R.a[%d];' % (reg, inc, tag, reg)); addr = tag
        elif mode == 5:
            d = sgn16(s.w(s.p)); s.p += 2; addr = '(R.a[%d] + %d)' % (reg, d)
        elif mode == 6:
            addr = '(R.a[%d] + %s)' % (reg, s.brief())
        elif mode == 7 and reg == 0:
            addr = hex(sgn16(s.w(s.p)) & 0xFFFFFFFF); s.p += 2
        elif mode == 7 and reg == 1:
            addr = hex(s.w(s.p) << 16 | s.w(s.p + 2)); s.p += 4
        elif mode == 7 and reg == 2:
            addr = hex((s.p + sgn16(s.w(s.p))) & 0xFFFFFFFF); s.p += 2
        elif mode == 7 and reg == 3:
            base = s.p; addr = '(%s + %s)' % (hex(base), s.brief())
        elif mode == 7 and reg == 4:
            if size == 4: v = s.w(s.p) << 16 | s.w(s.p + 2); s.p += 4
            else: v = s.w(s.p) & mskv(size); s.p += 2
            return S, hex(v) + 'u', None, None
        else: raise Unsupported('ea %d/%d' % (mode, reg))
        if mode not in (3, 4):
            S.append('uint32_t %s = %s;' % (tag, addr)); addr = tag
        rdf = 'rdpc' if mode == 7 and reg in (2, 3) else 'rdz'   # PC-relativo: espacio de programa (ROM descifrada)
        return S, '%s(%s, %d)' % (rdf, addr, size), (lambda v, a=addr: 'wrz(%s, %s, %d);' % (a, v, size)), addr

    def brief(s):
        e = s.w(s.p); s.p += 2
        if e & 0x100: raise Unsupported('ext completo (68020)')
        r = (e >> 12) & 7; x = ('R.a[%d]' if e & 0x8000 else 'R.d[%d]') % r
        if not (e & 0x800): x = 'sx16(%s)' % x
        return '%s + %d' % (x, sgn8(e & 0xFF))

    def addr_only(s, mode, reg):
        S, _, _, a = s.ea(mode, reg, 4, 'ea')
        if a is None: raise Unsupported('ea sin direccion')
        return S, a

    # ---------- una instruccion ----------
    def ins(s, pc):
        """-> (lineas C, siguiente pc, [destinos de salto], termina)"""
        s.p = pc + 2; op = s.w(pc); L = []; tg = []; end = False
        cy = ciclos68k.cycles(s.w, pc); s.cyd[pc] = cy
        def dcy(key):               # ciclos extra de un camino (taken/not_taken) respecto a 'base'
            n = cy.get(key, cy['base']) - cy['base']; t = 'CYC(%d); ' % n if n else ''
            k = cy.get('irq_k_' + key)
            return t + ('RTK(%d); ' % k if k is not None and k != cy['irq_k'] else '')
        hi = op >> 12; m = (op >> 3) & 7; r = op & 7; sz2 = [1, 2, 4, None][(op >> 6) & 3]
        def rmw(size, fn):          # leer-modificar-escribir sobre ea(m,r)
            S, rd_, wr_, _ = s.ea(m, r, size, 'ea'); L.extend(S)
            L.append('{ uint32_t v = %s; %s }' % (rd_, wr_(fn('v'))))
        if op == 0x4E75: L.append('RTS();'); end = True
        elif op == 0x4E71: pass
        elif op == 0x4E72: L.append('rt_stop(0x%04X);' % s.w(s.p)); s.p += 2
        elif op == 0x4E73: L.append('RTE();'); end = True
        elif hi == 0 and (op & 0xFF) in (0x3C, 0x7C) and (op >> 9) & 7 in (0, 1, 5):
            k = (op >> 9) & 7; v = s.w(s.p); s.p += 2; o = {0: '|', 1: '&', 5: '^'}[k]
            if op & 0x40: L.append('set_sr(get_sr() %s 0x%04X);' % (o, v))
            else: L.append('set_ccr((get_sr() & 0xFF) %s 0x%02X);' % (o, v & 0xFF))
        elif hi == 0 and (op & 0x0100) and m == 1: raise Unsupported('movep')
        elif hi == 0 and ((op & 0x0100) or (op >> 8) & 0xF == 8):   # operaciones de bit
            if op & 0x0100: bit = 'R.d[%d]' % ((op >> 9) & 7)
            else: bit = str(s.w(s.p) & 0xFF); s.p += 2
            if 'extra_c' in cy: L.append('CYC(%s);' % cy['extra_c'] + (' RTK(rt_k + (%s));' % cy['extra_c'] if cy.get('irq_dyn') else ''))
            k = (op >> 6) & 3; size = 4 if m == 0 else 1
            S, rd_, wr_, _ = s.ea(m, r, size, 'ea'); L.extend(S)
            L.append('{ uint32_t b = 1u << ((%s) & %d), v = %s; R.z = (v & b) == 0;' % (bit, 31 if m == 0 else 7, rd_))
            if k: L.append('  %s' % wr_(['', 'v ^ b', 'v & ~b', 'v | b'][k]))
            L.append('}')
        elif hi == 0:                                   # ori/andi/subi/addi/eori/cmpi #imm
            k = (op >> 9) & 7; size = sz2
            if size is None or k in (4, 7): raise Unsupported('grupo0 %04X' % op)
            if size == 4: v = s.w(s.p) << 16 | s.w(s.p + 2); s.p += 4
            else: v = s.w(s.p) & mskv(size); s.p += 2
            im = hex(v) + 'u'
            if k == 6:
                S, rd_, _, _ = s.ea(m, r, size, 'ea'); L.extend(S); L.append('f_cmp(%s, %s, %d);' % (im, rd_, size))
            elif k in (0, 1, 5):
                o = {0: '|', 1: '&', 5: '^'}[k]
                S, rd_, wr_, _ = s.ea(m, r, size, 'ea'); L.extend(S)
                L.append('{ uint32_t v = %s %s %s; %s f_logic(v, %d); }' % (rd_, o, im, wr_('v'), size))
            else:
                fn = 'f_sub' if k == 2 else 'f_add'
                rmw(size, lambda x: '%s(%s, %s, %d)' % (fn, im, x, size))
        elif hi in (1, 2, 3):                           # move / movea
            size = {1: 1, 3: 2, 2: 4}[hi]; dm = (op >> 6) & 7; dr = (op >> 9) & 7
            S, rd_, _, _ = s.ea(m, r, size, 'es'); L.extend(S)
            if dm == 1:
                v = 'sx16(%s)' % rd_ if size == 2 else rd_
                L.append('R.a[%d] = %s;' % (dr, v))
            else:
                L.append('{ uint32_t v = %s;' % rd_)
                S2, _, wr2, _ = s.ea(dm, dr, size, 'ed'); L.extend('  ' + x for x in S2)
                L.append('  %s f_logic(v, %d); }' % (wr2('v'), size))
        elif hi == 4:
            s.grp4(op, pc, L, tg); end = s._end
        elif hi == 5:
            c = (op >> 8) & 0xF
            if (op & 0xC0) == 0xC0 and m == 1:          # DBcc
                t = pc + 2 + sgn16(s.w(s.p)); s.p += 2; tg.append(t)
                L.append('if (!cc(%d)) { uint16_t w = (R.d[%d] - 1) & 0xFFFF; setd(%d, w, 2); if (w != 0xFFFF) { %sgoto L_%06X; } %s}' % (c, r, r, dcy('taken'), t, dcy('not_taken')))
            elif (op & 0xC0) == 0xC0:                   # Scc
                S, _, wr_, _ = s.ea(m, r, 1, 'ea'); L.extend(S)
                if 'taken' in cy:
                    L.append('{ uint32_t t_ = cc(%d); if (t_) { %sRTK(%d); } else { %s} %s }' % (c, dcy('taken'), cy.get('irq_k_taken', cy['irq_k']), dcy('not_taken'), wr_('t_ ? 0xFF : 0')))
                else: L.append(wr_('cc(%d) ? 0xFF : 0' % c))
            else:
                q = (op >> 9) & 7 or 8; sub = op & 0x100
                if m == 1: L.append('R.a[%d] %s= %d;' % (r, '-' if sub else '+', q))
                else: rmw(sz2, lambda x: '%s(%d, %s, %d)' % ('f_sub' if sub else 'f_add', q, x, sz2))
        elif hi == 6:
            c = (op >> 8) & 0xF; d = sgn8(op & 0xFF)
            if d == 0: d = sgn16(s.w(s.p)); s.p += 2
            t = pc + 2 + d
            if c == 1:                                  # bsr
                L.append('PUSH32(0x%X); f_%06X(); CHECK_RET(0x%X, 0x%X);' % (s.p, t, s.p, pc)); s.calls.add(t)
            elif c == 0:
                tg.append(t); L.append('goto L_%06X;' % t); end = True
            else:
                tg.append(t); L.append('if (cc(%d)) { %sgoto L_%06X; } %s' % (c, dcy('taken'), t, dcy('not_taken')))
        elif hi == 7:
            v = sgn8(op & 0xFF) & 0xFFFFFFFF; L.append('R.d[%d] = 0x%X; f_logic(0x%X, 4);' % ((op >> 9) & 7, v, v))
        elif hi in (8, 0xC) and (op & 0x1F0) == 0x100:
            fn = 'f_abcd' if hi == 0xC else 'f_sbcd'; x = (op >> 9) & 7
            if not (op & 8): L.append('setd(%d, %s(R.d[%d], R.d[%d]), 1);' % (x, fn, r, x))
            else:
                L.append('{ R.a[%d] -= %d; uint32_t s_ = rd8(R.a[%d]); R.a[%d] -= %d; uint32_t a_ = R.a[%d];' % (r, 2 if r == 7 else 1, r, x, 2 if x == 7 else 1, x))
                L.append('  wr8(a_, %s(s_, rd8(a_))); }' % fn)
        elif hi in (8, 0xC) and (op & 0xC0) == 0xC0:    # mul/div
            dn = (op >> 9) & 7; sgn = op & 0x100
            S, rd_, _, _ = s.ea(m, r, 2, 'ea'); L.extend(S)
            L.append('{ uint16_t src_ = %s;' % rd_); rd_ = 'src_'
            if 'extra_c' in cy: L.append('CYC(%s);' % cy['extra_c'].replace('{src}', 'src_'))
            if hi == 0xC:
                if sgn: L.append('{ uint32_t v = (uint32_t)((int32_t)(int16_t)R.d[%d] * (int16_t)%s); R.d[%d] = v; f_logic(v, 4); }' % (dn, rd_, dn))
                else: L.append('{ uint32_t v = (R.d[%d] & 0xFFFF) * %s; R.d[%d] = v; f_logic(v, 4); }' % (dn, rd_, dn))
            elif sgn:
                L.append('{ int32_t sv = (int16_t)%s, dv = (int32_t)R.d[%d]; if (!sv) { rt_fatal("div0", 0x%X); return; }' % (rd_, dn, pc))
                L.append('  if (dv == (int32_t)0x80000000 && sv == -1) { R.n = R.v = R.c = 0; R.z = 1; R.d[%d] = 0; }' % dn)
                L.append('  else { int32_t q = dv / sv, rm = dv %% sv; if (q == (int16_t)q) { R.d[%d] = ((uint32_t)rm << 16) | (q & 0xFFFF); f_logic(q, 2); } else { R.v = 1; R.n = 1; R.c = 0; } } }' % dn)
            else:
                L.append('{ uint32_t sv = %s, dv = R.d[%d]; if (!sv) { rt_fatal("div0", 0x%X); return; }' % (rd_, dn, pc))
                L.append('  uint32_t q = dv / sv, rm = dv %% sv; if (q < 0x10000) { R.d[%d] = (rm << 16) | q; f_logic(q, 2); } else { R.v = 1; R.n = 1; R.c = 0; } }' % dn)
            L.append('}')
        elif hi == 0xC and (op & 0x130) == 0x100:       # exg
            x = (op >> 9) & 7; k = (op >> 3) & 0x1F
            a, b = {8: ('R.d[%d]' % x, 'R.d[%d]' % r), 9: ('R.a[%d]' % x, 'R.a[%d]' % r), 0x11: ('R.d[%d]' % x, 'R.a[%d]' % r)}[k]
            L.append('{ uint32_t t = %s; %s = %s; %s = t; }' % (a, a, b, b))
        elif hi in (8, 9, 0xB, 0xC, 0xD):
            s.arith(op, hi, pc, L)
        elif hi == 0xE:
            if (op & 0xC0) == 0xC0:
                k = (op >> 9) & 3; left = (op >> 8) & 1
                rmw(2, lambda x: 'f_shift(%d, %d, %s, 1, 2)' % (k, left, x))
            else:
                k = (op >> 3) & 3; left = (op >> 8) & 1; c = (op >> 9) & 7
                cnt = '(R.d[%d] & 63)' % c if op & 0x20 else str(c or 8)
                if 'extra_c' in cy: L.append('CYC(%s);' % cy['extra_c'] + (' RTK(rt_k + (%s));' % cy['extra_c'] if cy.get('irq_dyn') else ''))
                L.append('setd(%d, f_shift(%d, %d, R.d[%d], %s, %d), %d);' % (r, k, left, r, cnt, sz2, sz2))
        else:
            raise Unsupported('op %04X' % op)
        return L, s.p, tg, end

    def arith(s, op, hi, pc, L):
        dn = (op >> 9) & 7; m = (op >> 3) & 7; r = op & 7; opm = (op >> 6) & 7
        if hi in (9, 0xD, 0xB) and opm in (3, 7):       # suba/adda/cmpa
            size = 2 if opm == 3 else 4
            S, rd_, _, _ = s.ea(m, r, size, 'ea'); L.extend(S)
            v = 'sx16(%s)' % rd_ if size == 2 else rd_
            if hi == 0xB: L.append('f_cmp(%s, R.a[%d], 4);' % (v, dn))
            else: L.append('R.a[%d] %s= %s;' % (dn, '-' if hi == 9 else '+', v))
            return
        size = [1, 2, 4][opm & 3]; todst = opm & 4
        if hi in (9, 0xD) and todst and m in (0, 1):    # addx/subx
            fn = 'f_subx' if hi == 9 else 'f_addx'
            if m == 0: L.append('setd(%d, %s(R.d[%d], R.d[%d], %d), %d);' % (dn, fn, r, dn, size, size))
            else:
                inc = lambda q: 2 if (q == 7 and size == 1) else size
                L.append('{ R.a[%d] -= %d; uint32_t s_ = rdz(R.a[%d], %d); R.a[%d] -= %d; uint32_t a_ = R.a[%d];' % (r, inc(r), r, size, dn, inc(dn), dn))
                L.append('  wrz(a_, %s(s_, rdz(a_, %d), %d), %d); }' % (fn, size, size, size))
            return
        if hi == 0xB:
            if todst and m == 1: raise Unsupported('cmpm')
            if todst:                                   # eor Dn,<ea>
                S, rd_, wr_, _ = s.ea(m, r, size, 'ea'); L.extend(S)
                L.append('{ uint32_t v = %s ^ R.d[%d]; %s f_logic(v, %d); }' % (rd_, dn, wr_('v'), size))
            else:
                S, rd_, _, _ = s.ea(m, r, size, 'ea'); L.extend(S); L.append('f_cmp(%s, R.d[%d], %d);' % (rd_, dn, size))
            return
        S, rd_, wr_, _ = s.ea(m, r, size, 'ea'); L.extend(S)
        if hi in (8, 0xC):
            o = '|' if hi == 8 else '&'
            if todst: L.append('{ uint32_t v = %s %s R.d[%d]; %s f_logic(v, %d); }' % (rd_, o, dn, wr_('v'), size))
            else: L.append('{ uint32_t v = %s %s R.d[%d]; setd(%d, v, %d); f_logic(v, %d); }' % (rd_, o, dn, dn, size, size))
        else:
            fn = 'f_sub' if hi == 9 else 'f_add'
            if todst: L.append('{ uint32_t v = %s(R.d[%d], %s, %d); %s }' % (fn, dn, rd_, size, wr_('v')))
            else: L.append('setd(%d, %s(%s, R.d[%d], %d), %d);' % (dn, fn, rd_, dn, size, size))

    def grp4(s, op, pc, L, tg):
        s._end = False; m = (op >> 3) & 7; r = op & 7; sz = [1, 2, 4, None][(op >> 6) & 3]
        def rmw(size, f):
            S, rd_, wr_, _ = s.ea(m, r, size, 'ea'); L.extend(S); L.append('{ uint32_t v = %s; %s }' % (rd_, f('v', wr_)))
        if (op & 0xFFC0) in (0x4E80, 0x4EC0):           # jsr / jmp
            jsr = (op & 0xFFC0) == 0x4E80
            if m == 7 and r in (0, 1):
                if r == 0: t = sgn16(s.w(s.p)) & 0xFFFFFF; s.p += 2
                else: t = (s.w(s.p) << 16 | s.w(s.p + 2)) & 0xFFFFFF; s.p += 4
                if jsr: L.append('PUSH32(0x%X); f_%06X(); CHECK_RET(0x%X, 0x%X);' % (s.p, t, s.p, pc)); s.calls.add(t)
                else: L.append('f_%06X(); JMP_RET();' % t); s.calls.add(t); s._end = True
            else:
                S, a = s.addr_only(m, r); L.extend(S)
                if jsr: L.append('PUSH32(0x%X); rt_call(%s); CHECK_RET(0x%X, 0x%X);' % (s.p, a, s.p, pc))
                else: L.append('rt_call(%s); JMP_RET();' % a); s._end = True
        elif (op & 0xF1C0) == 0x41C0:                   # lea
            S, a = s.addr_only(m, r); L.extend(S); L.append('R.a[%d] = %s;' % ((op >> 9) & 7, a))
        elif (op & 0xFFC0) == 0x4840 and m == 0:        # swap
            L.append('R.d[%d] = (R.d[%d] << 16) | (R.d[%d] >> 16); f_logic(R.d[%d], 4);' % (r, r, r, r))
        elif (op & 0xFFC0) == 0x4840:                   # pea
            S, a = s.addr_only(m, r); L.extend(S); L.append('{ uint32_t t = %s; PUSH32(t); }' % a)
            if m == 7 and r in (0, 1, 2):               # pea de direccion fija: posible "retorno local" (truco de pila)
                s.local_ret.add(int(S[-1].split('=')[1].strip(' ;'), 16) & 0xFFFFFF)
        elif (op & 0xFFB8) == 0x4880:                   # ext
            if op & 0x40: L.append('R.d[%d] = sx16(R.d[%d]); f_logic(R.d[%d], 4);' % (r, r, r))
            else: L.append('setd(%d, sx8(R.d[%d]), 2); f_logic(R.d[%d], 2);' % (r, r, r))
        elif (op & 0xFB80) == 0x4880:                   # movem
            s.movem(op, L)
        elif op & 0xFFF8 == 0x4E50:                     # link
            d = sgn16(s.w(s.p)); s.p += 2
            L.append('PUSH32(R.a[%d]); R.a[%d] = R.a[7]; R.a[7] += %d;' % (r, r, d))
        elif op & 0xFFF8 == 0x4E58:                     # unlk
            L.append('R.a[7] = R.a[%d]; R.a[%d] = rd32(R.a[7]); R.a[7] += 4;' % (r, r))
        elif (op & 0xFFC0) == 0x40C0:
            S, _, wr_, _ = s.ea(m, r, 2, 'ea'); L.extend(S); L.append(wr_('get_sr()'))
        elif (op & 0xFFC0) in (0x44C0, 0x46C0):
            S, rd_, _, _ = s.ea(m, r, 2, 'ea'); L.extend(S)
            L.append(('set_ccr(%s);' if op & 0x200 == 0 else 'set_sr(%s);') % rd_)
        elif (op & 0xFF00) == 0x4200 and sz:            # clr
            S, _, wr_, _ = s.ea(m, r, sz, 'ea'); L.extend(S); L.append('%s R.n = R.v = R.c = 0; R.z = 1;' % wr_('0'))
        elif (op & 0xFF00) == 0x4400 and sz:            # neg
            rmw(sz, lambda v, wr_: wr_('f_sub(%s, 0, %d)' % (v, sz)))
        elif (op & 0xFF00) == 0x4000 and sz:            # negx
            rmw(sz, lambda v, wr_: wr_('f_subx(%s, 0, %d)' % (v, sz)))
        elif (op & 0xFF00) == 0x4600 and sz:            # not
            rmw(sz, lambda v, wr_: 'v = ~v; %s f_logic(v, %d);' % (wr_('v'), sz))
        elif (op & 0xFFC0) == 0x4AC0:                   # tas
            rmw(1, lambda v, wr_: 'f_logic(v, 1); %s' % wr_('v | 0x80'))
        elif (op & 0xFF00) == 0x4A00 and sz:            # tst
            S, rd_, _, _ = s.ea(m, r, sz, 'ea'); L.extend(S); L.append('f_logic(%s, %d);' % (rd_, sz))
        else:
            raise Unsupported('grp4 %04X' % op)

    def movem(s, op, L):
        tomem = not (op & 0x400); size = 4 if op & 0x40 else 2
        mask = s.w(s.p); s.p += 2; m = (op >> 3) & 7; r = op & 7
        regs = ['R.d[%d]' % i for i in range(8)] + ['R.a[%d]' % i for i in range(8)]
        if tomem and m == 4:
            L.append('{ uint32_t a_ = R.a[%d];' % r)
            for i in range(16):                          # bit0 = A7 ... bit15 = D0
                if mask >> i & 1: L.append('  a_ -= %d; wrz(a_, %s, %d);' % (size, regs[15 - i], size))
            L.append('  R.a[%d] = a_; }' % r); return
        if m in (3, 4) and tomem or m == 4: raise Unsupported('movem modo')
        if m == 3: L.append('{ uint32_t a_ = R.a[%d];' % r)
        else:
            S, a = s.addr_only(m, r); L.extend(S); L.append('{ uint32_t a_ = %s;' % a)
        for i in range(16):
            if mask >> i & 1:
                if tomem: L.append('  wrz(a_, %s, %d); a_ += %d;' % (regs[i], size, size))
                else: L.append('  %s = %s; a_ += %d;' % (regs[i], 'sx16(rd16(a_))' if size == 2 else 'rd32(a_)', size))
        L.append('  %s}' % ('R.a[%d] = a_; ' % r if m == 3 else ''))

    # ---------- funcion completa ----------
    def function(s, f):
        s.calls = set(); s.local_ret = set(); seen = {}; labels = set(); work = [f]
        while True:
          while work:
              pc = work.pop()
              while pc not in seen:
                  L, nxt, tg, end = s.ins(pc); seen[pc] = (L, nxt)
                  labels.update(tg); work.extend(tg)
                  if end: break
                  pc = nxt
          extra = [t for t in s.local_ret if t not in seen]
          if not extra: break
          work.extend(extra); labels.update(extra)
        labels |= s.local_ret
        # tras saltar (jmp/bra) a otra funcion: si su rts saco un retorno local empujado aqui con pea, seguir aqui
        jr = ' '.join('if (R.ret == 0x%X) goto L_%06X;' % (t, t) for t in sorted(s.local_ret)) + ' return;'
        out = ['void f_%06X(void) {' % f]
        if min(seen) != f: out.append('    goto L_%06X;' % f); labels.add(f)   # hay codigo antes de la entrada
        prev_next = None
        for pc in sorted(seen):
            L, nxt = seen[pc]
            if pc in labels or (prev_next is not None and prev_next != pc): out.append('L_%06X:' % pc)
            txt = ' '.join(L)
            txt = txt.replace('JMP_RET();', jr)
            if s.local_ret and 'RTS();' in txt:          # rts puede caer en un retorno local de esta funcion
                chk = ' '.join('if (rd32(R.a[7]) == 0x%X) { R.a[7] += 4; goto L_%06X; }' % (t, t) for t in sorted(s.local_ret))
                txt = txt.replace('RTS();', '{ %s RTS(); }' % chk)
            out.append('    /* %06X */ { HIT(0x%X, %d, %d); %s }' % (pc, pc, s.cyd[pc]['base'], s.cyd[pc]['irq_k'], txt))
            prev_next = nxt
        # caida al final sin rts/bra: continuar en la siguiente funcion
        last = max(seen); Ll, nl = seen[last]
        if not (Ll and (Ll[-1].startswith(('RTS', 'goto')) or Ll[-1].endswith(('return;', 'JMP_RET();')))):
            out.append('    { f_%06X(); %s }' % (nl, jr)); s.calls.add(nl)
        out.append('}')
        return out, labels, set(seen)

def mskv(s): return {1: 0xFF, 2: 0xFFFF, 4: 0xFFFFFFFF}[s]
def sgn8(v): return v - 0x100 if v & 0x80 else v
def sgn16(v): return v - 0x10000 if v & 0x8000 else v
# ---------- ciclos aproximados del 68000 (para disparar la IRQ de vblank en el punto correcto) ----------
_EA = {0: (0, 0), 1: (0, 0), 2: (4, 8), 3: (4, 8), 4: (6, 10), 5: (8, 12), 6: (10, 14)}
_EA7 = {0: (8, 12), 1: (12, 16), 2: (8, 12), 3: (10, 14), 4: (4, 8)}
def _ea(m, r, lng): return (_EA7.get(r, (0, 0)) if m == 7 else _EA[m])[1 if lng else 0]
def cycles(w, pc):
    """shortcut: tabla aproximada (no distingue rama tomada/no tomada ni conteos dinamicos); refinar si la prueba maestra se desfasa"""
    op = w(pc); hi = op >> 12; m = (op >> 3) & 7; r = op & 7; sz = (op >> 6) & 3; lng = sz == 2
    if hi in (1, 2, 3):
        dm, dr = (op >> 6) & 7, (op >> 9) & 7; L = hi == 2
        dst = 0 if dm in (0, 1) else (_ea(dm, dr, L) if dm != 4 else (4 if not L else 8))
        return 4 + _ea(m, r, L) + dst
    if hi == 7: return 4
    if hi == 6: return 18 if (op >> 8) & 15 == 1 else 10
    if op == 0x4E75: return 16
    if op == 0x4E73: return 20
    if op in (0x4E71, 0x4E72): return 4
    if (op & 0xFFC0) == 0x4E80: return {2: 16, 5: 18, 6: 22}.get(m, 20)
    if (op & 0xFFC0) == 0x4EC0: return {2: 8, 5: 10, 6: 14}.get(m, 12)
    if (op & 0xF1C0) == 0x41C0: return 4 + _ea(m, r, False) // 2 * 2
    if (op & 0xFB80) == 0x4880 and m >= 2:
        n = bin(w(pc + 2)).count('1'); per = 8 if op & 0x40 else 4
        return (12 if op & 0x400 else 8) + per * n + _ea(m, r, False)
    if hi == 4: return (4 if m == 0 else 8 + _ea(m, r, lng)) + (2 if lng else 0)
    if hi == 5:
        if (op & 0xC0) == 0xC0: return 10 if m == 1 else (4 if m == 0 else 8 + _ea(m, r, False))
        return (8 if lng or m == 1 else 4) if m in (0, 1) else 8 + _ea(m, r, lng) + (4 if lng else 0)
    if hi == 0:
        if (op & 0x0100) or (op >> 8) & 15 == 8:
            return (10 if m == 0 else 8 + _ea(m, r, False)) + (0 if (op >> 6) & 3 == 0 else 2)
        return (16 if lng else 8) if m == 0 else (20 if lng else 12) + _ea(m, r, lng)
    if hi in (8, 0xC) and (op & 0xC0) == 0xC0: return (70 if hi == 0xC else 140) + _ea(m, r, False)
    if hi == 0xE:
        if (op & 0xC0) == 0xC0: return 8 + _ea(m, r, False)
        c = (op >> 9) & 7 or 8
        return (8 if lng else 6) + 2 * (c if not op & 0x20 else 4)
    if hi in (8, 9, 0xB, 0xC, 0xD):
        if ((op >> 6) & 7) in (3, 7): return 8 + _ea(m, r, (op >> 6) & 7 == 7)
        todst = op & 0x100
        if todst and hi != 0xB: return (12 if lng else 8) + _ea(m, r, lng)
        return (6 if lng else 4) + _ea(m, r, lng) + (2 if lng and m in (0, 1, 7) else 0)
    return 8

if __name__ == '__main__':
    rom = open(sys.argv[1], 'rb').read(); g = Gen(rom); fns = [int(x, 16) for x in sys.argv[3:]]
    body, protos, allpcs = [], set(), []
    for f in fns:
        out, _, pcs = g.function(f); body += out + ['']; protos |= g.calls | {f}
        allpcs += [(f, p) for p in sorted(pcs)]
    hdr = ['#include "m68k_rt.h"'] + ['void f_%06X(void);' % p for p in sorted(protos)] + ['']
    tbl = ['const struct { uint32_t a; void (*f)(void); } fn_table[] = {'] + \
          ['    {0x%06X, f_%06X},' % (f, f) for f in fns] + ['    {0, 0}};'] +           ['const uint32_t fn_pcs[][2] = {'] + ['    {0x%06X, 0x%06X},' % fp for fp in allpcs] + ['    {0, 0}};']
    open(sys.argv[2], 'w').write('\n'.join(hdr + body + tbl) + '\n')
    print('ok', len(fns), 'funciones')
