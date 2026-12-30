// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/PlotDrawing.hpp"

#include <algorithm>
#include <cmath>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>
#include <imgui_internal.h>

namespace modules
{

// At 1x scale
constexpr float kTraceWidth = 1.25f;
constexpr float kDashLength = 4.0f;

ImU32 MixedColor(ImU32 from, ImU32 to, float amount)
{
	const ImVec4 mixed =
		ImLerp(ImGui::ColorConvertU32ToFloat4(from), ImGui::ColorConvertU32ToFloat4(to), amount);
	return ImGui::ColorConvertFloat4ToU32(mixed);
}

ImU32 PlotGridColor()
{
	// In a light theme the well's highlight is nearly white, so its lines have to come from the shadow
	const bevel::Palette& colors = bevel::GetStyle().colors;
	return bevel::GetStyle().isLight ? MixedColor(colors.wellFill, colors.wellShadow, 0.18f)
		: MixedColor(colors.wellFill, colors.wellHighlight, 0.5f);
}

ImU32 PlotTraceColor()
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	return bevel::GetStyle().isLight ? colors.accentText : colors.accentTextHover;
}

void DrawTrace(ImDrawList* draw, std::span<const ImVec2> points, float bottom)
{
	const ImU32 fill = bevel::WithAlpha(bevel::GetStyle().colors.accent, bevel::GetStyle().isLight ? 0.12f : 0.13f);
	// Not antialiased: the soft edges of two pieces would show as a line where they meet
	const ImDrawListFlags flags = draw->Flags;
	draw->Flags &= ~ImDrawListFlags_AntiAliasedFill;
	for (size_t index = 1; index < points.size(); ++index)
	{
		const ImVec2 from = points[index - 1];
		const ImVec2 to = points[index];
		draw->AddQuadFilled(from, to, ImVec2(to.x, bottom), ImVec2(from.x, bottom), fill);
	}
	draw->Flags = flags;
	draw->AddPolyline(points.data(), static_cast<int>(points.size()), PlotTraceColor(), ImDrawFlags_None,
		kTraceWidth * bevel::DpiScale());
}

void DrawDashedLine(ImDrawList* draw, ImVec2 start, float length, bool isVertical, ImU32 color)
{
	const float edge = bevel::Bevel::EdgeWidth();
	const float dash = std::round(kDashLength * bevel::DpiScale());
	for (float along = 0; along < length; along += 2 * dash)
	{
		const float dashEnd = std::min(along + dash, length);
		if (isVertical)
			draw->AddRectFilled(ImVec2(start.x, start.y + along), ImVec2(start.x + edge, start.y + dashEnd), color);
		else
			draw->AddRectFilled(ImVec2(start.x + along, start.y), ImVec2(start.x + dashEnd, start.y + edge), color);
	}
}

} // namespace modules
