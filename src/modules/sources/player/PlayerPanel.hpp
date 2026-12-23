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

namespace modules
{

// The player's window, and a popover with what the file holds, which the user can edit
class PlayerPanel final : public IModulePanel
{
public:
	PlayerPanel(PlayerSource& source, IPanelHost& host);

	std::string Title() const override { return "BASEBAND PLAYER"; }
	std::string Warning() const override;
	std::string Summary() const override;
	bevel::IconPainter RailIcon() const override { return icons::DrawAntenna; }
	void DrawBody() override;
	bool HasSettings() const override { return true; }
	void DrawSettings() override;

private:
	bool IsLocked() const { return !_source.LockHolder().empty(); }
	bool CanEditValues() const { return _source.Metadata() != nullptr && !IsLocked(); }
	void DrawFile() const;
	const char* BalancerObstacle() const; // null if there is none
	void DrawFormat(dsp::SampleFormat& format);
	const char* OriginText() const; // where the values of the file are from

	PlayerSource& _source;
	IPanelHost& _host;
	CorrectionKeys _correctionKeys;
	DecimationKeys _decimationKeys{PlayerSource::kMaxDecimation};
	bevel::Checkbox _loopBox{"loop"};
	bevel::ComboBox _formatList{"samples"};
	bevel::NumberField _rateField{"rate"};
	bevel::NumberField _centerField{"centre"};
	bevel::PushButton _openButton{"Open…"};
};

void RegisterPlayer(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
