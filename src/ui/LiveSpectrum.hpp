// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/StreamReader.hpp"
#include "gpu/SpectrumAnalyzer.hpp"
#include "gpu/Waterfall.hpp"

#include <complex>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>

namespace ui
{

// The average of the last lines of a spectrum, over their power
class SpectrumAverage final
{
public:
	void SetDepth(int lines);
	// A line with another range or size starts a new average
	void Add(const gpu::SpectrumLine& line);
	[[nodiscard]] const gpu::SpectrumLine& Result() const { return _result; }

private:
	void Calculate();

	size_t _depth = 1;
	std::deque<gpu::SpectrumLine> _lines;
	gpu::SpectrumLine _result;
};

struct LiveSpectrumSettings
{
	gpu::SpectrumSettings transform;
	int averagedLines = 4; // in the trace; 1 is off
	int linesPerRow = 1;   // of the waterfall

	bool operator==(const LiveSpectrumSettings&) const = default;
};

// Turns a source's DSP stream into what the spectrum and the waterfall show
class LiveSpectrum final
{
public:
	explicit LiveSpectrum(const gpu::Device& device);

	void SetSettings(const LiveSpectrumSettings& settings);
	[[nodiscard]] const LiveSpectrumSettings& Settings() const { return _settings; }

	// To be added to the source's DSP stream
	[[nodiscard]] const base::Ref<dsp::StreamReader>& Reader() const { return _reader; }
	// Takes what has arrived and what the GPU has finished, without waiting. To be called often, also when nothing is
	// drawn.
	void Update();

	// Has no power values until the first line
	[[nodiscard]] const gpu::SpectrumLine& Trace() const { return _average.Result(); }
	[[nodiscard]] gpu::Waterfall& Waterfall() { return _waterfall; }

private:
	// False if nothing has arrived
	[[nodiscard]] bool ReadStream();
	void TakeBlock(dsp::BlockRef block);
	void ReadLines();

	const gpu::Device& _device;
	LiveSpectrumSettings _settings;
	base::Ref<dsp::StreamReader> _reader;

	double _sampleRate = 0;
	dsp::BlockRef _block;
	std::span<const std::complex<float>> _rest; // of _block, not yet transformed
	uint64_t _nextSample = 0;                   // if none is lost

	std::optional<gpu::SpectrumAnalyzer> _analyzer;
	gpu::SpectrumLine _line;
	SpectrumAverage _average;
	gpu::Waterfall _waterfall;
};

} // namespace ui
