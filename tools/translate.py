#!/usr/bin/env python3
"""Translates the 6502 code of a game to C++: translate.py ROM PROFILE OUTPREFIX FILES

One function per entry point; each follows the hot path and jumps on with a tail call. The profile says which
code runs (mostool profile). Code that was never seen still works: the interpreter takes over there.
Only the code of the ROM you give is translated, so do not share the result: it contains the game.
"""
import sys, os, array
sys.path.insert(0, os.path.dirname(__file__))
from ops import O, rd as RDOP, st as STOP, rmw as RMWOP
r = open(sys.argv[1], 'rb').read()
n16 = r[4]
prg = r[16:16 + n16 * 16384]
if n16 == 1:
    prg = prg * 2
cv = open(sys.argv[2], 'rb').read()
WC = cv[-8192:]
h = array.array('I')
h.frombytes(cv[:-8192])
crc, n, mapper, wram = (h[0], h[1], h[2], h[3])
N = (n + 1) * 32768
prg0 = prg
prg = prg + WC
EX = h[4:4 + N]
JP = h[4 + N:4 + 2 * N]
HOT = int(os.environ.get('HOT', '40'))
COLD = int(os.environ.get('COLD', '8'))

def bank_of(l):
    return l >> 15

def win_of(l):
    return l >> 13 & 3

def pc_of(l):
    return 32768 + (l & 32767) if l >> 15 != n else 24576 + (l & 8191)


# which 8 KB bank is in window w2, seen from code that runs in bank b, window w? None = not known
def static_bank(b, w, w2):
    if mapper in (0, 3):
        return w2
    if b == n:
        return n - 4 + w2 if mapper == 2 and w2 >= 2 else n - 1 if mapper == 4 and w2 == 3 else None
    if w == w2:
        return b
    if mapper == 2:
        if w2 >= 2:
            return n - 4 + w2
        return b - w + w2 if w < 2 else None
    if mapper == 7:
        return b // 4 * 4 + w2
    if mapper == 1:
        return b - (w & 1) + (w2 & 1) if w >> 1 == w2 >> 1 else None
    if mapper == 4:
        return n - 1 if w2 == 3 else None

def fixed_win(w):
    return mapper in (0, 3) or (mapper == 2 and w >= 2) or (mapper == 4 and w == 3)


# place of address pc seen from the code at l. None = unknown or not ROM
def loc(l, pc):
    if wram and 24576 <= pc < 32768 and EX[n << 15 | pc & 8191] + JP[n << 15 | pc & 8191]:
        return n << 15 | pc & 8191
    if pc < 32768 or pc > 65535:
        return None
    b = static_bank(bank_of(l), win_of(l), pc >> 13 & 3)
    return None if b is None else b << 15 | pc & 32767

def byte(l, pc):
    if bank_of(l) == n and 24576 <= pc < 32768:
        return WC[pc & 8191]
    q = loc(l, pc)
    return None if q is None else prg[bank_of(q) * 8192 + (q & 8191)]
IX = {232, 200, 202, 136}
WL = IX | {134, 133, 132, 76, 234, 24, 56, 169, 162, 160, 201, 224, 192, 41, 9, 73, 165, 166, 164, 197, 228, 196, 37, 5, 69, 36, 181, 173, 174, 172, 205, 236, 204, 45, 13, 77, 44, 189, 185, 16, 48, 80, 112, 144, 176, 208, 240}


# a short wait loop from hd to end that only reads? Then the engine may jump over its rounds
def spinnable(l, hd, end):
    pc = hd
    rd_ = False
    ix = nest = False
    if end - hd > 24:
        return False
    while pc <= end:
        op = byte(l, pc)
        if op is None or op not in WL:
            return False
        if op in IX:
            ix = True
        if op & 31 == 16 and pc < end and (byte(l, pc + 1) >= 128):
            nest = True
        if op in (165, 166, 164, 173, 174, 172, 44, 36, 197, 205, 181, 189, 185, 76):
            rd_ = True
        pc += O[op]['l']
    return pc == end + O[byte(l, end)]['l'] and rd_ and (nest or not ix)

def bts(l, pc, n):
    return bytes((byte(l, pc + i) if byte(l, pc + i) is not None else 2 for i in range(n)))
from functools import lru_cache


