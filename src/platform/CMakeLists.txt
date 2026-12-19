# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
find_package(PkgConfig REQUIRED)
pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)

imsdr_add_library(platform
	SOURCES AllocatorLinux.cpp AppIcon.cpp Folders.cpp OpenFileDialog.cpp ProcessLinux.cpp ThreadsLinux.cpp Window.cpp
	PUBLIC Vulkan::Headers imsdr_base
	PRIVATE SDL3::SDL3-static PkgConfig::DBUS)
