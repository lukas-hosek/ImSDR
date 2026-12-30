// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace dsp
{

// Finds the frames of a signal by their markers, which follow each other at a fixed distance unless samples were lost.
// It looks at the whole signal at once, so there is no lock that has to be found first, or that could be lost.
class MarkerPath final
{
public:
	struct Format
	{
		double frameSamples = 0; // from one marker to the next
		// For each pattern that the marker can have: how many samples after the pattern's beginning the frame begins
		std::vector<double> offsets;
		// The marker after one with pattern k has pattern k + patternStep, beginning again from 0 after the last one
		size_t patternStep = 0;
	};

	// One for each frame that has room in the signal, whether it is there or not
	struct Marker
	{
		size_t pattern = 0;
		size_t patternPlace = 0; // where the pattern begins
		double place = 0; // where the frame begins, in samples
		float score = 0;
	};

	// Markers between which no sample is missing. They lie on a line.
	struct Stretch
	{
		size_t first = 0; // the numbers of its frames
		size_t last = 0;
		// Of the frame with the number 0, even if that isn't one of them
		size_t pattern = 0;
		double place = 0;
		double pace = 0; // samples from one frame to the next
		double score = 0; // of a marker, on average

		double PlaceOf(double frame) const { return place + frame * pace; }
	};

	MarkerPath(Format format, size_t maxSamples); // the only place that allocates

	// The most likely row of markers. scores: from a MarkerCorrelator, all those of the first pattern first. The places
	// are whole samples, and may be made more precise before FindStretches().
	std::span<Marker> Find(std::span<const float> scores);

	std::span<const Stretch> FindStretches(std::span<const Marker> markers);

	// Of the marker so many frames after one with this pattern
	size_t PatternAfter(size_t pattern, size_t frames) const
	{
		return (pattern + frames * _format.patternStep) % _format.offsets.size();
	}

private:
	// How the markers at eight places follow the best one before each: at the same place, unless a bit is set here. If
	// there are several, the last one counts.
	struct Moves
	{
		uint8_t later = 0; // the one before was a sample earlier
		uint8_t earlier = 0; // it was a sample later
		uint8_t jump = 0; // it was the best one of all
	};

	size_t LaneOf(size_t pattern, size_t frame) const;
	ptrdiff_t FirstPlace(size_t pattern, size_t frame) const;
	std::span<float> Lane(base::AlignedBuffer<float>& values, size_t lane) const;
	size_t FindBest();
	void Advance(size_t lane, const float* scores, float jump, Moves* moves);

	void MeasurePace(std::span<const Marker> markers);
	void CutIntoLevels(std::span<const Marker> markers);
	void CollectStretches(std::span<const Marker> markers);
	void CorrectPace(std::span<const Marker> markers);
	void AddPartsWithSignal(const Stretch& stretch, std::span<const Marker> markers);
	void AddPart(Stretch& part, std::span<const Marker> markers);

	Format _format;
	size_t _laneCount; // one for each pattern that frame 0 can have, with the patterns that follow from it
	size_t _places; // for the marker of a frame
	size_t _vectors; // for so many places
	// For each lane and place, how good the best row of markers is that ends there. Lanes begin and end with places
	// that are impossible.
	base::AlignedBuffer<float> _values;
	base::AlignedBuffer<float> _nextValues;
	base::AlignedBuffer<float> _scores; // of a frame that isn't entirely inside the signal
	std::vector<Moves> _moves;
	std::vector<size_t> _origins; // for each frame, the best place before it
	std::vector<Marker> _markers;

	double _pace = 0;
	double _noise = 0; // of the markers' places
	std::vector<double> _rests; // how far the places are from a line with this pace
	std::vector<double> _steps; // working space
	std::vector<double> _costs;
	std::vector<size_t> _levelsBefore;
	std::vector<size_t> _levels; // for each marker, the one whose rest its stretch has
	std::vector<uint8_t> _isOnLine;
	std::vector<double> _laneWeights;
	std::vector<Stretch> _stretches;
	std::vector<Stretch> _parts; // of them, with a signal
};

} // namespace dsp