# known random-number wait loops and countdowns at a loop head -> a C statement that does them at once
@lru_cache(None)
def stir(l):
    if byte(l, pc_of(l)) not in (32, 136, 202):
        return None
    pc = pc_of(l)
    b = bts(l, pc, 8)
    if b[0] in (136, 202) and b[1:3] == b'\xd0\xfd' and (pc & 65280 == pc + 3 & 65280):
        return 'COUNTDOWN(%s);' % ('y' if b[0] == 136 else 'x')
    if b[0] == 32:
        sub = b[1] | b[2] << 8
        if sub < 32768 or loc(l, sub) is None:
            return None
        w8 = bts(l, pc, 10)
        flag = None
        if b[3] == 76 and b[4] | b[5] << 8 == pc:
            flag = ''
        elif b[3] == 165 and pc & 65280 == pc + 9 & 65280:
            if w8[5:9] == b'0\xf9\xf0\xf7':
                flag = 'const int f_=s->ram[0x%x],b_=f_&0x80?3:f_?-99:5;if(b_>0)' % w8[4]
            elif w8[5:7] == b'\xf0\xf9':
                flag = 'const int f_=s->ram[0x%x],b_=f_?-99:3;if(b_>0)' % w8[4]
        if flag is not None:
            c = bts(l, sub, 34)
            z = c[1]
            if c[:18] == bytes([165, z, 41, 2, 133, 0, 165, z + 1, 41, 2, 69, 0, 24, 240, 1, 56, 102, z]) and (sub + 15 ^ sub + 16) & 65280 == 0:
                n = 0
                while c[16 + 2 * n] == 102 and c[17 + 2 * n] == z + n:
                    n += 1
                if c[16 + 2 * n] == 96 and 2 <= n <= 8 and (z > 1):
                    return '{%st=stirLfsr<%d,false>(s,0x%x,%d%s,t);}' % (flag, n, z, 36 + 5 * n, '+b_' if flag else '')
            if c[:32] == bytes([162, 0, 160, c[3], 165, (z2 := c[5]), 208, 2, 169, c[9], 41, 2, 133, 0, 165, z2 + 1 & 255, 41, 2, 69, 0, 24, 240, 1, 56, 118, z2, 232, 136, 208, 250, 96]) + c[31:32] and 2 <= c[3] <= 8 and ((sub + 6 ^ sub + 31) & 65280 == 0):
                n = c[3]
                return '{%st=stirLfsr<%d,true>(s,0x%x,%d%s,t);}' % (flag, n, z2, 2 + 2 + 3 + 3 + 2 + 3 + 3 + 2 + 3 + 2 + 3 + 13 * n - 1 + 15, '+b_' if flag else '')
        if b[3:8] == b'\xa50\xf0\xf9\xa9'[:4] + b[7:8] and bts(l, sub, 34) == bytes.fromhex('adf00618690f8df006adf10669118df1064df0061810013 86ef2066ef306adf00660'.replace(' ', '')):
            return 't=stirDk3(s,t);'
    return None
entries = {}
work = []


# remember an entry point that has to be translated
def need(l):
    if l is None:
        return None
    if l not in entries:
        entries[l] = None
        work.append(l)
    return l


# leave to address pc
def tail(l, pc, add):
    T = 't+%d' % add if add else 't'
    q = loc(l, pc)
    if q is not None and byte(l, pc) is not None and (O[byte(l, pc)]['k'] not in ('jam', 'brk')):
        need(q)
        return 'TAIL f_%x(s,0x%x,a,x,y,sp,nz,fc,fv,%s);' % (q, pc, T)
    if pc >= 24576:
        return 't=%s;GO(0x%x);' % (T, pc)
    return 'TAIL nes_interp(s,0x%x,a,x,y,sp,nz,fc,fv,%s);' % (pc, T)


