#!/usr/bin/env python3
"""Check that a Win32 executable calls only what the oldest Windows has
(docs/win32.md, "To check imports").

    tools/check-imports.py [--refs DIR[=LABEL]]... [--objdump OBJDUMP]
                           [--ordinals DLL] [--skip PATTERN]... EXE
                           [--stub-ok NAME]...
    tools/check-imports.py --exports DLL [--only LIST] > refs/imports/NAME.txt

The first form reads EXE's import table and fails (exit 1) on:
  - an import from a DLL that has no list in a --refs folder
    (DIR/<dll name, lower case, no .dll>.txt);
  - a function that list lacks, or an import by ordinal (--ordinals DLL
    allows those of one DLL that the list names: Winsock's are fixed);
  - delay-load imports, which the check does not cover;
  - with --objdump, an instruction a Pentium (P5) lacks: cmov, fcomi,
    fucomi, MMX, SSE and later, rdtsc, cpuid and the like.
  - a function a list marks "stub": Win32s exports it, but it only sets
    ERROR_CALL_NOT_IMPLEMENTED. --stub-ok NAME allows one that Aura calls
    only where au_win.win32s is false.
Every import must be in every --refs folder (one per minimum system).
--skip leaves out the DLLs whose names (lower case, no .dll) match a
pattern with * and ?: the C runtime of a build for newer systems
(AURA_WIN32_CRT msvcrt or ucrt), which NT 3.51 lacks.
The default is refs/imports, labelled "NT 3.51 SP5".

The second form prints a DLL's named exports in the format of the lists
in refs/imports: "[ordinal] Name (0xRVA) <0>", with " ->DLL.Name" before
"<0>" for a forwarder and " stub" after it for a function that only sets
ERROR_CALL_NOT_IMPLEMENTED. --only keeps the names that are in another
list: Win32s has kernel32, user32, gdi32 and advapi32 in one W32SCOMB.DLL.
"""
import fnmatch
import os
import re
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_REFS = (os.path.join(ROOT, "refs", "imports"), "NT 3.51 SP5")


class PE:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        if len(d) < 0x40 or d[:2] != b"MZ":
            raise ValueError("not an MZ executable")
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        if pe + 24 > len(d) or d[pe:pe + 4] != b"PE\0\0":
            raise ValueError("no PE header")
        nsect, = struct.unpack_from("<H", d, pe + 6)
        optsize, = struct.unpack_from("<H", d, pe + 20)
        opt = pe + 24
        magic, = struct.unpack_from("<H", d, opt)
        if magic in (0x10B, 0):  # the linker of Win32s' own DLLs wrote 0
            self.pe32plus, ndir_off = False, 92
        elif magic == 0x20B:
            self.pe32plus, ndir_off = True, 108
        else:
            raise ValueError("unknown optional header magic 0x%x" % magic)
        ndirs, = struct.unpack_from("<I", d, opt + ndir_off)
        self.dirs = []
        for i in range(min(ndirs, 16)):
            self.dirs.append(struct.unpack_from("<II", d, opt + ndir_off + 4 + 8 * i))
        self.sections = []
        s = opt + optsize
        for i in range(nsect):
            vsize, va, rsize, rptr = struct.unpack_from("<IIII", d, s + 40 * i + 8)
            self.sections.append((va, max(vsize, rsize), rptr, rsize))

    def dir(self, i):
        return self.dirs[i] if i < len(self.dirs) else (0, 0)

    def off(self, rva):
        for va, size, rptr, rsize in self.sections:
            if va <= rva < va + size:
                if rva - va >= rsize:
                    raise ValueError("RVA 0x%x has no file data" % rva)
                return rptr + rva - va
        raise ValueError("RVA 0x%x outside every section" % rva)

    def is_stub(self, rva):
        """push 120; call SetLastError: Win32s's way to not implement a call."""
        try:
            o = self.off(rva)
        except ValueError:
            return False
        return self.data[o:o + 3] == b"\x6a\x78\xe8"

    def u16(self, rva):
        return struct.unpack_from("<H", self.data, self.off(rva))[0]

    def u32(self, rva):
        return struct.unpack_from("<I", self.data, self.off(rva))[0]

    def u64(self, rva):
        return struct.unpack_from("<Q", self.data, self.off(rva))[0]

    def cstr(self, rva):
        o = self.off(rva)
        end = self.data.find(b"\0", o, o + 4096)
        if end < 0:
            raise ValueError("unterminated name at RVA 0x%x" % rva)
        return self.data[o:end].decode("latin-1")

    def imports(self):
        """[(dll, name or None, ordinal or None)] in file order."""
        rva, size = self.dir(1)
        out = []
        if not rva:
            return out
        for n in range(65536):
            desc = rva + 20 * n
            oft, _, _, name_rva, ft = (self.u32(desc + 4 * k) for k in range(5))
            if not (oft or name_rva or ft):
                break
            dll = self.cstr(name_rva)
            thunk = oft or ft
            width = 8 if self.pe32plus else 4
            flag = 1 << (63 if self.pe32plus else 31)
            for k in range(1 << 20):
                v = self.u64(thunk) if self.pe32plus else self.u32(thunk)
                if v == 0:
                    break
                if v & flag:
                    out.append((dll, None, v & 0xFFFF))
                else:
                    out.append((dll, self.cstr((v & 0x7FFFFFFF) + 2), None))
                thunk += width
        return out

    def exports(self):
        """[(ordinal, name, rva, forwarder or None)] for named exports."""
        rva, size = self.dir(0)
        if not rva:
            return []
        base = self.u32(rva + 16)
        nfuncs, nnames = self.u32(rva + 20), self.u32(rva + 24)
        funcs, names, ords = self.u32(rva + 28), self.u32(rva + 32), self.u32(rva + 36)
        out = []
        for i in range(min(nnames, 1 << 16)):
            name = self.cstr(self.u32(names + 4 * i))
            idx = self.u16(ords + 2 * i)
            if idx >= nfuncs:
                continue
            frva = self.u32(funcs + 4 * idx)
            fwd = self.cstr(frva) if rva <= frva < rva + size else None
            out.append((base + idx, name, frva, fwd))
        out.sort()
        return out


