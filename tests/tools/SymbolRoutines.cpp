// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "tools/SymbolRoutines.hpp"

#include "dsp/CarrierSearch.hpp"
#include "dsp/FilterDesign.hpp"
#include "dsp/Interpolator.hpp"
#include "dsp/MarkerCorrelator.hpp"
#include "dsp/MarkerPath.hpp"
#include "dsp/PhaseTracker.hpp"
#include "dsp/PowerNormalizer.hpp"
#include "dsp/SymbolEqualizer.hpp"

#include <array>
#include <sstream>

namespace tools
{

void WriteRootRaisedCosine(const Arguments& arguments)
{
	WriteBlock<float>(dsp::DesignRootRaisedCosine(arguments.Number("roll_off"), arguments.Number("samples_per_symbol"),
		static_cast<size_t>(arguments.Integer("length"))));
}

void FindCarriers(const Arguments& arguments)
{
	dsp::CarrierSearch search(arguments.Integer("power"), arguments.Number("reach"),
		static_cast<size_t>(arguments.Integer("size")));
	WriteBlock<double>(search.Find(ReadAll<Complex>()));
}

static dsp::MarkerCorrelator ReadPatterns(const Arguments& arguments)
{
	std::vector<dsp::MarkerCorrelator::Pattern> patterns(static_cast<size_t>(arguments.Integer("patterns")));
	for (dsp::MarkerCorrelator::Pattern& pattern : patterns)
		pattern = ReadBlock<Complex>(static_cast<size_t>(arguments.Integer("length")));
	return {patterns, static_cast<float>(arguments.Number("level"))};
}

void ScoreMarkers(const Arguments& arguments)
{
	const dsp::MarkerCorrelator correlator = ReadPatterns(arguments);
	const std::vector<Complex> samples = ReadAll<Complex>();
	std::vector<float> scores(samples.size());
	for (size_t pattern = 0; pattern < correlator.PatternCount(); ++pattern)
	{
		correlator.Score(samples, pattern, scores);
		WriteBlock<float>(scores);
	}
}

void FindMarkerOffsets(const Arguments& arguments)
{
	const dsp::MarkerCorrelator correlator = ReadPatterns(arguments);
	const std::vector<Complex> samples = ReadAll<Complex>();
	std::vector<double> offsets(samples.size() - 2);
	for (size_t pattern = 0; pattern < correlator.PatternCount(); ++pattern)
	{
		for (size_t i = 0; i < offsets.size(); ++i)
			offsets[i] = correlator.FindOffset(samples, pattern, i + 1);
		WriteBlock<double>(offsets);
	}
}

static std::vector<double> ParseList(const std::string& list)
{
	std::vector<double> numbers;
	std::istringstream text(list);
	double number = 0;
	for (char separator = 0; text >> number; text >> separator)
		numbers.push_back(number);
	return numbers;
}

static dsp::MarkerPath::Format ParseMarkerFormat(const Arguments& arguments)
{
	return {.frameSamples = arguments.Number("frame"), .offsets = ParseList(arguments.Text("offsets")),
		.patternStep = static_cast<size_t>(arguments.Integer("step"))};
}

void FindMarkerPath(const Arguments& arguments)
{
	const std::vector<float> scores = ReadAll<float>();
	const dsp::MarkerPath::Format format = ParseMarkerFormat(arguments);
	dsp::MarkerPath path(format, scores.size() / format.offsets.size());
	for (const dsp::MarkerPath::Marker& marker : path.Find(scores))
	{
		WriteBlock<double>(std::array{static_cast<double>(marker.pattern), static_cast<double>(marker.patternPlace),
			marker.place, static_cast<double>(marker.score)});
	}
}

void FindMarkerStretches(const Arguments& arguments)
{
	const std::vector<std::array<double, 3>> rows = ReadAll<std::array<double, 3>>();
	std::vector<dsp::MarkerPath::Marker> markers;
	for (const auto& [pattern, place, score] : rows)
		markers.push_back({static_cast<size_t>(pattern), 0, place, static_cast<float>(score)});
	const dsp::MarkerPath::Format format = ParseMarkerFormat(arguments);
	dsp::MarkerPath path(format, static_cast<size_t>(format.frameSamples * static_cast<double>(markers.size() + 1)));
	for (const dsp::MarkerPath::Stretch& stretch : path.FindStretches(markers))
	{
		WriteBlock<double>(std::array{static_cast<double>(stretch.first), static_cast<double>(stretch.last),
			static_cast<double>(stretch.pattern), stretch.place, stretch.pace, stretch.score});
	}
}

void Interpolate(const Arguments& arguments)
{
	const dsp::Interpolator interpolator(static_cast<size_t>(arguments.Integer("length")));
	std::vector<Complex> results(static_cast<size_t>(arguments.Integer("count")));
	interpolator.Read(ReadAll<Complex>(), arguments.Number("first"), arguments.Number("step"), results);
	WriteBlock<Complex>(results);
}

void NormalizePower(const Arguments& arguments)
{
	std::vector<Complex> samples = ReadAll<Complex>();
	dsp::PowerNormalizer normalizer(static_cast<size_t>(arguments.Integer("reach")), samples.size());
	normalizer.Process(samples);
	WriteBlock<Complex>(samples);
}

void EqualizeSymbols(const Arguments& arguments)
{
	std::vector<std::vector<Complex>> signals;
	for (const double size : ParseList(arguments.Text("sizes")))
		signals.push_back(ReadBlock<Complex>(static_cast<size_t>(size)));
	dsp::SymbolEqualizer equalizer(static_cast<size_t>(arguments.Integer("reach")));
	const auto equalizeAll = [&]
	{
		for (const std::vector<Complex>& samples : signals)
		{
			std::vector<Complex> symbols(samples.size() / dsp::SymbolEqualizer::kSamplesPerSymbol);
			equalizer.Equalize(samples, symbols);
			WriteBlock<Complex>(symbols);
		}
	};
	equalizeAll();
	for (const std::vector<Complex>& samples : signals)
		equalizer.AddSamples(samples);
	for (const std::vector<Complex>& samples : signals)
		equalizer.AddSymbols(samples, ReadBlock<Complex>(samples.size() / dsp::SymbolEqualizer::kSamplesPerSymbol));
	equalizer.Learn();
	equalizeAll();
}

void TrackPhase(const Arguments& arguments)
{
	std::vector<Complex> symbols = ReadAll<Complex>();
	dsp::PhaseTracker tracker(arguments.Integer("power"), static_cast<size_t>(arguments.Integer("block")),
		static_cast<size_t>(arguments.Integer("reach")), symbols.size());
	tracker.Measure(symbols, {.before = arguments.Integer("before") != 0, .after = arguments.Integer("after") != 0});
	std::vector<Complex> decided = symbols;
	tracker.TurnBack(symbols);
	WriteBlock<Complex>(symbols);
	if (arguments.Integer("power") != 4)
		return;
	tracker.Decide(decided);
	WriteBlock<Complex>(decided);
}

} // namespace tools
