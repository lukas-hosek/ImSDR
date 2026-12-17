// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Runs one DSP routine over the samples on stdin, see Tool.hpp

#include "dsp/DcBlock.hpp"
#include "dsp/HalfbandDecimator.hpp"
#include "dsp/Resampler.hpp"
#include "dsp/SampleConversion.hpp"
#include "dsp/SignalLevel.hpp"
#include "io/SigMfReader.hpp"
#include "tools/Tool.hpp"

#include <algorithm>
#include <array>

namespace tools
{

// Tests the tool itself
static void Copy(const Arguments& arguments)
{
	const size_t blockLength = static_cast<size_t>(arguments.Integer("block"));
	for (auto block = ReadBlock<std::byte>(blockLength); !block.empty(); block = ReadBlock<std::byte>(blockLength))
		WriteBlock<std::byte>(block);
}

// block is in bytes
static void Convert(const Arguments& arguments)
{
	const dsp::SampleFormat format = static_cast<dsp::SampleFormat>(arguments.Integer("format"));
	const bool swapIq = arguments.Integer("swap") != 0;
	ForEachBlock<std::byte>(arguments, [&](std::span<const std::byte> bytes)
	{
		std::vector<Complex> samples(bytes.size() / static_cast<size_t>(dsp::BytesPerSample(format)));
		dsp::ConvertToFloat(bytes, format, swapIq, samples);
		WriteBlock<Complex>(samples);
	});
}

static void RemoveDc(const Arguments& arguments)
{
	dsp::DcBlock dcBlock(arguments.Number("rate"));
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		dcBlock.Process(samples);
		WriteBlock<Complex>(samples);
	});
}

static void Decimate(const Arguments& arguments)
{
	dsp::HalfbandCascade cascade(arguments.Integer("factor"), arguments.Integer("block"));
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		std::vector<Complex> output(samples.size() / static_cast<size_t>(arguments.Integer("factor")) + 1);
		const int count = cascade.Process(samples, output.data());
		WriteBlock<Complex>(std::span(output).first(static_cast<size_t>(count)));
	});
}

static void Resample(const Arguments& arguments)
{
	dsp::Resampler resampler(arguments.Number("input_rate"), arguments.Number("output_rate"),
		arguments.Number("passband"), arguments.Integer("block"));
	resampler.SetCorrection(arguments.Number("correction"));
	std::vector<Complex> output(static_cast<size_t>(resampler.MaxOutputSamples()));
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		const int count = resampler.Process(samples, output.data());
		WriteBlock<Complex>(std::span(output).first(static_cast<size_t>(count)));
	});
}

// The power and the peak of each block
static void Measure(const Arguments& arguments)
{
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		const dsp::SignalLevel level = dsp::MeasureLevel(samples);
		WriteBlock<float>(std::array{level.power, level.peak});
	});
}

// The raw samples of a SigMF recording. Reads its file and not stdin.
static void ReadSigMf(const Arguments& arguments)
{
	auto reader = io::SigMfReader::Open(arguments.Text("path"));
	if (!reader)
		throw std::runtime_error(reader.error());
	const uint64_t blockSamples = static_cast<uint64_t>(arguments.Integer("block"));
	std::vector<std::byte> bytes;
	for (uint64_t sample = 0; sample < reader->SampleCount(); sample += blockSamples)
	{
		const uint64_t count = std::min(blockSamples, reader->SampleCount() - sample);
		bytes.resize(count * static_cast<uint64_t>(dsp::BytesPerSample(reader->Metadata().format)));
		if (!reader->Read(sample, bytes))
			throw std::runtime_error("can't read the samples");
		WriteBlock<std::byte>(bytes);
	}
}

static const Routines kRoutines = {
	{"convert", Convert},
	{"copy", Copy},
	{"dc_block", RemoveDc},
	{"decimate", Decimate},
	{"measure_level", Measure},
	{"read_sigmf", ReadSigMf},
	{"resample", Resample},
};

} // namespace tools

int main(int argc, char** argv) { return tools::RunRoutine(tools::kRoutines, std::span(argv, argv + argc)); }
