// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Paths.hpp"
#include "modules/ITunable.hpp"
#include "modules/panels/IPanelHost.hpp"

namespace test
{

// Remembers what a panel asked for
class FakePanelHost final : public modules::IPanelHost
{
public:
	void AskForFile(const modules::IModule& source) override { askedForFile = &source; }
	void AskForRecordingFolder(modules::IModule& module) override { askedForFolder = &module; }
	void MoveBand(modules::IModule& module, double centerHz) override
	{
		module.AsTunable()->SetCenter(centerHz, {});
	}
	std::string DescribeFolder(const std::filesystem::path& folder) const override
	{
		return "folder " + base::ToUtf8(folder);
	}

	const modules::IModule* askedForFile = nullptr;
	const modules::IModule* askedForFolder = nullptr;
};

} // namespace test
