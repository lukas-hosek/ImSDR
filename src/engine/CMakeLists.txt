# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(engine
	SOURCES ConverterPreset.cpp Receiver.cpp ReceiverState.cpp
	PUBLIC imsdr_modules imsdr_recorder
	PRIVATE glaze)
