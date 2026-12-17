# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(io SOURCES SigMfMetadata.cpp SigMfReader.cpp PUBLIC imsdr_dsp PRIVATE glaze)
