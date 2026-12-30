// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "tools/MetopAhrptRoutines.hpp"

#include "dsp/DownConverter.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptDecoder.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <functional>

namespace tools
{

using modules::MetopAhrptDecoder;
using modules::MetopAhrptFrame;

constexpr size_t kReadSamples = 1 << 17;

static std::vector<Complex> ReadSignal(std::ifstream& file, size_t& left)
{
	if (!file.is_open())
		return ReadBlock<Complex>(kReadSamples);
	std::vector<std::array<int8_t, 2>> raw(std::min(left, kReadSamples));
	file.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(2 * raw.size()));
	raw.resize(static_cast<size_t>(file.gcount()) / 2);
	left -= raw.size();
	std::vector<Complex> samples(raw.size());
	std::ranges::transform(raw, samples.begin(),
		[](const std::array<int8_t, 2>& value) { return Complex(value[0], value[1]) / 128.0f; });
	return samples;
}

// Calls take(result, start) for each window, whose first sample is number start of the signal
static void DecodeWindows(const Arguments& arguments,
	const std::function<void(MetopAhrptDecoder::Result& result, double start)>& take)
{
	std::ifstream file;
	size_t left = 0;
	if (arguments.Has("file"))
	{
		file.open(std::filesystem::path(arguments.Text("file")), std::ios::binary);
		if (!file)
			throw std::runtime_error("can't open the file");
		file.seekg(static_cast<std::streamoff>(2 * arguments.Number("first")));
		left = static_cast<size_t>(arguments.Number("count"));
	}
	constexpr double kPassband = 1.95e6;
	dsp::DownConverter converter(arguments.Number("rate"), MetopAhrptDecoder::kSampleRate, kPassband, kReadSamples);
	converter.SetCenter(arguments.Number("offset"));
	MetopAhrptDecoder decoder;
	MetopAhrptDecoder::Result result;
	// Silence in the first margin
	std::vector<Complex> signal(static_cast<size_t>(MetopAhrptDecoder::kMarginSamples));
	double start = -static_cast<double>(signal.size());
	const auto decode = [&]
	{
		decoder.Decode(std::span(signal).first(MetopAhrptDecoder::kWindowSamples), result);
		take(result, start);
		signal.erase(signal.begin(), signal.begin() + MetopAhrptDecoder::kWindowStep);
		start += static_cast<double>(MetopAhrptDecoder::kWindowStep);
	};
	std::vector<Complex> converted(static_cast<size_t>(converter.MaxOutputSamples()));
	for (auto samples = ReadSignal(file, left); !samples.empty(); samples = ReadSignal(file, left))
	{
		const int count = converter.Process(samples, converted.data());
		signal.insert(signal.end(), converted.begin(), converted.begin() + count);
		while (signal.size() >= MetopAhrptDecoder::kWindowSamples)
			decode();
	}
	signal.resize(MetopAhrptDecoder::kWindowSamples + MetopAhrptDecoder::kWindowStep);
	decode();
	decode();
}

void DecodeMetopAhrpt(const Arguments& arguments)
{
	modules::MetopAhrptFrameRow row(256);
	const auto write = [](const MetopAhrptFrame& frame)
	{
		WriteBlock<double>(std::array{frame.place / MetopAhrptDecoder::kSampleRate});
		WriteBlock<int32_t>(std::array{frame.isGood ? 1 : 0, static_cast<int32_t>(frame.pattern)});
		WriteBlock<int32_t>(frame.corrected);
		WriteBlock<int32_t>(std::array{frame.wrongBits, frame.receivedBits});
		WriteBlock<uint8_t>(frame.bytes);
	};
	double end = 0;
	DecodeWindows(arguments,
		[&](const MetopAhrptDecoder::Result& result, double start)
		{
			for (MetopAhrptFrame frame : result.frames.Frames())
			{
				frame.place += start;
				row.Add(frame);
			}
			end = start + static_cast<double>(MetopAhrptDecoder::kWindowSamples) - MetopAhrptDecoder::kMarginSamples;
			// The next window may have the last ones too
			row.TakeBefore(end - 0.75 * MetopAhrptFrame::kSamples, write);
		});
	row.TakeBefore(end + MetopAhrptFrame::kSamples, write);
}

void MeasureMetopAhrpt(const Arguments& arguments)
{
	DecodeWindows(arguments,
		[](const MetopAhrptDecoder::Result& result, double)
		{
			WriteBlock<float>(std::array{result.hasSignal ? 1.0f : 0.0f, result.snr, static_cast<float>(result.pace)});
			WriteBlock<std::complex<int16_t>>(result.symbols);
		});
}

} // namespace tools
