**NOTE: THIS IS AN UNOFFICIAL PORT FOR WINDOWS. PLEASE DO NOT SEND ANY WINDOWS-RELATED BUGS TO UPSTREAM!** Open an issue here if you're sure it's a Windows-related bug, as upstream doesn't have a Windows port. I'm aware some of these README details don't apply to Windows; they'll be updated soon. This fork has not been endorsed by upstream and is not affiliated with upstream, and it will be renamed if upstream won't take it.

**Windows users:** each section below now ends with an "On Windows" part. The rest of the text is upstream's and describes the other platforms.

# Aura

[![CI](https://github.com/gensayer/aura/actions/workflows/ci.yml/badge.svg)](https://github.com/gensayer/aura/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/gensayer/aura)](https://github.com/gensayer/aura/releases)
[![License: MIT](https://img.shields.io/github/license/gensayer/aura)](LICENSE)

A lightweight web browser for retro computers and legacy operating
systems, with its engine written from scratch in portable C: HTML parser,
CSS, layout, rasterizer and networking. It uses two third-party
libraries, QuickJS-ng for JavaScript and Mbed TLS for TLS.

![Aura on Mac OS 9.2.2 showing Wikipedia's Kookaburra article](docs/images/aura-kookaburra.png)

Aura's first platform is Mac OS 9 on PowerPC. The goal is a browser that
lets old machines use today's web, with each port looking and behaving
like a native application of its system.

Aura also builds for mainstream systems. These ports exist to help
development, not to compete with modern browsers: they let the engine be
tested, debugged and compared against other browsers on a current
machine, so that what works there can be made to work on the old one.

| Platform | Kind | Status |
|---|---|---|
| Mac OS 9.1 to 9.2.2 on PowerPC | legacy | in development, released |
| Linux with GTK4 | mainstream, for testing | in development, `.deb` and AppImage |
| Amiga with an accelerated 68k processor | legacy | planned |
| macOS 11 or later | mainstream, for testing | in development, universal zip from CI |
| Windows 95/NT 3.51+ | unofficial fork, for testing | in development, universal zip |


Aura is in early development. It loads web pages over HTTP and HTTPS
(TLS 1.3 and 1.2), runs JavaScript, keeps cookies, blocks trackers with
downloaded blocklists, and downloads files. Many sites do not work yet.

### On Windows

The Windows port is one program for Windows 95, NT 3.51 (Service Pack 5)
and everything later on a Pentium or better. There are also builds for
other processors:

| Processor | Windows |
|---|---|
| AMD64 (x64) | XP x64 Edition and later |
| ARM64 | Windows 10 and 11 |
| 32-bit ARM | Windows RT 8.1 (unlocked) and Windows 10 |
| Itanium | XP 64-Bit Edition, Server 2003 and Server 2008 |
| Alpha, MIPS, PowerPC | NT 4.0 |
| 64-bit Alpha (alpha64) | the 64-bit Windows for Alpha that was never released (build 2210) |

It uses Windows' own menus, controls and dialogs. `docs/win32.md`
describes the port, what has been tested and its known gaps.

## AI use disclosure

Aura was written almost entirely with AI (Anthropic's Claude), working
under my direction. I am not writing a browser engine by hand for an
operating system from 1999: that would be crazy. The HTML parser, CSS,
layout, painting, fonts, image decoders, networking and the Mac OS 9
application were all written that way, against the web standards and
Apple's old documentation, and then tested until things held up.

Does it work? It loads real sites, as the screenshot shows. Everything
here was tested with a few hundred automated test areas on a modern
machine, with fuzzers on the parsers, and in an emulator (QEMU) running
Mac OS 9.2.2. What has not happened yet:

- It has not run on a real Mac.
- It has not been used day to day for any length of time.
- Nobody has reviewed the code for security.

Every effort has been made to make Aura a secure browser: it checks
certificates, speaks TLS 1.3, treats everything a server sends as
hostile, and its parsers are fuzzed. But it is effectively vibecoded,
and it reads whatever a web server sends it on a system with no memory
protection. So you might want to do some auditing of your own before
you use it for sensitive tasks. It may eat your dog, copy your homework
or burn your house down. No warranty; see `LICENSE`.

I am fine with vibecoded, or whatever other name you like, as long as
it works and breaks nothing. If you try it on real
hardware, I would like to hear how it went, good or bad: please open an
issue. `CONTRIBUTING.md` says what is most useful to report.

### On Windows

The Windows port was also written with Claude, by GenSayer rather than
Aura's author. Report its problems to this fork, not upstream. What it has
been run on:

- **Windows 11**, on a real PC. The ARM64 build has been tested too.
- **Windows 95 and NT 3.51; NT 4.0 on Alpha, MIPS and PowerPC; XP 64-Bit
  Edition and Server 2003 on Itanium; and 64-bit Windows on Alpha**, in
  emulators only.

The 32-bit ARM build has never been tested, and the Windows versions
between these have not been tried. The warnings above about security apply to the
Windows port too.

## Performance

This is a browser written to use the modern web on machines that are
over 20 years old. Some things are just not going to work well.

Websites with highly unoptimized JavaScript will be slow to load and
use. Aura has web tracker blocking built in to help with that, because a
large share of slow page loads comes from third-party tracking.

That said, even well optimized sites are just heavy, so do not expect
Google Docs or Gmail to work well, if they work at all. They expect to
run on machines with 8 GB or more of RAM, not machines with 256 MB.

So your mileage may vary. We do as much as we can to optimize for
memory and CPU, but there is only so much we can do there.

### On Windows

The same limits apply. Two more are specific to old versions of Windows:

- On Windows 95, a page's long scripts freeze the window until they end.
- On a 256-colour display, pages and images show in only 16 colours. Use a
  high-colour or true-colour mode if you can.

## Download

Releases are on the [releases page](https://github.com/gensayer/aura/releases).
For Mac OS 9, each has one self-extracting archive in two forms:

- `Aura-VERSION.hqx`, BinHex text, which survives any transfer. Decode it
  on the Mac with StuffIt Expander (part of Mac OS 9).
- `Aura-VERSION.sea.bin`, MacBinary, for tools that keep resource forks.

Either gives the application "Aura VERSION Installer". Open it on Mac OS
9.1 to 9.2.2 and choose where the Aura folder goes. The folder holds
Aura, its fonts, the root certificates and the licences (Aura's own is
MIT, in `Licences`). The fonts cover Chinese, Japanese and Korean text. The build of every
commit is attached to its
[CI run](https://github.com/matjam/aura/actions/workflows/ci.yml) in the
same two forms.

For Linux, each release has a `.deb` and an AppImage. Both need GTK 4.12
or later installed from your distribution. `docs/gtk.md` describes the
port.

For current macOS, every CI run has a universal `Aura-VERSION-macos.zip`.
It is not notarized: Control-click the application and choose Open the
first time. `docs/cocoa.md` describes the port.

### On Windows

Each [release of this fork](https://github.com/gensayer/aura/releases) has
a zip for each processor, named `Aura-VERSION-win32-PROCESSOR.zip`:

| Zip | For |
|---|---|
| `x86` | Windows 95, NT 3.51 and later; take this one if you are not sure |
| `amd64`, `arm64`, `arm`, `ia64` | Windows on those processors |
| `alpha`, `mips`, `ppc` | Windows NT 4.0 on those processors |
| `alpha64` | 64-bit Windows on Alpha only; it does not run on NT 4.0 |

A name ending in `msvcrt` or `ucrt` is the same program using another C
runtime; it adds no features.

To install, unpack the zip anywhere, with a program that keeps long file
names, and start `Aura.exe`. Keep the `assets` folder beside it. Bookmarks,
history and settings are kept in an `Aura` folder in your application data
folder or, where Windows has none, in `Profile` beside `Aura.exe`. To
remove Aura, delete its folder and that one.

## Build

To build and test on the development machine, then build the Mac OS 9
application, run:

```bash
./build.sh
```

The Mac OS 9 build needs Retro68's PowerPC toolchain. To install it in
`~/.local/opt/retro68`, run `toolchain/build.sh`. To use one you already
have, set `RETRO68` to its folder. `docs/building.md` has the details,
and `CLAUDE.md` names the document for each part of the code.
`docs/porting.md` describes how Aura is divided between the shared engine
and each platform, for anyone adding a port.

The build leaves the application in `build/ppc/dist/Aura`, beside a
`Fonts` folder, a `Licences` folder and `aura-roots`, the certificate
authorities HTTPS trusts (Mozilla's root set), and packs that folder as
`build/ppc/dist/Aura-VERSION.hqx` and `Aura-VERSION.sea.bin`. Keep the
folder's files together; without `aura-roots` no HTTPS site loads. Aura needs Open Transport with TCP/IP
configured. In the fonts folder: Aura draws pages with your
system's fonts first and uses these open source fonts (Liberation-based
Aura Sans, Serif and Mono, Inter, DejaVu Sans, Noto Sans SC and KR for
Chinese, Japanese and Korean, Noto Emoji and the colour emoji font
Twemoji Mozilla) for families and characters the system lacks.
Each font's licence is in its folder; `assets/fonts/README.md` lists their
sources. Pages can also bring their own fonts with `@font-face` (WOFF2,
WOFF or TrueType, variable fonts included).

### On Windows

Build the Windows port on Windows, in Git Bash, with CMake and the
compilers in `comp/`: MinGW-w64, and Clang with a Windows SDK for some
processors. `docs/win32.md` lists them. To build the x86 release zip, run:

```bash
tools/package-win32.sh x86
```

For another processor, replace `x86` with `amd64`, `arm64`, `arm`, `ia64`,
`alpha`, `alpha64`, `mips` or `ppc`. The zip goes in `dist/win32`.

`Aura.exe` needs its `assets` folder, which holds the fonts and the root
certificates (`assets/net/aura-roots.bin`). Like the Mac version, it draws
pages with the system's fonts first. Windows needs TCP/IP installed.

## Licence

Aura's own code is under the MIT licence; see `LICENSE`. QuickJS-ng,
Mbed TLS (Apache-2.0), the bundled fonts, the root certificates and the Public Suffix
List keep their own licences: see `third_party/README.md`,
`assets/fonts/README.md` and Aura's About box.

### On Windows

The Windows port is under the same MIT licence. Each zip has the licences
of Aura, QuickJS-ng and Mbed TLS in its `Licences` folder, and the fonts'
licences in `assets/fonts`.
