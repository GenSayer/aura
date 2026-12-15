# Aura for 64-bit Windows on Itanium (IA-64): Windows XP 64-Bit Edition
# and Windows Server 2003 and 2008 for Itanium-based systems (docs/win32.md,
# "To build for Itanium").
#
# As for 32-bit ARM (cmake/win32-arm.toolchain.cmake), this build goes the
# way of the NT RISC builds (cmake/winnt-risc.cmake): Clang and lld-link
# from comp/built-x64-RelWithDebInfo, which has an IA-64 back end, the C
# headers and the C99 functions of src/platform/win32/nt_crt over the
# system's msvcrt.dll, and MinGW-w64's Windows headers, taken from the ARM64
# toolchain (AURA_ARM64, default comp/arm64; or AURA_MINGW_INCLUDE). Those
# headers still know IA-64 but for a few unwind types, which nt_crt's
# nt_ia64.h supplies, included before every file. The import libraries of
# the system's DLLs are made at configure time from that toolchain's lists
# of their exports (src/platform/win32/nt_crt/CMakeLists.txt).
#
# The image is version 5.1, XP 64-Bit Edition's (Version 2002), and
# relocatable, as 64-bit Windows wants.
set(AURA_NT_ARCH ia64)
set(AURA_NT_TRIPLE ia64-pc-windows-msvc)
set(AURA_NT_FLAGS "")
set(AURA_NT_CRT_DLL msvcrt)
set(AURA_NT_WINNT 0x0501)
set(AURA_NT_VERSION 5.01)
set(AURA_NT_RELOCATABLE ON)
get_filename_component(_aura_ia64_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT AURA_ARM64)
    set(AURA_ARM64 "${_aura_ia64_root}/comp/arm64")
endif()
if(NOT AURA_MINGW_INCLUDE)
    set(AURA_MINGW_INCLUDE "${AURA_ARM64}/aarch64-w64-mingw32/include")
endif()
set(AURA_NT_INCLUDE "${AURA_MINGW_INCLUDE}")
set(AURA_NT_LIBDIR "${CMAKE_BINARY_DIR}/ia64-implibs")
# No period SDK: the name only satisfies winnt-risc.cmake.
set(AURA_NT_SDK "${AURA_NT_LIBDIR}")
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
string(APPEND CMAKE_C_FLAGS_INIT " -DAU_NT_MINGW_HEADERS -DAU_NT_MSVCRT -include nt_ia64.h")
