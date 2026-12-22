// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/SpectrumAnalyzer.hpp"
#include "modules/Band.hpp"

#include <string>
#include <vector>

namespace ui
{

struct FrequencyTick
{
	double frequency = 0; // Hz
	std::string label; // in MHz
};

// A range of frequencies across a part of the screen
class FrequencyAxis final
{
public:
	FrequencyAxis(const modules::FrequencyRange& range, float left, float width)
		: _range(range), _left(left), _width(width) {}

	[[nodiscard]] const modules::FrequencyRange& Range() const { return _range; }
	[[nodiscard]] float PositionOf(double frequency) const;
	[[nodiscard]] double FrequencyAt(float position) const;
	// Round frequencies that are at least minSpacing apart on the screen
	[[nodiscard]] std::vector<FrequencyTick> Ticks(float minSpacing) const;

private:
	modules::FrequencyRange _range;
	float _left;
	float _width;
};

// For a frequency that the user drags: a round number, but not so round that the picture would jump
[[nodiscard]] double RoundForDragging(double frequency, double hzPerPixel);

// The part of the source's span that the user looks at. It is kept relative to the span's centre, so it moves along
// when the source is tuned to another frequency.
class FrequencyZoom final
{
public:
	[[nodiscard]] modules::FrequencyRange Visible(const gpu::SpectrumRange& span) const;
	// Shows 1 / factor of what it showed before. The given frequency stays where it is, unless an edge is in the way.
	void Magnify(double factor, double frequency, const gpu::SpectrumRange& span);
	// Shows as much as before, from this frequency on, or as close to it as the span's ends allow
	void MoveTo(double lowest, const gpu::SpectrumRange& span);
	// Moves just far enough that the band is visible, or only its centre if the band is too wide
	void Show(const modules::Band& band, const gpu::SpectrumRange& span);

	static constexpr double kMinWidth = 50'000; // Hz

private:
	[[nodiscard]] double WidthIn(const gpu::SpectrumRange& span) const;

	double _width = 0; // Hz; 0 is the whole span, whatever its width
	double _offset = 0; // Hz, from the span's centre to the centre of the visible part
};

} // namespace ui
