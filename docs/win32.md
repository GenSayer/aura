# The Windows port

This document says how to build, run, test and package the Windows port
in `src/platform/win32`, and how it maps the browser model onto the Win32
API. Read it before you change the port. The boundary between the port
and `src/browser` is in [`porting.md`](porting.md); the browser model's
behaviour is in [`browser-chrome.md`](browser-chrome.md).

One x86 executable runs on Windows 95, NT 3.51 and everything later.
There are also builds for 64-bit Windows (AMD64), for 64-bit Windows on
Itanium (IA-64) and on Alpha (AXP64), for NT 4.0 on Alpha, MIPS and
PowerPC, and for Windows on ARM.

## To build and run

Run these in Git Bash on Windows, with CMake on the `PATH`
(`export PATH="/c/Program Files/CMake/bin:$PATH"`) and the compilers in
`comp/` ("Toolchains"):

```sh
cmake -S . -B build/win32 -G "MinGW Makefiles" \
    -DCMAKE_MAKE_PROGRAM="$(cygpath -am comp/x64/bin/mingw32-make.exe)" \
    -DCMAKE_TOOLCHAIN_FILE=cmake/win32-i586.toolchain.cmake
cmake --build build/win32 -j 16
```

| To | Run |
|---|---|
| run | `build/win32/src/platform/win32/Aura.exe [URL or file]` |
| run with a throwaway profile | set `AURA_PROFILE` to an empty folder first |
| run with the bundled fonts only | set `AURA_NO_SYSTEM_FONTS=1` |
| point it at another assets folder | set `AURA_ASSETS` |
| build for another processor | "To build for NT on RISC", "To build for 64-bit Alpha", "To build for AMD64", "To build for Itanium", "To build for ARM" |
| build x86 with another C runtime | add `-DAURA_WIN32_CRT=msvcrt` or `ucrt` ("The C runtime") |
| make the zip | `tools/package-win32.sh` ("Packaging") |

The build must finish without warnings, and the tests must still pass
("To test").

- `./build.sh win32` does the same with Ninja. It needs a native
  `ninja.exe`: Git Bash's `/usr/bin/ninja` breaks the Windows paths CMake
  writes.
- After changing a toolchain file, delete the build folder: CMake caches
  its flags.
- To start Aura with an address from PowerShell, do not use
  `Start-Process`: on Windows 11 Aura did not start, and the address
  seems to have gone to the default browser. Start it from Git Bash.

## Targets

| | Minimum | What it lacks |
|---|---|---|
| Windows 9x | Windows 95 retail (4.00.950) | fibers, most `...W` calls, a random generator, `WM_MOUSEWHEEL` |
| Windows NT, x86 | NT 3.51 SP5 | Winsock 2, a random generator, the Explorer, `DEFAULT_GUI_FONT` |
| Processor, x86 | Pentium | `cmov`, `fcomi`, MMX, SSE |
| NT on RISC | NT 4.0 on Alpha (21064 up), MIPS and PowerPC | as NT 3.51 |
| 64-bit Windows, Alpha | Windows build 2210 (5.0), never released, on a 21164A | |
| 64-bit Windows, AMD64 | Windows XP x64 Edition (5.2) | |
| 64-bit Windows, IA-64 | Windows XP 64-Bit Edition Version 2002 (5.1) | |
| Windows on ARM | Windows 10 on ARM64; Windows RT 8.1 and Windows 10 on 32-bit ARM | |
| Display | 256 colours | |

- Call directly only what both Windows 95 retail and NT 3.51 SP5 export.
  Look up anything newer with `GetProcAddress` and use it only where it
  is present. The x86 and RISC builds check this ("To check imports").
- Never pass `CP_UTF8` to a system call: it came with NT 4.0 and Windows
  98, and older systems convert nothing. Use `au_win_utf8_to_wide` and
  `au_win_wide_to_utf8`.
- Test `au_win.explorer` (Windows 95 and NT 4.0 up) before using the
  Explorer or its folder dialog.

## Win32s

The x86 program is being made to run on Windows 3.1 with Win32s 1.30c.
On 2026-12-21 it started on Windows for Workgroups 3.11 in 86Box (Pentium
100 MHz, 64 MB), painted the start page, kept the time with `TZ` set and
quit cleanly. It kept its profile and cache in 8.3 names, took its
keyboard shortcuts, and loaded pages over HTTPS and plain HTTP (the
table below).

| To | Run |
|---|---|
| make the zip, with 8.3 file names | `tools/package-win32.sh win32s` |
| give a Windows 3.1 machine the build | `tools/fatimg.py aura.img DIR`, then attach `aura.img` as a second IDE disk: a FAT16 image of DIR, where names that fit 8.3 keep them so that DOS sees them |
| try the Win32s code on another Windows | configure with `-DAURA_FAKE_WIN32S=ON`, and use the assets of that zip |

Test `au_win.win32s` where Windows 3.1 needs something else. Win32s
exports most calls, but many only set `ERROR_CALL_NOT_IMPLEMENTED`: the
import check fails on those ("To check imports").

