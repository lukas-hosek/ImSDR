// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Converter.hpp"

#include "base/FrequencyText.hpp"

#include <format>

namespace dsp
{

double Converter::ToRf(double tunerHz) const
{
	switch (mixing)
	{
	case Mixing::SdrPlusLo: return tunerHz + loFrequency;
	case Mixing::SdrMinusLo: return tunerHz - loFrequency;
	case Mixing::LoMinusSdr: return loFrequency - tunerHz;
	case Mixing::None: break;
	}
	return tunerHz;
}

double Converter::ToTuner(double rfHz) const
{
	switch (mixing)
	{
	case Mixing::SdrPlusLo: return rfHz - loFrequency;
	case Mixing::SdrMinusLo: return rfHz + loFrequency;
	case Mixing::LoMinusSdr: return loFrequency - rfHz;
	case Mixing::None: break;
	}
	return rfHz;
}

std::string Converter::Describe() const
{
	const std::string lo = base::MegahertzText(loFrequency);
	switch (mixing)
	{
	case Mixing::SdrPlusLo: return std::format("RF = SDR + {}", lo);
	case Mixing::SdrMinusLo: return std::format("RF = SDR − {}", lo);
	case Mixing::LoMinusSdr: return std::format("RF = {} − SDR", lo);
	case Mixing::None: break;
	}
	return {};
}

} // namespace dsp
