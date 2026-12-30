// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptDisplay.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptModule.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "modules/panels/RailIcons.hpp"
#include "modules/panels/RecordingRows.hpp"
#include "modules/panels/SnapRow.hpp"

#include <imgui_bevel/TextField.hpp>
#include <string>

namespace modules
{

class MetopAhrptPanel final : public IModulePanel
{
public:
	MetopAhrptPanel(MetopAhrptModule& module, IPanelHost& host);

	std::string Title() const override { return _module.Title(); }
	std::string Warning() const override;
	std::string Summary() const override;
	std::string DescribeRecording(const RecordingStatus& recording) const override;
	bevel::IconPainter RailIcon() const override { return icons::DrawSatellite; }
	bool HasNumber() const override { return _module.Number() > 1; }
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	MetopAhrptModule& _module;
	IPanelHost& _host;
	MetopAhrptDisplay _display;
	RecordingRows _recordingRows;
	bevel::TextField _labelField{"label"};
	SnapRow _snapRow;
};

void RegisterMetopAhrpt(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
