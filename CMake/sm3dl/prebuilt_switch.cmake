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
set(SM3DL_WHOLE_AOT_COLD_OPT_LEVEL "" CACHE STRING
    "Fast compile tier for cold whole-AOT shards (empty/none, Og, O1, Os, O0)")
set(SM3DL_WHOLE_AOT_COLD_SHARD_START "" CACHE STRING
    "First cold shard index (empty: read hot_shards from whole_aot_cpp_manifest.json)")
option(SM3DL_WHOLE_AOT_PCH
    "Use a precompiled header for generated whole-AOT C++ shards" OFF)
set(SM3DL_WHOLE_AOT_EXTRA_FLAGS "" CACHE STRING
    "Extra compile flags for the generated game code (semicolon list)")
option(SM3DL_WHOLE_AOT_LEAN_STATS
    "Compile out whole-AOT per-call statistics (summary-only counters)" ON)
option(SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS
    "Generated blocks test for a block-entry hook" OFF)
option(SM3DL_WHOLE_AOT_ASM_DEBUG
    "Keep DWARF line info in the generated .S shards (-g; off: -g0, about 40% less assembly time)" OFF)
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

set(_sm3dl_kit_support_bundled OFF)
string(JSON _sm3dl_kit_support_json ERROR_VARIABLE _sm3dl_ks_err
    GET "${_sm3dl_prebuilt_json}" kit_support_bundled)
if (NOT _sm3dl_ks_err AND _sm3dl_kit_support_json)
    set(_sm3dl_kit_support_bundled ON)
endif()

set(_sm3dl_prebuilt_extra_objs)
string(JSON _sm3dl_extra_obj_count ERROR_VARIABLE _sm3dl_eo_err
    LENGTH "${_sm3dl_prebuilt_json}" extra_objs)
if (NOT _sm3dl_eo_err AND _sm3dl_extra_obj_count GREATER 0)
    math(EXPR _sm3dl_eo_last "${_sm3dl_extra_obj_count} - 1")
    foreach(_sm3dl_idx RANGE 0 ${_sm3dl_eo_last})
        string(JSON _sm3dl_obj_rel GET "${_sm3dl_prebuilt_json}" extra_objs ${_sm3dl_idx})
        set(_sm3dl_obj_abs "${_sm3dl_prebuilt_dir}/${_sm3dl_obj_rel}")
        if (NOT EXISTS "${_sm3dl_obj_abs}")
            message(FATAL_ERROR "Missing prebuilt entry object: ${_sm3dl_obj_abs}")
        endif()
        list(APPEND _sm3dl_prebuilt_extra_objs "${_sm3dl_obj_abs}")
    endforeach()
endif()
if (_sm3dl_kit_support_bundled AND NOT _sm3dl_prebuilt_extra_objs)
    set(_sm3dl_kit_support_bundled OFF)
endif()

set(_sm3dl_prebuilt_asm_helpers_lib "")
string(JSON _sm3dl_ah_rel ERROR_VARIABLE _sm3dl_ah_err
    GET "${_sm3dl_prebuilt_json}" asm_helpers_lib)
string(JSON _sm3dl_prebuilt_lean ERROR_VARIABLE _sm3dl_lean_err
    GET "${_sm3dl_prebuilt_json}" lean_stats)
if (NOT _sm3dl_ah_err AND _sm3dl_ah_rel)
    set(_sm3dl_ah_abs "${_sm3dl_prebuilt_dir}/${_sm3dl_ah_rel}")
    if (EXISTS "${_sm3dl_ah_abs}")
        set(_sm3dl_ah_lean_match FALSE)
        if (_sm3dl_lean_err)
            if (SM3DL_WHOLE_AOT_LEAN_STATS)
                set(_sm3dl_ah_lean_match TRUE)
            endif()
        elseif ((_sm3dl_prebuilt_lean AND SM3DL_WHOLE_AOT_LEAN_STATS) OR
                (NOT _sm3dl_prebuilt_lean AND NOT SM3DL_WHOLE_AOT_LEAN_STATS))
            set(_sm3dl_ah_lean_match TRUE)
        endif()
        if (_sm3dl_ah_lean_match)
            set(_sm3dl_prebuilt_asm_helpers_lib "${_sm3dl_ah_abs}")
        endif()
    endif()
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

