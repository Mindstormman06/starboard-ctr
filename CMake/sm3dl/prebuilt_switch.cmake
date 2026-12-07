# Fast Switch consumer build using a prebuilt dump-free runtime archive
# (SM3DL_PREBUILT_RUNTIME_DIR). Compiles only the user's generated whole-AOT
# shards plus the thin game-executable wrapper and links them against the
# prebuilt port and third-party static libraries.
# Included from the root CMakeLists.txt when SM3DL_PREBUILT_RUNTIME_DIR is set.

get_filename_component(_sm3dl_prebuilt_dir "${SM3DL_PREBUILT_RUNTIME_DIR}" ABSOLUTE)
set(_sm3dl_prebuilt_manifest "${_sm3dl_prebuilt_dir}/manifest.json")
if (NOT EXISTS "${_sm3dl_prebuilt_manifest}")
    message(FATAL_ERROR
        "SM3DL_PREBUILT_RUNTIME_DIR does not contain manifest.json: ${_sm3dl_prebuilt_manifest}")
endif()

file(READ "${_sm3dl_prebuilt_manifest}" _sm3dl_prebuilt_json)
string(JSON _sm3dl_prebuilt_format GET "${_sm3dl_prebuilt_json}" format)
if (NOT _sm3dl_prebuilt_format STREQUAL "sm3dl_switch_prebuilt_runtime_v1")
    message(FATAL_ERROR
        "Unsupported prebuilt Switch runtime format: ${_sm3dl_prebuilt_format}")
endif()

