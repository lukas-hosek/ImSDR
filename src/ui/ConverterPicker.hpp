// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"

#include <imgui_bevel/FrequencyDial.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/Popover.hpp>
#include <string_view>

namespace ui
{

// The key beside the SDR's dial, and its popover for the converter between the antenna and the SDR
class ConverterPicker final
{
public:
	explicit ConverterPicker(engine::Receiver& receiver);

	// The key at the cursor. The popover stays inside the area, which has to be below the key.
	void Render(const ImRect& popoverArea);

private:
	void RenderKey();
	void RenderPresets();
	void RenderPreset(std::string_view name, std::string_view note, const dsp::Converter& converter, bool isSelected);
	void RenderManual(bool isLocked);

	engine::Receiver& _receiver;
	bevel::KeyGroup _key;
	bevel::Popover _popover;
	bevel::FrequencyDial _loDial;
	bevel::KeyGroup _mixingKeys;
};

} // namespace ui