# Optional hot/cold shard split: hot shards (< cold_start) stay in
# sm3dl_native_whole_aot with full -O3 + PGO (byte-identical to unsplit), while
# cold shards (>= cold_start) compile in an OBJECT library at a fast tier with
# its own PCH and without -fprofile-use.
string(REGEX REPLACE "^-" "" _sm3dl_cold_opt "${SM3DL_WHOLE_AOT_COLD_OPT_LEVEL}")
set(_sm3dl_cold_start 0)
if (_sm3dl_cold_opt AND NOT _sm3dl_cold_opt STREQUAL "none")
    if (NOT _sm3dl_cold_opt MATCHES "^(Og|O1|Os|O0)$")
        message(FATAL_ERROR
            "Unsupported SM3DL_WHOLE_AOT_COLD_OPT_LEVEL=${SM3DL_WHOLE_AOT_COLD_OPT_LEVEL} "
            "(expected empty, none, Og, O1, Os, or O0)")
    endif()
    if (NOT SM3DL_WHOLE_AOT_COLD_SHARD_START STREQUAL "")
        if (NOT SM3DL_WHOLE_AOT_COLD_SHARD_START MATCHES "^[0-9]+$")
            message(FATAL_ERROR
                "SM3DL_WHOLE_AOT_COLD_SHARD_START must be a non-negative integer")
        endif()
        set(_sm3dl_cold_start "${SM3DL_WHOLE_AOT_COLD_SHARD_START}")
    elseif (EXISTS "${SM3DL_WHOLE_AOT_GENERATED_DIR}/whole_aot_cpp_manifest.json")
        file(READ "${SM3DL_WHOLE_AOT_GENERATED_DIR}/whole_aot_cpp_manifest.json"
            _sm3dl_aot_manifest_json)
        string(JSON _sm3dl_manifest_hot_shards ERROR_VARIABLE _sm3dl_hot_shards_err
            GET "${_sm3dl_aot_manifest_json}" hot_shards)
        if (NOT _sm3dl_hot_shards_err AND _sm3dl_manifest_hot_shards MATCHES "^[0-9]+$")
            set(_sm3dl_cold_start "${_sm3dl_manifest_hot_shards}")
            string(JSON _sm3dl_manifest_hot_entries_len ERROR_VARIABLE _sm3dl_hot_entries_err
                LENGTH "${_sm3dl_aot_manifest_json}" hot_shard_entries)
            if (NOT _sm3dl_hot_entries_err AND _sm3dl_manifest_hot_entries_len GREATER 0 AND
                _sm3dl_manifest_hot_entries_len LESS _sm3dl_cold_start)
                set(_sm3dl_cold_start "${_sm3dl_manifest_hot_entries_len}")
            endif()
        endif()
    endif()
endif()

set(_sm3dl_whole_aot_hot_shards)
set(_sm3dl_whole_aot_cold_shards)
if (_sm3dl_cold_opt AND NOT _sm3dl_cold_opt STREQUAL "none" AND _sm3dl_cold_start GREATER 0)
    foreach(_sm3dl_shard_path IN LISTS _sm3dl_whole_aot_generated_shards)
        get_filename_component(_sm3dl_shard_name "${_sm3dl_shard_path}" NAME)
        if (_sm3dl_shard_name MATCHES "^sm3dl_whole_aot_shard_([0-9]+)\\.cpp$")
            # Strip leading zeros before numeric comparison.
            string(REGEX REPLACE "^0+([0-9])" "\\1" _sm3dl_shard_idx "${CMAKE_MATCH_1}")
            if (_sm3dl_shard_idx LESS _sm3dl_cold_start)
                list(APPEND _sm3dl_whole_aot_hot_shards "${_sm3dl_shard_path}")
            else()
                list(APPEND _sm3dl_whole_aot_cold_shards "${_sm3dl_shard_path}")
            endif()
        else()
            list(APPEND _sm3dl_whole_aot_hot_shards "${_sm3dl_shard_path}")
        endif()
    endforeach()
