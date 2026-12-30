// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Runs one DSP routine over the samples on stdin, see Tool.hpp

#include "dsp/AmDemodulator.hpp"
#include "dsp/AutomaticGain.hpp"
#include "dsp/BandFilter.hpp"
#include "dsp/DcBlock.hpp"
#include "dsp/DeEmphasis.hpp"
#include "dsp/Decimator.hpp"
#include "dsp/DownConverter.hpp"
#include "dsp/Fft.hpp"
#include "dsp/FmDemodulator.hpp"
#include "dsp/FrequencyShifter.hpp"
#include "dsp/IqBalancer.hpp"
#include "dsp/IqImbalanceEstimator.hpp"
#include "dsp/NfmDemodulator.hpp"
#include "dsp/NoiseBlanker.hpp"
#include "dsp/PatternSuppressor.hpp"
#include "dsp/PeakFilter.hpp"
#include "dsp/RdsDecoder.hpp"
#include "dsp/RdsDemodulator.hpp"
#include "dsp/RealToIqConverter12Bit.hpp"
#include "dsp/Resampler.hpp"
#include "dsp/SampleConversion.hpp"
#include "dsp/SignalLevel.hpp"
#include "dsp/SpectralFilter.hpp"
#include "dsp/StereoDecoder.hpp"
#include "dsp/ToneSquelch.hpp"
#include "dsp/WfmDemodulator.hpp"
#include "io/BasebandReader.hpp"
#include "modules/demods/radio/RadioChain.hpp"
#include "modules/demods/radio/RadioSettingsJson.hpp"
#include "tools/BitstreamRoutines.hpp"
#include "tools/MetopAhrptRoutines.hpp"
#include "tools/SymbolRoutines.hpp"
#include "tools/Tool.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <vector>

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

static void ConvertToCi16(const Arguments& arguments)
{
	const float fullScale = static_cast<float>(arguments.Number("full_scale"));
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		std::vector<int16_t> components(2 * samples.size());
		dsp::ConvertToCi16(samples, fullScale, components);
		WriteBlock<int16_t>(components);
	});
}

static void SwapIq(const Arguments& arguments)
{
	const dsp::SampleFormat format = static_cast<dsp::SampleFormat>(arguments.Integer("format"));
	ForEachBlock<std::byte>(arguments, [&](std::span<const std::byte> bytes)
	{
		std::vector<std::byte> swapped(bytes.size());
		dsp::SwapIq(bytes, format, swapped);
		WriteBlock<std::byte>(swapped);
	});
}

// The samples of all blocks, whose length is in bytes, and then the power and the peak of the last one
static void UnpackReal(const Arguments& arguments)
{
	dsp::SignalLevel level;
	ForEachBlock<std::byte>(arguments, [&](std::span<const std::byte> bytes)
	{
		std::vector<int16_t> samples(bytes.size() / 3 * 2);
		level = dsp::UnpackRealSamples(bytes, samples);
		WriteBlock<int16_t>(samples);
	});
	WriteBlock<float>(std::array{level.power, level.peak});
}

// Leaves out the block with the number skipped, if there is one
static void ConvertRealToIq(const Arguments& arguments)
{
	dsp::RealToIqConverter12Bit converter;
	const int skipped = arguments.Integer("skipped");
	int number = 0;
	ForEachBlock<int16_t>(arguments, [&](std::span<const int16_t> samples)
	{
		if (number++ == skipped)
		{
			converter.Skip(samples);
			return;
		}
		std::vector<int16_t> components(samples.size());
		converter.Process(samples, components.data());
		WriteBlock<int16_t>(components);
	});
}

// Leaves out the block with the number skipped, if there is one. block is in samples.
static void SuppressPattern(const Arguments& arguments)
{
	dsp::PatternSuppressor suppressor;
	suppressor.Reset(arguments.Number("rate"));
	const int skipped = arguments.Integer("skipped");
	int number = 0;
	ForEachBlock<std::array<int16_t, 2>>(arguments, [&](std::span<std::array<int16_t, 2>> samples)
	{
		if (number++ == skipped)
		{
			suppressor.Skip(samples.size());
			return;
		}
		suppressor.Process(std::span(samples.data()->data(), 2 * samples.size()));
		WriteBlock<std::array<int16_t, 2>>(samples);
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

static void Balance(const Arguments& arguments)
{
	dsp::IqBalancer balancer(arguments.Number("rate"));
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		balancer.Process(samples);
		WriteBlock<Complex>(samples);
	});
}

// The offset and the slope after every block
static void EstimateImbalance(const Arguments& arguments)
{
	dsp::IqImbalanceEstimator estimator(arguments.Number("rate"));
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		estimator.Add(samples);
		WriteBlock<std::complex<double>>(std::array{estimator.Result().offset, estimator.Result().slope});
	});
}

