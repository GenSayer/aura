#!/usr/bin/env python3
"""Fetch the compilers of the Windows port into comp/ (docs/win32.md,
"Toolchains"). CI runs this; on a new machine it fills comp/ too.

Usage:
  tools/win-toolchains.py [--dest DIR] NAME...
  tools/win-toolchains.py --resolve

NAME is i586, x64 or arm64 (MinGW-w64 GCC, from Alex313031/mingw-build) or
clang (Clang and lld with Alpha, MIPS, PowerPC and IA-64, from
sjljeh/llvm-project; only the programs and headers the builds use are
kept, since the whole release unpacks to almost 8 GB). A folder that is
there already is left alone, and the command fails.

Clang is experimental, so its release is fixed below (CLANG_TAG): try a
new one on the old systems before changing it. Of MinGW-w64 the newest
release that holds the files is taken, or the one whose tag
AURA_MINGW_RELEASE names in the environment. --resolve prints both, as
"mingw=TAG" and "clang=TAG". GITHUB_TOKEN, when set, is sent to GitHub's
API, which answers few requests without one.

Each download is checked against its SHA-256: Clang's is below, and
GitHub lists MinGW-w64's.
Some of Clang's archives are .tar.xz and some .7z; a .7z needs 7-Zip (7z on
the PATH, or in Program Files).
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

MINGW = "Alex313031/mingw-build"
# To change the release, change all three; the release's page has the hash.
CLANG_TAG = "20261219.1"
CLANG_FILE = "20261219.1.windows.tar.xz"
CLANG_SHA256 = "8dcb0ef060c95ee0ee3ca44952bc45e3792289279fd69d6b58823becc6170dc6"
CLANG_ASSET = {
    "name": CLANG_FILE,
    "digest": "sha256:" + CLANG_SHA256,
    "browser_download_url": "https://github.com/sjljeh/llvm-project/releases/"
                            "download/%s/%s" % (CLANG_TAG, CLANG_FILE),
}
MINGW_NAMES = ("i586", "x64", "arm64")
# Where the toolchain files in cmake/ look.
CLANG_DIR = "built-x64-PGO-ThinLTO"
CLANG_PROGRAMS = ("clang", "lld-link", "llvm-ar", "llvm-dlltool", "llvm-lib",
                  "llvm-nm", "llvm-objdump", "llvm-ranlib", "llvm-rc")
# The archive's one top folder is named after the kind of build it is.
CLANG_KEEP = re.compile(r"^(?:\./)?[^/]+/(bin/(?:%s)\.exe|"
                        r"lib/clang/[0-9.]+/include/.+|LICENSE[^/]*)$"
                        % "|".join(CLANG_PROGRAMS))


def api(path):
    req = urllib.request.Request("https://api.github.com/" + path, headers={
        "Accept": "application/vnd.github+json"})
    token = os.environ.get("GITHUB_TOKEN")
    if token:
        # Not sent on if the API redirects.
        req.add_unredirected_header("Authorization", "Bearer " + token)
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.load(r)


def mingw_assets(release):
    by_name = {a["name"]: a for a in release["assets"]}
    found = {n: by_name.get("mingw_gcc_win_%s.zip" % n) for n in MINGW_NAMES}
    return found if all(found.values()) else None


def resolve_mingw(want):
    """The tag and assets of the release want names, or of the newest that
    has every file (one being uploaded does not, yet)."""
    if want and want != "latest":
        assets = mingw_assets(api("repos/%s/releases/tags/%s" % (MINGW, want)))
        if not assets:
            sys.exit("%s %s lacks a file this script takes" % (MINGW, want))
        return want, assets
    for release in api("repos/%s/releases?per_page=20" % MINGW):
        if release["draft"] or release["prerelease"]:
            continue
        assets = mingw_assets(release)
        if assets:
            return release["tag_name"], assets
    sys.exit("no release of %s has the files this script takes" % MINGW)


def download(asset, path):
    digest = asset.get("digest") or ""
    if not digest.startswith("sha256:"):
        sys.exit("GitHub lists no SHA-256 for %s" % asset["name"])
    h = hashlib.sha256()
    with urllib.request.urlopen(asset["browser_download_url"],
                                timeout=60) as r, open(path, "wb") as f:
        while True:
            block = r.read(1 << 20)
            if not block:
                break
            h.update(block)
            f.write(block)
    if h.hexdigest() != digest[len("sha256:"):]:
        sys.exit("%s is not the file expected: SHA-256 %s, not %s"
                 % (asset["name"], h.hexdigest(), digest))


def seven_zip():
    # The second name is for MSYS2's Python, which starts no "C:" path.
    for p in (shutil.which("7z"), "/c/Program Files/7-Zip/7z.exe",
              r"C:\Program Files\7-Zip\7z.exe"):
        if p and os.path.exists(p):
            return p
    sys.exit("7-Zip is needed to unpack Clang")


def unpack_mingw(archive, name, out):
    """The zip holds one folder, NAME."""
    with zipfile.ZipFile(archive) as z:
        z.extractall(out)
    return os.path.join(out, name)


def keep_clang(tar, root):
    """Write the files of the tar that the builds use under ROOT."""
    for member in tar:
        m = CLANG_KEEP.match(member.name)
        if not m or not member.isfile() or ".." in m.group(1).split("/"):
            continue
        path = os.path.join(root, *m.group(1).split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            shutil.copyfileobj(tar.extractfile(member), f, 1 << 20)


def unpack_7z(archive, root):
    """The archive holds a tar, read here as 7-Zip writes it: the
    tar never reaches the disk."""
    # By its bare name: 7-Zip does not know MSYS2's paths.
    p = subprocess.Popen([seven_zip(), "x", "-so", os.path.basename(archive)],
                         cwd=os.path.dirname(archive),
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    with tarfile.open(fileobj=p.stdout, mode="r|") as tar:
        keep_clang(tar, root)
    # What follows the tar's last entry.
    while p.stdout.read(1 << 20):
        pass
    if p.wait() != 0:
        sys.exit("7-Zip could not unpack %s" % archive)


def unpack_clang(archive, _name, out):
    root = os.path.join(out, "clang")
    if CLANG_FILE.endswith(".7z"):
        unpack_7z(archive, root)
    else:
        with tarfile.open(archive, "r|*") as tar:
            keep_clang(tar, root)
    for prog in CLANG_PROGRAMS:
        if not os.path.exists(os.path.join(root, "bin", prog + ".exe")):
            sys.exit("the Clang release has no bin/%s.exe" % prog)
    return root


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--resolve", action="store_true",
                    help="print the releases' tags and stop")
    ap.add_argument("--dest", default=os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "comp"))
    ap.add_argument("names", nargs="*", metavar="NAME",
                    help="i586, x64, arm64 or clang")
    a = ap.parse_args()
    for n in a.names:
        if n not in MINGW_NAMES + ("clang",):
            ap.error("no toolchain is named %s" % n)
    if not a.resolve and not a.names:
        ap.error("name a toolchain, or use --resolve")

    tags = {"clang": CLANG_TAG}
    assets = {"clang": CLANG_ASSET}
    if a.resolve or set(a.names) & set(MINGW_NAMES):
        tags["mingw"], found = resolve_mingw(
            os.environ.get("AURA_MINGW_RELEASE"))
        assets.update(found)
    if a.resolve:
        # CI reads these lines: no carriage returns from Windows' Python.
        sys.stdout.reconfigure(newline="\n")
        for k in ("mingw", "clang"):
            print("%s=%s" % (k, tags[k]))
        return

    dest = os.path.abspath(a.dest)
    folders = {n: os.path.join(dest, CLANG_DIR if n == "clang" else n)
               for n in a.names}
    for folder in folders.values():
        if os.path.exists(folder):
            sys.exit("%s is there already: move it away first" % folder)
    os.makedirs(dest, exist_ok=True)
    for n, folder in folders.items():
        tag = tags["clang" if n == "clang" else "mingw"]
        print("%s: %s of release %s" % (n, assets[n]["name"], tag),
              flush=True)
        # Beside its place, so that a failure leaves no half-filled folder
        # under the name the builds use.
        with tempfile.TemporaryDirectory(dir=dest, prefix="fetch-") as tmp:
            archive = os.path.join(tmp, "archive")
            download(assets[n], archive)
            unpack = unpack_clang if n == "clang" else unpack_mingw
            os.replace(unpack(archive, n, tmp), folder)


if __name__ == "__main__":
    main()
