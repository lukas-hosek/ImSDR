// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/ScrubBar.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kHeight = 30.0f;
// From the well's sides to the track, and from its top and bottom to the envelope
constexpr ImVec2 kTrackInset(4.0f, 2.0f);
constexpr float kGrabWidth = 10.0f;
// Between the well's top and bottom edges and the grab, as in a StopSlider
constexpr float kGrabInsetY = 2.0f;
constexpr ImVec2 kMarkerSize(2.0f, 7.0f);
// A marker stands a little over the well's top edge, so that it shows even where the envelope is high
constexpr float kMarkerRise = 1.0f;
constexpr float kTagFontSize = 10.0f;
// Between the outer edge and the text, so with the border
constexpr ImVec2 kTagPadding(7.0f, 4.0f);
// Between the tag and the well under it
constexpr float kTagGap = 6.0f;
// The envelope is only a backdrop: it must not drown the tint of the played part
constexpr float kEnvelopeAlphaDark = 0.22f;
constexpr float kEnvelopeAlphaLight = 0.18f;

float Scaled(float px) { return std::round(px * DpiScale()); }

} // namespace

float ScrubBar::Height() { return Scaled(kHeight); }

std::string ScrubBar::FormatTime(double seconds)
{
	// Rounded once, so that 59.96 s reads 01:00.0 and not 00:60.0
	long long tenths = std::llround(std::max(0.0, seconds) * 10.0);
	char text[32];
	std::snprintf(text, sizeof(text), "%02lld:%02lld.%lld", tenths / 600, tenths / 10 % 60, tenths % 10);
	return text;
}

float ScrubBar::XOf(const ImRect& track, double time, double length)
{
	double fraction = length > 0.0 ? std::clamp(time / length, 0.0, 1.0) : 0.0;
	return track.Min.x + static_cast<float>(fraction) * track.GetWidth();
}

bool ScrubBar::Render(double& position, double length, std::span<const float> envelope, std::span<const double> markers)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return false;

	ImVec2 origin = ImGui::GetCursorScreenPos();
	ImRect well(origin, origin + ImVec2(ImGui::CalcItemWidth(), Height()));
	ImGuiID id = ImGui::GetID(_id.c_str());
	ImGui::ItemSize(well);
	if (!ImGui::ItemAdd(well, id))
		return false;

	ImRect track(well.Min + ImVec2(Scaled(kTrackInset.x), Scaled(kTrackInset.y)),
		well.Max - ImVec2(Scaled(kTrackInset.x), Scaled(kTrackInset.y)));
	bool canMove = length > 0.0 && track.GetWidth() > 0.0f;
	bool hovered = false;
	bool held = false;
	if (canMove)
		ImGui::ButtonBehavior(well, id, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
	float mouseX = std::clamp(ImGui::GetIO().MousePos.x, track.Min.x, track.Max.x);
	double mouseTime =
		canMove ? static_cast<double>(mouseX - track.Min.x) / static_cast<double>(track.GetWidth()) * length : 0.0;
	bool changed = held && mouseTime != position;
	if (changed)
	{
		position = mouseTime;
		ImGui::MarkItemEdited(id);
	}

	ImDrawList* draw = window->DrawList;
	const Palette& colors = GetStyle().colors;
	Bevel::DrawWell(draw, well, WellKind::Field);
	DrawEnvelope(draw, track, envelope);
	if (!canMove)
		return false;

	float edge = Bevel::EdgeWidth();
	float x = std::round(XOf(track, position, length));
	draw->AddRectFilled(well.Min + ImVec2(edge, edge), ImVec2(x, well.Max.y - edge),
		WithAlpha(colors.accent, kListSelectedAlpha), std::max(0.0f, Bevel::KeyRadius() - edge),
		ImDrawFlags_RoundCornersLeft);

	ImVec2 markerSize(Scaled(kMarkerSize.x), Scaled(kMarkerSize.y));
	for (double marker : markers)
	{
		ImVec2 min(std::round(XOf(track, marker, length) - markerSize.x * 0.5f), well.Min.y - Scaled(kMarkerRise));
		draw->AddRectFilled(min, min + markerSize, colors.accentText);
	}

	if (hovered || held)
	{
		float lineWidth = Scaled(1.0f);
		float lineX = std::round(mouseX - lineWidth * 0.5f);
		draw->AddRectFilled(
			ImVec2(lineX, well.Min.y + edge), ImVec2(lineX + lineWidth, well.Max.y - edge), colors.text);
	}

	float grabWidth = Scaled(kGrabWidth);
	float grabLeft = std::clamp(std::round(x - grabWidth * 0.5f), well.Min.x + edge, well.Max.x - edge - grabWidth);
	float grabInset = Scaled(kGrabInsetY);
	Bevel::DrawGrab(draw, ImRect(grabLeft, well.Min.y + grabInset, grabLeft + grabWidth, well.Max.y - grabInset));

	if (hovered || held)
		DrawHoveredTime(draw, well, mouseX, mouseTime);
	return changed;
}

void ScrubBar::DrawEnvelope(ImDrawList* draw, const ImRect& track, std::span<const float> envelope)
{
	if (envelope.size() < 2)
		return;
	const Style& style = GetStyle();
	ImU32 color = WithAlpha(style.colors.accentTextHover, style.isLight ? kEnvelopeAlphaLight : kEnvelopeAlphaDark);
	// One column per pixel: the outline of an envelope isn't convex, which ImGui can't fill as one shape
	int columns = static_cast<int>(track.GetWidth());
	float lastPoint = static_cast<float>(envelope.size() - 1);
	for (int column = 0; column < columns; ++column)
	{
		// The highest level under the column, so that a short peak still shows where points outnumber pixels
		size_t first = static_cast<size_t>(std::floor(static_cast<float>(column) * lastPoint / columns));
		size_t last = static_cast<size_t>(std::ceil(static_cast<float>(column + 1) * lastPoint / columns));
		float level = 0.0f;
		for (size_t point = first; point <= std::min(last, envelope.size() - 1); ++point)
			level = std::max(level, envelope[point]);
		float top = std::round(track.Max.y - std::clamp(level, 0.0f, 1.0f) * track.GetHeight());
		float left = track.Min.x + static_cast<float>(column);
		draw->AddRectFilled(ImVec2(left, top), ImVec2(left + 1.0f, track.Max.y), color);
	}
}

void ScrubBar::DrawHoveredTime(ImDrawList* draw, const ImRect& well, float x, double time)
{
	ImGui::PushFont(GetStyle().fonts.regular, kTagFontSize);
	std::string text = FormatTime(time);
	ImVec2 padding(Scaled(kTagPadding.x), Scaled(kTagPadding.y));
	ImVec2 size = ImGui::CalcTextSize(text.c_str()) + padding * 2.0f;
	float left = std::clamp(std::round(x - size.x * 0.5f), well.Min.x, well.Max.x - size.x);
	ImVec2 min(left, well.Min.y - Scaled(kTagGap) - size.y);
	Bevel::DrawTag(draw, ImRect(min, min + size));
	draw->AddText(min + padding, GetStyle().colors.accentText, text.c_str());
	ImGui::PopFont();
}

} // namespace bevel
