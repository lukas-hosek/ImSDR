// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Instance.hpp"

namespace gpu
{

// Owns the surface that connects Vulkan to the window
class Surface final
{
public:
	Surface(const Instance& instance, VkSurfaceKHR surface) : _instance(instance), _surface(surface) {}
	~Surface();
	Surface(const Surface&) = delete;
	Surface& operator=(const Surface&) = delete;

	[[nodiscard]] VkSurfaceKHR Handle() const noexcept { return _surface; }

private:
	const Instance& _instance;
	VkSurfaceKHR _surface;
};

} // namespace gpu
