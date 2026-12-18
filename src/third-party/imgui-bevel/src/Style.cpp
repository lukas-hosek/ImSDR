// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Style.hpp"
#include "EmSquare.hpp"
#include "ScopedFont.hpp"
#include <algorithm>

// PushFont(font, size) and style.FontScaleDpi, which the controls are built on, came with 1.92
#if IMGUI_VERSION_NUM < 19200
#error "imgui-bevel needs Dear ImGui 1.92 or newer"
#endif

namespace bevel
{

Style& GetStyle()
{
	static Style style;
	return style;
}

float DpiScale()
{
	float scale = ImGui::GetStyle().FontScaleDpi;
	return scale > 0.0f ? scale : 1.0f;
}

ImFont* AddEmbeddedFont(std::span<const unsigned char> ttf)
{
	ImFontConfig config;
	// The bytes are static and read-only; ImGui must neither free nor take ownership of them.
	config.FontDataOwnedByAtlas = false;
	// ImGui only reads the buffer, but its API takes a mutable pointer.
	config.FontData = const_cast<unsigned char*>(ttf.data());
	config.FontDataSize = static_cast<int>(ttf.size());
	config.SizePixels = GetStyle().fonts.bodySize;
	detail::UseEmSquare(config);
	return ImGui::GetIO().Fonts->AddFont(&config);
}

ImU32 WithAlpha(ImU32 color, float alphaScale)
{
	ImU32 alpha = (color >> IM_COL32_A_SHIFT) & 0xFF;
	ImU32 scaled = static_cast<ImU32>(static_cast<float>(alpha) * std::clamp(alphaScale, 0.0f, 1.0f) + 0.5f);
	return (color & ~IM_COL32_A_MASK) | (scaled << IM_COL32_A_SHIFT);
}

void ApplyImGuiColors(const Palette& palette, bool isLight)
{
	ImVec4* colors = ImGui::GetStyle().Colors;
	auto set = [colors](ImGuiCol slot, ImU32 color)
	{
		colors[slot] = ImGui::ColorConvertU32ToFloat4(color);
	};

	set(ImGuiCol_Text, palette.text);
	set(ImGuiCol_TextDisabled, palette.mutedText);
	set(ImGuiCol_WindowBg, palette.background);
	set(ImGuiCol_ChildBg, palette.background);
	set(ImGuiCol_PopupBg, palette.popoverBg);
	set(ImGuiCol_ModalWindowDimBg, WithAlpha(palette.background, 0.6f));
	// A light theme's etch highlight is near white, so its lines take the key shadow instead
	ImU32 line = isLight ? palette.keyShadow : palette.etchHighlight;
	set(ImGuiCol_Border, line);
	set(ImGuiCol_Separator, line);

	// Plain ImGui widgets: frames as wells, buttons as keys
	set(ImGuiCol_FrameBg, palette.wellFill);
	set(ImGuiCol_FrameBgHovered, palette.keyFaceHeld);
	set(ImGuiCol_FrameBgActive, palette.keyFaceOn);
	set(ImGuiCol_Button, palette.keyFace);
	set(ImGuiCol_ButtonHovered, palette.keyFaceHover);
	set(ImGuiCol_ButtonActive, palette.keyFaceHeld);
	set(ImGuiCol_CheckMark, palette.accentText);
	set(ImGuiCol_SliderGrab, palette.accent);
	set(ImGuiCol_SliderGrabActive, palette.accentTextHover);

	// Selectables, tree nodes and table rows: a tint of the accent, as in the combo box's list
	set(ImGuiCol_Header, WithAlpha(palette.accent, kListSelectedAlpha));
	set(ImGuiCol_HeaderHovered, WithAlpha(palette.listHoverTint, kListHoveredAlpha));
	set(ImGuiCol_HeaderActive, WithAlpha(palette.accent, kListActiveAlpha));
	set(ImGuiCol_TextSelectedBg, WithAlpha(palette.accent, 0.35f));

	set(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 0));
	// Likewise the highlights the grabs use on a dark theme are white on a light one
	ImU32 grab = isLight ? palette.keyShadow : palette.popoverHighlight;
	ImU32 grabHovered = isLight ? palette.wellShadow : palette.keyHighlight;
	set(ImGuiCol_ScrollbarGrab, grab);
	set(ImGuiCol_ScrollbarGrabHovered, grabHovered);
	set(ImGuiCol_ScrollbarGrabActive, grabHovered);
}

namespace detail
{

void PushTextFont(TextRole role)
{
	const Fonts& fonts = GetStyle().fonts;
	switch (role)
	{
	case TextRole::FormBody:
		ImGui::PushFont(fonts.regular, fonts.bodySize);
		return;
	case TextRole::FieldValue:
		ImGui::PushFont(fonts.regular, fonts.smallSize);
		return;
	case TextRole::Caption:
		ImGui::PushFont(fonts.regular, fonts.captionSize);
		return;
	case TextRole::SectionHeading:
		ImGui::PushFont(fonts.semiBold != nullptr ? fonts.semiBold : fonts.regular, fonts.captionSize);
		return;
	case TextRole::Note:
		ImGui::PushFont(fonts.italic != nullptr ? fonts.italic : fonts.regular, fonts.captionSize);
		return;
	}
}

} // namespace detail

} // namespace bevel
