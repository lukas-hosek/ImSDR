// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/AutomaticSlider.hpp"

#include "modules/panels/IModulePanel.hpp"

#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace modules
{

AutomaticSlider::AutomaticSlider(const std::string& label)
	: _label(label), _slider(label), _automaticKey(label + " auto", {{"Auto"}})
{
}

void AutomaticSlider::Render(
	int& index, int stopCount, const std::string& text, bool* isAutomatic, const char* hint, bool isLocked)
{
	bevel::Form::Row(_label.c_str(), kPanelControlColumn, _automaticKey);
	{
		const bevel::GreyedOut greyedOut(isLocked || (isAutomatic != nullptr && *isAutomatic));
		_slider.Render(index, stopCount, text);
	}
	if (isAutomatic == nullptr)
		return;
	if (bevel::Form::KeysAtEnd(_automaticKey, *isAutomatic ? 1u : 0u, isLocked ? 1u : 0u) == 0)
		*isAutomatic = !*isAutomatic;
	if (_automaticKey.HoveredKey() == 0)
		bevel::Tooltip(hint);
}

} // namespace modules
