// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/MarkerPath.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace dsp
{

using base::Float8;

// In nats, like the scores. Samples are lost once in some dozen frames at most, and then the marker can be anywhere.
constexpr float kJumpCost = 14;
constexpr float kSlideCost = 3; // by one sample, as the sender's clock drifts
// Of a break between two stretches, in units of the variance of the markers' places
constexpr double kBreakCost = 10;
// In nats: how much has to speak against markers in a row until a signal has ended
constexpr double kEndCost = 14;
constexpr double kUsualNoise = 0.2; // of the markers' places, in samples
constexpr double kMostQuietStep = 0.7; // between markers with no loss between them
constexpr double kLeastWeight = 0.01; // of a marker, which is its score
constexpr double kMostWeight = 10;
constexpr double kLeastScore = 2; // of the markers of a stretch, on average
constexpr double kLeastScoreOfFew = 4;
constexpr float kImpossibleValue = -std::numeric_limits<float>::infinity();
constexpr size_t kLanePadding = Float8::kSize; // before the first place and after the last one

static double WeightOfMarker(const MarkerPath::Marker& marker)
{
	return std::clamp<double>(marker.score, kLeastWeight, kMostWeight);
}

// Brings the values into another order
static double MedianOf(std::span<double> values)
{
	const auto middle = values.begin() + std::ssize(values) / 2;
	std::ranges::nth_element(values, middle);
	return values.size() % 2 == 1 ? *middle : (*middle + *std::max_element(values.begin(), middle)) / 2;
}

MarkerPath::MarkerPath(Format format, size_t maxSamples)
	: _format(std::move(format)), _laneCount(_format.offsets.size()),
	  _places(static_cast<size_t>(std::ceil(_format.frameSamples))),
	  _vectors((_places + Float8::kSize - 1) / Float8::kSize),
	  _values(_laneCount * (_vectors * Float8::kSize + 2 * kLanePadding)), _nextValues(_values.Size()),
	  _scores(_vectors * Float8::kSize)
{
	const size_t frames = static_cast<size_t>(static_cast<double>(maxSamples) / _format.frameSamples) + 1;
	_moves.resize(frames * _laneCount * _vectors);
	_origins.resize(frames);
	_markers.reserve(frames);
	_rests.resize(frames);
	_steps.reserve(frames);
	_costs.resize(frames);
	_levelsBefore.resize(frames * frames);
	_levels.resize(frames);
	_isOnLine.resize(frames);
	_laneWeights.resize(_laneCount);
	_stretches.reserve(frames);
	_parts.reserve(frames);
}

size_t MarkerPath::LaneOf(size_t pattern, size_t frame) const
{
	return (pattern + frame * (_laneCount - _format.patternStep)) % _laneCount;
}

// Where the search for the pattern of a frame begins
ptrdiff_t MarkerPath::FirstPlace(size_t pattern, size_t frame) const
{
	return static_cast<ptrdiff_t>(static_cast<double>(frame) * _format.frameSamples)
		- static_cast<ptrdiff_t>(std::llround(_format.offsets[pattern]));
}

// Without its padding
std::span<float> MarkerPath::Lane(base::AlignedBuffer<float>& values, size_t lane) const
{
	const size_t places = _vectors * Float8::kSize;
	return values.Span().subspan(lane * (places + 2 * kLanePadding) + kLanePadding, places);
}

// Dynamic programming: the best row up to each place follows from the best rows up to the places one frame before
std::span<MarkerPath::Marker> MarkerPath::Find(std::span<const float> scores)
{
	const size_t samples = scores.size() / _laneCount;
	// Without the last few samples, or the last marker might have none beside it
	const size_t frames = static_cast<size_t>(std::max(0.0, static_cast<double>(samples) - 4) / _format.frameSamples);
	assert(frames <= _origins.size());
	std::ranges::fill(_values.Span(), kImpossibleValue);
	std::ranges::fill(_nextValues.Span(), kImpossibleValue);
	for (size_t lane = 0; lane < _laneCount; ++lane)
		std::ranges::fill(Lane(_values, lane).first(_places), 0.0f);

	const auto movesOf = [this](size_t frame, size_t lane) { return &_moves[(frame * _laneCount + lane) * _vectors]; };
	const ptrdiff_t readPlaces = static_cast<ptrdiff_t>(_vectors * Float8::kSize);
	for (size_t frame = 0; frame < frames; ++frame)
	{
		_origins[frame] = FindBest();
		const float jump = Lane(_values, _origins[frame] / _places)[_origins[frame] % _places] - kJumpCost;
		for (size_t lane = 0; lane < _laneCount; ++lane)
		{
			const size_t pattern = PatternAfter(lane, frame);
			const std::span<const float> own = scores.subspan(pattern * samples, samples);
			const ptrdiff_t first = FirstPlace(pattern, frame);
			const float* frameScores = own.data() + first;
			if (first < 0 || first + readPlaces > std::ssize(own))
			{
				for (ptrdiff_t place = 0; place < readPlaces; ++place)
				{
					const ptrdiff_t at = first + place;
					_scores[static_cast<size_t>(place)] =
						at >= 0 && at < std::ssize(own) ? own[static_cast<size_t>(at)] : 0;
				}
				frameScores = _scores.Data();
			}
			Advance(lane, frameScores, jump, movesOf(frame, lane));
		}
		std::swap(_values, _nextValues);
	}

	_markers.resize(frames);
	size_t best = FindBest();
	for (size_t frame = frames; frame-- > 0;)
	{
		const size_t lane = best / _places;
		const size_t place = best % _places;
		Marker& marker = _markers[frame];
		marker.pattern = PatternAfter(lane, frame);
		const ptrdiff_t at = FirstPlace(marker.pattern, frame) + static_cast<ptrdiff_t>(place);
		// Not at the very ends, so that there is something beside it on both sides
		marker.patternPlace = static_cast<size_t>(std::clamp<ptrdiff_t>(at, 1, static_cast<ptrdiff_t>(samples) - 2));
		marker.place = static_cast<double>(marker.patternPlace) + _format.offsets[marker.pattern];
		marker.score = scores[marker.pattern * samples + marker.patternPlace];

		const Moves& moves = movesOf(frame, lane)[place / Float8::kSize];
		const auto isSet = [place](uint8_t bits) { return (bits >> place % Float8::kSize & 1) != 0; };
		if (isSet(moves.jump))
			best = _origins[frame];
		else if (isSet(moves.earlier))
			++best;
		else if (isSet(moves.later))
			--best;
	}
	return _markers;
}

// The place with the highest value, counted through all lanes
size_t MarkerPath::FindBest()
{
	size_t best = 0;
	float highest = kImpossibleValue;
	for (size_t lane = 0; lane < _laneCount; ++lane)
	{
		const std::span<const float> values = Lane(_values, lane);
		for (size_t i = 0; i < values.size(); i += Float8::kSize)
		{
			if (HigherBits(Float8::Load(&values[i]), Float8(highest)) == 0)
				continue;
			for (size_t k = i; k < i + Float8::kSize; ++k)
			{
				if (values[k] <= highest)
					continue;
				highest = values[k];
				best = lane * _places + k;
			}
		}
	}
	return best;
}

void MarkerPath::Advance(size_t lane, const float* scores, float jump, Moves* moves)
{
	const float* const values = Lane(_values, lane).data();
	float* const nextValues = Lane(_nextValues, lane).data();
	const Float8 slideCost(kSlideCost);
	const Float8 afterJump(jump);
	for (size_t vector = 0; vector < _vectors; ++vector)
	{
		const size_t i = vector * Float8::kSize;
		Float8 best = Float8::Load(values + i);
		const auto compare = [&best](Float8 other)
		{
			const uint32_t isHigher = HigherBits(other, best);
			best = Max(other, best);
			return static_cast<uint8_t>(isHigher);
		};
		moves[vector].later = compare(Float8::Load(values + i - 1) - slideCost);
		moves[vector].earlier = compare(Float8::Load(values + i + 1) - slideCost);
		moves[vector].jump = compare(afterJump);
		(best + Float8::Load(scores + i)).Store(nextValues + i);
	}
	std::fill(nextValues + _places, nextValues + _vectors * Float8::kSize, kImpossibleValue);
}

std::span<const MarkerPath::Stretch> MarkerPath::FindStretches(std::span<const Marker> markers)
{
	assert(markers.size() <= _rests.size());
	MeasurePace(markers);
	// The pace is more exact once the losses are known, and then so are they
	for (int round = 0; round < 2; ++round)
	{
		for (size_t k = 0; k < markers.size(); ++k)
			_rests[k] = markers[k].place - static_cast<double>(k) * _pace;
		CutIntoLevels(markers);
		CollectStretches(markers);
		CorrectPace(markers);
	}

	_parts.clear();
	for (const Stretch& stretch : _stretches)
		AddPartsWithSignal(stretch, markers);
	return _parts;
}

// The line of a stretch goes on through silence and noise, where any marker is as good as another
void MarkerPath::AddPartsWithSignal(const Stretch& stretch, std::span<const Marker> markers)
{
	size_t k = stretch.first;
	while (k <= stretch.last)
	{
		if (!_isOnLine[k] || markers[k].score <= 0)
		{
			++k;
			continue;
		}
		Stretch part = {.first = k, .last = k, .pattern = stretch.pattern};
		double sum = 0;
		double highest = 0;
		for (; k <= stretch.last && sum > highest - kEndCost && sum >= 0; ++k)
		{
			if (!_isOnLine[k])
				continue;
			sum += markers[k].score;
			if (sum <= highest)
				continue;
			highest = sum;
			part.last = k;
		}
		k = part.last + 1;
		AddPart(part, markers);
	}
}

void MarkerPath::AddPart(Stretch& part, std::span<const Marker> markers)
{
	double weights = 0;
	double sum = 0;
	double scores = 0;
	size_t count = 0;
	for (size_t k = part.first; k <= part.last; ++k)
	{
		scores += markers[k].score;
		if (!_isOnLine[k])
			continue;
		const double weight = WeightOfMarker(markers[k]);
		weights += weight;
		sum += weight * (markers[k].place - static_cast<double>(k) * _pace);
		++count;
	}
	part.place = sum / weights;
	part.pace = _pace;
	part.score = scores / static_cast<double>(part.last - part.first + 1);
	if (part.score > (count > 2 ? kLeastScore : kLeastScoreOfFew))
		_parts.push_back(part);
}

// The pace and the noise, from pairs of markers. Most neighbours have no loss between them, so what most of them have
// in common is the sender's clock. Over a longer distance, it is more exact.
void MarkerPath::MeasurePace(std::span<const Marker> markers)
{
	_pace = _format.frameSamples;
	_noise = kUsualNoise;
	for (const size_t distance : {size_t{1}, size_t{4}, size_t{16}})
	{
		if (markers.size() <= distance)
			return;
		_steps.clear();
		for (size_t k = distance; k < markers.size(); ++k)
			_steps.push_back(markers[k].place - markers[k - distance].place - static_cast<double>(distance) * _pace);
		const double middle = distance == 1 ? MedianOf(_steps) : 0;
		std::erase_if(_steps, [middle](double step) { return std::abs(step - middle) >= kMostQuietStep; });
		if (_steps.size() < 6)
			continue;
		const double drift = MedianOf(_steps);
		_pace += drift / static_cast<double>(distance);
		if (distance > 1)
			continue;
		for (double& step : _steps)
			step = std::abs(step - drift);
		// From the median to the standard deviation, and from the difference of two places to one of them
		constexpr double kNoisePerMedian = 1 / 0.6745 / std::numbers::sqrt2;
		_noise = std::clamp(MedianOf(_steps) * kNoisePerMedian, 0.11, 0.3);
	}
}

// The most likely true rests, if they stay the same except for a few breaks. Dynamic programming again: each rest that
// was measured can be the true one of the markers around it.
void MarkerPath::CutIntoLevels(std::span<const Marker> markers)
{
	const size_t count = markers.size();
	const std::span<double> costs = std::span(_costs).first(count);
	std::ranges::fill(costs, 0.0);
	const auto cheapest = [costs] { return static_cast<size_t>(std::ranges::min_element(costs) - costs.begin()); };
	for (size_t k = 0; k < count; ++k)
	{
		const size_t best = cheapest();
		const double afterBreak = costs[best] + kBreakCost;
		// The clearer a marker is, the less likely it is at a wrong place
		const double mostCost = std::clamp(3 * (static_cast<double>(markers[k].score) - 4), 4.0, 40.0);
		const size_t lane = LaneOf(markers[k].pattern, k);
		for (size_t level = 0; level < count; ++level)
		{
			_levelsBefore[k * count + level] = afterBreak < costs[level] ? best : level;
			const double distance = _rests[k] / _noise - _rests[level] / _noise;
			// By chance, as many samples as whole frames have can be missing. Then only the pattern shows it.
			const bool isSameLane = LaneOf(markers[level].pattern, level) == lane;
			const double cost = isSameLane ? std::min(distance * distance, mostCost) : mostCost;
			costs[level] = std::min(costs[level], afterBreak) + cost;
		}
	}
	if (count == 0)
		return;
	size_t level = cheapest();
	for (size_t k = count; k-- > 0;)
	{
		_levels[k] = level;
		level = _levelsBefore[k * count + level];
	}
}

// Markers of the same level belong together, if their patterns also follow each other
void MarkerPath::CollectStretches(std::span<const Marker> markers)
{
	_stretches.clear();
	for (size_t begin = 0; begin < markers.size();)
	{
		const double level = _rests[_levels[begin]];
		std::ranges::fill(_laneWeights, 0.0);
		size_t end = begin;
		for (; end < markers.size() && _levels[end] == _levels[begin]; ++end)
			_laneWeights[LaneOf(markers[end].pattern, end)] += std::max<double>(markers[end].score, kLeastWeight);
		const size_t lane = static_cast<size_t>(std::ranges::max_element(_laneWeights) - _laneWeights.begin());
		Stretch stretch{.first = markers.size(), .pattern = lane};
		for (size_t k = begin; k < end; ++k)
		{
			_isOnLine[k] = LaneOf(markers[k].pattern, k) == lane && std::abs(_rests[k] - level) < 5 * _noise;
			if (!_isOnLine[k])
				continue;
			stretch.first = std::min(stretch.first, k);
			stretch.last = k;
		}
		if (stretch.first < markers.size())
			_stretches.push_back(stretch);
		begin = end;
	}
}

// One line for each stretch, all with the same slope
void MarkerPath::CorrectPace(std::span<const Marker> markers)
{
	double moment = 0;
	double scatter = 0;
	for (const Stretch& stretch : _stretches)
	{
		double weights = 0;
		double sum = 0;
		for (size_t k = stretch.first; k <= stretch.last; ++k)
		{
			const double weight = _isOnLine[k] ? WeightOfMarker(markers[k]) : 0;
			weights += weight;
			sum += weight * static_cast<double>(k);
		}
		const double middle = sum / weights;
		for (size_t k = stretch.first; k <= stretch.last; ++k)
		{
			const double weight = _isOnLine[k] ? WeightOfMarker(markers[k]) : 0;
			const double distance = static_cast<double>(k) - middle;
			moment += weight * distance * _rests[k];
			scatter += weight * distance * distance;
		}
	}
	if (scatter > 100) // or a few weak markers would decide
		_pace += moment / scatter;
}

} // namespace dsp
