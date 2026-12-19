# The vendored dependencies, each as a target of its own.
#
# Everything here is built from the sources in this directory; nothing is
# looked up on the machine. The licences: ImGui, GLFW, nanosvg,
# nlohmann/json are MIT / zlib / public domain, FreeType is FTL
# (BSD-like) and SQLite is public domain.

# --- GLFW ------------------------------------------------------------
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
if(NOT WIN32)
    # X11 alone: GNOME's Wayland session runs it through XWayland, and only
    # X11 lets a frameless window be moved and placed as the application
    # does (src/platform/NativeWindowLinux.cpp).
    set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_X11 ON CACHE BOOL "" FORCE)
endif()
add_subdirectory(glfw EXCLUDE_FROM_ALL)

# --- FreeType --------------------------------------------------------
# Only the TrueType / CFF rasteriser is wanted; the optional decoders
# would each pull another library in.
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON)
add_subdirectory(freetype EXCLUDE_FROM_ALL)
# Subpixel text (ui/Font.cpp): the subpixels filtered across as ClearType
# does, five taps wide, rather than FreeType's unfiltered thirds, which
# fringe in colour. ftoption.h leaves the option commented out, so defining
# it here is what turns it on; the patents it was off for have run out.
target_compile_definitions(freetype PRIVATE FT_CONFIG_OPTION_SUBPIXEL_RENDERING)

# --- Dear ImGui (docking branch) + GLFW, drawn with Direct3D 11 ------
#
# The renderer backend is the one src/platform/ provides: Direct3D 11,
# which every Windows on ARM GPU drives natively. ImGui's DX11 backend
# draws the lists; the swap chains are D3D11Renderer's own, which replaces
# its multi-viewport handlers. d3dcompiler for its shaders, compiled as it
# starts.
add_library(nibbler_imgui STATIC
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/backends/imgui_impl_glfw.cpp
    imgui/misc/freetype/imgui_freetype.cpp
)
if(WIN32)
    target_sources(nibbler_imgui PRIVATE imgui/backends/imgui_impl_dx11.cpp)
else()
    # Linux draws through OpenGL (src/platform/GlRenderer.cpp): ImGui's
    # OpenGL 3 backend in place of the DX11 one, with its own loader.
    target_sources(nibbler_imgui PRIVATE imgui/backends/imgui_impl_opengl3.cpp)
endif()
target_include_directories(nibbler_imgui PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/imgui
    ${CMAKE_CURRENT_SOURCE_DIR}/imgui/backends
    ${CMAKE_CURRENT_SOURCE_DIR}/imgui/misc/freetype
)
target_compile_definitions(nibbler_imgui PUBLIC
    IMGUI_ENABLE_FREETYPE
    IMGUI_DEFINE_MATH_OPERATORS
    IMGUI_DISABLE_OBSOLETE_FUNCTIONS
)
if(WIN32)
    target_link_libraries(nibbler_imgui PUBLIC glfw freetype d3d11 dxgi d3dcompiler)
else()
    find_package(OpenGL REQUIRED)
    target_link_libraries(nibbler_imgui PUBLIC glfw freetype OpenGL::GL)
endif()

# --- SQLite ----------------------------------------------------------
add_library(nibbler_sqlite STATIC sqlite/sqlite3.c)
target_include_directories(nibbler_sqlite PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/sqlite)
target_compile_definitions(nibbler_sqlite PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_OMIT_LOAD_EXTENSION
    SQLITE_DQS=0
)

# --- nanosvg (header-only; the implementation lives in one TU) ------
add_library(nibbler_nanosvg INTERFACE)
target_include_directories(nibbler_nanosvg INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/nanosvg/src)

# --- nlohmann/json (header-only) -------------------------------------
add_library(nibbler_json INTERFACE)
target_include_directories(nibbler_json INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
