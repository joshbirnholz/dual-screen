# The frame link is meant to be dropped into a fork of somebody else's emulator
# with nothing else of this app -- see docs/cemu-integration.md. An include of
# anything else in here would compile perfectly well in this tree and only be
# discovered by whoever tried to vendor it, so this copies the files it promises
# and compiles them on their own.
#
# cmake -DCOMPILER=... -DSOURCE_DIR=.../src -DWORK_DIR=... -P run_standalone_link_test.cmake

set(FILES
    core/external_frame_link.hpp
    core/external_frame_link.cpp
    layout/screen_id.hpp
    audio/audio_stretch.hpp
    audio/audio_stretch.cpp)

file(REMOVE_RECURSE "${WORK_DIR}")
foreach(file ${FILES})
    get_filename_component(directory "${file}" DIRECTORY)
    file(MAKE_DIRECTORY "${WORK_DIR}/${directory}")
    if(NOT EXISTS "${SOURCE_DIR}/${file}")
        message(FATAL_ERROR "docs/cemu-integration.md promises ${file}, which does not exist")
    endif()
    configure_file("${SOURCE_DIR}/${file}" "${WORK_DIR}/${file}" COPYONLY)
endforeach()

set(PLATFORM_WARNINGS "")
if(CMAKE_HOST_APPLE)
    # The non-Linux fallback intentionally carries unused Linux transport fields.
    list(APPEND PLATFORM_WARNINGS -Wno-unused-private-field)
endif()

execute_process(
    COMMAND "${COMPILER}" -std=c++17 -Wall -Wextra -Werror ${PLATFORM_WARNINGS}
            -I "${WORK_DIR}"
            -c "${WORK_DIR}/core/external_frame_link.cpp"
            -o "${WORK_DIR}/external_frame_link.o"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)

if(NOT result EQUAL 0)
    message("${output}")
    message(FATAL_ERROR
        "the frame link no longer compiles on its own, so it can no longer be dropped into a "
        "fork of Cemu. Whatever it now needs from the rest of this app has to move, or move "
        "into these files.")
endif()

# The audio stretcher, which Cemu vendors the same way for the screen it plays
# itself -- see audio/audio_stretch.hpp.
execute_process(
    COMMAND "${COMPILER}" -std=c++17 -Wall -Wextra -Werror ${PLATFORM_WARNINGS}
            -I "${WORK_DIR}"
            -c "${WORK_DIR}/audio/audio_stretch.cpp"
            -o "${WORK_DIR}/audio_stretch.o"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)

if(NOT result EQUAL 0)
    message("${output}")
    message(FATAL_ERROR
        "the audio stretcher no longer compiles on its own, so Cemu can no longer vendor it.")
endif()

message(STATUS "ok - the frame link and the audio stretcher compile with nothing else from this app")
