// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Converter.hpp"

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

} // namespace dsp
