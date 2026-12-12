# Aura for Windows NT 4.0 on mips (docs/win32.md, "To build for NT on RISC").
#
# MIPS II, which every processor NT runs on has (R4000 and later).
#
# msvc12.0 in the target: later ones write unwind tables that NT 4.0
# cannot read.
set(AURA_NT_ARCH mips)
set(AURA_NT_TRIPLE mipsel-pc-windows-msvc12.0)
set(AURA_NT_FLAGS "-march=mips2")
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
