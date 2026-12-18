// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/RecordingLook.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <imgui_bevel/Icons.hpp>

namespace ui
{

std::string RecordingTimeText(double seconds)
{
	const int64_t whole = static_cast<int64_t>(std::floor(std::max(seconds, 0.0)));
	if (whole < 3600)
		return std::format("{:02}:{:02}", whole / 60, whole % 60);
	return std::format("{}:{:02}:{:02}", whole / 3600, whole / 60 % 60, whole % 60);
}

static void DrawArmedRecordIcon(ImDrawList* draw, const ImRect& key, ImU32)
{
	bevel::icons::DrawRecordRing(draw, key, kRecordingRed);
}

static void DrawRecordingIcon(ImDrawList* draw, const ImRect& key, ImU32)
{
	bevel::icons::DrawRecord(draw, key, kRecordingRed);
}

bevel::KeySpec RecordKey(modules::RecordingStatus::State state)
{
	using State = modules::RecordingStatus::State;
	switch (state)
	{
	case State::Armed: return {.label = "REC", .leadingIcon = DrawArmedRecordIcon};
	case State::Recording: return {.label = "REC", .leadingIcon = DrawRecordingIcon};
	default: return {.label = "REC", .leadingIcon = bevel::icons::DrawRecord};
	}
}

bool IsRecordKeyOn(modules::RecordingStatus::State state)
{
	using State = modules::RecordingStatus::State;
	return state == State::Armed || state == State::Recording;
}

} // namespace ui
