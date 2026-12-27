"""The 6502 instruction table, official and unofficial opcodes. Run as "ops.py OUT" it writes the interpreter."""
rd = {'LDA': 'a=m;NZ(a);', 'LDX': 'x=m;NZ(x);', 'LDY': 'y=m;NZ(y);', 'ORA': 'a|=m;NZ(a);', 'AND': 'a&=m;NZ(a);', 'EOR': 'a^=m;NZ(a);', 'ADC': 'ADC(m);', 'SBC': 'ADC(m^0xFF);', 'CMP': 'CMP(a,m);', 'CPX': 'CMP(x,m);', 'CPY': 'CMP(y,m);', 'BIT': 'BIT_(m);', 'NOP': '(void)m;', 'LAX': 'a=x=m;NZ(a);', 'ANC': 'a&=m;NZ(a);fc=a>>7;', 'ALR': 'a&=m;fc=a&1;a>>=1;NZ(a);', 'ARR': 'a&=m;a=a>>1|fc<<7;NZ(a);fc=(a>>6)&1;fv=((a>>6)^(a>>5))&1;', 'AXS': '{u32 q=(a&x);fc=q>=m;x=(q-m)&0xFF;NZ(x);}', 'XAA': 'a=x&m;NZ(a);', 'LAS': 'a=x=sp=m&sp;NZ(a);'}
st = {'STA': 'a', 'STX': 'x', 'STY': 'y', 'SAX': '(a&x)', 'SHA': '(a&x&((ea>>8)+1))', 'SHX': '(x&((ea>>8)+1))', 'SHY': '(y&((ea>>8)+1))', 'TAS': '((sp=a&x)&((ea>>8)+1))'}
rmw = {'ASL': 'fc=m>>7;m=(m<<1)&0xFF;NZ(m);', 'LSR': 'fc=m&1;m>>=1;NZ(m);', 'ROL': '{u32 c=fc;fc=m>>7;m=((m<<1)|c)&0xFF;NZ(m);}', 'ROR': '{u32 c=fc;fc=m&1;m=(m>>1)|(c<<7);NZ(m);}', 'INC': 'm=(m+1)&0xFF;NZ(m);', 'DEC': 'm=(m-1)&0xFF;NZ(m);'}
rmw['SLO'] = 'fc=m>>7;m=(m<<1)&0xFF;a|=m;NZ(a);'
rmw['RLA'] = '{u32 c=fc;fc=m>>7;m=((m<<1)|c)&0xFF;}a&=m;NZ(a);'
rmw['SRE'] = 'fc=m&1;m>>=1;a^=m;NZ(a);'
rmw['RRA'] = '{u32 c=fc;fc=m&1;m=(m>>1)|(c<<7);}ADC(m);'
rmw['DCP'] = 'm=(m-1)&0xFF;CMP(a,m);'
rmw['ISC'] = 'm=(m+1)&0xFF;ADC(m^0xFF);'
# one line per instruction: name, then opcode + addressing mode
M = """LDA A9imm A5zp B5zpx ADabs BDabx B9aby A1izx B1izy
LDX A2imm A6zp B6zpy AEabs BEaby
LDY A0imm A4zp B4zpx ACabs BCabx
ORA 09imm 05zp 15zpx 0Dabs 1Dabx 19aby 01izx 11izy
AND 29imm 25zp 35zpx 2Dabs 3Dabx 39aby 21izx 31izy
EOR 49imm 45zp 55zpx 4Dabs 5Dabx 59aby 41izx 51izy
ADC 69imm 65zp 75zpx 6Dabs 7Dabx 79aby 61izx 71izy
SBC E9imm EBimm E5zp F5zpx EDabs FDabx F9aby E1izx F1izy
CMP C9imm C5zp D5zpx CDabs DDabx D9aby C1izx D1izy
CPX E0imm E4zp ECabs
CPY C0imm C4zp CCabs
BIT 24zp 2Cabs
NOP 80imm 82imm 89imm C2imm E2imm 04zp 44zp 64zp 14zpx 34zpx 54zpx 74zpx D4zpx F4zpx 0Cabs 1Cabx 3Cabx 5Cabx 7Cabx DCabx FCabx
LAX A7zp B7zpy AFabs BFaby A3izx B3izy ABimm
ANC 0Bimm 2Bimm
ALR 4Bimm
ARR 6Bimm
AXS CBimm
XAA 8Bimm
LAS BBaby
STA 85zp 95zpx 8Dabs 9Dabx 99aby 81izx 91izy
STX 86zp 96zpy 8Eabs
STY 84zp 94zpx 8Cabs
SAX 87zp 97zpy 8Fabs 83izx
SHA 9Faby 93izy
SHX 9Eaby
SHY 9Cabx
TAS 9Baby
ASL 06zp 16zpx 0Eabs 1Eabx
LSR 46zp 56zpx 4Eabs 5Eabx
ROL 26zp 36zpx 2Eabs 3Eabx
ROR 66zp 76zpx 6Eabs 7Eabx
INC E6zp F6zpx EEabs FEabx
DEC C6zp D6zpx CEabs DEabx
SLO 07zp 17zpx 0Fabs 1Fabx 1Baby 03izx 13izy
RLA 27zp 37zpx 2Fabs 3Fabx 3Baby 23izx 33izy
SRE 47zp 57zpx 4Fabs 5Fabx 5Baby 43izx 53izy
RRA 67zp 77zpx 6Fabs 7Fabx 7Baby 63izx 73izy
DCP C7zp D7zpx CFabs DFabx DBaby C3izx D3izy
ISC E7zp F7zpx EFabs FFabx FBaby E3izx F3izy"""
cy = {'imm': 2, 'zp': 3, 'zpx': 4, 'zpy': 4, 'abs': 4, 'abx': 4, 'aby': 4, 'izx': 6, 'izy': 5}
ln = {'imm': 2, 'zp': 2, 'zpx': 2, 'zpy': 2, 'abs': 3, 'abx': 3, 'aby': 3, 'izx': 2, 'izy': 2}
O = {}
for l in M.split('\n'):
    n, *r = l.split()
    for q in r:
        op = int(q[:2], 16)
        md = q[2:]
        k = 'rd' if n in rd else 'st' if n in st else 'rmw'
        c = cy[md] + (0 if k == 'rd' else (1 if md in ('abx', 'aby', 'izy') else 0) + (2 if k == 'rmw' else 0))
        O[op] = dict(n=n, md=md, k=k, c=c, l=ln[md], px=k == 'rd' and md in ('abx', 'aby', 'izy'))