| Part | On Win32s |
|---|---|
| start | no runtime pseudo-relocations: the C runtime applies them with `VirtualProtect`, which Win32s refuses on an image's code, and the program quits before `WinMain` with no message. The crtdll link refuses them (`--disable-runtime-pseudo-reloc`), and `crtdll_win.c` gives `atan` and `asin` the stubs that `libcrtdll.a` lacks |
| clock | `GetSystemTime` gives the local time and there is no time zone, so `clock_win.c` takes the zone from the `TZ` variable (`SET TZ=PST8PDT` in `AUTOEXEC.BAT`). Without it, the PC's clock counts as UTC |
| images | `blit_win32s` draws 24-bit images, or 8-bit ones on a 256-colour display, with the rows from the bottom, each under 64 KB |
| waiting | `WaitMessage` and the timer, which is no finer than 55 ms |
| messages | Windows keeps 8 for a program: `WinMain` asks for up to 120 before it makes a window |
| one Aura for a profile | the first one's window is looked for; `CreateMutex` says it works but does nothing |
| threads and fibers | none: `au_win_stack_ops` (`coro_win.c`) switches between stacks of its own, for workers and page script. A long script parks as it does on NT, so the page scrolls and `WinMain` keeps giving time to other programs. Calls into 16-bit Windows accept such a stack, a message box's and the window procedure's included. 64 KB without memory lie below each stack |
| memory | `GlobalMemoryStatus` gives 0 free once Windows swaps; `au_win_memory_free_kb` then says 1, as the model takes 0 for unknown and would allow the largest limits. `au_win_memory_low` refuses script more when memory and swap file together fall under 4 MB |
| ending | call `ExitProcess` only after `au_win_drop_windows`: with Aura's windows left, Win32s faults in `WIN32S16.DLL` (0005:0632). `TerminateProcess` always fails |
| scroll bars | they know no page size and keep 16-bit positions: `au_win_set_scroll` and `au_win_get_scroll` leave the page out of the range and scale a page taller than 32,767 pixels |
| choosing a folder | `SHBrowseForFolder` is a stub, so the file dialog stands in, as on NT 3.51 |
| fonts and roots | `tools/short-fonts.py` gives the files 8.3 names, and `au_win_asset_path` cuts names to match |
| profile names | DOS cuts a longer name without a word ("Local Storage" is `LOCAL ST`). `au_win_profile_path` gives each folder and file its name from `au_dos_name` (`dosnames_win.c`): the name itself in capitals where it fits 8 characters, else two of its letters, `~` and a hash (`LO~S9ZDQ`). Each folder keeps the long names written in it in `~NAMES`, one to a line, so a listing gives them back; the file drops removed names once they are most of it. New names are saved together after 3 seconds and on quitting (`au_win_names_flush`); a file whose name a crash lost is deleted by the next listing. A safe write goes through `~AURA.TMP` and `~AURA.OLD` |
| downloads | in `DOWNLOAD` beside `Aura.exe`, written to `AU<id>.PRT`, then named by `au_dos_download_name`: `REPORT.PDF` as it is, `Annual Report 2026.pdf` as `ANNUAL~1.PDF`, or `~2` and on where that is taken. A save dialog offers the same kind of name |
| network | Winsock 1.1 as it is elsewhere: `WSAAsyncSelect` and `WSAAsyncGetHostByName` need no threads, and `send` and `recv` of up to 64 KB pass through the 16-bit `WINSOCK.DLL`. The user agent says `Windows 3.1`, as Internet Explorer 5 does there (`Mozilla/4.0 (compatible; MSIE 5.0; Windows 3.1)`) |
| keyboard shortcuts | `CreateAcceleratorTable` makes nothing, so `au_win_translate_accel` (`menus.c`) matches the key and its Ctrl, Shift and Alt itself, brings the menu up to date with `WM_INITMENU`, and takes the key without a command where the item is grey |

Test the names with `test_win32_dosnames`, and the profile over them with
`test_win32_services` (both in `./build.sh test` on Windows).

Pages on Windows for Workgroups 3.11, Win32s 1.30c, 86Box Pentium 100
MHz with 64 MB, Microsoft TCP/IP-32 over SLiRP, 2026-12-21:

| Page | Result |
|---|---|
| `https://news.ycombinator.com/` | whole page |
| `https://en.wikipedia.org/` | whole page with its images and scripts, 29 resources, done within 70 s |
| `https://frogfind.com/`, `68k.news` (redirected to `https://frogfind.com/news`) | whole page |
| `info.cern.ch` | refused: its certificate expired on 2026-11-24, as the host sees too |
| `neverssl.com` | over plain HTTP, after the HTTPS-first page |
| the blocklist, 638 KB over HTTPS | saved |

Writing to the profile is slow. The HTTP cache took 110 ms a file on
2026-12-21 (43 files in 4.7 s), and 137 ms when each file also wrote its
line in `~NAMES`. Making a file with 8 KB costs 78 ms there, adding a line
to one 33 ms and renaming one 10 ms, with `SMARTDRV /X`, which turns
write-behind caching off.

Also tried that day: a script busy for 45 s while the page scrolled, a
worker busy for 15 s while the page's timer ran, a page stopped at its 20
MB of script memory, a download, a page 60,000 pixels tall, and the Open,
Save As and folder dialogs.

Out of memory, Aura on any Windows now first drops the documents kept for
Back and Forward, background tabs and saved web storage, then destroys its
windows, says so and closes (`release_caches` and `out_of_memory` in
`main.c`). 256 KB kept from the start pay for the message. The next start
offers the session. To see it, open an HTML page without an end on NT 3.51
with 64 MB: a script that takes too much is only refused more.

## Toolchains

`comp/` is not in the repository. Put the compilers there:

| Folder | Compiler | Builds |
|---|---|---|
| `comp/i586` | MinGW-w64 GCC 16.2.1, `--with-arch=pentium` | `Aura.exe` for x86 |
| `comp/x64` | MinGW-w64 GCC 16.2.1 | `Aura.exe` for AMD64; the tests; tools run during a build (`jsprelude`) |
| `comp/arm64` | MinGW-w64 GCC 16.2.1 | `Aura.exe` for ARM64; the Windows headers for 32-bit ARM, IA-64 and the builds without an SDK |
| `comp/built-x64-PGO-ThinLTO` | Clang 24 (release 20261219.1) with Alpha, MIPS, PowerPC and IA-64 COFF, `lld`, `llvm-rc` | `Aura.exe` for Alpha (32-bit and 64-bit), MIPS, PowerPC, 32-bit ARM and IA-64 |
| `comp/*_SDK` | Win32 SDK, August 1996 (no compiler) | headers and import libraries for NT on RISC, unless built without an SDK |
| `comp/AXP64_SDK` | Platform SDK with 64-bit Alpha libraries (`MSSDK/Lib/Win64`) | the same for 64-bit Alpha |

The MinGW-w64 builds are from
<https://github.com/Alex313031/mingw-build/releases>, and the Clang from
<https://github.com/sjljeh/llvm-project/releases>. To fetch the newest
MinGW-w64 and the Clang of the table into `comp/`, run this; it stops when
one of those folders is there already:

```sh
tools/win-toolchains.py i586 x64 arm64 clang
```

- It checks each download against its SHA-256, and keeps only the part of
  Clang the builds use (7.9 GB unpacked otherwise). It needs 7-Zip for a
  release of Clang that is a `.7z`.
- To take another MinGW-w64, set `AURA_MINGW_RELEASE` to its tag.
- To take another Clang, which is experimental, try its builds on the old
  systems first, then change `CLANG_TAG`, `CLANG_FILE` and `CLANG_SHA256`
  in the script and the table above.
- The SDKs are Microsoft's: do not put them in the repository, a release
  or CI.

