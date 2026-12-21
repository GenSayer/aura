# The host build on Windows (AURA_PLATFORM=host with comp/x64, docs/win32.md
# "To test"): aura_posix, the library the host tool and the tests link,
# made of this folder's services and posix_win.c, which gives them the
# names of src/platform/posix/posix.h.
if(AURA_PLATFORM STREQUAL "host")
    add_library(aura_posix STATIC
        posix_win.c
        clock_win.c
        entropy_win.c
        files_win.c
        dosnames_win.c
        coro_win.c
        net_win.c
        downloads_win.c
        blocking_win.c
        ${CMAKE_SOURCE_DIR}/src/platform/posix/fontdir_posix.c)
    target_link_libraries(aura_posix PUBLIC aura_engine wsock32 user32 kernel32)
    target_include_directories(aura_posix PUBLIC ${CMAKE_SOURCE_DIR}/src PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(aura_posix PRIVATE AU_HEAP_ZONE=1)
    return()
endif()

# Aura.exe: the Windows port (docs/win32.md), on the Win32 API, for
# Windows 95, NT 3.51 and later. Everything that includes windows.h is in
# this folder; the font files code is shared with the Unix ports
# (src/platform/posix/fontdir_posix.c builds with MinGW).
add_executable(Aura WIN32
    main.c
    window.c
    appearance_win.c
    darkui_win.c
    input.c
    menus.c
    host.c
    net_win.c
    clock_win.c
    entropy_win.c
    files_win.c
    dosnames_win.c
    coro_win.c
    fonts_win.c
    downloads_win.c
    blocking_win.c
    instance_win.c
    defbrowser_win.c
    external_win.c
    sysinfo_win.c
    winutil_win.c
    dither_win.c
    prefswin_win.c
    listwin_win.c
    devwin_win.c
    about_win.c
    ${CMAKE_SOURCE_DIR}/src/platform/posix/fontdir_posix.c)
target_include_directories(Aura PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})

# The resources (docs/win32.md, "Resources"): the icon, the manifest and
# the version, from aura.rc.in with the version in src/browser/credits.h.
# MinGW's windres makes an object file; for the RISC builds llvm-rc makes a
# .res file, which lld-link takes as it is.
file(STRINGS ${CMAKE_SOURCE_DIR}/src/browser/credits.h _aura_vline REGEX "define AU_VERSION ")
string(REGEX MATCH "\"([0-9]+)\\.([0-9]+)\\.([0-9]+)" _aura_v "${_aura_vline}")
set(AURA_V1 ${CMAKE_MATCH_1})
set(AURA_V2 ${CMAKE_MATCH_2})
set(AURA_V3 ${CMAKE_MATCH_3})
set(AURA_VERSION "${AURA_V1}.${AURA_V2}.${AURA_V3}")
set(AURA_RC_DIR ${CMAKE_CURRENT_SOURCE_DIR})
configure_file(aura.rc.in ${CMAKE_CURRENT_BINARY_DIR}/aura.rc @ONLY)
set(_aura_rc_deps ${CMAKE_CURRENT_BINARY_DIR}/aura.rc aura.ico aura.manifest)
if(AURA_NT_RISC)
    set(_aura_res ${CMAKE_CURRENT_BINARY_DIR}/aura.res)
    add_custom_command(OUTPUT ${_aura_res}
        COMMAND "${AURA_NT_LLVM}/bin/llvm-rc.exe" /no-preprocess /fo ${_aura_res} ${CMAKE_CURRENT_BINARY_DIR}/aura.rc
        DEPENDS ${_aura_rc_deps} VERBATIM)
    add_custom_target(aura_resources DEPENDS ${_aura_res})
    add_dependencies(Aura aura_resources)
    target_link_libraries(Aura PRIVATE ${_aura_res})
else()
    if(NOT CMAKE_RC_COMPILER)
        string(REGEX REPLACE "gcc(\\.exe)?$" "windres\\1" CMAKE_RC_COMPILER "${CMAKE_C_COMPILER}")
    endif()
    set(_aura_res ${CMAKE_CURRENT_BINARY_DIR}/aura_res.o)
    add_custom_command(OUTPUT ${_aura_res}
        COMMAND "${CMAKE_RC_COMPILER}" -O coff -i ${CMAKE_CURRENT_BINARY_DIR}/aura.rc -o ${_aura_res}
        DEPENDS ${_aura_rc_deps} VERBATIM)
    target_sources(Aura PRIVATE ${_aura_res})
endif()

