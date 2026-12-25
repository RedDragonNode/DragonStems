cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)

find_package(obs-frontend-api REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)

find_package(Qt6 REQUIRED COMPONENTS Widgets Core)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets)
set_target_properties(
  ${CMAKE_PROJECT_NAME}
  PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
)

# FFmpeg ships with OBS (bin/64bit/avcodec-*.dll ...); used for FLAC, MP3,
# AAC and Opus audio stems. Headers and import libraries come with obs-deps.
find_path(FFMPEG_INCLUDE_DIR libavcodec/avcodec.h REQUIRED)
foreach(_lib IN ITEMS avcodec avformat avutil swresample)
  find_library(FFMPEG_${_lib}_LIBRARY ${_lib} REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ${FFMPEG_${_lib}_LIBRARY})
endforeach()
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE ${FFMPEG_INCLUDE_DIR})

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.cpp
    src/settings.cpp
    src/settings.hpp
    src/audio-tap.cpp
    src/audio-tap.hpp
    src/audio-stem-writer.cpp
    src/audio-stem-writer.hpp
    src/video-stem-recorder.cpp
    src/video-stem-recorder.hpp
    src/session.cpp
    src/session.hpp
    src/controller.cpp
    src/controller.hpp
    src/source-list.cpp
    src/source-list.hpp
    src/stems-dock.cpp
    src/stems-dock.hpp
    src/settings-dialog.cpp
    src/settings-dialog.hpp
    src/properties-view.cpp
    src/properties-view.hpp
    src/markers.cpp
    src/markers.hpp
    src/ui-style.hpp
)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
