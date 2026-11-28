# Moteur Esquisse : bibliothèque C++17 sans dépendance Android ni GL.
# Build hôte pour les tests :
#   CM=~/Android/Sdk/cmake/4.1.2/bin
#   $CM/cmake -S engine -B build-host -G Ninja -DCMAKE_MAKE_PROGRAM=$CM/ninja
#   $CM/cmake --build build-host && $CM/ctest --test-dir build-host --output-on-failure
cmake_minimum_required(VERSION 3.22)
project(esquisse_engine CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Chaque tâche ajoute ses fichiers dans son propre dossier : ne pas modifier ce fichier.
file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/*.c)
add_library(esquisse_engine STATIC ${ENGINE_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/src/engine_placeholder.cpp)
target_include_directories(esquisse_engine PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
if(NOT MSVC)
  target_compile_options(esquisse_engine PRIVATE -Wall -Wextra)
endif()

if(NOT ANDROID)
  include(FetchContent)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(googletest)
  enable_testing()
  file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp)
  add_executable(engine_tests ${TEST_SOURCES})
  target_link_libraries(engine_tests PRIVATE esquisse_engine GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(engine_tests)
endif()
