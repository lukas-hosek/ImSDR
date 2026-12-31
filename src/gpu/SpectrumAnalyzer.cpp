// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/SpectrumAnalyzer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace gpu
{

// Compiled from shaders/ by the build
constexpr uint32_t kFftColumnsShader[] =
#include "shaders/FftColumns.comp.inc"
	;
constexpr uint32_t kFftRowsShader[] =
#include "shaders/FftRows.comp.inc"
	;
constexpr uint32_t kFinishLineShader[] =
#include "shaders/FinishLine.comp.inc"
	;

// The same layout as in the shaders
struct FftColumnsConstants
{
	uint32_t size;
	uint32_t rowLength;
	uint32_t firstSample;
	uint32_t hop;
	uint32_t ringMask;
	uint32_t sampleCount;
	float windowStep;
};

struct FftRowsConstants
{
	uint32_t size;
	uint32_t rowCount;
	uint32_t transformCount;
	uint32_t transformsPerPart;
	uint32_t isFirst;
};

struct FinishLineConstants
{
	VkDeviceAddress powerSums;
	VkDeviceAddress line;
	uint32_t size;
	uint32_t partCount;
	float scale;
	uint32_t padding;
};

// How a workgroup does transforms of one length, see shaders/Fft.glsl
struct FftShape
{
	uint32_t length;
	std::array<uint32_t, 3> radices;
	uint32_t rowsPerGroup;
};

// The fastest ones on an integrated GPU of Intel, where the time matters most
constexpr std::array kFftShapes{
	FftShape{32, {8, 4, 1}, 4},
	FftShape{64, {8, 8, 1}, 2},
	FftShape{128, {8, 4, 4}, 2},
	FftShape{256, {8, 8, 4}, 4},
	FftShape{512, {8, 8, 8}, 4},
};
constexpr uint32_t kColumnsPerGroup = 8; // a cache line of 64 bytes
constexpr uint32_t kHeldValues = 16; // of one invocation
// Rows are this long, unless the columns would be too short or too long
constexpr uint32_t kRowLength = 64;
// With linear interpolation, more values wouldn't make the window more accurate than a float
constexpr uint32_t kMaxWindowValues = 8192;
// Transforms of this size or a larger one have enough rows to keep the GPU busy
constexpr uint32_t kSizeForOnePart = 16384;

// Neighbouring transforms share 75% of their samples. The window fades out both ends of a transform, so with a smaller
// overlap some samples would hardly count.
constexpr uint32_t kHopsPerTransform = 4;
// 100 ms at 20 MS/s
constexpr uint64_t kRingSamples = 1 << 21;
constexpr uint64_t kMaxSubmissionSamples = 1 << 18;
// As many transforms as fit into this run at once. The second half of the transform finds the results of the first one
// still in the cache then.
constexpr uint32_t kWorkSamples = 1 << 18;
static_assert(kWorkSamples >= SpectrumAnalyzer::kMaxSize);

static uint32_t CheckedSize(int size)
{
	const bool isPowerOfTwo = size > 0 && (size & (size - 1)) == 0;
	if (!isPowerOfTwo || size < SpectrumAnalyzer::kMinSize || size > SpectrumAnalyzer::kMaxSize)
		throw std::invalid_argument("The spectrum can't have this size");
	return static_cast<uint32_t>(size);
}

static std::unique_ptr<ComputePipeline> MakeFftPipeline(const Device& device, std::span<const uint32_t> shader,
	uint32_t constantsBytes, uint32_t boundBuffers, const FftShape& shape, uint32_t lanes)
{
	const uint32_t specialization[] = {
		shape.length / kHeldValues * lanes, shape.radices[0], shape.radices[1], shape.radices[2], lanes};
	return std::make_unique<ComputePipeline>(device, shader, constantsBytes, specialization, boundBuffers);
}

SpectrumAnalyzer::SpectrumAnalyzer(const Device& device, const SpectrumSettings& settings)
	: _device(device), _settings(settings), _size(CheckedSize(settings.size)),
	  _columnLength(std::clamp(_size / kRowLength, kFftShapes.front().length, kFftShapes.back().length)),
	  _rowLength(_size / _columnLength), _partCount(std::max(kSizeForOnePart / _size, 1u)),
	  _samples(device, BufferUse::Upload, kRingSamples * sizeof(std::complex<float>)),
	  _window(device, BufferUse::Upload, std::min(_size, kMaxWindowValues) * sizeof(WindowValue)),
	  _twiddles(device, BufferUse::Upload, _size * sizeof(std::complex<float>)),
	  _work(device, BufferUse::GpuOnly, kWorkSamples * sizeof(std::complex<float>)),
	  _powerSums(device, BufferUse::GpuOnly, VkDeviceSize{_partCount} * _size * sizeof(float)),
	  _lines(device, BufferUse::ReadBack, VkDeviceSize{kSubmissions} * _size * sizeof(float)),
	  _commands(device, kSubmissions)
{
	CreatePipelines();
	CreateTables();
}

void SpectrumAnalyzer::CreatePipelines()
{
	const FftShape& columns = *std::ranges::find(kFftShapes, _columnLength, &FftShape::length);
	const FftShape& rows = *std::ranges::find(kFftShapes, _rowLength, &FftShape::length);
	_rowsPerGroup = rows.rowsPerGroup;
	_fftColumns = MakeFftPipeline(
		_device, kFftColumnsShader, sizeof(FftColumnsConstants), 4, columns, kColumnsPerGroup);
	_fftRows = MakeFftPipeline(_device, kFftRowsShader, sizeof(FftRowsConstants), 3, rows, _rowsPerGroup);
	_finishLine.emplace(_device, kFinishLineShader, sizeof(FinishLineConstants));
}

void SpectrumAnalyzer::CreateTables()
{
	const std::span<WindowValue> table = _window.Items<WindowValue>();
	const std::vector<float> window = dsp::MakeWindow(_settings.window, static_cast<int>(table.size()));
	double sum = 0;
	for (size_t index = 0; index < table.size(); ++index)
	{
		// The window is periodic: the first value also follows the last one
		table[index] = {window[index], window[(index + 1) % window.size()] - window[index]};
		sum += window[index];
	}
	_windowMean = sum / static_cast<double>(table.size());

	// Calculated here, because Vulkan doesn't promise that a shader's sine is accurate
	const std::span<std::complex<float>> twiddles = _twiddles.Items<std::complex<float>>();
	for (uint32_t index = 0; index < _size; ++index)
		twiddles[index] = std::polar(1.0, -2 * std::numbers::pi * index / _size);
}

void SpectrumAnalyzer::SetRange(const SpectrumRange& range)
{
	if (range.sampleRate != _range.sampleRate)
	{
		// Bins of another width can't be added up
		MarkNewRun();
		const double interval = std::round(range.sampleRate / _settings.lineRate);
		_lineInterval = static_cast<uint64_t>(std::max(interval, 1.0));
		// At a low sample rate, lines can be closer than a quarter of a transform. Each needs a transform of its own.
		_hop = static_cast<uint32_t>(std::min<uint64_t>(_size / kHopsPerTransform, _lineInterval));
		_lineEnd = _end + _lineInterval;
	}
	else
		MarkGap();
	_range = range;
}

void SpectrumAnalyzer::MarkGap()
{
	const uint64_t length = _end - _stretchBegin;
	const bool hadTransforms = _nextTransform != _stretchBegin;
	if (!hadTransforms && length >= kMinSize)
		_shortStretch = {.firstSample = _stretchBegin, .length = static_cast<uint32_t>(length), .range = _range};
	_stretchBegin = _end;
	_nextTransform = _end;
}

void SpectrumAnalyzer::MarkNewRun()
{
	MarkGap();
	// What is left of the last run would be the first line of this one, though the source may have stopped long ago
	_shortStretch.reset();
	_summedTransforms = 0;
}

size_t SpectrumAnalyzer::TakeableSamples(size_t offered)
{
	const uint64_t finished = _commands.Finished();
	while (_released < finished && !_submissions[_released % kSubmissions].line)
		++_released;
	if (_commands.Submitted() - _released == kSubmissions)
		return 0;

	// The GPU may still read what the new samples would overwrite
	uint64_t oldestNeeded = _shortStretch ? _shortStretch->firstSample : _nextTransform;
	if (finished < _commands.Submitted())
		oldestNeeded = std::min(oldestNeeded, _submissions[finished % kSubmissions].firstSample);
	const uint64_t free = oldestNeeded + kRingSamples - _end;
	return static_cast<size_t>(std::min<uint64_t>({offered, free, kMaxSubmissionSamples, _lineEnd - _end}));
}

size_t SpectrumAnalyzer::Process(std::span<const std::complex<float>> samples, const SpectrumRange& range)
{
	if (range != _range)
		SetRange(range);

	size_t taken = 0;
	while (taken < samples.size())
	{
		const size_t count = TakeableSamples(samples.size() - taken);
		if (count == 0)
			break;
		const std::span<const std::complex<float>> source = samples.subspan(taken, count);
		const std::span<std::complex<float>> ring = _samples.Items<std::complex<float>>();
		const size_t position = static_cast<size_t>(_end % kRingSamples);
		const size_t untilWrap = std::min(count, ring.size() - position);
		std::ranges::copy(source.first(untilWrap), ring.begin() + static_cast<ptrdiff_t>(position));
		std::ranges::copy(source.subspan(untilWrap), ring.begin());
		_end += count;
		taken += count;
		Submit();
	}
	return taken;
}

void SpectrumAnalyzer::Submit()
{
	const bool isLineEnd = _end == _lineEnd;
	if (isLineEnd)
		_lineEnd += _lineInterval;
	const bool hasTransforms = _nextTransform + _size <= _end;
	std::optional<Stretch> shortStretch = std::exchange(_shortStretch, std::nullopt);
	// A line has transforms of one range and one length. Whole ones replace a short one, and those of a new range
	// replace all from before. A short one after a gap without a retune adds nothing, as the sum has its range already.
	if (hasTransforms || (shortStretch && _summedTransforms > 0 && _summedRange == shortStretch->range))
		shortStretch.reset();
	const bool hasLine = isLineEnd && (hasTransforms || shortStretch || _summedTransforms > 0);
	if (!hasTransforms && !shortStretch && !hasLine)
		return;

	Submission& submission = _submissions[_commands.Submitted() % kSubmissions];
	submission.firstSample = shortStretch ? shortStretch->firstSample : _nextTransform;
	const VkCommandBuffer commands = _commands.Begin();
	// It uses the same buffers as the submission before
	AddComputeBarrier(commands);

	if (shortStretch)
	{
		PrepareSum(shortStretch->range, shortStretch->length);
		RecordTransforms(commands, shortStretch->firstSample, shortStretch->length, 1);
	}
	if (hasTransforms)
		PrepareSum(_range, _size);
	while (_nextTransform + _size <= _end)
	{
		const uint64_t ready = (_end - _nextTransform - _size) / _hop + 1;
		const uint32_t count = static_cast<uint32_t>(std::min<uint64_t>(ready, kWorkSamples / _size));
		RecordTransforms(commands, _nextTransform, _size, count);
		_nextTransform += uint64_t{count} * _hop;
	}
	submission.line.reset();
	if (hasLine)
	{
		RecordLine(commands);
		submission.line = _summedRange;
		_summedTransforms = 0;
	}
	_commands.Submit();
}

void SpectrumAnalyzer::PrepareSum(const SpectrumRange& range, uint32_t length)
{
	if (range == _summedRange && length == _summedLength)
		return;
	// The line is for the new range alone, even if it began with the old one
	_summedTransforms = 0;
	_summedRange = range;
	_summedLength = length;
}

void SpectrumAnalyzer::RecordTransforms(
	VkCommandBuffer commands, uint64_t firstSample, uint32_t length, uint32_t count)
{
	const FftColumnsConstants columns{
		.size = _size,
		.rowLength = _rowLength,
		.firstSample = static_cast<uint32_t>(firstSample % kRingSamples),
		.hop = _hop,
		.ringMask = static_cast<uint32_t>(kRingSamples - 1),
		.sampleCount = length,
		.windowStep = static_cast<float>(_window.Items<WindowValue>().size()) / static_cast<float>(length),
	};
	const VkBuffer columnsBuffers[] = {_samples.Handle(), _work.Handle(), _twiddles.Handle(), _window.Handle()};
	_fftColumns->RunBound(commands, columns, columnsBuffers, {_rowLength / kColumnsPerGroup, count});
	AddComputeBarrier(commands);

	const FftRowsConstants rows{
		.size = _size,
		.rowCount = _columnLength,
		.transformCount = count,
		.transformsPerPart = (count + _partCount - 1) / _partCount,
		.isFirst = _summedTransforms == 0 ? 1u : 0u,
	};
	const VkBuffer rowsBuffers[] = {_work.Handle(), _powerSums.Handle(), _twiddles.Handle()};
	_fftRows->RunBound(commands, rows, rowsBuffers, {_columnLength / _rowsPerGroup, _partCount});
	AddComputeBarrier(commands);
	_summedTransforms += count;
}

void SpectrumAnalyzer::RecordLine(VkCommandBuffer commands)
{
	const double windowSum = _windowMean * _summedLength;
	const FinishLineConstants constants{
		.powerSums = _powerSums.Address(),
		.line = _lines.Address() + _commands.Submitted() % kSubmissions * _size * sizeof(float),
		.size = _size,
		.partCount = _partCount,
		.scale = static_cast<float>(1 / (static_cast<double>(_summedTransforms) * windowSum * windowSum)),
	};
	_finishLine->Run(commands, constants, _size);
	AddReadBackBarrier(commands);
}

bool SpectrumAnalyzer::ReadLine(SpectrumLine& line)
{
	const uint64_t finished = _commands.Finished();
	for (; _released < finished; ++_released)
	{
		const uint64_t slot = _released % kSubmissions;
		if (!_submissions[slot].line)
			continue;
		line.range = *_submissions[slot].line;
		const std::span<const float> power = _lines.Items<float>().subspan(slot * _size, _size);
		line.power.assign(power.begin(), power.end());
		++_released;
		return true;
	}
	return false;
}

} // namespace gpu
