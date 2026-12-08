cmake_minimum_required(VERSION 4.5)

# vcpkg picks a dynamic triplet by default on Windows, but tstore needs static
# libraries. An explicit -DVCPKG_TARGET_TRIPLET or the VCPKG_DEFAULT_TRIPLET
# environment variable (e.g. x64-mingw-static for MinGW) always wins.
if(NOT DEFINED VCPKG_TARGET_TRIPLET)
  if(DEFINED ENV{VCPKG_DEFAULT_TRIPLET})
    set(VCPKG_TARGET_TRIPLET "$ENV{VCPKG_DEFAULT_TRIPLET}" CACHE STRING "vcpkg target triplet")
  elseif(CMAKE_HOST_WIN32)
    # Target of the Visual Studio developer prompt, else the native host CPU.
    set(_arch "$ENV{VSCMD_ARG_TGT_ARCH}")
    if(NOT _arch)
      set(_arch "$ENV{PROCESSOR_ARCHITEW6432}")
    endif()
    if(NOT _arch)
      set(_arch "$ENV{PROCESSOR_ARCHITECTURE}")
    endif()
    string(TOLOWER "${_arch}" _arch)
    if(_arch STREQUAL "arm64")
      set(VCPKG_TARGET_TRIPLET "arm64-windows-static" CACHE STRING "vcpkg target triplet")
    elseif(_arch STREQUAL "x86")
      set(VCPKG_TARGET_TRIPLET "x86-windows-static" CACHE STRING "vcpkg target triplet")
    else()
      set(VCPKG_TARGET_TRIPLET "x64-windows-static" CACHE STRING "vcpkg target triplet")
    endif()
  endif()
endif()

# Reject a dynamic triplet before vcpkg builds anything. Linkage is read from
# the triplet file because names don't say it (x64-linux is static,
# x64-windows is dynamic). Overlay triplets are searched first, like vcpkg does.
if(VCPKG_TARGET_TRIPLET AND CMAKE_TOOLCHAIN_FILE MATCHES "scripts/buildsystems/vcpkg.cmake$")
  cmake_path(GET CMAKE_TOOLCHAIN_FILE PARENT_PATH _vcpkg_root)
  cmake_path(GET _vcpkg_root PARENT_PATH _vcpkg_root)
  cmake_path(GET _vcpkg_root PARENT_PATH _vcpkg_root)
  foreach(_dir IN LISTS VCPKG_OVERLAY_TRIPLETS ITEMS "${_vcpkg_root}/triplets"
                                                   "${_vcpkg_root}/triplets/community")
    if(EXISTS "${_dir}/${VCPKG_TARGET_TRIPLET}.cmake")
      file(STRINGS "${_dir}/${VCPKG_TARGET_TRIPLET}.cmake" _dynamic
        REGEX "^set\\(VCPKG_LIBRARY_LINKAGE[ \t]+dynamic\\)")
      if(_dynamic)
        message(FATAL_ERROR "tstore requires a static vcpkg triplet, but "
          "'${VCPKG_TARGET_TRIPLET}' builds dynamic libraries "
          "(${_dir}/${VCPKG_TARGET_TRIPLET}.cmake). Use a static triplet such as "
          "x64-linux, arm64-osx, x64-windows-static or x64-mingw-static.")
      endif()
      break()
    endif()
  endforeach()
endif()

project(tstore VERSION 0.1.0 LANGUAGES C CXX)

include(CTest)
include(GNUInstallDirs)

