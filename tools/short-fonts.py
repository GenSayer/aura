#!/usr/bin/env python3
"""Copy the fonts folder under names Windows 3.1 can hold (docs/win32.md,
"Win32s").

    tools/short-fonts.py assets/fonts OUT

Every folder and file gets a name of at most 8 characters and 3 for the
extension, and fonts.idx in OUT names the files by them. The same names
come out each time. Read-me files stay behind; licences are copied.
"""
import os
import shutil
import sys


def short(name, used):
    base, dot, ext = name.partition(".") if name.count(".") == 1 else (name.replace(".", ""), "", "")
    base = "".join(c for c in base.upper() if c.isalnum() or c in "_-") or "X"
    ext = ext.upper()[:3]
    n = 0
    while True:
        tail = str(n) if n else ""
        s = base[:8 - len(tail)] + tail + ("." + ext if ext else "")
        if s not in used:
            used.add(s)
            return s
        n += 1


def copy(src, dst, prefix, names):
    os.makedirs(dst)
    used = set()
    for name in sorted(os.listdir(src)):
        path = os.path.join(src, name)
        if name == "fonts.idx" or name.upper().startswith("README"):
            continue
        s = short(name, used)
        if os.path.isdir(path):
            copy(path, os.path.join(dst, s), prefix + name + "/", names)
        else:
            shutil.copyfile(path, os.path.join(dst, s))
        names[prefix + name] = s


def main(argv):
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    src, dst = argv
    names = {}
    copy(src, dst, "", names)
    with open(os.path.join(src, "fonts.idx"), encoding="utf-8", newline="") as f:
        lines = f.read().split("\n")
    out = []
    for line in lines:
        path, tab, rest = line.partition("\t")
        if tab and not line.startswith("#"):
            parts = path.split("/")
            full = ["/".join(parts[:i + 1]) for i in range(len(parts))]
            missing = [p for p in full if p not in names]
            if missing:
                print("short-fonts: fonts.idx names %s, which is not there" % missing[0], file=sys.stderr)
                return 1
            line = "/".join(names[p] for p in full) + tab + rest
        out.append(line)
    with open(os.path.join(dst, "fonts.idx"), "w", encoding="utf-8", newline="") as f:
        f.write("\n".join(out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
