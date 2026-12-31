// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/ComputePipeline.hpp"

#include "gpu/Check.hpp"

#include <cassert>
#include <vector>

namespace gpu
{

static VkDescriptorSetLayout CreateBindings(const Device& device, uint32_t count)
{
	std::vector<VkDescriptorSetLayoutBinding> bindings;
	for (uint32_t index = 0; index < count; ++index)
	{
		bindings.push_back({
			.binding = index,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			.descriptorCount = 1,
			.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
		});
	}
	const VkDescriptorSetLayoutCreateInfo info{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
		.bindingCount = count,
		.pBindings = bindings.data(),
	};
	VkDescriptorSetLayout layout = VK_NULL_HANDLE;
	Check(vkCreateDescriptorSetLayout(device.Handle(), &info, nullptr, &layout), "Creating a layout of bindings");
	return layout;
}

ComputePipeline::ComputePipeline(const Device& device, std::span<const uint32_t> shader, uint32_t constantsBytes,
	std::span<const uint32_t> specialization, uint32_t boundBuffers)
	: _device(device), _boundBuffers(boundBuffers)
{
	if (_boundBuffers > 0)
		_bindings = CreateBindings(_device, _boundBuffers);
	const VkPushConstantRange range{.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = constantsBytes};
	const VkPipelineLayoutCreateInfo layout{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.setLayoutCount = _boundBuffers > 0 ? 1u : 0u,
		.pSetLayouts = &_bindings,
		.pushConstantRangeCount = 1,
		.pPushConstantRanges = &range,
	};
	Check(vkCreatePipelineLayout(_device.Handle(), &layout, nullptr, &_layout), "Creating a pipeline layout");

	const VkShaderModuleCreateInfo moduleInfo{
		.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.codeSize = shader.size_bytes(),
		.pCode = shader.data(),
	};
	VkShaderModule module = VK_NULL_HANDLE;
	Check(vkCreateShaderModule(_device.Handle(), &moduleInfo, nullptr, &module), "Creating a shader");

	std::vector<VkSpecializationMapEntry> entries;
	for (uint32_t id = 0; id < specialization.size(); ++id)
		entries.push_back({.constantID = id, .offset = id * 4, .size = 4});
	const VkSpecializationInfo specializationInfo{
		.mapEntryCount = static_cast<uint32_t>(entries.size()),
		.pMapEntries = entries.data(),
		.dataSize = specialization.size_bytes(),
		.pData = specialization.data(),
	};
	const VkComputePipelineCreateInfo info{
		.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
		.stage = {
			.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			.stage = VK_SHADER_STAGE_COMPUTE_BIT,
			.module = module,
			.pName = "main",
			.pSpecializationInfo = &specializationInfo,
		},
		.layout = _layout,
	};
	const VkResult result =
		vkCreateComputePipelines(_device.Handle(), VK_NULL_HANDLE, 1, &info, nullptr, &_pipeline);
	vkDestroyShaderModule(_device.Handle(), module, nullptr);
	Check(result, "Creating a compute pipeline");
}

ComputePipeline::~ComputePipeline()
{
	vkDestroyPipeline(_device.Handle(), _pipeline, nullptr);
	vkDestroyPipelineLayout(_device.Handle(), _layout, nullptr);
	vkDestroyDescriptorSetLayout(_device.Handle(), _bindings, nullptr);
}

void ComputePipeline::Run(VkCommandBuffer commands, const void* constants, uint32_t constantsBytes,
	std::span<const VkBuffer> buffers, VkExtent2D groups) const
{
	assert(buffers.size() == _boundBuffers);
	vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, _pipeline);
	vkCmdPushConstants(commands, _layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, constantsBytes, constants);
	if (!buffers.empty())
		_device.PushBuffers(commands, _layout, buffers);
	vkCmdDispatch(commands, groups.width, groups.height, 1);
}

static void AddBarrier(VkCommandBuffer commands, VkPipelineStageFlags2 reader, VkAccessFlags2 access)
{
	const VkMemoryBarrier2 barrier{
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
		.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
		.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT,
		.dstStageMask = reader,
		.dstAccessMask = access,
	};
	const VkDependencyInfo dependency{
		.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
		.memoryBarrierCount = 1,
		.pMemoryBarriers = &barrier,
	};
	vkCmdPipelineBarrier2(commands, &dependency);
}

void AddComputeBarrier(VkCommandBuffer commands)
{
	AddBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
		VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT);
}

void AddReadBackBarrier(VkCommandBuffer commands)
{
	AddBarrier(commands, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
}

} // namespace gpu