option(TSTORE_WARNINGS_AS_ERRORS "Treat warnings as errors" ON)
option(TSTORE_ENABLE_ASAN "Enable AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(TSTORE_ENABLE_TSAN "Enable ThreadSanitizer" OFF)

if(TSTORE_ENABLE_ASAN AND TSTORE_ENABLE_TSAN)
  message(FATAL_ERROR "ASan and TSan cannot be enabled together")
endif()

# Public interface is C11, implementation is C++23.
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# tstore does not use C++ modules. Scanning for them slows every build and adds
# GCC-only flags to compile_commands.json that clang-tidy cannot parse.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# Only TSTORE_API symbols are exported.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# Match the MSVC runtime the vcpkg triplet was built with: *-static triplets
# use the static CRT (/MT); everything else, including *-static-md, uses /MD.
if(VCPKG_TARGET_TRIPLET MATCHES "-static$")
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# MinGW and MSVC libraries cannot be mixed; catch a mismatched triplet here
# instead of with unresolved symbols at link time.
if(WIN32 AND VCPKG_TARGET_TRIPLET)
  if(MINGW AND NOT VCPKG_TARGET_TRIPLET MATCHES "mingw")
    message(FATAL_ERROR "MinGW compiler with vcpkg triplet '${VCPKG_TARGET_TRIPLET}'. "
      "Configure with -DVCPKG_TARGET_TRIPLET=x64-mingw-static (in a fresh build directory).")
  elseif(MSVC AND VCPKG_TARGET_TRIPLET MATCHES "mingw")
    message(FATAL_ERROR "MSVC compiler with MinGW vcpkg triplet '${VCPKG_TARGET_TRIPLET}'.")
  endif()
endif()

if(TSTORE_ENABLE_ASAN)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

if(TSTORE_ENABLE_TSAN)
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()

add_library(tstore_warnings INTERFACE)
if(MSVC)
  target_compile_options(tstore_warnings INTERFACE
    /W4 /permissive- /utf-8
    $<$<BOOL:${TSTORE_WARNINGS_AS_ERRORS}>:/WX>)
else()
  target_compile_options(tstore_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
    $<$<COMPILE_LANGUAGE:CXX>:-Wold-style-cast -Wnon-virtual-dtor>
    $<$<BOOL:${TSTORE_WARNINGS_AS_ERRORS}>:-Werror>)
endif()

add_library(tstore STATIC
  src/capi/error.cpp
  src/capi/tstore_capi.cpp
)

target_include_directories(tstore
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

find_package(Threads REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(fmt CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Snappy CONFIG REQUIRED)
find_package(lz4 CONFIG REQUIRED)
find_package(zstd CONFIG REQUIRED)
find_package(Crc32c CONFIG REQUIRED)

# Static dependencies in link order: a library must come before the ones it
# uses. Must be real archives, not alias targets (lz4::lz4 and
# zstd::libzstd only forward to the _static targets), because tstore.pc
# below lists their files.
set(TSTORE_DEPENDENCIES
  spdlog::spdlog
  fmt::fmt
  Snappy::snappy
  LZ4::lz4_static
  zstd::libzstd_static
  Crc32c::crc32c
  ZLIB::ZLIB
)

# Backstop for triplets the early check could not read: the _static targets
# only exist when the dependencies were built as static libraries.
foreach(dep IN LISTS TSTORE_DEPENDENCIES)
  if(NOT TARGET ${dep})
    message(FATAL_ERROR "vcpkg triplet '${VCPKG_TARGET_TRIPLET}' does not provide ${dep}. "
      "tstore requires a static vcpkg triplet.")
  endif()
endforeach()

target_link_libraries(tstore
  PRIVATE
    tstore_warnings
    ${TSTORE_DEPENDENCIES}
    Threads::Threads
)

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

install(TARGETS tstore ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

# tstore.pc lets cgo link with `#cgo pkg-config: tstore`. The dependency
# archives are installed next to libtstore.a so the install tree is
# self-contained, and ${pcfiledir} keeps it relocatable.
set(_pc_libs "-L\${libdir} -ltstore")
foreach(dep IN LISTS TSTORE_DEPENDENCIES)
  install(FILES "$<TARGET_LINKER_FILE:${dep}>" DESTINATION "${CMAKE_INSTALL_LIBDIR}")
  string(APPEND _pc_libs " \${libdir}/$<TARGET_LINKER_FILE_NAME:${dep}>")
endforeach()

# The C++ runtime the compiler links (libstdc++ or libc++, plus libm),
# taken from CMake's compiler detection rather than guessed from the platform.
# cgo links with a C driver, which does not add these on its own.
foreach(_lib IN LISTS CMAKE_CXX_IMPLICIT_LINK_LIBRARIES)
  if(_lib MATCHES "^(stdc\\+\\+|c\\+\\+|c\\+\\+abi|m)$" AND NOT _lib IN_LIST _pc_runtime)
    list(APPEND _pc_runtime "${_lib}")
    string(APPEND _pc_libs " -l${_lib}")
  endif()
endforeach()
if(CMAKE_THREAD_LIBS_INIT)
  string(APPEND _pc_libs " ${CMAKE_THREAD_LIBS_INIT}")
endif()

# Find the prefix relative to the installed .pc file (lib/pkgconfig -> ../..,
# lib/x86_64-linux-gnu/pkgconfig -> ../../..). An absolute LIBDIR cannot be
# relocated, so fall back to the configured prefix.
set(_pc_dir "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
if(IS_ABSOLUTE "${_pc_dir}")
  set(_pc_prefix "${CMAKE_INSTALL_PREFIX}")
else()
  set(_root "/")
  cmake_path(NORMAL_PATH _pc_dir)
  cmake_path(RELATIVE_PATH _root BASE_DIRECTORY "/${_pc_dir}" OUTPUT_VARIABLE _pc_up)
  set(_pc_prefix "\${pcfiledir}/${_pc_up}")
endif()

# Absolute install directories are used as-is; relative ones hang off ${prefix}.
# The install tree is only relocatable when both LIBDIR and INCLUDEDIR are relative.
foreach(_dir IN ITEMS LIBDIR INCLUDEDIR)
  set(_path "${CMAKE_INSTALL_${_dir}}")
  cmake_path(NORMAL_PATH _path)
  if(IS_ABSOLUTE "${_path}")
    set(_pc_${_dir} "${_path}")
  else()
    set(_pc_${_dir} "\${prefix}/${_path}")
  endif()
endforeach()

file(GENERATE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/tstore-$<CONFIG>.pc"
  CONTENT "prefix=${_pc_prefix}
libdir=${_pc_LIBDIR}
includedir=${_pc_INCLUDEDIR}

Name: tstore
Description: Toucan ES storage engine (static library with a C ABI)
Version: ${PROJECT_VERSION}
Cflags: -I\${includedir}
Libs: ${_pc_libs}
")

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/tstore-$<CONFIG>.pc"
  DESTINATION "${_pc_dir}"
  RENAME tstore.pc
)