# one function: straight code from entry l0, calls and returns are followed
def gen(l0):
    pc = pc_of(l0)
    hot = EX[l0] > 0
    budget = HOT if hot else COLD
    out = []
    pend = 0
    K = 0
    seg = [0]
    marks = []
    vis = set()
    own = set()
    ret = []
    cnt = 0
    l = l0
    E = out.append

    def flush():
        nonlocal pend
        if pend:
            E('t+=%d;' % pend)
            pend = 0

    def addK(c):
        seg[-1] += c

    def recheck(npc):
        k = len(seg)
        seg.append(0)
        E('if(UNLIKELY(t+K%d>=s->ev)) TAIL nes_interp(s,0x%x,a,x,y,sp,nz,fc,fv,t);' % (k, npc))
    while True:
        if l is None:
            E(tail(cur, pc, pend))
            break
        if l in vis or cnt >= budget or (l != l0 and stir(l)):
            E(tail(l, pc, pend))
            break
        op = byte(l, pc)
        o = O[op]
        md = o['md']
        k = o['k']
        L = o['l']
        b1 = byte(l, pc + 1) if L > 1 else 0
        b2 = byte(l, pc + 2) if L > 2 else 0
        cur = l
        if b1 is None or b2 is None or k in ('jam', 'brk') or (o['n'] in ('XAA', 'LAS', 'TAS', 'SHA', 'SHX', 'SHY')) or (pc + L > 65536):
            E('TAIL nes_interp(s,0x%x,a,x,y,sp,nz,fc,fv,t+%d);' % (pc, pend))
            break
        vis.add(l)
        cnt += 1
        own.update(((l & 8191) + i for i in range(L))) if bank_of(l) == n else None
        w = b1 | b2 << 8
        nx = pc + L
        c = o['c'] * 3
        addK(c)
        if k == 'br':
            tg = nx + (b1 ^ 128) - 128 & 65535
            cr = 6 if (tg ^ nx) & 65280 else 3
            addK(cr)
            pend += 6
            cond = o['cond']
            tl = loc(l, tg)
            fl = loc(l, nx)
            back = tg <= pc and spinnable(l, tg, pc)
            tk = False
            if not back and tl is not None and (fl is not None) and (EX[l] > 0) and (tl not in vis):
                tk = EX[fl] * 3 < EX[l]
            if tk:
                E('if(!(%s)){%s}' % (cond, tail(l, nx, pend)))
                pend += cr
                pc = tg
                l = tl
                continue
            if back:
                E('if(%s){t+=%d;SPIN(0x%x);%s}' % (cond, pend + cr, tg, tail(l, tg, 0)))
            else:
                E('if(%s){%s}' % (cond, tail(l, tg, pend + cr)))
            pc = nx
            l = fl
            continue
        if k == 'jmp':
            pend += 9
            tl = loc(l, w)
            if w <= pc and spinnable(l, w, pc):
                flush()
                E('SPIN(0x%x);%s' % (w, tail(l, w, 0)))
                break
            pc = w
            l = tl
            if l is None:
                E(tail(cur, pc, pend))
                break
            continue
        if k == 'jsr':
            pend += 18
            E('PUSH(0x%x);PUSH(0x%x);' % (pc + 2 >> 8, pc + 2 & 255))
            need(loc(l, nx))
            ret.append(nx)
            pc = w
            l = loc(l, w)
            if l is None:
                E(tail(cur, pc, pend))
                break
            continue
        if k == 'rts':
            pend += 18
            E('{u32 q=POP();q|=POP()<<8;q=(q+1)&0xFFFF;')
            if ret:
                e = ret.pop()
                E('if(UNLIKELY(q!=0x%x)){t+=%d;GO(q);}}' % (e, pend))
                pc = e
                l = loc(l, e)
                if l is None:
                    E(tail(cur, pc, pend))
                    break
                continue
            E('t+=%d;GO(q);}' % pend)
            break
        if k == 'rti':
            E('t+=%d;{u32 p=POP();SETP(p);}{u32 q=POP();q|=POP()<<8;GO(q);}' % (pend + 18))
            break
        if k == 'jmi':
            pend += 15
            w2 = w & 65280 | w + 1 & 255
            if w < 8192 and w2 < 8192:
                E('{u32 q=s->ram[0x%x]|(u32)s->ram[0x%x]<<8;t+=%d;GO(q);}' % (w & 2047, w2 & 2047, pend))
            else:
                E('t+=%d;{u32 q=RD(0x%x);q|=RD(0x%x)<<8;GO(q);}' % (pend, w, w2))
            break
        if k == 'imp':
            pend += c
            if op in (88, 120, 40):
                flush()
                E(o['b'])
                E(tail(l, nx, 0))
                break
            if o['b']:
                E(o['b'])
            pc = nx
            l = loc(l, nx)
            continue
        pend += c
        ea = None
        kind = None
        pre = ''

        def rom_at(base, span):
            q = loc(l, base)
            if q is None or (base & 8191) + span > 8192:
                return None
            return bank_of(q) * 8192 + (base & 8191)
        if md == 'imm':
            kind = 'const'
            ex = '0x%x' % b1
        elif md == 'zp':
            kind = 'mem'
            ex = 's->ram[0x%x]' % b1
        elif md in ('zpx', 'zpy'):
            kind = 'mem'
            ex = 's->ram[(0x%x +%s)&0xFF]' % (b1, md[2])
        elif md == 'abs':
            if w < 8192:
                kind = 'mem'
                ex = 's->ram[0x%x]' % (w & 2047)
            elif 24576 <= w < 32768 and wram:
                kind = 'mem'
                ex = 's->opt[0x%x]' % (w & 8191)
            elif w >= 32768 and rom_at(w, 1) is not None:
                kind = 'rom'
                ex = '0x%x' % prg[rom_at(w, 1)]
                ea = '0x%x' % w
            else:
                kind = 'io'
                ea = '0x%x' % w
        elif md in ('abx', 'aby'):
            i = md[2]
            ea = '((0x%x +%s)&0xFFFF)' % (w, i)
            if w < 8192 and (w & 2047) + 255 < 2048:
                kind = 'mem'
                ex = 's->ram[0x%x +%s]' % (w & 2047, i)
            elif w + 255 < 8192:
                kind = 'mem'
                ex = 's->ram[(0x%x +%s)&0x7FF]' % (w, i)
            elif 24576 <= w and w + 255 < 32768 and wram:
                kind = 'mem'
                ex = 's->opt[0x%x +%s]' % (w & 8191, i)
            elif w >= 32768 and rom_at(w, 256) is not None:
                kind = 'rom'
                ex = 'PRG[0x%x +%s]' % (rom_at(w, 256), i)
            else:
                kind = 'dyn'
            if o['px'] and w & 255:
                addK(3)
                pre = 't+=3*((0x%x +%s)>>8);' % (w & 255, i)
        else:
            kind = 'dyn'
            if md == 'izx':
                pre = 'u32 z=(0x%x +x)&0xFF;u32 ea=s->ram[z]|(u32)s->ram[(z+1)&0xFF]<<8;' % b1
            else:
                pre = 'u32 ba=s->ram[0x%x]|(u32)s->ram[0x%x]<<8;u32 ea=(ba+y)&0xFFFF;' % (b1, b1 + 1 & 255)
                if o['px']:
                    addK(3)
                    pre += 't+=3*(((ba&0xFF)+y)>>8);'
            ea = 'ea'
        bx = '0x%x' % w if md in ('abx', 'aby') else 'ba' if md == 'izy' else None
        RDE = lambda e: 'RDX(%s,%s)' % (e, bx) if bx else 'RD(%s)' % e
        if k == 'rd':
            if kind in ('const', 'mem', 'rom'):
                E('{%su32 m=%s;%s}' % (pre, ex, RDOP[o['n']]))
            elif kind == 'io':
                flush()
                E('{u32 m=%s;%s}' % ('nes_rd(s,%s,t)' % ea if w < 24576 and (not bx) else RDE(ea), RDOP[o['n']]))
            else:
                flush()
                E('{%su32 m=%s;%s}' % (pre, RDE(ea), RDOP[o['n']]))
            pc = nx
            l = loc(l, nx)
            continue
        V = STOP.get(o['n'])
        body = '' if k == 'st' else RMWOP[o['n']]
        if kind == 'mem':
            if k == 'st':
                E('%s=%s;' % (ex, V))
            else:
                E('{u32 m=%s;%s%s=m;}' % (ex, body, ex))
            pc = nx
            l = loc(l, nx)
            continue
        flush()
        maybe_map = kind == 'dyn' and mapper != 0 or kind == 'rom' or (kind == 'io' and w >= 32768)
        W = 't=nes_wr(s,ea_,%s,t);' % (V if k == 'st' else 'm')
        if k == 'rmw':
            W = 't=nes_wr(s,ea_,m,t);' + body + W
        dynexit = 'GO(0x%x);' % nx if bank_of(l) != n and (not fixed_win(win_of(l))) else ''
        need(loc(l, nx)) if loc(l, nx) is not None else None
        if kind == 'dyn':
            slow = W if k == 'st' else 'u32 m=nes_rd(s,ea_,t);if(ea_>=0x6000)m=s->pg[ea_>>13][ea_&0x1FFF];' + W
            if md in ('abx', 'aby') and w >= 8192:
                E('{u32 ea_=%s;%s}' % (ea, slow.replace('u32 m=nes_rd(s,ea_,t);if(ea_>=0x6000)m=s->pg[ea_>>13][ea_&0x1FFF];', 'u32 m=%s;' % RDE('ea_'))))
            else:
                E('{%su32 ea_=%s;if(LIKELY(ea_<0x2000)){%s}else{%s%s}}' % (pre, ea, 's->ram[ea_&0x7FF]=%s;' % V if k == 'st' else 'u32 m=s->ram[ea_&0x7FF];%ss->ram[ea_&0x7FF]=m;' % body, slow.replace('u32 m=nes_rd(s,ea_,t);if(ea_>=0x6000)m=s->pg[ea_>>13][ea_&0x1FFF];', 'u32 m=%s;' % RDE('ea_')), 'if(ea_>=0x8000){%s}' % dynexit if dynexit else ''))
            if md in ('abx', 'aby') and w >= 8192 and dynexit and maybe_map and (w + 255 >= 32768):
                E(dynexit)
                break
        else:
            E('{u32 ea_=%s;%s%s}' % (ea, '' if k == 'st' else 'u32 m=%s;' % RDE('ea_'), W))
            if w >= 32768 and dynexit:
                E(dynexit)
                break
        pc = nx
        l = loc(l, nx)
        if l is None:
            continue
        recheck(pc)
    return (out, seg, own)