- Do not build the x86 release with another MinGW-w64: the usual i686
  runtimes hold `cmov` and `fcomi`, which need a Pentium Pro.
- The compiler must accept `#embed` (GCC 15 or later, or Clang).
- Set `AURA_HOST_CC` to use another compiler for the build-time tools.
- QuickJS-ng is built without threads and atomics
  (`AURA_QJS_NO_THREADS`, patch `0026`, and `JS_NO_ATOMICS`), because its
  Windows thread wrappers call Vista functions.

### The C runtime

The x86 and RISC builds link `crtdll.dll`, the only C runtime that both
Windows 95 retail and NT 3.51 have, so no runtime is shipped.

To build x86 for newer systems only, set `AURA_WIN32_CRT` when you
configure:

| `AURA_WIN32_CRT` | DLL | Needs |
|---|---|---|
| `crtdll` (the default) | `crtdll.dll` | every Windows |
| `msvcrt` | `msvcrt.dll` | Windows 98, NT 4.0 and later |
| `ucrt` | the Universal C Runtime (`api-ms-win-crt-*.dll`) | Windows 10, or Vista to 8.1 with the update for it |

- `ucrt` also compiles with `-mcrtdll=ucrt`, since the headers differ.
  The other two compile alike.
- The import check leaves out the chosen DLL and checks the rest.
- Both were only started on Windows 11 and shown a web page (2026-12-14).
- `tools/package-win32.sh` takes `AURA_WIN32_CRT` too. Any runtime but the
  default adds its name to the zip's, as in
  `Aura-VERSION-win32-x86-msvcrt.zip`.

AMD64 and ARM64 take `AURA_WIN32_CRT` as well, with two choices:

| Build | `msvcrt` | `ucrt` |
|---|---|---|
| AMD64 | the default; `msvcrt.dll`, in every 64-bit Windows | Windows 10, or Vista to 8.1 with the update |
| ARM64 | `msvcrt.dll` (`-mcrtdll=msvcrt-os`) | the default; built into Windows 10 and 11 |

The ARM64 toolchain's own `libmsvcrt.a` imports the Universal C Runtime,
so its `msvcrt` build links `libmsvcrt-os.a` instead.

- `-D__USE_MINGW_ANSI_STDIO=1` takes `snprintf` and its relatives from
  `libmingwex`. The old runtime's `_snprintf` does not terminate a string
  it cuts. The C99 float functions come from `libmingwex` too.
- Link with `-static-libgcc`, and never with `libwinpthread`.

### Executable format

The x86 toolchain file sets the OS and subsystem version to 4.0. Do not
change it: a 5.0 image does not load on Windows 95 or NT 3.51, and
Windows 95 draws the windows of a 3.10 image in the old style. ASLR and
NX are off. The ARM images are version 6.2, with both on.

## To build for NT on RISC

To build for NT 4.0, run this with `ARCH` one of `alpha`, `mips` or
`ppc`:

```sh
cmake -S . -B build/winnt-ARCH -G "MinGW Makefiles" \
    -DCMAKE_MAKE_PROGRAM="$(cygpath -am comp/x64/bin/mingw32-make.exe)" \
    -DCMAKE_TOOLCHAIN_FILE=cmake/winnt-ARCH.toolchain.cmake
cmake --build build/winnt-ARCH -j 8
```

Two linker warnings are expected: `.idata=.rdata: already merged`, and
one about the SDK libraries' `.debug$S`.

- Align data handed to Windows to 4 bytes, even where its C type asks for
  less (a `hostent` buffer, an `ACCEL` table).
- The import table keeps its own section. Merged into `.rdata` it can
  start off a 4-byte boundary, and NT refuses the program (0x80000002).
- This Clang writes no stack probes for these processors. Keep stack
  frames small.

On Alpha only:

- The build is for the 21064 (EV4), so it runs on every Alpha NT ran on.
  It needs Clang release 20261218.1 or later.
- The 21064 and 21164 have no byte or word stores. Clang writes each as a
  read-modify-write of the whole quadword, and release 20261215.1 moved
  the read of one past the write of the next, so neighbouring stores were
  lost: Aura copied half of each DNS answer and could not connect.
  After linking, `tools/check-alpha-rmw.py` disassembles `Aura.exe` and
  fails the build on any store that can be lost, or on an instruction the
  21064 lacks. It found none among 11,929 read-modify-writes (release
  20261219.1, without an SDK, 2026-12-19).
