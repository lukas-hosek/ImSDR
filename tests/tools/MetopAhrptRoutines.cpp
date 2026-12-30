// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "tools/MetopAhrptRoutines.hpp"

#include "modules/demods/metop_ahrpt/MetopAhrptChain.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>

namespace tools
{

using modules::MetopAhrptChain;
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

// Sends the signal through the chain, as fast as it is decoded
static void Receive(const Arguments& arguments, modules::IMetopAhrptOutput& output)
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
	const dsp::StreamInfo stream = {.sampleRate = arguments.Number("rate"), .maxBlockSamples = kReadSamples};
	modules::MetopAhrptDecodeThreads threads;
	MetopAhrptChain chain(stream, threads, output);
	for (auto samples = ReadSignal(file, left); !samples.empty(); samples = ReadSignal(file, left))
	{
		chain.Process(samples, arguments.Number("offset"), {});
		while (chain.Health().fill > 0.5f)
		{
			std::this_thread::sleep_for(std::chrono::microseconds(200));
			chain.Process({}, arguments.Number("offset"), {});
		}
	}
	chain.Finish();
	if (chain.Health().gaps > 0)
		throw std::runtime_error("windows were thrown away");
}

class FrameWriter final : public modules::IMetopAhrptOutput
{
public:
	void TakeWindow(const MetopAhrptDecoder::Result&, double) override {}
	void TakeFrame(const MetopAhrptFrame& frame, uint64_t lostBefore, std::chrono::system_clock::time_point) override
	{
		WriteBlock<double>(std::array{frame.place / MetopAhrptDecoder::kSampleRate});
		WriteBlock<int32_t>(std::array{frame.isGood ? 1 : 0, static_cast<int32_t>(lostBefore),
			static_cast<int32_t>(frame.pattern)});
		WriteBlock<int32_t>(frame.corrected);
		WriteBlock<int32_t>(std::array{frame.wrongBits, frame.receivedBits});
		WriteBlock<uint8_t>(frame.bytes);
	}
};

class WindowWriter final : public modules::IMetopAhrptOutput
{
public:
	void TakeWindow(const MetopAhrptDecoder::Result& window, double) override
	{
		WriteBlock<float>(std::array{window.hasSignal ? 1.0f : 0.0f, window.snr, static_cast<float>(window.pace)});
		WriteBlock<std::complex<int16_t>>(window.symbols);
	}
	void TakeFrame(const MetopAhrptFrame&, uint64_t, std::chrono::system_clock::time_point) override {}
};

void DecodeMetopAhrpt(const Arguments& arguments)
{
	FrameWriter writer;
	Receive(arguments, writer);
}

void MeasureMetopAhrpt(const Arguments& arguments)
{
	WindowWriter writer;
	Receive(arguments, writer);
}

} // namespace tools
