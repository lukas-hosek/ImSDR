# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(modules
	SOURCES FrontEndProcessor.cpp ProcessingThread.cpp SourcePipeline.cpp
	PUBLIC imsdr_dsp)

add_subdirectory(panels)
add_subdirectory(sources/hackrf)
add_subdirectory(sources/player)
