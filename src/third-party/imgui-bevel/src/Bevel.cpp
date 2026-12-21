// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace bevel
{

namespace
{

constexpr float kPi = std::numbers::pi_v<float>;

// Height of the wells and push buttons in a form, in px at 1x scale
constexpr float kFieldHeight = 22.0f;

// The popover's drop shadow (CSS: 0 14px 36px in Palette::popoverShadow), faked with stacked translucent layers since
// ImGui draws no blurred shadows
constexpr float kShadowOffsetY = 14.0f;
constexpr float kShadowBlur = 36.0f;
constexpr int kShadowLayers = 8;

// Between the bottom of the key that opens a popover and the popover's top, room for the notch
constexpr float kPopoverAnchorGap = 9.0f;
// The notch's height and half-width
constexpr float kNotchSize = 6.0f;
constexpr float kPadlockSize = 10.0f;

} // namespace

float Bevel::KeyRadius() { return GetStyle().cornerRadius * DpiScale(); }

float Bevel::FrameRadius() { return (GetStyle().cornerRadius + 1.0f) * DpiScale(); }

float Bevel::GrabRadius() { return std::max(1.0f, GetStyle().cornerRadius - 1.0f) * DpiScale(); }

float Bevel::EdgeWidth() { return std::max(1.0f, std::round(DpiScale())); }

float Bevel::FieldHeight() { return std::round(kFieldHeight * DpiScale()); }

float Bevel::RuleHeight() { return 2.0f * EdgeWidth(); }

float Bevel::PopoverAnchorGap() { return std::round(kPopoverAnchorGap * DpiScale()); }

KeyLook Bevel::LookOf(bool on, bool hovered, bool held, bool disabled)
{
	if (disabled)
		return on ? KeyLook::DisabledOn : KeyLook::Disabled;
	if (on)
		return hovered ? KeyLook::OnHovered : KeyLook::On;
	if (held)
		return KeyLook::Held;
	return hovered ? KeyLook::Hovered : KeyLook::Idle;
}

ImU32 Bevel::KeyFaceColor(KeyLook look)
{
	const Palette& colors = GetStyle().colors;
	switch (look)
	{
	case KeyLook::Hovered:
		return colors.keyFaceHover;
	case KeyLook::Held:
		return colors.keyFaceHeld;
	case KeyLook::On:
	case KeyLook::DisabledOn:
		return colors.keyFaceOn;
	case KeyLook::OnHovered:
		return colors.keyFaceOnHover;
	case KeyLook::Idle:
	case KeyLook::Disabled:
		break;
	}
	return colors.keyFace;
}

ImU32 Bevel::KeyTextColor(KeyLook look)
{
	const Palette& colors = GetStyle().colors;
	switch (look)
	{
	case KeyLook::Hovered:
		return colors.text;
	case KeyLook::On:
		return colors.accentText;
	case KeyLook::OnHovered:
		return colors.accentTextHover;
	case KeyLook::Disabled:
		return WithAlpha(colors.mutedText, 0.35f);
	case KeyLook::DisabledOn:
		return WithAlpha(colors.accentText, 0.35f);
	case KeyLook::Idle:
	case KeyLook::Held:
		break;
	}
	return colors.mutedText;
}

ImVec2 Bevel::ContentOffset(KeyLook look)
{
	bool sunk =
		look == KeyLook::Held || look == KeyLook::On || look == KeyLook::OnHovered || look == KeyLook::DisabledOn;
	float edge = EdgeWidth();
	return sunk ? ImVec2(edge, edge) : ImVec2(0.0f, 0.0f);
}

void Bevel::DrawKey(ImDrawList* draw, const ImRect& rect, KeyLook look, bool standalone)
{
	const Palette& colors = GetStyle().colors;
	ImRect key = Snapped(rect);
	float rounding = KeyRadius();
	float edge = EdgeWidth();
	ImU32 face = KeyFaceColor(look);

	switch (look)
	{
	case KeyLook::Idle:
	case KeyLook::Disabled:
		DrawBevelRect(draw, key, face, colors.keyHighlight, colors.keyShadow, rounding);
		break;
	case KeyLook::Hovered:
		DrawBevelRect(draw, key, face, colors.keyHighlightHover, colors.keyShadow, rounding);
		break;
	case KeyLook::Held:
		DrawBevelRect(draw, key, face, colors.outline, colors.wellHighlight, rounding);
		break;
	case KeyLook::On:
	case KeyLook::OnHovered:
	case KeyLook::DisabledOn:
		DrawBevelRect(draw, key, face, colors.wellShadow, colors.keyOnHighlight, rounding);
		// A second, softer line inside the dark edge, so a key latched on reads deeper than one held
		StrokeHalf(draw, Expanded(key, -edge), Half::TopLeft, colors.onInnerShadow, std::max(0.0f, rounding - edge));
		break;
	}

	if (standalone)
		StrokeOutline(draw, Expanded(key, edge), colors.outline, rounding + edge);
}

void Bevel::DrawWell(ImDrawList* draw, const ImRect& rect, WellKind kind)
{
	const Palette& colors = GetStyle().colors;
	float rounding = kind == WellKind::Trough ? FrameRadius() : KeyRadius();
	DrawBevelRect(draw, Snapped(rect), colors.wellFill, colors.wellShadow, colors.wellHighlight, rounding);
}

void Bevel::DrawGrab(ImDrawList* draw, const ImRect& rect)
{
	const Palette& colors = GetStyle().colors;
	DrawBevelRect(draw, Snapped(rect), colors.accent, colors.grabHighlight, colors.grabShadow, GrabRadius());
}

void Bevel::DrawRaised(ImDrawList* draw, const ImRect& rect)
{
	ImRect frame = Snapped(rect);
	// A popup window clips its draw list to its content; the frame's edges and the shadow lie outside that
	draw->PushClipRectFullScreen();
	DrawDropShadow(draw, frame, FrameRadius());
	DrawRaisedFace(draw, frame, FrameRadius());
	draw->PopClipRect();
}

void Bevel::DrawRaisedWindow(const ImGuiWindow& window)
{
	ImDrawList* draw = window.DrawList;
	int scrollbarIndexCount = draw->IdxBuffer.Size;
	DrawRaised(draw, window.Rect());
	if (scrollbarIndexCount == 0)
		return;

	// The frame has covered the scrollbar. Its triangles are repeated rather than drawn anew, as only ImGui knows
	// where it has put them.
	draw->PushClipRect(window.Rect().Min, window.Rect().Max);
	draw->PrimReserve(scrollbarIndexCount, 0);
	for (int index = 0; index < scrollbarIndexCount; ++index)
		draw->_IdxWritePtr[index] = draw->IdxBuffer[index];
	draw->_IdxWritePtr += scrollbarIndexCount;
	draw->PopClipRect();
}

void Bevel::DrawPanel(ImDrawList* draw, const ImRect& rect) { DrawRaisedFace(draw, Snapped(rect), FrameRadius()); }

void Bevel::DrawTag(ImDrawList* draw, const ImRect& rect) { DrawRaisedFace(draw, Snapped(rect), KeyRadius()); }

void Bevel::DrawRaisedFace(ImDrawList* draw, const ImRect& rect, float rounding)
{
	const Palette& colors = GetStyle().colors;
	float edge = EdgeWidth();
	float innerRounding = std::max(0.0f, rounding - edge);
	draw->AddRectFilled(rect.Min, rect.Max, colors.popoverBg, rounding);
	StrokeOutline(draw, rect, colors.outline, rounding);
	ImRect inner = Expanded(rect, -edge);
	StrokeHalf(draw, inner, Half::TopLeft, colors.popoverHighlight, innerRounding);
	StrokeHalf(draw, inner, Half::BottomRight, colors.popoverInnerShadow, innerRounding);
}

void Bevel::DrawNotch(ImDrawList* draw, float x, float y, NotchDirection direction)
{
	const Palette& colors = GetStyle().colors;
	float notch = std::round(kNotchSize * DpiScale());
	float edge = EdgeWidth();
	// Off the panel, and from the middle of the base to its end
	ImVec2 outward;
	ImVec2 along;
	if (direction == NotchDirection::Up || direction == NotchDirection::Down)
	{
		x = std::round(x);
		outward = ImVec2(0.0f, direction == NotchDirection::Up ? -1.0f : 1.0f);
		along = ImVec2(1.0f, 0.0f);
	}
	else
	{
		y = std::round(y);
		outward = ImVec2(direction == NotchDirection::Left ? -1.0f : 1.0f, 0.0f);
		along = ImVec2(0.0f, 1.0f);
	}
	ImVec2 middle(x, y);
	ImVec2 tip = middle + outward * notch;
	// The fill covers the frame's edges under the notch's base, so the notch reads as part of the panel
	ImVec2 base = middle - outward * (2.0f * edge);
	ImVec2 halfBase = along * (notch + 2.0f * edge);
	draw->PushClipRectFullScreen();
	draw->AddTriangleFilled(base - halfBase, tip, base + halfBase, colors.popoverBg);
	draw->AddLine(middle - along * notch, tip, colors.outline, edge);
	draw->AddLine(tip, middle + along * notch, colors.outline, edge);
	draw->PopClipRect();
}

float Bevel::NotchMargin() { return FrameRadius() + std::round(kNotchSize * DpiScale()) + 2.0f * EdgeWidth(); }

void Bevel::DrawListRow(ImDrawList* draw, const ImRect& rect, bool selected, bool hovered, bool held)
{
	const Palette& colors = GetStyle().colors;
	if (selected)
		draw->AddRectFilled(rect.Min, rect.Max, WithAlpha(colors.accent, kListSelectedAlpha));
	if (held && hovered)
		draw->AddRectFilled(rect.Min, rect.Max, WithAlpha(colors.accent, kListActiveAlpha));
	else if (hovered)
		draw->AddRectFilled(rect.Min, rect.Max, WithAlpha(colors.listHoverTint, kListHoveredAlpha));
}

float Bevel::PadlockSize() { return std::round(kPadlockSize * DpiScale()); }

void Bevel::DrawPadlock(ImDrawList* draw, ImVec2 centre, ImU32 color)
{
	// The design draws it in a square of 16
	float unit = PadlockSize() / 16.0f;
	ImVec2 bodyMin(std::round(centre.x - 5.5f * unit), std::round(centre.y - unit));
	ImVec2 bodyMax(std::round(centre.x + 5.5f * unit), std::round(centre.y + 6.5f * unit));
	draw->AddRectFilled(bodyMin, bodyMax, color);
	float middle = (bodyMin.x + bodyMax.x) * 0.5f;
	float radius = 3.2f * unit;
	draw->PathLineTo(ImVec2(middle - radius, bodyMin.y));
	draw->PathArcTo(ImVec2(middle, bodyMin.y - 2.2f * unit), radius, IM_PI, 2.0f * IM_PI);
	draw->PathLineTo(ImVec2(middle + radius, bodyMin.y));
	draw->PathStroke(color, ImDrawFlags_None, 1.8f * unit);
}

void Bevel::DrawEtchedFrame(ImDrawList* draw, const ImRect& rect)
{
	const Palette& colors = GetStyle().colors;
	ImRect frame = Snapped(rect);
	float rounding = FrameRadius();
	float edge = EdgeWidth();
	ImU32 light = colors.etchHighlight;

	StrokeOutline(draw, frame, colors.outline, rounding);
	StrokeHalf(draw, Expanded(frame, -edge), Half::TopLeft, light, std::max(0.0f, rounding - edge));
	// The light line outside the bottom/right edge: the frame's outline shifted one edge down and right
	ImRect shifted(frame.Min + ImVec2(edge, edge), frame.Max + ImVec2(edge, edge));
	StrokeHalf(draw, shifted, Half::BottomRight, light, rounding);
}

void Bevel::DrawEtchedRule(ImDrawList* draw, float left, float right, float y)
{
	const Palette& colors = GetStyle().colors;
	float edge = EdgeWidth();
	float top = std::round(y);
	draw->AddRectFilled(ImVec2(left, top), ImVec2(right, top + edge), colors.outline);
	draw->AddRectFilled(ImVec2(left, top + edge), ImVec2(right, top + 2.0f * edge), colors.wellHighlight);
}

void Bevel::DrawBevelRect(ImDrawList* draw, const ImRect& rect, ImU32 fill, ImU32 light, ImU32 dark, float rounding)
{
	draw->AddRectFilled(rect.Min, rect.Max, fill, rounding);
	StrokeHalf(draw, rect, Half::TopLeft, light, rounding);
	StrokeHalf(draw, rect, Half::BottomRight, dark, rounding);
}

void Bevel::StrokeHalf(ImDrawList* draw, const ImRect& rect, Half half, ImU32 color, float rounding)
{
	// The stroke's centre line runs half an edge inside rect, so the edge covers whole pixels
	float edge = EdgeWidth();
	float inset = edge * 0.5f;
	float left = rect.Min.x + inset;
	float top = rect.Min.y + inset;
	float right = rect.Max.x - inset;
	float bottom = rect.Max.y - inset;
	// No more than fits, as ImGui does for the fill: the arcs of a thin rect would cross each other
	float radius = std::clamp(rounding - inset, 0.0f, std::max(0.0f, std::min(right - left, bottom - top) * 0.5f));

	ImVec2 topLeft(left + radius, top + radius);
	ImVec2 topRight(right - radius, top + radius);
	ImVec2 bottomRight(right - radius, bottom - radius);
	ImVec2 bottomLeft(left + radius, bottom - radius);

	// Angles run clockwise from +x on screen (y points down). The halves meet half-way round the top-right and
	// bottom-left corners.
	if (half == Half::TopLeft)
	{
		draw->PathArcTo(bottomLeft, radius, 0.75f * kPi, kPi);
		draw->PathArcTo(topLeft, radius, kPi, 1.5f * kPi);
		draw->PathArcTo(topRight, radius, 1.5f * kPi, 1.75f * kPi);
	}
	else
	{
		draw->PathArcTo(topRight, radius, 1.75f * kPi, 2.0f * kPi);
		draw->PathArcTo(bottomRight, radius, 0.0f, 0.5f * kPi);
		draw->PathArcTo(bottomLeft, radius, 0.5f * kPi, 0.75f * kPi);
	}
	draw->PathStroke(color, ImDrawFlags_None, edge);
}

void Bevel::StrokeOutline(ImDrawList* draw, const ImRect& rect, ImU32 color, float rounding)
{
	float edge = EdgeWidth();
	float inset = edge * 0.5f;
	draw->PathRect(rect.Min + ImVec2(inset, inset), rect.Max - ImVec2(inset, inset), std::max(0.0f, rounding - inset));
	draw->PathStroke(color, ImDrawFlags_Closed, edge);
}

void Bevel::DrawDropShadow(ImDrawList* draw, const ImRect& rect, float rounding)
{
	float scale = DpiScale();
	float blur = kShadowBlur * scale;
	ImVec2 offset(0.0f, kShadowOffsetY * scale);
	ImU32 layerColor = WithAlpha(GetStyle().colors.popoverShadow, 1.0f / kShadowLayers);
	// Layers from half the blur inside the shadow's box to half the blur outside it: they pile up to the full alpha
	// in the middle and fade out over the blur, like a Gaussian edge
	for (int layer = 0; layer < kShadowLayers; ++layer)
	{
		float spread = blur * ((static_cast<float>(layer) + 0.5f) / kShadowLayers - 0.5f);
		ImRect box = Expanded(ImRect(rect.Min + offset, rect.Max + offset), spread);
		if (box.GetWidth() <= 0.0f || box.GetHeight() <= 0.0f)
			continue;
		draw->AddRectFilled(box.Min, box.Max, layerColor, std::max(0.0f, rounding + spread));
	}
}

ImRect Bevel::Snapped(const ImRect& rect)
{
	return ImRect(std::round(rect.Min.x), std::round(rect.Min.y), std::round(rect.Max.x), std::round(rect.Max.y));
}

ImRect Bevel::Expanded(const ImRect& rect, float amount)
{
	return ImRect(rect.Min - ImVec2(amount, amount), rect.Max + ImVec2(amount, amount));
}

} // namespace bevel