imp = {10: ('ASL', 'fc=a>>7;a=(a<<1)&0xFF;NZ(a);'), 74: ('LSR', 'fc=a&1;a>>=1;NZ(a);'), 42: ('ROL', '{u32 c=fc;fc=a>>7;a=((a<<1)|c)&0xFF;NZ(a);}'), 106: ('ROR', '{u32 c=fc;fc=a&1;a=(a>>1)|(c<<7);NZ(a);}'), 170: ('TAX', 'x=a;NZ(x);'), 138: ('TXA', 'a=x;NZ(a);'), 168: ('TAY', 'y=a;NZ(y);'), 152: ('TYA', 'a=y;NZ(a);'), 186: ('TSX', 'x=sp;NZ(x);'), 154: ('TXS', 'sp=x;'), 232: ('INX', 'x=(x+1)&0xFF;NZ(x);'), 200: ('INY', 'y=(y+1)&0xFF;NZ(y);'), 202: ('DEX', 'x=(x-1)&0xFF;NZ(x);'), 136: ('DEY', 'y=(y-1)&0xFF;NZ(y);'), 24: ('CLC', 'fc=0;'), 56: ('SEC', 'fc=1;'), 184: ('CLV', 'fv=0;'), 216: ('CLD', 's->fd=0;'), 248: ('SED', 's->fd=1;'), 88: ('CLI', 's->fiP=s->fi;s->fiT=t;s->fi=0;if(s->irqLine)s->ev=INT32_MIN;'), 120: ('SEI', 's->fiP=s->fi;s->fiT=t;s->fi=1;if(s->irqLine)s->ev=INT32_MIN;')}
for o in (234, 26, 58, 90, 122, 218, 250):
    imp[o] = ('NOP', '')
for o, (n, b) in imp.items():
    O[o] = dict(n=n, md='imp', k='imp', c=2, l=1, b=b, px=False)
O[72] = dict(n='PHA', md='imp', k='imp', c=3, l=1, b='PUSH(a);', px=False)
O[8] = dict(n='PHP', md='imp', k='imp', c=3, l=1, b='{u32 p=GETP(0x10);PUSH(p);}', px=False)
O[104] = dict(n='PLA', md='imp', k='imp', c=4, l=1, b='a=POP();NZ(a);', px=False)
O[40] = dict(n='PLP', md='imp', k='imp', c=4, l=1, b='{s->fiP=s->fi;s->fiT=t;u32 p=POP();SETP(p);}', px=False)
for o, c in {16: '!FN', 48: 'FN', 80: '!fv', 112: 'fv', 144: '!fc', 176: 'fc', 208: '!FZ', 240: 'FZ'}.items():
    O[o] = dict(n={16: 'BPL', 48: 'BMI', 80: 'BVC', 112: 'BVS', 144: 'BCC', 176: 'BCS', 208: 'BNE', 240: 'BEQ'}[o], md='rel', k='br', c=2, l=2, cond=c, px=False)
