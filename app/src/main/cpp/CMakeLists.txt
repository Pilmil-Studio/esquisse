cmake_minimum_required(VERSION 3.22.1)
project(esquisse LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_options(-O2)

set(ESQUISSE_BUILD_GLES ON CACHE BOOL "Construire le rendu GLES 3.0" FORCE)
add_subdirectory(
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../../engine
    ${CMAKE_CURRENT_BINARY_DIR}/engine
)

add_library(
    esquisse
    SHARED
    jni/esquisse_jni.cpp
)

target_compile_options(esquisse PRIVATE -O2 -Wall -Wextra)

find_library(log-lib log)
find_library(android-lib android)

target_link_libraries(
    esquisse
    PRIVATE
    esquisse_engine
    esquisse_render_gles
    ${log-lib}
    ${android-lib}
)
