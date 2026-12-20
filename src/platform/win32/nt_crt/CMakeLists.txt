# The C runtime of the RISC builds (docs/win32.md, "The C runtime on
# RISC"): import libraries for crtdll.dll, and the C99 functions it lacks.
set(AURA_NT_MACHINE ${CMAKE_SYSTEM_PROCESSOR})
set(AURA_NT_DEFS crtdll)
# Without an SDK (AURA_NT_NO_SDK, cmake/winnt-risc.cmake): import libraries
# of the system's DLLs made from the export lists in refs/imports, and a
# copy of MinGW-w64's winnt.h without the line that refuses processors it
# does not know; nt_risc.h supplies what it then lacks.
if(AURA_NT_NO_SDK)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    execute_process(
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/win-implibs.py
            --machine ${AURA_NT_ARCH} --lib ${AURA_NT_LIB} --out ${AURA_NT_LIBDIR}
            --refs ${CMAKE_SOURCE_DIR}/refs/imports/${AURA_NT_ARCH}
            kernel32 user32 gdi32 advapi32 comctl32 comdlg32 shell32 wsock32
        RESULT_VARIABLE _aura_implibs)
    if(NOT _aura_implibs EQUAL 0)
        message(FATAL_ERROR "tools/win-implibs.py failed")
    endif()
    file(READ "${AURA_NT_INCLUDE}/winnt.h" _aura_winnt)
    string(REPLACE "#error No supported target architecture." "" _aura_winnt_ours "${_aura_winnt}")
    if(_aura_winnt_ours STREQUAL _aura_winnt)
        message(FATAL_ERROR "${AURA_NT_INCLUDE}/winnt.h is not as expected: see AURA_NT_NO_SDK in ${CMAKE_CURRENT_LIST_FILE}")
    endif()
    file(CONFIGURE OUTPUT "${AURA_NT_HEADERS}/winnt.h" CONTENT "@_aura_winnt_ours@" @ONLY)
endif()
# 64-bit Alpha (cmake/winnt-alpha64.toolchain.cmake): the SDK's import
# libraries, and msvcrt.dll's made from crtdll.def's list as below.
# ARM and IA-64 (cmake/win32-arm.toolchain.cmake,
# cmake/win32-ia64.toolchain.cmake): msvcrt.dll, and import libraries of
# the system's DLLs made now from the ARM64 toolchain's lists
# (tools/win-implibs.py), in AURA_NT_LIBDIR, where the link looks.
# 64-bit RISC-V (cmake/win32-riscv64.toolchain.cmake) does as 64-bit Alpha.
if(AURA_NT_ARCH STREQUAL "alpha64" OR AURA_NT_ARCH STREQUAL "riscv64")
    set(AURA_NT_MACHINE ${AURA_NT_ARCH})
    set(_aura_crt_defs --crt ${CMAKE_CURRENT_SOURCE_DIR}/crtdll.def)
    if(AURA_NT_ARCH STREQUAL "alpha64")
        list(APPEND _aura_crt_defs --crt ${CMAKE_CURRENT_SOURCE_DIR}/crtdll-alpha.def)
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    execute_process(
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/win-implibs.py
            --machine ${AURA_NT_ARCH} --lib ${AURA_NT_LIB} --out ${CMAKE_CURRENT_BINARY_DIR}
            ${_aura_crt_defs}
        RESULT_VARIABLE _aura_implibs)
    if(NOT _aura_implibs EQUAL 0)
        message(FATAL_ERROR "tools/win-implibs.py failed")
    endif()
    set(AURA_NT_DEFS)
    set(AURA_NT_IMPORT_LIBS ${CMAKE_CURRENT_BINARY_DIR}/msvcrt.lib)
elseif(AURA_NT_CRT_DLL STREQUAL "msvcrt")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_aura_implib_tool)
    if(AURA_NT_ARCH STREQUAL "ia64")
        set(_aura_implib_tool --lib ${AURA_NT_LIB})
    endif()
    get_filename_component(_aura_mingw_lib "${AURA_NT_INCLUDE}/../lib" ABSOLUTE)
    execute_process(
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/win-implibs.py
            --nm ${AURA_NT_LLVM}/bin/llvm-nm.exe --dlltool ${AURA_NT_LLVM}/bin/llvm-dlltool.exe
            --machine ${AURA_NT_ARCH} ${_aura_implib_tool} --from ${_aura_mingw_lib} --out ${AURA_NT_LIBDIR}
            --crt ${CMAKE_CURRENT_SOURCE_DIR}/crtdll.def
            kernel32 user32 gdi32 advapi32 comctl32 comdlg32 shell32 wsock32
        RESULT_VARIABLE _aura_implibs)
    if(NOT _aura_implibs EQUAL 0)
        message(FATAL_ERROR "tools/win-implibs.py failed")
    endif()
    set(AURA_NT_DEFS)
    set(AURA_NT_IMPORT_LIBS ${AURA_NT_LIBDIR}/msvcrt.lib)
endif()
if(AURA_NT_ARCH STREQUAL "alpha" OR AURA_NT_ARCH STREQUAL "mips")
    list(APPEND AURA_NT_DEFS crtdll-${AURA_NT_ARCH})
endif()
if(NOT AURA_NT_CRT_DLL STREQUAL "msvcrt")
    set(AURA_NT_IMPORT_LIBS)
endif()
foreach(def ${AURA_NT_DEFS})
    set(lib ${CMAKE_CURRENT_BINARY_DIR}/${def}.lib)
    add_custom_command(OUTPUT ${lib}
        COMMAND ${AURA_NT_LIB} /nologo /def:${CMAKE_CURRENT_SOURCE_DIR}/${def}.def /machine:${AURA_NT_MACHINE} /out:${lib}
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${def}.def
        COMMENT "Making ${def}.lib"
        VERBATIM)
    list(APPEND AURA_NT_IMPORT_LIBS ${lib})
endforeach()
add_custom_target(aura_nt_import_libs DEPENDS ${AURA_NT_IMPORT_LIBS})

add_library(nt_crt STATIC nt_crt.c nt_math.c nt_int64.c nt_start_con.c nt_start_win.c)
if(AURA_NT_ARCH MATCHES "^(arm|ia64|riscv64)$")
    target_sources(nt_crt PRIVATE nt_${AURA_NT_ARCH}.c)
endif()
add_dependencies(nt_crt aura_nt_import_libs)
# Nothing here may turn into a call to itself.
target_compile_options(nt_crt PRIVATE -fno-builtin)
target_link_libraries(nt_crt INTERFACE ${AURA_NT_IMPORT_LIBS} user32 kernel32)
# QuickJS-ng asks for the mathematics library by name (third_party/quickjs.cmake).
add_library(m INTERFACE)
target_link_libraries(m INTERFACE nt_crt)
