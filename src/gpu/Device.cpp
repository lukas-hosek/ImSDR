// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Device.hpp"

#include "gpu/Check.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace gpu
{

constexpr size_t kMaxBoundBuffers = 8;

int RankDeviceType(VkPhysicalDeviceType type)
{
	switch (type)
	{
	case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
		return 3;
	case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
		return 2;
	case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
		return 1;
	default:
		return 0;
	}
}

bool HasRequiredFeatures(VkPhysicalDevice device)
{
	VkPhysicalDeviceVulkan13Features features13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
	VkPhysicalDeviceVulkan12Features features12{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
		.pNext = &features13,
	};
	VkPhysicalDeviceFeatures2 features{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
		.pNext = &features12,
	};
	vkGetPhysicalDeviceFeatures2(device, &features);
	return features13.dynamicRendering && features13.synchronization2 && features13.maintenance4 &&
		features12.bufferDeviceAddress && features12.timelineSemaphore;
}

// The FFT's largest workgroups, which are more than Vulkan guarantees
constexpr uint32_t kWorkgroupInvocations = 256;
constexpr uint32_t kSharedMemoryBytes = 32 << 10;

bool HasLargeWorkgroups(const VkPhysicalDeviceLimits& limits)
{
	return limits.maxComputeWorkGroupInvocations >= kWorkgroupInvocations &&
		limits.maxComputeWorkGroupSize[0] >= kWorkgroupInvocations &&
		limits.maxComputeSharedMemorySize >= kSharedMemoryBytes;
}

bool HasExtension(VkPhysicalDevice device, std::string_view name)
{
	const auto extensions = Enumerate<VkExtensionProperties>(
		vkEnumerateDeviceExtensionProperties, device, static_cast<const char*>(nullptr));
	return std::ranges::any_of(
		extensions, [&](const VkExtensionProperties& extension) { return name == extension.extensionName; });
}

// A queue family that does everything the app needs. Every desktop GPU has one.
std::optional<uint32_t> FindQueueFamily(VkPhysicalDevice device, const Surface* surface)
{
	uint32_t count = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
	std::vector<VkQueueFamilyProperties> families(count);
	vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());

	constexpr VkQueueFlags kRequired = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
	for (uint32_t index = 0; index < count; ++index)
	{
		VkBool32 canPresent = VK_TRUE;
		if (surface != nullptr)
			Check(vkGetPhysicalDeviceSurfaceSupportKHR(device, index, surface->Handle(), &canPresent),
				"Querying the surface");
		if ((families[index].queueFlags & kRequired) == kRequired && canPresent)
			return index;
	}
	return std::nullopt;
}

Device::Device(const Instance& instance, const Surface& surface) : Device(instance, &surface) {}

Device::Device(const Instance& instance) : Device(instance, nullptr) {}

Device::Device(const Instance& instance, const Surface* surface)
{
	SelectPhysicalDevice(instance, surface);

	const float priority = 1.0f;
	const VkDeviceQueueCreateInfo queue{
		.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
		.queueFamilyIndex = _queueFamily,
		.queueCount = 1,
		.pQueuePriorities = &priority,
	};
	VkPhysicalDeviceVulkan13Features features13{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
		.synchronization2 = VK_TRUE,
		.dynamicRendering = VK_TRUE,
		// Shaders whose workgroups get their size from the C++ code
		.maintenance4 = VK_TRUE,
	};
	const VkPhysicalDeviceVulkan12Features features12{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
		.pNext = &features13,
		.timelineSemaphore = VK_TRUE,
		.bufferDeviceAddress = VK_TRUE,
	};
	std::vector<const char*> extensions{VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
	if (surface != nullptr)
		extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
	const VkDeviceCreateInfo info{
		.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
		.pNext = &features12,
		.queueCreateInfoCount = 1,
		.pQueueCreateInfos = &queue,
		.enabledExtensionCount = static_cast<uint32_t>(extensions.size()),
		.ppEnabledExtensionNames = extensions.data(),
	};
	Check(vkCreateDevice(_physicalDevice, &info, nullptr, &_device), "Creating the Vulkan device");
	vkGetDeviceQueue(_device, _queueFamily, 0, &_queue);
	_pushDescriptors = reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(
		vkGetDeviceProcAddr(_device, "vkCmdPushDescriptorSetKHR"));
}

Device::~Device() { vkDestroyDevice(_device, nullptr); }

void Device::WaitIdle() const { Check(vkDeviceWaitIdle(_device), "Waiting for the GPU"); }

uint32_t Device::SelectMemoryType(
	uint32_t allowedTypes, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred) const
{
	VkPhysicalDeviceMemoryProperties properties;
	vkGetPhysicalDeviceMemoryProperties(_physicalDevice, &properties);
	for (const VkMemoryPropertyFlags flags : {required | preferred, required})
	{
		for (uint32_t index = 0; index < properties.memoryTypeCount; ++index)
		{
			const bool isAllowed = (allowedTypes & (1u << index)) != 0;
			if (isAllowed && (properties.memoryTypes[index].propertyFlags & flags) == flags)
				return index;
		}
	}
	throw std::runtime_error("The GPU has no suitable memory");
}

void Device::PushBuffers(
	VkCommandBuffer commands, VkPipelineLayout layout, std::span<const VkBuffer> buffers) const
{
	std::array<VkDescriptorBufferInfo, kMaxBoundBuffers> infos;
	std::array<VkWriteDescriptorSet, kMaxBoundBuffers> writes;
	assert(buffers.size() <= writes.size());
	const uint32_t count = static_cast<uint32_t>(buffers.size());
	for (uint32_t index = 0; index < count; ++index)
	{
		infos[index] = {.buffer = buffers[index], .range = VK_WHOLE_SIZE};
		writes[index] = {
			.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			.dstBinding = index,
			.descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			.pBufferInfo = &infos[index],
		};
	}
	_pushDescriptors(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, count, writes.data());
}

void Device::SelectPhysicalDevice(const Instance& instance, const Surface* surface)
{
	int bestRank = -1;
	for (const VkPhysicalDevice candidate : Enumerate<VkPhysicalDevice>(vkEnumeratePhysicalDevices, instance.Handle()))
	{
		VkPhysicalDeviceProperties properties;
		vkGetPhysicalDeviceProperties(candidate, &properties);
		const int rank = RankDeviceType(properties.deviceType);
		// The version goes first: the features below can only be queried on a 1.3 device
		if (rank <= bestRank || properties.apiVersion < kApiVersion || !HasRequiredFeatures(candidate) ||
			!HasExtension(candidate, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME) ||
			!HasLargeWorkgroups(properties.limits) ||
			(surface != nullptr && !HasExtension(candidate, VK_KHR_SWAPCHAIN_EXTENSION_NAME)))
			continue;
		const std::optional<uint32_t> family = FindQueueFamily(candidate, surface);
		if (!family)
			continue;
		bestRank = rank;
		_physicalDevice = candidate;
		_queueFamily = *family;
		_name = properties.deviceName;
	}
	if (_physicalDevice == VK_NULL_HANDLE)
		throw std::runtime_error("No GPU is available that has Vulkan 1.3 with push descriptors and large workgroups");
}

} // namespace gpu
