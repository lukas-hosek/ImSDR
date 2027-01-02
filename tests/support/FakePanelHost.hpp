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
	explicit FakeConstellationView(int& destroyedTooEarly) : _destroyedTooEarly(destroyedTooEarly) {}
	~FakeConstellationView() override
	{
		// The GPU draws the frame only after its end
		if (ImGui::GetCurrentContext() != nullptr && ImGui::GetFrameCount() == _drawnFrame)
			++_destroyedTooEarly;
	}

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
		_drawnFrame = ImGui::GetFrameCount();
	}

	std::vector<std::vector<std::complex<int16_t>>> batches;
	ImVec2 drawnAt;
	float drawnSize = 0;
	float drawnReach = 0;

private:
	int& _destroyedTooEarly;
	int _drawnFrame = -1;
};

// Remembers what a panel asked for
class FakePanelHost final : public modules::IPanelHost
{
public:
	void AskForFile(const modules::IModule& source) override { askedForFile = &source; }
	void AskForRecordingFolder(modules::IModule& module) override { askedForFolder = &module; }
	std::string DescribeFolder(const std::filesystem::path& folder) const override
	{
		return "at " + base::ToUtf8(folder);
	}
	std::filesystem::path ParseFolder(std::string_view text) const override
	{
		return base::PathFromUtf8(text.starts_with("at ") ? text.substr(3) : text);
	}
	std::unique_ptr<modules::IConstellationView> CreateConstellationView() const override
	{
		std::unique_ptr<FakeConstellationView> view =
			std::make_unique<FakeConstellationView>(constellationsDestroyedTooEarly);
		constellation = view.get();
		return view;
	}

	const modules::IModule* askedForFile = nullptr;
	const modules::IModule* askedForFolder = nullptr;
	mutable FakeConstellationView* constellation = nullptr; // the latest. It belongs to the panel.
	mutable int constellationsDestroyedTooEarly = 0; // in the frame that still shows them
};

} // namespace test
