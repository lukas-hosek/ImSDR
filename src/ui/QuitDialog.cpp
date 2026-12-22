// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/QuitDialog.hpp"

#include "modules/panels/RecordingText.hpp"
#include "ui/Drawing.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Style.hpp>
#include <string>

namespace ui
{

using RecordingState = modules::RecordingStatus::State;

// At 1x scale, from the plate Quitting
constexpr float kQuitDialogWidth = 432.0f;
constexpr float kQuitLabelWidth = 82.0f;
constexpr float kQuitNameGap = 10.0f;
constexpr float kQuitMeterGap = 6.0f;
constexpr float kQuitMeterHeight = 10.0f;
constexpr float kQuitPartGap = 12.0f;

// Seconds. Most files are written by then, and the dialog would only flash up.
constexpr double kQuitPatience = 0.3;

static bool IsBeingWritten(const engine::FinishingRecording& recording)
{
	return recording.status.state == RecordingState::Recording || recording.status.state == RecordingState::Finishing;
}

static std::string DescribeProgress(const engine::FinishingRecording& recording)
{
	if (IsBeingWritten(recording))
		return modules::ByteCountText(recording.status.bytesWaiting) + " left";
	return recording.status.state == RecordingState::Failed ? std::string(recording.status.error.View()) : "done";
}

QuitDialog::QuitDialog() : _dialog("finishing recordings", kQuitDialogWidth) {}

bool QuitDialog::Render(const ImRect& area, std::span<const engine::FinishingRecording> recordings)
{
	if (!_closingSince)
		_closingSince = ImGui::GetTime();
	_mostWaiting.resize(recordings.size());
	for (size_t i = 0; i < recordings.size(); ++i)
		_mostWaiting[i] = std::max(_mostWaiting[i], recordings[i].status.bytesWaiting);

	if (!_dialog.IsOpen() && std::ranges::any_of(recordings, IsBeingWritten) &&
		ImGui::GetTime() - *_closingSince >= kQuitPatience)
		_dialog.Open();
	if (!_dialog.BeginDialog(area))
		return false;

	ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, Scaled(kQuitPartGap));
	bevel::Form::Section("FINISHING RECORDINGS");
	for (size_t i = 0; i < recordings.size(); ++i)
		RenderRecording(recordings[i], _mostWaiting[i]);
	bevel::Form::Rule();
	const char* const files = recordings.size() == 1 ? "the file is"
		: recordings.size() == 2 ? "both files are" : "all files are";
	const bool isQuitPressed = bevel::Form::CaptionRow(
		std::format("ImSDR closes when {} written. If you quit now, the last seconds may be missing.", files).c_str(),
		_quitKey);
	ImGui::PopStyleVar();
	_dialog.End();
	return isQuitPressed;
}

void QuitDialog::RenderRecording(const engine::FinishingRecording& recording, uint64_t mostWaiting)
{
	const bevel::Style& style = bevel::GetStyle();
	ImGui::PushFont(nullptr, style.fonts.smallSize);
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x;
	const ImRect line(origin, origin + ImVec2(width, ImGui::GetTextLineHeight()));
	TextAt(line.Min, style.colors.valueText, recording.label);

	const std::string progress = DescribeProgress(recording);
	const ImVec2 nameStart(line.Min.x + Scaled(kQuitLabelWidth), line.Min.y);
	const ImVec2 nameEnd(line.Max.x - TextWidth(progress) - Scaled(kQuitNameGap), line.Max.y);
	const std::string name(recording.status.fileName.View());
	ImGui::PushStyleColor(ImGuiCol_Text, style.colors.mutedText);
	ImGui::RenderTextEllipsis(
		ImGui::GetWindowDrawList(), nameStart, nameEnd, nameEnd.x, name.c_str(), nullptr, nullptr);
	ImGui::PopStyleColor();

	const bool hasFailed = recording.status.state == RecordingState::Failed;
	TextLeftOf(line.Max.x, line.Min.y, hasFailed ? style.colors.warn : style.colors.valueText, progress);

	// The meter is as tall as a form's field, with its well in the middle
	const float meterTop = line.Max.y + Scaled(kQuitMeterGap);
	const float meterHeight = Scaled(kQuitMeterHeight);
	ImGui::SetCursorScreenPos(
		ImVec2(origin.x, meterTop - std::round((bevel::Bevel::FieldHeight() - meterHeight) / 2)));
	ImGui::SetNextItemWidth(width);
	// How much of what was left when the app began to quit, and not of the whole file: that could be hours long
	const bool isDone = mostWaiting == 0 || !IsBeingWritten(recording);
	_meter.RenderWithoutPeak(
		isDone ? 1.0f : 1.0f - float(recording.status.bytesWaiting) / float(mostWaiting), hasFailed);
	ImGui::PopFont();

	EndPlacedItems(origin, ImVec2(width, meterTop + meterHeight - origin.y));
}

} // namespace ui
