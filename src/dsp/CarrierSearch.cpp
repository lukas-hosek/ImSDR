// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/CarrierSearch.hpp"

#include "base/Simd.hpp"
#include "dsp/Window.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace dsp
{

using base::Float8;

// So many lines beside a peak still belong to it
constexpr ptrdiff_t kPeakReach = 2;

// The line of a signal that is good enough for a frame has 25 times the power of the median, also if it is there for
// only a twentieth of the time. In noise, the highest one has less than twice as much.
constexpr float kLeastProminence = 3;
// Of a filter of 7 taps for half the rate: those at a distance of 1 and of 3 from the middle one, which is 0.5. They are
// the least squares for the lines up to kMostReach. Only noise is folded onto those, so it needn't be perfect.
constexpr float kNearTap = 0.31329966f;
constexpr float kFarTap = -0.09104062f;
constexpr size_t kFilterTaps = 7;
// Times the average power. An impulse would otherwise hide the signal's line, as its eighth power counts in all lines.
constexpr float kMostPower = 9;
constexpr size_t kPiece = 512; // samples at half the rate

CarrierSearch::CarrierSearch(int power, double reach, size_t fftSize)
	: _power(power), _reach(static_cast<ptrdiff_t>(std::floor(2 * power * reach * static_cast<double>(fftSize)))),
	  _fft(fftSize), _window(MakeWindow(WindowFunction::Hann, static_cast<int>(fftSize))),
	  _even(kPiece + Float8::kSize), _odd(kPiece + Float8::kSize), _halved(fftSize), _transform(fftSize),
	  _sums(fftSize), _powers(static_cast<size_t>(2 * _reach + 1)), _sorted(_powers.size())
{
	assert((power == 2 || power == 4) && power * reach <= kMostReach);
}

std::span<const double> CarrierSearch::Find(std::span<const std::complex<float>> samples)
{
	assert(samples.size() >= 2 * _fft.Size() + kFilterTaps - 2);
	_sums.Clear();
	const float scale = ScaleOf(samples);
	const size_t count = (samples.size() - kFilterTaps) / 2 + 1;
	// Each spectrum begins three quarters after the one before
	const size_t kept = _fft.Size() / 4;
	RaiseAndHalve(samples, scale, _halved.Span());
	AddSpectrum();
	for (size_t start = _fft.Size(); start + _fft.Size() - kept <= count; start += _fft.Size() - kept)
	{
		std::copy_n(_halved.Data() + _fft.Size() - kept, kept, _halved.Data());
		RaiseAndHalve(samples.subspan(2 * start), scale, _halved.Span().subspan(kept));
		AddSpectrum();
	}

	// The transform has the lines below 0 at its end
	const float* const sums = _sums.Data();
	std::copy_n(sums + _fft.Size() - static_cast<size_t>(_reach), _reach, _powers.begin());
	std::copy_n(sums, _reach + 1, _powers.begin() + _reach);
	std::ranges::copy(_powers, _sorted.begin());
	std::ranges::nth_element(_sorted, _sorted.begin() + _reach);
	const float least = _sorted[static_cast<size_t>(_reach)] * kLeastProminence;
	size_t foundCount = 0;
	while (foundCount < kCandidates)
	{
		const ptrdiff_t peak = std::ranges::max_element(_powers) - _powers.begin();
		if (_powers[static_cast<size_t>(peak)] <= least)
			break;
		_found[foundCount++] = (static_cast<double>(peak - _reach) + OffsetOfPeak(static_cast<size_t>(peak)))
			/ static_cast<double>(2 * _fft.Size()) / _power;
		const ptrdiff_t last = std::min(peak + kPeakReach, std::ssize(_powers) - 1);
		for (ptrdiff_t line = std::max<ptrdiff_t>(peak - kPeakReach, 0); line <= last; ++line)
			_powers[static_cast<size_t>(line)] = 0;
	}
	return std::span(_found).first(foundCount);
}

// How far the line really is from the highest one of the spectrum: by a parabola through the logarithms of the powers
// there and beside it
double CarrierSearch::OffsetOfPeak(size_t peak) const
{
	if (peak == 0 || peak + 1 == _powers.size() || _powers[peak - 1] <= 0 || _powers[peak + 1] <= 0)
		return 0;
	const double before = std::log(static_cast<double>(_powers[peak - 1]));
	const double there = std::log(static_cast<double>(_powers[peak]));
	const double after = std::log(static_cast<double>(_powers[peak + 1]));
	const double curve = before - 2 * there + after;
	return curve < 0 ? (before - after) / 2 / curve : 0;
}

// Makes the average power 1. The eighth power of a level, as it comes out here, would soon be too much or too little for
// a float.
float CarrierSearch::ScaleOf(std::span<const std::complex<float>> samples)
{
	Float8 sum;
	for (size_t i = 0; i + Float8::kSize <= samples.size(); i += Float8::kSize)
		sum += ComplexPowers(Float8::Load(&samples[i]), Float8::Load(&samples[i + Float8::kComplexSize]));
	const float power = sum.Sum() / static_cast<float>(samples.size());
	return power > 0 ? 1 / std::sqrt(power) : 0;
}

// The lines are in only a part of the span of the signal's power, so half of the rate is enough for them. The sizes of
// halved are multiples of a vector.
void CarrierSearch::RaiseAndHalve(std::span<const std::complex<float>> samples, float scale,
	std::span<std::complex<float>> halved)
{
	const Float8 scales(scale);
	const Float8 limit(kMostPower);
	const auto raise = [&](const std::complex<float>* source)
	{
		const Float8 sample = Float8::Load(source) * scales;
		const Float8 squares = sample * sample;
		const Float8 power = squares + SwapRealImaginary(squares);
		const Float8 square = ComplexMultiply(sample, sample) * Reciprocal(Max(power, limit)) * limit;
		return _power == 2 ? square : ComplexMultiply(square, square);
	};
	const Float8 middleTap(0.5f);
	const Float8 nearTap(kNearTap);
	const Float8 farTap(kFarTap);
	for (size_t first = 0; first < halved.size(); first += kPiece)
	{
		const std::span<const std::complex<float>> source = samples.subspan(2 * first);
		const size_t count = std::min(kPiece, halved.size() - first);
		// The filter reaches 3 samples of each kind beyond the last one
		const size_t needed = std::min(count + Float8::kComplexSize, source.size() / 2);
		size_t i = 0;
		for (; i + Float8::kComplexSize <= needed; i += Float8::kComplexSize)
		{
			const auto [even, odd] = SplitEvenOdd(raise(&source[2 * i]), raise(&source[2 * i + Float8::kComplexSize]));
			even.Store(&_even[i]);
			odd.Store(&_odd[i]);
		}
		if (i < count + kFilterTaps / 2)
		{
			std::array<std::complex<float>, 2 * Float8::kComplexSize> rest{};
			std::ranges::copy(source.subspan(2 * i), rest.begin());
			const auto [even, odd] = SplitEvenOdd(raise(rest.data()), raise(rest.data() + Float8::kComplexSize));
			even.Store(&_even[i]);
			odd.Store(&_odd[i]);
		}
		for (i = 0; i < count; i += Float8::kComplexSize)
		{
			const Float8 near = Float8::Load(&_even[i + 1]) + Float8::Load(&_even[i + 2]);
			const Float8 far = Float8::Load(&_even[i]) + Float8::Load(&_even[i + 3]);
			MultiplyAdd(near, nearTap, MultiplyAdd(far, farTap, Float8::Load(&_odd[i + 1]) * middleTap))
				.Store(&halved[first + i]);
		}
	}
}

void CarrierSearch::AddSpectrum()
{
	for (size_t i = 0; i < _fft.Size(); i += Float8::kComplexSize)
		(Float8::Load(&_halved[i]) * Float8::RepeatPairs(&_window[i])).Store(&_transform[i]);
	_fft.Forward(_transform.Span());
	for (size_t i = 0; i < _fft.Size(); i += Float8::kSize)
	{
		const Float8 powers =
			ComplexPowers(Float8::Load(&_transform[i]), Float8::Load(&_transform[i + Float8::kComplexSize]));
		(Float8::Load(&_sums[i]) + powers).Store(&_sums[i]);
	}
}

} // namespace dsp
