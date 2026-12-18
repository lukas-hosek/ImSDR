// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <string>

namespace dsp
{

// Between the tuner and the antenna
struct Converter
{
	enum class Mixing // how the RF is calculated
	{
		None,
		SdrPlusLo,
		SdrMinusLo,
		LoMinusSdr
	};

	Mixing mixing = Mixing::None;
	double loFrequency = 0; // Hz

	double ToRf(double tunerHz) const;
	double ToTuner(double rfHz) const;
	std::string Describe() const; // "RF = SDR + 9750 MHz", empty without one
	// The spectrum arrives upside down
	bool IsMirroring() const { return mixing == Mixing::LoMinusSdr; }

	bool operator==(const Converter& other) const = default;
};

} // namespace dsp
