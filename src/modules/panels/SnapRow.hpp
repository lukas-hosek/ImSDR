// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui_bevel/ComboBox.hpp>
#include <string>
#include <vector>

namespace modules
{

// The row of a form that sets the grid for a drag or a click in the spectrum
class SnapRow final
{
public:
	SnapRow();

	void Render(double& step, float controlColumn); // Hz, one of kSnapSteps

private:
	bevel::ComboBox _list{"snap"};
	std::vector<std::string> _options; // of kSnapSteps
};

} // namespace modules
