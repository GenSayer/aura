# Aura for Windows NT 4.0 on Alpha (docs/win32.md, "To build for NT on RISC").
#
# The 32-bit target (objects of machine type 0x184, the only kind NT 3.51
# and 4.0 know; 64-bit Windows is cmake/winnt-alpha64.toolchain.cmake).
# msvc12.0 in the target: later ones write unwind tables that NT 4.0
# cannot read.
#
# For the 21064 (EV4), so the program runs on every Alpha NT ran on. That
# processor has no byte or word stores: each becomes a read-modify-write
# of its quadword. Clang release 20261218.1 (commit 1563517) is the first
# that keeps them apart; after the link tools/check-alpha-rmw.py checks
# that none can be lost.
#
# fmod stays a call to crtdll's: as a builtin, Clang expands it on Alpha
# with fma, which crtdll lacks.
set(AURA_NT_ARCH alpha)
set(AURA_NT_TRIPLE alpha-pc-windows-msvc12.0)
set(AURA_NT_FLAGS "-mcpu=ev4 -fno-builtin-fmod -fno-builtin-fmodf")
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
