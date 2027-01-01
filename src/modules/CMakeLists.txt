# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(modules
	SOURCES FrontEndProcessor.cpp IqCorrections.cpp ProcessingThread.cpp RecordingMacro.cpp RecordingSwitch.cpp
		RecordingWriter.cpp SourcePipeline.cpp
	PUBLIC imsdr_audio imsdr_dsp imsdr_io)

add_subdirectory(panels)
add_subdirectory(demods/metop_ahrpt)
add_subdirectory(demods/radio)
add_subdirectory(recorder)
add_subdirectory(sources/sdr)
add_subdirectory(sources/airspy)
add_subdirectory(sources/hackrf)
add_subdirectory(sources/player)
add_subdirectory(sources/rtlsdr)
