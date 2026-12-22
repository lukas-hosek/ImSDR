// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/FilterSlider.hpp"

#include <algorithm>

namespace modules
{

void FilterSlider::Render(double& wish, double widthInUse, std::span<const double> widths, const std::string& text,
	const char* hint, bool isLocked)
{
	const int current = static_cast<int>(std::ranges::find(widths, widthInUse) - widths.begin());
	int picked = current;
	const bool wasAutomatic = wish == 0;
	bool isAutomatic = wasAutomatic;
	_slider.Render(picked, static_cast<int>(widths.size()), text, &isAutomatic, hint, isLocked);
	if (isAutomatic)
		wish = 0;
	else if (wasAutomatic || picked != current) // otherwise the wish stays, which may not be one of the widths
		wish = widths[static_cast<size_t>(picked)];
}

} // namespace modules