// Frequencies are parts of the input's sample rate
static void Decimate(const Arguments& arguments)
{
	dsp::Decimator decimator(1, arguments.Integer("factor"), arguments.Number("passband"));
	decimator.SetShift(arguments.Number("shift"));
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		std::vector<Complex> output(samples.size() / static_cast<size_t>(arguments.Integer("factor")) + 1);
		const int count = decimator.Process(samples, output.data());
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
		arguments.Number("passband"), arguments.Number("clean"), arguments.Integer("block"));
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
	dsp::BandFilter filter(arguments.Number("rate"), arguments.Number("transition"));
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
// settings: the radio's, as JSON. Several, separated by |, take turns after every so many blocks.
static modules::RadioSettings ParseRadioSettings(std::string_view text)
{
	auto parsed = modules::SettingsFromJson<modules::RadioSettings>(text);
	if (!parsed)
		throw std::runtime_error(parsed.error());
	return modules::LimitRadioSettings(*parsed);
}

static void Receive(const Arguments& arguments)
{
	std::vector<modules::RadioSettings> settings;
	const std::string texts = arguments.Text("settings");
	for (const auto text : std::views::split(texts, '|'))
		settings.push_back(ParseRadioSettings(std::string_view(text)));
	const int every = arguments.Integer("every");
	modules::RadioChain chain({.sampleRate = arguments.Number("rate"), .maxBlockSamples = arguments.Integer("block")});
	size_t blockCount = 0;
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		const modules::RadioSettings& current = settings[blockCount++ / static_cast<size_t>(every) % settings.size()];
		WriteBlock<audio::StereoSample>(chain.Process(samples, arguments.Number("offset"), current));
	});
}

// What the tests learn about RDS
struct RdsFound
{
	uint64_t bit = 0; // the last one before this state
	int programId = 0;
	std::string name; // empty while there is none
	std::string text;
};

static RdsFound DescribeRds(const dsp::RdsText& rds)
{
	return {
		.programId = rds.programId,
		.name = rds.hasStationName ? dsp::RdsToUtf8(rds.stationName) : "",
		.text = rds.hasRadioText ? dsp::RdsToUtf8(std::span(rds.radioText).first(rds.radioTextLength)) : "",
	};
}

// From a radio over the whole signal, as JSON: what it found by RDS, the seconds after which the name and the text
// were complete, and whether it was in stereo at the end
static void ReceiveRds(const Arguments& arguments)
{
	const double rate = arguments.Number("rate");
	const modules::RadioSettings settings = ParseRadioSettings(arguments.Text("settings"));
	modules::RadioChain chain({.sampleRate = rate, .maxBlockSamples = arguments.Integer("block")});
	uint64_t sampleCount = 0;
	double nameAt = -1;
	double textAt = -1;
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		chain.Process(samples, arguments.Number("offset"), settings);
		sampleCount += samples.size();
		const double seconds = static_cast<double>(sampleCount) / rate;
		if (nameAt < 0 && chain.Rds().hasStationName)
			nameAt = seconds;
		if (textAt < 0 && chain.Rds().hasRadioText)
			textAt = seconds;
	});
	const RdsFound found = DescribeRds(chain.Rds());
	const std::string json = std::format(
		R"({{"programId":{},"name":{},"text":{},"nameAt":{},"textAt":{},"stereo":{}}})",
		found.programId, modules::SettingsToJson(found.name), modules::SettingsToJson(found.text), nameAt, textAt,
		chain.IsStereo());
	WriteBlock<char>(json);
}

// The bits of RDS in a multiplex at the rate of a WFM channel, one byte each
static void DemodulateRds(const Arguments& arguments)
{
	dsp::RdsDemodulator demodulator(dsp::WfmDemodulator::kChannelRate, arguments.Integer("block"));
	ForEachBlock<float>(arguments, [&](std::span<const float> multiplex)
	{
		WriteBlock<uint8_t>(demodulator.Process(multiplex));
	});
}

// Bits of RDS, one byte each, to a JSON list of each state of what was found
static void DecodeRds(const Arguments& arguments)
{
	dsp::RdsDecoder decoder;
	std::vector<RdsFound> states;
	uint64_t bitCount = 0;
	ForEachBlock<uint8_t>(arguments, [&](std::span<const uint8_t> bits)
	{
		for (const uint8_t bit : bits)
		{
			decoder.Process(std::span(&bit, 1));
			++bitCount;
			RdsFound found = DescribeRds(decoder.Text());
			if (states.empty() || found.programId != states.back().programId || found.name != states.back().name
				|| found.text != states.back().text)
			{
				found.bit = bitCount;
				states.push_back(found);
			}
		}
	});
	WriteBlock<char>(modules::SettingsToJson(states));
}

