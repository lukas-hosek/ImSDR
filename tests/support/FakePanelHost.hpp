// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Paths.hpp"
#include "modules/panels/IPanelHost.hpp"

#include <vector>

namespace test
{

// Remembers what it was asked to draw
class FakeConstellationView final : public modules::IConstellationView
{
public:
	void AddBatch(std::span<const std::complex<int16_t>> symbols) override
	{
		batches.emplace_back(symbols.begin(), symbols.end());
	}
	void Clear() override { batches.clear(); }
	void Draw(ImVec2 min, float size, float reach, ImU32) override
	{
		drawnAt = min;
		drawnSize = size;
		drawnReach = reach;
	}

	std::vector<std::vector<std::complex<int16_t>>> batches;
	ImVec2 drawnAt;
	float drawnSize = 0;
	float drawnReach = 0;
};

// Remembers what a panel asked for
class FakePanelHost final : public modules::IPanelHost
{
public:
	void AskForFile(const modules::IModule& source) override { askedForFile = &source; }
	void AskForRecordingFolder(modules::IModule& module) override { askedForFolder = &module; }
	std::string DescribeFolder(const std::filesystem::path& folder) const override
	{
		return "folder " + base::ToUtf8(folder);
	}
	std::unique_ptr<modules::IConstellationView> CreateConstellationView() const override
	{
		std::unique_ptr<FakeConstellationView> view = std::make_unique<FakeConstellationView>();
		constellation = view.get();
		return view;
	}

	const modules::IModule* askedForFile = nullptr;
	const modules::IModule* askedForFolder = nullptr;
	mutable FakeConstellationView* constellation = nullptr; // the latest. It belongs to the panel.
};

} // namespace test
