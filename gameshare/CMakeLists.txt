cmake_minimum_required(VERSION 3.18)
project(dualscreen_gameshare LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Threads REQUIRED)
include_directories(../src ../third_party)
if(WIN32)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN SDL_MAIN_HANDLED)
  link_libraries(ws2_32 iphlpapi shell32 ole32 uuid advapi32 bcrypt)
endif()
add_library(ds_gameshare SHARED producer.cpp ../src/core/external_frame_link.cpp)
target_link_libraries(ds_gameshare PRIVATE Threads::Threads)
set_target_properties(ds_gameshare PROPERTIES CXX_VISIBILITY_PRESET hidden)
option(BRIDGE_ONLY "Build only the game-side bridge" OFF)
if(BRIDGE_ONLY)
  return()
endif()
find_package(SDL2 REQUIRED)
find_package(ZLIB REQUIRED)
find_package(OpenGL REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavutil libswscale)
add_library(relay_core STATIC
  ../src/core/external_frame_link.cpp ../src/core/system.cpp
  ../src/net/host_session.cpp ../src/net/companion_session.cpp ../src/net/transport.cpp
  ../src/net/discovery.cpp ../src/net/protocol.cpp ../src/net/peripheral_protocol.cpp
  ../src/net/gamepad_stream.cpp ../src/input/ds_input.cpp ../src/input/motion.cpp
  ../src/layout/layout.cpp ../src/util/log.cpp ../src/util/battery.cpp
  ../src/video/video_encoder.cpp ../src/video/video_decoder.cpp ../src/video/color_convert.cpp
  ../src/video/h264_bitstream.cpp ../src/audio/ui_sounds.cpp
  ../src/net/host_peripherals.cpp ../src/video/videotoolbox_decoder.cpp
  ../src/video/mediacodec_decoder.cpp silent.cpp)
target_compile_definitions(relay_core PUBLIC DS_HAVE_VIDEO_CODEC=1 DS_WEB_PLAY=0)
target_link_libraries(relay_core PUBLIC SDL2::SDL2 ZLIB::ZLIB OpenGL::GL Threads::Threads PkgConfig::FFMPEG ${CMAKE_DL_LIBS})
add_executable(dualscreen-gameshare host.cpp)
target_link_libraries(dualscreen-gameshare PRIVATE relay_core)
enable_testing()
add_executable(bridge-test test.cpp)
target_link_libraries(bridge-test PRIVATE relay_core ds_gameshare)
add_test(NAME bridge COMMAND bridge-test)
add_executable(loopback EXCLUDE_FROM_ALL loopback.cpp
  ../src/input/cursor_visibility.cpp
  ../src/input/dsu_client.cpp
  ../src/render/texture.cpp ../src/render/gl_loader.cpp
  ../src/peripheral/amiibo_io.cpp
  ../src/peripheral/client_peripherals.cpp
  ../src/peripheral/client_peripherals_desktop.cpp)
target_link_libraries(loopback PRIVATE relay_core ds_gameshare)
