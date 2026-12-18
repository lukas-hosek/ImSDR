// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ModuleRegistry.hpp"
#include "modules/panels/DecimationKeys.hpp"
#include "modules/panels/PanelRegistry.hpp"
#include "modules/panels/RailIcons.hpp"
#include "modules/sources/player/PlayerSource.hpp"

#include <imgui_bevel/Checkbox.hpp>

namespace modules
{

class PlayerPanel final : public IModulePanel
{
public:
	explicit PlayerPanel(PlayerSource& source) : _source(source) {}

	std::string Title() const override { return "BASEBAND PLAYER"; }
	std::string Summary() const override;
	bevel::IconPainter RailIcon() const override { return icons::DrawAntenna; }
	void DrawBody() override;

private:
	void DrawFile() const;

	PlayerSource& _source;
	DecimationKeys _decimationKeys{PlayerSource::kMaxDecimation};
	bevel::Checkbox _loopBox{"loop"};
};

void RegisterPlayer(ModuleRegistry& modules, PanelRegistry& panels);

} // namespace modules
