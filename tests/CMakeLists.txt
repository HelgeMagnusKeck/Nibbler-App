# Unit tests: one executable per tst_*.cpp, each its own ctest case, on a
# tiny in-tree test harness (tests/NibblerTest.h). Each links the real code
# through nibblerCore.
set(NIBBLER_TESTS
    tst_appicon
    tst_appupdater
    tst_backdrop
    tst_backgroundtask
    tst_benchmark
    tst_consoleprogram
    tst_displaytext
    tst_flyoutplacement
    tst_flyoutview
    tst_folderdialog
    tst_homepage
    tst_httpclient
    tst_logging
    tst_mainwindow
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
    tst_speedmeter
    tst_textfield
    tst_theme
    tst_trayicon
    tst_verifiedcache
    tst_widgets
    tst_windowcloak
    tst_windowgeometry
)

foreach(test IN LISTS NIBBLER_TESTS)
    add_executable(${test} ${test}.cpp)
    target_link_libraries(${test} PRIVATE nibblerCore)
    target_include_directories(${test} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    # Nibbler.exe's manifest, so a test runs on the code page the
    # application does.
    target_sources(${test} PRIVATE "${NIBBLER_APP_MANIFEST}")
    # Where the repository is, for tests that read its packaging files.
    target_compile_definitions(${test} PRIVATE NIBBLER_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${test} COMMAND ${test})
endforeach()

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
# tst_servercontroller and tst_homepage ask it for its dry run (--plan).
foreach(test IN ITEMS tst_serverprocess tst_servercommand tst_settingspage tst_servermemory
                     tst_servercontroller tst_homepage)
    add_dependencies(${test} fake_nibbler)
    target_compile_definitions(${test} PRIVATE FAKE_NIBBLER_EXE="$<TARGET_FILE:fake_nibbler>")
endforeach()
