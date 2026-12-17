// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/CommandRing.hpp"

#include "gpu/Check.hpp"

#include <limits>

namespace gpu
{

CommandRing::CommandRing(const Device& device, uint32_t slots) : _device(device), _slots(slots)
{
	const VkSemaphoreTypeCreateInfo type{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
		.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
	};
	const VkSemaphoreCreateInfo semaphore{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type};
	Check(vkCreateSemaphore(_device.Handle(), &semaphore, nullptr, &_finished), "Creating a semaphore");

	for (Slot& slot : _slots)
	{
		const VkCommandPoolCreateInfo pool{
			.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
			.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
			.queueFamilyIndex = _device.QueueFamily(),
		};
		Check(vkCreateCommandPool(_device.Handle(), &pool, nullptr, &slot.pool), "Creating a command pool");
		const VkCommandBufferAllocateInfo commands{
			.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
			.commandPool = slot.pool,
			.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
			.commandBufferCount = 1,
		};
		Check(vkAllocateCommandBuffers(_device.Handle(), &commands, &slot.commands), "Allocating a command buffer");
	}
}

CommandRing::~CommandRing()
{
	// Not WaitForAll(), which throws if the GPU is lost
	const VkSemaphoreWaitInfo wait{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
		.semaphoreCount = 1,
		.pSemaphores = &_finished,
		.pValues = &_submitted,
	};
	vkWaitSemaphores(_device.Handle(), &wait, std::numeric_limits<uint64_t>::max());
	vkDestroySemaphore(_device.Handle(), _finished, nullptr);
	for (const Slot& slot : _slots)
		vkDestroyCommandPool(_device.Handle(), slot.pool, nullptr);
}

void CommandRing::WaitFor(uint64_t submissions) const
{
	const VkSemaphoreWaitInfo wait{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
		.semaphoreCount = 1,
		.pSemaphores = &_finished,
		.pValues = &submissions,
	};
	Check(vkWaitSemaphores(_device.Handle(), &wait, std::numeric_limits<uint64_t>::max()), "Waiting for the GPU");
}

uint64_t CommandRing::Finished() const
{
	uint64_t finished = 0;
	Check(vkGetSemaphoreCounterValue(_device.Handle(), _finished, &finished), "Asking for the GPU's progress");
	return finished;
}

VkCommandBuffer CommandRing::Begin()
{
	if (_submitted >= _slots.size())
		WaitFor(_submitted - _slots.size() + 1);
	const Slot& slot = NextSlot();
	Check(vkResetCommandPool(_device.Handle(), slot.pool, 0), "Resetting a command pool");
	const VkCommandBufferBeginInfo begin{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
	};
	Check(vkBeginCommandBuffer(slot.commands, &begin), "Beginning a command buffer");
	return slot.commands;
}

void CommandRing::Submit()
{
	const VkCommandBuffer recorded = NextSlot().commands;
	Check(vkEndCommandBuffer(recorded), "Ending a command buffer");
	const VkCommandBufferSubmitInfo commands{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
		.commandBuffer = recorded,
	};
	const VkSemaphoreSubmitInfo signal{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
		.semaphore = _finished,
		.value = _submitted + 1,
		.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
	};
	const VkSubmitInfo2 submit{
		.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
		.commandBufferInfoCount = 1,
		.pCommandBufferInfos = &commands,
		.signalSemaphoreInfoCount = 1,
		.pSignalSemaphoreInfos = &signal,
	};
	Check(vkQueueSubmit2(_device.Queue(), 1, &submit, VK_NULL_HANDLE), "Submitting work to the GPU");
	// Only now, because nobody must wait for a submission that failed
	++_submitted;
}

} // namespace gpu
