// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/panels/CorrectionKeys.hpp"
#include "modules/panels/DecimationKeys.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "modules/panels/RailIcons.hpp"
#include "modules/sources/player/PlayerSource.hpp"

#include <imgui_bevel/Checkbox.hpp>
#include <imgui_bevel/ComboBox.hpp>
#include <imgui_bevel/NumberField.hpp>
#include <imgui_bevel/PushButton.hpp>
#include <vector>

namespace modules
{

// The player's window, and a popover with what the file holds, which the user can correct
class PlayerPanel final : public IModulePanel
{
public:
	PlayerPanel(PlayerSource& source, IPanelHost& host);

	std::string Title() const override { return "BASEBAND PLAYER"; }
	std::string Summary() const override;
	bevel::IconPainter RailIcon() const override { return icons::DrawAntenna; }
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	bool IsLocked() const { return !_source.LockHolder().empty(); }
	bool CanCorrectFile() const { return _source.PlayedMetadata() != nullptr && !IsLocked(); }
	void DrawFile() const;
	const char* BalancerObstacle() const; // null if there is none
	void DrawFormat(FileOverrides& overrides);

	PlayerSource& _source;
	IPanelHost& _host;
	CorrectionKeys _correctionKeys;
	DecimationKeys _decimationKeys{PlayerSource::kMaxDecimation};
	bevel::Checkbox _loopBox{"loop"};
	bevel::ComboBox _formatList{"samples"};
	std::vector<bevel::ComboOption> _formatOptions; // the first one is the file's own
	bevel::NumberField _rateField{"rate"};
	bevel::NumberField _centerField{"centre"};
	bevel::PushButton _openButton{"Open…"};
};

void RegisterPlayer(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
