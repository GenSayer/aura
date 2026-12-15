#!/usr/bin/env python3
"""Check Alpha code built for the 21064 (docs/win32.md, "To build for NT on
RISC"): for byte and word stores that lose data, and for instructions the
21064 lacks.

Without byte and word stores (the 21064 and 21164), Clang stores n < 8
bytes at a(base) as a read-modify-write: ldq_u of the quadword holding a
(and of the one holding a+n-1), msk and ins to merge, then stq_u of the
high quadword and of the low one. Each stq_u writes a whole quadword: its
own bytes new, the others from its ldq_u snapshot. If another store changed
one of those others after the snapshot, the stq_u writes the old value
back. Clang release 20261215.1 schedules code that does this.

This disassembles each file with llvm-objdump, follows each stq_u's value
back through msk, ins and bis to its ldq_u and the msk's size, and replays
the stores of straight-line code (cut at every branch and call) for each
alignment of the base register, 0 to 7, byte by byte.

It also reports each instruction of the later extensions (byte and word
memory access, moves between integer and floating-point registers, square
root, counts, motion video), which the 21064 and 21164 lack.

    tools/check-alpha-rmw.py [--objdump PATH] FILE...

Exits 1 when it finds either, and prints where.
"""
import argparse
import re
import subprocess
import sys

SIZE = {'b': 1, 'w': 2, 'l': 4, 'q': 8}
STORE = {'stq': 8, 'stt': 8, 'stl': 4, 'sts': 4, 'stw': 2, 'stb': 1}
LATER = {'ldbu', 'ldwu', 'stb', 'stw', 'sextb', 'sextw', 'ftoit', 'ftois', 'itoft', 'itofs',
         'itoff', 'sqrtf', 'sqrtg', 'sqrts', 'sqrtt', 'ctpop', 'ctlz', 'cttz', 'perr', 'minub8',
         'minsb8', 'minuw4', 'minsw4', 'maxub8', 'maxsb8', 'maxuw4', 'maxsw4', 'pklb', 'pkwb',
         'unpkbl', 'unpkbw'}
BRANCH = {'br', 'bsr', 'jsr', 'ret', 'jmp', 'jsr_coroutine', 'beq', 'bne', 'blt', 'ble', 'bgt',
          'bge', 'blbc', 'blbs', 'fbeq', 'fbne', 'fblt', 'fble', 'fbgt', 'fbge', 'call_pal'}
insn_re = re.compile(r'^\s*([0-9a-f]+):\s+(\w+)\s*(.*)$')
func_re = re.compile(r'^[0-9a-f]+ <(.+)>:$')
memop_re = re.compile(r'^\$(\w+),\s*(-?(?:0x)?[0-9a-f]+)\(\$(\w+)\)$')


def replay(events, reads, report):
    """events: ('s', base, off, size, part, read, t, where) and ('p', base, off, size, t)."""
    found = 0
    for base in {e[1] for e in events}:
        for al in range(8):
            ver = {}  # byte -> time it last got a new value
            for e in events:
                if e[1] != base:
                    continue
                if e[0] == 'p':
                    _, _, off, size, tm = e
                    for b in range(al + off, al + off + size):
                        ver[b] = tm
                    continue
                _, _, off, size, part, rid, tm, where = e
                snap = reads[rid]
                q = (al + off) // 8
                if part == 'l':
                    a = al + off
                    new = set(range(a, min(a + size, q * 8 + 8)))
                else:
                    a = al + off - (size - 1)
                    new = set(range(q * 8, a + size)) if a // 8 != q else set()
                stale = [b for b in range(q * 8, q * 8 + 8) if b not in new and ver.get(b, -1) > snap]
                if stale:
                    report(f'{where}: stq_u {off}(${base}) writes back an old byte {stale[0] - al} '
                           f'of ${base}, changed by a store after its read (${base} mod 8 = {al})')
                    found += 1
                    break
                for b in new:
                    ver[b] = tm
            else:
                continue
            break
    return found


def check(path, objdump):
    text = subprocess.run([objdump, '-d', '--no-show-raw-insn', path], check=True,
                          capture_output=True, text=True).stdout
    found = 0
    fn = '?'
    regs, events, reads, t = {}, [], {}, 0

    def report(msg):
        print(f'{path}: {fn}+{msg}')

    for line in text.splitlines():
        fm = func_re.match(line)
        if fm:
            found += replay(events, reads, report)
            regs, events, reads = {}, [], {}
            fn = fm.group(1)
            continue
        m = insn_re.match(line)
        if not m:
            continue
        addr, op, args = m.group(1), m.group(2), m.group(3).split('#')[0].strip()
        t += 1
        if op.split('/')[0] in LATER:
            report(f'0x{addr}: {op}, which the 21064 lacks')
            found += 1
        if op in BRANCH:
            found += replay(events, reads, report)
            regs, events, reads = {}, [], {}
            continue
        mm = memop_re.match(args)
        if mm:
            reg, off, base = mm.group(1), int(mm.group(2), 0), mm.group(3)
            if off >= 0x8000:
                off -= 0x10000
            if op == 'ldq_u':
                reads[len(reads)] = t
                regs[reg] = (len(reads) - 1, None, None)
            elif op == 'stq_u':
                info = regs.get(reg)
                if info and info[1]:
                    events.append(('s', base, off, info[1], info[2], info[0], t, f'0x{addr}'))
                else:
                    events.append(('p', base, off, 8, t))
            elif op in STORE:
                events.append(('p', base, off, STORE[op], t))
            else:
                regs.pop(reg, None)  # a load or lda/ldah: the register is new
            continue
        ops = [a.strip().lstrip('$') for a in args.split(',')]
        if len(ops) == 3:
            ra, rb, rc = ops
            km = re.fullmatch(r'msk([bwlq])([lh])', op)
            if km and ra in regs:
                regs[rc] = (regs[ra][0], SIZE[km.group(1)], km.group(2))
            elif op in ('bis', 'or') and (ra in regs or rb in regs):
                a, b = regs.get(ra), regs.get(rb)
                regs[rc] = a if a and a[1] else (b if b and b[1] else a or b)
            else:
                regs.pop(rc, None)
        elif ops and ops[-1]:
            regs.pop(ops[-1], None)
    found += replay(events, reads, report)
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--objdump', default='llvm-objdump')
    ap.add_argument('files', nargs='+')
    args = ap.parse_args()
    total = sum(check(f, args.objdump) for f in args.files)
    if total:
        print(f'check-alpha-rmw: {total} problem(s)', file=sys.stderr)
        return 1
    print(f'check-alpha-rmw: {", ".join(args.files)}: no lost stores, '
          f'no instructions the 21064 lacks')
    return 0


if __name__ == '__main__':
    sys.exit(main())
