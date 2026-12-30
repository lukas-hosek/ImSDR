// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptFrames.hpp"

#include <cmath>

namespace modules
{

void MetopAhrptFrameRow::Add(const MetopAhrptFrame& frame)
{
	const auto isNear = [&frame](const MetopAhrptFrame& other, double frames)
	{
		return std::abs(other.place - frame.place) < frames * MetopAhrptFrame::kSamples;
	};
	const auto isSame = [&](const MetopAhrptFrame& other)
	{
		return frame.isGood ? other.isGood && isNear(other, 0.5) && other.bytes == frame.bytes : isNear(other, 0.4);
	};
	if (std::ranges::any_of(_frames, isSame))
		return;
	if (frame.isGood)
		std::erase_if(_frames, [&](const MetopAhrptFrame& other) { return !other.isGood && isNear(other, 0.4); });
	if (_frames.size() < _frames.capacity())
		_frames.insert(std::ranges::upper_bound(_frames, frame.place, {}, &MetopAhrptFrame::place), frame);
}

bool MetopAhrptFrameRow::HasGoodFrame(double place) const
{
	return std::ranges::any_of(_frames, [place](const MetopAhrptFrame& frame)
		{ return frame.isGood && std::abs(frame.place - place) < MetopAhrptFrame::kSamples / 10; });
}

} // namespace modules
