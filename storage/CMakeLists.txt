cmake_minimum_required(VERSION 4.5)

# vcpkg defaults to a dynamic triplet on Windows; only static triplets are supported.
if(CMAKE_HOST_WIN32 AND NOT DEFINED VCPKG_TARGET_TRIPLET)
  set(VCPKG_TARGET_TRIPLET "x64-windows-static" CACHE STRING "vcpkg target triplet")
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

# Only TSTORE_API symbols are exported.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# Static vcpkg triplets on MSVC use the static runtime.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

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

if(APPLE)
  string(APPEND _pc_libs " -lc++")
elseif(NOT MSVC)
  string(APPEND _pc_libs " -lstdc++ -lm")
endif()
if(CMAKE_THREAD_LIBS_INIT)
  string(APPEND _pc_libs " ${CMAKE_THREAD_LIBS_INIT}")
endif()

# Find the prefix relative to the installed .pc file: one ".." per directory
# in the pkgconfig path (lib/pkgconfig -> ../..). An absolute LIBDIR cannot
# be relocated, so fall back to the configured prefix.
set(_pc_dir "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
if(IS_ABSOLUTE "${_pc_dir}")
  set(_pc_prefix "${CMAKE_INSTALL_PREFIX}")
else()
  string(REGEX REPLACE "[^/]+" ".." _pc_up "${_pc_dir}")
  set(_pc_prefix "\${pcfiledir}/${_pc_up}")
endif()

# Absolute install directories are used as-is; relative ones hang off ${prefix}.
foreach(_dir IN ITEMS LIBDIR INCLUDEDIR)
  if(IS_ABSOLUTE "${CMAKE_INSTALL_${_dir}}")
    set(_pc_${_dir} "${CMAKE_INSTALL_${_dir}}")
  else()
    set(_pc_${_dir} "\${prefix}/${CMAKE_INSTALL_${_dir}}")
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
