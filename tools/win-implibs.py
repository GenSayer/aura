#!/usr/bin/env python3
"""Make import libraries of Windows DLLs for a processor that has no
toolchain of its own here (the 32-bit ARM and Itanium builds, docs/win32.md
"To build for ARM" and "To build for Itanium"), or without its SDK (NT on
Alpha, MIPS and PowerPC and 64-bit Alpha, "To build without an SDK"). With
the SDK, the 64-bit Alpha build uses only --crt.

The names a DLL exports are read from another toolchain's MinGW-w64 import
library of it (llvm-nm lists its __imp_ symbols), written to a .def file
and turned into an import library for the machine with llvm-dlltool, or
with llvm-lib (--lib) for IA-64, which llvm-dlltool does not know. The
same names are exported by the DLL on every processor Windows runs on.
With --refs they are read from the lists in refs/imports instead, which
name what the oldest system for the processor has.

With --crt, it also makes msvcrt.lib from src/platform/win32/nt_crt's
crtdll.def: the same functions from msvcrt.dll, less those nt_crt makes
itself, with C's time functions taken from the ones of nt_crt's time_t:
on ARM the 32-bit ones (_time32 and its family); on IA-64 and 64-bit Alpha
the 64-bit ones (_time64), since msvcrt.dll there has no 32-bit ones.

Usage:
  tools/win-implibs.py --nm LLVM-NM --dlltool LLVM-DLLTOOL --machine arm
      [--lib LLVM-LIB] --from DIR --out DIR [--crt crtdll.def]... NAME...
  tools/win-implibs.py --machine MACHINE --lib LLVM-LIB --refs DIR
      --out DIR NAME...
  tools/win-implibs.py --machine alpha64 --lib LLVM-LIB --out DIR
      --crt crtdll.def --crt crtdll-alpha.def
"""

import argparse
import os
import re
import subprocess
import sys

# What crtdll.def names that msvcrt.dll lacks or names otherwise, by
# machine. nt_crt.c makes what is dropped and not added: atexit and
# _assert on ARM, difftime on IA-64 (the msvcrt.dll of Windows Server 2003
# for Itanium has no _wassert, but atexit and _assert).
CRT_DROP = {"__GetMainArgs"}
CRT_ADD = ["__getmainargs"]
CRT_DROP_MACHINE = {"arm": {"_assert", "atexit"}, "ia64": {"difftime"},
                    "alpha64": {"difftime"}, "riscv64": {"difftime"}}
CRT_ADD_MACHINE = {"arm": ["_onexit", "_wassert"]}
CRT_RENAME = {
    "arm": {"time": "_time32", "localtime": "_localtime32",
            "gmtime": "_gmtime32", "mktime": "_mktime32",
            "difftime": "_difftime32"},
    "ia64": {"time": "_time64", "localtime": "_localtime64",
             "gmtime": "_gmtime64", "mktime": "_mktime64"},
}
CRT_RENAME["alpha64"] = CRT_RENAME["riscv64"] = CRT_RENAME["ia64"]


def exports(nm, lib):
    out = subprocess.run([nm, "--defined-only", "--just-symbol-name", lib],
                         capture_output=True, text=True, check=True).stdout
    names = set()
    for line in out.split("\n"):
        line = line.strip()
        if line.startswith("__imp_"):
            names.add(line[len("__imp_"):])
    return sorted(names)


def listed(path):
    """The C names in one of refs/imports' lists (tools/check-imports.py
    describes them)."""
    with open(path, encoding="latin-1") as f:
        found = (re.match(r"\[\d+\] ([A-Za-z_]\w*) \(", line) for line in f)
        return sorted({m.group(1) for m in found if m})


def make(tool, machine, dll, lines, out):
    base = os.path.splitext(dll)[0].lower()
    deffile = os.path.join(out, base + ".def")
    with open(deffile, "w", newline="\n") as f:
        f.write("LIBRARY %s\nEXPORTS\n" % dll)
        for line in lines:
            f.write("    %s\n" % line)
    lib = os.path.join(out, base + ".lib")
    if tool[0] == "lib":
        subprocess.run([tool[1], "/nologo", "/machine:" + machine,
                        "/def:" + deffile, "/out:" + lib], check=True)
    else:
        subprocess.run([tool[1], "-m", machine, "-d", deffile, "-l", lib],
                       check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--nm")
    ap.add_argument("--dlltool")
    ap.add_argument("--machine", required=True)
    ap.add_argument("--lib")
    ap.add_argument("--from", dest="src")
    ap.add_argument("--refs")
    ap.add_argument("--out", required=True)
    ap.add_argument("--crt", action="append")
    ap.add_argument("names", nargs="*")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    tool = ("lib", a.lib) if a.lib else ("dlltool", a.dlltool)
    rename = CRT_RENAME.get(a.machine, {})
    drop = CRT_DROP | CRT_DROP_MACHINE.get(a.machine, set())
    for name in a.names:
        if a.refs:
            make(tool, a.machine, name.upper() + ".dll",
                 listed(os.path.join(a.refs, name + ".txt")), a.out)
            continue
        lib = os.path.join(a.src, "lib%s.a" % name)
        if not os.path.exists(lib):
            sys.exit("no %s" % lib)
        make(tool, a.machine, name.upper() + ".dll", exports(a.nm, lib),
             a.out)
    if a.crt:
        lines = []
        body = ""
        for path in a.crt:
            with open(path) as f:
                body += f.read().split("EXPORTS", 1)[1] + "\n"
        for line in body.split("\n"):
            w = line.split(";", 1)[0].split()
            if not w or w[0] in drop:
                continue
            name = w[0]
            rest = " ".join(w[1:])
            if name in rename:
                lines.append("%s == %s" % (name, rename[name]))
            else:
                lines.append((name + " " + rest).strip())
        lines += CRT_ADD + CRT_ADD_MACHINE.get(a.machine, [])
        make(tool, a.machine, "msvcrt.dll", lines, a.out)


if __name__ == "__main__":
    main()
