// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"

#include <cstddef>
#include <imgui_bevel/EditableList.hpp>
#include <imgui_bevel/FrequencyDial.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/Popover.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <optional>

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
	void RenderManual(bool isLocked);
	// Adds the converter in use to the list, with its name ready to be changed
	void SavePreset();
	// Where the list has the converter in use. None while it is only set by hand.
	std::optional<size_t> FindPreset() const;
	void Handle(const bevel::EditableListAction& action);

	engine::Receiver& _receiver;
	bevel::KeyGroup _key;
	bevel::Popover _popover;
	bevel::FrequencyDial _loDial;
	bevel::KeyGroup _mixingKeys;
	bevel::EditableList _presets;
	bevel::PushButton _saveButton;
};

} // namespace ui