vec = [prg[(n - 1) * 8192 + 8186 + i] for i in range(6)]
for l in range(N):
    if JP[l] and byte(l, pc_of(l)) is not None:
        need(l)
import re
while work:
    l = work.pop()
    entries[l] = gen(l)
P = sys.argv[3]
NF = int(sys.argv[4])
ks = sorted(entries)
fs = [open('%s_%d.cpp' % (P, i), 'w') for i in range(NF)]
hd = '#include "%s/core/cpu.h"\nnamespace nes{ extern "C" __attribute__((visibility("hidden"))) extern Api API_; extern __attribute__((visibility("hidden"))) const u8 PRG[%d];\n#define nes_interp API_.interp\n#define nes_rd API_.rd\n#define nes_wr API_.wr\n#define nes_spin API_.spin\n#define X_ __attribute__((visibility("hidden"))) PN void\n' % (os.path.dirname(os.path.dirname(os.path.abspath(__file__))), len(prg0))
for i, f in enumerate(fs):
    f.write(hd + ''.join(('X_ f_%x(ARGS);\n' % k for k in ks)))
ni = 0
nst = []


# code in RAM: run the translation only while the bytes are the ones that were translated
def guard(own, k):
    if not own:
        return ''
    q = sorted(own)
    t = []
    i = 0
    while i < len(q):
        o = min(q[i], 8184)
        v = m = 0
        while i < len(q) and q[i] < o + 8:
            v |= WC[q[i]] << 8 * (q[i] - o)
            m |= 255 << 8 * (q[i] - o)
            i += 1
        t.append('((*(const u64*)(s->opt+0x%x)^0x%xull)&0x%xull)' % (o, v, m))
    return 'if(UNLIKELY(%s)) TAIL nes_interp(s,0x%x,a,x,y,sp,nz,fc,fv,t);' % ('|'.join(t), pc_of(k))
