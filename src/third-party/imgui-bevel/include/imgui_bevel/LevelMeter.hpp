// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>

namespace bevel
{

// A level from 0 to 1, full scale: a well that fills from the left, with a mark at the highest peak of the last
// moments. While that peak is at full scale, so that the signal was probably clipped, the meter takes Palette::warn.
// Takes the next item width (ImGui::SetNextItemWidth) and a form field's height, though the well itself is lower.
class LevelMeter
{
public:
	// headroom: which part of the meter, from its right end, is marked off as too high
	explicit LevelMeter(float headroom = 0.0f) : _headroom(headroom) {}

	// At the cursor. peak: the highest one since the last call, so that the meter shows even the shortest of them.
	void Render(float level, float peak);
	// Without a peak mark, for a level that is known exactly, such as how full a buffer is. isWarning gives it the
	// look of a clipped peak.
	void RenderWithoutPeak(float level, bool isWarning);

private:
	void HoldPeak(float peak);
	// Its well, and the rect inside it for the fill and the peak; false when it is clipped away
	[[nodiscard]] bool DrawWell(ImRect& inside) const;
	void DrawFill(ImDrawList* draw, const ImRect& inside, float level, bool isClipped) const;
	void DrawHeadroom(ImDrawList* draw, const ImRect& inside) const;

	float _headroom;
	float _heldPeak{0.0f};
	double _heldSince{0.0};
};

} // namespace bevel
