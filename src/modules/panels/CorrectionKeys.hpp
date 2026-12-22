// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IqCorrections.hpp"

#include <imgui_bevel/KeyGroup.hpp>

namespace modules
{

// The row of a source's panel in which the user chooses what is corrected in its samples
class CorrectionKeys final
{
public:
	// Without the IQ balancer for a device that makes no mirror images
	explicit CorrectionKeys(bool hasIqBalancer = true);

	// With a reason why the samples can't be balanced, that key is greyed out and tells it
	void Render(IqCorrections& corrections, const char* balancerObstacle = nullptr);

private:
	bevel::KeyGroup _keys;
};

} // namespace modules
