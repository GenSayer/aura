# Aura for Windows NT 4.0 on alpha (docs/win32.md, "To build for NT on RISC").
#
# NT 3.51 and 4.0 know only 32-bit pointers and objects of machine type
# 0x184. Release 20261217.1 makes them for an alpha- target; earlier Clangs
# need -mtaso (without it they write the 64-bit 0x284).
# msvc12.0 in the target: later ones write unwind tables that NT 4.0
# cannot read.
#
# Two builds, by AURA_NT_ALPHA_EV4:
#
# OFF (default): the Clang before release 20261215.1 (comp/oldcomp, commit
# d0aa4d5) for the 21264 (EV6): for every earlier model that Clang loops for
# ever on some floating-point code. It cannot lower the floor family and
# the other math builtins for Alpha, so they stay calls, and
# AU_NT_ALPHA_OLD_CLANG turns on its other workarounds (nt_crt's stdarg.h,
# the registry wrappers in win32.h).
#
# ON: the Clang in comp/built-x64-RelWithDebInfo (release 20261217.1;
# 20261215.1 behaves the same) for the 21064 (EV4), so the program runs on
# every Alpha NT ran on. That Clang writes
# each byte or word store as a read-modify-write of its quadword and may
# move the read of one past the write of the next, losing a store; the
# three -mllvm options keep them in program order, and the build checks
# every object's code for the pattern (tools/check-alpha-rmw.py). It
# crashes for models with byte and word stores (EV56 up).
#
# fmod stays a call to crtdll's in both: as a builtin, Clang expands it on
# Alpha with fma, which crtdll lacks.
set(AURA_NT_ARCH alpha)
set(AURA_NT_TRIPLE alpha-pc-windows-msvc12.0)
option(AURA_NT_ALPHA_EV4 "Alpha: build for the 21064 with the newer Clang" OFF)
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES AURA_NT_ALPHA_EV4 AURA_NT_LLVM)
if(AURA_NT_ALPHA_EV4)
    set(AURA_NT_FLAGS "-mcpu=ev4 -fno-builtin-fmod -fno-builtin-fmodf")
    string(APPEND AURA_NT_FLAGS
        " -mllvm -pre-RA-sched=linearize -mllvm -enable-misched=false -mllvm -disable-post-ra")
else()
    if(NOT AURA_NT_LLVM)
        get_filename_component(AURA_NT_LLVM
            "${CMAKE_CURRENT_LIST_DIR}/../comp/oldcomp/built-x64-RelWithDebInfo" ABSOLUTE)
    endif()
    set(AURA_NT_FLAGS "-mtaso -mcpu=ev6 -DAU_NT_ALPHA_OLD_CLANG")
    foreach(f floor floorf ceil ceilf trunc truncf round roundf rint rintf nearbyint nearbyintf
              fmin fminf fmax fmaxf fma fmaf log10 log10f log2 log2f log logf exp expf exp2 exp2f pow powf
              sin sinf cos cosf fmod fmodf)
        string(APPEND AURA_NT_FLAGS " -fno-builtin-${f}")
    endforeach()
endif()
include("${CMAKE_CURRENT_LIST_DIR}/winnt-risc.cmake")
