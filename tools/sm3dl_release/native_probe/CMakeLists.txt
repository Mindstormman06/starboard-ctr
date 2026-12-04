cmake_minimum_required(VERSION 3.21)
project(Sm3dlNativeProbe LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT TARGET nlohmann_json::nlohmann_json)
    find_package(nlohmann_json CONFIG REQUIRED)
endif()
get_filename_component(SM3DL_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/TitleSupport.cmake")
sm3dl_add_title_support("${SM3DL_ROOT}" "${SM3DL_ROOT}/tools/sm3dl/native_a32_runtime/upstream")

# Exercise the real loader without configuring SDL, graphics SDKs, UI or a title.
set(host "${SM3DL_ROOT}/tools/sm3dl/native_game_runtime")
add_executable(sm3dl_runtime_layout_tests EXCLUDE_FROM_ALL
    "${host}/sm3dl_runtime_layout.cpp"
    "${host}/sm3dl_runtime_layout_tests.cpp")
target_link_libraries(sm3dl_runtime_layout_tests PRIVATE nlohmann_json::nlohmann_json)
set(pinned "${SM3DL_ROOT}/tools/sm3dl/native_a32_runtime/upstream/recomp")
add_executable(sm3dl_native_direct_aot_tests EXCLUDE_FROM_ALL
    "${host}/sm3dl_native_direct_aot_tests.cpp"
    "${host}/sm3dl_native_direct_aot.cpp"
    "${pinned}/a32_core.cpp"
    "${pinned}/a32_core_alu.cpp"
    "${pinned}/a32_core_memory.cpp"
    "${pinned}/a32_runtime.cpp")
target_compile_definitions(sm3dl_native_direct_aot_tests PRIVATE
    SM3DL_NATIVE_DIRECT_AOT_PLUGIN=1 SM3DL_NATIVE_GENERATED_WHOLE_AOT=1 NOMINMAX)
target_link_libraries(sm3dl_native_direct_aot_tests PRIVATE
    sm3dl_title_whole_aot_support ${CMAKE_DL_LIBS})
if(WIN32)
    set_property(TARGET sm3dl_native_direct_aot_tests PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(sm3dl_probe_empty_title SHARED EXCLUDE_FROM_ALL
    "${host}/sm3dl_title_aot_stub.cpp")
target_link_libraries(sm3dl_probe_empty_title PRIVATE sm3dl_title_whole_aot_support)
set_target_properties(sm3dl_probe_empty_title PROPERTIES PREFIX "")
if(WIN32)
    target_compile_definitions(sm3dl_probe_empty_title PRIVATE NOMINMAX)
    set_property(TARGET sm3dl_probe_empty_title PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
