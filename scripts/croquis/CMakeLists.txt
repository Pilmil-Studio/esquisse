# Outil hôte : rejoue des traits dans le moteur (rendu GLES via EGL sans écran, Mesa) et exporte un PNG.
cmake_minimum_required(VERSION 3.22)
project(croquis CXX C)
set(CMAKE_CXX_STANDARD 17)
set(E ${CMAKE_CURRENT_SOURCE_DIR}/../../engine)
file(GLOB_RECURSE SRC ${E}/src/*.cpp ${E}/third_party/*.c ${E}/render_gles/src/*.cpp)
add_executable(croquis croquis.cpp ${SRC})
target_include_directories(croquis PRIVATE ${E}/include ${E}/src ${E}/third_party ${E}/render_gles/include)
target_link_libraries(croquis PRIVATE z EGL GLESv2)