// Left in the real part and right in the imaginary part, from a multiplex at the rate of a WFM channel
static void DecodeStereo(const Arguments& arguments)
{
	dsp::StereoDecoder decoder(dsp::WfmDemodulator::kChannelRate);
	ForEachBlock<float>(arguments, [&](std::span<const float> multiplex)
	{
		std::vector<Complex> channels(multiplex.size());
		decoder.Process(multiplex, channels.data());
		WriteBlock<Complex>(channels);
	});
}

// The number for a block from a list such as "1|0.2|5", whose last one stays
static double NumberAt(const std::string& list, size_t block)
{
	double number = 0;
	for (const auto text : std::views::split(list, '|') | std::views::take(block + 1))
		std::from_chars(std::to_address(text.begin()), std::to_address(text.end()), number);
	return number;
}

// The audio in the real part and the level of the signal in the imaginary part. The settings are lists with a number
// for each block. Gains are linear, and a fixed gain of 0 is the automatic one.
static void ControlGain(const Arguments& arguments)
{
	dsp::AutomaticGain gain(arguments.Number("rate"));
	size_t block = 0;
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		const auto setting = [&](const char* name) { return NumberAt(arguments.Text(name), block); };
		gain.SetHang(setting("hang"));
		gain.SetDecay(setting("decay"));
		gain.SetMaxGain(static_cast<float>(setting("max_gain")));
		const float fixedGain = static_cast<float>(setting("fixed_gain"));
		gain.SetFixedGain(fixedGain > 0 ? std::optional(fixedGain) : std::nullopt);
		if (setting("reset") != 0)
			gain.Reset();
		++block;
		std::vector<float> audio(samples.size());
		std::vector<float> levels(samples.size());
		std::ranges::transform(samples, audio.begin(), [](Complex sample) { return sample.real(); });
		std::ranges::transform(samples, levels.begin(), [](Complex sample) { return sample.imag(); });
		gain.Process(audio, levels);
		WriteBlock<float>(audio);
	});
}

// The audio and the level of the carrier, one after the other for each sample
static void DemodulateAm(const Arguments& arguments)
{
	dsp::AmDemodulator demodulator(arguments.Number("rate"));
	demodulator.SetSynchronous(arguments.Integer("sync") != 0);
	// After so many blocks it starts again, as for another signal; 0 never
	const int resetAfter = arguments.Integer("reset_after");
	int blockCount = 0;
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		if (blockCount++ == resetAfter && resetAfter > 0)
			demodulator.Reset();
		std::vector<float> audio(samples.size());
		std::vector<float> levels(samples.size());
		demodulator.Process(samples, audio.data(), levels.data());
		std::vector<float> both;
		for (size_t i = 0; i < samples.size(); ++i)
			both.insert(both.end(), {audio[i], levels[i]});
		WriteBlock<float>(both);
	});
}

static void DemodulateNfm(const Arguments& arguments)
{
	dsp::NfmDemodulator demodulator(arguments.Integer("block"));
	demodulator.SetChannelEdge(arguments.Number("edge"));
	demodulator.SetDeEmphasis(arguments.Integer("de_emphasis") != 0);
	demodulator.SetSubAudioCut(arguments.Integer("cut") != 0);
	ForEachBlock<Complex>(arguments, [&](std::span<const Complex> samples)
	{
		std::vector<float> audio(samples.size());
		demodulator.Process(samples, audio.data());
		WriteBlock<float>(audio);
	});
}

// Each block is transformed on its own, and must be as long as the transform. The inverse is multiplied by the size.
static void Transform(const Arguments& arguments)
{
	dsp::Fft fft(static_cast<size_t>(arguments.Integer("block")));
	const bool isInverse = arguments.Integer("inverse") != 0;
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		if (isInverse)
			fft.Inverse(samples);
		else
			fft.Forward(samples);
		WriteBlock<Complex>(samples);
	});
}

static void BlankNoise(const Arguments& arguments)
{
	dsp::NoiseBlanker blanker(arguments.Number("rate"));
	blanker.SetEnabled(arguments.Integer("enabled") != 0);
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		blanker.Process(samples);
		WriteBlock<Complex>(samples);
	});
}

static void FilterPeak(const Arguments& arguments)
{
	dsp::PeakFilter filter(arguments.Number("rate"));
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		filter.Process(samples);
		WriteBlock<Complex>(samples);
	});
}

