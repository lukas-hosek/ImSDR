// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/DecimationKeys.hpp"

#include "modules/panels/IModulePanel.hpp"

#include <format>
#include <imgui_bevel/Form.hpp>

namespace modules
{

static std::vector<bevel::KeySpec> MakeDecimationKeys(int highest)
{
	std::vector<bevel::KeySpec> keys;
	for (int decimation = 1; decimation <= highest; decimation *= 2)
		keys.push_back({std::format("{}×", decimation)});
	return keys;
}

DecimationKeys::DecimationKeys(int highest) : _keys("decimation", MakeDecimationKeys(highest))
{
}

void DecimationKeys::Render(int& decimation, bool isLocked)
{
	// Each key stands for one more power of two, so the decimation is also the mask of its key
	const int picked = bevel::Form::KeyRow(
		"Decimate", _keys, static_cast<uint32_t>(decimation), kPanelControlColumn, isLocked ? ~0u : 0u);
	if (picked >= 0)
		decimation = 1 << picked;
}

} // namespace modules
