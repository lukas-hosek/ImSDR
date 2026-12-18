// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IModule.hpp"

namespace modules
{

// What a panel asks of the window that it is in, for what needs the operating system or the rest of the receiver
class IPanelHost
{
public:
	virtual ~IPanelHost() = default;

	// Lets the user pick a file for this source, which plays files and is the active one. Picked, it is opened.
	virtual void AskForFile(const IModule& source) = 0;
	// Lets the user pick the folder for the recordings of this module, which is recordable. Picked, it is set.
	virtual void AskForRecordingFolder(IModule& module) = 0;
	// Puts this module, which is tunable, on another frequency. Its band stops at the edge of the span.
	virtual void MoveBand(IModule& module, double centerHz) = 0;
	// For the screen, with "~" for the home folder: "~/ImSDR/Recordings"
	virtual std::string DescribeFolder(const std::filesystem::path& folder) const = 0;
};

} // namespace modules