- Every thread and fiber must call `nt_fp_init` (`nt_crt`'s `math.h`)
  before it computes. Otherwise the first inexact result ends the program
  (0xC000008F).
- `fmod` stays a call to `crtdll`'s (`-fno-builtin-fmod`): as a builtin,
  Clang expands it with `fma`, which `crtdll` lacks.

On MIPS, Clang calls the 64-bit helpers of Microsoft's compiler
(`__ll_div`, `__d_to_ll` and the like), which `crtdll.dll` exports
(`crtdll-mips.def`).

### To build without an SDK

To build for Alpha, MIPS, PowerPC or 64-bit Alpha without a Microsoft SDK,
as CI does, add `-DAURA_NT_NO_SDK=ON` when you configure, or set
`AURA_NT_NO_SDK=ON` for `tools/package-win32.sh`.

- The headers are MinGW-w64's, from the ARM64 toolchain. Its `winnt.h`
  refuses these processors: the build uses a copy without that line, and
  `nt_crt/include/nt_risc.h` supplies the types it then lacks.
- `tools/win-implibs.py` makes the import libraries from the lists in
  `refs/imports`.
- 64-bit Alpha packs the structures of `commdlg.h` and `shellapi.h`, which
  MinGW-w64 does on 32-bit Windows only. The headers of those names in
  `nt_crt/include` pack them. When you use another structure of the
  system's, compare its size with the SDK's.
- The programs import the same functions as those built with the SDKs, and
  the structures and constants the port uses agree (2026-12-19). All
  four have run: MIPS on NT 4.0 SP1 and PowerPC on NT 4.0 SP2 (QEMU), Alpha
  on NT 4.0 SP6 and the 64-bit Alpha one on build 2210 (ES40). On each:
  Hacker News over HTTPS, tabs, Find, the Open and Save dialogs, a mail
  address handed to Windows, quitting, arithmetic in script (2026-12-19).

### The C runtime on RISC

`src/platform/win32/nt_crt` holds small C headers, the start code, and
the C99 functions and 64-bit division that `crtdll.dll` lacks. To call
another `crtdll.dll` function, add it to `crtdll.def`, from which
`llvm-lib` makes the import library.

## To build for 64-bit Alpha

To build for the 64-bit Windows that Microsoft made for Alpha (AXP64) and
never released, run:

```sh
cmake -S . -B build/winnt-alpha64 -G "MinGW Makefiles" \
    -DCMAKE_MAKE_PROGRAM="$(cygpath -am comp/x64/bin/mingw32-make.exe)" \
    -DCMAKE_TOOLCHAIN_FILE=cmake/winnt-alpha64.toolchain.cmake
cmake --build build/winnt-alpha64 -j 8
```

- The image is PE32+, machine 0x284, version 5.0. The 32-bit Alpha build
  is another machine type (0x184).
- It is built as NT on RISC is, with `nt_crt` over the system's 64-bit
  `msvcrt.dll`. `tools/win-implibs.py` makes that import library:
  `time_t` is 64 bits, so `time` is `_time64`, and `nt_crt` supplies
  `difftime`. The `_Ots` division helpers come from `msvcrt.dll`.
- It is for the 21164A (EV56), whose byte and word instructions the
  system's own DLLs use, so `tools/check-alpha-rmw.py` does not run.
- `nt_crt/include/nt_sdk_fill.h` and `windows.h` hold what differs
  between this SDK and the 1996 one.
- The import check uses the lists of build 2210 (`refs/imports/alpha64`).

## To build for AMD64

To build the 64-bit program for AMD and Intel processors, run:

```sh
cmake -S . -B build/win32-amd64 -G "MinGW Makefiles" \
    -DCMAKE_MAKE_PROGRAM="$(cygpath -am comp/x64/bin/mingw32-make.exe)" \
    -DCMAKE_TOOLCHAIN_FILE=cmake/win32-amd64.toolchain.cmake
cmake --build build/win32-amd64 -j 16
```

- It links `msvcrt.dll`, which every 64-bit Windows has, and is marked
  for Windows 5.2 (XP x64 Edition), with ASLR and NX on.
- The import check does not run: NT 3.51 never ran on AMD64.
- The x86 build also runs on 64-bit Windows.

## To build for Itanium

To build for 64-bit Windows on Itanium (IA-64), run:

```sh
cmake -S . -B build/win32-ia64 -G "MinGW Makefiles" \
    -DCMAKE_MAKE_PROGRAM="$(cygpath -am comp/x64/bin/mingw32-make.exe)" \
    -DCMAKE_TOOLCHAIN_FILE=cmake/win32-ia64.toolchain.cmake
cmake --build build/win32-ia64 -j 8
```

The expected linker warning is `.idata=.rdata: already merged`.

- It is built as 32-bit ARM is: Clang 24 (`comp/built-x64-PGO-ThinLTO`),
  `nt_crt` over `msvcrt.dll`, MinGW-w64's headers from the ARM64
  toolchain and import libraries made by `tools/win-implibs.py`, here
  with `llvm-lib`, since `llvm-dlltool` does not know IA-64.
- MinGW-w64's headers still describe IA-64 but for a few unwind types.
  `nt_crt/include/nt_ia64.h` supplies them, and the toolchain file
  includes it before every file.
- `time_t` is 64 bits, as in `msvcrt.dll` on 64-bit Windows, where
  `time` is `_time64`. That `msvcrt.dll` has `_assert` and `atexit` but
  no `_wassert`.
- `nt_crt/nt_ia64.c` holds the stack probe, `__chkstk`: Clang calls it
  with `brl.call b7` and the frame's size in `r26`.
- Mbed TLS divides without a 128-bit type (`MBEDTLS_NO_UDBL_DIVISION`):
  nothing here supplies `__udivti3`.
- The image is version 5.1, relocatable, with the manifest of the other
  builds.
- The import check uses the lists of Windows XP 64-Bit Edition Version
  2002 SP1, the first Windows for Itanium (`refs/imports/ia64`).

## To build for ARM

To build for ARM64, run:

```sh
cmake -S . -B build/win32-arm64 -G "MinGW Makefiles" \
    -DCMAKE_MAKE_PROGRAM="$(cygpath -am comp/x64/bin/mingw32-make.exe)" \
    -DCMAKE_TOOLCHAIN_FILE=cmake/win32-arm64.toolchain.cmake
cmake --build build/win32-arm64 -j 16
```

For 32-bit ARM (ARMv7), use `-B build/win32-arm` and
`cmake/win32-arm.toolchain.cmake`. Neither build runs the import check.

- **ARM64** uses the Universal C Runtime that Windows 10 and 11 include.
- **32-bit ARM** is built as NT on RISC is, with `nt_crt`, but over
  `msvcrt.dll` and with MinGW-w64's headers. `tools/win-implibs.py` makes
  its import libraries from the ARM64 toolchain's lists of exports.
- `nt_crt/nt_arm.c` holds the helpers Clang calls on 32-bit ARM that only
  Microsoft's compiler supplies: division, conversions between 64-bit
  integers and floating point, and the stack probe. The division helpers
  return the remainder too, in the registers after the quotient's: Clang
  takes `a % b` from there. Until 2026-12-20 they did not, so remainders
  were wrong, and closed outlines (the page icon, the star) grew stray
  lines.
- Windows RT runs only signed desktop programs unless it is unlocked, and
  Windows 11 24H2 and later run no 32-bit ARM programs.

## To check imports

Each link of an x86, RISC, alpha64 or IA-64 build runs `tools/check-imports.py`,
which fails the build and deletes `Aura.exe` when:

- an import is not in the NT 3.51 export list for its DLL (XP 64-Bit
  Edition's for IA-64, build 2210's for alpha64). Call that function
  through `GetProcAddress`;
- an import is by ordinal, except from `wsock32` and `comctl32` on RISC and
  alpha64, where the SDK's libraries use fixed ordinals;
- an import is one that Win32s exports but does not implement (marked
  `stub` in `refs/imports/win32s`), for x86. Avoid the call where
  `au_win.win32s` is set, then add it to the list in
  `src/platform/win32/CMakeLists.txt`;
- the image has delay-load imports;
- the x86 code holds an instruction a Pentium lacks.

The lists are `refs/imports/DLL.txt` for x86 (NT 3.51 SP5) and
`refs/imports/win32s/DLL.txt` (Win32s 1.30c, whose `W32SCOMB.DLL` stands
for kernel32, user32, gdi32 and advapi32: make those with `--only`),
`refs/imports/ARCH/DLL.txt` for RISC, `refs/imports/alpha64/DLL.txt`
(Windows build 2210) and `refs/imports/ia64/DLL.txt` (Windows XP 64-Bit
Edition Version 2002 SP1). Keep only these lists in
the folder.

| To | Run |
|---|---|
| check an image by hand | `python3 tools/check-imports.py --objdump comp/i586/bin/i586-w64-mingw32-objdump.exe FILE.exe` |
| add a DLL's list | `python3 tools/check-imports.py --exports NAME.DLL > refs/imports/name.txt`, with the DLL from the oldest system |
| check against a second system too | add `--refs DIR=LABEL` for each folder of lists |

## To test

To run the test suite, build the host tool and the tests for 64-bit
Windows, in Git Bash:

```sh
export PATH="/c/Program Files/CMake/bin:$PWD/comp/x64/bin:$PATH"
X=$(cygpath -am comp/x64/bin)
cmake -S . -B build/win64-test -G "MinGW Makefiles" \
    -DCMAKE_MAKE_PROGRAM=$X/mingw32-make.exe -DCMAKE_C_COMPILER=$X/gcc.exe \
    -DAURA_PLATFORM=host
cmake --build build/win64-test -j 16
ctest --test-dir build/win64-test -j 16 --output-on-failure
```

- To test the Win32 services alone, add `-R win32_services`
  (`tests/win32/test_services.c`). `win32_services_old` runs them without
  the calls found by `GetProcAddress`, as on Windows 95.
- `posix_win.c` gives the Win32 services the names of `aura_posix`, which
  the tool and the tests use. `host_compat.h` supplies the POSIX calls
  MinGW-w64 lacks; add a new one there.
- The tests differ from `Aura.exe`: they are 64-bit, use `msvcrt.dll`,
  and have QuickJS-ng's threads and atomics.
- `clock()` is wall-clock time on Windows, so tests that measure with it
  (`html_api`, `layout_scaling`) run alone (`RUN_SERIAL`).
- CI runs the suite in the `windows` job
  ([`ci-and-releases.md`](ci-and-releases.md)).

Then try the build on the old systems ("Test machines"). What has been
tried by hand, up to 2026-12-19:

| System | Tried |
|---|---|
| Windows 11 (x64) | browsing over HTTPS, every window, downloads, content blocking, the zip |
| Windows 11 (x64), the AMD64 build | the start page, light and dark, System Status; not yet web sites |
| Windows 95 retail | the same, but not the Cookies, Page Source, Network, Performance and Report a Problem windows |
| NT 3.51 SP5 | as Windows 95 |
| Windows 95 retail and NT 3.51 SP5, the x86 Release zip with these changes | Hacker News over HTTPS, quitting; on NT 3.51 also a new tab closed with Ctrl+W (QEMU, 2026-12-15) |
| Windows 95 retail and NT 3.51 SP5, the x86 program with the Win32s code | on both: Hacker News over HTTPS, Ctrl+T and Ctrl+W, a page 60,000 pixels tall with End and a dragged thumb; on Windows 95 also a busy worker, a download, System Status, the folder chooser, quitting, and a profile that keeps its long names; on NT 3.51 also a script busy for 45 s and running out of memory (QEMU, 2026-12-21) |
| NT 4.0 SP6 on Alpha (ES40), the build for the 21064 | Hacker News over HTTPS, a new tab, closing it with Ctrl+W, About, the default browser button, quitting, the arithmetic checks below (2026-12-18); ES40 is a 21264, so `tools/check-alpha-rmw.py` vouches for the instructions |
| NT 4.0 SP2 on PowerPC (QEMU `40p`) and SP1 on MIPS (QEMU `sni-rm300`) | Hacker News and Wikipedia over HTTPS, a new tab, closing it with Ctrl+W, About, quitting, 2,200 checks of 64-bit arithmetic in script (2026-12-18) |
| 64-bit Windows build 2210 on Alpha (ES40), the alpha64 build | the same (2026-12-18) |
| Windows XP 64-Bit Edition Version 2002 SP1 (QEMU `itanium-vpc`), the IA-64 Release zip | Wikipedia and Hacker News over HTTPS, a new tab, closing it with Ctrl+W, System Status, the Console, the profile (2026-12-15); with Clang release 20261218.1 also About, quitting and the arithmetic checks (2026-12-18) |
| Windows Server 2003 SP2 for Itanium (QEMU `itanium2-vpc`), the IA-64 build | the start page, Wikipedia and Hacker News over HTTPS, opening and closing tabs, About, System Status, the Console, the profile; the Release zip, with links and Back (2026-12-14) |

Built by Clang release 20261219.1 without an SDK, the Alpha, 64-bit Alpha,
MIPS, PowerPC and IA-64 zips ran on the systems above: Hacker News over
HTTPS, tabs, the Open dialog, Find, 2,200 checks of 64-bit arithmetic in
script, quitting (2026-12-19). The 32-bit ARM zip, with the remainders
corrected, ran on Windows RT 8.1 (QEMU): Hacker News, tabs, the toolbar
(2026-12-20).

## Test machines

`tools/win-guest.sh` installs and drives Windows 95 (`win95`), NT 3.51
(`nt351`) and NT 4.0 (`nt4`) on x86 in QEMU. In `cmd.exe` or PowerShell,
use `tools\win-guest.cmd`, which takes the same commands.

| To | Run |
|---|---|
| install a system (it prints the steps) | `tools/win-guest.sh install OS` |
| start an installed system | `tools/win-guest.sh boot OS` (`MEM=32` for 32 MB) |
| copy a build in | `tools/win-guest.sh push build/win32/src/platform/win32/Aura.exe assets`, then `boot`; the files are on D: |
| press Ctrl+Alt+Del, or other keys | `tools/win-guest.sh key`, `key alt-f4` |
| take a screenshot | `tools/win-guest.sh shot run/NAME.png` |
| change or empty a drive | `change floppy FILE`, `change cd FILE`, `eject floppy` |
| restart the machine | `tools/win-guest.sh reset` |
| quit QEMU | shut Windows down, then `tools/win-guest.sh stop` |
| make the same machine in 86Box | `tools/win-guest.sh 86box OS` |

- Run one machine and one Aura at a time.
- `push` needs QEMU stopped. It replaces the whole disk, so what the
  guest wrote there is lost.
- `boot` writes to the base image, `disks/OS.qcow2`. To leave the image
  unchanged, make an overlay with
  `qemu-img create -f qcow2 -F qcow2 -b BASE OVERLAY` and boot that.
- The install media go in `disks/media/`, under the names
  `tools/win-guest.sh list` prints, and the emulators in `disks/tools/`.
  Git ignores both.
- Use QEMU for everyday testing. Use 86Box, which emulates a Pentium 133
  at its real speed, to measure time.
- The network card is an ISA NE2000 at port 300, interrupt 3 for `nt351`
  and 10 for the others. `NE2K_IRQ` and `NIC` change it.

**Windows 95 on a fast processor** stops during setup with "Windows
protection error". To fix it, run
`tools/win-guest.sh change floppy FIX95CPU.IMA`, then `reset`; let it
patch, eject the floppy and reset again. To apply patcher9x as well, shut
the guest down and run `tools/win-guest.sh patch9x win95`.

**Itanium.** Both Itanium systems run in a QEMU with IA-64 machines
(LEMU). It is slow: a Wikipedia article takes about a minute, and the
window can show "Not Responding" while a tab is laid out again.

- Windows Server 2003 SP2 runs in `itanium2-vpc`. Windows XP 64-Bit
  Edition Version 2002 runs in `itanium-vpc,i8042=on` with `-cpu
  merced-800`: in `ia64-vpc` with `i8042=off` it stops at "ntoskrnl.exe
  is missing or corrupt". This binary no longer has the `ahci` machine
  setting.
- The XP machine has a PS/2 mouse, not a tablet, so a QMP click lands
  where the pointer already is. Drive it with the keyboard.
- Nothing is installed in XP to unpack a zip. Put the folder unpacked on a
  disk from `tools/fatimg.py` and add it as one more `-drive format=raw`:
  XP shows it as E:.

- Server 2003 Enterprise mounts no new disk, so a disk from
  `tools/fatimg.py` is "not ready" even after `diskpart` gives it a
  letter. Move files over the network instead: the guest reaches the
  host's 127.0.0.1 as 10.0.2.2, and `MSXML2.XMLHTTP` with `ADODB.Stream`
  in a VBScript fetches a file and sends one back.
- In `cmd.exe`, `set "AURA_PROFILE=C:\x"` with the quotes: `set
  AURA_PROFILE=C:\x & ...` keeps the space before `&`, and Aura then
  writes no profile.

**NT on RISC.** PowerPC runs in QEMU's `40p` machine and MIPS in its
`sni-rm300`. Use the ES40 emulator for Alpha, not QEMU, which computes
wrong line spacing. ES40 is slow: a Wikipedia article takes minutes, with
the status bar at "Waiting, 0%".

To test in the MIPS machine, run its `run.cmd` line with `-nic
user,model=pcnet` in place of the tap card, without `-mcp on`, and with
qcow2 overlays over its two disks and a copy of `nvram-smp4.bin`. A
disk image from `tools/fatimg.py` on SCSI id 2 shows as E:. The machine
logs on by itself. Its display has 256 colours, so use it to test those
("A 256-colour display").

To test in the PowerPC machine, run its `run.cmd` line with `-netdev
user,id=n0` in place of the tap, with qcow2 overlays over its two disks
and copies of `nvram.bin` and `arc151.dd`. A disk image from
`tools/fatimg.py` on SCSI id 1 shows as E:. The machine logs on by
itself. Its QEMU (tenox7's `powerpc` branch) exited with code 3 both
times it got a QMP `screendump`, so take screenshots of its window
instead; QMP `send-key` works.

To give ES40 user-mode networking, copy its folder and `es40.cfg`, and in
the copy keep one `dec21143` card with `type = "slirp"`. With `pcap`,
ES40 asks on its console for an adapter, and with two cards on `slirp`
both get 10.0.2.15 and only one the gateway. Files go in on a FAT image
from `tools/fatimg.py`, added as one more `disk0.N` with `format =
"raw"`; NT 4.0 shows it as E:.

64-bit Windows build 2210 runs in ES40 too:

- It finds the FAT image as new hardware and asks about unsigned drivers;
  answer Yes. The image is E: there.
- `slirp` does not pass 10.0.2.2 on to the host's 127.0.0.1. Reach a
  server on the host by the host's own network address, or open files
  from E: as `file:///e:/...`.
- Keys reach the guest only after a click inside its screen. Ctrl+F10
  gives the mouse back.

## Packaging

To make the zip, run in Git Bash:

```sh
tools/package-win32.sh [x86|amd64|ia64|alpha|alpha64|mips|ppc|arm|arm64] [OUTDIR]
```

It makes a Release build and packs `Aura.exe`, the fonts, the root store,
the licences and `packaging/win32/README.txt` as
`dist/win32/Aura-VERSION-win32-x86.zip` (8.2 MB for x86). The same commit
and toolchain give the same bytes.

- A Release build looks for its assets only in `$AURA_ASSETS` and beside
  `Aura.exe`, and holds no path of the build machine.
- CI makes thirteen zips: x86, AMD64 and ARM64 with each C runtime, and
  every other processor ([`ci-and-releases.md`](ci-and-releases.md), "The
  Windows compilers"). It uses no Microsoft SDK ("To build without an
  SDK").

## Files

`src/platform/win32/win32.h` lists each file and what it holds.
Everything that includes a Windows header lives in this folder. Win32 is
not POSIX, so the port has its own services in place of
`src/platform/posix`:

| Service | File | How |
|---|---|---|
| sockets and DNS | `net_win.c` | Winsock 1.1; `WSAAsyncSelect` and `WSAAsyncGetHostByName` post to a hidden window |
| files | `files_win.c` | ANSI calls; a safe write renames the old file aside, as Windows 95 cannot replace one |
| entropy | `entropy_win.c` | the system's generator where there is one, mixed with a pool like the Mac OS 9 port's |
| coroutines | `coro_win.c` | a thread for each worker; fibers for page script, where the system has them; stacks of its own on Win32s |
| fonts | `fonts_win.c` | reads the font files itself |
| clocks | `clock_win.c` | `GetTickCount`, `QueryPerformanceCounter` |

## Profile and assets

- The profile is `$AURA_PROFILE`, else `Aura` in the user's application
  data folder, else `Profile` beside `Aura.exe` (as on Windows 95 retail
  and NT 3.51).
- One Aura runs for each profile (`instance_win.c`). A second start hands
  its address to the first and ends. To run two at once, give each its
  own `AURA_PROFILE`.
- Downloads go to the download folder preference, else `Downloads` in the
  user's profile folder, else `Downloads` beside `Aura.exe`. A download
  is written as `<id> <name>.part` and renamed when it completes.
- The assets folder is the first that holds `fonts\fonts.idx`:
  `$AURA_ASSETS`, `assets` beside `Aura.exe`, then the source tree's
  `assets` (not in a Release build).

## Fonts

The port indexes the bundled fonts and the files in the Windows font
folder, and caches the index as `System Fonts.idx` in the profile. It
makes the index again when the folder's file count or size changes, or
when `INDEX_RULES` does ([`fonts.md`](fonts.md), "Family names of
condensed and expanded faces").

## The main loop

`main.c` takes every waiting message, then runs the tick: the network,
downloads, `au_bw_idle`, painting and saving. The engine has no threads.

- **The tick** runs every 20 ms, every 10 ms while anything is busy, and
  at once while a page has work ready. A `SetTimer` keeps it running
  while Windows runs its own loop (an open menu, a window being moved).
- **The flush** (`au_win_flush`) applies the changes the model recorded
  in `AuWin.pending`, then paints. Never change a control from inside a
  model call or a control's own notification.
- **While a dialog or pop-up menu is open** (`au_win.modal`), the tick,
  the network and page input do nothing, so the model is never entered
  from inside its own call.

## The window

The window (`window.c`) is made with `au_browser_window_new_native`, so
the model's surface holds only the page. The port paints the tabs and
the toolbar with the shared chrome (`src/browser/chrome.c`), as the Mac
OS 9 port does, and calls `au_chrome_hit` for clicks. The page is a child
window with its own scroll bars, and the status bar is the common
control.

- The colours come from `GetSysColor` through an `AuChromePalette`, so
  the chrome follows the user's scheme, or from the dark palette
  ("Appearance").
- Labels use Segoe UI, else Tahoma, else the bundled Inter.
- The address field is an `EDIT` control placed in the drawn field. A
  control can use only the system's fonts, so it takes the first of Segoe
  UI, Tahoma and Arial, at the labels' 12 pixels. It is one line high,
  and the port centres it in the field.
- Hover is checked on a timer: Windows 95 and NT 3.51 have no
  `TrackMouseEvent`.
- Use `au_win_blit` to paint a surface. Windows 95 and NT 3.51 drew parts
  of a page wrongly when they were handed all of its rows.
- Use `au_win_fit` on a new window, so that it fits a 640 by 480 screen.
- Before painting the chrome or testing a click in it, call
  `layout_if_stale`. The model opens and closes tabs at once, but the
  window lays out only at the next flush, and messages already waiting
  come first. Without it a `WM_PAINT` drew a tab that was gone, which
  crashed on NT 3.51 (2026-12-12).

## A 256-colour display

Windows draws a 32-bit image on a 256-colour display in its own 20
colours, without dithering, unless the program selects a palette. So
`au_win_blit` selects one and draws the image as indices into it. Deeper
displays, and those of 16 colours, take the 32-bit image as before.

- The palette (`dither_win.c`) is the system's 20 colours, the 6 x 6 x 6
  cube of web colours, and 31 greys for the edges of text. A colour within
  3 steps of one of these is drawn solid, so the chrome's face matches the
  native controls'.
- Any other colour gets a 4 x 4 pattern of palette colours that averages
  to it. The pattern depends only on the pixel's place in the window, so a
  part painted again matches what is around it. Mac OS 9's `kDitherCopy`
  spreads the error from pixel to pixel instead.
- Pass every message of a new top-level window that uses `au_win_blit` to
  `au_win_palette_message`, and return `TRUE` for `WM_QUERYNEWPALETTE`.
  The window in front gets the palette's colours; one behind another
  program gets the nearest there are, and is painted again.
- `AuBrowserHost.screen_bits` says 16 on such a display. At 8, the image
  cache would dither to its own 256 colours, and drawing would dither
  that again.
- To test the palette and the patterns, run `ctest -R win32_dither`. To
  see them, use the MIPS machine ("Test machines").

Dithering took 5 ns a pixel on Hacker News and 6 ns on a Wikipedia
article, 800 x 600 (the x64 host, 2026-12-18).

Tried in QEMU on 2026-12-18, each with Hacker News, a Wikipedia article,
History, and another program taking the palette and giving it back:

| System | The other program | Also |
|---|---|---|
| NT 4.0 on MIPS | Internet Explorer | scrolling, the Console, About |
| Windows 95 retail | Paint, with `Clouds.bmp` | quitting |
| NT 3.51 SP5 | Paintbrush, with `winnt256.bmp` | scrolling, closing a tab, quitting |

## Appearance

`appearance_win.c` makes the browser windows follow the Appearance
preference, as pages do ([`browser-chrome.md`](browser-chrome.md),
"Appearance"). Same as system takes the setting of Windows 10 and later;
older systems count as light.

| Part | Dark on |
|---|---|
| tabs, toolbar, address field, status bar | every Windows |
| title bar, menu bar, page scroll bars | Windows 10 1809 and later |
| open menus, dialogs, secondary windows | Windows 10 1809 and later |
| the text area of the developer windows | none: `src/browser` paints it |

- `au_win_appearance_sync` runs at start and in each tick. It compares
  `au_win.dark` with the wanted look, so Preferences, its Cancel and a
  change in Windows need no calls of their own.
- With high contrast on, the windows keep the user's scheme.
- To change the dark colours, edit `au_win_dark_palette` and the `DARK_`
  greys the controls share with it.
- The status bar paints itself when dark, as the common control takes no
  text colour. The menu bar is drawn from messages Windows does not
  document; where they do not come, it stays light.

`darkui_win.c` does the menus, dialogs and secondary windows. Its calls
are looked up at run time and `au_win.dark_ui` is set only on Windows 10
1809 and later, so older systems keep their own colours and controls.

- To add a control, make it with `au_win_control`, which gives it the
  look. To add a window, use `au_win_tool_create`. For a system dialog,
  call `au_win_dark_dialog` once its window exists.
- To paint in a secondary window, take colours from `au_win_sys_colour`
  and `au_win_sys_brush`, not `GetSysColor`.
- To ask or tell the user something, use `au_win_ask` or
  `au_win_notice`. When dark they show Aura's own dialog
  (`au_win_message`), as `MessageBox` has no dark look.
- The check boxes' words, tabs, group boxes and list headings are drawn
  here, as Windows has no complete dark style for them.
- Dark menus and file dialogs come from `uxtheme.dll` calls without
  names (133, 135 and 136), which Microsoft does not document. If a later
  Windows drops them, those parts turn light and the rest stays dark.
- Checked in both looks on Windows 11 (x86 and AMD64 builds), and
  unchanged on Windows 95 and NT 3.51 (2026-12-19). Not yet run on
  Windows 10.

## Input and menus

- Ctrl is `AU_MOD_COMMAND`. Ctrl with an arrow, Backspace or Delete is
  `AU_MOD_OPTION`, which text fields read as "by word".
- Typed characters come in the ANSI code page, and the port converts them
  to Unicode.
- `menus.c` builds the menu bar and the accelerators from the command
  table ([`browser-chrome.md`](browser-chrome.md), "Commands and menus").
  About is at the end of Help.
- On NT 3.51 a pop-up menu closes when the mouse button comes up outside
  it, so `h_popup` gives `TrackPopupMenu` the control's rectangle.

## Secondary windows

| File | Window | Model |
|---|---|---|
| `windows_win.h` | the API the rest of the port calls | |
| `winutil_win.c` | shared: small dialogs, fonts, `au_win_blit`, `au_win_fit` | |
| `prefswin_win.c` | Preferences | `prefs_ui.h` |
| `listwin_win.c` | Bookmarks, History, Downloads, Cookies | `lists.h` |
| `devwin_win.c` | Page Source, Console, Network, Performance, System Status, Report a Problem | `devwin_model.h` |
| `about_win.c` | About Aura, laid out as on Mac OS 9 | `credits.h`, `sysinfo.h` |

## The user agent

Aura's own string names the real Windows. `au_win_set_ua_platform`
(`sysinfo_win.c`) reads the version and processor at start:

| System | Platform part |
|---|---|
| Windows 95; 98; Me | `Windows 95`; `Windows 98`; `Windows 98; Win 9x 4.90` |
| NT on 32-bit x86 | `Windows NT 3.51`, `Windows NT 4.0` and so on |
| the x86 build on 64-bit Windows | `Windows NT 10.0; WOW64` |
| the AMD64 and ARM64 builds | `Windows NT 10.0; Win64; x64`, `Windows NT 10.0; ARM64` |
| the IA-64 build | `Windows NT 5.2; Win64; IA64` |
| the alpha64 build | `Windows NT 5.0` |
| NT on RISC | `Windows NT 4.0; Alpha`, `MIPS` or `PPC` |

- Windows 11 says 10.0, as in other browsers.
- The alpha64 build names no processor because Internet Explorer 5.5 in
  build 2210 names none: it sends `Mozilla/4.0 (compatible; MSIE 5.5;
  Windows NT 5.0)` (2026-12-18).
- `navigator.oscpu` is the platform part of the string being sent.
- If a site refuses an old system, choose Chrome or Firefox in
  Preferences > Network > Identify as. They send `Windows NT 10.0;
  Win64; x64` from every Windows ([`networking.md`](networking.md), "The
  user agent").

## Addresses for other programs

To hand an address to another program (`mailto:`), use
`au_win_open_external` (`external_win.c`), never `ShellExecute`. A page
chooses the text, and a long address crashes the program on NT 3.51 and
overwrites its stack on NT 4.0. The function:

- refuses a drive letter, schemes that run script or open parts of the
  system, and schemes no program has registered;
- escapes quotes, spaces, backslashes, control characters and bytes above
  7E;
- refuses more than 255 characters before Windows 2000, and more than
  2047 from it.

## The default browser

`defbrowser_win.c` writes the registry only when the user clicks the
button in Preferences > General.

| Windows | What the button does |
|---|---|
| 95 to Me, NT 3.51 and 4.0 | sets `http`, `https`, `.htm` and `.html` in `HKEY_CLASSES_ROOT`, and removes another browser's DDE entries (on NT, administrators only) |
| 2000, XP | the same in the user's own classes |
| Vista, 7 | registers Aura for the machine, then sets it as the default |
| 8 and later | registers Aura and opens Settings, where the user chooses |

On Vista and 7, registering needs an administrator, so Aura starts itself
with the verb `runas` and the argument `/register-browser`. To try that
argument by hand, use PowerShell: Git Bash turns it into a path.

## Resources

`Aura.exe` gets its resources from `aura.rc.in`.

- **The icon**, `aura.ico`, is the Mac OS 9 icon. To remake it after a
  change to `assets/icon`, run
  `python tools/make-icon.py --custom-icon`. Without `--custom-icon` the
  tool also rewrites the Mac's `aura_icon.r`. The 16-colour images are
  for Windows 95 and NT 3.51.
- **The manifest**, `aura.manifest`, turns on visual styles on Windows XP
  and later. Older systems ignore it.
- **The version information** takes its version from
  `src/browser/credits.h`.

## Known gaps

- IPv4 only.
- The controls are ANSI: the address field, menus and lists show only
  what the system's code page holds. Tab labels and pages show all of
  Unicode.
- The chrome and the page are not scaled for high DPI; Windows stretches
  the window.
- Long scripts block the window on Windows 95, which has no fibers.
- The bundled fonts have no Arabic, so it shows as boxes on Windows 95
  and NT 3.51.
- Pages see `SharedArrayBuffer` without `Atomics`.
- On Windows 95, a crash in the middle of a safe write can leave a file
  only as `NAME.old`, which nothing reads back.
- On NT 3.51, Reveal only names the file, and Program Manager does not
  open web addresses.
- Develop > Tests > Timing Test and Paint Benchmark only beep, and
  bookmarks cannot be dragged, as on GTK.
- On a 256-colour display, what Aura draws with GDI itself still uses the
  system's colours: the icon in About and the dark look's controls. On
  one of 16 colours nothing is dithered.
- The start page and System Status speak of the Mac, and the start page
  has no dark style.
- The entropy pool is a copy of the Mac OS 9 port's, not shared code.
- The import check has no lists for Windows 95, which lacks some calls
  NT 3.51 has.
- Not tried: the Alpha build on a 21064 or 21164 (ES40 emulates a 21264);
  the IA-64 build on Server 2008; the AMD64 build before Windows 11; the
  32-bit ARM build;
  NT 3.51 on RISC; Windows 98, Me, 2000, XP, Vista, 7, 8 and 10, and
  NT 4.0 on x86; the default browser button on Vista and 7.

## Future work

- Rebasing the port onto a later `main`, if needed.
