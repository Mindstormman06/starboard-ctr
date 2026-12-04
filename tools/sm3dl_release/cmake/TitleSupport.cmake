function(sm3dl_add_title_support root pinned)
    set(a32 "${root}/tools/sm3dl/native_a32_runtime")
    set(host "${root}/tools/sm3dl/native_game_runtime")
    add_library(sm3dl_title_whole_aot_support STATIC EXCLUDE_FROM_ALL
        "${host}/sm3dl_native_a32_memory.cpp"
        "${host}/sm3dl_native_a32_memory_bus_defaults.cpp"
        "${pinned}/recomp/a32_vfp_binary64.cpp"
        "${a32}/sm3dl_native_a32_vfp_ops.cpp"
        "${pinned}/recomp/a32_vfp_transport.cpp")
    target_include_directories(sm3dl_title_whole_aot_support PUBLIC
        "${host}" "${pinned}" "${pinned}/recomp"
        "${a32}" "${a32}/mass_cpp")
    target_link_libraries(sm3dl_title_whole_aot_support PUBLIC nlohmann_json::nlohmann_json)
    target_compile_features(sm3dl_title_whole_aot_support PUBLIC cxx_std_20)
    set_target_properties(sm3dl_title_whole_aot_support PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    if(MSVC)
        target_compile_options(sm3dl_title_whole_aot_support PRIVATE /EHsc)
    endif()
    if(WIN32)
        target_compile_definitions(sm3dl_title_whole_aot_support PRIVATE NOMINMAX)
        set_property(TARGET sm3dl_title_whole_aot_support PROPERTY
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
    set_property(TARGET sm3dl_title_whole_aot_support PROPERTY FOLDER Tools)
endfunction()
