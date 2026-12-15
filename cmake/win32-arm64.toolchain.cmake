# The Win32 port for Windows 10 and 11 on ARM64 (docs/win32.md, "To build
# for ARM"): MinGW-w64 GCC in comp/arm64 (aarch64-w64-mingw32).
# AURA_WIN32_CRT picks the C runtime (docs/win32.md, "The C runtime"): ucrt
# (the default, the Universal C Runtime, api-ms-win-crt-*, which Windows 10
# and 11 have built in; this toolchain's own default) or msvcrt
# (msvcrt.dll, which every Windows on ARM has too).
#
# To configure: cmake -S . -B build/win32-arm64 -G "MinGW Makefiles"
#     -DCMAKE_TOOLCHAIN_FILE=cmake/win32-arm64.toolchain.cmake
#
# AURA_ARM64 names the toolchain folder (default comp/arm64), AURA_HOST_CC
# the compiler for tools that run during the build (default
# comp/x64/bin/gcc.exe, else cc on the PATH). Unlike the x86 build, the
# image keeps the linker's ASLR and NX marks, and its OS and subsystem
# version is 6.2, the lowest Windows on ARM takes; there is no import
# check (every call Aura makes is in Windows 10).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_SYSTEM_VERSION 10.0)

get_filename_component(_aura_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT AURA_ARM64)
    set(AURA_ARM64 "${_aura_root}/comp/arm64")
endif()
set(AURA_ARM64 "${AURA_ARM64}" CACHE PATH "MinGW-w64 aarch64 toolchain folder")
if(NOT AURA_HOST_CC AND EXISTS "${_aura_root}/comp/x64/bin/gcc.exe")
    set(AURA_HOST_CC "${_aura_root}/comp/x64/bin/gcc.exe" CACHE FILEPATH "Host C compiler for build tools")
endif()

set(CMAKE_C_COMPILER "${AURA_ARM64}/bin/aarch64-w64-mingw32-gcc.exe")
set(CMAKE_RC_COMPILER "${AURA_ARM64}/bin/aarch64-w64-mingw32-windres.exe")
set(CMAKE_AR "${AURA_ARM64}/bin/aarch64-w64-mingw32-ar.exe" CACHE FILEPATH "")
set(CMAKE_RANLIB "${AURA_ARM64}/bin/aarch64-w64-mingw32-ranlib.exe" CACHE FILEPATH "")
set(CMAKE_OBJDUMP "${AURA_ARM64}/bin/aarch64-w64-mingw32-objdump.exe" CACHE FILEPATH "")
set(CMAKE_FIND_ROOT_PATH "${AURA_ARM64}/aarch64-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# C99 snprintf and printf from libmingwex, as for x86. No fused
# multiply-add: results must not differ from the other ports'.
# The headers at Windows XP's level: with Vista's, Mbed TLS calls ws2_32's
# inet_pton, and Aura links Winsock 1 (wsock32), as on x86. The headers
# mark callbacks __stdcall, which means nothing on ARM64: no warning.
if(NOT AURA_WIN32_CRT)
    set(AURA_WIN32_CRT ucrt)
endif()
set(AURA_WIN32_CRT "${AURA_WIN32_CRT}" CACHE STRING "C runtime DLL: ucrt or msvcrt")
set_property(CACHE AURA_WIN32_CRT PROPERTY STRINGS ucrt msvcrt)
if(NOT AURA_WIN32_CRT MATCHES "^(msvcrt|ucrt)$")
    message(FATAL_ERROR "AURA_WIN32_CRT must be ucrt or msvcrt, not ${AURA_WIN32_CRT}")
endif()
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES AURA_WIN32_CRT)
# The toolchain's plain msvcrt library is the UCRT; msvcrt-os is msvcrt.dll.
set(_aura_crt)
if(AURA_WIN32_CRT STREQUAL "msvcrt")
    set(_aura_crt " -mcrtdll=msvcrt-os")
endif()
set(CMAKE_C_FLAGS_INIT "-D__USE_MINGW_ANSI_STDIO=1 -D_WIN32_WINNT=0x0501 -ffp-contract=off -Wno-attributes${_aura_crt}")
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-static-libgcc${_aura_crt} -Wl,--major-os-version,6 -Wl,--minor-os-version,2 -Wl,--major-subsystem-version,6 -Wl,--minor-subsystem-version,2")
