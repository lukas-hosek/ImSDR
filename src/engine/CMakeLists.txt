# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(engine
	SOURCES BookmarkStore.cpp ConverterPreset.cpp Receiver.cpp ReceiverBookmarks.cpp ReceiverState.cpp
	PUBLIC imsdr_modules imsdr_recorder
	PRIVATE glaze)
