// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <filesystem>
#include <string>

namespace platform
{

// The user's own folder. Empty if the system doesn't say.
std::filesystem::path HomeFolder();
// Where ImSDR keeps its settings: ~/.config/imsdr, unless XDG_CONFIG_HOME names another folder. May not exist yet.
std::filesystem::path ConfigFolder();
// Where recordings go until the user picks another folder: ~/ImSDR/Recordings
std::filesystem::path DefaultRecordingFolder();
// The same for those of the baseband: ~/ImSDR/Baseband
std::filesystem::path DefaultBasebandFolder();
// For the screen, with "~" for the home folder: "~/ImSDR/Recordings"
std::string DescribeFolder(const std::filesystem::path& folder);

} // namespace platform
