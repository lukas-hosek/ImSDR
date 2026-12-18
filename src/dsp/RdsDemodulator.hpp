// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/DownConverter.hpp"
#include "dsp/FirFilter.hpp"
#include "dsp/PhaseLockedLoop.hpp"

#include <array>
#include <complex>
#include <cstdint>
#include <span>

namespace dsp
{

// Finds the bits of RDS in the multiplex of an FM broadcast station: on 57 kHz, at 1187.5 bits a second
class RdsDemodulator final
{
public:
	RdsDemodulator(double multiplexRate, int maxInputSamples);

	// Returns the bits that this part of the multiplex completes, each 0 or 1. They are valid until the next call.
	std::span<const uint8_t> Process(std::span<const float> multiplex);
	void Reset(); // for another station

private:
	// Each bit is sent as two halves of opposite sign, called chips here. This rate has 8 samples for each chip.
	static constexpr double kSampleRate = 19'000;
	static constexpr int kChipSamples = 8;

	void DesignMatchedFilter();
	void ProcessSample(float sample);
	void TakeChip(float chip, float halfway);
	float Interpolate(double samplesBack) const;

	DownConverter _converter;
	FirFilter _matchedFilter;
	PhaseLockedLoop _carrierLoop;
	base::AlignedBuffer<std::complex<float>> _input;
	base::AlignedBuffer<std::complex<float>> _baseband;
	base::AlignedBuffer<uint8_t> _bits;
	size_t _bitCount = 0; // in _bits, of this call
	double _power; // of the baseband, for the loop's error

	// The newest samples in phase with the carrier, for finding the chips between them
	std::array<float, 2 * kChipSamples> _history = {};
	size_t _newest = 0; // in _history
	double _untilChip; // samples
	float _lastChip = 0;
	float _chipPower;

	// Which two chips form a bit isn't known at first. Both ways are tried, and the one with the larger differences
	// between its chips wins.
	std::array<float, 2> _pairingStrength = {};
	size_t _chipCount = 0;
	bool _lastCoded = false; // as sent: each bit is the difference of two of these
};

} // namespace dsp
