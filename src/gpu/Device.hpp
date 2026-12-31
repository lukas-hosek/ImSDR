// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Instance.hpp"
#include "gpu/Surface.hpp"

#include <span>
#include <string>

namespace gpu
{

// The GPU and its one queue, which does graphics, compute and presentation. Only one thread may submit to it.
class Device final
{
public:
	// Takes the best GPU that can draw to surface: a discrete one, then an integrated one, then anything else
	Device(const Instance& instance, const Surface& surface);
	// For calculations only, without a window
	explicit Device(const Instance& instance);
	~Device();
	Device(const Device&) = delete;
	Device& operator=(const Device&) = delete;

	void WaitIdle() const;

	// The kind of memory for a buffer or image: one of allowedTypes that has the required properties, and the preferred
	// ones too if there is such a type
	[[nodiscard]] uint32_t SelectMemoryType(
		uint32_t allowedTypes, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred) const;

	// Binds storage buffers for the compute shaders that follow, numbered from 0. layout has to be made for that.
	void PushBuffers(VkCommandBuffer commands, VkPipelineLayout layout, std::span<const VkBuffer> buffers) const;

	[[nodiscard]] VkDevice Handle() const noexcept { return _device; }
	[[nodiscard]] VkPhysicalDevice PhysicalDevice() const noexcept { return _physicalDevice; }
	[[nodiscard]] VkQueue Queue() const noexcept { return _queue; }
	[[nodiscard]] uint32_t QueueFamily() const noexcept { return _queueFamily; }
	[[nodiscard]] const std::string& Name() const noexcept { return _name; }

private:
	Device(const Instance& instance, const Surface* surface);

	void SelectPhysicalDevice(const Instance& instance, const Surface* surface);

	VkPhysicalDevice _physicalDevice = VK_NULL_HANDLE;
	uint32_t _queueFamily = 0;
	std::string _name;
	VkDevice _device = VK_NULL_HANDLE;
	VkQueue _queue = VK_NULL_HANDLE;
	PFN_vkCmdPushDescriptorSetKHR _pushDescriptors = nullptr;
};

} // namespace gpu
