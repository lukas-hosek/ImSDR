// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/RdsDemodulator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dsp
{

constexpr double kRdsCarrier = 57'000;
constexpr double kRdsBitRate = 1'187.5;
// The standard shapes the chips so that nothing is left beyond twice the bit rate
constexpr double kRdsPassband = 2'400;
constexpr int kMatchedFilterBits = 2; // on each side of the middle
constexpr double kRdsCarrierLoopBandwidth = 20; // Hz
// Of the averages of the power, for the loops' errors. For each sample and each chip.
constexpr double kRdsPowerShare = 0.002;
constexpr float kChipPowerShare = 0.01f;
// How far one chip moves the timing, in samples, when it is a whole chip off
constexpr double kTimingGain = 0.02;
constexpr float kPairingDecay = 0.99f;

RdsDemodulator::RdsDemodulator(double multiplexRate, int maxInputSamples)
	: _converter(multiplexRate, kSampleRate, kRdsPassband, maxInputSamples),
	  _matchedFilter(2 * kMatchedFilterBits * 2 * kChipSamples + 1),
	  _carrierLoop(kSampleRate, kRdsCarrierLoopBandwidth), _input(static_cast<size_t>(maxInputSamples)),
	  _baseband(static_cast<size_t>(_converter.MaxOutputSamples())),
	  _bits(static_cast<size_t>(_converter.MaxOutputSamples() / kChipSamples + 2))
{
	_converter.SetCenter(kRdsCarrier);
	DesignMatchedFilter();
	Reset();
}

// The same shaping as the transmitter's: its spectrum is cos(pi f / 4 bit rate) up to twice the bit rate. Together,
// each chip ends exactly where the next ones begin.
void RdsDemodulator::DesignMatchedFilter()
{
	const double turn = std::numbers::pi / (4 * kRdsBitRate);
	const double highest = 2 * kRdsBitRate;
	const size_t length = _matchedFilter.Length();
	const double middle = static_cast<double>(length / 2);
	std::array<double, 2 * kMatchedFilterBits * 2 * kChipSamples + 1> response;
	double sum = 0;
	for (size_t i = 0; i < length; ++i)
	{
		const double time = (static_cast<double>(i) - middle) / kSampleRate;
		const double angle = 2 * std::numbers::pi * time;
		const double denominator = turn * turn - angle * angle;
		const double value = std::abs(denominator) < 1e-9 * turn * turn
			? highest
			: 2 * turn * std::cos(angle * highest) / denominator;
		// A Hann window, so that cutting it off doesn't add ripple
		response[i] = value * 0.5 * (1 + std::cos(std::numbers::pi * (static_cast<double>(i) - middle) / (middle + 1)));
		sum += response[i];
	}
	std::array<std::complex<float>, response.size()> coefficients;
	std::ranges::transform(response, coefficients.begin(),
		[sum](double value) { return static_cast<float>(value / sum); });
	_matchedFilter.SetCoefficients(coefficients);
}

void RdsDemodulator::Reset()
{
	_matchedFilter.Reset();
	_carrierLoop.Reset();
	_power = 0;
	_history = {};
	_newest = 0;
	_untilChip = kChipSamples;
	_lastChip = 0;
	_chipPower = 0;
	_pairingStrength = {};
	_chipCount = 0;
	_lastCoded = false;
}

std::span<const uint8_t> RdsDemodulator::Process(std::span<const float> multiplex)
{
	std::ranges::transform(multiplex, _input.Data(), [](float level) { return std::complex<float>(level, 0); });
	const auto count = static_cast<size_t>(_converter.Process(_input.Span().first(multiplex.size()), _baseband.Data()));
	const std::span<std::complex<float>> baseband = _baseband.Span().first(count);
	_matchedFilter.Process(baseband);

	_bitCount = 0;
	for (const std::complex<float> sample : baseband)
	{
		// A Costas loop: the signal changes its sign with the bits, so only the product of both parts tells how far the
		// carrier has turned
		const std::complex<double> turned = std::complex<double>(sample) * std::conj(_carrierLoop.Oscillator());
		_power += kRdsPowerShare * (std::norm(turned) - _power);
		const double error = _power > 0 ? turned.real() * turned.imag() / _power : 0;
		_carrierLoop.Advance(std::clamp(error, -1.0, 1.0));
		ProcessSample(static_cast<float>(turned.real()));
	}
	return _bits.Span().first(_bitCount);
}

void RdsDemodulator::ProcessSample(float sample)
{
	_newest = (_newest + 1) % _history.size();
	_history[_newest] = sample;
	_untilChip -= 1;
	if (_untilChip > 0)
		return;
	// The chip was between this sample and the one before
	const double chipBack = -_untilChip;
	TakeChip(Interpolate(chipBack), Interpolate(chipBack + kChipSamples / 2.0));
}

float RdsDemodulator::Interpolate(double samplesBack) const
{
	const auto whole = static_cast<size_t>(samplesBack);
	const auto fraction = static_cast<float>(samplesBack - static_cast<double>(whole));
	const size_t size = _history.size();
	const float later = _history[(_newest + size - whole) % size];
	const float earlier = _history[(_newest + 2 * size - whole - 1) % size];
	return later + fraction * (earlier - later);
}

void RdsDemodulator::TakeChip(float chip, float halfway)
{
	// Gardner's timing: on time, the signal halfway between two chips of opposite sign is 0. Early or late, it leans
	// towards one of them.
	_chipPower += kChipPowerShare * (chip * chip - _chipPower);
	const double error = _chipPower > 0 ? halfway * (_lastChip - chip) / _chipPower : 0;
	_untilChip += kChipSamples + kTimingGain * std::clamp(error, -1.0, 1.0);

	const size_t pairing = _chipCount++ % 2;
	const float difference = _lastChip - chip;
	_lastChip = chip;
	_pairingStrength[pairing] = kPairingDecay * _pairingStrength[pairing] + std::abs(difference);
	if (_pairingStrength[pairing] < _pairingStrength[1 - pairing])
		return;
	// Each bit is sent as its difference to the bit before, so it doesn't matter which way the carrier loop locked
	const bool coded = difference > 0;
	_bits[_bitCount++] = coded != _lastCoded ? 1 : 0;
	_lastCoded = coded;
}

} // namespace dsp
