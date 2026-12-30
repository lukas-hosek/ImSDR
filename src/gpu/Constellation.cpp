// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Constellation.hpp"

#include <algorithm>
#include <cassert>

namespace gpu
{

// Compiled from shaders/ by the build
constexpr uint32_t kAddDotsShader[] =
#include "shaders/AddDots.comp.inc"
	;
constexpr uint32_t kDrawDotsShader[] =
#include "shaders/DrawDots.comp.inc"
	;

// The same layout as in the shaders
struct AddDotsConstants
{
	VkDeviceAddress symbols;
	VkDeviceAddress pixels;
	uint32_t symbolCount;
	uint32_t size;
	float pixelsPerUnit;
	float dotSize;
	float opacity;
	float inkSteps;
};

struct DrawDotsConstants
{
	VkDeviceAddress pixels;
	uint32_t size;
	uint32_t color;
	float inkSteps;
	uint32_t padding;
};

using Symbol = std::complex<int16_t>;

constexpr VkDeviceSize kBatchBytes = Constellation::kMostSymbols * sizeof(Symbol);
constexpr uint32_t kDrawings = 4; // that can be waiting for the GPU
// A dot adds 7.6 units at most, so the sum still fits into 32 bits if all symbols are at the same place
constexpr float kInkSteps = 1 << 14;

Constellation::Constellation(const Device& device)
	: _device(device), _addDots(device, kAddDotsShader, sizeof(AddDotsConstants)),
	  _drawDots(device, kDrawDotsShader, sizeof(DrawDotsConstants)),
	  _symbols(device, BufferUse::Upload, kKeptBatches * kBatchBytes), _commands(device, kDrawings)
{
}

void Constellation::AddBatch(std::span<const Symbol> symbols)
{
	assert(symbols.size() <= kMostSymbols);
	const size_t slot = _batchCount % kKeptBatches;
	Batch& batch = _batches[slot];
	if (batch.drawnUntil > _commands.Finished())
		_commands.WaitForAll();
	std::ranges::copy(symbols, _symbols.Items<Symbol>().subspan(slot * kMostSymbols).begin());
	batch = {.size = static_cast<uint32_t>(symbols.size())};
	++_batchCount;
	++_version;
}

void Constellation::Clear()
{
	if (_firstBatch == _batchCount)
		return;
	_firstBatch = _batchCount;
	++_version;
}

// Sets the ink on all pixels to 0, after what was done with them for the last picture
static void ClearPixels(VkCommandBuffer commands, const Buffer& pixels, VkDeviceSize bytes)
{
	VkMemoryBarrier2 barrier{
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
		.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
		.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT,
		.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
		.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
	};
	const VkDependencyInfo dependency{
		.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
		.memoryBarrierCount = 1,
		.pMemoryBarriers = &barrier,
	};
	vkCmdPipelineBarrier2(commands, &dependency);
	vkCmdFillBuffer(commands, pixels.Handle(), 0, bytes, 0);
	barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
	barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
	barrier.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
	barrier.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT;
	vkCmdPipelineBarrier2(commands, &dependency);
}

void Constellation::Draw(const ConstellationView& view, const Image& image)
{
	assert(view.size > 0 && view.size <= image.Extent().width && view.size <= image.Extent().height);
	assert(view.reach > 0);
	if (view.size > _pixelsSize)
	{
		_commands.WaitForAll();
		_pixelsSize = std::min(image.Extent().width, image.Extent().height);
		_pixels.emplace(_device, BufferUse::GpuOnly, VkDeviceSize{_pixelsSize} * _pixelsSize * sizeof(uint32_t));
	}

	const VkCommandBuffer commands = _commands.Begin();
	ClearPixels(commands, *_pixels, VkDeviceSize{view.size} * view.size * sizeof(uint32_t));
	const size_t drawn = std::min<size_t>(kBatches, _batchCount - _firstBatch);
	for (size_t age = 0; age < drawn; ++age)
	{
		const size_t slot = (_batchCount - 1 - age) % kKeptBatches;
		const AddDotsConstants constants{
			.symbols = _symbols.Address() + slot * kBatchBytes,
			.pixels = _pixels->Address(),
			.symbolCount = _batches[slot].size,
			.size = view.size,
			.pixelsPerUnit = static_cast<float>(view.size) / (2 * view.reach),
			.dotSize = view.dotSize,
			.opacity = view.opacities[age],
			.inkSteps = kInkSteps,
		};
		_addDots.Run(commands, constants, _batches[slot].size);
		_batches[slot].drawnUntil = _commands.Submitted() + 1;
	}
	AddComputeBarrier(commands);
	const DrawDotsConstants constants{
		.pixels = _pixels->Address(),
		.size = view.size,
		.color = view.color,
		.inkSteps = kInkSteps,
	};
	_drawDots.Run(commands, constants, view.size, view.size);
	image.RecordCopy(commands, *_pixels, {view.size, view.size});
	_commands.Submit();
}

} // namespace gpu
