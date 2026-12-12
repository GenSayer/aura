# Aura for Windows NT 4.0 on alpha (docs/win32.md, "To build for NT on RISC").
#
# -mtaso makes 32-bit pointers and objects of machine type 0x184, the only
# kind NT 3.51 and 4.0 know (without it Clang writes the 64-bit 0x284).
# The processor is a 21264 (EV6): for every earlier model this Clang loops
# for ever on some floating-point code, and for this one it uses the 21264's
# moves between integer and floating-point registers (docs/win32.md).
#
# msvc12.0 in the target: later ones write unwind tables that NT 4.0
# cannot read.
set(AURA_NT_ARCH alpha)
set(AURA_NT_TRIPLE alpha-pc-windows-msvc12.0)
set(AURA_NT_FLAGS "-mtaso -mcpu=ev6")
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
