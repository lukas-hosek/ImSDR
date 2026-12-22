// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/StopSlider.hpp>
#include <string>

namespace modules
{

// The row of a panel with a value that the user or the receiver itself chooses: a slider, and an Auto key at its end
class AutomaticSlider final
{
public:
	explicit AutomaticSlider(const std::string& label);

	// The hint is that of the key. Without isAutomatic the key is missing, but the slider is as long as with it, so
	// that those of several such rows match.
	void Render(int& index, int stopCount, const std::string& text, bool* isAutomatic, const char* hint,
		bool isLocked = false);

private:
	const std::string _label;
	bevel::StopSlider _slider;
	bevel::KeyGroup _automaticKey;
};

} // namespace modules
