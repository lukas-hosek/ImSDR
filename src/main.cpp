// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "app/App.hpp"
#include "base/Thread.hpp"
#include "platform/Allocator.hpp"
#include "platform/Threads.hpp"

#include <cstdio>
#include <exception>
#include <span>
#include <string_view>

int main(int argc, char** argv)
{
	platform::SetUpAllocator();

	app::Options options;
	for (const std::string_view argument : std::span(argv + 1, argv + argc))
	{
		if (argument == "--vulkan-validation")
			options.vulkanValidation = true;
		else if (!argument.starts_with("-") && options.file.empty())
			options.file = argument;
		else
		{
			std::fprintf(stderr, "usage: %s [--vulkan-validation] [recording]\n", argv[0]);
			return 2;
		}
	}

	base::InstallThreadSetup(platform::SetUpThread);
	try
	{
		app::App(options).Run();
	}
	catch (const std::exception& error)
	{
		std::fprintf(stderr, "imsdr: %s\n", error.what());
		return 1;
	}
	return 0;
}
