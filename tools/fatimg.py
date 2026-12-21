#!/usr/bin/env python3
"""Make a hard disk image holding files, for the Windows test machines
(tools/win-guest.sh push; docs/win32.md, "Test machines").

    tools/fatimg.py OUT.img FILE_OR_FOLDER...

The image has a master boot record and one FAT16 partition (type 6)
from sector 63, with long file names, which Windows 95 and NT 3.51
(and NT 3.5 up) read; a name that fits 8.3 keeps it, so DOS and
Windows 3.1 see it too. Each argument goes into the partition's root
folder under its own name; folders keep their tree. Nothing here boots.
"""
import os
import struct
import sys
import time

SECTOR = 512
START = 63            # the partition's first sector (one track)
HEADS, SPT = 16, 63   # QEMU's geometry for disks under 504 MB
ROOT_ENTRIES = 512


def dos_time(t):
    lt = time.localtime(max(t, 315532800))  # not before 1980
    date = ((lt.tm_year - 1980) << 9) | (lt.tm_mon << 5) | lt.tm_mday
    tm = (lt.tm_hour << 11) | (lt.tm_min << 5) | (lt.tm_sec // 2)
    return tm, date


SHORT_OK = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'()-@^_`{}~")


def short_name(name, used):
    """The 8.3 name for name, unique among used (11-byte names)."""
    if "." in name and not name.startswith("."):
        base, ext = name.rsplit(".", 1)
    else:
        base, ext = name, ""
    clean = lambda s: "".join(c for c in s.upper() if c in SHORT_OK)
    b, e = clean(base), clean(ext)[:3]
    # A name that fits 8.3 keeps it, so DOS and Windows 3.1 see it; one in
    # lower or mixed case gets a long name too, to keep its case.
    if b == base.upper() and e == ext.upper() and 0 < len(b) <= 8 and "." not in base:
        s = (b.ljust(8) + e.ljust(3)).encode("ascii")
        if s not in used:
            return s, b == base and e == ext
    b = b or "FILE"
    for n in range(1, 1000000):
        tail = "~%d" % n
        s = (b[:8 - len(tail)] + tail).ljust(8) + e.ljust(3)
        s = s.encode("ascii")
        if s not in used:
            return s, False
    sys.exit("fatimg: too many similar names")


def checksum(short):
    c = 0
    for b in short:
        c = (((c & 1) << 7) + (c >> 1) + b) & 0xFF
    return c


def entries_for(name, short, exact, attr, cluster, size, mtime):
    """The directory entries (bytes) for one file or folder."""
    out = []
    if not exact:
        u = name.encode("utf-16-le")
        units = [u[i:i + 2] for i in range(0, len(u), 2)]
        if len(units) > 255:
            sys.exit("fatimg: name too long: " + name)
        # NUL after the name unless it fills its last entry, then 0xFFFF.
        if len(units) % 13:
            units.append(b"\0\0")
        while len(units) % 13:
            units.append(b"\xff\xff")
        parts = [units[i:i + 13] for i in range(0, len(units), 13)]
        ck = checksum(short)
        for i in range(len(parts), 0, -1):
            p = parts[i - 1]
            seq = i | (0x40 if i == len(parts) else 0)
            e = bytes([seq]) + b"".join(p[0:5]) + bytes([0x0F, 0, ck]) + b"".join(p[5:11]) + b"\0\0" + b"".join(p[11:13])
            out.append(e)
    tm, date = dos_time(mtime)
    out.append(struct.pack("<11sBBBHHHHHHHI", short, attr, 0, 0, tm, date, date, 0, tm, date, cluster, size))
    return out


class Node:
    def __init__(self, name, path):
        self.name, self.path = name, path
        self.is_dir = os.path.isdir(path)
        self.mtime = os.path.getmtime(path)
        self.size = 0 if self.is_dir else os.path.getsize(path)
        self.children = []
        self.cluster = 0
        if self.is_dir:
            for n in sorted(os.listdir(path)):
                self.children.append(Node(n, os.path.join(path, n)))


def walk(nodes):
    stack = list(nodes)
    while stack:  # no recursion over the tree's depth
        n = stack.pop()
        yield n
        stack.extend(n.children)


def dir_records(node_list, self_cluster, parent_cluster, root):
    recs = []
    if not root:
        tm = node_list[0].mtime if node_list else time.time()
        recs.append(entries_for(".", b".          ", True, 0x10, self_cluster, 0, tm)[0])
        recs.append(entries_for("..", b"..         ", True, 0x10, parent_cluster, 0, tm)[0])
    used = set()
    for n in node_list:
        short, exact = short_name(n.name, used)
        used.add(short)
        recs.extend(entries_for(n.name, short, exact, 0x10 if n.is_dir else 0x20,
                                n.cluster, n.size, n.mtime))
    return b"".join(recs)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    out, srcs = sys.argv[1], sys.argv[2:]
    top = [Node(os.path.basename(os.path.normpath(s)), s) for s in srcs]
    data_bytes = sum(n.size for n in walk(top))
    count = sum(1 for _ in walk(top))
    # Size: the files, their slack, and room; at least 32 MB.
    want = max(32 << 20, int(data_bytes * 1.25) + count * 32768 + (8 << 20))
    for spc in (4, 8, 16, 32, 64):
        if want // (spc * SECTOR) < 65000:
            break
    else:
        sys.exit("fatimg: too large for FAT16")
    csize = spc * SECTOR
    total = want // SECTOR
    clusters = (total - 1 - 32) // spc
    spf = (2 * (clusters + 2) + SECTOR - 1) // SECTOR
    root_secs = ROOT_ENTRIES * 32 // SECTOR
    first_data = 1 + 2 * spf + root_secs
    clusters = (total - first_data) // spc
    if not 4085 <= clusters <= 65524:
        sys.exit("fatimg: bad cluster count %d" % clusters)

    # Clusters: folders first need their sizes, which need their
    # children's clusters only as numbers, so size every folder first.
    def nclusters(nbytes):
        return max(1, (nbytes + csize - 1) // csize)

    dir_size = {}
    for n in walk(top):
        if n.is_dir:
            dir_size[id(n)] = len(dir_records(n.children, 0, 0, False))
    nxt = 2
    for n in walk(top):
        need = nclusters(dir_size[id(n)]) if n.is_dir else ((n.size + csize - 1) // csize)
        if need:
            n.cluster = nxt
            n.nclust = need
            nxt += need
        else:
            n.nclust = 0
    if nxt - 2 > clusters:
        sys.exit("fatimg: files do not fit")

    part_secs = first_data + clusters * spc
    img = open(out, "wb")
    img.truncate((START + part_secs) * SECTOR)

    def chs(lba):
        c = lba // (HEADS * SPT)
        h = (lba // SPT) % HEADS
        s = lba % SPT + 1
        if c > 1023:
            c, h, s = 1023, HEADS - 1, SPT
        return bytes([h, ((c >> 2) & 0xC0) | s, c & 0xFF])

    mbr = bytearray(SECTOR)
    end = START + part_secs - 1
    mbr[446:462] = b"\x00" + chs(START) + b"\x06" + chs(end) + struct.pack("<II", START, part_secs)
    mbr[510:512] = b"\x55\xaa"
    img.seek(0)
    img.write(mbr)

    bs = bytearray(SECTOR)
    bs[0:3] = b"\xeb\x3c\x90"
    bs[3:11] = b"AURA    "
    small = part_secs if part_secs < 65536 else 0
    big = 0 if small else part_secs
    struct.pack_into("<HBHBHHBHHHII", bs, 11, SECTOR, spc, 1, 2, ROOT_ENTRIES, small, 0xF8, spf, SPT,
                     HEADS, START, big)
    struct.pack_into("<BBBI11s8s", bs, 36, 0x80, 0, 0x29, int(time.time()) & 0xFFFFFFFF, b"AURA SHARE ",
                     b"FAT16   ")
    bs[62] = 0xF4  # hlt
    bs[510:512] = b"\x55\xaa"
    base = START * SECTOR
    img.seek(base)
    img.write(bs)

    fat = bytearray(spf * SECTOR)
    struct.pack_into("<HH", fat, 0, 0xFFF8, 0xFFFF)
    for n in walk(top):
        for i in range(n.nclust):
            c = n.cluster + i
            struct.pack_into("<H", fat, c * 2, 0xFFFF if i == n.nclust - 1 else c + 1)
    for k in range(2):
        img.seek(base + (1 + k * spf) * SECTOR)
        img.write(fat)

    rootrec = dir_records(top, 0, 0, True)
    if len(rootrec) > ROOT_ENTRIES * 32:
        sys.exit("fatimg: too many names in the root")
    img.seek(base + (1 + 2 * spf) * SECTOR)
    img.write(rootrec)

    def at(cluster):
        return base + (first_data + (cluster - 2) * spc) * SECTOR

    parent = {}
    for n in walk(top):
        for ch in n.children:
            parent[id(ch)] = n.cluster
    for n in walk(top):
        if not n.nclust:
            continue
        img.seek(at(n.cluster))
        if n.is_dir:
            img.write(dir_records(n.children, n.cluster, parent.get(id(n), 0), False))
        else:
            with open(n.path, "rb") as f:
                while True:
                    b = f.read(1 << 20)
                    if not b:
                        break
                    img.write(b)
    img.close()
    print("%s: %d files and folders, %.1f MB of %.1f MB" % (out, count, data_bytes / 1048576.0,
                                                         part_secs * SECTOR / 1048576.0))


if __name__ == "__main__":
    main()
