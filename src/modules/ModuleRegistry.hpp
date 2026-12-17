// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"

#include <memory>
#include <span>
#include <vector>

namespace modules
{

// All kinds of modules that ImSDR has. Filled once at startup.
class ModuleRegistry final
{
public:
	void Add(std::unique_ptr<ISourceProvider> provider) { _sources.push_back(std::move(provider)); }

	// In the order of the source picker
	std::span<const std::unique_ptr<ISourceProvider>> Sources() const { return _sources; }

private:
	std::vector<std::unique_ptr<ISourceProvider>> _sources;
};

} // namespace modules
