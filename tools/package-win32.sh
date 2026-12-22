#!/bin/sh
# Build Aura's zip for Windows (docs/win32.md, "Packaging"), in Git Bash.
#
# Usage: tools/package-win32.sh [ARCH] [OUTDIR]     (default: x86 dist/win32)
#
# ARCH is x86 (Windows 95, NT 3.51 and later), alpha, mips or ppc (NT 4.0
# on those processors), alpha64 (the unreleased 64-bit Windows on Alpha),
# amd64 (64-bit Windows XP and later), ia64 (64-bit Windows XP and Server
# 2003 on Itanium), arm (Windows RT and Windows 10 on 32-bit ARM) or arm64
# (Windows 10 and 11 on ARM64).
# win32s is the x86 program with file names Windows 3.1 can hold (Win32s
# 1.30c; docs/win32.md, "Win32s").
# Writes OUTDIR/Aura-VERSION-win32-ARCH.zip: a folder Aura with Aura.exe,
# its assets (fonts, the root certificates), the licences and a read-me.
# The same commit and toolchain give the same zip.
#
# Environment:
#   BUILD_DIR     build tree (default build/package-win32-ARCH)
#   AURA_I586     the x86 toolchain (default comp/i586)
#   AURA_AMD64    the AMD64 toolchain (default comp/x64)
#   AURA_ARM64    the ARM64 toolchain (default comp/arm64; the arm and
#                 ia64 builds take its Windows headers too)
#   AURA_NT_LLVM  the Clang of the alpha, alpha64, mips, ppc, arm and ia64
#                 builds (default comp/built-x64-PGO-ThinLTO)
#   AURA_NT_NO_SDK  ON: the alpha, alpha64, mips and ppc builds use no SDK,
#                 but MinGW-w64's headers from the ARM64 toolchain; the
#                 others never use one
#   AURA_WIN32_CRT  the C runtime: on x86 crtdll (default), msvcrt or ucrt;
#                 on amd64 msvcrt (default) or ucrt; on arm64 ucrt
#                 (default) or msvcrt. Any but the default names the zip
#                 Aura-VERSION-win32-ARCH-CRT.zip
#   AURA_HOST_CC  compiler for tools run during the build (default
#                 comp/x64/bin/gcc.exe)
#   MAKE_PROGRAM  mingw32-make.exe (default comp/x64/bin/mingw32-make.exe)
#   SOURCE_DATE_EPOCH  the date inside the zip (default: the last commit's)
set -eu
cd "$(dirname "$0")/.."
arch=${1:-x86}
out=${2:-dist/win32}
build=${BUILD_DIR:-build/package-win32-$arch}
case $arch in
    x86 | win32s) tc=cmake/win32-i586.toolchain.cmake ;;
    alpha | alpha64 | mips | ppc) tc=cmake/winnt-$arch.toolchain.cmake ;;
    amd64 | ia64 | arm | arm64) tc=cmake/win32-$arch.toolchain.cmake ;;
    *) echo "usage: $0 [x86|win32s|amd64|ia64|alpha|alpha64|mips|ppc|arm|arm64] [OUTDIR]" >&2; exit 2 ;;
esac
case $arch in
    x86 | win32s) defcrt=crtdll ;;
    amd64) defcrt=msvcrt ;;
    arm64) defcrt=ucrt ;;
    *) defcrt= ;;
esac
case $arch in
    alpha | alpha64 | mips | ppc) nosdk=${AURA_NT_NO_SDK:-} ;;
    *) nosdk= ;;
esac
crt=${AURA_WIN32_CRT:-$defcrt}
name=$arch
if [ -n "$defcrt" ] && [ "$crt" != "$defcrt" ]; then
    name=$arch-$crt
    build=${BUILD_DIR:-build/package-win32-$name}
fi
command -v cmake >/dev/null || PATH="/c/Program Files/CMake/bin:$PATH"
version=$(tools/version.sh)
date=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct 2>/dev/null || date +%s)}
export SOURCE_DATE_EPOCH="$date"

# The link step runs the import check, which fails the build on a call or an
# instruction the oldest system lacks.
cmake -S . -B "$build" -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$tc" \
    -DCMAKE_MAKE_PROGRAM="$(cygpath -am "${MAKE_PROGRAM:-comp/x64/bin/mingw32-make.exe}")" \
    ${AURA_I586:+-DAURA_I586="$(cygpath -am "$AURA_I586")"} \
    ${AURA_AMD64:+-DAURA_AMD64="$(cygpath -am "$AURA_AMD64")"} \
    ${AURA_ARM64:+-DAURA_ARM64="$(cygpath -am "$AURA_ARM64")"} \
    ${AURA_NT_LLVM:+-DAURA_NT_LLVM="$(cygpath -am "$AURA_NT_LLVM")"} \
    ${nosdk:+-DAURA_NT_NO_SDK="$nosdk"} \
    ${AURA_WIN32_CRT:+-DAURA_WIN32_CRT="$AURA_WIN32_CRT"} \
    ${AURA_HOST_CC:+-DAURA_HOST_CC="$(cygpath -am "$AURA_HOST_CC")"} >/dev/null
cmake --build "$build" -j "${JOBS:-8}" --target Aura

d=$build/dist/Aura
rm -rf "$build/dist"
mkdir -p "$d/assets/net" "$d/Licences"
cp "$build/src/platform/win32/Aura.exe" "$d/"
case $arch in
    x86 | win32s) "${AURA_I586:-comp/i586}/bin/i586-w64-mingw32-strip.exe" "$d/Aura.exe" ;;
    amd64) "${AURA_AMD64:-comp/x64}/bin/x86_64-w64-mingw32-strip.exe" "$d/Aura.exe" ;;
    arm64) "${AURA_ARM64:-comp/arm64}/bin/aarch64-w64-mingw32-strip.exe" "$d/Aura.exe" ;;
esac
if [ "$arch" = win32s ]; then
    python3 tools/short-fonts.py assets/fonts "$d/assets/fonts"
    cp assets/net/aura-roots.bin "$d/assets/net/aura-roo.bin"
else
    cp -R assets/fonts "$d/assets/fonts"
    cp assets/net/aura-roots.bin "$d/assets/net/"
fi
cp LICENSE "$d/Licences/Aura.txt"
cp third_party/mbedtls/LICENSE "$d/Licences/MbedTLS.txt"
if [ "$arch" = win32s ]; then qjs=QuickJS; else qjs=QuickJS-ng; fi
cp third_party/quickjs/LICENSE "$d/Licences/$qjs.txt"
readme=README.txt
[ "$arch" != win32s ] || readme=README-win32s.txt
sed "s/@VERSION@/$version/" "packaging/win32/$readme" >"$d/README.txt"
# Notepad of the time shows a file without carriage returns as one line.
for f in "$d"/README.txt "$d"/Licences/*.txt; do
    sed -i 's/\r*$/\r/' "$f"
done

mkdir -p "$out"
python3 tools/win-zip.py --date "$date" "$d" "$out/Aura-$version-win32-$name.zip"
