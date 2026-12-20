# Aura for LiberNT on 64-bit RISC-V (docs/win32.md, "To build for RISC-V"),
# an experiment: no Windows runs on this processor.
#
# As for 64-bit Alpha without an SDK (cmake/winnt-alpha64.toolchain.cmake):
# Clang and lld-link, nt_crt over msvcrt.dll, MinGW-w64's headers, and
# import libraries from LiberNT's export lists (refs/imports/riscv64).
#
# -mabi=lp64: LiberNT passes floating point in integer registers, and Clang
# would pass it in floating-point ones, so that fmod and the like would
# get and give wrong values.
#
# -march=rv64g, without compressed instructions: with them, Clang
# 20261219.1 miscounts the prologue of some functions with a large frame
# and stops ("unwind codes describe 52 bytes").
#
# -fno-optimize-sibling-calls: the same Clang can keep the address of a
# function's last call in t1 and then, in a function with a frame over a
# page, overwrite t1 with the frame's size before it jumps there. The
# loader did so, and every page from the network ended Aura.
set(AURA_NT_ARCH riscv64)
set(AURA_NT_TRIPLE riscv64-pc-windows-msvc)
set(AURA_NT_FLAGS "-march=rv64g -mabi=lp64 -mcmodel=medany -fno-optimize-sibling-calls")
set(AURA_NT_CRT_DLL msvcrt)
set(AURA_NT_WINNT 0x0601)
set(AURA_NT_VERSION 6.02)
set(AURA_NT_RELOCATABLE ON)
set(AURA_NT_NO_SDK ON)
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
string(APPEND CMAKE_C_FLAGS_INIT " -DAU_NT_MSVCRT")
