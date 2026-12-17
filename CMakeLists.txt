# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
cmake_minimum_required(VERSION 3.28)
project(ImSDR VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Optimised by default: DSP is too slow at -O0. Debug info stays for gdb.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/src/third-party/SDL/CMakeLists.txt")
	message(FATAL_ERROR "The submodules are missing. Run: git submodule update --init")
endif()

option(IMSDR_BUILD_TESTS "Build the tests" ON)
set(IMSDR_SANITIZER "" CACHE STRING "Check the program while it runs: thread, or address (with undefined behaviour)")
set_property(CACHE IMSDR_SANITIZER PROPERTY STRINGS "" thread address)

# For the whole build with all libraries: ThreadSanitizer reports false races if it can't see all the code
if(IMSDR_SANITIZER STREQUAL "thread")
	add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
	add_link_options(-fsanitize=thread)
elseif(IMSDR_SANITIZER STREQUAL "address")
	add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
	add_link_options(-fsanitize=address,undefined)
elseif(IMSDR_SANITIZER)
	message(FATAL_ERROR "IMSDR_SANITIZER is \"${IMSDR_SANITIZER}\", but only thread and address exist")
endif()

find_package(Vulkan 1.3 REQUIRED COMPONENTS glslc)

add_subdirectory(src/third-party)
add_subdirectory(src)
if(IMSDR_BUILD_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
