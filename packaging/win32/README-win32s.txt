Aura @VERSION@ for Windows 3.1 with Win32s

This is an unofficial Windows port, not made or endorsed by Aura's author.
Report problems at github.com/GenSayer/aura.

This version is an experiment. It has been tried only on Windows for
Workgroups 3.11, in an emulator.

It needs:

- a Pentium or later. 64 MB of memory has been tried; use a permanent
  swap file
- Windows for Workgroups 3.11 in 386 enhanced mode. Windows 3.1 has not
  been tried
- Win32s 1.30c
- for the network, TCP/IP with Windows Sockets 1.1, such as Microsoft
  TCP/IP-32 for Windows for Workgroups

To install, unpack this folder anywhere and start AURA.EXE. Keep the
ASSETS folder beside it: it holds the fonts and the root certificates.
Every file name here fits DOS.

Set the time zone, which Windows 3.1 does not know. Add a line such as
this to AUTOEXEC.BAT, with your own zone, and restart:

    SET TZ=PST8PDT

Without it, Aura takes the PC's clock as UTC. If the date is wrong,
secure pages do not open.

Bookmarks, history and settings are kept in PROFILE, and downloads in
DOWNLOAD, both beside AURA.EXE. To remove Aura, delete its folder.

On Windows 95, Windows NT or later, use the x86 version instead.

The licences of Aura and of the code and fonts in it are in LICENCES and
in ASSETS\FONTS.
