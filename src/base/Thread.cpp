// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/Thread.hpp"

#include <atomic>

namespace base
{

static std::atomic<ThreadSetup> installedThreadSetup = nullptr;

void InstallThreadSetup(ThreadSetup setup)
{
	installedThreadSetup = setup;
}

void SetUpCurrentThread(std::string_view name, ThreadPriority priority)
{
	if (const ThreadSetup setup = installedThreadSetup)
		setup(name, priority);
}

} // namespace base
