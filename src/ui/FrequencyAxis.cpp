// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/FrequencyAxis.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace ui
{

struct TickStep
{
	double width; // Hz
	int decimals; // that a label in MHz needs
};

constexpr TickStep kTickSteps[] = {{1e3, 3}, {5e3, 3}, {10e3, 2}, {25e3, 3}, {100e3, 1}, {250e3, 2}, {500e3, 1},
	{1e6, 1}, {2e6, 1}, {5e6, 1}, {10e6, 1}};

float FrequencyAxis::PositionOf(double frequency) const
{
	return _left + static_cast<float>((frequency - _range.lowest) / _range.Width()) * _width;
}

double FrequencyAxis::FrequencyAt(float position) const
{
	return _range.lowest + static_cast<double>((position - _left) / _width) * _range.Width();
}

std::vector<FrequencyTick> FrequencyAxis::Ticks(float minSpacing) const
{
	const double minWidth = _range.Width() * static_cast<double>(minSpacing / _width);
	const TickStep* step = std::ranges::find_if(
		kTickSteps, [&](const TickStep& candidate) { return candidate.width >= minWidth; });
	if (step == std::end(kTickSteps))
		--step;

	std::vector<FrequencyTick> ticks;
	const double end = std::floor(_range.highest / step->width);
	for (double number = std::ceil(_range.lowest / step->width); number <= end; ++number)
	{
		const double frequency = number * step->width;
		ticks.push_back({.frequency = frequency, .label = std::format("{:.{}f}", frequency / 1e6, step->decimals)});
	}
	return ticks;
}

double RoundForDragging(double frequency, double hzPerPixel)
{
	constexpr double kMaxStep = 1000;
	const double step = std::clamp(std::pow(10, std::floor(std::log10(hzPerPixel))), 1.0, kMaxStep);
	return std::round(frequency / step) * step;
}

modules::FrequencyRange FrequencyZoom::Visible(const gpu::SpectrumRange& span) const
{
	const double width = _width > 0 ? std::min(_width, span.sampleRate) : span.sampleRate;
	// The span may have become narrower since the last zoom
	const double maxOffset = (span.sampleRate - width) / 2;
	const double centre = span.centerFrequency + std::clamp(_offset, -maxOffset, maxOffset);
	return {centre - width / 2, centre + width / 2};
}

void FrequencyZoom::Magnify(double factor, double frequency, const gpu::SpectrumRange& span)
{
	const modules::FrequencyRange before = Visible(span);
	const double width = std::clamp(before.Width() / factor, std::min(kMinWidth, span.sampleRate), span.sampleRate);
	const double position = (frequency - before.lowest) / before.Width();
	const double maxOffset = (span.sampleRate - width) / 2;
	const double offset = frequency + (0.5 - position) * width - span.centerFrequency;
	_offset = std::clamp(offset, -maxOffset, maxOffset);
	_width = width < span.sampleRate ? width : 0;
}

} // namespace ui
