#!/bin/sh
# The Windows test machines for the Win32 port (docs/win32.md, "Test
# machines"): installing them in QEMU, changing their floppies and CDs,
# and setting up the same systems in 86Box. Runs in Git Bash on Windows.
#
# Usage:
#   tools/win-guest.sh install OS      boot OS's setup in QEMU, in a window
#   tools/win-guest.sh boot OS         boot the installed OS in QEMU, in a window
#   tools/win-guest.sh change DRIVE FILE
#                                      put FILE in the running QEMU guest's
#                                      floppy (DRIVE floppy) or CD (DRIVE cd);
#                                      FILE is a path or a name in disks/media
#   tools/win-guest.sh eject DRIVE     empty the floppy or CD drive
#   tools/win-guest.sh patch9x OS [WINDIR]
#                                      patch Windows 9x on OS's disk with
#                                      patcher9x (default set; WINDIR, the
#                                      system folder, default C:\WINDOWS\SYSTEM):
#                                      with the guest shut down, boots its
#                                      floppy, made to run "patch9x -auto"
#   tools/win-guest.sh reset           restart the running QEMU guest (the
#                                      reset button)
#   tools/win-guest.sh key [COMBO]     press keys in the running QEMU guest:
#                                      QEMU key names joined by "-" (default
#                                      ctrl-alt-delete, which the Windows host
#                                      keeps from the QEMU window, for NT's
#                                      logon)
#   tools/win-guest.sh push FILE...    with no guest running, make
#                                      run/win-share.img, a FAT16 disk with
#                                      long names holding FILEs and folders
#                                      (tools/fatimg.py), which "boot" attaches
#                                      as a second hard disk (D:); copy from it
#                                      inside the guest. Each push replaces it,
#                                      and what the guest writes there is lost
#   tools/win-guest.sh shot FILE.png   a screenshot of the running QEMU guest
#   tools/win-guest.sh stop            quit the running QEMU guest (no shutdown:
#                                      shut Windows down first)
#   tools/win-guest.sh 86box OS        make disks/86Box/OS (if missing) and
#                                      start 86Box on it
#   tools/win-guest.sh list            the systems and their media
#
# OS is one of:
#   win95   Windows 95 retail (4.00.950), win95a.iso, from its own boot
#           floppy (it has the CD-ROM drivers)
#   nt351   Windows NT 3.51 Workstation, the three setup floppies and
#           wnt351.iso; Service Pack 5 afterwards from nt351sp5.iso
#   nt4     Windows NT 4.0 Workstation, wnt4.iso (bootable); SP6a afterwards
#           from NT4SP6a.iso
#
# QEMU writes to the base image disks/OS.qcow2 while installing and with
# "boot": those are the only commands that change a base image. It is
# made (2000 MB, under FAT16's limit) the first time and kept after that,
# so setup's reboots continue on the same disk; nothing here deletes it.
#
# Settings (environment): MEM megabytes of memory (default 64), QEMU_DIR
# (default disks/tools/qemu), BOX86 (default disks/tools/86Box/86Box.exe),
# QMP_PORT the port "change", "eject" and "stop" use (default 4445),
# QEMU_EXTRA more QEMU arguments (QEMU_EXTRA="-display none" to run
# without a window), AURA_MEDIA the media folder (default disks/media),
# ICOUNT a QEMU -icount value (shift=2,align=off,sleep=on is about
# 250 MHz) to slow the emulated processor; none by default, as it makes
# QEMU many times slower. Windows 95 fails on fast processors (IOS above
# about 350 MHz, NDIS above 2.1 GHz: "Windows protection error"); the
# fix is FIX95CPU from its floppy (disks/media/FIX95CPU.IMA), not a
# slower processor. CPU the QEMU processor model (default pentium,
# Aura's minimum, so P6 instructions in a build fault). VGA the QEMU
# display card (default cirrus; std, the Bochs VBE card, for a VESA
# driver such as VBEMP). NIC the network card (default ne2k_isa; pcnet
# and rtl8139 are PCI cards) and NE2K_IRQ the ISA NE2000's interrupt
# (default 3, NT 3.51 setup's NE2000 default, on nt351; 10 elsewhere),
# always at port 0x300.
set -eu

