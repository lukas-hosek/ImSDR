// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/StereoDecoder.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace dsp
{

constexpr double kPilotLoopBandwidth = 10; // Hz
// Hz: the pilot near 0 Hz, without the audio, which is at least 4 kHz away
constexpr double kPilotSmoothing = 500;
constexpr double kPilotAverageCutoff = 5; // Hz
// Of the full deviation. Stations send it with 8 to 10%.
constexpr double kNominalPilot = 0.09;
// Stereo begins above the first and ends below the second, so that it doesn't flicker
constexpr double kPilotForStereo = 0.03;
constexpr double kPilotForMono = 0.02;
constexpr double kBlendSeconds = 0.02;

static double ShareOfStep(double cutoff, double stepRate)
{
	return 1 - std::exp(-2 * std::numbers::pi * cutoff / stepRate);
}

StereoDecoder::StereoDecoder(double sampleRate)
	: _sampleRate(sampleRate),
	  _pilotLoop(sampleRate / static_cast<double>(kPieceSamples), kPilotLoopBandwidth),
	  _smoothingShare(ShareOfStep(kPilotSmoothing, sampleRate / static_cast<double>(kPieceSamples))),
	  _averageShare(ShareOfStep(kPilotAverageCutoff, sampleRate / static_cast<double>(kPieceSamples))),
	  _blendStep(static_cast<float>(1 / (kBlendSeconds * sampleRate)))
{
	// The FM demodulator takes the difference from one sample to the next, which weakens higher frequencies a little.
	// The stereo signal is around 38 kHz and the mono signal near 0 Hz, so without this some of each channel would be
	// left in the other one.
	const double turn = std::numbers::pi * 2 * kPilotFrequency / sampleRate;
	_differenceGain = static_cast<float>(turn / std::sin(turn));
	Reset();
}

void StereoDecoder::SetEnabled(bool isEnabled)
{
	_isEnabled = isEnabled;
	if (!isEnabled)
		_isStereo = false;
}

void StereoDecoder::Reset()
{
	_pilotLoop.Reset();
	_pilotLoop.AddFrequency(2 * std::numbers::pi * kPilotFrequency * static_cast<double>(kPieceSamples) / _sampleRate);
	_mixed = 0;
	_position = 0;
	_smoothed = 0;
	_average = 0;
	_isStereo = false;
	_blend = 0;
	StartPiece();
}

void StereoDecoder::StartPiece()
{
	_oscillator = _pilotLoop.Oscillator();
	_rotation = std::polar(1.0, _pilotLoop.Frequency() / static_cast<double>(kPieceSamples));
	std::complex<double> turn = 1;
	for (size_t i = 0; i < _realTurns.size(); ++i)
	{
		_realTurns[i] = static_cast<float>(turn.real());
		_imaginaryTurns[i] = static_cast<float>(turn.imag());
		turn *= _rotation;
	}
	_vectorRotation = std::complex<float>(turn);
}

void StereoDecoder::Process(std::span<const float> multiplex, std::complex<float>* channels)
{
	while (!multiplex.empty())
	{
		if (!_isEnabled && _blend == 0)
		{
			std::ranges::transform(multiplex, channels, [](float level) { return std::complex<float>(level, level); });
			return;
		}
		const size_t count = std::min(multiplex.size(), kPieceSamples - _position);
		ProcessPart(multiplex.first(count), channels);
		multiplex = multiplex.subspan(count);
		channels += count;
	}
}

void StereoDecoder::ProcessPart(std::span<const float> multiplex, std::complex<float>* channels)
{
	constexpr size_t kVector = base::Float8::kSize;
	const base::Float8 firstReal(static_cast<float>(_oscillator.real()));
	const base::Float8 firstImaginary(static_cast<float>(_oscillator.imag()));
	const base::Float8 realTurns = base::Float8::Load(_realTurns.data());
	const base::Float8 imaginaryTurns = base::Float8::Load(_imaginaryTurns.data());
	base::Float8 real = firstReal * realTurns - firstImaginary * imaginaryTurns;
	base::Float8 imaginary = MultiplyAdd(firstReal, imaginaryTurns, firstImaginary * realTurns);
	const base::Float8 rotationReal(_vectorRotation.real());
	const base::Float8 rotationImaginary(_vectorRotation.imag());

	alignas(32) static constexpr std::array<float, kVector> kPlaces = {1, 2, 3, 4, 5, 6, 7, 8};
	const float blendStep = _isStereo ? _blendStep : -_blendStep;
	base::Float8 blend = MultiplyAdd(base::Float8(blendStep), base::Float8::Load(kPlaces.data()), base::Float8(_blend));
	const base::Float8 blendSteps(static_cast<float>(kVector) * blendStep);
	// The stereo signal is on 38 kHz, twice the pilot: 2 sin(2x) = 4 sin(x) cos(x)
	const base::Float8 differenceGain(4 * _differenceGain);
	base::Float8 mixedReal;
	base::Float8 mixedImaginary;
	const auto decode = [&](const float* levels, std::complex<float>* results)
	{
		const base::Float8 level = base::Float8::Load(levels);
		mixedReal = MultiplyAdd(level, real, mixedReal);
		mixedImaginary = MultiplyAdd(level, imaginary, mixedImaginary);
		const base::Float8 limitedBlend = Min(Max(blend, base::Float8()), base::Float8(1.0f));
		const base::Float8 difference = limitedBlend * differenceGain * real * imaginary * level;
		const auto [first, second] = JoinRealImaginary(level + difference, level - difference);
		first.Store(results);
		second.Store(results + base::Float8::kComplexSize);
		const base::Float8 nextReal = real * rotationReal - imaginary * rotationImaginary;
		imaginary = MultiplyAdd(real, rotationImaginary, imaginary * rotationReal);
		real = nextReal;
		blend += blendSteps;
	};
	size_t i = 0;
	for (; i + kVector <= multiplex.size(); i += kVector)
		decode(&multiplex[i], channels + i);
	if (i < multiplex.size())
	{
		// Zeros in the rest of the vector don't change the sums
		std::array<float, kVector> lastLevels = {};
		std::copy(multiplex.begin() + static_cast<std::ptrdiff_t>(i), multiplex.end(), lastLevels.begin());
		std::array<std::complex<float>, kVector> lastResults;
		decode(lastLevels.data(), lastResults.data());
		std::copy_n(lastResults.begin(), multiplex.size() - i, channels + i);
	}

	_mixed += std::complex<double>(mixedReal.Sum(), -mixedImaginary.Sum());
	_blend = std::clamp(_blend + static_cast<float>(multiplex.size()) * blendStep, 0.0f, 1.0f);
	_position += multiplex.size();
	if (_position == kPieceSamples)
	{
		FinishPiece();
		return;
	}
	for (size_t k = 0; k < multiplex.size(); ++k)
		_oscillator *= _rotation;
}

void StereoDecoder::FinishPiece()
{
	_position = 0;
	_smoothed += _smoothingShare * (_mixed / static_cast<double>(kPieceSamples) - _smoothed);
	_mixed = 0;
	// A sine near 0 Hz is -j times half its amplitude. Turned back, the pilot is real while the loop follows it.
	const std::complex<double> pilot = std::complex<double>(0, 1) * _smoothed;
	// Compared with the pilot that stations send, so that noise hardly moves the loop. Without a pilot it then stays
	// close enough to find one that comes later at once.
	_pilotLoop.Advance(std::clamp(pilot.imag() / (kNominalPilot / 2), -1.0, 1.0));
	_average += _averageShare * (pilot - _average);

	const double inPhase = 2 * _average.real();
	const double crosswise = 2 * std::abs(_average.imag());
	if (!_isStereo)
		_isStereo = _isEnabled && inPhase > kPilotForStereo && crosswise < inPhase / 2;
	else
		_isStereo = inPhase > kPilotForMono && crosswise < inPhase;
	StartPiece();
}

} // namespace dsp
