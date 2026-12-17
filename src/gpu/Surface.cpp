// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Surface.hpp"

namespace gpu
{

Surface::~Surface() { vkDestroySurfaceKHR(_instance.Handle(), _surface, nullptr); }

} // namespace gpu