repo=$(cd "$(dirname "$0")/.." && pwd)
disks=${AURA_DISKS:-$repo/disks}
media=${AURA_MEDIA:-$disks/media}
run=${AURA_RUN:-$repo/run}
QEMU_DIR=${QEMU_DIR:-$disks/tools/qemu}
QEMU=$QEMU_DIR/qemu-system-i386.exe
QEMU_IMG=$QEMU_DIR/qemu-img.exe
BOX86=${BOX86:-$disks/tools/86Box/86Box.exe}
MEM=${MEM:-64}
VGA=${VGA:-cirrus}
NIC=${NIC:-ne2k_isa}
share=$run/win-share.img
QMP_PORT=${QMP_PORT:-4445}
# QEMU and 86Box are Windows programs: hand them Windows paths, and keep
# Git Bash from rewriting arguments.
export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'
win() { cygpath -m "$1"; }
winb() { cygpath -w "$1"; }

die() { echo "win-guest: $*" >&2; exit 1; }
need() { [ -f "$1" ] || die "missing $1"; }

# The media of each system: CD, floppy (or none), what boots first.
os_media() {
  case "$1" in
    win95) cd=win95a.iso; fd=Windows95a.img ;;
    nt351) cd=wnt351.iso; fd=WindowsNT_3.51_Disk1.img ;;
    nt4)   cd=wnt4.iso;   fd= ;;
    *) die "unknown OS '$1': use win95, nt351 or nt4" ;;
  esac
}

resolve() { # a path, or a file name in disks/media
  if [ -f "$1" ]; then echo "$1"; elif [ -f "$media/$1" ]; then echo "$media/$1"; else die "no file $1"; fi
}

# Whether a guest answers on QMP_PORT (started by this script or by
# tools/win-guest.cmd, which keeps no pid file).
qemu_running() {
  qmp '{"execute":"query-status"}' 2>/dev/null
}

# QEMU's machine for every system: a Pentium on an i440FX board with an
# ISA NE2000 (drivers in Windows 95 and NT 3.51 alike), the clock in local
# time as Windows expects, no HPET. The boot order is set per device
# (bootindex: floppy, hard disk, CD), not with -boot, which crashes the
# QEMU 11.1.92 snapshot in disks/tools/qemu. A floppy left in boots
# first; an empty or unformatted hard disk falls through to the CD.
# The drives are named fd, hd and cd for "change" and "eject".
qemu_start() { # OS with-setup-media(0/1)
  os=$1; setup=$2
  need "$QEMU"
  qemu_running && die "a guest is already running (tools/win-guest.sh stop)"
  mkdir -p "$run"
  disk=$disks/$os.qcow2
  # The CD and floppy drives exist even when empty, to take media later.
  cdd="if=none,id=cd0,media=cdrom"; fdd="if=none,id=fd0"
  if [ "$setup" = 1 ]; then
    os_media "$os"
    cdd="$cdd,file=$(win "$media/$cd"),format=raw,readonly=on"
    [ -z "$fd" ] || fdd="$fdd,file=$(win "$media/$fd"),format=raw,readonly=on"
  fi
  # FDIMG: a floppy to start with in place of the system's own.
  [ -z "${FDIMG:-}" ] || fdd="if=none,id=fd0,file=$(win "$FDIMG"),format=raw,readonly=on"
  set -- -name "Aura $os" -M pc,hpet=off -cpu "${CPU:-pentium}" -m "$MEM" \
    -vga "$VGA" -rtc base=localtime \
    -drive "if=none,id=hd0,file=$(win "$disk"),format=qcow2" \
    -device ide-hd,id=hd,drive=hd0,bus=ide.0,unit=0,bootindex=1 \
    -drive "$cdd" -device ide-cd,id=cd,drive=cd0,bus=ide.1,unit=0,bootindex=2 \
    -global isa-fdc.bootindexA=0 \
    -drive "$fdd" -device floppy,id=fd,drive=fd0,unit=0 \
    -netdev user,id=n0 -device "$(nic_device "$os")" \
    -qmp "tcp:127.0.0.1:$QMP_PORT,server=on,wait=off"
  # The shared disk (push), when there is one, outside setup: the
  # secondary IDE channel's second drive. (QEMU's fat: folders do not
  # work here: IDE disks cannot be read-only, and snapshot=on over one
  # hangs this QEMU.)
  if [ "$setup" = 0 ] && [ -f "$share" ]; then
    set -- "$@" -drive "if=none,id=sh0,file=$(win "$share"),format=raw" \
      -device ide-hd,id=sh,drive=sh0,bus=ide.1,unit=1
  fi
  ic=${ICOUNT:-}
  [ "$ic" != off ] || ic=
  [ -z "$ic" ] || set -- "$@" -icount "$ic"
  # shellcheck disable=SC2086 # QEMU_EXTRA is a list of arguments
  set -- "$@" ${QEMU_EXTRA:-}
  "$QEMU" "$@" > "$run/win-qemu.log" 2>&1 &
  sleep 2
  qemu_running || { grep -v 'MCP is off' "$run/win-qemu.log" >&2; die "QEMU did not start"; }
  echo "QEMU runs ($os, $MEM MB${ic:+, -icount $ic}); log: $run/win-qemu.log"
}

