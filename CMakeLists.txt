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

find_package(Vulkan 1.3 REQUIRED)

add_subdirectory(src/third-party)
add_subdirectory(src)
