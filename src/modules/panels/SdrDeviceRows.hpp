// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui_bevel/NumberField.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <string>
#include <string_view>

namespace modules
{

// The rows that the settings popover of every SDR has
class SdrDeviceRows final
{
public:
	// With the name that its tooltip has for the device, such as "HackRF"
	explicit SdrDeviceRows(std::string deviceName) : _deviceName(std::move(deviceName)) {}

	static void RenderSerial(const std::string& serialNumber);
	void RenderPpm(double& ppm, double highest, bool isLocked);
	// Below a rule: the firmware's version, empty while it isn't known, and the Reset button. Returns true when all
	// settings have to go back to their defaults.
	bool RenderFooter(std::string_view firmware, bool isLocked);

private:
	const std::string _deviceName;
	bevel::NumberField _ppmField{"ppm"};
	bevel::PushButton _resetButton{"Reset"};
};

} // namespace modules
