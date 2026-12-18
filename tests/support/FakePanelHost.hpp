// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/panels/IPanelHost.hpp"

namespace test
{

// Remembers what a panel asked for
class FakePanelHost final : public modules::IPanelHost
{
public:
	void AskForFile(const modules::IModule& source) override { askedForFile = &source; }

	const modules::IModule* askedForFile = nullptr;
};

} // namespace test
