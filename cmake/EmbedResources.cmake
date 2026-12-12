# nibbler_embed_resources(<target> PREFIX <prefix> BASE <dir> GLOBS <patterns...>)
#
# Builds an object library `<target>` holding every file matched under
# BASE as a byte array, registered with nibbler::Resources under
# "<prefix>/<relative path>", looked up as ":/nibbler/icons/close.svg" and
# so on.
#
# The conversion is done by a small host tool (tools/embed) rather than by
# CMake string handling: file(READ ... HEX) and a string per byte would run
# at every configure, and grow slow with every picture added.

if(NOT TARGET nibbler_embed_tool)
    add_executable(nibbler_embed_tool "${CMAKE_CURRENT_LIST_DIR}/../tools/embed/embed.cpp")
    set_target_properties(nibbler_embed_tool PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
endif()

function(nibbler_embed_resources target)
    cmake_parse_arguments(ARG "" "PREFIX;BASE" "GLOBS" ${ARGN})

    set(files "")
    foreach(pattern IN LISTS ARG_GLOBS)
        file(GLOB matched CONFIGURE_DEPENDS "${ARG_BASE}/${pattern}")
        list(APPEND files ${matched})
    endforeach()
    list(SORT files)

    set(output "${CMAKE_CURRENT_BINARY_DIR}/${target}.cpp")
    set(listing "${CMAKE_CURRENT_BINARY_DIR}/${target}.list")

    # The tool reads the file list from a response file, so a long list
    # of files does not run into command-line limits.
    set(content "")
    foreach(file IN LISTS files)
        file(RELATIVE_PATH rel "${ARG_BASE}" "${file}")
        string(APPEND content "${ARG_PREFIX}/${rel}\n${file}\n")
    endforeach()
    file(WRITE "${listing}" "${content}")

    add_custom_command(
        OUTPUT "${output}"
        COMMAND nibbler_embed_tool "${listing}" "${output}" "${target}"
        DEPENDS nibbler_embed_tool ${files} "${listing}"
        COMMENT "Embedding ${target}"
        VERBATIM
    )

    add_library(${target} OBJECT "${output}")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
endfunction()
