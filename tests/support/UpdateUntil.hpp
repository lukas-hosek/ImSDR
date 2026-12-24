// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <chrono>
#include <functional>
#include <thread>

namespace test
{

// Calls the module's Update(), as the app does once per frame, until something has happened on its threads. False if it
// doesn't within 5 s.
template <class Module>
bool UpdateUntil(Module& module, const std::function<bool()>& isDone)
{
	using namespace std::chrono_literals;
	for (auto end = std::chrono::steady_clock::now() + 30s; std::chrono::steady_clock::now() < end;)
	{
		module.Update();
		if (isDone())
			return true;
		std::this_thread::sleep_for(1ms);
	}
	return false;
}

} // namespace test
