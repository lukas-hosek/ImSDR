// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ModuleWindow.hpp"

#include "modules/panels/RecordingText.hpp"
#include "ui/RecordingLook.hpp"

#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Icons.hpp>
#include <string>

namespace ui
{

// At 1x scale
constexpr float kSettingsWidth = 330.0f;
constexpr float kFlyoutWidth = 310.0f;

ModuleWindow::ModuleWindow(modules::IModule& module, std::unique_ptr<modules::IModulePanel> panel, int number)
	: _module(module), _panel(std::move(panel)), _number(number), _isRemovable(number > 0), _window("window"),
	  _flyoutKeys("keys", {}), _flyout("flyout", kFlyoutWidth), _settings("settings", kSettingsWidth)
{
	FollowRecording();
}

std::vector<bevel::KeySpec> ModuleWindow::MakeKeys(bool hasRemoveKey) const
{
	std::vector<bevel::KeySpec> keys;
	if (_recording)
		keys.push_back(RecordKey(_recording->state));
	if (_panel->HasSettings())
		keys.push_back({.label = {}, .icon = bevel::icons::DrawCog});
	if (hasRemoveKey)
		keys.push_back({.label = {}, .icon = bevel::icons::DrawCross});
	return keys;
}

void ModuleWindow::FollowRecording()
{
	const modules::IRecordable* const recordable = _module.AsRecordable();
	_recording = recordable != nullptr ? std::optional(recordable->GetRecordingStatus()) : std::nullopt;
	// REC's icon tells its state, and the module may gain or lose it
	const std::optional<modules::RecordingStatus::State> state =
		_recording ? std::optional(_recording->state) : std::nullopt;
	if (_areKeysMade && state == _recordKeyState)
		return;
	_areKeysMade = true;
	_recordKeyState = state;
	int next = 0;
	_keys = {
		.record = _recording ? next++ : -1,
		.settings = _panel->HasSettings() ? next++ : -1,
		.remove = _isRemovable ? next : -1,
	};
	_window.SetHeaderKeys(MakeKeys(_isRemovable));
	_flyoutKeys.SetKeys(MakeKeys(false));
}

static uint32_t KeyBit(int index, bool isSet)
{
	return index >= 0 && isSet ? 1u << index : 0u;
}

uint32_t ModuleWindow::OnMask() const
{
	return KeyBit(_keys.record, _recording && IsRecordKeyOn(_recording->state)) |
		KeyBit(_keys.settings, _settings.IsOpen());
}

// REC stays amber after a failure, until the next press
uint32_t ModuleWindow::WarningMask() const
{
	return KeyBit(_keys.record, _recording && _recording->state == modules::RecordingStatus::State::Failed);
}

uint32_t ModuleWindow::DisabledMask() const
{
	const modules::IRecordable* const recordable = _module.AsRecordable();
	// A press can always be taken back
	return KeyBit(_keys.record,
		recordable != nullptr && !recordable->CanRecord() && !IsRecordKeyOn(_recording->state));
}

// Folded, the header tells what the panel would show, after the recording. Open, it tells only the recording: the
// window shows a muted summary only while it is folded.
std::string ModuleWindow::Summary(bevel::DockWindow::SummaryTone& tone) const
{
	using State = modules::RecordingStatus::State;
	using Tone = bevel::DockWindow::SummaryTone;
	tone = Tone::Muted;
	const std::string summary = _panel->Summary();
	if (!_recording)
		return summary;
	const std::string afterRecording = _isOpen ? std::string() : " · " + summary;
	std::string recorded = modules::RecordingTimeText(_recording->seconds);
	if (_panel->ShowsRecordedBytes())
		recorded += " · " + modules::ByteCountText(_recording->bytes);
	switch (_recording->state)
	{
	case State::Armed: tone = Tone::Accent; return "armed" + afterRecording;
	case State::Recording: tone = Tone::Accent; return recorded + afterRecording;
	case State::Failed: tone = Tone::Warning; return std::string(_recording->error.View());
	default: return summary;
	}
}

bevel::KeySpec ModuleWindow::RailKey() const
{
	// The rail doesn't draw the window, which would follow the recording
	const modules::IRecordable* const recordable = _module.AsRecordable();
	const bool isRecording =
		recordable != nullptr && recordable->GetRecordingStatus().state == modules::RecordingStatus::State::Recording;
	return {
		.label = {},
		.icon = _panel->RailIcon(),
		.badge = _number > 0 ? std::to_string(_number) : std::string(),
		.dot = isRecording ? kRecordingRed : 0,
	};
}

void ModuleWindow::HandleClick(int key)
{
	if (key < 0)
		return;
	if (key == _keys.record)
	{
		if (modules::IRecordable* const recordable = _module.AsRecordable())
			recordable->SetRecording(!IsRecordKeyOn(_recording->state));
	}
	if (key == _keys.settings)
		_settings.Open();
}

ModuleWindowClicks ModuleWindow::Render(const ImRect& popoverArea, bool isSelected)
{
	// Every window has the same controls
	ImGui::PushID(&_module);
	FollowRecording();
	bevel::DockWindow::SummaryTone tone;
	const std::string summary = Summary(tone);
	if (_window.Begin(_panel->Title().c_str(), summary.c_str(), _isOpen, OnMask(), isSelected, tone, WarningMask(),
			DisabledMask()))
		_panel->DrawBody();
	_window.End();
	const int clicked = _window.ClickedKey();
	const ModuleWindowClicks clicks = {
		.isHeaderClicked = _window.IsHeaderClicked(),
		.isRemoveClicked = clicked >= 0 && clicked == _keys.remove,
	};
	HandleClick(clicked);
	if (_keys.settings >= 0)
		RenderSettings(popoverArea, _window.KeyRect(static_cast<size_t>(_keys.settings)).GetCenter());
	ImGui::PopID();
	return clicks;
}

void ModuleWindow::OpenFlyout()
{
	ImGui::PushID(&_module);
	_flyout.Open();
	ImGui::PopID();
}

bool ModuleWindow::RenderFlyout(const ImRect& area, ImVec2 anchor)
{
	ImGui::PushID(&_module);
	FollowRecording();
	const bool isOpen = _flyout.Begin(area, bevel::PopoverEdge::Left, anchor, bevel::PopoverHint::Bottom);
	if (isOpen)
	{
		const int clicked = bevel::Form::Section(
			_panel->Title().c_str(), _flyoutKeys, OnMask(), WarningMask(), DisabledMask());
		_panel->DrawBody();
		HandleClick(clicked);
		if (_keys.settings >= 0)
		{
			// Beside the flyout, which stays open
			const float right = ImGui::GetCurrentWindow()->Rect().Max.x + bevel::Bevel::PopoverAnchorGap();
			const ImVec2 anchor = _flyoutKeys.KeyRect(static_cast<size_t>(_keys.settings)).GetCenter();
			RenderSettings(ImRect(right, area.Min.y, area.Max.x, area.Max.y), anchor);
		}
		_flyout.End();
	}
	ImGui::PopID();
	return isOpen;
}

void ModuleWindow::RenderSettings(const ImRect& area, ImVec2 anchor)
{
	if (_settings.Begin(area, bevel::PopoverEdge::Left, anchor, bevel::PopoverHint::Bottom))
	{
		_panel->DrawSettings();
		_settings.End();
	}
}

} // namespace ui
