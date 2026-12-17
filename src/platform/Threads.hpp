// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Thread.hpp"

namespace platform
{

// Names the calling thread and asks the system for its priority. Returns at once: the priority follows a moment later.
// For base::InstallThreadSetup().
void SetUpThread(std::string_view name, base::ThreadPriority priority);

} // namespace platform
