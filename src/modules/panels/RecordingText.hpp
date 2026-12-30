// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace modules
{

// "03:41", or "1:03:41" from an hour on
std::string RecordingTimeText(double seconds);
// "4.4 GB", "512 MB": in powers of 1000, as disks are sold
std::string ByteCountText(uint64_t bytes);
// "4.4 GB", "44 MB": two or three digits, for where there is little room
std::string ShortByteCountText(uint64_t bytes);
// How long a disk lasts: "51 min left", "3 h 20 min left", "under 1 min left"
std::string TimeLeftText(double seconds);
// Why something can't be changed: "Locked while Baseband records". See IIqSource::SetLock().
std::string LockText(std::string_view holder);

} // namespace modules
