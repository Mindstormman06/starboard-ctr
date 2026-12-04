# LLVM/Clang-cl toolchain for isolated SM3DL AOT experiments on Windows.
# Keep the validated MSVC build tree separate from builds using this file.

set(_sm3dl_llvm_default_root "I:/sm3dl_tools/llvm-22.1.6")
if(DEFINED ENV{SM3DL_LLVM_ROOT} AND NOT "$ENV{SM3DL_LLVM_ROOT}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{SM3DL_LLVM_ROOT}" _sm3dl_llvm_default_root)
endif()

set(SM3DL_LLVM_ROOT "${_sm3dl_llvm_default_root}" CACHE PATH
    "Root of the pinned SM3DL LLVM toolchain")

set(_sm3dl_clang_cl "${SM3DL_LLVM_ROOT}/bin/clang-cl.exe")
set(_sm3dl_lld_link "${SM3DL_LLVM_ROOT}/bin/lld-link.exe")
set(_sm3dl_llvm_lib "${SM3DL_LLVM_ROOT}/bin/llvm-lib.exe")

foreach(_sm3dl_tool IN ITEMS
        "${_sm3dl_clang_cl}"
        "${_sm3dl_lld_link}"
        "${_sm3dl_llvm_lib}")
    if(NOT EXISTS "${_sm3dl_tool}")
        message(FATAL_ERROR "Pinned SM3DL LLVM tool is missing: ${_sm3dl_tool}")
    endif()
endforeach()

set(CMAKE_C_COMPILER "${_sm3dl_clang_cl}" CACHE FILEPATH "" FORCE)
set(CMAKE_CXX_COMPILER "${_sm3dl_clang_cl}" CACHE FILEPATH "" FORCE)
set(CMAKE_LINKER "${_sm3dl_lld_link}" CACHE FILEPATH "" FORCE)
set(CMAKE_AR "${_sm3dl_llvm_lib}" CACHE FILEPATH "" FORCE)
set(CMAKE_C_COMPILER_TARGET "x86_64-pc-windows-msvc" CACHE STRING "" FORCE)
set(CMAKE_CXX_COMPILER_TARGET "x86_64-pc-windows-msvc" CACHE STRING "" FORCE)
set(CMAKE_LINKER_TYPE "LLD" CACHE STRING "" FORCE)
set(CMAKE_TRY_COMPILE_CONFIGURATION "RelWithDebInfo")

unset(_sm3dl_clang_cl)
unset(_sm3dl_lld_link)
unset(_sm3dl_llvm_lib)
unset(_sm3dl_llvm_default_root)
unset(_sm3dl_tool)
