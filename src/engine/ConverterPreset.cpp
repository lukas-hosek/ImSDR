// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/ConverterPreset.hpp"

#include <utility>

namespace engine
{

static std::vector<ConverterPreset> BuiltInConverters()
{
	using enum dsp::Converter::Mixing;
	return {
		{"No converter", {}},
		{"Ham It Up", {SdrMinusLo, 125e6}},
		{"SpyVerter", {SdrMinusLo, 120e6}},
		{"Ham It Down", {SdrPlusLo, 1500e6}},
		{"QO-100 LNB", {SdrPlusLo, 9750e6}},
		{"Ku LNB, high band", {SdrPlusLo, 10'600e6}},
	};
}

ConverterPresets::ConverterPresets() : _presets(BuiltInConverters()), _builtInCount(_presets.size()) {}

size_t ConverterPresets::Add(ConverterPreset preset)
{
	_presets.push_back(std::move(preset));
	return _presets.size() - 1;
}

void ConverterPresets::Rename(size_t index, std::string name)
{
	if (IsOwn(index))
		_presets.at(index).name = std::move(name);
}

void ConverterPresets::Remove(size_t index)
{
	if (IsOwn(index) && index < _presets.size())
		_presets.erase(_presets.begin() + static_cast<std::ptrdiff_t>(index));
}

} // namespace engine