LINE = re.compile(r"^\[(\d+)\] (\S+) \(.*?(?: <0>( stub)?)?$")


def shown(path):
    """PATH relative to the source tree when inside it, with / separators."""
    try:
        rel = os.path.relpath(path, ROOT)
    except ValueError:
        rel = path
    if rel.startswith(".."):
        rel = path
    return rel.replace(os.sep, "/")


class Names(dict):
    """A list's {name: ordinal}, and which of the names are stubs."""
    stubs = frozenset()


def load_list(path):
    with open(path, encoding="latin-1") as f:
        found = [m for m in map(LINE.match, f.read().splitlines()) if m]
    names = Names((m.group(2), int(m.group(1))) for m in found)
    names.stubs = frozenset(m.group(2) for m in found if m.group(3))
    return names


def load_refs(folder):
    refs = {}
    for fn in os.listdir(folder):
        if fn.lower().endswith(".txt"):
            refs[fn[:-4].lower()] = load_list(os.path.join(folder, fn))
    if not refs:
        raise ValueError("no export lists (*.txt) in %s" % folder)
    return refs


# Instructions a Pentium (P5, -march=pentium) lacks: P6 (cmov, fcomi,
# fucomi, fxsave), MMX, SSE and later (any xmm or mm register, fences,
# prefetch, mxcsr), and calls Aura must not make directly (rdtsc, cpuid).
BAD_MNEMONIC = re.compile(
    r"^(cmov\w+|fcmov\w+|fcomip?|fucomip?|rdtsc|rdtscp|rdpmc|cpuid|sysenter|sysexit|"
    r"fxsave|fxrstor|ldmxcsr|stmxcsr|[lsm]fence|prefetch\w*|movnti|clflush\w*|emms|femms)$")
BAD_OPERAND = re.compile(r"%(x|y|z)mm\d|%mm[0-7]")
INSN = re.compile(r"^\s*([0-9a-f]+):\s+(?:(?:rep\w*|lock|data16|addr16|[cdefgs]s)\s+)*([a-z][a-z0-9.]*)\s*(.*)$")
FUNC = re.compile(r"^[0-9a-f]+ <(.+)>:$")


