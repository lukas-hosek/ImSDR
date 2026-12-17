// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Runs one DSP routine over the samples on stdin and writes the result to stdout, both as raw binary data:
//
//     imsdr_dsp_tool <routine> [name=value]...
//
// The Python tests compare the result with a numpy reference, see tests/conftest.py.

#include "dsp/DcBlock.hpp"
#include "dsp/HalfbandDecimator.hpp"
#include "dsp/SampleConversion.hpp"
#include "io/SigMfReader.hpp"

#include <algorithm>
#include <charconv>
#include <complex>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace tools
{

class Arguments final
{
public:
	explicit Arguments(std::span<char* const> arguments)
	{
		for (const std::string_view argument : arguments)
		{
			const size_t separator = argument.find('=');
			if (separator == std::string_view::npos)
				throw std::runtime_error("not name=value: " + std::string(argument));
			_values.emplace(argument.substr(0, separator), argument.substr(separator + 1));
		}
	}

	std::string Text(const std::string& name) const
	{
		const auto found = _values.find(name);
		if (found == _values.end())
			throw std::runtime_error("missing argument: " + name);
		return found->second;
	}

	double Number(const std::string& name) const
	{
		const std::string text = Text(name);
		double value = 0;
		if (std::from_chars(text.data(), text.data() + text.size(), value).ec != std::errc())
			throw std::runtime_error("not a number: " + name + "=" + text);
		return value;
	}

	int Integer(const std::string& name) const { return static_cast<int>(Number(name)); }

private:
	std::map<std::string, std::string> _values;
};

// In blocks of any length, so that the tests can check that a routine carries its state from one to the next
template <class Sample>
std::vector<Sample> ReadBlock(size_t length)
{
	std::vector<Sample> block(length);
	block.resize(std::fread(block.data(), sizeof(Sample), length, stdin));
	return block;
}

template <class Sample>
void WriteBlock(std::span<const Sample> samples)
{
	if (std::fwrite(samples.data(), sizeof(Sample), samples.size(), stdout) != samples.size())
		throw std::runtime_error("can't write to stdout");
}

// Tests the tool itself
static void Copy(const Arguments& arguments)
{
	const size_t blockLength = static_cast<size_t>(arguments.Integer("block"));
	for (auto block = ReadBlock<std::byte>(blockLength); !block.empty(); block = ReadBlock<std::byte>(blockLength))
		WriteBlock<std::byte>(block);
}

using Complex = std::complex<float>;

// Calls process(block) for every block on stdin
template <class Sample, class Process>
void ForEachBlock(const Arguments& arguments, Process&& process)
{
	const size_t blockLength = static_cast<size_t>(arguments.Integer("block"));
	for (auto block = ReadBlock<Sample>(blockLength); !block.empty(); block = ReadBlock<Sample>(blockLength))
		process(block);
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

using Routine = void (*)(const Arguments& arguments);

static const std::map<std::string_view, Routine> kRoutines = {
	{"convert", Convert},
	{"copy", Copy},
	{"dc_block", RemoveDc},
	{"decimate", Decimate},
	{"read_sigmf", ReadSigMf},
};

} // namespace tools

int main(int argc, char** argv)
{
	const auto routine = argc > 1 ? tools::kRoutines.find(argv[1]) : tools::kRoutines.end();
	if (routine == tools::kRoutines.end())
	{
		std::fprintf(stderr, "usage: %s <routine> [name=value]...\nroutines:", argv[0]);
		for (const auto& [name, function] : tools::kRoutines)
			std::fprintf(stderr, " %.*s", static_cast<int>(name.size()), name.data());
		std::fprintf(stderr, "\n");
		return 2;
	}
	try
	{
		routine->second(tools::Arguments(std::span(argv + 2, argv + argc)));
	}
	catch (const std::exception& error)
	{
		std::fprintf(stderr, "%s\n", error.what());
		return 1;
	}
	return 0;
}
