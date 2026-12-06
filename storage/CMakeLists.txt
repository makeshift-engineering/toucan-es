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

target_link_libraries(tstore PRIVATE tstore_warnings)

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

install(TARGETS tstore ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
