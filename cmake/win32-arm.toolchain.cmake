# Aura for Windows on 32-bit ARM (ARMv7, Thumb-2): Windows RT 8.x and
# Windows 10 on ARM (docs/win32.md, "To build for ARM").
#
# There is no MinGW-w64 toolchain for ARMv7 here, so this build goes the
# way of the NT RISC builds (cmake/winnt-risc.cmake): Clang and lld-link
# from comp/built-x64-RelWithDebInfo, the C headers and the C99 functions
# of src/platform/win32/nt_crt, over msvcrt.dll instead of crtdll.dll. The
# Windows headers are MinGW-w64's, which know ARM, taken from the ARM64
# toolchain (AURA_ARM64, default comp/arm64; or AURA_MINGW_INCLUDE); the
# import libraries of the system's DLLs are made at configure time from
# that toolchain's lists of their exports
# (src/platform/win32/nt_crt/CMakeLists.txt).
#
# Windows on ARM wants version 6.2 images with ASLR and NX.
set(AURA_NT_ARCH arm)
set(AURA_NT_TRIPLE thumbv7-pc-windows-msvc)
set(AURA_NT_FLAGS "-mcpu=cortex-a9 -mfpu=neon")
set(AURA_NT_CRT_DLL msvcrt)
set(AURA_NT_WINNT 0x0602)
set(AURA_NT_VERSION 6.02)
set(AURA_NT_RELOCATABLE ON)
get_filename_component(_aura_arm_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT AURA_ARM64)
    set(AURA_ARM64 "${_aura_arm_root}/comp/arm64")
endif()
if(NOT AURA_MINGW_INCLUDE)
    set(AURA_MINGW_INCLUDE "${AURA_ARM64}/aarch64-w64-mingw32/include")
endif()
set(AURA_NT_INCLUDE "${AURA_MINGW_INCLUDE}")
set(AURA_NT_LIBDIR "${CMAKE_BINARY_DIR}/arm-implibs")
# No period SDK: the name only satisfies winnt-risc.cmake.
set(AURA_NT_SDK "${AURA_NT_LIBDIR}")
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
string(APPEND CMAKE_C_FLAGS_INIT " -DAU_NT_MINGW_HEADERS -DAU_NT_MSVCRT")
