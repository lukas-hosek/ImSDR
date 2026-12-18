// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IRecordable.hpp"

#include <imgui.h>
#include <imgui_bevel/KeyGroup.hpp>
#include <string>

namespace ui
{

// Of everything that says that something records, the same in every theme
constexpr ImU32 kRecordingRed = IM_COL32(0xe5, 0x48, 0x4d, 0xff);

// The REC key of a module, in the look of its state: a dot in the key's colour while off or after a failure, a red ring
// while armed and a red dot while recording
bevel::KeySpec RecordKey(modules::RecordingStatus::State state);
// It looks pressed while it is armed or records
bool IsRecordKeyOn(modules::RecordingStatus::State state);

} // namespace ui
