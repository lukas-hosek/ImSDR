// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "tools/Tool.hpp"

// The routines of imsdr_dsp_tool that find the frames of a signal by their markers. In lists, | is between the numbers.
namespace tools
{

void WriteRootRaisedCosine(const Arguments& arguments);
// The candidates as doubles
void FindCarriers(const Arguments& arguments);
// So many patterns of the same length, and then the samples. Returns the scores of one pattern after the other.
void ScoreMarkers(const Arguments& arguments);
// The same input. Returns the offsets for every sample but the first and the last one of the first pattern as doubles,
// and then those of the others.
void FindMarkerOffsets(const Arguments& arguments);
// The scores of all patterns. Returns the pattern, the place of the pattern, that of the frame and the score of each
// marker, as doubles.
void FindMarkerPath(const Arguments& arguments);
// The pattern, the place of the frame and the score of each marker, as doubles. Returns the first and the last marker
// of each stretch, its pattern, place and pace, and its score.
void FindMarkerStretches(const Arguments& arguments);

} // namespace tools
