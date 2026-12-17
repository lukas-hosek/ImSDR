# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
find_package(PkgConfig REQUIRED)
pkg_check_modules(HACKRF REQUIRED IMPORTED_TARGET libhackrf)

imsdr_add_library(hackrf
	SOURCES HackRfControl.cpp HackRfLibrary.cpp HackRfSession.cpp HackRfSettings.cpp HackRfSource.cpp
	PUBLIC imsdr_modules
	PRIVATE glaze PkgConfig::HACKRF)
imsdr_add_library(hackrf_panel SOURCES HackRfPanel.cpp PUBLIC imsdr_hackrf imsdr_panels)
