cmake_minimum_required(VERSION 3.24)

project(sm3dl_mass_aot_corpus LANGUAGES CXX)

set(SM3DL_MASS_AOT_GENERATED_DIR "" CACHE PATH
    "Directory containing dispatch.cpp, sm3dl_mass_generated.h and functions")
set(SM3DL_MASS_AOT_RUNTIME_ROOT "" CACHE PATH
    "Runtime include root containing recomp/a32_direct_runtime.h")
option(SM3DL_MASS_AOT_ENABLE_THINLTO
    "Retain LLVM IR in the archive for final-link ThinLTO" OFF)

if(NOT EXISTS "${SM3DL_MASS_AOT_GENERATED_DIR}/dispatch.cpp" OR
   NOT EXISTS "${SM3DL_MASS_AOT_GENERATED_DIR}/sm3dl_mass_generated.h")
    message(FATAL_ERROR "SM3DL_MASS_AOT_GENERATED_DIR is incomplete")
endif()
if(NOT EXISTS "${SM3DL_MASS_AOT_RUNTIME_ROOT}/recomp/a32_direct_runtime.h")
    message(FATAL_ERROR "SM3DL_MASS_AOT_RUNTIME_ROOT is incomplete")
endif()

file(GLOB _sm3dl_mass_aot_shards CONFIGURE_DEPENDS
    "${SM3DL_MASS_AOT_GENERATED_DIR}/functions/shard_*.cpp")
if(NOT _sm3dl_mass_aot_shards)
    message(FATAL_ERROR "No generated mass-AOT shards were found")
endif()

add_library(sm3dl_mass_aot_corpus STATIC
    "${SM3DL_MASS_AOT_GENERATED_DIR}/sm3dl_mass_generated.h"
    "${SM3DL_MASS_AOT_GENERATED_DIR}/dispatch.cpp"
    ${_sm3dl_mass_aot_shards})
target_compile_features(sm3dl_mass_aot_corpus PUBLIC cxx_std_17)
target_include_directories(sm3dl_mass_aot_corpus PRIVATE
    "${SM3DL_MASS_AOT_GENERATED_DIR}"
    "${SM3DL_MASS_AOT_RUNTIME_ROOT}"
    "${SM3DL_MASS_AOT_RUNTIME_ROOT}/../upstream/recomp")

if(MSVC)
    set_property(TARGET sm3dl_mass_aot_corpus PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_compile_options(sm3dl_mass_aot_corpus PRIVATE /O2 /Ob2 /w)
else()
    target_compile_options(sm3dl_mass_aot_corpus PRIVATE -O2 -w)
endif()

if(SM3DL_MASS_AOT_ENABLE_THINLTO)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "ThinLTO requires Clang")
    endif()
    target_compile_options(sm3dl_mass_aot_corpus PRIVATE -flto=thin)
endif()

set_target_properties(sm3dl_mass_aot_corpus PROPERTIES
    OUTPUT_NAME "sm3dl-a32-mass-aot")