def scan_instructions(objdump, exe):
    """{mnemonic: [count, first function, address]} for P5-missing instructions."""
    p = subprocess.run([objdump, "-d", "--no-show-raw-insn", exe],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode != 0:
        raise RuntimeError("%s -d failed: %s" % (objdump, p.stderr.decode(errors="replace").strip()))
    bad, func, seen = {}, "?", 0
    for line in p.stdout.decode("latin-1").splitlines():
        m = FUNC.match(line)
        if m:
            func = m.group(1)
            continue
        m = INSN.match(line)
        if not m:
            continue
        seen += 1
        addr, mnem, ops = m.groups()
        if BAD_MNEMONIC.match(mnem) or BAD_OPERAND.search(ops):
            e = bad.setdefault(mnem, [0, func, addr])
            e[0] += 1
    if seen == 0:
        raise RuntimeError("%s -d printed no instructions" % objdump)
    return bad


def check(exe, refsets, objdump, ordinals=(), skip=(), stub_ok=()):
    pe = PE(exe)
    prog = "check-imports"
    errors = []
    imports = pe.imports()
    if not imports:
        errors.append("no imports found; is this the linked executable?")
    counts, skipped = {}, set()
    for dll, name, ordinal in imports:
        key = dll.lower()
        if key.endswith(".dll"):
            key = key[:-4]
        counts[dll.upper()] = counts.get(dll.upper(), 0) + 1
        if any(fnmatch.fnmatchcase(key, p) for p in skip):
            skipped.add(dll.upper()[:-4] if dll.upper().endswith(".DLL") else dll.upper())
            continue
        what = "%s!%s" % (dll, name if name is not None else "#%d" % ordinal)
        if name is None and key in ordinals:
            for folder, label, refs in refsets:
                if ordinal not in refs.get(key, {}).values():
                    errors.append("%s is not in %s (%s)" % (what, label, shown(os.path.join(folder, key + ".txt"))))
            continue
        if name is None:
            errors.append("%s is imported by ordinal; import it by name" % what)
            continue
        for folder, label, refs in refsets:
            if key not in refs:
                missing = "%s has no export list in %s (%s): add %s.txt" % (dll, shown(folder), label, key)
                if missing not in errors:
                    errors.append(missing)
            elif name not in refs[key]:
                errors.append("%s is not in %s (%s); look it up with GetProcAddress"
                              % (what, label, shown(os.path.join(folder, key + ".txt"))))
            elif name in refs[key].stubs and name not in stub_ok:
                errors.append("%s always fails on %s; avoid it there, then allow it with --stub-ok" % (what, label))
    if pe.dir(13)[0]:
        errors.append("the executable has delay-load imports, which this check does not cover")
    if objdump:
        for mnem, (n, func, addr) in sorted(scan_instructions(objdump, exe).items()):
            errors.append("%d %s instruction%s, which a Pentium lacks (first in %s at 0x%s)"
                          % (n, mnem, "" if n == 1 else "s", func, addr))
    summary = ", ".join("%s %d" % (d[:-4] if d.endswith(".DLL") else d, n)
                        for d, n in sorted(counts.items()))
    base = os.path.basename(exe)
    if errors:
        for e in errors:
            print("%s: %s: %s" % (prog, base, e), file=sys.stderr)
        print("%s: %s: FAILED, %d problem%s (docs/win32.md, \"To check imports\")"
              % (prog, base, len(errors), "" if len(errors) == 1 else "s"), file=sys.stderr)
        return 1
    print("%s: %s: %d imports (%s), all in %s%s%s" % (
        prog, base, len(imports), summary, " and ".join(l for _, l, _ in refsets),
        " but %s, not checked" % ", ".join(sorted(skipped)) if skipped else "",
        "; no instruction a Pentium lacks" if objdump else ""))
    return 0


def main(argv):
    refsets, objdump, exports, only, ordinals, skip, stub_ok, args = [], None, None, None, set(), [], set(), []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ("--refs", "--objdump", "--exports", "--ordinals", "--skip", "--stub-ok", "--only") and i + 1 < len(argv):
            v = argv[i + 1]
            i += 2
            if a == "--refs":
                folder, _, label = v.partition("=")
                refsets.append((folder, label or folder))
            elif a == "--objdump":
                objdump = v
            elif a == "--ordinals":
                ordinals.add(v.lower())
            elif a == "--skip":
                skip.append(v.lower())
            elif a == "--stub-ok":
                stub_ok.add(v)
            elif a == "--only":
                only = load_list(v)
            else:
                exports = v
        elif a in ("-h", "--help"):
            print(__doc__)
            return 0
        else:
            args.append(a)
            i += 1
    try:
        if exports:
            pe = PE(exports)
            for ordinal, name, rva, fwd in pe.exports():
                if only is not None and name not in only:
                    continue
                print("[%d] %s (0x%x)%s <0>%s" % (ordinal, name, rva, " ->" + fwd if fwd else "",
                                                  "" if fwd or not pe.is_stub(rva) else " stub"))
            return 0
        if len(args) != 1:
            print(__doc__, file=sys.stderr)
            return 2
        if not refsets:
            refsets = [DEFAULT_REFS]
        loaded = [(folder, label, load_refs(folder)) for folder, label in refsets]
        return check(args[0], loaded, objdump, ordinals, skip, stub_ok)
    except (OSError, ValueError, RuntimeError, struct.error) as e:
        print("check-imports: %s: %s" % (exports or (args[0] if args else "?"), e), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
