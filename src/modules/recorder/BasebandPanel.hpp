// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "io/DiskSpace.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "modules/panels/RailIcons.hpp"
#include "modules/panels/RecordingRows.hpp"
#include "modules/recorder/BasebandRecorder.hpp"

#include <filesystem>
#include <imgui_bevel/ComboBox.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/LevelMeter.hpp>
#include <imgui_bevel/NumberField.hpp>
#include <optional>
#include <string>

namespace modules
{

class BasebandPanel final : public IModulePanel
{
public:
	BasebandPanel(BasebandRecorder& recorder, IPanelHost& host);

	std::string Title() const override { return "BASEBAND"; }
	std::string Summary() const override;
	bevel::IconPainter RailIcon() const override { return icons::DrawTape; }
	void DrawBody() override;
	bool ShowsRecording() const override { return true; }

private:
	bool IsLocked() const { return _recorder.NeedsSdrLock(); }
	// How long it has recorded, and how much, or why not
	void DrawRecording() const;
	void DrawSlice(BasebandSettings& settings);
	void DrawDisk();
	void DrawFormat(BasebandSettings& settings);
	// Of the disk with the folder, asked for every few seconds
	const std::optional<io::DiskSpace>& Disk();

	BasebandRecorder& _recorder;
	IPanelHost& _host;
	bevel::KeyGroup _captureKeys{"capture", {{"Full"}, {"Slice"}}};
	bevel::NumberField _centerField{"center"};
	bevel::KeyGroup _widthKeys{"width", {{"250k"}, {"500k"}, {"1M"}, {"2M"}, {"4M"}}}; // kSliceWidths
	bevel::LevelMeter _diskMeter{0};
	bevel::ComboBox _formatList{"format"};
	RecordingRows _recordingRows;

	std::optional<io::DiskSpace> _disk;
	std::filesystem::path _diskFolder;
	double _nextDiskCheck = 0; // ImGui::GetTime()
};

void RegisterBasebandRecorder(PanelRegistry& panels);

} // namespace modules
