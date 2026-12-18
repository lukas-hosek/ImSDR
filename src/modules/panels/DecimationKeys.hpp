// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <imgui_bevel/KeyGroup.hpp>

namespace modules
{

// The row of a panel in which the user chooses how far a source's sample rate is reduced: 1x, 2x, 4x, ...
class DecimationKeys final
{
public:
	explicit DecimationKeys(int highest);

	void Render(int& decimation, bool isLocked);

private:
	bevel::KeyGroup _keys;
};

} // namespace modules
