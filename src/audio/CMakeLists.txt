# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(audio SOURCES Mixer.cpp MixerInput.cpp PUBLIC imsdr_dsp)
# On its own, so that the modules and their tests need no SDL
imsdr_add_library(sdl_audio SOURCES SdlAudioOut.cpp PUBLIC imsdr_audio PRIVATE SDL3::SDL3-static)
