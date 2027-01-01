// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/StreamReader.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace modules
{

enum class BasebandCapture
{
	Full, // the whole span
	Slice // a part of it, which is tuned like a radio
};

// See RecordedFormat()
enum class BasebandFormat
{
	Native,
	Ci16,
	Cf32
};

// Hz, and the sample rate of the slice
inline constexpr std::array kSliceWidths = {500'000, 1'000'000, 2'000'000, 4'000'000, 8'000'000};
std::string SliceWidthName(int width); // "500k", "1M"

// "2026-12-13 08-30-15 UTC 8M 98 MHz", see IRecordable::RecordingMacros()
inline constexpr std::string_view kDefaultBasebandName = "{date} {time} {rate} {freq}";

// What the recorder's window sets
struct BasebandSettings
{
	int version = 1;
	BasebandCapture capture = BasebandCapture::Full;
	int sliceWidth = 1'000'000; // one of kSliceWidths
	BasebandFormat format = BasebandFormat::Native;
	std::filesystem::path recordingFolder; // empty: the default
	std::string recordingName{kDefaultBasebandName}; // empty: the default, too

	bool operator==(const BasebandSettings&) const = default;
};

// The samples of a slice of this width. It has to fit into the span.
dsp::StreamInfo SliceStream(const dsp::StreamInfo& span, int width);
// Whether the samples come just as a source has received them. Those of a slice or of a decimated stream don't.
bool IsAsReceived(BasebandCapture capture, const dsp::StreamInfo& stream);
// How samples of this stream are written. Native keeps them as received. Others are cf32, which is more than their
// precision needs: they get ci16, as long as that is enough.
dsp::SampleFormat RecordedFormat(BasebandFormat format, const dsp::StreamInfo& stream, bool isAsReceived);

} // namespace modules
