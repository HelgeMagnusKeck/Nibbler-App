cmake_minimum_required(VERSION 3.21)

project(Nibbler VERSION 0.3.15 LANGUAGES C CXX)

# ---------------------------------------------------------------------
# Windows on ARM and on x64, and Linux on ARM.
#
# Nibbler is built for Windows 11 on ARM64 and on x64 with the MSVC toolset
# (cl or clang-cl), each natively on a machine of its own: the build runs a
# tool it has just built (tools/embed) and the tests run on the build
# machine, so the host has to run what the target runs. x86 and ARM64EC are
# refused, as is macOS. What the two builds have different is
# src/core/Machine.h's to say: the x64 one offers the Nemotron Cascade-3
# server alone, the only one there is for x64.
#
# And for Linux on ARM64 -- the DGX Spark's Ubuntu (DGX OS), drawn through
# OpenGL on X11 (under GNOME's Wayland session through XWayland) -- with
# GCC 13 or later, natively as on Windows (tools/build.sh).
# ---------------------------------------------------------------------
if(WIN32)
    if(NOT MSVC)
        message(FATAL_ERROR "Nibbler builds with the MSVC toolset (cl or clang-cl) only.")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^(ARM64|x64)$")
        message(FATAL_ERROR
            "Nibbler builds for ARM64 and x64 only, and this compiler targets "
            "'${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}'. Configure from a developer "
            "prompt for this machine (vcvarsarm64.bat or vcvars64.bat), or run "
            "tools\\build.cmd, which sets one up.")
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
        message(FATAL_ERROR
            "Nibbler builds on Linux with GCC 13 or later, and this compiler is "
            "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}. tools/build.sh picks one.")
    endif()
    if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        message(FATAL_ERROR
            "Nibbler builds for ARM64 only, and this machine is '${CMAKE_SYSTEM_PROCESSOR}'.")
    endif()
else()
    message(FATAL_ERROR "Nibbler builds for Windows (ARM64 and x64) and Linux on ARM64 only.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# The version resource compiled into Nibbler.exe. Enabled here, before any
# target exists, because CMake cannot add a language to targets it has
# already configured, and not left to the vendored FreeType's own
# enable_language(RC).
if(WIN32)
    enable_language(RC)
endif()

# ---------------------------------------------------------------------
# This application is self-contained.
#
# It is Nibbler, drawn with Dear ImGui on GLFW through Direct3D 11.
# Nothing it builds from lives outside this repository: ImGui, GLFW,
# FreeType, SQLite, nanosvg and nlohmann/json are vendored under
# third_party/.
# ---------------------------------------------------------------------
add_subdirectory(third_party)

# ---------------------------------------------------------------------
# Embedded resources: the icons, of the title bar and the pages. A small
# host tool turns the files into byte arrays at build time.
# ---------------------------------------------------------------------
include(cmake/EmbedResources.cmake)
nibbler_embed_resources(nibbler_embedded_resources
    PREFIX "/nibbler"
    BASE   "${CMAKE_CURRENT_SOURCE_DIR}/resources/assets"
    GLOBS  "icons/*.svg"
)

# ---------------------------------------------------------------------
# The sources
# ---------------------------------------------------------------------
include(cmake/NibblerSources.cmake)

# Everything except main() is a static library, so tests/ can link the
# real code.
add_library(nibblerCore STATIC ${NIBBLER_SOURCES})

target_sources(nibblerCore PRIVATE
    $<TARGET_OBJECTS:nibbler_embedded_resources>
)

# What the build knows of itself, for Home's App section
# (src/app/BuildInfo.h): the commit it is built from, "+" after it where
# the tree has changes not committed, and the day. Read each time CMake
# configures, which the build scripts have it do on every run; empty
# where git is not to be found. Generated into one file of its own, so a
# new day or commit compiles that file alone.
find_package(Git QUIET)
set(NIBBLER_COMMIT "")
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE NIBBLER_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE NIBBLER_GIT_RESULT ERROR_QUIET)
    if(NOT NIBBLER_GIT_RESULT EQUAL 0)
        set(NIBBLER_COMMIT "")
    endif()
    if(NIBBLER_COMMIT)
        execute_process(COMMAND "${GIT_EXECUTABLE}" status --porcelain --untracked-files=no
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE NIBBLER_GIT_CHANGES OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NIBBLER_GIT_CHANGES)
            string(APPEND NIBBLER_COMMIT "+")
        endif()
    endif()
