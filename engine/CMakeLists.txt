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
# zlib (PNG, ZIP/OpenRaster) : fournie par le système sur PC et par le NDK sur Android.
target_link_libraries(esquisse_engine PUBLIC z)

# Rendu GLES 3.0 : bibliothèque séparée (le cœur du moteur reste sans GL).
# Sur PC, elle se teste avec EGL sans écran (Mesa) ; option désactivable si EGL/GLES manquent.
option(ESQUISSE_BUILD_GLES "Construire le rendu GLES 3.0" ON)
if(ESQUISSE_BUILD_GLES)
  file(GLOB_RECURSE GLES_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/render_gles/src/*.cpp)
  add_library(esquisse_render_gles STATIC ${GLES_SOURCES})
  target_include_directories(esquisse_render_gles PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/render_gles/include)
  target_link_libraries(esquisse_render_gles PUBLIC esquisse_engine)
  if(ANDROID)
    target_link_libraries(esquisse_render_gles PUBLIC GLESv3 EGL)
  else()
    find_library(EGL_LIB EGL REQUIRED)
    find_library(GLES_LIB GLESv2 REQUIRED)
    target_link_libraries(esquisse_render_gles PUBLIC ${EGL_LIB} ${GLES_LIB})
  endif()
endif()

# Tests : sur PC, et sur la tablette si ESQUISSE_DEVICE_TESTS=ON (binaire lancé par adb shell).
option(ESQUISSE_DEVICE_TESTS "Construire les tests pour Android (adb shell)" OFF)
if(NOT ANDROID AND NOT APPLE)
  set(_ESQ_DEFAULT_VERIFY_CLI ON)
else()
  set(_ESQ_DEFAULT_VERIFY_CLI OFF)
endif()
option(ESQUISSE_BUILD_VERIFY_CLI "Construire l'outil CLI esquisse-verify" ${_ESQ_DEFAULT_VERIFY_CLI})
if(ESQUISSE_BUILD_VERIFY_CLI)
  find_package(OpenSSL REQUIRED)
  add_executable(esquisse_verify ${CMAKE_CURRENT_SOURCE_DIR}/tools/esquisse_verify.cpp)
  target_link_libraries(esquisse_verify PRIVATE esquisse_engine OpenSSL::Crypto)
  if(NOT MSVC)
    target_compile_options(esquisse_verify PRIVATE -Wall -Wextra -ffp-contract=off)
  endif()
endif()

if(NOT ANDROID OR ESQUISSE_DEVICE_TESTS)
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
  if(ESQUISSE_BUILD_VERIFY_CLI)
    add_test(NAME EsquisseVerifyCliHelp COMMAND esquisse_verify --help)
  endif()
  if(ESQUISSE_BUILD_GLES)
    file(GLOB_RECURSE GLES_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/render_gles/tests/*.cpp)
    if(GLES_TEST_SOURCES)
      # Catalogue de parité commun avec Metal (les contrôles sans GPU sont dans engine_tests).
      add_executable(gles_tests ${GLES_TEST_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/tests/parity/ParityCatalogue.cpp)
      target_link_libraries(gles_tests PRIVATE esquisse_render_gles GTest::gtest_main)
      gtest_discover_tests(gles_tests DISCOVERY_TIMEOUT 30)
    endif()
  endif()
endif()
