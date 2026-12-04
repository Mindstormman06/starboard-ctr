cmake_minimum_required(VERSION 3.26 FATAL_ERROR)

project(Sm3dlWholeAotProduct LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

foreach(required_variable IN ITEMS
        SM3DL_REPO_ROOT
        SM3DL_WHOLE_AOT_GENERATED_DIR
        SM3DL_NLOHMANN_INCLUDE_DIR)
    if(NOT DEFINED ${required_variable} OR
       NOT EXISTS "${${required_variable}}")
        message(FATAL_ERROR
            "${required_variable} must name an existing product input")
    endif()
endforeach()

file(GLOB whole_aot_shards CONFIGURE_DEPENDS
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_shard_*.cpp")
list(LENGTH whole_aot_shards whole_aot_shard_count)
if(NOT whole_aot_shard_count EQUAL 256)
    message(FATAL_ERROR
        "Expected 256 whole-AOT shards, found ${whole_aot_shard_count}")
endif()

add_library(sm3dl_native_whole_aot STATIC
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_generated.cpp"
    ${whole_aot_shards})

target_include_directories(sm3dl_native_whole_aot PRIVATE
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}"
    "${SM3DL_REPO_ROOT}/tools/sm3dl/native_game_runtime"
    "${SM3DL_REPO_ROOT}/tools/sm3dl/native_a32_runtime"
    "${SM3DL_REPO_ROOT}/tools/sm3dl/native_a32_runtime/upstream"
    "${SM3DL_NLOHMANN_INCLUDE_DIR}")

target_compile_definitions(sm3dl_native_whole_aot PRIVATE
    NOMINMAX
    SM3DL_NATIVE_GENERATED_WHOLE_AOT=1)

if(MSVC)
    target_compile_options(sm3dl_native_whole_aot PRIVATE
        /O2
        /Ob2
        /bigobj
        /fp:strict
        /w
        /Z7
        /Zc:preprocessor)
    set_property(TARGET sm3dl_native_whole_aot PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    message(FATAL_ERROR
        "The pinned whole-AOT product archive currently requires clang-cl")
endif()

set_target_properties(sm3dl_native_whole_aot PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    OUTPUT_NAME "sm3dl_native_whole_aot")
