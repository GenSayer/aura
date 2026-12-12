#!/usr/bin/env python3
"""Make the Windows port's zip (docs/win32.md, "Packaging").

    tools/win-zip.py --date SECONDS FOLDER OUT.zip
    tools/win-zip.py --list OUT.zip

Packs FOLDER, under its own name, with the files in a fixed order and
every date SECONDS (UTC), so that the same files give the same zip. Only
"deflate" and plain names are used, which the unzip programs of 1995
read. --list tests a zip and prints its entries.
"""
import os
import sys
import time
import zipfile


def make(folder, out, date):
    stamp = time.gmtime(max(int(date), 315532800))[:6]  # zip dates start in 1980
    folder = os.path.normpath(folder)
    top = os.path.basename(folder)
    files = []
    for base, dirs, names in os.walk(folder):
        dirs.sort()
        for n in names:
            path = os.path.join(base, n)
            files.append((top + "/" + os.path.relpath(path, folder).replace(os.sep, "/"), path))
    files.sort()
    for name, _ in files:
        if not name.isascii():
            raise ValueError("%s: old unzip programs need ASCII names" % name)
    tmp = out + ".tmp"
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, path in files:
            info = zipfile.ZipInfo(name, stamp)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.create_system = 0  # FAT attributes, not Unix modes
            info.external_attr = 0x20
            with open(path, "rb") as f:
                z.writestr(info, f.read())
    os.replace(tmp, out)
    return len(files)


def main(argv):
    if len(argv) == 2 and argv[0] == "--list":
        with zipfile.ZipFile(argv[1]) as z:
            bad = z.testzip()
            for i in z.infolist():
                print("%9d  %s" % (i.file_size, i.filename))
        if bad:
            print("win-zip: %s is damaged" % bad, file=sys.stderr)
        return 1 if bad else 0
    if len(argv) == 4 and argv[0] == "--date":
        n = make(argv[2], argv[3], argv[1])
        print("%s: %d files, %.1f MB" % (argv[3], n, os.path.getsize(argv[3]) / 1e6))
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
