#!/usr/bin/env python3
"""Lucky & Wild static recompiler: 68000 program ROMs -> C.

Every instruction found in the program ROMs (by following control flow from the
entry points, interrupt vectors and an execution trace) is translated ahead of time
into its own block of C.  The block is the 68000 semantics for that exact opcode,
taken from the Musashi core's handlers (MIT licence) and specialised: the opcode,
register numbers, immediate operands and CPU type are compile-time constants, so the
C compiler folds the decoding away.  Branch targets inside the same region become
direct `goto`s.  Anything not found at build time is executed by the interpreter, so
the game never stops on unexpected code; such addresses are logged.

Usage: recomp68k.py <luckywld.zip> <outdir> [trace_master.bin trace_slave.bin]
"""
import ctypes, os, re, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
MUSASHI = os.path.join(ROOT, 'third_party', 'musashi')
CHUNK_BITS = 12
ROM_SIZE = 0x40000

GAMES = [   # (a file that identifies the set, master pair, slave pair)
    ('sns2mpr0.bin', ('sns2mpr0.bin', 'sns2mpr1.bin'), ('sns_spr0.bin', 'sns_spr1.bin')),     # Steel Gunner 2 (US)
    ('sn2mpr0b.11d', ('sn2mpr0b.11d', 'sn2mpr1b.13d'), ('sn1spr0.11k', 'sn1spr1.13k')),       # Steel Gunner (Rev B)
    ('bu1_mpr0c.bin', ('bu1_mpr0c.bin', 'bu1_mpr1c.bin'), ('bu1_spr0.bin', 'bu1_spr1.bin')),  # Burning Force (Rev C)
    ('lw2mp0.11d', ('lw2mp0.11d', 'lw2mp1.13d'), ('lw1sp0.11k', 'lw1sp1.13k')),               # Lucky & Wild
]


# wait loops: their first instruction calls lw_idle() (src/cpu68k_recomp.c), which may skip whole rounds of them
IDLE = {
    'bu1_mpr0c.bin': {'master': [0x3cb0], 'slave': [0x148e]},
    'sns2mpr0.bin': {'master': [0x1288], 'slave': [0x1082]},
    'sn2mpr0b.11d': {'master': [0x33c8], 'slave': [0x108a]},
}


def game_key(zip_path):
    names = {os.path.basename(n).lower() for n in zipfile.ZipFile(zip_path).namelist() if '/' not in n}
    return next(g[0] for g in GAMES if g[0] in names)


def load_program(zip_path, cpu):
    z = zipfile.ZipFile(zip_path)
    names = {os.path.basename(n).lower(): n for n in z.namelist() if '/' not in n}
    game = next(g for g in GAMES if g[0] in names)
    even, odd = (z.read(names[n]) for n in (game[1] if cpu == 'master' else game[2]))
    out = bytearray(ROM_SIZE)
    out[0:len(even) * 2:2] = even
    out[1:len(odd) * 2:2] = odd
    return bytes(out)


# --------------------------------------------------------------------------
# Musashi opcode table (replicates m68ki_build_opcode_table exactly)
# --------------------------------------------------------------------------
def parse_musashi():
    src = open(os.path.join(MUSASHI, 'm68kops.c')).read()
    bodies = {}
    for m in re.finditer(r'^static void (m68k_op_\w+)\(void\)\n\{\n(.*?)^\}\n', src, re.S | re.M):
        bodies[m.group(1)] = m.group(2)
    tab = src[src.index('m68k_opcode_handler_table[] ='):]
    tab = tab[:tab.index('{0, 0, 0, {0, 0, 0, 0, 0}}')]
    entries = [(n, int(mask, 16), int(match, 16), int(c0))
               for n, mask, match, c0 in re.findall(r'\{(m68k_op_\w+)\s*,\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*\{\s*(\d+)', tab)]
    handler = ['m68k_op_illegal'] * 0x10000
    cycles = [0] * 0x10000
    i = 0
    def setop(op, e):
        handler[op] = e[0]; cycles[op] = e[3]
    while i < len(entries) and entries[i][1] != 0xff00:
        e = entries[i]
        mask, match = e[1], e[2]
        for op in range(0x10000):
            if op & mask == match:
                setop(op, e)
        i += 1
    for special, gen in ((0xff00, lambda m: [m | j for j in range(0x100)]),
                         (0xf1f8, lambda m: [m | (a << 9) | b for a in range(8) for b in range(8)]),
                         (0xfff0, lambda m: [m | j for j in range(0x10)]),
                         (0xf1ff, lambda m: [m | (a << 9) for a in range(8)]),
                         (0xfff8, lambda m: [m | j for j in range(8)]),
                         (0xffff, lambda m: [m])):
        while i < len(entries) and entries[i][1] == special:
            for op in gen(entries[i][2]):
                setop(op, entries[i])
            i += 1
    return bodies, handler, cycles