else()
    set(_sm3dl_whole_aot_hot_shards ${_sm3dl_whole_aot_generated_shards})
endif()

set(_sm3dl_whole_aot_cold_objects)
set(_sm3dl_whole_aot_internal_header
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_generated_internal.h")
if (_sm3dl_whole_aot_cold_shards)
    list(LENGTH _sm3dl_whole_aot_hot_shards _sm3dl_hot_count)
    list(LENGTH _sm3dl_whole_aot_cold_shards _sm3dl_cold_count)
    message(STATUS
        "Whole-AOT tiered compilation: ${_sm3dl_hot_count} hot shards (-O3/PGO), "
        "${_sm3dl_cold_count} cold shards (-${_sm3dl_cold_opt}, non-forced-inline helpers)")
    add_library(sm3dl_native_whole_aot_cold OBJECT EXCLUDE_FROM_ALL
        ${_sm3dl_whole_aot_cold_shards})
    target_include_directories(sm3dl_native_whole_aot_cold PRIVATE
        "${SM3DL_WHOLE_AOT_GENERATED_DIR}"
        tools/sm3dl/native_game_runtime
        "${SM3DL_PINNED_A32_ROOT}"
        "${SM3DL_PINNED_A32_ROOT}/recomp"
        tools/sm3dl/native_a32_runtime
        tools/sm3dl/native_a32_runtime/mass_cpp
        "${_sm3dl_prebuilt_inc}")
    target_compile_options(sm3dl_native_whole_aot_cold PRIVATE
        "${WARNING_OVERRIDE}"
        -pipe
        "-${_sm3dl_cold_opt}"
        -fno-inline-functions
        -fno-fast-math
        -ffp-contract=off)
    target_compile_definitions(sm3dl_native_whole_aot_cold PRIVATE
        SM3DL_NATIVE_GENERATED_WHOLE_AOT=1
        SM3DL_AOT_HOT=inline
        SM3DL_AOT_COLD=)
    if (SM3DL_WHOLE_AOT_LEAN_STATS)
        target_compile_definitions(sm3dl_native_whole_aot_cold PRIVATE
            SM3DL_WHOLE_AOT_LEAN_STATS=1)
    endif()
    if (NOT SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS)
        target_compile_definitions(sm3dl_native_whole_aot_cold PRIVATE
            SM3DL_WHOLE_AOT_NO_BLOCK_ENTRY_HOOKS=1)
    endif()
    if (SM3DL_WHOLE_AOT_PCH AND EXISTS "${_sm3dl_whole_aot_internal_header}")
        target_precompile_headers(sm3dl_native_whole_aot_cold PRIVATE
            "${_sm3dl_whole_aot_internal_header}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory.h"
            <atomic>)
    endif()
    # The cold objects go into an archive of their own, linked after the main one. The static link
    # keeps the first copy it meets of an inline helper that is not inlined everywhere (WriteFastSlow,
    # ReadFastSlow, SetAdd, AddWithCarry, ShiftRegister, the VFP zero-aware helpers); the cold units'
    # copies are -Og, and in one archive CMake puts the cold objects before the hot shards, so the hot
    # code called the -Og copies (seen in the kit's tier-1 ELF, 2026-12-07). The main archive's
    # dispatch table references every shard, so every hot member is pulled before the cold archive.
    add_library(sm3dl_native_whole_aot_cold_lib STATIC EXCLUDE_FROM_ALL
        $<TARGET_OBJECTS:sm3dl_native_whole_aot_cold>)
    set_target_properties(sm3dl_native_whole_aot_cold_lib PROPERTIES LINKER_LANGUAGE CXX)
endif()

file(GLOB _sm3dl_whole_aot_asm_shards CONFIGURE_DEPENDS
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_shard_*.S")
set(_sm3dl_whole_aot_asm_objects)
if (_sm3dl_whole_aot_asm_shards)
    enable_language(ASM)
    list(LENGTH _sm3dl_whole_aot_asm_shards _sm3dl_asm_count)
    message(STATUS
        "Whole-AOT direct AArch64 assembly: ${_sm3dl_asm_count} .S shard(s)")
    set(_sm3dl_asm_sources ${_sm3dl_whole_aot_asm_shards})
    if (NOT _sm3dl_prebuilt_asm_helpers_lib)
        list(APPEND _sm3dl_asm_sources
            tools/sm3dl/native_game_runtime/sm3dl_whole_aot_asm_helpers.cpp)
    endif()
    add_library(sm3dl_native_whole_aot_asm OBJECT EXCLUDE_FROM_ALL
        ${_sm3dl_asm_sources})
    target_include_directories(sm3dl_native_whole_aot_asm PRIVATE
        "${SM3DL_WHOLE_AOT_GENERATED_DIR}"
        tools/sm3dl/native_game_runtime
        "${SM3DL_PINNED_A32_ROOT}"
        "${SM3DL_PINNED_A32_ROOT}/recomp"
        tools/sm3dl/native_a32_runtime
        tools/sm3dl/native_a32_runtime/mass_cpp
        "${_sm3dl_prebuilt_inc}")
    target_compile_options(sm3dl_native_whole_aot_asm PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${WARNING_OVERRIDE};-pipe;-O3;-fno-fast-math;-ffp-contract=off>)
    # Release .S shards generated with --asm-no-block-entry-hooks --asm-lean-stats
    # contain zero C preprocessor directives; -x assembler bypasses cc1 completely.
    set(_sm3dl_asm_no_cpp FALSE)
    if (EXISTS "${SM3DL_WHOLE_AOT_GENERATED_DIR}/whole_aot_cpp_manifest.json")
        file(READ "${SM3DL_WHOLE_AOT_GENERATED_DIR}/whole_aot_cpp_manifest.json"
            _sm3dl_asm_manifest_json)
        string(JSON _sm3dl_m_no_hooks ERROR_VARIABLE _sm3dl_mnh_err
            GET "${_sm3dl_asm_manifest_json}" asm_no_block_entry_hooks)
        string(JSON _sm3dl_m_lean ERROR_VARIABLE _sm3dl_mln_err
            GET "${_sm3dl_asm_manifest_json}" asm_lean_stats)
        if (NOT _sm3dl_mnh_err AND _sm3dl_m_no_hooks AND
            NOT _sm3dl_mln_err AND _sm3dl_m_lean)
            set(_sm3dl_asm_no_cpp TRUE)
        endif()
    endif()
    if (_sm3dl_asm_no_cpp)
        target_compile_options(sm3dl_native_whole_aot_asm PRIVATE
            $<$<COMPILE_LANGUAGE:ASM>:-x;assembler>)
    endif()
    # The toolchain's CMAKE_ASM_FLAGS carry -g; the shards' DWARF line tables cost about 40% of their
    # assembly time and are not in the NRO. Function symbols (sm3dl_afast_<guest pc>) stay in the .elf.
    if (NOT SM3DL_WHOLE_AOT_ASM_DEBUG)
        target_compile_options(sm3dl_native_whole_aot_asm PRIVATE
            $<$<COMPILE_LANGUAGE:ASM>:-g0>)
    endif()
    target_compile_definitions(sm3dl_native_whole_aot_asm PRIVATE
        SM3DL_NATIVE_GENERATED_WHOLE_AOT=1)
    if (SM3DL_WHOLE_AOT_LEAN_STATS)
        target_compile_definitions(sm3dl_native_whole_aot_asm PRIVATE
            SM3DL_WHOLE_AOT_LEAN_STATS=1)
    endif()
    if (NOT SM3DL_WHOLE_AOT_BLOCK_ENTRY_HOOKS)
        target_compile_definitions(sm3dl_native_whole_aot_asm PRIVATE
            SM3DL_WHOLE_AOT_NO_BLOCK_ENTRY_HOOKS=1)
    endif()
    set(_sm3dl_whole_aot_asm_objects $<TARGET_OBJECTS:sm3dl_native_whole_aot_asm>)
endif()

file(GLOB _sm3dl_whole_aot_obj_shards CONFIGURE_DEPENDS
    "${SM3DL_WHOLE_AOT_GENERATED_DIR}/sm3dl_whole_aot_shard_*.o")
list(SORT _sm3dl_whole_aot_obj_shards)
set(_sm3dl_whole_aot_extra_cpp)
if (NOT _sm3dl_kit_support_bundled)
    list(APPEND _sm3dl_whole_aot_extra_cpp
        tools/sm3dl/native_game_runtime/sm3dl_native_guest_overrides.cpp)
endif()
set(_sm3dl_direct_link_obj_shards OFF)
if (_sm3dl_whole_aot_obj_shards)
    list(LENGTH _sm3dl_whole_aot_obj_shards _sm3dl_obj_count)
    message(STATUS
        "Whole-AOT pre-emitted ELF64 objects: ${_sm3dl_obj_count} .o shard(s)")
    set_source_files_properties(${_sm3dl_whole_aot_obj_shards} PROPERTIES
        EXTERNAL_OBJECT TRUE
        GENERATED TRUE)
    if (NOT _sm3dl_prebuilt_asm_helpers_lib AND NOT _sm3dl_whole_aot_asm_shards)
        list(APPEND _sm3dl_whole_aot_extra_cpp
            tools/sm3dl/native_game_runtime/sm3dl_whole_aot_asm_helpers.cpp)
    endif()
    # When all generated shards are pre-emitted .o files, pass them directly to
    # the executable link instead of spending ~1-2 s archiving 50-104 MB into a
    # redundant libsm3dl_native_whole_aot.a copy on disk.
    if (NOT _sm3dl_whole_aot_hot_shards AND NOT _sm3dl_whole_aot_cold_shards AND
        NOT _sm3dl_whole_aot_asm_shards)
        set(_sm3dl_direct_link_obj_shards ON)
    endif()
endif()
set(_sm3dl_archive_obj_shards ${_sm3dl_whole_aot_obj_shards})
set(_sm3dl_exec_obj_shards)
if (_sm3dl_direct_link_obj_shards)
    set(_sm3dl_archive_obj_shards)
    set(_sm3dl_exec_obj_shards ${_sm3dl_whole_aot_obj_shards})
endif()
add_library(sm3dl_native_whole_aot STATIC EXCLUDE_FROM_ALL
    ${_sm3dl_whole_aot_generated_header}
    ${_sm3dl_whole_aot_hot_shards}
    ${_sm3dl_whole_aot_generated_source}
    ${_sm3dl_whole_aot_extra_cpp}
    ${_sm3dl_whole_aot_asm_objects}
    ${_sm3dl_archive_obj_shards})
if (TARGET sm3dl_native_whole_aot_cold_lib)
    target_link_libraries(sm3dl_native_whole_aot INTERFACE sm3dl_native_whole_aot_cold_lib)
endif()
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
if (SM3DL_WHOLE_AOT_PCH AND _sm3dl_whole_aot_hot_shards AND
    EXISTS "${_sm3dl_whole_aot_internal_header}")
    target_precompile_headers(sm3dl_native_whole_aot PRIVATE
        "${_sm3dl_whole_aot_internal_header}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/sm3dl/native_game_runtime/sm3dl_native_a32_memory.h"
        <atomic>)
    if (NOT _sm3dl_kit_support_bundled)
        set_source_files_properties(
            tools/sm3dl/native_game_runtime/sm3dl_native_guest_overrides.cpp
            PROPERTIES SKIP_PRECOMPILE_HEADERS TRUE)
    endif()
    if (_sm3dl_whole_aot_obj_shards AND NOT _sm3dl_prebuilt_asm_helpers_lib AND NOT _sm3dl_whole_aot_asm_shards)
        set_source_files_properties(
            tools/sm3dl/native_game_runtime/sm3dl_whole_aot_asm_helpers.cpp
            PROPERTIES SKIP_PRECOMPILE_HEADERS TRUE)
    endif()
endif()
set_property(GLOBAL APPEND PROPERTY JOB_POOLS
    sm3dl_whole_aot_compile=${SM3DL_WHOLE_AOT_MAX_PARALLEL_COMPILES})
set_property(TARGET sm3dl_native_whole_aot PROPERTY
    JOB_POOL_COMPILE sm3dl_whole_aot_compile)
if (TARGET sm3dl_native_whole_aot_cold)
    set_property(TARGET sm3dl_native_whole_aot_cold PROPERTY
        JOB_POOL_COMPILE sm3dl_whole_aot_compile)
endif()
if (TARGET sm3dl_native_whole_aot_asm)
    set_property(TARGET sm3dl_native_whole_aot_asm PROPERTY
        JOB_POOL_COMPILE sm3dl_whole_aot_compile)
endif()

# Product build header (git hash / build flags).
set(SM3DL_PRODUCT_PLUGIN 0)
set(SM3DL_PRODUCT_NRI 0)
set(SM3DL_PRODUCT_EXPERIMENTAL_GI 0)
set(SM3DL_PRODUCT_DEVELOPER_TOOLS 0)
configure_file(
    tools/sm3dl/native_game_runtime/sm3dl_product_build.h.in
    "${CMAKE_CURRENT_BINARY_DIR}/sm3dl-product/sm3dl_product_build.h" @ONLY)

# Thin Switch game executable: when the prebuilt archive bundles kit_support +
# entry objects, compile ONLY the 12-line heap-size unit; otherwise fall back
# cleanly to compiling the core/Switch wrapper sources locally.
if (_sm3dl_kit_support_bundled)
    add_executable(sm3dl_native_game EXCLUDE_FROM_ALL
        tools/sm3dl/native_game_runtime/sm3dl_switch_heap_size.cpp
        ${_sm3dl_prebuilt_extra_objs}
        ${_sm3dl_exec_obj_shards}
        "${_sm3dl_switch_unwind_obj}"
    )
    set_source_files_properties(${_sm3dl_prebuilt_extra_objs} PROPERTIES
        EXTERNAL_OBJECT TRUE
        GENERATED TRUE)
else()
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
        ${_sm3dl_exec_obj_shards}
        "${_sm3dl_switch_unwind_obj}"
    )
    set_source_files_properties(
        tools/sm3dl/native_game_runtime/sm3dl_native_compiled_functions.cpp
        PROPERTIES COMPILE_DEFINITIONS "SM3DL_NATIVE_GENERATED_WHOLE_AOT=1;SM3DL_GUEST_OVERRIDES=1")
endif()
set_source_files_properties("${_sm3dl_switch_unwind_obj}" PROPERTIES
    EXTERNAL_OBJECT TRUE
    GENERATED TRUE)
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
set(_sm3dl_prebuilt_link_libs ${_sm3dl_prebuilt_libs})
if (_sm3dl_prebuilt_asm_helpers_lib AND (_sm3dl_whole_aot_asm_shards OR _sm3dl_whole_aot_obj_shards))
    list(APPEND _sm3dl_prebuilt_link_libs "${_sm3dl_prebuilt_asm_helpers_lib}")
endif()
target_link_libraries(sm3dl_native_game PRIVATE
    -Wl,--start-group
    sm3dl_native_whole_aot
    ${_sm3dl_prebuilt_link_libs}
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

option(SM3DL_KIT_RUST_TOOLS
    "Use Rust starboard-kit-tools for Switch ELF FEAT_GCS checks (OFF falls back to Python)" ON)
set(SM3DL_KIT_TOOLS_BIN "" CACHE FILEPATH
    "Optional explicit path to starboard-kit-tools binary")

set(_sm3dl_kit_tools_exe "")
if (SM3DL_KIT_RUST_TOOLS)
    set(_sm3dl_kit_tools_candidates)
    if (SM3DL_KIT_TOOLS_BIN)
        list(APPEND _sm3dl_kit_tools_candidates "${SM3DL_KIT_TOOLS_BIN}")
    endif()
    string(JSON _sm3dl_kit_tools_rel ERROR_VARIABLE _sm3dl_kt_err
        GET "${_sm3dl_prebuilt_json}" kit_tools_bin)
    if (NOT _sm3dl_kt_err AND _sm3dl_kit_tools_rel)
        list(APPEND _sm3dl_kit_tools_candidates "${_sm3dl_prebuilt_dir}/${_sm3dl_kit_tools_rel}")
    endif()
    if (DEFINED STARBOARD_RECOMP_DIR AND STARBOARD_RECOMP_DIR)
        list(APPEND _sm3dl_kit_tools_candidates
            "${STARBOARD_RECOMP_DIR}/target/x86_64-unknown-linux-musl/release/starboard-kit-tools"
            "${STARBOARD_RECOMP_DIR}/target/aarch64-unknown-linux-musl/release/starboard-kit-tools"
            "${STARBOARD_RECOMP_DIR}/target/release/starboard-kit-tools"
        )
    endif()
    list(APPEND _sm3dl_kit_tools_candidates
        "${_sm3dl_prebuilt_dir}/bin/starboard-kit-tools"
        "/opt/sm3dl-aot/starboard-kit-tools"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/sm3dl/native_a32_runtime/rust_aot/target/x86_64-unknown-linux-musl/release/starboard-kit-tools"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/sm3dl/native_a32_runtime/rust_aot/target/release/starboard-kit-tools"
    )
    foreach(_sm3dl_kt_cand IN LISTS _sm3dl_kit_tools_candidates)
        if (_sm3dl_kt_cand AND EXISTS "${_sm3dl_kt_cand}")
            execute_process(
                COMMAND "${_sm3dl_kt_cand}" --help
                RESULT_VARIABLE _sm3dl_kt_rc
                OUTPUT_QUIET ERROR_QUIET)
            if (_sm3dl_kt_rc EQUAL 0)
                set(_sm3dl_kit_tools_exe "${_sm3dl_kt_cand}")
                break()
            endif()
        endif()
    endforeach()
endif()

if (_sm3dl_kit_tools_exe)
    add_custom_command(TARGET sm3dl_native_game POST_BUILD
        COMMAND "${_sm3dl_kit_tools_exe}"
            check-elf "$<TARGET_FILE:sm3dl_native_game>"
        COMMENT "Verifying sm3dl_native_game ELF has no FEAT_GCS unwind instructions (Rust)"
        VERBATIM)
    set(_sm3dl_kit_check_mode "Rust (${_sm3dl_kit_tools_exe})")
else()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_command(TARGET sm3dl_native_game POST_BUILD
        COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/port/patch-switch-libgcc-unwind.py"
            --check-elf "$<TARGET_FILE:sm3dl_native_game>"
        COMMENT "Verifying sm3dl_native_game ELF has no FEAT_GCS unwind instructions"
        VERBATIM)
    set(_sm3dl_kit_check_mode "Python fallback")
endif()
nx_generate_nacp(sm3dl_native_game.nacp
    NAME "${SM3DL_SWITCH_NRO_NAME}"
    AUTHOR "${SM3DL_SWITCH_NRO_AUTHOR}"
    VERSION "${SM3DL_SWITCH_NRO_VERSION}")
nx_create_nro(sm3dl_native_game
    NACP sm3dl_native_game.nacp
    ICON ${SM3DL_SWITCH_NRO_ICON})

message(STATUS "Using prebuilt Switch runtime from ${_sm3dl_prebuilt_dir} (${_sm3dl_prebuilt_lib_count} archives, kit_support=${_sm3dl_kit_support_bundled}, elf_check=${_sm3dl_kit_check_mode})")