# The network card's -device value. The ISA NE2000 is at 0x300; its
# interrupt is NT 3.51 setup's default there (3, free on QEMU's pc board,
# which has no COM2), and 10, as Windows 95 was installed with, elsewhere.
nic_device() { # OS
  case "$NIC" in
    ne2k_isa)
      irq=${NE2K_IRQ:-}
      [ -n "$irq" ] || { [ "$1" = nt351 ] && irq=3 || irq=10; }
      echo "ne2k_isa,netdev=n0,iobase=0x300,irq=$irq" ;;
    *) echo "$NIC,netdev=n0" ;;
  esac
}

qmp() { # one QMP command (JSON), after the handshake
  command -v python3 >/dev/null || die "python3 is needed to talk to QEMU"
  python3 -I - "$QMP_PORT" "$1" <<'EOF'
import json, socket, sys
s = socket.create_connection(("127.0.0.1", int(sys.argv[1])), timeout=5)
f = s.makefile("rw")
def reply():
    while True:
        m = json.loads(f.readline())
        if "event" not in m:
            return m
reply()  # greeting
for cmd in ('{"execute":"qmp_capabilities"}', sys.argv[2]):
    f.write(cmd + "\n"); f.flush()
    r = reply()
    if "error" in r:
        sys.exit("QEMU: " + r["error"]["desc"])
EOF
}

# A copy of a FAT12 boot floppy whose AUTOEXEC.BAT is replaced by TEXT.
# The new text goes into AUTOEXEC.BAT's first cluster, so it must fit
# one cluster; only that cluster and the file's size change.
autorun() { # SRC DEST TEXT
  python3 -I - "$1" "$2" "$3" <<'EOF'
import struct, sys
src, dst, text = sys.argv[1], sys.argv[2], sys.argv[3]
d = bytearray(open(src, "rb").read())
bps, spc, res, nf, nroot = struct.unpack("<HBHBH", d[11:19])
spf = struct.unpack("<H", d[22:24])[0]
rs = (res + nf * spf) * bps
ds = rs + nroot * 32
body = (text.replace("\r\n", "\n").replace("\n", "\r\n") + "\r\n").encode("ascii")
if len(body) > spc * bps:
    sys.exit("autorun: the text does not fit one cluster")
for i in range(nroot):
    e = rs + i * 32
    if d[e] == 0:
        break
    if bytes(d[e:e + 11]) == b"AUTOEXECBAT":
        c = struct.unpack("<H", d[e + 26:e + 28])[0]
        o = ds + (c - 2) * spc * bps
        d[o:o + spc * bps] = body.ljust(spc * bps, b"\x00")
        d[e + 28:e + 32] = struct.pack("<I", len(body))
        open(dst, "wb").write(d)
        sys.exit(0)
sys.exit("autorun: no AUTOEXEC.BAT in the root of " + src)
EOF
}

drive_id() {
  case "$1" in
    floppy) echo fd ;;
    cd) echo cd ;;
    *) die "drive is floppy or cd" ;;
  esac
}

