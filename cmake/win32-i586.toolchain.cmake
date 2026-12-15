# The Win32 port's x86 toolchain (docs/win32.md, "Toolchains"): MinGW-w64
# GCC in comp/i586, built for the Pentium, linking crtdll.dll so that one
# Aura.exe runs on Windows 95 retail and NT 3.51 and every later Windows.
#
# To configure: cmake -S . -B build/win32 -G Ninja
#     -DCMAKE_TOOLCHAIN_FILE=cmake/win32-i586.toolchain.cmake
# (AURA_PLATFORM follows: win32.) ./build.sh win32 does that.
#
# AURA_I586 names the toolchain folder (default comp/i586), AURA_HOST_CC
# the compiler for tools that run during the build (default
# comp/x64/bin/gcc.exe, else cc on the PATH). AURA_WIN32_CRT picks the C
# runtime (docs/win32.md, "The C runtime"): crtdll (the default, for every
# Windows), msvcrt (Windows 98 and NT 4.0 up) or ucrt (Windows 10, or
# Vista to 8.1 with the Universal C Runtime update).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR i586)
set(CMAKE_SYSTEM_VERSION 4.0)

get_filename_component(_aura_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT AURA_I586)
    set(AURA_I586 "${_aura_root}/comp/i586")
endif()
set(AURA_I586 "${AURA_I586}" CACHE PATH "MinGW-w64 i586 toolchain folder")
if(NOT AURA_HOST_CC AND EXISTS "${_aura_root}/comp/x64/bin/gcc.exe")
    set(AURA_HOST_CC "${_aura_root}/comp/x64/bin/gcc.exe" CACHE FILEPATH "Host C compiler for build tools")
endif()

set(CMAKE_C_COMPILER "${AURA_I586}/bin/i586-w64-mingw32-gcc.exe")
set(CMAKE_RC_COMPILER "${AURA_I586}/bin/i586-w64-mingw32-windres.exe")
set(CMAKE_AR "${AURA_I586}/bin/i586-w64-mingw32-ar.exe" CACHE FILEPATH "")
set(CMAKE_RANLIB "${AURA_I586}/bin/i586-w64-mingw32-ranlib.exe" CACHE FILEPATH "")
set(CMAKE_FIND_ROOT_PATH "${AURA_I586}/i586-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# C99 snprintf and printf from libmingwex, not crtdll's (docs/win32.md,
# "The C runtime"). The headers default to NT 4; the import check, not
# _WIN32_WINNT, keeps calls to what NT 3.51 and Windows 95 export.
if(NOT AURA_WIN32_CRT)
    set(AURA_WIN32_CRT crtdll)
endif()
set(AURA_WIN32_CRT "${AURA_WIN32_CRT}" CACHE STRING "C runtime DLL: crtdll, msvcrt or ucrt")
set_property(CACHE AURA_WIN32_CRT PROPERTY STRINGS crtdll msvcrt ucrt)
if(NOT AURA_WIN32_CRT MATCHES "^(crtdll|msvcrt|ucrt)$")
    message(FATAL_ERROR "AURA_WIN32_CRT must be crtdll, msvcrt or ucrt, not ${AURA_WIN32_CRT}")
endif()
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES AURA_WIN32_CRT)
# The headers take msvcrt.dll's forms unless told otherwise, which suits
# crtdll and msvcrt; the Universal C Runtime has forms of its own.
set(_aura_crt_cflags)
if(AURA_WIN32_CRT STREQUAL "ucrt")
    set(_aura_crt_cflags " -mcrtdll=ucrt")
endif()
set(CMAKE_C_FLAGS_INIT "-march=pentium -mtune=pentium -D__USE_MINGW_ANSI_STDIO=1${_aura_crt_cflags}")
# The C runtime DLL, libgcc linked in, no winpthread; subsystem and OS
# version 4.0 pinned (3.10 would mean NT 3.1; 5.0 does not load on 95 or
# NT 3.51).
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-mcrtdll=${AURA_WIN32_CRT} -static-libgcc -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--major-subsystem-version,4 -Wl,--minor-subsystem-version,0 -Wl,--disable-dynamicbase -Wl,--disable-nxcompat")
