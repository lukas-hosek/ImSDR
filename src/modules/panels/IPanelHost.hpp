// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IModule.hpp"

namespace modules
{

// What a panel asks of the window that it is in, for what needs the operating system
class IPanelHost
{
public:
	virtual ~IPanelHost() = default;

	// Lets the user pick a file for this source, which plays files and is the active one. Picked, it is opened.
	virtual void AskForFile(const IModule& source) = 0;
};

} // namespace modules
