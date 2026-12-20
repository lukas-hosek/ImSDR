# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
find_package(PkgConfig REQUIRED)
pkg_check_modules(AIRSPY REQUIRED IMPORTED_TARGET libairspy)

imsdr_add_library(airspy
	SOURCES AirspyLibrary.cpp AirspySession.cpp AirspySettings.cpp AirspySource.cpp
	PUBLIC imsdr_sdr
	PRIVATE glaze PkgConfig::AIRSPY)
imsdr_add_library(airspy_panel SOURCES AirspyPanel.cpp PUBLIC imsdr_airspy imsdr_panels)
