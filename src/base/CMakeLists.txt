# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek

# Only headers so far
add_library(imsdr_base INTERFACE)
target_include_directories(imsdr_base INTERFACE ${CMAKE_SOURCE_DIR}/src)
