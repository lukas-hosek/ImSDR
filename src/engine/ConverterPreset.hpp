// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Converter.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace engine
{

struct ConverterPreset
{
	std::string name;
	dsp::Converter converter;
};

// The converters to choose from: those that come with ImSDR, then the user's own, in the order in which they were added
class ConverterPresets final
{
public:
	ConverterPresets();

	// The first one is no converter at all
	std::span<const ConverterPreset> All() const { return _presets; }
	std::span<const ConverterPreset> Own() const { return All().subspan(_builtInCount); }
	bool IsOwn(size_t index) const { return index >= _builtInCount; }

	// Only the user's own can be changed. All indices are those in All().
	size_t Add(ConverterPreset preset);
	void Rename(size_t index, std::string name);
	void Remove(size_t index);

private:
	std::vector<ConverterPreset> _presets;
	const size_t _builtInCount;
};

} // namespace engine
