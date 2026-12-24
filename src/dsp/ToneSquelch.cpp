// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/ToneSquelch.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace dsp
{

// Up to the highest tone. A voice starts at 300 Hz, and what is left of it in the transition hardly reaches a tone.
constexpr double kTonePassband = 260;
constexpr double kToneStopband = 600;
// Of the filters of each tone: narrow enough to tell the closest tones apart, 150.0 and 151.4 Hz, and fast enough to
// open within about 0.1 s
constexpr double kToneCutoff = 1.5;
// Of the full deviation: transmitters send the tone with about 10%
constexpr float kLowestTone = 0.02f;
// Over every other tone. While the filters rise, a neighbour can come close; once they have, the closest tones are
// 1.9 times apart.
constexpr float kToneMargin = 1.5f;

ToneSquelch::ToneSquelch(double sampleRate, int maxInputSamples)
	: _toSlowRate(sampleRate, kRate, kTonePassband, kToneStopband, maxInputSamples),
	  _input(static_cast<size_t>(maxInputSamples)), _slow(static_cast<size_t>(_toSlowRate.MaxOutputSamples())),
	  _share(static_cast<float>(1 - std::exp(-2 * std::numbers::pi * kToneCutoff / kRate)))
{
	for (size_t i = 0; i < kCtcssTones.size(); ++i)
	{
		const std::complex<double> rotation = std::polar(1.0, -2 * std::numbers::pi * kCtcssTones[i] / kRate);
		_rotations.real[i] = static_cast<float>(rotation.real());
		_rotations.imaginary[i] = static_cast<float>(rotation.imag());
	}
	Reset();
}

void ToneSquelch::SetTone(std::optional<size_t> index)
{
	// Another tone has to be heard first
	if (index != _tone)
		_isOpen = !index;
	_tone = index;
}

void ToneSquelch::Reset()
{
	_toSlowRate.Reset();
	_oscillators.real.fill(1);
	_oscillators.imaginary.fill(0);
	_first = {};
	_second = {};
	_isOpen = !_tone;
}

void ToneSquelch::Process(std::span<const float> demodulated)
{
	std::ranges::transform(demodulated, _input.Data(), [](float level) { return std::complex<float>(level, 0); });
	const int count = _toSlowRate.Process(_input.Span().first(demodulated.size()), _slow.Data());
	for (const std::complex<float> sample : _slow.Span().first(static_cast<size_t>(count)))
		ProcessSlowSample(sample.real());
}

void ToneSquelch::ProcessSlowSample(float sample)
{
	const base::Float8 input(sample);
	const base::Float8 share(_share);
	const auto smooth = [share](std::array<float, kPlaces>& states, size_t place, base::Float8 value)
	{
		const base::Float8 last = base::Float8::Load(&states[place]);
		const base::Float8 next = MultiplyAdd(share, value - last, last);
		next.Store(&states[place]);
		return next;
	};
	alignas(32) std::array<float, kPlaces> powers;
	for (size_t i = 0; i < kPlaces; i += base::Float8::kSize)
	{
		const base::Float8 lastReal = base::Float8::Load(&_oscillators.real[i]);
		const base::Float8 lastImaginary = base::Float8::Load(&_oscillators.imaginary[i]);
		const base::Float8 rotationReal = base::Float8::Load(&_rotations.real[i]);
		const base::Float8 rotationImaginary = base::Float8::Load(&_rotations.imaginary[i]);
		base::Float8 real = lastReal * rotationReal - lastImaginary * rotationImaginary;
		base::Float8 imaginary = MultiplyAdd(lastReal, rotationImaginary, lastImaginary * rotationReal);
		// Rounding would change its length in the long run. This is the first step of 1 / sqrt(x) for x near 1.
		const base::Float8 correction = base::Float8(1.5f)
			- base::Float8(0.5f) * MultiplyAdd(real, real, imaginary * imaginary);
		real = real * correction;
		imaginary = imaginary * correction;
		real.Store(&_oscillators.real[i]);
		imaginary.Store(&_oscillators.imaginary[i]);

		const base::Float8 smoothReal = smooth(_second.real, i, smooth(_first.real, i, input * real));
		const base::Float8 smoothImaginary =
			smooth(_second.imaginary, i, smooth(_first.imaginary, i, input * imaginary));
		MultiplyAdd(smoothReal, smoothReal, smoothImaginary * smoothImaginary).Store(&powers[i]);
	}
	if (!_tone)
	{
		_isOpen = true;
		return;
	}
	const float own = std::exchange(powers[*_tone], 0.0f);
	const float strongestOther = *std::max_element(powers.begin(), powers.begin() + kCtcssTones.size());
	// Half of a real tone turns the other way, which the filters take away
	constexpr float kLowestPower = kLowestTone / 2 * (kLowestTone / 2);
	_isOpen = own > kLowestPower && own > kToneMargin * kToneMargin * strongestOther;
}

} // namespace dsp
