// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Check.hpp"

#include <format>
#include <stdexcept>
#include <string>

namespace gpu
{

namespace
{

// The errors that can be expected in practice; for the others the number has to do
std::string Describe(VkResult result)
{
	switch (result)
	{
	case VK_ERROR_OUT_OF_HOST_MEMORY:
		return "out of memory";
	case VK_ERROR_OUT_OF_DEVICE_MEMORY:
		return "out of GPU memory";
	case VK_ERROR_INITIALIZATION_FAILED:
		return "initialisation failed";
	case VK_ERROR_DEVICE_LOST:
		return "the GPU stopped responding";
	case VK_ERROR_EXTENSION_NOT_PRESENT:
		return "a Vulkan extension is missing";
	case VK_ERROR_FEATURE_NOT_PRESENT:
		return "a Vulkan feature is missing";
	case VK_ERROR_INCOMPATIBLE_DRIVER:
		return "no compatible Vulkan driver";
	case VK_ERROR_SURFACE_LOST_KHR:
		return "the window's surface was lost";
	default:
		return std::format("Vulkan error {}", static_cast<int>(result));
	}
}

} // namespace

void Check(VkResult result, const char* action)
{
	if (result < 0)
		throw std::runtime_error(std::format("{} failed: {}", action, Describe(result)));
}

} // namespace gpu
