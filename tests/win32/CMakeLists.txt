# The Win32 services (src/platform/win32): files, text and paths, clocks,
# entropy, sockets and DNS, coroutines, font files and download files.
# Only the host build on Windows has them (docs/win32.md, "To test").
# The second run hides the calls Windows 95 and NT 3.51 lack, so their
# replacements run too. Sockets use the loopback address only.
# The dither of 256-colour displays and Win32s's 8.3 names are plain C
# and run everywhere.
add_executable(test_win32_dither test_dither.c ${CMAKE_SOURCE_DIR}/src/platform/win32/dither_win.c)
target_link_libraries(test_win32_dither aura_engine)
target_include_directories(test_win32_dither PRIVATE ${CMAKE_SOURCE_DIR}/src/platform/win32)
add_test(NAME win32_dither COMMAND test_win32_dither)
# So are the 8.3 names of Win32s.
add_executable(test_win32_dosnames test_dosnames.c ${CMAKE_SOURCE_DIR}/src/platform/win32/dosnames_win.c)
target_link_libraries(test_win32_dosnames aura_engine)
target_include_directories(test_win32_dosnames PRIVATE ${CMAKE_SOURCE_DIR}/src/platform/win32)
add_test(NAME win32_dosnames COMMAND test_win32_dosnames)

if(WIN32)
    add_executable(test_win32_services test_services.c)
    target_link_libraries(test_win32_services aura_posix aura_engine m advapi32 shell32)
    target_include_directories(test_win32_services PRIVATE ${CMAKE_SOURCE_DIR}/src/platform/win32)
    target_compile_definitions(test_win32_services PRIVATE AU_HEAP_ZONE=1
        TEST_ASSETS="${CMAKE_SOURCE_DIR}/assets")
    add_test(NAME win32_services COMMAND test_win32_services)
    add_test(NAME win32_services_old COMMAND test_win32_services --old)
    set_tests_properties(win32_services win32_services_old PROPERTIES TIMEOUT 120)
endif()
