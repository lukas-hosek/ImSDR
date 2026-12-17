// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Device.hpp"

#include <cstdint>
#include <vector>

namespace gpu
{

// Command buffers for work that doesn't belong to a frame of the window. They are used in turns, and the GPU counts the
// submissions that it has finished. Submissions are numbered from 0, and number n uses slot n % slots.
class CommandRing final
{
public:
	CommandRing(const Device& device, uint32_t slots);
	// Waits until the GPU has finished everything. The owner's buffers and pipelines have to outlive this.
	~CommandRing();
	CommandRing(const CommandRing&) = delete;
	CommandRing& operator=(const CommandRing&) = delete;

	// Waits if the GPU still works on the last submission of the same slot. Submit() has to follow.
	[[nodiscard]] VkCommandBuffer Begin();
	void Submit();

	[[nodiscard]] uint64_t Submitted() const noexcept { return _submitted; }
	[[nodiscard]] uint64_t Finished() const;
	void WaitForAll() const { WaitFor(_submitted); }

private:
	struct Slot
	{
		VkCommandPool pool = VK_NULL_HANDLE;
		VkCommandBuffer commands = VK_NULL_HANDLE;
	};

	[[nodiscard]] const Slot& NextSlot() const { return _slots[_submitted % _slots.size()]; }
	void WaitFor(uint64_t submissions) const;

	const Device& _device;
	std::vector<Slot> _slots;
	VkSemaphore _finished = VK_NULL_HANDLE;
	uint64_t _submitted = 0;
};

} // namespace gpu
