// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IModule.hpp"
#include "modules/panels/IConstellationView.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace modules
{

// What a panel asks of the window that it is in, for what needs the operating system, the GPU or the rest of the
// receiver
class IPanelHost
{
public:
	virtual ~IPanelHost() = default;

	// Lets the user pick a file for this source, which plays files and is the active one. Picked, it is opened.
	virtual void AskForFile(const IModule& source) = 0;
	// Lets the user pick the folder for the recordings of this module, which is recordable. Picked, it is set.
	virtual void AskForRecordingFolder(IModule& module) = 0;
	// For the screen, with "~" for the home folder: "~/ImSDR/Recordings"
	virtual std::string DescribeFolder(const std::filesystem::path& folder) const = 0;
	// Of what the user has typed: the reverse. Empty for an empty text, and in the home folder unless it says another.
	virtual std::filesystem::path ParseFolder(std::string_view text) const = 0;
	virtual std::unique_ptr<IConstellationView> CreateConstellationView() const = 0;
};

} // namespace modules
