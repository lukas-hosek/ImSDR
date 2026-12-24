// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/BandFilter.hpp"

#include "dsp/FilterDesign.hpp"

#include <cassert>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr double kBandStopbandDb = 82;

// Odd, so that there is one in the middle
static size_t BandFilterLength(double sampleRate, double transition)
{
	return static_cast<size_t>(KaiserLength(kBandStopbandDb, transition / sampleRate)) | 1;
}

BandFilter::BandFilter(double sampleRate, double transition)
	: _sampleRate(sampleRate), _window(BandFilterLength(sampleRate, transition)),
	  _coefficients(_window.Size()), _filter(_window.Size())
{
	const size_t length = _window.Size();
	const double reach = static_cast<double>(length / 2) + 1;
	for (size_t i = 0; i < length; ++i)
	{
		const double distance = static_cast<double>(i) - static_cast<double>(length / 2);
		_window[i] = static_cast<float>(KaiserWindow(distance / reach, kBandStopbandDb));
	}
}

void BandFilter::SetEdges(double low, double high)
{
	assert(low < high);
	if (low == _low && high == _high)
		return;
	_low = low;
	_high = high;
	const double center = std::numbers::pi * (high + low) / _sampleRate;
	const double halfWidth = std::numbers::pi * (high - low) / _sampleRate;
	const size_t length = _window.Size();
	const auto lowpass = [&](size_t delay)
	{
		const double distance = static_cast<double>(delay) - static_cast<double>(length / 2);
		const double angle = halfWidth * distance;
		return (angle == 0 ? 1 : std::sin(angle) / angle) * _window[delay];
	};
	// A signal in the middle of the band keeps its level
	double sum = 0;
	for (size_t delay = 0; delay < length; ++delay)
		sum += lowpass(delay);
	for (size_t delay = 0; delay < length; ++delay)
	{
		const double distance = static_cast<double>(delay) - static_cast<double>(length / 2);
		_coefficients[delay] = std::complex<float>(std::polar(lowpass(delay) / sum, center * distance));
	}
	_filter.SetCoefficients(_coefficients.Span());
}

} // namespace dsp
