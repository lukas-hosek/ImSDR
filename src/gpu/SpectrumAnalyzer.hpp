// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Window.hpp"
#include "gpu/Buffer.hpp"
#include "gpu/CommandRing.hpp"
#include "gpu/ComputePipeline.hpp"

#include <array>
#include <complex>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace gpu
{

struct SpectrumSettings
{
	int size = 16384; // samples per transform, and values per line: a power of two
	dsp::WindowFunction window = dsp::WindowFunction::BlackmanHarris;
	int lineRate = 25; // lines per second of signal

	bool operator==(const SpectrumSettings&) const = default;
};

// The frequencies that a line covers
struct SpectrumRange
{
	double centerFrequency = 0; // Hz
	double sampleRate = 0; // Hz

	bool operator==(const SpectrumRange&) const = default;
};

struct SpectrumLine
{
	SpectrumRange range;
	// From the lowest frequency to the highest, with the centre at size / 2. A tone of amplitude 1 has the power 1.
	std::vector<float> power;
};

// Turns a stream of samples into lines of its spectrum, on the GPU. Every line is the average of all the transforms
// since the line before. If a new range or a gap comes before there are enough samples for a single transform, the line
// is made of those few. It is less sharp then, but the spectrum goes on while the SDR is retuned all the time.
// Never waits for the GPU, and knows nothing about frames or drawing.
class SpectrumAnalyzer final
{
public:
	SpectrumAnalyzer(const Device& device, const SpectrumSettings& settings);
	SpectrumAnalyzer(const SpectrumAnalyzer&) = delete;
	SpectrumAnalyzer& operator=(const SpectrumAnalyzer&) = delete;

	[[nodiscard]] const SpectrumSettings& Settings() const noexcept { return _settings; }

	// Returns how many samples it took. If not all, the GPU is behind, or lines wait to be read: offer the rest later.
	[[nodiscard]] size_t Process(std::span<const std::complex<float>> samples, const SpectrumRange& range);
	// The next samples don't follow on from the last ones. No transform will contain both.
	void MarkGap();
	// The next samples are of a new run, which may begin long after the last one. No line will contain any from before.
	void MarkNewRun();
	// False if no line is ready. Lines come in order.
	[[nodiscard]] bool ReadLine(SpectrumLine& line);

	// Also of samples that still give a line if a new range or a gap follows
	static constexpr int kMinSize = 1 << 10;
	static constexpr int kMaxSize = 1 << 18;

private:
	struct WindowValue
	{
		float value;
		float differenceToNext;
	};

	// What the GPU does in one go. Ends at most one line.
	struct Submission
	{
		uint64_t firstSample = 0; // the oldest sample that it reads
		std::optional<SpectrumRange> line;
	};

	// Samples that follow on from each other, with one range
	struct Stretch
	{
		uint64_t firstSample = 0;
		uint32_t length = 0;
		SpectrumRange range;
	};

	void CreatePipelines();
	void CreateTables();
	void SetRange(const SpectrumRange& range);
	[[nodiscard]] size_t TakeableSamples(size_t offered);
	void Submit();
	// The sum contains only transforms with the same range and length
	void PrepareSum(const SpectrumRange& range, uint32_t length);
	void RecordTransforms(VkCommandBuffer commands, uint64_t firstSample, uint32_t length, uint32_t count);
	void RecordLine(VkCommandBuffer commands);

	const Device& _device;
	const SpectrumSettings _settings;
	const uint32_t _size;
	// A transform is calculated as a matrix: first its columns, then its rows
	const uint32_t _columnLength;
	const uint32_t _rowLength;
	// The transforms that run at once are divided into this many parts, whose powers are added up apart
	const uint32_t _partCount;

	std::unique_ptr<ComputePipeline> _fftColumns;
	std::unique_ptr<ComputePipeline> _fftRows;
	uint32_t _rowsPerGroup = 0;
	std::optional<ComputePipeline> _finishLine;

	Buffer _samples; // a ring
	Buffer _window;
	Buffer _twiddles;
	Buffer _work; // between columns and rows
	Buffer _powerSums;
	Buffer _lines; // one for each submission
	double _windowMean = 0;

	// Enough for the blocks and the lines of 100 ms, should the caller be late
	static constexpr uint32_t kSubmissions = 16;
	std::array<Submission, kSubmissions> _submissions;
	uint64_t _released = 0; // submissions whose line was read, so that they can be used again

	// Positions in the stream count all samples since the beginning
	SpectrumRange _range;
	uint64_t _end = 0; // of the samples taken so far
	uint64_t _stretchBegin = 0; // since when there was no gap and no new range
	uint64_t _nextTransform = 0;
	std::optional<Stretch> _shortStretch; // ended before its first transform, and waits for the next submission
	uint64_t _lineEnd = 0;
	uint64_t _lineInterval = 0;
	uint32_t _hop = 0;
	uint64_t _summedTransforms = 0;
	uint32_t _summedLength = 0;
	SpectrumRange _summedRange;

	CommandRing _commands; // last, because the GPU has to finish before the buffers go
};

} // namespace gpu