# 86Box: one folder per system with its 86box.cfg and hard disk.
box86_make() {
  os=$1; dir=$disks/86Box/$os
  os_media "$os"
  [ -f "$dir/86box.cfg" ] && return 0
  mkdir -p "$dir"
  # 4161 cylinders, 16 heads, 63 sectors: 2047 MB, a raw image.
  hdd=$dir/$os.img
  [ -f "$hdd" ] || truncate -s $((4161 * 16 * 63 * 512)) "$hdd"
  fdline=
  [ -n "$fd" ] && fdline="fdd_01_fn = $(winb "$media/$fd")"
  # A Pentium 133 on an ASUS P/I-P55T2P4 (430HX), S3 Trio64, NE2000 on
  # ISA, the board's own IDE; memory in kilobytes.
  cat > "$dir/86box.cfg" <<EOF
[General]
confirm_exit = 0

[Machine]
machine = p55t2p4
cpu_family = pentium_p54c
cpu_speed = 133333333
cpu_multi = 2
cpu_use_dynarec = 1
fpu_type = internal
mem_size = $((MEM * 1024))
time_sync = local

[Video]
gfxcard = s3_trio64_pci

[Network]
net_01_card = ne2k
net_01_net_type = slirp

[Storage controllers]
hdc_1 = internal

[Hard disks]
hdd_01_parameters = 63, 16, 4161, 0, ide
hdd_01_fn = $(winb "$hdd")
hdd_01_ide_channel = 0:0

[Floppy and CD-ROM drives]
fdd_01_type = 35_2hd
$fdline
cdrom_01_parameters = 1, atapi
cdrom_01_ide_channel = 1:0
cdrom_01_image_path = $(winb "$media/$cd")
EOF
  echo "made $dir (86box.cfg, $os.img)"
}

cmd=${1:-}
case "$cmd" in
  install)
    [ $# -eq 2 ] || die "usage: install OS"
    os=$2; os_media "$os"
    need "$media/$cd"; [ -z "$fd" ] || need "$media/$fd"
    disk=$disks/$os.qcow2
    if [ ! -f "$disk" ]; then
      need "$QEMU_IMG"
      "$QEMU_IMG" create -q -f qcow2 "$(win "$disk")" 2000M
      echo "made $disk (2000 MB)"
    else
      echo "continuing on $disk"
    fi
    qemu_start "$os" 1
    case "$os" in
      win95) cat <<EOF
Windows 95: its boot floppy is in (the CD drive is R:), win95a.iso in it.
  1. FDISK: one primary partition. Restart: tools/win-guest.sh reset
  2. FORMAT C: /S, then R:\SETUP
  3. When setup asks to restart, before clicking Finish:
       tools/win-guest.sh change floppy FIX95CPU.IMA
     then Finish. FIX95CPU boots: press SPACE, N (no README), SPACE to
     patch, SPACE to restart, and at once:
       tools/win-guest.sh eject floppy
     (Patching after the IOS or NDIS "Windows protection error" works
     too: put the floppy in and run tools/win-guest.sh reset.)
  Network: NE2000 compatible, I/O 300, IRQ 10.
EOF
        ;;
      nt351) cat <<EOF
Windows NT 3.51: setup disk 1 is in, wnt351.iso in the CD drive.
  When setup asks for disk 2 or 3:
    tools/win-guest.sh change floppy WindowsNT_3.51_Disk2.img
    tools/win-guest.sh change floppy WindowsNT_3.51_Disk3.img
  Choose FAT or NTFS for C: as you like (2000 MB fits either).
  When setup asks to remove the floppy and restart:
    tools/win-guest.sh eject floppy
  Network: NE2000 compatible, I/O 300, IRQ 10.
  Afterwards, Service Pack 5: tools/win-guest.sh change cd nt351sp5.iso
EOF
        ;;
      nt4) cat <<EOF
Windows NT 4.0: booting wnt4.iso. Afterwards, Service Pack 6a:
  tools/win-guest.sh change cd NT4SP6a.iso
