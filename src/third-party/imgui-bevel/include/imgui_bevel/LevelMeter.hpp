// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>
#include <imgui_internal.h>
#include <optional>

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

	// Of the well, in px at 1x scale, for a meter that has to stand out
	void SetHeight(float height) { _height = height; }
	// A line across the meter at this level, such as the least that is enough
	void SetMark(float level) { _mark = level; }

	// At the cursor. peak: the highest one since the last call, so that the meter shows even the shortest of them.
	void Render(float level, float peak);
	// Without a peak mark, for a level that is known exactly, such as how full a buffer is. isWarning gives it the
	// look of a clipped peak.
	void RenderWithoutPeak(float level, bool isWarning);
	// The same with all of the fill in Palette::warn, for a level that is too low
	void RenderTooLow(float level);

private:
	void HoldPeak(float peak);
	// Its well, and the rect inside it for the fill and the peak; false when it is clipped away
	[[nodiscard]] bool DrawWell(ImRect& inside) const;
	void DrawFill(ImDrawList* draw, const ImRect& inside, float level, bool isClipped) const;
	void DrawHeadroom(ImDrawList* draw, const ImRect& inside) const;
	void DrawMark(ImDrawList* draw, const ImRect& inside) const;

	float _headroom;
	float _height{10.0f};
	std::optional<float> _mark;
	float _heldPeak{0.0f};
	double _heldSince{0.0};
};

} // namespace bevel
