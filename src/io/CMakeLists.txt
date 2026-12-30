# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(io
	SOURCES BasebandReader.cpp CaduWriter.cpp DateTime.cpp DiskSpace.cpp FrameFileWriter.cpp RecordingFile.cpp
		RecordingName.cpp SatDumpName.cpp SigMfMetadata.cpp SigMfWriter.cpp TextFile.cpp WavWriter.cpp
	PUBLIC imsdr_dsp
	PRIVATE glaze)