# --------------------------------------------------------------------------
# disassembler (Musashi, through tools/rcinfo.so) for lengths and listing
# --------------------------------------------------------------------------
class Dis:
    def __init__(self, rom):
        self.lib = ctypes.CDLL(os.path.join(ROOT, 'build', 'rcinfo.dll' if os.name == 'nt' else 'rcinfo.so'))
        self.buf = ctypes.create_string_buffer(rom, len(rom))
        self.lib.rc_set_rom(self.buf, len(rom))
        self.out = ctypes.create_string_buffer(256)
        self.rom = rom

    def dis(self, pc):
        n = self.lib.rc_disasm(pc, self.out)
        return n, self.out.value.decode('latin-1')

    def valid(self, op):
        return self.lib.rc_valid(op) != 0


def w16(rom, a):
    return (rom[a] << 8) | rom[a + 1]


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def static_targets(rom, pc, op):
    """(fallthrough?, [targets]) for control-flow instructions."""
    if op in (0x4e75, 0x4e73, 0x4e77, 0x4afc):          # rts, rte, rtr, illegal
        return False, []
    if op == 0x4e72:                                     # stop
        return True, []
    if op & 0xf000 == 0x6000:                            # bra/bsr/bcc
        cond = (op >> 8) & 0xf
        d = op & 0xff
        if d == 0:
            t = pc + 2 + s16(w16(rom, pc + 2))
        else:
            t = pc + 2 + (d - 0x100 if d & 0x80 else d)
        return cond != 0, [t]
    if op & 0xf0f8 == 0x50c8:                            # dbcc
        return True, [pc + 2 + s16(w16(rom, pc + 2))]
    if op & 0xffc0 in (0x4ec0, 0x4e80):                  # jmp / jsr
        mode, reg = (op >> 3) & 7, op & 7
        t = []
        if mode == 7 and reg == 0:
            t = [s16(w16(rom, pc + 2)) & 0xffffff]
        elif mode == 7 and reg == 1:
            t = [((w16(rom, pc + 2) << 16) | w16(rom, pc + 4)) & 0xffffff]
        elif mode == 7 and reg == 2:
            t = [pc + 2 + s16(w16(rom, pc + 2))]
        return (op & 0xffc0) == 0x4e80, t
    return True, []


def discover(rom, dis, seeds):
    code = {}
    work = [s for s in seeds if 0 <= s < ROM_SIZE and not s & 1]
    while work:
        pc = work.pop()
        if pc in code or pc & 1 or not (0 <= pc < ROM_SIZE - 2):
            continue
        op = w16(rom, pc)
        if not dis.valid(op):
            continue
        n, text = dis.dis(pc)
        code[pc] = (n, text)
        ft, targets = static_targets(rom, pc, op)
        if ft:
            work.append(pc + n)
        work.extend(t for t in targets if 0 <= t < ROM_SIZE)
    return code


# --------------------------------------------------------------------------
# code generation
# --------------------------------------------------------------------------
PRELUDE = r'''/* Generated by tools/recomp68k.py from the user's own ROM.  Do not distribute. */
#include "m68k.h"
#include "m68kcpu.h"
#include "m68kops.h"
typedef unsigned int u32_t;
static const unsigned char RCROM[%(size)d] = {
%(romdata)s
};
static inline uint rc_imm16(void) { uint pc = REG_PC; REG_PC += 2; return ((uint)RCROM[pc & 0x3ffff] << 8) | RCROM[(pc + 1) & 0x3ffff]; }
static inline uint rc_imm32(void) { uint h = rc_imm16(); return (h << 16) | rc_imm16(); }
static inline uint rc_imm8(void) { return rc_imm16() & 0xff; }
#define m68ki_read_imm_16 rc_imm16
#define m68ki_read_imm_32 rc_imm32
#define m68ki_read_imm_8  rc_imm8
#undef CPU_TYPE
#define CPU_TYPE CPU_TYPE_000
#undef REG_IR
void lw_idle(int cpu, unsigned pc);
'''

# handler bodies that must not be inlined (they rely on things we do not reproduce
# exactly, or are not 68000 instructions); they are called through the jump table
NO_INLINE = re.compile(r'\b(m68k_op_|m68ki_exception_1010|m68ki_exception_1111|fpgen|fmove|m68040_fpu|m68881)')


def body_for(op, name, bodies):
    b = bodies.get(name)
    if b is None or NO_INLINE.search(b) or 'return' in b.replace('return;', ''):
        return None
    return b


