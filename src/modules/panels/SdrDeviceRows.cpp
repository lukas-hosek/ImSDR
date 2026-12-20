// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/SdrDeviceRows.hpp"

#include "modules/panels/IModulePanel.hpp"
#include "modules/panels/SdrText.hpp"

#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace modules
{

void SdrDeviceRows::RenderSerial(const std::string& serialNumber)
{
	bevel::Form::TextRow("Serial", ShortSerialText(serialNumber).c_str(), kSettingsControlColumn);
}

void SdrDeviceRows::RenderPpm(double& ppm, double highest, bool isLocked)
{
	bevel::Form::Row("PPM", kSettingsControlColumn);
	const bevel::GreyedOut greyedOut(isLocked);
	_ppmField.Render(ppm, -highest, highest);
}

bool SdrDeviceRows::RenderFooter(std::string_view firmware, bool isLocked)
{
	bevel::Form::Rule(kSettingsRuleMargin);
	const std::string version = firmware.empty() ? std::string() : std::format("fw {}", firmware);
	const bool isReset = bevel::Form::ButtonRow(version.c_str(), _resetButton, isLocked);
	if (ImGui::IsItemHovered())
		bevel::Tooltip(std::format("All settings of this {} back to their defaults", _deviceName).c_str());
	return isReset;
}

} // namespace modules
