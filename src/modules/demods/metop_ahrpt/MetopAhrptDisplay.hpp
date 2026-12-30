// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IRecordable.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptProcessor.hpp"
#include "modules/panels/IConstellationView.hpp"

#include <imgui.h>
#include <imgui_bevel/LevelMeter.hpp>
#include <imgui_internal.h>
#include <memory>
#include <string>
#include <vector>

namespace modules
{

// What the decoder's window shows: how good the signal is, now and in the last minutes, and what goes into the file
class MetopAhrptDisplay final
{
public:
	explicit MetopAhrptDisplay(std::unique_ptr<IConstellationView> constellation);

	// At the cursor, as wide as the window
	void Render(const MetopAhrptStatus& status, RecordingStatus::State recording);

	// "16.5"
	static std::string SnrText(float snr);

private:
	void RenderSnr(const MetopAhrptReadings& readings);
	void RenderHistory(const MetopAhrptReadings& readings);
	void DrawHistory(ImDrawList* draw, const ImRect& area, const MetopAhrptReadings& readings);
	void RenderConstellation(const MetopAhrptStatus& status);
	void RenderErrors(const MetopAhrptReadings& readings);
	void RenderErrorRow(const char* label, bevel::LevelMeter& meter, float level, const std::string& text,
		const MetopAhrptReadings& readings) const;

	bevel::LevelMeter _snrMeter;
	bevel::LevelMeter _bitErrorMeter;
	bevel::LevelMeter _byteErrorMeter;
	std::vector<ImVec2> _line; // kept for its memory
	const std::unique_ptr<IConstellationView> _constellation;
	uint32_t _shownBatches = 0; // of the run's symbols, as many as the constellation has got or missed
};

} // namespace modules
