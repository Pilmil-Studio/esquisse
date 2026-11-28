cmake_minimum_required(VERSION 3.22.1)
project(esquisse LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(
    esquisse
    SHARED
    engine/TileStore.cpp
    render/GlCanvasEngine.cpp
    jni/esquisse_jni.cpp
)

target_include_directories(
    esquisse
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

find_library(log-lib log)
find_library(android-lib android)
find_library(egl-lib EGL)
find_library(glesv2-lib GLESv2)
find_library(z-lib z)

target_link_libraries(
    esquisse
    ${log-lib}
    ${android-lib}
    ${egl-lib}
    ${glesv2-lib}
    ${z-lib}
)
