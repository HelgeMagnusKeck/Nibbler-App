# Unit tests: one executable per tst_*.cpp, each its own ctest case, on a
# tiny in-tree test harness (tests/NibblerTest.h). Each links the real code
# through nibblerCore.
if(WIN32)
set(NIBBLER_TESTS
    tst_appicon
    tst_appupdater
    tst_backdrop
    tst_backgroundtask
    tst_benchmark
    tst_cascadeserver
    tst_consoleprogram
    tst_displaytext
    tst_flyoutplacement
    tst_flyoutview
    tst_folderdialog
    tst_homepage
    tst_httpclient
    tst_logging
    tst_mainwindow
    tst_memorypreview
    tst_mistralpages
    tst_mistralserver
    tst_modelview
    tst_packageinstaller
    tst_pccheck
    tst_modelinstaller
    tst_modelmanifest
    tst_pathsunicode
    tst_screenmap
    tst_serverinstallation
    tst_servermonitor
    tst_servercommand
    tst_servercontroller
    tst_servermemory
    tst_serverprocess
    tst_serverrelease
    tst_settingsform
    tst_settingsmanager
    tst_settingspage
    tst_shellopen
    tst_sha256
    tst_sidefilecheck
    tst_singleinstance
    tst_speedmeter
    tst_textfield
    tst_theme
    tst_trayicon
    tst_verifiedcache
    tst_widgets
    tst_windowcloak
    tst_windowgeometry
)
else()
# Linux: the tests whose code runs there. Those that drive Win32 directly
# (the tray icon, DWM's cloak, the zip installer) are Windows' alone until
# they have a Linux side; tst_packageinstallerlinux, tst_pathslinux,
# tst_processtable and tst_userservice are Linux's.
set(NIBBLER_TESTS
    tst_backdrop
    tst_backgroundtask
    tst_cascadeserver
    tst_consoleprogram
    tst_displaytext
    tst_flyoutplacement
    tst_folderdialog
    tst_httpclient
    tst_linuxdesktop
    tst_logging
    tst_memorypreview
    tst_mistralserver
    tst_modelinstaller
    tst_modelmanifest
    tst_packageinstallerlinux
    tst_pathslinux
    tst_pathsunicode
    tst_pccheck
    tst_processtable
    tst_screenmap
    tst_servercommand
    tst_serverinstallation
    tst_servermemory
    tst_servermonitor
    tst_serverprocess
    tst_serverrelease
    tst_settingsform
    tst_settingsmanager
    tst_shellopen
    tst_sha256
    tst_sidefilecheck
    tst_singleinstance
    tst_speedmeter
    tst_textfield
    tst_theme
    tst_userservice
    tst_widgets
    tst_verifiedcache
    tst_windowgeometry
)
endif()

foreach(test IN LISTS NIBBLER_TESTS)
    add_executable(${test} ${test}.cpp)
    target_link_libraries(${test} PRIVATE nibblerCore)
    target_include_directories(${test} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    # Nibbler.exe's manifest, so a test runs on the code page the
    # application does.
    if(WIN32)
        target_sources(${test} PRIVATE "${NIBBLER_APP_MANIFEST}")
    endif()
    # Where the repository is, for tests that read its packaging files.
    target_compile_definitions(${test} PRIVATE NIBBLER_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${test} COMMAND ${test})
endforeach()

if(NOT WIN32)
    # The stand-in for the Nibbler server on Linux (see below): POSIX, none
    # of the application's code.
    add_executable(fake_nibbler fake_nibbler/main.cpp)
    target_link_libraries(fake_nibbler PRIVATE Threads::Threads)
    foreach(test IN ITEMS tst_serverprocess tst_servercommand tst_servermemory tst_mistralserver
                         tst_cascadeserver)
        add_dependencies(${test} fake_nibbler)
        target_compile_definitions(${test} PRIVATE FAKE_NIBBLER_EXE="$<TARGET_FILE:fake_nibbler>")
    endforeach()
    return()
endif()

# The application's resource, so tst_appicon reads the icon Nibbler.exe has
# and tst_trayicon puts it in the notification area.
target_sources(tst_appicon PRIVATE "${PROJECT_BINARY_DIR}/Nibbler.rc")
target_sources(tst_trayicon PRIVATE "${PROJECT_BINARY_DIR}/Nibbler.rc")
set_source_files_properties("${PROJECT_BINARY_DIR}/Nibbler.rc"
    PROPERTIES OBJECT_DEPENDS "${PROJECT_SOURCE_DIR}/packaging/windows/Nibbler.ico")

# A stand-in for the Nibbler server, which tst_serverprocess starts in its
# place: the real one takes the GPU. Not a test itself. Plain Win32 and
# Winsock, none of the application's code, and the C runtime linked in, so
# that the copy a test makes of it runs from any folder.
add_executable(fake_nibbler fake_nibbler/main.cpp)
target_link_libraries(fake_nibbler PRIVATE ws2_32)
target_compile_options(fake_nibbler PRIVATE /W4 /utf-8)
target_compile_definitions(fake_nibbler PRIVATE _CRT_SECURE_NO_WARNINGS)
set_property(TARGET fake_nibbler PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# tst_servercommand and tst_settingspage ask it what it takes (--help), as
# the application asks the installed server; tst_servermemory,
# tst_servercontroller and tst_homepage ask it for its dry run (--plan);
# tst_benchmark for the context it took (/props); tst_trayicon has it fail
# to start, for the icon's error mark; tst_flyoutview and tst_modelview
# install a complete model with it, so nothing lies over the flyout's graph.
foreach(test IN ITEMS tst_serverprocess tst_servercommand tst_settingspage tst_servermemory
                     tst_servercontroller tst_homepage tst_mistralserver tst_flyoutview
                     tst_mistralpages tst_benchmark tst_trayicon tst_modelview tst_cascadeserver)
    add_dependencies(${test} fake_nibbler)
    target_compile_definitions(${test} PRIVATE FAKE_NIBBLER_EXE="$<TARGET_FILE:fake_nibbler>")
endforeach()
