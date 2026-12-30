// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "tools/Tool.hpp"

// The routines of imsdr_dsp_tool for the library bitstream. first and second are the generators of a convolutional
// code, and places its puncturing: a list such as "0,1|-1,3|2,-1".
namespace tools
{

// Packed bits to the coded ones: all first ones, and then all second ones, both packed
void EncodeConvolutional(const Arguments& arguments);
// The soft bits of the first coded bits of count bits, and then those of the second ones
void Depuncture(const Arguments& arguments);
// From count first soft bits, as many second ones, and as many numbers that are -1, or a bit that is known: the packed
// bits, and 8 bytes with how well they fit
void DecodeViterbi(const Arguments& arguments);
// Codewords, each followed by a flag for each of its bytes that is 1 if it is known to be bad. Returns each corrected
// codeword and the number of corrected bytes as another one, 255 if there are too many errors.
void CorrectReedSolomon(const Arguments& arguments);
void Randomize(const Arguments& arguments);
// Frames with so many codewords, each as its first soft bits with those of the marker after it, the second ones, the
// first missing byte and their number. For each of them, 32-bit numbers: whether it is good, the bytes corrected in
// each codeword, the wrong and the received bits. Then the frame itself.
void DecodeCcsdsFrames(const Arguments& arguments);
// So many frames in a row, in whose middle bits are missing. The received bits with the timing before the break come
// first, and then those with the timing after it. Each result ends with the place of the break, as a 32-bit number.
void DecodeBrokenFrames(const Arguments& arguments);

} // namespace tools
