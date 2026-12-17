// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <vector>
#include <vulkan/vulkan.h>

namespace gpu
{

// The Vulkan version that the app is written against
inline constexpr uint32_t kApiVersion = VK_API_VERSION_1_3;

// The Vulkan instance, optionally with the validation layer, whose messages go to stderr
class Instance final
{
public:
	Instance(std::vector<const char*> extensions, bool validation);
	~Instance();
	Instance(const Instance&) = delete;
	Instance& operator=(const Instance&) = delete;

	[[nodiscard]] VkInstance Handle() const noexcept { return _instance; }

private:
	VkInstance _instance = VK_NULL_HANDLE;
	VkDebugUtilsMessengerEXT _messenger = VK_NULL_HANDLE;
};

} // namespace gpu
