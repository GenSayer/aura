# Aura for Windows NT 4.0 on ppc (docs/win32.md, "To build for NT on RISC").
#
# The PowerPC 601 is the oldest processor NT runs on.
#
# msvc12.0 in the target: later ones write unwind tables that NT 4.0
# cannot read.
set(AURA_NT_ARCH ppc)
set(AURA_NT_TRIPLE powerpcle-pc-windows-msvc12.0)
set(AURA_NT_FLAGS "-mcpu=601")
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
