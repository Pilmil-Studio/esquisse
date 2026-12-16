# Rendu Metal (iOS / iPadOS). Point d'entrée autonome, utilisé par scripts/build-ios-xcframework.sh :
#   cmake -S engine/render_metal -B build/ios/device -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos ...
# Peut aussi être inclus après la cible esquisse_engine (add_subdirectory).
cmake_minimum_required(VERSION 3.22)
project(esquisse_render_metal LANGUAGES C CXX OBJCXX)

if(NOT APPLE)
  message(FATAL_ERROR "Le rendu Metal ne se construit que sur macOS, avec Xcode.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

set(ENGINE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/..)

# Cœur du moteur. engine/CMakeLists.txt n'est pas inclus : hors Android, il construit aussi le rendu GLES (EGL) et
# les tests googletest. La liste des sources et des dossiers d'en-têtes doit rester la même que la sienne.
if(NOT TARGET esquisse_engine)
  file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS
    ${ENGINE_DIR}/src/*.cpp
    ${ENGINE_DIR}/third_party/*.c)
  add_library(esquisse_engine STATIC ${ENGINE_SOURCES})
  target_include_directories(esquisse_engine PUBLIC
    ${ENGINE_DIR}/include
    ${ENGINE_DIR}/src
    ${ENGINE_DIR}/third_party)
  target_compile_options(esquisse_engine PRIVATE -Wall -Wextra)
  target_link_libraries(esquisse_engine PUBLIC z)
endif()
# Le SDK Apple ne déclare pas fdatasync (engine/src/doc/posix_io.cpp) : fsync, même garantie ou plus forte.
target_compile_definitions(esquisse_engine PRIVATE fdatasync=fsync)

# Shaders : compilés pour le SDK visé puis embarqués dans la bibliothèque (rien à copier dans l'appli).
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
  set(ESQ_METAL_SDK iphonesimulator)
  set(ESQ_METAL_MIN -mios-simulator-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET})
else()
  set(ESQ_METAL_SDK iphoneos)
  set(ESQ_METAL_MIN -mios-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET})
endif()
if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  message(FATAL_ERROR "CMAKE_OSX_DEPLOYMENT_TARGET est requis (16.0).")
endif()

set(ESQ_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${ESQ_GEN_DIR})
add_custom_command(
  OUTPUT ${ESQ_GEN_DIR}/esq_shaders.metallib
  COMMAND xcrun -sdk ${ESQ_METAL_SDK} metal -Wall ${ESQ_METAL_MIN}
          -o ${ESQ_GEN_DIR}/esq_shaders.metallib ${CMAKE_CURRENT_SOURCE_DIR}/src/MetalShaders.metal
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/MetalShaders.metal ${CMAKE_CURRENT_SOURCE_DIR}/src/MetalShaderTypes.h
  VERBATIM)
add_custom_command(
  OUTPUT ${ESQ_GEN_DIR}/esq_metallib.h
  COMMAND sh -c "xxd -i esq_shaders.metallib > esq_metallib.h"
  DEPENDS ${ESQ_GEN_DIR}/esq_shaders.metallib
  WORKING_DIRECTORY ${ESQ_GEN_DIR}
  VERBATIM)

add_library(esquisse_render_metal STATIC
  src/MetalRenderBackend.mm
  ${ESQ_GEN_DIR}/esq_metallib.h)
target_include_directories(esquisse_render_metal
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${ESQ_GEN_DIR})
target_compile_definitions(esquisse_render_metal PRIVATE ESQ_EMBEDDED_METALLIB)
target_compile_options(esquisse_render_metal PRIVATE -fobjc-arc -Wall -Wextra)
target_link_libraries(esquisse_render_metal PUBLIC
  esquisse_engine
  "-framework Foundation"
  "-framework Metal"
  "-framework QuartzCore"
  "-framework CoreGraphics")
