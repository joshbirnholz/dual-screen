include_guard(GLOBAL)
function(dualscreen_link_peripherals target)
    if(APPLE)
        target_sources(${target} PRIVATE
            "${DUALSCREEN_ROOT}/src/peripheral/client_peripherals_apple.mm"
            "${DUALSCREEN_ROOT}/src/peripheral/amiibo_apple.mm")
        set_source_files_properties(
            "${DUALSCREEN_ROOT}/src/peripheral/client_peripherals_apple.mm"
            "${DUALSCREEN_ROOT}/src/peripheral/amiibo_apple.mm" PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_link_libraries(${target} PRIVATE "-framework Foundation" "-framework AVFoundation" "-framework AVFAudio"
            "-framework CoreImage" "-framework CoreGraphics" "-framework AudioToolbox")
        if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
            target_link_libraries(${target} PRIVATE "-framework CoreNFC")
        endif()
    elseif(WIN32)
        target_link_libraries(${target} PRIVATE mf mfplat mfreadwrite mfuuid ole32)
    endif()
endfunction()
