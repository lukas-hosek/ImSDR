// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/SnapRow.hpp"

#include "modules/SnapSteps.hpp"

#include <format>
#include <imgui_bevel/Form.hpp>

namespace modules
{

SnapRow::SnapRow()
{
	for (const double step : kSnapSteps)
		_options.push_back(step < 1'000 ? std::format("{:g} Hz", step) : std::format("{:.3g} kHz grid", step / 1e3));
}

void SnapRow::Render(double& step, float controlColumn)
{
	bevel::Form::Row("Snap to", controlColumn);
	const auto current = std::ranges::find(kSnapSteps, step);
	int selected = current == kSnapSteps.end() ? 0 : static_cast<int>(current - kSnapSteps.begin());
	if (_list.Render(selected, _options))
		step = kSnapSteps[static_cast<size_t>(selected)];
}

} // namespace modules
