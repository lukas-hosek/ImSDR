// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/SpectrumAnalyzer.hpp"

#include "gpu/Check.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace gpu
{

// Compiled from shaders/ by the build
constexpr uint32_t kFftShader[] =
#include "shaders/Fft.comp.inc"
	;
constexpr uint32_t kAddPowerShader[] =
#include "shaders/AddPower.comp.inc"
	;
constexpr uint32_t kFinishLineShader[] =
#include "shaders/FinishLine.comp.inc"
	;

// The same layout as in the shaders
struct FftConstants
{
	VkDeviceAddress source;
	VkDeviceAddress target;
	VkDeviceAddress twiddles;
	VkDeviceAddress window;
	uint32_t size;
	uint32_t transformedLength;
	uint32_t firstSample;
	uint32_t hop;
	uint32_t ringMask;
	uint32_t padding;
};

struct AddPowerConstants
{
	VkDeviceAddress spectra;
	VkDeviceAddress powerSum;
	uint32_t size;
	uint32_t transformCount;
	uint32_t isFirst;
	uint32_t padding;
};

struct FinishLineConstants
{
	VkDeviceAddress powerSum;
	VkDeviceAddress line;
	uint32_t size;
	float scale;
};

constexpr uint32_t kMaxRadix = 16;
// Neighbouring transforms share 75% of their samples. The window fades out both ends of a transform, so with a smaller
// overlap some samples would hardly count.
constexpr uint32_t kHopsPerTransform = 4;
// 100 ms at 20 MS/s
constexpr uint64_t kRingSamples = 1 << 21;
constexpr uint64_t kMaxSubmissionSamples = 1 << 18;
// As many transforms as fit into this run at once
constexpr uint32_t kWorkSamples = 1 << 20;

static uint32_t CheckedSize(int size)
{
	const bool isPowerOfTwo = size > 0 && (size & (size - 1)) == 0;
	if (!isPowerOfTwo || size < SpectrumAnalyzer::kMinSize || size > SpectrumAnalyzer::kMaxSize)
		throw std::invalid_argument("The spectrum can't have this size");
	return static_cast<uint32_t>(size);
}

SpectrumAnalyzer::SpectrumAnalyzer(const Device& device, const SpectrumSettings& settings)
	: _device(device), _settings(settings), _size(CheckedSize(settings.size)),
	  _samples(device, BufferUse::Upload, kRingSamples * sizeof(std::complex<float>)),
	  _window(device, BufferUse::Upload, _size * sizeof(float)),
	  _twiddles(device, BufferUse::Upload, _size * sizeof(std::complex<float>)),
	  _work{Buffer(device, BufferUse::GpuOnly, kWorkSamples * sizeof(std::complex<float>)),
		  Buffer(device, BufferUse::GpuOnly, kWorkSamples * sizeof(std::complex<float>))},
	  _powerSum(device, BufferUse::GpuOnly, _size * sizeof(float)),
	  _lines(device, BufferUse::ReadBack, kSubmissions * _size * sizeof(float))
{
	CreatePipelines();
	CreateTables();
	CreateSubmissions();
}

SpectrumAnalyzer::~SpectrumAnalyzer()
{
	const VkSemaphoreWaitInfo wait{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
		.semaphoreCount = 1,
		.pSemaphores = &_finished,
		.pValues = &_submitted,
	};
	vkWaitSemaphores(_device.Handle(), &wait, std::numeric_limits<uint64_t>::max());
	vkDestroySemaphore(_device.Handle(), _finished, nullptr);
	for (const Submission& submission : _submissions)
		vkDestroyCommandPool(_device.Handle(), submission.pool, nullptr);
}

void SpectrumAnalyzer::CreatePipelines()
{
	for (uint32_t transformedLength = 1; transformedLength < _size;)
	{
		const uint32_t radix = std::min(kMaxRadix, _size / transformedLength);
		const uint32_t specialization[] = {radix, transformedLength == 1 ? VK_TRUE : VK_FALSE};
		_passes.push_back({
			.pipeline = std::make_unique<ComputePipeline>(_device, kFftShader, sizeof(FftConstants), specialization),
			.radix = radix,
			.transformedLength = transformedLength,
		});
		transformedLength *= radix;
	}
	_addPower.emplace(_device, kAddPowerShader, sizeof(AddPowerConstants));
	_finishLine.emplace(_device, kFinishLineShader, sizeof(FinishLineConstants));
}

void SpectrumAnalyzer::CreateTables()
{
	const std::vector<float> window = dsp::MakeWindow(_settings.window, _settings.size);
	std::ranges::copy(window, _window.Items<float>().begin());
	for (const float value : window)
		_windowSum += value;

	// Calculated here, because Vulkan doesn't promise that a shader's sine is accurate
	const std::span<std::complex<float>> twiddles = _twiddles.Items<std::complex<float>>();
	for (uint32_t index = 0; index < _size; ++index)
		twiddles[index] = std::polar(1.0, -2 * std::numbers::pi * index / _size);
}

void SpectrumAnalyzer::CreateSubmissions()
{
	const VkSemaphoreTypeCreateInfo type{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
		.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
	};
	const VkSemaphoreCreateInfo semaphore{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type};
	Check(vkCreateSemaphore(_device.Handle(), &semaphore, nullptr, &_finished), "Creating a semaphore");

	for (Submission& submission : _submissions)
	{
		const VkCommandPoolCreateInfo pool{
			.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
			.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
			.queueFamilyIndex = _device.QueueFamily(),
		};
		Check(vkCreateCommandPool(_device.Handle(), &pool, nullptr, &submission.pool), "Creating a command pool");
		const VkCommandBufferAllocateInfo commands{
			.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
			.commandPool = submission.pool,
			.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
			.commandBufferCount = 1,
		};
		Check(vkAllocateCommandBuffers(_device.Handle(), &commands, &submission.commands),
			"Allocating a command buffer");
	}
}

void SpectrumAnalyzer::SetRange(const SpectrumRange& range)
{
	if (range.sampleRate != _range.sampleRate)
	{
		const double interval = std::round(range.sampleRate / _settings.lineRate);
		_lineInterval = static_cast<uint64_t>(std::max(interval, 1.0));
		// At a low sample rate, lines can be closer than a quarter of a transform. Each needs a transform of its own.
		_hop = static_cast<uint32_t>(std::min<uint64_t>(_size / kHopsPerTransform, _lineInterval));
		_lineEnd = _end + _lineInterval;
		_summedTransforms = 0;
	}
	_range = range;
	MarkGap();
}

void SpectrumAnalyzer::MarkGap() { _nextTransform = _end; }

uint64_t SpectrumAnalyzer::FinishedSubmissions() const
{
	uint64_t finished = 0;
	Check(vkGetSemaphoreCounterValue(_device.Handle(), _finished, &finished), "Asking for the GPU's progress");
	return finished;
}

size_t SpectrumAnalyzer::TakeableSamples(size_t offered)
{
	const uint64_t finished = FinishedSubmissions();
	while (_released < finished && !_submissions[_released % kSubmissions].line)
		++_released;
	if (_submitted - _released == kSubmissions)
		return 0;

	// The GPU may still read what the new samples would overwrite
	uint64_t oldestNeeded = _nextTransform;
	if (finished < _submitted)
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
	// Without any transform since a gap there is no line either
	const bool hasLine = isLineEnd && (hasTransforms || _summedTransforms > 0);
	if (!hasTransforms && !hasLine)
		return;

	Submission& submission = _submissions[_submitted % kSubmissions];
	submission.firstSample = _nextTransform;
	Check(vkResetCommandPool(_device.Handle(), submission.pool, 0), "Resetting a command pool");
	const VkCommandBufferBeginInfo begin{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
	};
	Check(vkBeginCommandBuffer(submission.commands, &begin), "Beginning a command buffer");
	// It uses the same buffers as the submission before
	AddComputeBarrier(submission.commands);

	if (hasTransforms && _summedRange != _range)
	{
		// The line is for the new range alone, even if it began with the old one
		_summedTransforms = 0;
		_summedRange = _range;
	}
	while (_nextTransform + _size <= _end)
	{
		const uint64_t ready = (_end - _nextTransform - _size) / _hop + 1;
		const uint32_t count = static_cast<uint32_t>(std::min<uint64_t>(ready, kWorkSamples / _size));
		RecordTransforms(submission.commands, count);
		_nextTransform += uint64_t{count} * _hop;
		_summedTransforms += count;
	}
	submission.line.reset();
	if (hasLine)
	{
		RecordLine(submission.commands, _submitted);
		submission.line = _summedRange;
		_summedTransforms = 0;
	}
	Check(vkEndCommandBuffer(submission.commands), "Ending a command buffer");

	++_submitted;
	const VkCommandBufferSubmitInfo commands{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
		.commandBuffer = submission.commands,
	};
	const VkSemaphoreSubmitInfo signal{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
		.semaphore = _finished,
		.value = _submitted,
		.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
	};
	const VkSubmitInfo2 submit{
		.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
		.commandBufferInfoCount = 1,
		.pCommandBufferInfos = &commands,
		.signalSemaphoreInfoCount = 1,
		.pSignalSemaphoreInfos = &signal,
	};
	Check(vkQueueSubmit2(_device.Queue(), 1, &submit, VK_NULL_HANDLE), "Submitting a spectrum");
}

void SpectrumAnalyzer::RecordTransforms(VkCommandBuffer commands, uint32_t count)
{
	VkDeviceAddress source = _samples.Address();
	VkDeviceAddress target = _work[0].Address();
	VkDeviceAddress other = _work[1].Address();
	for (const FftPass& pass : _passes)
	{
		const FftConstants constants{
			.source = source,
			.target = target,
			.twiddles = _twiddles.Address(),
			.window = _window.Address(),
			.size = _size,
			.transformedLength = pass.transformedLength,
			.firstSample = static_cast<uint32_t>(_nextTransform % kRingSamples),
			.hop = _hop,
			.ringMask = static_cast<uint32_t>(kRingSamples - 1),
		};
		pass.pipeline->Run(commands, constants, count * (_size / pass.radix));
		AddComputeBarrier(commands);
		source = target;
		std::swap(target, other);
	}
	const AddPowerConstants constants{
		.spectra = source,
		.powerSum = _powerSum.Address(),
		.size = _size,
		.transformCount = count,
		.isFirst = _summedTransforms == 0 ? 1u : 0u,
	};
	_addPower->Run(commands, constants, _size);
	AddComputeBarrier(commands);
}

void SpectrumAnalyzer::RecordLine(VkCommandBuffer commands, uint64_t submission)
{
	const FinishLineConstants constants{
		.powerSum = _powerSum.Address(),
		.line = _lines.Address() + submission % kSubmissions * _size * sizeof(float),
		.size = _size,
		.scale = static_cast<float>(1 / (static_cast<double>(_summedTransforms) * _windowSum * _windowSum)),
	};
	_finishLine->Run(commands, constants, _size);
	AddReadBackBarrier(commands);
}

bool SpectrumAnalyzer::ReadLine(SpectrumLine& line)
{
	const uint64_t finished = FinishedSubmissions();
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
