// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/CorrectionKeys.hpp"

#include "modules/panels/IModulePanel.hpp"

#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace modules
{

// In the order of their keys
enum CorrectionKey
{
	kDcBlockKey,
	kIqBalancerKey
};

static std::vector<bevel::KeySpec> MakeCorrectionKeys(bool hasIqBalancer)
{
	std::vector<bevel::KeySpec> keys = {{"DC block"}};
	if (hasIqBalancer)
		keys.push_back({"IQ balancer"});
	return keys;
}

CorrectionKeys::CorrectionKeys(bool hasIqBalancer) : _keys("corrections", MakeCorrectionKeys(hasIqBalancer))
{
}

void CorrectionKeys::Render(IqCorrections& corrections, const char* balancerObstacle)
{
	const uint32_t onMask =
		(corrections.dcBlock ? 1u << kDcBlockKey : 0u) | (corrections.iqBalancer ? 1u << kIqBalancerKey : 0u);
	const uint32_t disabledMask = balancerObstacle != nullptr ? 1u << kIqBalancerKey : 0u;
	switch (bevel::Form::KeyRow("Correct", _keys, onMask, kPanelControlColumn, disabledMask))
	{
	case kDcBlockKey: corrections.dcBlock = !corrections.dcBlock; break;
	case kIqBalancerKey: corrections.iqBalancer = !corrections.iqBalancer; break;
	default: break;
	}
	// A greyed-out key isn't hovered, but the row still is
	const bool isOverBalancer = ImGui::IsItemHovered() && _keys.KeyRect(kIqBalancerKey).Contains(ImGui::GetMousePos());
	if (_keys.HoveredKey() == kDcBlockKey)
		bevel::Tooltip("Removes the DC spike at the centre");
	else if (isOverBalancer)
		bevel::Tooltip(balancerObstacle != nullptr ? balancerObstacle : "Removes the mirror images of strong signals");
}

} // namespace modules
