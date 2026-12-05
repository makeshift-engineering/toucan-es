cmake_minimum_required(VERSION 4.5)

project(kstore VERSION 0.1.0 LANGUAGES C CXX)

include(CTest)
include(GNUInstallDirs)

# Public C interfaces 
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Storage implementation
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static linking requirement
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(KSTORE_WARNINGS_AS_ERRORS "Treat warnings as errors" ON)
option(KSTORE_ENABLE_ASAN "Enable address sanitizer" OFF)
option(KSTORE_ENABLE_TSAN "Enable thread sanitizer" OFF)

if(KSTORE_ENABLE_ASAN AND KSTORE_ENABLE_TSAN)
    message(FATAL_ERROR "ASan and TSan cannot be enabled together")
endif()

# Sanitizers.
if(KSTORE_ENABLE_ASAN)
    add_compile_options(
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
    )
    add_link_options(
        -fsanitize=address,undefined
    )
endif()

if(KSTORE_ENABLE_TSAN)
    add_compile_options(
        -fsanitize=thread
        -fno-omit-frame-pointer
    )
    add_link_options(
        -fsanitize=thread
    )
endif()

# Add source files for the library build
set(KSTORE_SOURCES
    src/capi/kstore_capi.cpp
)

add_library(kstore STATIC ${KSTORE_SOURCES})

target_include_directories(kstore
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_features(kstore PUBLIC cxx_std_23)

set_target_properties(kstore PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
)

# Strict GCC / Clang warnings.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(kstore PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wsign-conversion
        -Wshadow
        -Wold-style-cast
        -Wnon-virtual-dtor
    )

    if(KSTORE_WARNINGS_AS_ERRORS)
        target_compile_options(kstore PRIVATE -Werror)
    endif()
endif()


# Install library and public headers.
message(STATUS "Install include directory: ${CMAKE_INSTALL_INCLUDEDIR}")
message(STATUS "Install library directory: ${CMAKE_INSTALL_LIBDIR}")

install(TARGETS kstore
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

install(
    DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
