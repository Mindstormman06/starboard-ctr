# Real F1 widgets, with a private instrumented ImGui and no window or ROM.
add_executable(sm3dl_prebackend_budget_tests EXCLUDE_FROM_ALL prebackend_budget_tests.cpp)
target_compile_features(sm3dl_prebackend_budget_tests PRIVATE cxx_std_20)
add_executable(sm3dl_cpu_phase_probe_tests EXCLUDE_FROM_ALL
    ../../sm3dl/native_game_runtime/sm3dl_cpu_phase_probe_tests.cpp)
target_compile_features(sm3dl_cpu_phase_probe_tests PRIVATE cxx_std_20)
target_compile_definitions(sm3dl_cpu_phase_probe_tests PRIVATE SM3DL_ENABLE_CPU_PHASE_PROBE=1)

FetchContent_GetProperties(ImGui SOURCE_DIR _f1_imgui_source)
add_executable(sm3dl_f1_settings_smoke EXCLUDE_FROM_ALL
    f1_settings_panel_smoke.cpp
    ../../sm3dl/native_game_runtime/sm3dl_native_controls_settings_panel.cpp
    ../../sm3dl/native_game_runtime/sm3dl_top_screen_settings_panel.cpp
    ../../sm3dl/native_game_runtime/sm3dl_game_language.cpp
    ../../sm3dl/native_game_runtime/sm3dl_game_language_panel.cpp
    ../../sm3dl/native_game_runtime/sm3dl_scene_environment.cpp
    ../../sm3dl/native_game_runtime/sm3dl_scene_environment_blend.cpp
    ../../sm3dl/native_game_runtime/sm3dl_light_gizmo.cpp
    ../../sm3dl/native_game_runtime/sm3dl_scene_environment_codec.cpp
    ../../sm3dl/native_game_runtime/sm3dl_scene_environment_panel.cpp
    ../../sm3dl/native_game_runtime/sm3dl_savestate_panel.cpp
    ../../sm3dl/native_game_runtime/sm3dl_savestate_library.cpp
    ${_f1_imgui_source}/imgui.cpp
    ${_f1_imgui_source}/imgui_draw.cpp
    ${_f1_imgui_source}/imgui_tables.cpp
    ${_f1_imgui_source}/imgui_widgets.cpp)
target_compile_features(sm3dl_f1_settings_smoke PRIVATE cxx_std_20)
target_compile_definitions(sm3dl_f1_settings_smoke PRIVATE IMGUI_ENABLE_TEST_ENGINE)
target_include_directories(sm3dl_f1_settings_smoke PRIVATE
    ${_f1_imgui_source}
    ${PROJECT_SOURCE_DIR}/runtime/three_ds_recomp/src/fast/renderer)
target_link_libraries(sm3dl_f1_settings_smoke PRIVATE
    three_ds_recomp_runtime sm3dl_ui_topscreen sm3dl_native_control_config)
# The MXAO controls are labelled by the iMMERSE module, a separate library the
# runtime loads from beside the executable: copied beside the smoke test.
if(TARGET sm3dl_immerse)
    target_compile_definitions(sm3dl_f1_settings_smoke PRIVATE ENABLE_SM3DL_IMMERSE)
    add_dependencies(sm3dl_f1_settings_smoke sm3dl_immerse)
    add_custom_command(TARGET sm3dl_f1_settings_smoke POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:sm3dl_immerse>" "$<TARGET_FILE_DIR:sm3dl_f1_settings_smoke>")
endif()
if(WIN32)
    target_compile_definitions(sm3dl_f1_settings_smoke PRIVATE NOMINMAX)
    set_property(TARGET sm3dl_f1_settings_smoke PROPERTY MSVC_RUNTIME_LIBRARY
        "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
set_property(TARGET sm3dl_f1_settings_smoke PROPERTY FOLDER Tests)
