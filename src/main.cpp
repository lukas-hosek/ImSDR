// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "app/App.hpp"

#include <cstdio>
#include <exception>
#include <span>
#include <string_view>

int main(int argc, char** argv)
{
	app::Options options;
	for (const std::string_view argument : std::span(argv + 1, argv + argc))
	{
		if (argument == "--vulkan-validation")
			options.vulkanValidation = true;
		else
		{
			std::fprintf(stderr, "usage: %s [--vulkan-validation]\n", argv[0]);
			return 2;
		}
	}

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
