// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/TransportBar.hpp"

#include "ui/Drawing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

// At 1x scale, from the plate HybridPlayer
constexpr ImVec2 kTransportPadding(10, 8);
constexpr float kTransportGap = 10;

// The top of something this high in the middle of a row
static float MiddleTop(float rowTop, float rowHeight, float height)
{
	return std::round(rowTop + (rowHeight - height) / 2);
}

TransportBar::TransportBar(engine::Receiver& receiver, engine::BookmarkStore& bookmarks)
	: _receiver(receiver),
	  _playKeys("transport",
		  {{"start", bevel::icons::DrawToStart}, {"play", bevel::icons::DrawPlay}, {"stop", bevel::icons::DrawStop}}),
	  _bookmarks(receiver, bookmarks), _ejectKey("eject", {{"eject", bevel::icons::DrawEject}})
{
}

float TransportBar::Height()
{
	ImGui::PushFont(nullptr, kToolbarFontSize);
	const float keyHeight = bevel::KeyGroup::Height();
	ImGui::PopFont();
	return std::max(keyHeight, bevel::ScrubBar::Height()) + 2 * Scaled(kTransportPadding.y);
}

void TransportBar::Render(float width, const std::optional<engine::SourceId>& sdr, const ImRect& popoverArea)
{
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const ImRect bar(origin, origin + ImVec2(width, Height()));
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	bevel::Bevel::DrawEtchedFrame(draw, bar);
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImVec2 padding(Scaled(kTransportPadding.x), Scaled(kTransportPadding.y));
	const float gap = Scaled(kTransportGap);
	const float rowTop = bar.Min.y + padding.y;
	const float rowHeight = bar.GetHeight() - 2 * padding.y;
	modules::ITransport* const transport = _receiver.Source().Transport();
	double position = transport != nullptr ? transport->Position() : 0;
	const double length = transport != nullptr ? transport->Duration() : 0;

	ImGui::PushFont(nullptr, kToolbarFontSize);
	float left = bar.Min.x + padding.x;
	ImGui::SetCursorScreenPos(ImVec2(left, MiddleTop(rowTop, rowHeight, bevel::KeyGroup::Height())));
	RenderPlayKeys(transport);
	left += _playKeys.Width() + gap;

	// The position takes as much room as the length, so that the time line doesn't move with its digits
	const std::string lengthText = bevel::ScrubBar::FormatTime(length);
	const float timeWidth = TextWidth(lengthText);
	const float textTop = MiddleTop(rowTop, rowHeight, ImGui::GetFontSize());
	draw->AddText(ImVec2(left, textTop), colors.text, bevel::ScrubBar::FormatTime(position).c_str());
	left += timeWidth + gap;

	const bevel::Fonts& fonts = bevel::GetStyle().fonts;
	ImGui::PushFont(fonts.regular, fonts.smallSize);
	const float ejectLeft = bar.Max.x - padding.x - _ejectKey.Width();
	const float bookmarksLeft = ejectLeft - gap - _bookmarks.KeysWidth();
	const float smallKeyTop = MiddleTop(rowTop, rowHeight, bevel::KeyGroup::Height());
	ImGui::PopFont();
	const float lengthLeft = bookmarksLeft - gap - timeWidth;
	ImGui::SetCursorScreenPos(ImVec2(left, MiddleTop(rowTop, rowHeight, bevel::ScrubBar::Height())));
	ImGui::SetNextItemWidth(std::max(0.0f, lengthLeft - gap - left));
	const std::span<const float> envelope = transport != nullptr ? transport->Envelope() : std::span<const float>();
	if (_scrubBar.Render(position, length, envelope, _bookmarks.Times()) && transport != nullptr)
		transport->Seek(position);
	draw->AddText(ImVec2(lengthLeft, textTop), colors.mutedText, lengthText.c_str());
	ImGui::PopFont();

	ImGui::PushFont(fonts.regular, fonts.smallSize);
	ImGui::SetCursorScreenPos(ImVec2(bookmarksLeft, smallKeyTop));
	_bookmarks.Render(popoverArea);
	ImGui::SetCursorScreenPos(ImVec2(ejectLeft, smallKeyTop));
	RenderEjectKey(sdr);
	ImGui::PopFont();
}

void TransportBar::RenderPlayKeys(modules::ITransport* transport)
{
	const bool isRunning = _receiver.IsRunning();
	const uint32_t onMask = isRunning ? 1u << kPlayKey : 0u;
	const uint32_t disabledMask = transport == nullptr ? (1u << kToStartKey) | (1u << kPlayKey) | (1u << kStopKey) : 0u;
	switch (_playKeys.Render(onMask, disabledMask))
	{
	case kToStartKey:
		transport->Seek(0);
		break;
	case kPlayKey:
		// It plays already. Only the top bar's key stops it too.
		if (!isRunning)
			_receiver.Start();
		break;
	case kStopKey:
		_receiver.Stop();
		break;
	default:
		break;
	}
	static constexpr std::array<const char*, 3> kTooltips = {"To the start", "Play", "Stop"};
	if (const int hovered = _playKeys.HoveredKey(); hovered >= 0)
		bevel::Tooltip(kTooltips[static_cast<size_t>(hovered)]);
}

void TransportBar::RenderEjectKey(const std::optional<engine::SourceId>& sdr)
{
	if (_ejectKey.Render(0, sdr ? 0u : 1u) == 0 && sdr)
		_receiver.SelectSource(*sdr);
	if (_ejectKey.HoveredKey() == 0)
		bevel::Tooltip("Close the file, back to the SDR");
}

} // namespace ui
