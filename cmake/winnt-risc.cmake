# Shared by the toolchain files for Windows NT on Alpha, MIPS and PowerPC
# (cmake/winnt-{alpha,alpha64,mips,ppc}.toolchain.cmake, docs/win32.md, "To build
# for NT on RISC"). Each sets, before including this file:
#   AURA_NT_ARCH    alpha, alpha64, mips or ppc
#   AURA_NT_TRIPLE  Clang's target
#   AURA_NT_FLAGS   extra compiler flags for that processor
# and may set (the ARM build, cmake/win32-arm.toolchain.cmake, does):
#   AURA_NT_INCLUDE  the Windows headers (default the period SDK's)
#   AURA_NT_LIBDIR   the system's import libraries (default the SDK's)
#   AURA_NT_CRT_DLL  the C runtime DLL: crtdll (default) or msvcrt
#   AURA_NT_WINNT    _WIN32_WINNT (default 0x0400)
#   AURA_NT_VERSION  OS and subsystem version (default 4.0)
#   AURA_NT_RELOCATABLE  ON: ASLR and NX marks, no fixed base
#
# With -DAURA_NT_NO_SDK=ON the Alpha, MIPS and PowerPC builds and the
# 64-bit Alpha one use no SDK (docs/win32.md, "To build without an SDK"):
# MinGW-w64's headers, from the ARM64 toolchain (AURA_ARM64, default
# comp/arm64; or AURA_MINGW_INCLUDE), and import libraries made from
# refs/imports.
#
# The compiler is Clang with lld (comp/built-x64-PGO-ThinLTO, or
# AURA_NT_LLVM). Windows headers and the system's import libraries are the
# period SDK's (comp/ALPHA_SDK, comp/MIPS_SDK, comp/PPC_SDK, or
# AURA_NT_SDK); the C headers and the C99 functions crtdll.dll lacks are
# in src/platform/win32/nt_crt.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR ${AURA_NT_ARCH})
set(CMAKE_SYSTEM_VERSION 4.0)
set(AURA_NT_RISC ON)

get_filename_component(_aura_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT AURA_NT_LLVM)
    set(AURA_NT_LLVM "${_aura_root}/comp/built-x64-PGO-ThinLTO")
endif()
set(AURA_NT_LLVM "${AURA_NT_LLVM}" CACHE PATH "Clang and lld with Alpha, MIPS and PowerPC COFF")
if(AURA_NT_NO_SDK)
    if(NOT AURA_ARM64)
        set(AURA_ARM64 "${_aura_root}/comp/arm64")
    endif()
    if(NOT AURA_MINGW_INCLUDE)
        set(AURA_MINGW_INCLUDE "${AURA_ARM64}/aarch64-w64-mingw32/include")
    endif()
    set(AURA_NT_INCLUDE "${AURA_MINGW_INCLUDE}")
    # Both are filled by src/platform/win32/nt_crt/CMakeLists.txt.
    set(AURA_NT_LIBDIR "${CMAKE_BINARY_DIR}/${AURA_NT_ARCH}-implibs")
    set(AURA_NT_HEADERS "${CMAKE_BINARY_DIR}/${AURA_NT_ARCH}-headers")
    set(AURA_NT_SDK "${AURA_NT_LIBDIR}")
endif()
if(NOT AURA_NT_SDK)
    string(TOUPPER ${AURA_NT_ARCH} _aura_up)
    set(AURA_NT_SDK "${_aura_root}/comp/${_aura_up}_SDK/MSTOOLS")
endif()
set(AURA_NT_SDK "${AURA_NT_SDK}" CACHE PATH "Win32 SDK (August 1996) for this processor")
if(NOT AURA_NT_INCLUDE)
    set(AURA_NT_INCLUDE "${AURA_NT_SDK}/include")
endif()
if(NOT AURA_NT_LIBDIR)
    set(AURA_NT_LIBDIR "${AURA_NT_SDK}/lib")
endif()
if(NOT AURA_NT_CRT_DLL)
    set(AURA_NT_CRT_DLL crtdll)
endif()
if(NOT AURA_NT_WINNT)
    set(AURA_NT_WINNT 0x0400)
endif()
if(NOT AURA_NT_VERSION)
    set(AURA_NT_VERSION 4.0)
endif()
if(NOT AURA_HOST_CC AND EXISTS "${_aura_root}/comp/x64/bin/gcc.exe")
    set(AURA_HOST_CC "${_aura_root}/comp/x64/bin/gcc.exe" CACHE FILEPATH "Host C compiler for build tools")
endif()
# CMake configures small test projects with this file: hand them the
# folders too, and only compile them (there is no C library to link yet).
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES AURA_NT_LLVM AURA_NT_SDK AURA_NT_INCLUDE AURA_NT_LIBDIR AURA_NT_WINNT AURA_NT_NO_SDK)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_C_COMPILER "${AURA_NT_LLVM}/bin/clang.exe")
set(CMAKE_C_COMPILER_TARGET ${AURA_NT_TRIPLE})
set(CMAKE_AR "${AURA_NT_LLVM}/bin/llvm-ar.exe" CACHE FILEPATH "")
set(CMAKE_RANLIB "${AURA_NT_LLVM}/bin/llvm-ranlib.exe" CACHE FILEPATH "")
set(CMAKE_OBJDUMP "${AURA_NT_LLVM}/bin/llvm-objdump.exe" CACHE FILEPATH "")
set(AURA_NT_LINK "${AURA_NT_LLVM}/bin/lld-link.exe")
set(AURA_NT_LIB "${AURA_NT_LLVM}/bin/llvm-lib.exe")

set(AURA_NT_CRT "${_aura_root}/src/platform/win32/nt_crt")
# -nostdlibinc: none of the build machine's Visual C++ headers. _MSC_VER
# is hidden and __GNUC__ given, so that the engine, QuickJS-ng and Mbed TLS
# take the paths they take with GCC; the wrapper windows.h brings _MSC_VER
# back for the SDK's headers alone. No fused multiply-add: results must not
# differ from the other ports'.
set(_aura_nt_headers)
if(AURA_NT_NO_SDK)
    set(_aura_nt_headers "-DAU_NT_MINGW_HEADERS -include nt_risc.h -isystem \"${AURA_NT_HEADERS}\"")
endif()
set(CMAKE_C_FLAGS_INIT
    "${AURA_NT_FLAGS} -nostdlibinc -isystem \"${AURA_NT_CRT}/include\" ${_aura_nt_headers} -isystem \"${AURA_NT_INCLUDE}\" -fgnuc-version=4.2.1 -U_MSC_VER -D_WIN32_WINNT=${AURA_NT_WINNT} -ffp-contract=off -fno-stack-protector")
set(CMAKE_USER_MAKE_RULES_OVERRIDE_C "${CMAKE_CURRENT_LIST_DIR}/winnt-risc-rules.cmake")