EOF
        ;;
    esac
    ;;
  boot)
    [ $# -eq 2 ] || die "usage: boot OS"
    os_media "$2"; need "$disks/$2.qcow2"
    qemu_start "$2" 0
    ;;
  change)
    [ $# -eq 3 ] || die "usage: change floppy|cd FILE"
    id=$(drive_id "$2"); f=$(resolve "$3")
    fmt=raw
    qmp "{\"execute\":\"blockdev-change-medium\",\"arguments\":{\"id\":\"$id\",\"filename\":\"$(win "$f")\",\"format\":\"$fmt\",\"read-only-mode\":\"read-only\"}}"
    echo "$2: $(basename "$f")"
    ;;
  eject)
    [ $# -eq 2 ] || die "usage: eject floppy|cd"
    id=$(drive_id "$2")
    qmp "{\"execute\":\"eject\",\"arguments\":{\"id\":\"$id\",\"force\":true}}"
    echo "$2: empty"
    ;;
  patch9x)
    [ $# -ge 2 ] && [ $# -le 3 ] || die "usage: patch9x OS [WINDIR]"
    os=$2; windir=${3:-'C:\WINDOWS\SYSTEM'}
    os_media "$os"; need "$disks/$os.qcow2"
    qemu_running && die "a guest is running: shut Windows down, then tools/win-guest.sh stop"
    src=$(ls "$media"/patcher9x-*-boot.img 2>/dev/null | tail -1)
    [ -n "$src" ] || die "no patcher9x-*-boot.img in $media"
    mkdir -p "$run"
    img=$run/patch9x-auto.img
    autorun "$src" "$img" "@ECHO OFF
SET PATH=A:\\
ECHO Aura: patcher9x, default patch set, on $windir
PATCH9X -auto $windir
ECHO.
ECHO Done. Now: win-guest stop, then win-guest boot $os"
    # The CD drive starts empty, so the hard disk is C:. (With an empty
    # hard disk FreeDOS makes the CD drive C:, and PATCH9X.EXE stops
    # with an invalid opcode, exception 06.)
    FDIMG=$img qemu_start "$os" 0
    echo "patcher9x runs ($(basename "$src")); when it says Done:"
    echo "  tools/win-guest.sh stop; tools/win-guest.sh boot $os"
    ;;
  reset)
    qmp '{"execute":"system_reset"}'
    echo "reset"
    ;;
  key)
    [ $# -le 2 ] || die "usage: key [COMBO]"
    keys=$(echo "${2:-ctrl-alt-delete}" | sed 's/[^-]*/{"type":"qcode","data":"&"}/g; s/}-{/},{/g')
    qmp "{\"execute\":\"send-key\",\"arguments\":{\"keys\":[$keys]}}"
    echo "pressed ${2:-ctrl-alt-delete}"
    ;;
  push)
    [ $# -ge 2 ] || die "usage: push FILE..."
    qemu_running && die "a guest is running: the shared disk is read when QEMU starts; shut Windows down, then tools/win-guest.sh stop"
    shift
    for f in "$@"; do [ -e "$f" ] || die "no file $f"; done
    mkdir -p "$run"
    python3 -I "$repo/tools/fatimg.py" "$share" "$@"
    echo "tools/win-guest.sh boot OS to see it as D:"
    ;;
  shot)
    [ $# -eq 2 ] || die "usage: shot FILE.png"
    mkdir -p "$(dirname "$2")"
    qmp "{\"execute\":\"screendump\",\"arguments\":{\"filename\":\"$(win "$(cd "$(dirname "$2")" && pwd)/$(basename "$2")")\",\"format\":\"png\"}}"
    echo "$2"
    ;;
  stop)
    qemu_running || die "no guest is running"
    qmp '{"execute":"quit"}' 2>/dev/null || true
    ;;
  86box)
    [ $# -eq 2 ] || die "usage: 86box OS"
    need "$BOX86"
    box86_make "$2"
    "$BOX86" -P "$(winb "$disks/86Box/$2")" > /dev/null 2>&1 &
    echo "86Box runs on disks/86Box/$2; check its Settings before the first boot"
    ;;
  list)
    for os in win95 nt351 nt4; do
      os_media "$os"
      printf '%-6s CD %-12s floppy %-26s QEMU disk %s\n' "$os" "$cd" "${fd:--}" \
        "$( [ -f "$disks/$os.qcow2" ] && echo present || echo none )"
    done
    ;;
  *)
    sed -n '2,40p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
    ;;
esac