for i, k in enumerate(ks):
    out, seg, own = entries[k]
    st = stir(k)
    s = 'X_ f_%x(ARGS){' % k + ((st if nst.append(pc_of(k)) is None else '') if st else '') + guard(own, k) + 'if(UNLIKELY(t+%d>=s->ev)) TAIL nes_interp(s,0x%x,a,x,y,sp,nz,fc,fv,t);\n%s}\n' % (seg[0], pc_of(k), '\n'.join(out))
    s = re.sub('t\\+K(\\d+)>', lambda m: 't+%d>' % seg[int(m[1])], s)
    ni += len(out)
    fs[i * NF // len(ks)].write(s)
f = fs[0]
f.write('extern const u8 PRG[%d]={%s};\nextern "C"{ Api API_; static const u32 KEY[]={%s};\nstatic Fn*const FNS[]={%s};\n__attribute__((visibility("default"))) extern AotTab aot_table; AotTab aot_table={0x%xu,AOTVER,%d,KEY,FNS,&API_}; }\n' % (len(prg0), ','.join(map(str, prg0)), ','.join(('0x%x' % (bank_of(k) << 16 | pc_of(k)) for k in ks)), ','.join(('f_%x' % k for k in ks)), crc, len(ks)))
for f in fs:
    f.write('}\n')
    f.close()
print(len(ks), 'functions', ni, 'lines,', len(nst), 'wait loops [%s],' % ' '.join(('%04x' % q for q in nst)), ' crc %08x' % crc)
