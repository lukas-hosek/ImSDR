// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Runs one DSP routine over the samples on stdin, see Tool.hpp

#include "dsp/BandFilter.hpp"
#include "dsp/DcBlock.hpp"
#include "dsp/DeEmphasis.hpp"
#include "dsp/DownConverter.hpp"
#include "dsp/FmDemodulator.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/HalfbandDecimator.hpp"
#include "dsp/Resampler.hpp"
#include "dsp/SampleConversion.hpp"
#include "dsp/SignalLevel.hpp"
#include "io/SigMfReader.hpp"
#include "modules/demods/radio/RadioChain.hpp"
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

// The shift changes to second_shift after the first block
static void Shift(const Arguments& arguments)
{
	dsp::FrequencyShifter shifter(arguments.Number("rate"));
	shifter.SetShift(arguments.Number("shift"));
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		shifter.Process(samples, samples.data());
		WriteBlock<Complex>(samples);
		shifter.SetShift(arguments.Number("second_shift"));
	});
}

static void DownConvert(const Arguments& arguments)
{
	dsp::DownConverter converter(arguments.Number("input_rate"), arguments.Number("output_rate"),
		arguments.Number("passband"), arguments.Integer("block"));
	converter.SetCenter(arguments.Number("center"));
	std::vector<Complex> output(static_cast<size_t>(converter.MaxOutputSamples()));
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		const int count = converter.Process(samples, output.data());
		WriteBlock<Complex>(std::span(output).first(static_cast<size_t>(count)));
	});
}

static void FilterBand(const Arguments& arguments)
{
	dsp::BandFilter filter(arguments.Number("rate"), arguments.Number("transition"), arguments.Integer("block"));
	filter.SetEdges(arguments.Number("low"), arguments.Number("high"));
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		filter.Process(samples);
		WriteBlock<Complex>(samples);
	});
}

static void DemodulateFm(const Arguments& arguments)
{
	dsp::FmDemodulator demodulator(arguments.Number("rate"), arguments.Number("deviation"));
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		std::vector<float> levels(samples.size());
		demodulator.Process(samples, levels.data());
		WriteBlock<float>(levels);
	});
}

static void RemoveEmphasis(const Arguments& arguments)
{
	dsp::DeEmphasis deEmphasis(arguments.Number("rate"));
	deEmphasis.SetTimeConstant(200e-6); // nothing may be left of it
	deEmphasis.SetTimeConstant(arguments.Number("time"));
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> audio)
	{
		deEmphasis.Process(audio);
		WriteBlock<Complex>(audio);
	});
}

// Everything a radio does, from the samples of the DSP stream to the audio
static void Receive(const Arguments& arguments)
{
	modules::RadioSettings settings;
	settings.wfm.filterWidth = arguments.Number("filter");
	settings.wfm.deEmphasis = arguments.Number("de_emphasis");
	modules::RadioChain chain(
		{.sampleRate = arguments.Number("rate"), .maxBlockSamples = arguments.Integer("block")}, settings);
	chain.SetOffset(arguments.Number("offset"));
	ForEachBlock<Complex>(arguments,
		[&](std::span<const Complex> samples) { WriteBlock<audio::StereoSample>(chain.Process(samples)); });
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
	{"band_filter", FilterBand},
	{"convert", Convert},
	{"copy", Copy},
	{"dc_block", RemoveDc},
	{"de_emphasis", RemoveEmphasis},
	{"decimate", Decimate},
	{"demodulate_fm", DemodulateFm},
	{"down_convert", DownConvert},
	{"measure_level", Measure},
	{"read_sigmf", ReadSigMf},
	{"receive", Receive},
	{"resample", Resample},
	{"shift", Shift},
};

} // namespace tools

int main(int argc, char** argv) { return tools::RunRoutine(tools::kRoutines, std::span(argv, argv + argc)); }
