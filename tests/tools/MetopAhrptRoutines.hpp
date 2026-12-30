// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "tools/Tool.hpp"

// The routines of imsdr_dsp_tool for Metop's AHRPT. They read cf32 samples on stdin, or with file=<path> count samples
// of 8-bit I and Q from a file, from the sample first on. rate: of these samples. offset: of the signal, in Hz.
namespace tools
{

// Every frame, good or not: its place in seconds as a double, and as 32-bit numbers whether it is good, how many
// were lost before it, its place in the puncturing, the bytes corrected in each codeword, and the wrong and the
// received bits. Then its bytes.
void DecodeMetopAhrpt(const Arguments& arguments);
// Every window: whether there is a signal, its SNR, and samples from one frame to the next, as floats. Then its symbols
// as 16-bit numbers.
void MeasureMetopAhrpt(const Arguments& arguments);

} // namespace tools
