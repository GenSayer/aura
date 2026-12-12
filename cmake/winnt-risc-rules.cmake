# The compile and link rules of the RISC builds (cmake/winnt-risc.cmake).
# CMake's own rules for Clang on Windows add the flags of a current Visual
# C++ runtime; these call lld-link with what NT 3.51 and 4.0 want: OS and
# subsystem version 4.0, fixed at its base address, no NX or ASLR marks.
# The import table gets a section of its own: merged into .rdata, as lld
# does by default (its warning about that is expected), it can start at an
# address that is not a multiple of 4, because the 1996 import libraries
# ask for 2, and NT then refuses the program (0x80000002, misaligned data).
set(CMAKE_C_FLAGS_RELWITHDEBINFO_INIT "-O2 -DNDEBUG")
set(CMAKE_C_FLAGS_RELEASE_INIT "-O2 -DNDEBUG")
set(CMAKE_C_FLAGS_DEBUG_INIT "-O0")
set(CMAKE_C_CREATE_WIN32_EXE "/subsystem:windows,${AURA_NT_VERSION} /entry:WinMainCRTStartup")
set(CMAKE_C_CREATE_CONSOLE_EXE "/subsystem:console,${AURA_NT_VERSION} /entry:mainCRTStartup")
# Windows on ARM loads only relocatable images.
if(AURA_NT_RELOCATABLE)
    set(_aura_nt_base "/dynamicbase /nxcompat")
else()
    set(_aura_nt_base "/fixed /dynamicbase:no /nxcompat:no")
endif()
set(CMAKE_LINK_LIBRARY_FLAG "")
set(CMAKE_LINK_LIBRARY_SUFFIX ".lib")
set(CMAKE_LIBRARY_PATH_FLAG "/libpath:")
set(CMAKE_C_RESPONSE_FILE_LINK_FLAG "@")
set(CMAKE_EXECUTABLE_SUFFIX_C ".exe")
set(CMAKE_C_LINK_EXECUTABLE
    "\"${AURA_NT_LINK}\" /nologo /osversion:${AURA_NT_VERSION} ${_aura_nt_base} /nodefaultlib /opt:ref /merge:.idata=.idata /stack:2097152 \"/libpath:${AURA_NT_LIBDIR}\" <LINK_FLAGS> <OBJECTS> /out:<TARGET> <LINK_LIBRARIES>")
set(CMAKE_C_STANDARD_LIBRARIES_INIT "advapi32.lib")