O[32] = dict(n='JSR', md='abs', k='jsr', c=6, l=3, px=False)
O[96] = dict(n='RTS', md='imp', k='rts', c=6, l=1, px=False)
O[64] = dict(n='RTI', md='imp', k='rti', c=6, l=1, px=False)
O[76] = dict(n='JMP', md='abs', k='jmp', c=3, l=3, px=False)
O[108] = dict(n='JMP', md='ind', k='jmi', c=5, l=3, px=False)
O[0] = dict(n='BRK', md='imp', k='brk', c=7, l=1, px=False)
for o in (2, 18, 34, 50, 66, 82, 98, 114, 146, 178, 210, 242):
    O[o] = dict(n='KIL', md='imp', k='jam', c=2, l=1, px=False)
assert len(O) == 256
if __name__ == '__main__':
    import sys
    out = []
    F = 'pc=(pc+1)&0xFFFF;'
    for op in range(256):
        o = O[op]
        k = o['k']
        md = o['md']
        b = ''
        c = o['c'] * 3
        ea = {'zp': 'u32 ea=CODE(pc);' + F, 'zpx': 'u32 ea=(CODE(pc)+x)&0xFF;' + F, 'zpy': 'u32 ea=(CODE(pc)+y)&0xFF;' + F, 'abs': 'u32 ea=CODE(pc);' + F + 'ea|=CODE(pc)<<8;' + F, 'abx': 'u32 ba=CODE(pc);' + F + 'ba|=CODE(pc)<<8;' + F + 'u32 ea=(ba+x)&0xFFFF;PXC', 'aby': 'u32 ba=CODE(pc);' + F + 'ba|=CODE(pc)<<8;' + F + 'u32 ea=(ba+y)&0xFFFF;PXC', 'izx': 'u32 z=(CODE(pc)+x)&0xFF;' + F + 'u32 ea=ZP(z)|ZP((z+1)&0xFF)<<8;', 'izy': 'u32 z=CODE(pc);' + F + 'u32 ba=ZP(z)|ZP((z+1)&0xFF)<<8;u32 ea=(ba+y)&0xFFFF;PXC'}.get(md, '').replace('PXC', 't+=PX(ba,ea);' if o['px'] else '')
        zp = md in ('zp', 'zpx', 'zpy')
        if k == 'rd':
            b = ('u32 m=CODE(pc);' + F + 't+=%d;' % c if md == 'imm' else ea + 't+=%d;' % c + ('u32 m=ZP(ea);' if zp else 'u32 m=RDX(ea,ba);' if md in ('abx', 'aby', 'izy') else 'u32 m=RD(ea);')) + rd[o['n']]
        elif k == 'st':
            b = ea + 't+=%d;' % c + ('SZ(ea,%s);' % st[o['n']] if zp else 'WR(ea,%s);' % st[o['n']])
        elif k == 'rmw':
            b = ea + 't+=%d;' % c + ('u32 m=ZP(ea);' + rmw[o['n']] + 'SZ(ea,m);' if zp else 'u32 m=%s;if(ea>=0x2000)t=nes_wr(s,ea,m,t);' + rmw[o['n']] + 'WR(ea,m);') % (() if zp else ('RDX(ea,ba)' if md in ('abx', 'aby', 'izy') else 'RD(ea)',))
        elif k == 'imp':
            b = 't+=%d;' % c + o['b']
        elif k == 'br':
            b = 'i32 d=(signed char)CODE(pc);' + F + 't+=6;if(%s){u32 n=(pc+d)&0xFFFF;if((n^pc)&0xFF00)t+=6;else{t+=3;s->brT=t;}' % o['cond'] + 'if(d<0&&d>=-24)SPIN(n);pc=n;JUMP;}'
        elif k == 'jsr':
            b = 'u32 l=CODE(pc);' + F + 'PUSH(pc>>8);PUSH(pc&0xFF);pc=l|CODE(pc)<<8;t+=18;JUMP;'
        elif k == 'rts':
            b = 'u32 l=POP();u32 h=POP();pc=((l|h<<8)+1)&0xFFFF;t+=18;JUMP;'
        elif k == 'rti':
            b = 't+=18;{u32 p=POP();SETP(p);}u32 l=POP();u32 h=POP();pc=l|h<<8;JUMP;'
        elif k == 'jmp':
            b = 'u32 l=CODE(pc);u32 n=l|CODE((pc+1)&0xFFFF)<<8;t+=9;if(n<pc&&n+24>pc)SPIN(n);pc=n;JUMP;'
        elif k == 'jmi':
            b = 'u32 q=CODE(pc);q|=CODE((pc+1)&0xFFFF)<<8;u32 l=RD(q);u32 h=RD((q&0xFF00)|((q+1)&0xFF));pc=l|h<<8;t+=15;JUMP;'
        elif k == 'brk':
            b = 'pc=(pc+1)&0xFFFF;TAIL brk_(PASS(pc));'
        else:
            b = 's->jam=1;pc=(pc-1)&0xFFFF;s->ev=INT32_MIN;t+=6;'
        out.append('static PN void O%02X(ARGS){%sNEXT;}' % (op, b))
    out.append('Fn*const OPS[256]={%s};' % ','.join(('O%02X' % i for i in range(256))))
    open(sys.argv[1], 'w').write('\n'.join(out) + '\n')