# Options shared with the standard build so kit/inside.sh passes identical flags.
set(SM3DL_PINNED_A32_ROOT
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/sm3dl/native_a32_runtime/upstream")
set(SM3DL_WHOLE_AOT_GENERATED_DIR
    "${CMAKE_BINARY_DIR}/sm3dl_whole_aot_cpp"
    CACHE PATH "Generated whole-function SM3DL A32 C++ AOT shards")
set(SM3DL_WHOLE_AOT_MAX_PARALLEL_COMPILES "2" CACHE STRING
    "Maximum concurrent whole-AOT shard compilations")
set(SM3DL_WHOLE_AOT_GCSE_MEMORY_KB "" CACHE STRING
    "--param=max-gcse-memory for generated shards (GCC)")
option(SM3DL_WHOLE_AOT_PCH
    "Use a precompiled header for generated whole-AOT C++ shards" OFF)
set(SM3DL_WHOLE_AOT_EXTRA_FLAGS "" CACHE STRING
    "Extra compile flags for the generated game code (semicolon list)")
option(SM3DL_WHOLE_AOT_LEAN_STATS
    "Compile out whole-AOT per-call statistics (summary-only counters)" ON)
option(SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS
    "Generated blocks test for a block-entry hook" OFF)
set(SM3DL_WHOLE_AOT_PROFILE_MODE "none" CACHE STRING
    "Whole-AOT profile mode (none or use)")
set(SM3DL_WHOLE_AOT_PROFILE_FILE "" CACHE PATH
    "Directory holding GCC .gcda profile counters when SM3DL_WHOLE_AOT_PROFILE_MODE=use")
set(SM3DL_SWITCH_HEAP_MB 0 CACHE STRING
    "Heap size in MiB for the NRO (0: all available memory)")
set(SM3DL_SWITCH_NRO_NAME
    "Super Mario 3D Land" CACHE STRING
    "Homebrew menu name of the NRO")
set(SM3DL_SWITCH_NRO_AUTHOR "sm3dl port" CACHE STRING
    "Homebrew menu author of the NRO")
set(SM3DL_SWITCH_NRO_VERSION "0.1.0" CACHE STRING
    "Homebrew menu version of the NRO")
set(SM3DL_SWITCH_NRO_ICON
    "${CMAKE_CURRENT_SOURCE_DIR}/res/switch/icon.jpg" CACHE FILEPATH
    "256x256 JPEG icon of the NRO")

string(JSON _sm3dl_prebuilt_beh GET "${_sm3dl_prebuilt_json}" block_entry_hooks)
set(_sm3dl_requested_beh "OFF")
if (SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS)
    set(_sm3dl_requested_beh "ON")
endif()
if ((_sm3dl_prebuilt_beh AND NOT SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS) OR
    (NOT _sm3dl_prebuilt_beh AND SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS))
    message(FATAL_ERROR
        "Prebuilt Switch runtime block_entry_hooks=${_sm3dl_prebuilt_beh} does not match "
        "SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS=${_sm3dl_requested_beh}")
endif()

# Validate every static library and object referenced by the manifest.
string(JSON _sm3dl_prebuilt_lib_count LENGTH "${_sm3dl_prebuilt_json}" libraries)
set(_sm3dl_prebuilt_libs)
math(EXPR _sm3dl_prebuilt_last "${_sm3dl_prebuilt_lib_count} - 1")
foreach(_sm3dl_idx RANGE 0 ${_sm3dl_prebuilt_last})
    string(JSON _sm3dl_lib_rel GET "${_sm3dl_prebuilt_json}" libraries ${_sm3dl_idx})
    set(_sm3dl_lib_abs "${_sm3dl_prebuilt_dir}/${_sm3dl_lib_rel}")
    if (NOT EXISTS "${_sm3dl_lib_abs}")
        message(FATAL_ERROR "Missing prebuilt Switch library: ${_sm3dl_lib_abs}")
    endif()
    list(APPEND _sm3dl_prebuilt_libs "${_sm3dl_lib_abs}")
endforeach()

string(JSON _sm3dl_unwind_rel GET "${_sm3dl_prebuilt_json}" unwind_obj)
set(_sm3dl_switch_unwind_obj "${_sm3dl_prebuilt_dir}/${_sm3dl_unwind_rel}")
if (NOT EXISTS "${_sm3dl_switch_unwind_obj}")
    message(FATAL_ERROR "Missing prebuilt unwind object: ${_sm3dl_switch_unwind_obj}")
endif()

# Required devkitPro portlibs and libnx libraries (same as switch.cmake).
find_package(SDL2 REQUIRED)
find_package(ZLIB REQUIRED)
find_library(GLAD_LIBRARY glad HINTS "${DEVKITPRO}/portlibs/switch/lib" REQUIRED)
find_library(EGL_LIBRARY EGL HINTS "${DEVKITPRO}/portlibs/switch/lib" REQUIRED)
find_library(GLAPI_LIBRARY glapi HINTS "${DEVKITPRO}/portlibs/switch/lib" REQUIRED)
find_library(DRM_NOUVEAU_LIBRARY drm_nouveau HINTS "${DEVKITPRO}/portlibs/switch/lib" REQUIRED)
find_library(DEKO3D_LIBRARY deko3d HINTS "${DEVKITPRO}/libnx/lib" REQUIRED)

add_compile_definitions(
    _POSIX_C_SOURCE=200809L
    SPDLOG_PREVENT_CHILD_FD)

set(_sm3dl_prebuilt_inc "${_sm3dl_prebuilt_dir}/include")

# Generated whole-AOT library compiled from the user's dump.
set(_sm3dl_whole_aot_generated_header
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_generated.h")
set(_sm3dl_whole_aot_generated_source
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_generated.cpp")
if (NOT EXISTS "${_sm3dl_whole_aot_generated_header}" OR
    NOT EXISTS "${_sm3dl_whole_aot_generated_source}")
    message(FATAL_ERROR
        "Generated whole-AOT sources not found in ${SM3DL_WHOLE_AOT_GENERATED_DIR}")
endif()

file(GLOB _sm3dl_whole_aot_generated_shards CONFIGURE_DEPENDS
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_shard_*.cpp")
# Order shards largest-first so Ninja eliminates straggler tail idle cores.
set(_sm3dl_shard_sized_entries)
foreach(_sm3dl_shard_path IN LISTS _sm3dl_whole_aot_generated_shards)
    file(SIZE "${_sm3dl_shard_path}" _sm3dl_shard_bytes)
    string(LENGTH "${_sm3dl_shard_bytes}" _sm3dl_shard_len)
    math(EXPR _sm3dl_shard_pad "12 - ${_sm3dl_shard_len}")
    string(REPEAT "0" ${_sm3dl_shard_pad} _sm3dl_shard_zeros)
    list(APPEND _sm3dl_shard_sized_entries
        "${_sm3dl_shard_zeros}${_sm3dl_shard_bytes}|${_sm3dl_shard_path}")
endforeach()
list(SORT _sm3dl_shard_sized_entries ORDER DESCENDING)
set(_sm3dl_whole_aot_generated_shards)
foreach(_sm3dl_shard_entry IN LISTS _sm3dl_shard_sized_entries)
    string(REGEX REPLACE "^[0-9]+\\|" "" _sm3dl_shard_path "${_sm3dl_shard_entry}")
    list(APPEND _sm3dl_whole_aot_generated_shards "${_sm3dl_shard_path}")
endforeach()

add_library(sm3dl_native_whole_aot STATIC EXCLUDE_FROM_ALL
    ${_sm3dl_whole_aot_generated_header}
    ${_sm3dl_whole_aot_generated_shards}
    ${_sm3dl_whole_aot_generated_source}
    tools/sm3dl/native_game_runtime/sm3dl_native_guest_overrides.cpp)
target_include_directories(sm3dl_native_whole_aot PRIVATE
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}"
    tools/sm3dl/native_game_runtime
    "${SM3DL_PINNED_A32_ROOT}"
    "${SM3DL_PINNED_A32_ROOT}/recomp"
    tools/sm3dl/native_a32_runtime
    tools/sm3dl/native_a32_runtime/mass_cpp
    "${_sm3dl_prebuilt_inc}")
target_compile_options(sm3dl_native_whole_aot PRIVATE
    "${WARNING_OVERRIDE}"
    -pipe
    -finline-functions)
if (SM3DL_WHOLE_AOT_EXTRA_FLAGS)
    target_compile_options(sm3dl_native_whole_aot PRIVATE
        ${SM3DL_WHOLE_AOT_EXTRA_FLAGS})
endif()
if (SM3DL_WHOLE_AOT_GCSE_MEMORY_KB AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(sm3dl_native_whole_aot PRIVATE
        "--param=max-gcse-memory=${SM3DL_WHOLE_AOT_GCSE_MEMORY_KB}")
endif()
target_compile_options(sm3dl_native_whole_aot PRIVATE
    -fno-fast-math
    -ffp-contract=off)
target_compile_definitions(sm3dl_native_whole_aot PRIVATE
    SM3DL_NATIVE_GENERATED_WHOLE_AOT=1)
if (SM3DL_WHOLE_AOT_LEAN_STATS)
    target_compile_definitions(sm3dl_native_whole_aot PRIVATE
        SM3DL_WHOLE_AOT_LEAN_STATS=1)
endif()
if (NOT SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS)
    target_compile_definitions(sm3dl_native_whole_aot PRIVATE
        SM3DL_WHOLE_AOT_NO_BLOCK_ENTRY_HOOKS=1)
endif()
if (SM3DL_WHOLE_AOT_PROFILE_MODE STREQUAL "use")
    if (NOT IS_DIRECTORY "${SM3DL_WHOLE_AOT_PROFILE_FILE}")
        message(FATAL_ERROR
            "With GCC, SM3DL_WHOLE_AOT_PROFILE_FILE must be the "
            "directory holding the collected .gcda files")
    endif()
    target_compile_options(sm3dl_native_whole_aot PRIVATE
        "-fprofile-use=${SM3DL_WHOLE_AOT_PROFILE_FILE}"
        "-fprofile-prefix-path=${CMAKE_BINARY_DIR}"
        -fprofile-partial-training
        -Wno-missing-profile
        -Wno-error=coverage-mismatch)
elseif (NOT SM3DL_WHOLE_AOT_PROFILE_MODE STREQUAL "none")
    message(FATAL_ERROR
        "Unsupported SM3DL_WHOLE_AOT_PROFILE_MODE in prebuilt Switch build: "
        "${SM3DL_WHOLE_AOT_PROFILE_MODE} (expected none or use)")
endif()
set(_sm3dl_whole_aot_internal_header
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_generated_internal.h")
if (SM3DL_WHOLE_AOT_PCH AND EXISTS "${_sm3dl_whole_aot_internal_header}")
    target_precompile_headers(sm3dl_native_whole_aot PRIVATE
        "${_sm3dl_whole_aot_internal_header}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory.h"
        <atomic>)
    set_source_files_properties(
        tools/sm3dl/native_game_runtime/sm3dl_native_guest_overrides.cpp
        PROPERTIES SKIP_PRECOMPILE_HEADERS TRUE)
endif()
set_property(GLOBAL APPEND PROPERTY JOB_POOLS
    sm3dl_whole_aot_compile=${SM3DL_WHOLE_AOT_MAX_PARALLEL_COMPILES})
set_property(TARGET sm3dl_native_whole_aot PROPERTY
    JOB_POOL_COMPILE sm3dl_whole_aot_compile)

# Product build header (git hash / build flags).
set(SM3DL_PRODUCT_PLUGIN 0)
set(SM3DL_PRODUCT_NRI 0)
set(SM3DL_PRODUCT_EXPERIMENTAL_GI 0)
set(SM3DL_PRODUCT_DEVELOPER_TOOLS 0)
configure_file(
    tools/sm3dl/native_game_runtime/sm3dl_product_build.h.in
    "${CMAKE_CURRENT_BINARY_DIR}/sm3dl-product/sm3dl_product_build.h" @ONLY)

# Thin Switch game executable: compiles only the compiled-function bridge and
# the 11 core/Switch entry & allocator-wrapper sources.
add_executable(sm3dl_native_game EXCLUDE_FROM_ALL
    tools/sm3dl/native_game_runtime/sm3dl_native_compiled_functions.cpp
    tools/sm3dl/native_game_runtime/sm3dl_native_game.cpp
    tools/sm3dl/native_game_runtime/sm3dl_product_info.cpp
    tools/sm3dl/native_game_runtime/sm3dl_native_game_bootstrap.cpp
    tools/sm3dl/native_game_runtime/sm3dl_native_game_launch_profile.cpp
    tools/sm3dl/native_game_runtime/sm3dl_hang_watchdog.cpp
    tools/sm3dl/native_game_runtime/sm3dl_game_language.cpp
    tools/sm3dl/native_game_runtime/sm3dl_switch_threads.cpp
    tools/sm3dl/native_game_runtime/sm3dl_switch_clocks.cpp
    tools/sm3dl/native_game_runtime/sm3dl_switch_vsync_clock.cpp
    tools/sm3dl/native_game_runtime/sm3dl_switch_guard_alloc.cpp
    tools/sm3dl/native_game_runtime/sm3dl_switch_heap_size.cpp
    "${_sm3dl_switch_unwind_obj}"
)
set_source_files_properties("${_sm3dl_switch_unwind_obj}" PROPERTIES
    EXTERNAL_OBJECT TRUE
    GENERATED TRUE)
set_source_files_properties(
    tools/sm3dl/native_game_runtime/sm3dl_native_compiled_functions.cpp
    PROPERTIES COMPILE_DEFINITIONS "SM3DL_NATIVE_GENERATED_WHOLE_AOT=1;SM3DL_GUEST_OVERRIDES=1")
set_source_files_properties(
    tools/sm3dl/native_game_runtime/sm3dl_switch_heap_size.cpp
    PROPERTIES COMPILE_DEFINITIONS "SM3DL_SWITCH_HEAP_MB=${SM3DL_SWITCH_HEAP_MB}")

target_include_directories(sm3dl_native_game PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/sm3dl-product"
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}"
    tools/sm3dl/native_demo_host
    tools/sm3dl/native_game_runtime
    tools/sm3dl/native_pica_frontend
    tools/three_ds/input
    "${SM3DL_PINNED_A32_ROOT}"
    "${SM3DL_PINNED_A32_ROOT}/recomp"
    tools/sm3dl/native_a32_runtime
    tools/sm3dl/native_a32_runtime/mass_cpp
    runtime/three_ds_recomp/include
    runtime/three_ds_recomp/src
    "${_sm3dl_prebuilt_inc}"
    "${_sm3dl_prebuilt_inc}/imgui"
    "${_sm3dl_prebuilt_inc}/imgui/backends"
    "${DEVKITPRO}/portlibs/switch/include"
)
target_compile_definitions(sm3dl_native_game PRIVATE
    SM3DL_NATIVE_A32_WINDOW_AVAILABLE=1)
target_compile_options(sm3dl_native_game PRIVATE "${WARNING_OVERRIDE}")
target_link_options(sm3dl_native_game PRIVATE
    -Wl,--wrap=pthread_create -Wl,--wrap=threadCreate
    -Wl,--wrap=SDL_SetThreadPriority
    -Wl,--wrap=_malloc_r -Wl,--wrap=_memalign_r -Wl,--wrap=_free_r -Wl,--wrap=_realloc_r
    -Wl,--wrap=_calloc_r -Wl,--wrap=_malloc_usable_size_r)
target_link_libraries(sm3dl_native_game PRIVATE
    -Wl,--start-group
    sm3dl_native_whole_aot
    ${_sm3dl_prebuilt_libs}
    -Wl,--end-group
    SDL2::SDL2
    ZLIB::ZLIB
    ${GLAD_LIBRARY}
    ${EGL_LIBRARY}
    ${GLAPI_LIBRARY}
    ${DRM_NOUVEAU_LIBRARY}
    ${DEKO3D_LIBRARY}
    nx
    m
)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(TARGET sm3dl_native_game POST_BUILD
    COMMAND ${Python3_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/port/patch-switch-libgcc-unwind.py"
        --check-elf "$<TARGET_FILE:sm3dl_native_game>"
    COMMENT "Verifying sm3dl_native_game ELF has no FEAT_GCS unwind instructions"
    VERBATIM)
nx_generate_nacp(sm3dl_native_game.nacp
    NAME "${SM3DL_SWITCH_NRO_NAME}"
    AUTHOR "${SM3DL_SWITCH_NRO_AUTHOR}"
    VERSION "${SM3DL_SWITCH_NRO_VERSION}")
nx_create_nro(sm3dl_native_game
    NACP sm3dl_native_game.nacp
    ICON ${SM3DL_SWITCH_NRO_ICON})

message(STATUS "Using prebuilt Switch runtime from ${_sm3dl_prebuilt_dir} (${_sm3dl_prebuilt_lib_count} archives)")
