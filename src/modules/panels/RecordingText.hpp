// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstdint>
#include <string>

namespace modules
{

// "03:41", or "1:03:41" from an hour on
std::string RecordingTimeText(double seconds);
// "4.4 GB", "512 MB": in powers of 1000, as disks are sold
std::string ByteCountText(uint64_t bytes);
// How long a disk lasts: "51 min left", "3 h 20 min left", "under 1 min left"
std::string TimeLeftText(double seconds);

} // namespace modules
