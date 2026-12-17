// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <chrono>

namespace platform
{

// How long all threads of the app together have kept a CPU core busy
std::chrono::nanoseconds UsedCpuTime();

} // namespace platform
