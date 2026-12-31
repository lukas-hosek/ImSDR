// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Device.hpp"

#include <cstdint>
#include <span>
#include <type_traits>

namespace gpu
{

// A compute shader, ready to run. It takes all its arguments as push constants, also the addresses of buffers. A
// shader that spends most of its time on reading and writing can have its buffers bound instead, as some GPUs reach
// them faster then.
class ComputePipeline final
{
public:
	// shader is SPIR-V. specialization has the values of its specialization constants, numbered from 0. The storage
	// buffers that it has bound are numbered from 0 too.
	ComputePipeline(const Device& device, std::span<const uint32_t> shader, uint32_t constantsBytes,
		std::span<const uint32_t> specialization = {}, uint32_t boundBuffers = 0);
	~ComputePipeline();
	ComputePipeline(const ComputePipeline&) = delete;
	ComputePipeline& operator=(const ComputePipeline&) = delete;

	// Every shader without bound buffers works on items in groups of this many
	static constexpr uint32_t kGroupSize = 64;

	// constants has the layout of the shader's push constants. Runs the shader for itemCount items in each of rowCount
	// rows, and for a few more if itemCount isn't a multiple of the group.
	template <class Constants>
	void Run(VkCommandBuffer commands, const Constants& constants, uint32_t itemCount, uint32_t rowCount = 1) const
	{
		static_assert(std::is_trivially_copyable_v<Constants>);
		Run(commands, &constants, sizeof(Constants), {}, {(itemCount + kGroupSize - 1) / kGroupSize, rowCount});
	}

	// The same for a shader with bound buffers. How large a workgroup is, and what it does, is up to the shader.
	template <class Constants>
	void RunBound(VkCommandBuffer commands, const Constants& constants, std::span<const VkBuffer> buffers,
		VkExtent2D groups) const
	{
		static_assert(std::is_trivially_copyable_v<Constants>);
		Run(commands, &constants, sizeof(Constants), buffers, groups);
	}

private:
	void Run(VkCommandBuffer commands, const void* constants, uint32_t constantsBytes,
		std::span<const VkBuffer> buffers, VkExtent2D groups) const;

	const Device& _device;
	const uint32_t _boundBuffers;
	VkDescriptorSetLayout _bindings = VK_NULL_HANDLE;
	VkPipelineLayout _layout = VK_NULL_HANDLE;
	VkPipeline _pipeline = VK_NULL_HANDLE;
};

// The shaders after it see what the shaders before it have written
void AddComputeBarrier(VkCommandBuffer commands);
// After the submission the CPU sees what the shaders before it have written
void AddReadBackBarrier(VkCommandBuffer commands);

} // namespace gpu
