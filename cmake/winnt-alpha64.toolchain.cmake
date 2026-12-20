# Aura for 64-bit Windows on Alpha, the unreleased Windows 2000 and Windows
# XP builds for it (docs/win32.md, "To build for 64-bit Alpha").
#
# As for NT on RISC (cmake/winnt-risc.cmake), with the Platform SDK that
# knows the processor (comp/AXP64_SDK, or AURA_NT_SDK), and nt_crt over the
# system's 64-bit msvcrt.dll. -DAURA_NT_NO_SDK=ON does without the SDK.
#
# For the 21164A (EV56), which has byte and word loads and stores: the
# system's own DLLs use them. fmod stays a call, as in
# cmake/winnt-alpha.toolchain.cmake.
set(AURA_NT_ARCH alpha64)
set(AURA_NT_TRIPLE alpha64-pc-windows-msvc12.0)
set(AURA_NT_FLAGS "-mcpu=ev56 -fno-builtin-fmod -fno-builtin-fmodf")
set(AURA_NT_CRT_DLL msvcrt)
set(AURA_NT_WINNT 0x0500)
set(AURA_NT_VERSION 5.0)
if(NOT AURA_NT_SDK AND NOT AURA_NT_NO_SDK)
    get_filename_component(AURA_NT_SDK "${CMAKE_CURRENT_LIST_DIR}/../comp/AXP64_SDK/MSSDK" ABSOLUTE)
endif()
set(AURA_NT_LIBDIR "${AURA_NT_SDK}/Lib/Win64")
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
string(APPEND CMAKE_C_FLAGS_INIT " -DAU_NT_MSVCRT")
