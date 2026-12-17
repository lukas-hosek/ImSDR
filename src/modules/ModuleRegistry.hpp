// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IDemodulator.hpp"
#include "modules/IIqSource.hpp"

#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace modules
{

struct DemodulatorType
{
	std::string_view typeId; // "radio"
	std::string_view name;   // "Radio"
	std::string_view hint;   // "FM AM SSB CW", in the add menu
	std::unique_ptr<IDemodulator> (*create)(ModuleContext& context, int number);
};

// All kinds of modules that ImSDR has. Filled once at startup.
class ModuleRegistry final
{
public:
	void Add(std::unique_ptr<ISourceProvider> provider) { _sources.push_back(std::move(provider)); }
	void Add(const DemodulatorType& type) { _demodulators.push_back(type); }

	// In the order of the source picker and the add menu
	std::span<const std::unique_ptr<ISourceProvider>> Sources() const { return _sources; }
	std::span<const DemodulatorType> Demodulators() const { return _demodulators; }

private:
	std::vector<std::unique_ptr<ISourceProvider>> _sources;
	std::vector<DemodulatorType> _demodulators;
};

} // namespace modules