# Only DLLs that Windows 95 retail and NT 3.51 have; advapi32's generators
# and other newer calls are looked up at run time (docs/win32.md).
target_link_libraries(Aura PRIVATE aura_engine wsock32 comctl32 comdlg32 shell32 gdi32 user32 kernel32)
# The assets folder tried after $AURA_ASSETS and assets beside Aura.exe
# (files_win.c); a release (tools/package-win32.sh) has its own beside it
# and must not name a folder of the build machine.
if(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
    target_compile_definitions(Aura PRIVATE AURA_SOURCE_ASSETS="${CMAKE_SOURCE_DIR}/assets")
endif()
option(AURA_FAKE_WIN32S "Aura.exe takes any Windows for Win32s (docs/win32.md)" OFF)
if(AURA_FAKE_WIN32S)
    target_compile_definitions(Aura PRIVATE AURA_FAKE_WIN32S=1)
endif()
target_compile_definitions(Aura PRIVATE
    # The shell's blocks live as long as the program (src/core/core.h, "Zones").
    AU_HEAP_ZONE=1)

# No runtime pseudo-relocations: Win32s cannot apply them, and Aura.exe
# would quit before WinMain without a word. A link that needs one fails;
# crtdll_win.c gives atan and asin the jump stubs libcrtdll.a lacks.
if(AURA_WIN32_CRT STREQUAL "crtdll" AND NOT AURA_NT_RISC)
    target_sources(Aura PRIVATE crtdll_win.c)
    target_link_options(Aura PRIVATE -Wl,--disable-runtime-pseudo-reloc)
endif()

# NT on Alpha (64-bit too), MIPS and PowerPC, 32-bit ARM and IA-64: the C
# runtime of those builds, linked by everything through QuickJS-ng's "m".
if(AURA_NT_RISC)
    add_subdirectory(nt_crt)
    target_link_libraries(Aura PRIVATE nt_crt)
endif()

# The import check (docs/win32.md, "To check imports"): after each link of
# the x86 build, fail if Aura.exe imports a function NT 3.51 SP5 lacks
# (refs/imports) or holds an instruction a Pentium lacks.
# With another C runtime (AURA_WIN32_CRT), the rest is still checked.
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "i586")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_aura_crt_skip)
    if(AURA_WIN32_CRT STREQUAL "msvcrt")
        set(_aura_crt_skip --skip msvcrt)
    elseif(AURA_WIN32_CRT STREQUAL "ucrt")
        set(_aura_crt_skip --skip ucrtbase --skip api-ms-win-crt-*)
    endif()
    # Win32s exports these but they do nothing there (refs/imports/win32s).
    # Allow one only when Aura does without it where au_win.win32s is set,
    # or copes with its failure.
    set(_aura_stub_ok)
    foreach(_f
            GetSystemTimeAsFileTime     # au_win_file_time; the C runtime's start
            GetTextExtentPoint32A       # au_win_text_extent
            MsgWaitForMultipleObjects   # main.c: WaitMessage
            SendMessageTimeoutA         # instance_win.c: SendMessage
            CreateThread CreateEventA SetEvent # coro_win.c, not used there
            SHBrowseForFolderA SHGetMalloc SHGetPathFromIDListA # au_win.explorer
            ShellExecuteExA             # defbrowser_win.c, Windows Vista and 7
            CreateAcceleratorTableA)    # menus.c: no shortcuts yet
        list(APPEND _aura_stub_ok --stub-ok ${_f})
    endforeach()
    add_custom_command(TARGET Aura POST_BUILD
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/check-imports.py
            --refs "${CMAKE_SOURCE_DIR}/refs/imports=NT 3.51 SP5"
            --refs "${CMAKE_SOURCE_DIR}/refs/imports/win32s=Win32s 1.30c" ${_aura_stub_ok}
            ${_aura_crt_skip}
            --objdump ${CMAKE_OBJDUMP} $<TARGET_FILE:Aura>
        VERBATIM)
endif()
# The RISC builds, against NT 3.51's lists for the processor. The 1996
# import libraries name Winsock's functions and InitCommonControls by
# their fixed ordinals. The ARM build has no lists: NT never ran on it.
# IA-64 is checked against the lists of Windows XP 64-Bit Edition Version
# 2002 SP1, the first Windows for Itanium (refs/imports/ia64).
if(AURA_NT_ARCH STREQUAL "ia64")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_command(TARGET Aura POST_BUILD
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/check-imports.py
            --refs "${CMAKE_SOURCE_DIR}/refs/imports/ia64=XP 64-Bit Edition 2002 SP1 (IA-64)"
            $<TARGET_FILE:Aura>
        VERBATIM)
elseif(AURA_NT_ARCH STREQUAL "alpha64")
    # 64-bit Alpha, against build 2210's (refs/imports/alpha64).
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_command(TARGET Aura POST_BUILD
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/check-imports.py
            --refs "${CMAKE_SOURCE_DIR}/refs/imports/alpha64=Windows build 2210 (64-bit Alpha)"
            --ordinals wsock32 --ordinals comctl32 $<TARGET_FILE:Aura>
        VERBATIM)
elseif(AURA_NT_RISC AND NOT AURA_NT_ARCH STREQUAL "arm")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_command(TARGET Aura POST_BUILD
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/check-imports.py
            --refs "${CMAKE_SOURCE_DIR}/refs/imports/${AURA_NT_ARCH}=NT 3.51 (${AURA_NT_ARCH})"
            --ordinals wsock32 --ordinals comctl32 $<TARGET_FILE:Aura>
        VERBATIM)
endif()

# The Alpha build is for a processor without byte and word stores; check
# that none of their replacements can lose another store
# (cmake/winnt-alpha.toolchain.cmake).
if(AURA_NT_ARCH STREQUAL "alpha")
    add_custom_command(TARGET Aura POST_BUILD
        COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/check-alpha-rmw.py
            --objdump "${AURA_NT_LLVM}/bin/llvm-objdump.exe" $<TARGET_FILE:Aura>
        VERBATIM)
endif()
