// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/IModulePanel.hpp"

#include "modules/panels/RecordingText.hpp"

namespace modules
{

std::string IModulePanel::DescribeRecording(const RecordingStatus& recording) const
{
	if (recording.state == RecordingStatus::State::Armed)
		return "armed";
	return RecordingTimeText(recording.seconds) + " · " + ByteCountText(recording.bytes);
}

} // namespace modules
