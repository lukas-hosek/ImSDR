// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Instance.hpp"

#include "gpu/Check.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace gpu
{

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

VKAPI_ATTR VkBool32 VKAPI_CALL PrintValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
	VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
{
	const char* const label = severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? "error" : "warning";
	std::fprintf(stderr, "vulkan %s: %s\n", label, data->pMessage);
	return VK_FALSE;
}

void RequireValidationLayer()
{
	const std::vector<VkLayerProperties> layers = Enumerate<VkLayerProperties>(vkEnumerateInstanceLayerProperties);
	const bool found = std::ranges::any_of(
		layers, [](const VkLayerProperties& layer) { return std::string_view(layer.layerName) == kValidationLayer; });
	if (!found)
		throw std::runtime_error("The Vulkan validation layer is not installed (package vulkan-validationlayers)");
}

Instance::Instance(std::vector<const char*> extensions, bool validation)
{
	const VkApplicationInfo application{
		.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
		.pApplicationName = "ImSDR",
		.apiVersion = kApiVersion,
	};
	const VkDebugUtilsMessengerCreateInfoEXT messenger{
		.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
		.messageSeverity =
			VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
		.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
			VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
		.pfnUserCallback = PrintValidationMessage,
	};
	// Also reports missing barriers for images and bound buffers. Those for buffers that a shader reaches by address
	// it can't see.
	const VkValidationFeatureEnableEXT synchronization = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
	const VkValidationFeaturesEXT features{
		.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT,
		// Covers the creation and destruction of the instance itself, when no messenger exists
		.pNext = &messenger,
		.enabledValidationFeatureCount = 1,
		.pEnabledValidationFeatures = &synchronization,
	};
	if (validation)
	{
		RequireValidationLayer();
		extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
		extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
	}
	const VkInstanceCreateInfo info{
		.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
		.pNext = validation ? &features : nullptr,
		.pApplicationInfo = &application,
		.enabledLayerCount = validation ? 1u : 0u,
		.ppEnabledLayerNames = &kValidationLayer,
		.enabledExtensionCount = static_cast<uint32_t>(extensions.size()),
		.ppEnabledExtensionNames = extensions.data(),
	};
	Check(vkCreateInstance(&info, nullptr, &_instance), "Creating the Vulkan instance");

	if (validation)
	{
		const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
			vkGetInstanceProcAddr(_instance, "vkCreateDebugUtilsMessengerEXT"));
		// Without it the app still works, only with fewer messages
		if (create != nullptr)
			create(_instance, &messenger, nullptr, &_messenger);
	}
}

Instance::~Instance()
{
	if (_messenger != VK_NULL_HANDLE)
	{
		const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
			vkGetInstanceProcAddr(_instance, "vkDestroyDebugUtilsMessengerEXT"));
		destroy(_instance, _messenger, nullptr);
	}
	vkDestroyInstance(_instance, nullptr);
}

} // namespace gpu
