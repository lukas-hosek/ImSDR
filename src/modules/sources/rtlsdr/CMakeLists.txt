# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
find_package(PkgConfig REQUIRED)
pkg_check_modules(RTLSDR REQUIRED IMPORTED_TARGET librtlsdr)

imsdr_add_library(rtlsdr
	SOURCES RtlSdrLibrary.cpp RtlSdrLossMeter.cpp RtlSdrSession.cpp RtlSdrSettings.cpp RtlSdrSource.cpp
	PUBLIC imsdr_sdr
	PRIVATE glaze PkgConfig::RTLSDR)
imsdr_add_library(rtlsdr_panel SOURCES RtlSdrPanel.cpp PUBLIC imsdr_rtlsdr imsdr_panels)
