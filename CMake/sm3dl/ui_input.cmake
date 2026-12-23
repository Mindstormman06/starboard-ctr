# Input library, control configuration, A32 input, and their tests.
# Included from the root CMakeLists.txt, in its scope.

add_library(three_ds_recomp_input STATIC EXCLUDE_FROM_ALL
    tools/three_ds/input/three_ds_input.cpp
    tools/three_ds/input/three_ds_motion_composition.cpp
)
target_include_directories(three_ds_recomp_input PUBLIC
    tools/three_ds/input
)
sm3dl_target_defaults(three_ds_recomp_input FOLDER Tools)

add_executable(three_ds_recomp_input_tests EXCLUDE_FROM_ALL
    tools/three_ds/input/three_ds_input_tests.cpp
)
target_link_libraries(three_ds_recomp_input_tests PRIVATE
    three_ds_recomp_input)
target_compile_options(three_ds_recomp_input_tests PRIVATE
    "${WARNING_OVERRIDE}")
sm3dl_target_defaults(three_ds_recomp_input_tests NO_WARNING_OVERRIDE FOLDER Tests)

# Imported dependencies found in the renderer directory are not visible here.
if (NOT TARGET SDL2::SDL2 AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|Darwin)$")
    find_package(SDL2 REQUIRED)
endif()
if (TARGET SDL2::SDL2)
    add_executable(three_ds_sdl_controller_tests EXCLUDE_FROM_ALL
        tools/three_ds/input/three_ds_sdl_controller_tests.cpp)
    target_link_libraries(three_ds_sdl_controller_tests PRIVATE three_ds_recomp_input SDL2::SDL2)
    sm3dl_target_defaults(three_ds_sdl_controller_tests NO_WARNING_OVERRIDE FOLDER Tests)
endif()

add_library(sm3dl_native_control_config STATIC EXCLUDE_FROM_ALL
    tools/sm3dl/native_game_runtime/sm3dl_native_control_config.cpp
)
target_include_directories(sm3dl_native_control_config PUBLIC
    tools/sm3dl/native_game_runtime
)
target_link_libraries(sm3dl_native_control_config PUBLIC
    nlohmann_json::nlohmann_json
    three_ds_recomp_input)
target_compile_options(sm3dl_native_control_config PRIVATE
    "${WARNING_OVERRIDE}")
sm3dl_target_defaults(sm3dl_native_control_config NO_WARNING_OVERRIDE FOLDER Tools)

add_library(sm3dl_native_a32_input STATIC EXCLUDE_FROM_ALL
    tools/sm3dl/native_game_runtime/sm3dl_native_a32_input.cpp
)
target_include_directories(sm3dl_native_a32_input PUBLIC
    tools/sm3dl/native_game_runtime
)
target_include_directories(sm3dl_native_a32_input PRIVATE
    runtime/three_ds_recomp/include
)
target_link_libraries(sm3dl_native_a32_input PUBLIC
    nlohmann_json::nlohmann_json
    sm3dl_native_control_config)
sm3dl_target_defaults(sm3dl_native_a32_input FOLDER Tools)

add_executable(sm3dl_native_a32_input_tests EXCLUDE_FROM_ALL
    tools/sm3dl/native_game_runtime/sm3dl_native_a32_input_tests.cpp
)
target_include_directories(sm3dl_native_a32_input_tests PRIVATE
    runtime/three_ds_recomp/include
)
target_link_libraries(sm3dl_native_a32_input_tests PRIVATE
    sm3dl_native_a32_input)
sm3dl_target_defaults(sm3dl_native_a32_input_tests FOLDER Tests)

# Input bench: a walk recorded after the boot warp replays frame for frame
# (sm3dl_input_bench.h; config/bench_record, config/bench_replay).
add_executable(sm3dl_input_bench_tests EXCLUDE_FROM_ALL
    tools/sm3dl/native_game_runtime/sm3dl_input_bench_tests.cpp
)
target_link_libraries(sm3dl_input_bench_tests PRIVATE
    sm3dl_native_a32_input)
sm3dl_target_defaults(sm3dl_input_bench_tests FOLDER Tests)
