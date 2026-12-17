// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Device.hpp"

#include "gpu/Check.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace gpu
{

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
	VkPhysicalDeviceFeatures2 features{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
		.pNext = &features13,
	};
	vkGetPhysicalDeviceFeatures2(device, &features);
	return features13.dynamicRendering && features13.synchronization2;
}

bool HasSwapchain(VkPhysicalDevice device)
{
	const auto extensions = Enumerate<VkExtensionProperties>(
		vkEnumerateDeviceExtensionProperties, device, static_cast<const char*>(nullptr));
	return std::ranges::any_of(extensions, [](const VkExtensionProperties& extension)
	{
		return std::string_view(extension.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME;
	});
}

// A queue family that does everything the app needs. Every desktop GPU has one.
std::optional<uint32_t> FindQueueFamily(VkPhysicalDevice device, VkSurfaceKHR surface)
{
	uint32_t count = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
	std::vector<VkQueueFamilyProperties> families(count);
	vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());

	constexpr VkQueueFlags kRequired = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
	for (uint32_t index = 0; index < count; ++index)
	{
		VkBool32 canPresent = VK_FALSE;
		Check(vkGetPhysicalDeviceSurfaceSupportKHR(device, index, surface, &canPresent), "Querying the surface");
		if ((families[index].queueFlags & kRequired) == kRequired && canPresent)
			return index;
	}
	return std::nullopt;
}

Device::Device(const Instance& instance, const Surface& surface)
{
	SelectPhysicalDevice(instance, surface);

	const float priority = 1.0f;
	const VkDeviceQueueCreateInfo queue{
		.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
		.queueFamilyIndex = _queueFamily,
		.queueCount = 1,
		.pQueuePriorities = &priority,
	};
	const VkPhysicalDeviceVulkan13Features features{
		.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
		.synchronization2 = VK_TRUE,
		.dynamicRendering = VK_TRUE,
	};
	const char* const extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
	const VkDeviceCreateInfo info{
		.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
		.pNext = &features,
		.queueCreateInfoCount = 1,
		.pQueueCreateInfos = &queue,
		.enabledExtensionCount = 1,
		.ppEnabledExtensionNames = &extension,
	};
	Check(vkCreateDevice(_physicalDevice, &info, nullptr, &_device), "Creating the Vulkan device");
	vkGetDeviceQueue(_device, _queueFamily, 0, &_queue);
}

Device::~Device() { vkDestroyDevice(_device, nullptr); }

void Device::WaitIdle() const { Check(vkDeviceWaitIdle(_device), "Waiting for the GPU"); }

void Device::SelectPhysicalDevice(const Instance& instance, const Surface& surface)
{
	int bestRank = -1;
	for (const VkPhysicalDevice candidate : Enumerate<VkPhysicalDevice>(vkEnumeratePhysicalDevices, instance.Handle()))
	{
		VkPhysicalDeviceProperties properties;
		vkGetPhysicalDeviceProperties(candidate, &properties);
		const int rank = RankDeviceType(properties.deviceType);
		// The version goes first: the features below can only be queried on a 1.3 device
		if (rank <= bestRank || properties.apiVersion < kApiVersion || !HasSwapchain(candidate) ||
			!HasRequiredFeatures(candidate))
			continue;
		const std::optional<uint32_t> family = FindQueueFamily(candidate, surface.Handle());
		if (!family)
			continue;
		bestRank = rank;
		_physicalDevice = candidate;
		_queueFamily = *family;
		_name = properties.deviceName;
	}
	if (_physicalDevice == VK_NULL_HANDLE)
		throw std::runtime_error("No GPU with Vulkan 1.3 can draw to the window");
}

} // namespace gpu
