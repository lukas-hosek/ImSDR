// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/panels/AutomaticSlider.hpp"

#include <span>

namespace modules
{

// The row of a panel in which the user chooses the width of an SDR's analog filter, or leaves it to the source
class FilterSlider final
{
public:
	// The wish is 0 for the automatic width. The width in use is the one that the wish leads to, and has to be one of
	// these. The hint says how the automatic one is chosen.
	void Render(double& wish, double widthInUse, std::span<const double> widths, const std::string& text,
		const char* hint, bool isLocked);

private:
	AutomaticSlider _slider{"Filter"};
};

} // namespace modules
