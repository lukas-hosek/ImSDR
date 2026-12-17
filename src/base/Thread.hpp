// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <string_view>

namespace base
{

enum class ThreadPriority
{
	Normal,
	Raised,
	Realtime // the system ends a realtime thread that runs too long without sleeping
};

// Gives a thread its name and priority. How is up to the operating system, so platform/ installs the function.
using ThreadSetup = void (*)(std::string_view name, ThreadPriority priority);
void InstallThreadSetup(ThreadSetup setup);

// Every thread calls this once, as it starts. Does nothing if no function is installed, as in most tests.
// A priority is a bonus: if the system refuses it, the thread runs with the normal one.
void SetUpCurrentThread(std::string_view name, ThreadPriority priority);

} // namespace base
