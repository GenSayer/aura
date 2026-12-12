@echo off
rem The Windows test machines for the Win32 port, for cmd.exe: the same
rem commands as tools/win-guest.sh (docs/win32.md, "Test machines").
rem QMP (change, eject, shot, stop) goes through Windows PowerShell.
rem
rem Usage:
rem   tools\win-guest.cmd install OS      boot OS's setup in QEMU, in a window
rem   tools\win-guest.cmd boot OS         boot the installed OS in QEMU
rem   tools\win-guest.cmd change DRIVE FILE
rem                                       put FILE (a path or a name in
rem                                       disks\media) in the floppy or cd drive
rem   tools\win-guest.cmd eject DRIVE     empty the floppy or cd drive
rem   tools\win-guest.cmd patch9x OS [WINDIR]
rem                                       patch Windows 9x on OS's disk with
rem                                       patcher9x (default set, WINDIR the system
rem                                       folder, default C:\WINDOWS\SYSTEM), guest
rem                                       shut down: boots its floppy, running
rem                                       "patch9x -auto" at start
rem   tools\win-guest.cmd reset           restart the running guest
rem   tools\win-guest.cmd key [COMBO]     press keys in the running guest: QEMU
rem                                       key names joined by "-" (default
rem                                       ctrl-alt-delete, for NT's logon; the
rem                                       Windows host keeps it from QEMU)
rem   tools\win-guest.cmd push FILE...    guest stopped: make run\win-share.img,
rem                                       a FAT16 disk holding FILEs and folders
rem                                       (tools\fatimg.py, needs Python), which
rem                                       "boot" attaches as a second disk (D:)
rem   tools\win-guest.cmd shot FILE.png   a screenshot of the running guest
rem   tools\win-guest.cmd stop            quit QEMU (shut Windows down first)
rem   tools\win-guest.cmd 86box OS        make disks\86Box\OS if missing, start 86Box
rem   tools\win-guest.cmd list            the systems and their media
rem
rem OS: win95 (4.00.950, win95a.iso, its boot floppy), nt351 (setup
rem floppies, wnt351.iso), nt4 (wnt4.iso).
rem
rem Settings (environment): VGA (default cirrus; std for a VESA driver
rem such as VBEMP), NIC (default ne2k_isa; pcnet, rtl8139), NE2K_IRQ (3 on
rem nt351, 10 elsewhere), MEM (default 64), QEMU_DIR (disks\tools\qemu),
rem BOX86 (disks\tools\86Box\86Box.exe), QMP_PORT (4445), QEMU_EXTRA,
rem AURA_DISKS (disks), AURA_MEDIA (disks\media), AURA_RUN (run),
rem ICOUNT (a QEMU -icount value to slow the processor, none by default:
rem it makes QEMU many times slower; Windows 95's "Windows protection
rem error" on fast processors is fixed with FIX95CPU.IMA instead),
rem CPU (QEMU processor model, default pentium: Aura's minimum).
setlocal EnableExtensions

for %%I in ("%~dp0..") do set "REPO=%%~fI"
if not defined AURA_DISKS set "AURA_DISKS=%REPO%\disks"
if not defined AURA_MEDIA set "AURA_MEDIA=%AURA_DISKS%\media"
if not defined AURA_RUN set "AURA_RUN=%REPO%\run"
if not defined QEMU_DIR set "QEMU_DIR=%AURA_DISKS%\tools\qemu"
if not defined BOX86 set "BOX86=%AURA_DISKS%\tools\86Box\86Box.exe"
if not defined MEM set "MEM=64"
if not defined QMP_PORT set "QMP_PORT=4445"
if not defined VGA set "VGA=cirrus"
if not defined NIC set "NIC=ne2k_isa"
set "SHARE=%AURA_RUN%\win-share.img"
set "QEMU=%QEMU_DIR%\qemu-system-i386.exe"
set "QEMU_IMG=%QEMU_DIR%\qemu-img.exe"

set "CMD=%~1"
if /i "%CMD%"=="install" goto :install
if /i "%CMD%"=="boot" goto :boot
if /i "%CMD%"=="change" goto :change
if /i "%CMD%"=="eject" goto :eject
if /i "%CMD%"=="shot" goto :shot
if /i "%CMD%"=="reset" goto :reset
if /i "%CMD%"=="key" goto :key
if /i "%CMD%"=="push" goto :push
if /i "%CMD%"=="patch9x" goto :patch9x
if /i "%CMD%"=="stop" goto :stop
if /i "%CMD%"=="86box" goto :box86
if /i "%CMD%"=="list" goto :list
echo usage: tools\win-guest.cmd COMMAND
echo   install OS          boot OS's setup in QEMU, in a window
echo   boot OS             boot the installed OS in QEMU
echo   change DRIVE FILE   put FILE in the floppy or cd drive
echo   eject DRIVE         empty the floppy or cd drive
echo   patch9x OS [WINDIR] patch Windows 9x on OS's disk with patcher9x
echo   reset               restart the running guest
echo   key [COMBO]         press keys in the guest (default ctrl-alt-delete)
echo   push FILE...        make run\win-share.img, the guest's D: at next boot
echo   shot FILE.png       a screenshot of the running guest
echo   stop                quit QEMU (shut Windows down first)
echo   86box OS            make disks\86Box\OS if missing, start 86Box
echo   list                the systems and their media
echo OS is win95, nt351 or nt4.
exit /b 2

rem ---- install ----
:install
if "%~2"=="" goto :usage_os
set "OS=%~2"
call :media "%OS%" || exit /b 1
if not exist "%AURA_MEDIA%\%CD%" (echo win-guest: missing %AURA_MEDIA%\%CD% 1>&2 & exit /b 1)
if defined FD if not exist "%AURA_MEDIA%\%FD%" (echo win-guest: missing %AURA_MEDIA%\%FD% 1>&2 & exit /b 1)
set "DISK=%AURA_DISKS%\%OS%.qcow2"
if exist "%DISK%" goto :install_have_disk
if not exist "%QEMU_IMG%" (echo win-guest: missing %QEMU_IMG% 1>&2 & exit /b 1)
"%QEMU_IMG%" create -q -f qcow2 "%DISK%" 2000M || exit /b 1
echo made %DISK% (2000 MB)
goto :install_start
:install_have_disk
echo continuing on %DISK%
:install_start
set "SETUP=1"
call :qemu_start || exit /b 1
goto :steps_%OS%

:steps_win95
echo Windows 95: its boot floppy is in (the CD drive is R:), win95a.iso in it.
echo   1. FDISK: one primary partition. Restart: tools\win-guest.cmd reset
echo   2. FORMAT C: /S, then R:\SETUP
echo   3. When setup asks to restart, before clicking Finish:
echo        tools\win-guest.cmd change floppy FIX95CPU.IMA
echo      then Finish. FIX95CPU boots: press SPACE, N (no README), SPACE to
echo      patch, SPACE to restart, and at once:
echo        tools\win-guest.cmd eject floppy
echo      Patching after the IOS or NDIS "Windows protection error" works
echo      too: put the floppy in and run tools\win-guest.cmd reset.
echo   Network: NE2000 compatible, I/O 300, IRQ 10.
exit /b 0

:steps_nt351
echo Windows NT 3.51: setup disk 1 is in, wnt351.iso in the CD drive.
echo   When setup asks for disk 2 or 3:
echo     tools\win-guest.cmd change floppy WindowsNT_3.51_Disk2.img
echo     tools\win-guest.cmd change floppy WindowsNT_3.51_Disk3.img
echo   Choose FAT or NTFS for C: as you like (2000 MB fits either).
echo   When setup asks to remove the floppy and restart:
echo     tools\win-guest.cmd eject floppy
echo   Network: NE2000 compatible, I/O 300, IRQ 10.
echo   Afterwards, Service Pack 5: tools\win-guest.cmd change cd nt351sp5.iso
exit /b 0

:steps_nt4
echo Windows NT 4.0: booting wnt4.iso. Afterwards, Service Pack 6a:
echo   tools\win-guest.cmd change cd NT4SP6a.iso
exit /b 0

rem ---- boot ----
:boot
if "%~2"=="" goto :usage_os
set "OS=%~2"
call :media "%OS%" || exit /b 1
set "DISK=%AURA_DISKS%\%OS%.qcow2"
if not exist "%DISK%" (echo win-guest: missing %DISK% 1>&2 & exit /b 1)
set "SETUP=0"
call :qemu_start
exit /b %errorlevel%

rem ---- change, eject, shot, stop ----
:change
call :drive "%~2" || exit /b 1
if "%~3"=="" (echo usage: change floppy^|cd FILE 1>&2 & exit /b 2)
set "F="
if exist "%~3" for %%F in ("%~3") do set "F=%%~fF"
if not defined F if exist "%AURA_MEDIA%\%~3" set "F=%AURA_MEDIA%\%~3"
if not defined F (echo win-guest: no file %~3 1>&2 & exit /b 1)
set "FJ=%F:\=/%"
set "QMP_CMD={"execute":"blockdev-change-medium","arguments":{"id":"%DRIVE%","filename":"%FJ%","format":"raw","read-only-mode":"read-only"}}"
call :qmp || exit /b 1
echo %~2: %~nx3
exit /b 0

:eject
call :drive "%~2" || exit /b 1
set "QMP_CMD={"execute":"eject","arguments":{"id":"%DRIVE%","force":true}}"
call :qmp || exit /b 1
echo %~2: empty
exit /b 0

:shot
if "%~2"=="" (echo usage: shot FILE.png 1>&2 & exit /b 2)
for %%F in ("%~2") do (
  if not exist "%%~dpF" mkdir "%%~dpF"
  set "SHOT=%%~fF"
)
set "SJ=%SHOT:\=/%"
set "QMP_CMD={"execute":"screendump","arguments":{"filename":"%SJ%","format":"png"}}"
call :qmp || exit /b 1
echo %SHOT%
exit /b 0

:patch9x
if "%~2"=="" goto :usage_os
set "OS=%~2"
call :media "%OS%" || exit /b 1
set "DISK=%AURA_DISKS%\%OS%.qcow2"
if not exist "%DISK%" (echo win-guest: missing %DISK% 1>&2 & exit /b 1)
set "QMP_CMD={"execute":"query-status"}"
call :qmp && (echo win-guest: a guest is running: shut Windows down, then tools\win-guest.cmd stop 1>&2 & exit /b 1)
set "P9WIN=%~3"
if not defined P9WIN set "P9WIN=C:\WINDOWS\SYSTEM"
set "P9SRC="
for %%F in ("%AURA_MEDIA%\patcher9x-*-boot.img") do set "P9SRC=%%~fF"
if not defined P9SRC (echo win-guest: no patcher9x-*-boot.img in %AURA_MEDIA% 1>&2 & exit /b 1)
if not exist "%AURA_RUN%" mkdir "%AURA_RUN%"
set "P9IMG=%AURA_RUN%\patch9x-auto.img"
rem A copy of the floppy whose AUTOEXEC.BAT runs "patch9x -auto": the
rem new text fills AUTOEXEC.BAT's first cluster; only that cluster and
rem the file's size change (as autorun in tools/win-guest.sh).
powershell -NoProfile -Command "$ErrorActionPreference='Stop'; $d=[IO.File]::ReadAllBytes($env:P9SRC); $bps=[BitConverter]::ToUInt16($d,11); $spc=$d[13]; $res=[BitConverter]::ToUInt16($d,14); $nf=$d[16]; $nroot=[BitConverter]::ToUInt16($d,17); $spf=[BitConverter]::ToUInt16($d,22); $rs=($res+$nf*$spf)*$bps; $ds=$rs+$nroot*32; $t=\"@ECHO OFF`r`nSET PATH=A:\`r`nECHO Aura: patcher9x, default patch set, on $env:P9WIN`r`nPATCH9X -auto $env:P9WIN`r`nECHO.`r`nECHO Done. Now: win-guest stop, then win-guest boot $env:OS`r`n\"; $b=[Text.Encoding]::ASCII.GetBytes($t); $cl=$spc*$bps; if ($b.Length -gt $cl) { throw 'autorun: the text does not fit one cluster' }; for ($i=0; $i -lt $nroot; $i++) { $e=$rs+$i*32; if ($d[$e] -eq 0) { break }; if ([Text.Encoding]::ASCII.GetString($d,$e,11) -eq 'AUTOEXECBAT') { $c=[BitConverter]::ToUInt16($d,$e+26); $o=$ds+($c-2)*$cl; for ($k=0; $k -lt $cl; $k++) { $d[$o+$k]=0 }; [Array]::Copy($b,0,$d,$o,$b.Length); [Array]::Copy([BitConverter]::GetBytes([uint32]$b.Length),0,$d,$e+28,4); [IO.File]::WriteAllBytes($env:P9IMG,$d); exit 0 } }; throw 'autorun: no AUTOEXEC.BAT in the floppy root'" || exit /b 1
rem The CD drive starts empty, so the hard disk is C: (with the CD drive
rem as C:, PATCH9X.EXE stops with an invalid opcode, exception 06).
set "SETUP=0"
set "FDIMG=%P9IMG%"
call :qemu_start || exit /b 1
for %%F in ("%P9SRC%") do echo patcher9x runs (%%~nxF); when it says Done:
echo   tools\win-guest.cmd stop, then tools\win-guest.cmd boot %OS%
exit /b 0

:reset
set "QMP_CMD={"execute":"system_reset"}"
call :qmp || (echo win-guest: no guest is running 1>&2 & exit /b 1)
echo reset
exit /b 0

:key
set "COMBO=%~2"
if not defined COMBO set "COMBO=ctrl-alt-delete"
powershell -NoProfile -Command "$k=($env:COMBO -split '-' | ForEach-Object { '{\"type\":\"qcode\",\"data\":\"' + $_ + '\"}' }) -join ','; [Console]::Out.Write('{\"execute\":\"send-key\",\"arguments\":{\"keys\":[' + $k + ']}}')" > "%TEMP%\aura-qmp-key.txt"
set /p QMP_CMD=<"%TEMP%\aura-qmp-key.txt"
del "%TEMP%\aura-qmp-key.txt"
call :qmp || (echo win-guest: no guest is running, or QEMU refused the keys 1>&2 & exit /b 1)
echo pressed %COMBO%
exit /b 0

:push
if "%~2"=="" (echo usage: tools\win-guest.cmd push FILE... 1>&2 & exit /b 2)
set "QMP_CMD={"execute":"query-status"}"
call :qmp && (echo win-guest: a guest is running: shut Windows down, then tools\win-guest.cmd stop 1>&2 & exit /b 1)
if not exist "%AURA_RUN%" mkdir "%AURA_RUN%"
set "PY=python"
where py >nul 2>nul && set "PY=py -3"
shift
set "FILES="
:push_args
if "%~1"=="" goto :push_run
set FILES=%FILES% "%~1"
shift
goto :push_args
:push_run
%PY% -I "%REPO%\tools\fatimg.py" "%SHARE%" %FILES% || exit /b 1
echo tools\win-guest.cmd boot OS to see it as D:
exit /b 0

:stop
set "QMP_CMD={"execute":"quit"}"
call :qmp || (echo win-guest: no guest is running 1>&2 & exit /b 1)
exit /b 0

rem ---- 86Box ----
:box86
if "%~2"=="" goto :usage_os
set "OS=%~2"
call :media "%OS%" || exit /b 1
if not exist "%BOX86%" (echo win-guest: missing %BOX86% 1>&2 & exit /b 1)
set "DIR=%AURA_DISKS%\86Box\%OS%"
if exist "%DIR%\86box.cfg" goto :box86_run
if not exist "%DIR%" mkdir "%DIR%"
set "HDD=%DIR%\%OS%.img"
rem 4161 cylinders, 16 heads, 63 sectors: 2047 MB, a raw image.
if not exist "%HDD%" powershell -NoProfile -Command "$f=[IO.File]::Create($env:HDD); $f.SetLength(2147475456); $f.Close()" || exit /b 1
set "FDLINE="
if defined FD set "FDLINE=fdd_01_fn = %AURA_MEDIA%\%FD%"
rem A Pentium 133 on an ASUS P/I-P55T2P4 (430HX), S3 Trio64, NE2000 on
rem ISA, the board's own IDE; memory in kilobytes.
set /a MEMKB=MEM*1024
> "%DIR%\86box.cfg" (
  echo [General]
  echo confirm_exit = 0
  echo(
  echo [Machine]
  echo machine = p55t2p4
  echo cpu_family = pentium_p54c
  echo cpu_speed = 133333333
  echo cpu_multi = 2
  echo cpu_use_dynarec = 1
  echo fpu_type = internal
  echo mem_size = %MEMKB%
  echo time_sync = local
  echo(
  echo [Video]
  echo gfxcard = s3_trio64_pci
  echo(
  echo [Network]
  echo net_01_card = ne2k
  echo net_01_net_type = slirp
  echo(
  echo [Storage controllers]
  echo hdc_1 = internal
  echo(
  echo [Hard disks]
  echo hdd_01_parameters = 63, 16, 4161, 0, ide
  echo hdd_01_fn = %HDD%
  echo hdd_01_ide_channel = 0:0
  echo(
  echo [Floppy and CD-ROM drives]
  echo fdd_01_type = 35_2hd
  if defined FDLINE echo %FDLINE%
  echo cdrom_01_parameters = 1, atapi
  echo cdrom_01_ide_channel = 1:0
  echo cdrom_01_image_path = %AURA_MEDIA%\%CD%
)
echo made %DIR% (86box.cfg, %OS%.img)
:box86_run
start "" "%BOX86%" -P "%DIR%"
echo 86Box runs on %DIR%; check its Settings before the first boot
exit /b 0

rem ---- list ----
:list
for %%O in (win95 nt351 nt4) do call :list_one %%O
exit /b 0
:list_one
call :media "%~1"
set "HAVE=none"
if exist "%AURA_DISKS%\%~1.qcow2" set "HAVE=present"
if not defined FD set "FD=-"
echo %~1	CD %CD%	floppy %FD%	QEMU disk %HAVE%
exit /b 0

rem ---- helpers ----
:usage_os
echo usage: %CMD% win95^|nt351^|nt4 1>&2
exit /b 2

rem The media of each system: CD and floppy (FD empty when none).
:media
set "CD=" & set "FD="
if /i "%~1"=="win95" (set "CD=win95b.iso" & set "FD=Windows95b.img" & exit /b 0)
if /i "%~1"=="nt351" (set "CD=NTWKS351_UPD.iso" & exit /b 0)
if /i "%~1"=="nt4" (set "CD=wnt4.iso" & exit /b 0)
echo win-guest: unknown OS '%~1': use win95, nt351 or nt4 1>&2
exit /b 1

:drive
set "DRIVE="
if /i "%~1"=="floppy" set "DRIVE=fd"
if /i "%~1"=="cd" set "DRIVE=cd"
if not defined DRIVE (echo win-guest: the drive is floppy or cd 1>&2 & exit /b 2)
exit /b 0

rem One QMP command (QMP_CMD) after the handshake. Fails when no guest
rem listens on QMP_PORT or QEMU answers with an error.
:qmp
powershell -NoProfile -Command "$ErrorActionPreference='Stop'; $c=New-Object Net.Sockets.TcpClient('127.0.0.1',[int]$env:QMP_PORT); $s=$c.GetStream(); $s.ReadTimeout=5000; $r=New-Object IO.StreamReader($s); $w=New-Object IO.StreamWriter($s); $w.AutoFlush=$true; function Get-Reply { while ($true) { $l=$r.ReadLine(); if ($l -eq $null) { return $null }; $m=$l | ConvertFrom-Json; if (-not $m.event) { return $m } } }; $null=Get-Reply; foreach ($x in @('{\"execute\":\"qmp_capabilities\"}', $env:QMP_CMD)) { $w.WriteLine($x); try { $m=Get-Reply } catch { $m=$null }; if ($m -and $m.error) { [Console]::Error.WriteLine('QEMU: ' + $m.error.desc); exit 1 } }; $c.Close()" 2>nul
if errorlevel 1 exit /b 1
exit /b 0

rem QEMU's machine (see tools/win-guest.sh): a Pentium on an i440FX board,
rem Cirrus VGA (VGA), an ISA NE2000 at I/O 300 (NIC, NE2K_IRQ), the clock in
rem local time, and run\win-share.img (push) as a second disk outside setup.
rem Boot order per device (bootindex: floppy, hard disk, CD): any -boot
rem option crashes the QEMU 11.1.92 snapshot. Drives are fd, hd and cd.
:qemu_start
if not exist "%QEMU%" (echo win-guest: missing %QEMU% 1>&2 & exit /b 1)
set "QMP_CMD={"execute":"query-status"}"
call :qmp && (echo win-guest: a guest is already running ^(tools\win-guest.cmd stop^) 1>&2 & exit /b 1)
if not exist "%AURA_RUN%" mkdir "%AURA_RUN%"
set "DJ=%DISK:\=/%"
set "CDD=if=none,id=cd0,media=cdrom"
set "FDD=if=none,id=fd0"
if not "%SETUP%"=="1" goto :qemu_args
set "IC=%ICOUNT%"
if /i "%IC%"=="off" set "IC="
set "ICARG="
if defined IC set "ICARG=-icount %IC%"
set "CJ=%AURA_MEDIA%\%CD%"
set "CDD=%CDD%,file=%CJ:\=/%,format=raw,readonly=on"
if not defined FD goto :qemu_args
set "FJ=%AURA_MEDIA%\%FD%"
set "FDD=%FDD%,file=%FJ:\=/%,format=raw,readonly=on"
:qemu_args
if defined FDIMG set "FJ=%FDIMG%"
if defined FDIMG set "FDD=if=none,id=fd0,file=%FJ:\=/%,format=raw,readonly=on"
set "QCPU=%CPU%"
if not defined QCPU set "QCPU=pentium"
set "IRQ=%NE2K_IRQ%"
if not defined IRQ (if /i "%OS%"=="nt351" (set "IRQ=3") else (set "IRQ=10"))
set "NICDEV=%NIC%,netdev=n0"
if /i "%NIC%"=="ne2k_isa" set "NICDEV=ne2k_isa,netdev=n0,iobase=0x300,irq=%IRQ%"
set "SHAREARG="
set "SJ=%SHARE:\=/%"
if not "%SETUP%"=="1" if exist "%SHARE%" set "SHAREARG=-drive if=none,id=sh0,file=%SJ%,format=raw -device ide-hd,id=sh,drive=sh0,bus=ide.1,unit=1"
start "Aura %OS%" /b "%QEMU%" -name "Aura %OS%" -M pc,hpet=off -cpu %QCPU% -m %MEM% ^
  -vga %VGA% -rtc base=localtime ^
  -drive "if=none,id=hd0,file=%DJ%,format=qcow2" ^
  -device ide-hd,id=hd,drive=hd0,bus=ide.0,unit=0,bootindex=1 ^
  -drive "%CDD%" -device ide-cd,id=cd,drive=cd0,bus=ide.1,unit=0,bootindex=2 ^
  -global isa-fdc.bootindexA=0 ^
  -drive "%FDD%" -device floppy,id=fd,drive=fd0,unit=0 ^
  -netdev user,id=n0 -device %NICDEV% %SHAREARG% ^
  -qmp tcp:127.0.0.1:%QMP_PORT%,server=on,wait=off %ICARG% %QEMU_EXTRA% > "%AURA_RUN%\win-qemu.log" 2>&1
ping -n 3 127.0.0.1 > nul
set "QMP_CMD={"execute":"query-status"}"
call :qmp || (type "%AURA_RUN%\win-qemu.log" 1>&2 & echo win-guest: QEMU did not start 1>&2 & exit /b 1)
echo QEMU runs (%OS%, %MEM% MB %ICARG%); log: %AURA_RUN%\win-qemu.log
exit /b 0