// reduction: 0 off, 1 low, 2 high. Both the notch and the reduction are off for the first on_after blocks.
static void FilterSpectrum(const Arguments& arguments)
{
	dsp::SpectralFilter filter(arguments.Number("rate"));
	constexpr std::array<std::optional<dsp::NoiseReductionStrength>, 3> kReductions = {
		std::nullopt, dsp::NoiseReductionStrength{1, -12}, dsp::NoiseReductionStrength{2, -20}};
	const int onAfter = arguments.Integer("on_after");
	int blockCount = 0;
	ForEachBlock<Complex>(arguments, [&](std::span<Complex> samples)
	{
		if (blockCount++ == onAfter)
		{
			filter.SetNotch(arguments.Integer("notch") != 0);
			filter.SetNoiseReduction(kReductions.at(static_cast<size_t>(arguments.Integer("reduction"))));
		}
		filter.Process(samples);
		WriteBlock<Complex>(samples);
	});
}

// Of the demodulated audio of NFM: whether it is open after each block. tone: an index in kCtcssTones, or -1.
static void SquelchByTone(const Arguments& arguments)
{
	dsp::ToneSquelch squelch(arguments.Number("rate"), arguments.Integer("block"));
	const int tone = arguments.Integer("tone");
	squelch.SetTone(tone >= 0 ? std::optional(static_cast<size_t>(tone)) : std::nullopt);
	ForEachBlock<float>(arguments, [&](std::span<const float> demodulated)
	{
		squelch.Process(demodulated);
		WriteBlock<uint8_t>(std::array{static_cast<uint8_t>(squelch.IsOpen())});
	});
}

// The power and the peak of each block
template <class Sample>
static void Measure(const Arguments& arguments)
{
	ForEachBlock<Sample>(arguments, [&](std::span<const Sample> samples)
	{
		const dsp::SignalLevel level = dsp::MeasureLevel(samples);
		WriteBlock<float>(std::array{level.power, level.peak});
	});
}

// The raw samples of a recording. Reads its file and not stdin.
static void ReadRecording(const Arguments& arguments)
{
	auto reader = io::BasebandReader::Open(arguments.Text("path"));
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
	{"convert_to_ci16", ConvertToCi16},
	{"copy", Copy},
	{"correct_reed_solomon", CorrectReedSolomon},
	{"swap_iq", SwapIq},
	{"dc_block", RemoveDc},
	{"automatic_gain", ControlGain},
	{"balance", Balance},
	{"blank_noise", BlankNoise},
	{"de_emphasis", RemoveEmphasis},
	{"decimate", Decimate},
	{"decode_broken_frames", DecodeBrokenFrames},
	{"decode_ccsds_frames", DecodeCcsdsFrames},
	{"decode_metop_ahrpt", DecodeMetopAhrpt},
	{"decode_rds", DecodeRds},
	{"decode_stereo", DecodeStereo},
	{"decode_viterbi", DecodeViterbi},
	{"demodulate_am", DemodulateAm},
	{"demodulate_fm", DemodulateFm},
	{"demodulate_nfm", DemodulateNfm},
	{"demodulate_rds", DemodulateRds},
	{"depuncture", Depuncture},
	{"down_convert", DownConvert},
	{"encode_convolutional", EncodeConvolutional},
	{"normalize_power", NormalizePower},
	{"equalize_symbols", EqualizeSymbols},
	{"estimate_imbalance", EstimateImbalance},
	{"interpolate", Interpolate},
	{"fft", Transform},
	{"find_carriers", FindCarriers},
	{"find_marker_offsets", FindMarkerOffsets},
	{"find_marker_path", FindMarkerPath},
	{"find_marker_stretches", FindMarkerStretches},
	{"measure_level", Measure<Complex>},
	{"measure_metop_ahrpt", MeasureMetopAhrpt},
	{"measure_real_level", Measure<int16_t>},
	{"peak_filter", FilterPeak},
	{"randomize", Randomize},
	{"read_recording", ReadRecording},
	{"real_to_iq", ConvertRealToIq},
	{"unpack_real", UnpackReal},
	{"receive", Receive},
	{"receive_rds", ReceiveRds},
	{"resample", Resample},
	{"root_raised_cosine", WriteRootRaisedCosine},
	{"score_markers", ScoreMarkers},
	{"shift", Shift},
	{"spectral_filter", FilterSpectrum},
	{"suppress_pattern", SuppressPattern},
	{"tone_squelch", SquelchByTone},
	{"track_phase", TrackPhase},
};

} // namespace tools

int main(int argc, char** argv) { return tools::RunRoutine(tools::kRoutines, std::span(argv, argv + argc)); }