def gen_cpu(cpu, rom, code, bodies, handler, cycles, out_path, idle=()):
    lines = []
    romdata = ',\n'.join(','.join(str(x) for x in rom[i:i + 32]) for i in range(0, len(rom), 32))
    lines.append(PRELUDE % {'size': len(rom), 'romdata': romdata})
    chunks = {}
    for pc in sorted(code):
        chunks.setdefault(pc >> CHUNK_BITS, []).append(pc)
    inlined = called = 0
    for ch, pcs in sorted(chunks.items()):
        fn = f'rc_{cpu}_{ch:03x}'
        lines.append(f'static int {fn}(void)\n{{\ntop:\n    switch (REG_PC) {{')
        for pc in pcs:
            lines.append(f'    case 0x{pc:06x}: goto L{pc:06x};')
        lines.append('    default: return 0;\n    }')
        pcset = set(pcs)
        for idx, pc in enumerate(pcs):
            n, text = code[pc]
            op = w16(rom, pc)
            name = handler[op]
            cyc = cycles[op]
            nxt = pc + n
            text = text.replace('*/', '* /')
            lines.append(f'L{pc:06x}: /* {text} */')
            if pc in idle:
                lines.append(f'    lw_idle({0 if cpu == "master" else 1}, 0x{pc:06x});')
            b = body_for(op, name, bodies)
            needs_ppc = b is None or 'REG_PPC' in b or 'exception' in b or 'm68ki_set_sr' in b or 'm68ki_jump' in b
            pre = f'    REG_PC = 0x{pc + 2:06x}; m68ki_cpu.ir = 0x{op:04x};'
            if needs_ppc:
                pre += f' REG_PPC = 0x{pc:06x};'
            lines.append(pre)
            if b is not None:
                inlined += 1
                body = re.sub(r'\breturn;', 'goto E%06x;' % pc, b)
                for lab in set(re.findall(r'^\s*(\w+):', body, re.M)) - {'default'}:
                    body = re.sub(r'\b%s\b' % lab, '%s_%06x' % (lab, pc), body)
                lines.append(f'#define REG_IR 0x{op:04x}u\n    {{\n{body}    }}\n    E{pc:06x}: ;\n#undef REG_IR')
            else:
                called += 1
                lines.append(f'    m68ki_instruction_jump_table[0x{op:04x}]();')
            lines.append(f'    if ((m68ki_remaining_cycles -= {cyc}) <= 0) return 0;')
            lines.append(f'    if (REG_PC != 0x{nxt:06x}) goto top;')
            # fallthrough
            nxt_label = pcs[idx + 1] if idx + 1 < len(pcs) else None
            if nxt_label != nxt:
                if nxt in pcset:
                    lines.append(f'    goto L{nxt:06x};')
                else:
                    lines.append('    return 0;')
        lines.append('}\n')
    # dispatch table
    nchunks = ROM_SIZE >> CHUNK_BITS
    lines.append(f'int (*const lw_rc_{cpu}_chunks[{nchunks}])(void) = {{')
    lines.append(',\n'.join(f'    rc_{cpu}_{c:03x}' if c in chunks else '    0' for c in range(nchunks)))
    lines.append('};')
    src = '\n'.join(lines)
    # chunk functions compare against the entry address to report "not compiled"
    src = src.replace('static int rc_', 'static int rc_')
    open(out_path, 'w').write(src)
    return inlined, called


# handlers whose PC effect is not visible as REG_PC in their text (helper calls)
CONTROL_HANDLERS = set()


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)
    zip_path, outdir = sys.argv[1], sys.argv[2]
    traces = sys.argv[3:5] if len(sys.argv) >= 5 else [None, None]
    os.makedirs(outdir, exist_ok=True)
    bodies, handler, cycles = parse_musashi()
    for cname in [n for n in set(handler) if n in bodies]:
        b = bodies[cname]
        if re.search(r'm68ki_(jump|branch|exception|set_sr|rte|stop)|REG_PC|CPU_STOPPED', b):
            CONTROL_HANDLERS.add(cname)
    for i, cpu in enumerate(('master', 'slave')):
        rom = load_program(zip_path, cpu)
        dis = Dis(rom)
        seeds = [((w16(rom, 4) << 16) | w16(rom, 6)) & 0xffffff]          # reset PC
        for v in range(2, 64):                                              # exception vectors
            seeds.append(((w16(rom, v * 4) << 16) | w16(rom, v * 4 + 2)) & 0xffffff)
        if traces[i] and os.path.exists(traces[i]):
            t = open(traces[i], 'rb').read()
            seeds += [a for a in range(0, min(len(t), ROM_SIZE), 2) if t[a]]
        code = discover(rom, dis, seeds)
        out = os.path.join(outdir, f'rc_{cpu}.c')
        idle = IDLE.get(game_key(zip_path), {}).get(cpu, [])
        inl, cal = gen_cpu(cpu, rom, code, bodies, handler, cycles, out, idle)
        print(f'{cpu}: {len(code)} instructions ({inl} specialised, {cal} via handler table) -> {out}')


if __name__ == '__main__':
    main()
