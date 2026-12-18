// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/StreamReader.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace modules
{

// See RecordedFormat()
enum class BasebandFormat
{
	Native,
	Ci16,
	Cf32
};

// "0930_98000k_8M", see io::ExpandRecordingName()
inline constexpr std::string_view kDefaultBasebandName = "{time}_{freq}_{rate}";

// What the recorder's window sets
struct BasebandSettings
{
	int version = 1;
	BasebandFormat format = BasebandFormat::Native;
	std::filesystem::path recordingFolder; // empty: the default
	std::string recordingName{kDefaultBasebandName};

	bool operator==(const BasebandSettings&) const = default;
};

// How samples of this stream are written. Native keeps those of a source as they are. A decimated stream is cf32, which
// is more than its precision needs: it gets ci16, as long as that is enough.
dsp::SampleFormat RecordedFormat(BasebandFormat format, const dsp::StreamInfo& stream);

} // namespace modules
