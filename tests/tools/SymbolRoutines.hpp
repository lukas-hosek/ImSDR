// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "tools/Tool.hpp"

// The routines of imsdr_dsp_tool that find the frames of a signal by their markers and make symbols of them. In lists,
// | is between the numbers.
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
void Interpolate(const Arguments& arguments);
// Learns from several signals, whose numbers of samples are a list. The samples of all of them come first, and then the
// symbols that are wanted. Returns the symbols of all of them, first without a filter and then with it.
void NormalizePower(const Arguments& arguments);
void EqualizeSymbols(const Arguments& arguments);
// Returns the symbols that stand still, and those turned again
void TrackPhase(const Arguments& arguments);

} // namespace tools
