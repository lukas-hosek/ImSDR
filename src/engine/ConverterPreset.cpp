// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/ConverterPreset.hpp"

#include <vector>

namespace engine
{

std::span<const ConverterPreset> BuiltInConverters()
{
	using enum dsp::Converter::Mixing;
	static const std::vector<ConverterPreset> presets = {
		{"No converter", {}},
		{"Ham It Up", {SdrMinusLo, 125e6}},
		{"SpyVerter", {SdrMinusLo, 120e6}},
		{"QO-100 LNB", {SdrPlusLo, 9750e6}},
		{"Ku LNB, high band", {SdrPlusLo, 10'600e6}},
	};
	return presets;
}

} // namespace engine
