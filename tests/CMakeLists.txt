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
    tst_consoleprogram
    tst_controllerkernels
    tst_displaytext
    tst_flyoutplacement
    tst_flyoutview
    tst_folderdialog
    tst_homepage
    tst_httpclient
    tst_kernelinstaller
    tst_kernellist
    tst_kernels
    tst_logging
    tst_mainwindow
    tst_memorypreview
    tst_modelinstaller
    tst_modelpages
    tst_modelview
    tst_oldinstallations
    tst_packageinstaller
    tst_pathsunicode
    tst_pccheck
    tst_screenmap
    tst_screenshots
    tst_serverapi
    tst_servercontroller
    tst_servermemory
    tst_servermonitor
    tst_serverpage
    tst_serverprocess
    tst_serverrelease
    tst_serversettings
    tst_settingsmanager
    tst_setuppage
    tst_sha256
    tst_shellopen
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
# (the tray icon, DWM's cloak) are Windows' alone until they have a Linux
# side; tst_pathslinux, tst_linuxdesktop and tst_processtable are Linux's.
set(NIBBLER_TESTS
    tst_backdrop
    tst_backgroundtask
    tst_consoleprogram
    tst_controllerkernels
    tst_displaytext
    tst_flyoutplacement
    tst_folderdialog
    tst_httpclient
    tst_kernelinstaller
    tst_kernellist
    tst_kernels
    tst_linuxdesktop
    tst_logging
    tst_memorypreview
    tst_modelinstaller
    tst_oldinstallations
    tst_packageinstaller
    tst_pathslinux
    tst_pathsunicode
    tst_pccheck
    tst_processtable
    tst_screenmap
    tst_serverapi
    tst_servercontroller
    tst_servermemory
    tst_servermonitor
    tst_serverprocess
    tst_serverrelease
    tst_serversettings
    tst_settingsmanager
    tst_sha256
    tst_shellopen
    tst_singleinstance
    tst_speedmeter
    tst_textfield
    tst_theme
    tst_verifiedcache
    tst_widgets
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

# A stand-in for the server, which the tests start in its place: the real one
# takes the GPU. Not a test itself, and none of the application's code; the C
# runtime linked in, so that the copy a test makes of it runs from any folder.
add_executable(fake_nibbler fake_nibbler/main.cpp)
target_link_libraries(fake_nibbler PRIVATE nibbler_json)
if(WIN32)
    target_link_libraries(fake_nibbler PRIVATE ws2_32)
    target_compile_options(fake_nibbler PRIVATE /W4 /utf-8)
    target_compile_definitions(fake_nibbler PRIVATE _CRT_SECURE_NO_WARNINGS)
    set_property(TARGET fake_nibbler PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_link_libraries(fake_nibbler PRIVATE Threads::Threads)
endif()
# Those that use it (FakeInstallation.h).
foreach(test IN ITEMS tst_flyoutview tst_homepage tst_kernelinstaller tst_kernellist tst_kernels tst_modelpages tst_modelview tst_oldinstallations
                     tst_packageinstaller tst_benchmark tst_controllerkernels tst_memorypreview tst_screenshots tst_serverapi
                     tst_servercontroller tst_servermemory
                     tst_serverpage tst_serverprocess tst_serversettings tst_setuppage tst_trayicon)
    if(TARGET ${test})
        add_dependencies(${test} fake_nibbler)
        target_compile_definitions(${test} PRIVATE FAKE_NIBBLER_EXE="$<TARGET_FILE:fake_nibbler>")
    endif()
endforeach()

if(NOT WIN32)
    return()
endif()

# The application's resource, so tst_appicon reads the icon Nibbler.exe has
# and tst_trayicon puts it in the notification area.
target_sources(tst_appicon PRIVATE "${PROJECT_BINARY_DIR}/Nibbler.rc")
target_sources(tst_trayicon PRIVATE "${PROJECT_BINARY_DIR}/Nibbler.rc")
set_source_files_properties("${PROJECT_BINARY_DIR}/Nibbler.rc"
    PROPERTIES OBJECT_DEPENDS "${PROJECT_SOURCE_DIR}/packaging/windows/Nibbler.ico")
