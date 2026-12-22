// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/StopSlider.hpp"
#include "ScopedFont.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cmath>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kGrabWidth = 10.0f;
// Between the well's top and bottom edges and the grab
constexpr float kGrabInsetY = 2.0f;
// ImGui's SliderBehavior keeps the grab this far (unscaled px) from the well's sides. The grab is drawn on the same
// track, so a click lands on the stop under the mouse.
constexpr float kGrabInsetX = 2.0f;
constexpr float kTickWidth = 2.0f;
constexpr float kTickHeight = 4.0f;
constexpr float kTickBottomGap = 3.0f;

} // namespace

ImRect StopSlider::GrabRect(const ImRect& well, int index, int stopCount)
{
	float scale = DpiScale();
	float grabWidth = std::round(kGrabWidth * scale);
	float travel = well.GetWidth() - 2.0f * kGrabInsetX - grabWidth;
	float fraction = stopCount > 1 ? static_cast<float>(index) / static_cast<float>(stopCount - 1) : 0.0f;
	float left = std::round(well.Min.x + kGrabInsetX + travel * fraction);
	float insetY = std::round(kGrabInsetY * scale);
	return ImRect(left, well.Min.y + insetY, left + grabWidth, well.Max.y - insetY);
}

void StopSlider::DrawTicks(ImDrawList* draw, const ImRect& well, int stopCount) const
{
	if (!_ticks || stopCount < 2)
		return;
	float scale = DpiScale();
	float tickWidth = std::round(kTickWidth * scale);
	float bottom = well.Max.y - std::round(kTickBottomGap * scale);
	float top = bottom - std::round(kTickHeight * scale);
	for (int stop = 0; stop < stopCount; ++stop)
	{
		// Under the grab's centre at that stop
		float centre = GrabRect(well, stop, stopCount).GetCenter().x;
		float left = std::round(centre - tickWidth * 0.5f);
		draw->AddRectFilled(
			ImVec2(left, top), ImVec2(left + tickWidth, bottom), GetStyle().colors.sliderTick, tickWidth * 0.5f);
	}
}

bool StopSlider::Render(int& index, int stopCount, const std::string& text)
{
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems || stopCount < 1)
		return false;

	ImVec2 origin = ImGui::GetCursorScreenPos();
	ImRect well(origin, origin + ImVec2(ImGui::CalcItemWidth(), Bevel::FieldHeight()));
	ImGuiID id = ImGui::GetID(_id.c_str());
	ImGui::ItemSize(well);
	if (!ImGui::ItemAdd(well, id))
		return false;

	// As ImGui::SliderScalar does it: a click makes the slider the active item, which SliderBehavior then drags
	bool hovered = ImGui::ItemHoverable(well, id, ImGui::GetItemFlags());
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left, ImGuiInputFlags_None, id))
	{
		ImGui::SetKeyOwner(ImGuiKey_MouseLeft, id);
		ImGui::SetActiveID(id, window);
		ImGui::SetFocusID(id, window);
		ImGui::FocusWindow(window);
	}

	// A float position keeps ImGui's grab small and the drag smooth; it snaps to the nearest stop below
	float position = static_cast<float>(index);
	float minPosition = 0.0f;
	float maxPosition = static_cast<float>(std::max(1, stopCount - 1));
	ImRect ignoredGrab;
	ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, std::round(kGrabWidth * DpiScale()));
	ImGui::SliderBehavior(well, id, ImGuiDataType_Float, &position, &minPosition, &maxPosition, "%.3f",
		ImGuiSliderFlags_NoInput | ImGuiSliderFlags_AlwaysClamp, &ignoredGrab);
	ImGui::PopStyleVar();

	int snapped = std::clamp(static_cast<int>(std::lround(position)), 0, stopCount - 1);
	bool changed = snapped != index;
	index = snapped;
	if (changed)
		ImGui::MarkItemEdited(id);

	ImDrawList* draw = window->DrawList;
	Bevel::DrawWell(draw, well, WellKind::Field);
	DrawTicks(draw, well, stopCount);
	Bevel::DrawGrab(draw, GrabRect(well, index, stopCount));

	// The value over the grab, centred in the well
	detail::ScopedFont font(detail::TextRole::FieldValue);
	ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
	ImVec2 textPos = ImFloor(well.Min + (well.GetSize() - textSize) * 0.5f);
	draw->PushClipRect(well.Min, well.Max, true);
	draw->AddText(textPos, GetStyle().colors.text, text.c_str());
	draw->PopClipRect();
	// As ImGui's own sliders do, for ImGui's log
	if (ImGui::GetCurrentContext()->LogEnabled)
		ImGui::LogRenderedText(&textPos, text.c_str());
	return changed;
}

} // namespace bevel
