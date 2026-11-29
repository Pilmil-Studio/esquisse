# Mesures de performance du moteur (hors suite de tests : le CMakeLists principal est figé).
# Projet autonome : il compile les sources du moteur avec le rendu CPU, sans GoogleTest.
#   PC :
#     CM=~/Android/Sdk/cmake/4.1.2/bin
#     $CM/cmake -S engine/tests/bench -B build-bench -G Ninja -DCMAKE_MAKE_PROGRAM=$CM/ninja -DCMAKE_BUILD_TYPE=Release
#     $CM/cmake --build build-bench && /usr/bin/time -f %M build-bench/engine_bench
#   Tablette (armeabi-v7a) : même commande avec la chaîne d'outils du NDK, puis
#     adb push engine_bench /data/local/tmp && adb shell 'TMPDIR=/data/local/tmp /data/local/tmp/engine_bench'
cmake_minimum_required(VERSION 3.22)
project(esquisse_bench CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(ENGINE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
  ${ENGINE_DIR}/src/*.cpp
  ${ENGINE_DIR}/third_party/*.c)
add_executable(engine_bench engine_bench.cc ${ENGINE_SOURCES})
target_include_directories(engine_bench PRIVATE
  ${ENGINE_DIR}/include ${ENGINE_DIR}/src ${ENGINE_DIR}/third_party)
target_link_libraries(engine_bench PRIVATE z)
find_package(Threads)
if(Threads_FOUND)
  target_link_libraries(engine_bench PRIVATE Threads::Threads)
endif()
