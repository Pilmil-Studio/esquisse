cmake_minimum_required(VERSION 3.22.1)
project(esquisse LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Optimisation -O2 et sections séparées pour que l'éditeur de liens retire le code mort.
add_compile_options(-O2 -ffunction-sections -fdata-sections -fvisibility=hidden $<$<COMPILE_LANGUAGE:CXX>:-fvisibility-inlines-hidden>)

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

# Symboles retirés : seuls les points d'entrée JNI (JNIEXPORT, visibilité par défaut) restent exportés ;
# --strip-all supprime la table des symboles de la bibliothèque finale.
target_link_options(esquisse PRIVATE -Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,--strip-all)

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
