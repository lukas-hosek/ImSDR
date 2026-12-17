// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <vector>
#include <vulkan/vulkan.h>

namespace gpu
{

// Throws std::runtime_error when result is an error. Success codes such as VK_SUBOPTIMAL_KHR pass.
void Check(VkResult result, const char* action);

// Vulkan's enumerations are called twice: once for the count, once for the items
template <typename Item, typename Function, typename... Arguments>
[[nodiscard]] std::vector<Item> Enumerate(Function function, Arguments... arguments)
{
	std::vector<Item> items;
	uint32_t count = 0;
	// VK_INCOMPLETE (a success code) means that the list grew between the calls
	VkResult result = VK_INCOMPLETE;
	while (result == VK_INCOMPLETE)
	{
		Check(function(arguments..., &count, nullptr), "Vulkan enumeration");
		items.resize(count);
		result = function(arguments..., &count, items.data());
		Check(result, "Vulkan enumeration");
	}
	items.resize(count);
	return items;
}

} // namespace gpu
