#!/usr/bin/env python3
"""Make import libraries of Windows DLLs for a processor that has no
toolchain of its own here (the 32-bit ARM build, docs/win32.md "To build
for ARM").

The names a DLL exports are read from another toolchain's MinGW-w64 import
library of it (llvm-nm lists its __imp_ symbols), written to a .def file
and turned into an import library for the machine with llvm-dlltool.
The same names are exported by the DLL on every processor Windows runs on.

With --crt, it also makes msvcrt.lib from src/platform/win32/nt_crt's
crtdll.def: the same functions from msvcrt.dll, less those nt_crt makes
itself on ARM, with C's time functions taken from the 32-bit ones
(_time32 and its family), since nt_crt's time_t is 32 bits.

Usage:
  tools/win-implibs.py --nm LLVM-NM --dlltool LLVM-DLLTOOL --machine arm
      --from DIR --out DIR [--crt crtdll.def] NAME...
"""

import argparse
import os
import subprocess
import sys

# What crtdll.def names that msvcrt.dll on ARM lacks or names otherwise.
CRT_DROP = {"__GetMainArgs", "_assert", "atexit"}
CRT_ADD = ["__getmainargs", "_onexit", "_wassert"]
CRT_RENAME = {"time": "_time32", "localtime": "_localtime32",
              "gmtime": "_gmtime32", "mktime": "_mktime32",
              "difftime": "_difftime32"}


def exports(nm, lib):
    out = subprocess.run([nm, "--defined-only", "--just-symbol-name", lib],
                         capture_output=True, text=True, check=True).stdout
    names = set()
    for line in out.split("\n"):
        line = line.strip()
        if line.startswith("__imp_"):
            names.add(line[len("__imp_"):])
    return sorted(names)


def make(dlltool, machine, dll, lines, out):
    base = os.path.splitext(dll)[0].lower()
    deffile = os.path.join(out, base + ".def")
    with open(deffile, "w", newline="\n") as f:
        f.write("LIBRARY %s\nEXPORTS\n" % dll)
        for line in lines:
            f.write("    %s\n" % line)
    subprocess.run([dlltool, "-m", machine, "-d", deffile,
                    "-l", os.path.join(out, base + ".lib")], check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--nm", required=True)
    ap.add_argument("--dlltool", required=True)
    ap.add_argument("--machine", required=True)
    ap.add_argument("--from", dest="src", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--crt")
    ap.add_argument("names", nargs="*")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    for name in a.names:
        lib = os.path.join(a.src, "lib%s.a" % name)
        if not os.path.exists(lib):
            sys.exit("no %s" % lib)
        make(a.dlltool, a.machine, name.upper() + ".dll", exports(a.nm, lib),
             a.out)
    if a.crt:
        lines = []
        with open(a.crt) as f:
            body = f.read().split("EXPORTS", 1)[1]
        for line in body.split("\n"):
            w = line.split(";", 1)[0].split()
            if not w or w[0] in CRT_DROP:
                continue
            name = w[0]
            rest = " ".join(w[1:])
            if name in CRT_RENAME:
                lines.append("%s == %s" % (name, CRT_RENAME[name]))
            else:
                lines.append((name + " " + rest).strip())
        lines += CRT_ADD
        make(a.dlltool, a.machine, "msvcrt.dll", lines, a.out)


if __name__ == "__main__":
    main()
