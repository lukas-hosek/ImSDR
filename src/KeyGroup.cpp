// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/KeyGroup.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <cmath>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
// Between the trough's edge and its keys, and between neighbouring keys
constexpr float kTroughPadding = 2.0f;
constexpr float kKeyGap = 2.0f;
// Either side of a key's label
constexpr float kLabelPadding = 11.0f;
// Above and below the font in the trough, so a 15 px font gives a 27 px trough
constexpr float kTroughVerticalPadding = 6.0f;

float Scaled(float px) { return std::round(px * DpiScale()); }

bool IsBitSet(uint32_t mask, size_t bit) { return bit < 32 && (mask & (1u << bit)) != 0; }

} // namespace

KeyGroup::KeyGroup(std::string id, std::vector<KeySpec> keys)
	: _id(std::move(id)), _keys(std::move(keys)), _keyRects(_keys.size())
{
}

float KeyGroup::Height() { return std::round(ImGui::GetFontSize() + 2.0f * kTroughVerticalPadding * DpiScale()); }

float KeyGroup::TroughHeight() const { return _height > 0.0f ? std::round(_height) : Height(); }

float KeyGroup::KeyWidth(const KeySpec& key) const
{
	// Icon keys are square
	if (key.icon != nullptr)
		return TroughHeight() - 2.0f * Scaled(kTroughPadding);
	return std::round(ImGui::CalcTextSize(key.label.c_str()).x + 2.0f * kLabelPadding * DpiScale());
}

float KeyGroup::Width() const
{
	if (_keys.empty())
		return 0.0f;
	float width = 2.0f * Scaled(kTroughPadding) + Scaled(kKeyGap) * static_cast<float>(_keys.size() - 1);
	for (const KeySpec& key : _keys)
		width += KeyWidth(key);
	return width;
}

ImRect KeyGroup::KeyRect(size_t index) const { return index < _keyRects.size() ? _keyRects[index] : ImRect(); }

int KeyGroup::Render(uint32_t onMask, uint32_t disabledMask)
{
	_hoveredKey = -1;
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems || _keys.empty())
		return -1;

	float padding = Scaled(kTroughPadding);
	ImVec2 origin = ImGui::GetCursorScreenPos();
	ImRect trough(origin, origin + ImVec2(Width(), TroughHeight()));
	// One layout item for the whole trough; the keys are interactive items inside it
	ImGui::ItemSize(trough);
	ImDrawList* draw = window->DrawList;
	Bevel::DrawWell(draw, trough, WellKind::Trough);

	ImGui::PushID(_id.c_str());
	int clicked = -1;
	float x = trough.Min.x + padding;
	for (size_t index = 0; index < _keys.size(); ++index)
	{
		const KeySpec& key = _keys[index];
		ImRect rect(x, trough.Min.y + padding, x + KeyWidth(key), trough.Max.y - padding);
		_keyRects[index] = rect;
		x = rect.Max.x + Scaled(kKeyGap);

		ImGuiID id = ImGui::GetID(static_cast<int>(index));
		if (!ImGui::ItemAdd(rect, id))
			continue;

		bool disabled = IsBitSet(disabledMask, index);
		bool hovered = false;
		bool held = false;
		if (!disabled && ImGui::ButtonBehavior(rect, id, &hovered, &held))
			clicked = static_cast<int>(index);
		if (hovered)
			_hoveredKey = static_cast<int>(index);

		// ImGui keeps a key held while the mouse is dragged off it; it only looks pressed while the mouse is over it,
		// as a release there won't click it
		KeyLook look = Bevel::LookOf(IsBitSet(onMask, index), hovered, held && hovered, disabled);
		Bevel::DrawKey(draw, rect, look, false);
		DrawKeyContent(draw, key, rect, Bevel::ContentOffset(look), Bevel::KeyTextColor(look));
	}
	ImGui::PopID();
	return clicked;
}

void KeyGroup::DrawKeyContent(
	ImDrawList* draw, const KeySpec& key, const ImRect& rect, ImVec2 offset, ImU32 color) const
{
	if (key.icon != nullptr)
	{
		key.icon(draw, ImRect(rect.Min + offset, rect.Max + offset), color);
		return;
	}
	ImVec2 textSize = ImGui::CalcTextSize(key.label.c_str());
	ImVec2 textPos = ImFloor(rect.Min + (rect.GetSize() - textSize) * 0.5f + offset);
	draw->AddText(textPos, color, key.label.c_str());
}

} // namespace bevel
