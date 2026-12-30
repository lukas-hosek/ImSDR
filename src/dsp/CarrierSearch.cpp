// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/CarrierSearch.hpp"

#include "base/Simd.hpp"
#include "dsp/Window.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>

namespace dsp
{

using base::Float8;

// So many lines beside a peak still belong to it
constexpr ptrdiff_t kPeakReach = 2;

CarrierSearch::CarrierSearch(int power, double reach, size_t fftSize)
	: _power(power), _reach(static_cast<ptrdiff_t>(std::floor(power * reach * static_cast<double>(fftSize)))),
	  _fft(fftSize), _window(MakeWindow(WindowFunction::Hann, static_cast<int>(fftSize))), _transform(fftSize),
	  _powers(static_cast<size_t>(2 * _reach + 1))
{
	assert((power == 2 || power == 4) && _reach < static_cast<ptrdiff_t>(fftSize / 2));
}

std::array<double, CarrierSearch::kCandidates> CarrierSearch::Find(std::span<const std::complex<float>> samples)
{
	assert(samples.size() >= _fft.Size());
	std::ranges::fill(_powers, 0.0f);
	// The eighth power of a level, as it comes out here, would soon be too much or too little for a float
	Float8 sum;
	for (size_t i = 0; i + Float8::kSize <= samples.size(); i += Float8::kSize)
		sum = sum + ComplexPowers(Float8::Load(&samples[i]), Float8::Load(&samples[i + Float8::kComplexSize]));
	const float power = sum.Sum() / static_cast<float>(samples.size());
	const float scale = power > 0 ? 1 / std::sqrt(power) : 0;
	for (size_t start = 0; start + _fft.Size() <= samples.size(); start += _fft.Size() / 2)
		AddSpectrum(&samples[start], scale);

	std::array<double, kCandidates> found;
	for (double& frequency : found)
	{
		const ptrdiff_t peak = std::ranges::max_element(_powers) - _powers.begin();
		frequency = static_cast<double>(peak - _reach) / static_cast<double>(_fft.Size()) / _power;
		const ptrdiff_t last = std::min(peak + kPeakReach, std::ssize(_powers) - 1);
		for (ptrdiff_t line = std::max<ptrdiff_t>(peak - kPeakReach, 0); line <= last; ++line)
			_powers[static_cast<size_t>(line)] = 0;
	}
	return found;
}

void CarrierSearch::AddSpectrum(const std::complex<float>* samples, float scale)
{
	const Float8 scales(scale);
	for (size_t i = 0; i < _fft.Size(); i += Float8::kComplexSize)
	{
		const Float8 sample = Float8::Load(samples + i) * scales;
		const Float8 square = ComplexMultiply(sample, sample);
		const Float8 raised = _power == 2 ? square : ComplexMultiply(square, square);
		(raised * Float8::RepeatPairs(&_window[i])).Store(&_transform[i]);
	}
	_fft.Forward(_transform.Span());
	for (size_t i = 0; i < _powers.size(); ++i)
	{
		// The transform has the lines below 0 at its end
		const size_t line = i + _fft.Size() - static_cast<size_t>(_reach);
		_powers[i] += std::norm(_transform[line % _fft.Size()]);
	}
}

} // namespace dsp
