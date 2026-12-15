# The Win32 port for 64-bit Windows on AMD64 (x64) processors, Windows XP
# x64 Edition and later (docs/win32.md, "To build for AMD64"): MinGW-w64
# GCC in comp/x64 (x86_64-w64-mingw32). AURA_WIN32_CRT picks the C runtime
# (docs/win32.md, "The C runtime"): msvcrt (the default: msvcrt.dll, which
# every 64-bit Windows has) or ucrt (Windows 10, or Vista to 8.1 with the
# Universal C Runtime update).
#
# To configure: cmake -S . -B build/win32-amd64 -G "MinGW Makefiles"
#     -DCMAKE_TOOLCHAIN_FILE=cmake/win32-amd64.toolchain.cmake
#
# AURA_AMD64 names the toolchain folder (default comp/x64), AURA_HOST_CC
# the compiler for tools that run during the build (default
# comp/x64/bin/gcc.exe, else cc on the PATH). The image has ASLR and NX,
# and its OS and subsystem version is 5.2, XP x64's. The import check
# does not run: its lists are NT 3.51's, which never ran on AMD64.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
set(CMAKE_SYSTEM_VERSION 5.2)

get_filename_component(_aura_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT AURA_AMD64)
    set(AURA_AMD64 "${_aura_root}/comp/x64")
endif()
set(AURA_AMD64 "${AURA_AMD64}" CACHE PATH "MinGW-w64 x86_64 toolchain folder")
if(NOT AURA_HOST_CC AND EXISTS "${_aura_root}/comp/x64/bin/gcc.exe")
    set(AURA_HOST_CC "${_aura_root}/comp/x64/bin/gcc.exe" CACHE FILEPATH "Host C compiler for build tools")
endif()

set(CMAKE_C_COMPILER "${AURA_AMD64}/bin/x86_64-w64-mingw32-gcc.exe")
set(CMAKE_RC_COMPILER "${AURA_AMD64}/bin/x86_64-w64-mingw32-windres.exe")
set(CMAKE_AR "${AURA_AMD64}/bin/x86_64-w64-mingw32-ar.exe" CACHE FILEPATH "")
set(CMAKE_RANLIB "${AURA_AMD64}/bin/x86_64-w64-mingw32-ranlib.exe" CACHE FILEPATH "")
set(CMAKE_OBJDUMP "${AURA_AMD64}/bin/x86_64-w64-mingw32-objdump.exe" CACHE FILEPATH "")
set(CMAKE_FIND_ROOT_PATH "${AURA_AMD64}/x86_64-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# C99 snprintf and printf from libmingwex, as for x86. The headers at
# XP x64's level: with Vista's, Mbed TLS calls ws2_32's inet_pton, and
# Aura links Winsock 1 (wsock32).
if(NOT AURA_WIN32_CRT)
    set(AURA_WIN32_CRT msvcrt)
endif()
set(AURA_WIN32_CRT "${AURA_WIN32_CRT}" CACHE STRING "C runtime DLL: msvcrt or ucrt")
set_property(CACHE AURA_WIN32_CRT PROPERTY STRINGS msvcrt ucrt)
if(NOT AURA_WIN32_CRT MATCHES "^(msvcrt|ucrt)$")
    message(FATAL_ERROR "AURA_WIN32_CRT must be msvcrt or ucrt, not ${AURA_WIN32_CRT}")
endif()
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES AURA_WIN32_CRT)
set(_aura_crt)
if(AURA_WIN32_CRT STREQUAL "ucrt")
    set(_aura_crt " -mcrtdll=ucrt")
endif()
set(CMAKE_C_FLAGS_INIT "-march=x86-64 -D__USE_MINGW_ANSI_STDIO=1 -D_WIN32_WINNT=0x0502${_aura_crt}")
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-static-libgcc${_aura_crt} -Wl,--major-os-version,5 -Wl,--minor-os-version,2 -Wl,--major-subsystem-version,5 -Wl,--minor-subsystem-version,2 -Wl,--dynamicbase -Wl,--high-entropy-va -Wl,--nxcompat")