endif()
string(TIMESTAMP NIBBLER_BUILD_DATE "%Y-%m-%d" UTC)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildInfo.cpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/BuildInfo.cpp" @ONLY)
target_sources(nibblerCore PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/BuildInfo.cpp")

target_include_directories(nibblerCore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_definitions(nibblerCore PUBLIC
    NOMINMAX
    APP_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(nibblerCore PUBLIC
    nibbler_imgui
    nibbler_sqlite
    nibbler_nanosvg
    nibbler_json
)

# dwmapi: the corners, border, cloak and backdrop (NativeWindow.cpp).
# shell32 and ole32: the known folders (Paths.cpp).
# winmm: timeBeginPeriod, for the main loop's waits (NativeWindowWin.h).
# d3d11, dxgi and d3dcompiler: the renderer (D3D11Renderer.cpp). dcomp:
# DirectComposition, which every window presents through.
# winhttp: the downloads and the server's status (HttpClient.cpp). bcrypt:
# SHA-256 for the model files (Sha256.cpp).
# iphlpapi: which process listens on the server's port, GetExtendedTcpTable
# (ServerProcess.cpp).
if(WIN32)
target_link_libraries(nibblerCore PUBLIC
    dwmapi shell32 ole32 winmm d3d11 dxgi d3dcompiler dcomp winhttp bcrypt iphlpapi)
else()
    # X11 and OpenGL: the window and the renderer (NativeWindowLinux.cpp,
    # GlRenderer.cpp; GLFW itself loads libX11 and libGL as it starts).
    # Fontconfig: the system's interface font (ui/Font.cpp). dbus-1: the
    # tray icon, the notification and the folder dialog
    # (TrayIconLinux.cpp, FolderDialogLinux.cpp). libcurl: the downloads
    # (net/HttpClientLinux.cpp).
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(NIBBLER_LINUX REQUIRED IMPORTED_TARGET x11 gl fontconfig dbus-1)
    pkg_check_modules(NIBBLER_CURL REQUIRED IMPORTED_TARGET libcurl)
    find_package(Threads REQUIRED)
    target_link_libraries(nibblerCore PUBLIC PkgConfig::NIBBLER_LINUX PkgConfig::NIBBLER_CURL Threads::Threads ${CMAKE_DL_LIBS})
endif()

# ---------------------------------------------------------------------
# The application
# ---------------------------------------------------------------------
add_executable(Nibbler src/main.cpp)
target_link_libraries(Nibbler PRIVATE nibblerCore)

if(NOT WIN32)
    # Linux: warnings as errors, as /W4 is held to on Windows by review;
    # __FILE__ relative to the repository, as /d1trimfile does there.
    foreach(nibbler_target nibblerCore Nibbler)
        target_compile_options(${nibbler_target} PRIVATE -Wall -Wextra -Werror
            "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}/=")
    endforeach()
    include(GNUInstallDirs)
    install(TARGETS Nibbler RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    option(NIBBLER_BUILD_TESTS "Build the Nibbler unit tests" ON)
    if(NIBBLER_BUILD_TESTS)
        enable_testing()
        add_subdirectory(tests)
    endif()
    return()
endif()

set_target_properties(Nibbler PROPERTIES
    # Debug keeps the console subsystem: every log line goes to stderr and
    # the console is where it is read. Every other configuration gets the
    # GUI subsystem, so a Release build started from a shortcut does not
    # put a console window next to itself.
    WIN32_EXECUTABLE $<NOT:$<CONFIG:Debug>>
)

# Goes with WIN32_EXECUTABLE above and is set under the same condition:
# the GUI subsystem's CRT startup looks for WinMain, and the entry point
# here is main().
target_link_options(Nibbler PRIVATE $<$<NOT:$<CONFIG:Debug>>:/ENTRY:mainCRTStartup>)

# The executable's resources: its icon and its version. The version fills
# in Explorer's Properties > Details, and is where publish/Windows/setup.iss
# reads it from, so the installer never repeats the number. VERSIONINFO
# wants four fields and project() gives three, so the tweak is pinned at 0.
set(NIBBLER_VER_MAJOR ${PROJECT_VERSION_MAJOR})
set(NIBBLER_VER_MINOR ${PROJECT_VERSION_MINOR})
set(NIBBLER_VER_PATCH ${PROJECT_VERSION_PATCH})
set(NIBBLER_VER_TWEAK 0)
# The icon, by absolute path: the .rc is compiled from the build tree.
set(NIBBLER_APP_ICO "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/Nibbler.ico")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/Nibbler.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/Nibbler.rc" @ONLY)
target_sources(Nibbler PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Nibbler.rc")
# The resource compiler's dependency scan does not follow an ICON
# statement, so a regenerated .ico would otherwise not relink.
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/Nibbler.rc"
    PROPERTIES OBJECT_DEPENDS "${NIBBLER_APP_ICO}")
# The application manifest: UTF-8 as the process's code page, and the
# Windows versions it supports. tests/ gives every test executable the
# same one.
set(NIBBLER_APP_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/Nibbler.manifest")
target_sources(Nibbler PRIVATE "${NIBBLER_APP_MANIFEST}")

foreach(nibbler_target nibblerCore Nibbler)
    target_compile_options(${nibbler_target} PRIVATE /W4 /utf-8)
    # __FILE__ (the log's source lines) relative to the repository: the
    # binary carries src\app\..., not the folder it was built in.
    file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/" nibbler_source_prefix)
    target_compile_options(${nibbler_target} PRIVATE "/d1trimfile:${nibbler_source_prefix}")
    # getenv and sscanf are standard C; the _s variants the CRT steers to
    # are Microsoft's own.
    target_compile_definitions(${nibbler_target} PRIVATE _CRT_SECURE_NO_WARNINGS)
endforeach()

# The C++ runtime next to the binary. Nibbler.exe links against the DLL
# runtime, and MSVCP140 and VCRUNTIME140 are not part of Windows: without
# a Visual C++ Redistributable it does not start, and with one older than
# this toolset it can crash (14.40 made std::mutex's constructor constexpr).
# So the toolset's own set for the architecture goes next to it, where the
# loader takes it before System32's, and publish/Windows/setup.iss ships it
# from there. Not in Debug, whose runtime may not be redistributed.
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    # The ARM64 redistributable folder carries vcruntime140_1.dll as an x64
    # binary: x64 code's exception handling, for emulated processes. ARM64
    # code never loads it, so it is not copied there; the x64 build needs
    # it.
    if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64")
        list(FILTER CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS EXCLUDE REGEX "vcruntime[0-9]+_1\\.dll$")
    endif()
    if(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
        set(_runtime_copy ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} "$<TARGET_FILE_DIR:Nibbler>/")
        add_custom_command(TARGET Nibbler POST_BUILD
            COMMAND "$<$<NOT:$<CONFIG:Debug>>:${_runtime_copy}>"
            COMMAND_EXPAND_LISTS
            COMMENT "Copying the C++ runtime next to the Nibbler binary"
            VERBATIM
        )
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS Nibbler RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

# ---------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------
option(NIBBLER_BUILD_TESTS "Build the Nibbler unit tests" ON)
if(NIBBLER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
