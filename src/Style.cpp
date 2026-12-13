// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/Style.hpp"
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
	void* data = const_cast<unsigned char*>(ttf.data());
	return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(
		data, static_cast<int>(ttf.size()), GetStyle().fonts.bodySize, &config);
}

ImU32 WithAlpha(ImU32 color, float alphaScale)
{
	ImU32 alpha = (color >> IM_COL32_A_SHIFT) & 0xFF;
	ImU32 scaled = static_cast<ImU32>(static_cast<float>(alpha) * std::clamp(alphaScale, 0.0f, 1.0f) + 0.5f);
	return (color & ~IM_COL32_A_MASK) | (scaled << IM_COL32_A_SHIFT);
}

void ApplyImGuiColors(const Palette& palette)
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
	set(ImGuiCol_Border, palette.etchHighlight);
	set(ImGuiCol_Separator, palette.etchHighlight);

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
	set(ImGuiCol_Header, WithAlpha(palette.accent, 0.14f));
	set(ImGuiCol_HeaderHovered, IM_COL32(255, 255, 255, 10));
	set(ImGuiCol_HeaderActive, WithAlpha(palette.accent, 0.22f));
	set(ImGuiCol_TextSelectedBg, WithAlpha(palette.accent, 0.35f));

	set(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 0));
	set(ImGuiCol_ScrollbarGrab, palette.popoverHighlight);
	set(ImGuiCol_ScrollbarGrabHovered, palette.keyHighlight);
	set(ImGuiCol_ScrollbarGrabActive, palette.keyHighlight);
}

namespace detail
{

void PushTextFont(TextRole role)
{
	const Fonts& fonts = GetStyle().fonts;
	switch (role)
	{
	case TextRole::PopoverBody:
		ImGui::PushFont(fonts.regular, fonts.bodySize);
		return;
	case TextRole::FieldValue:
		ImGui::PushFont(fonts.regular, fonts.smallSize);
		return;
	case TextRole::SectionHeading:
		ImGui::PushFont(fonts.semiBold != nullptr ? fonts.semiBold : fonts.regular, fonts.captionSize);
		return;
	}
}

} // namespace detail

} // namespace bevel
