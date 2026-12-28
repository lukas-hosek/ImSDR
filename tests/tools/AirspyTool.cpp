// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Receives with a real Airspy R2 and reports what was lost on the way. Never switches on the Bias-T.
#include "modules/sources/airspy/AirspyLibrary.hpp"
#include "modules/sources/airspy/AirspySource.hpp"
#include "tools/SdrTool.hpp"

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: %s <seconds> [sample rate] [decimation] [retunes per second] "
			"[frequency] [gain level] [filter width, 0 = automatic] [file for the first second, as cf32, or -] "
			"[0 = leave the spurs]\n", argv[0]);
		return 2;
	}
	const tools::SdrToolOptions options = {
		.seconds = tools::NumberOr(argc, argv, 1, 0),
		.frequency = tools::NumberOr(argc, argv, 5, 96.6e6),
		.retunesPerSecond = tools::NumberOr(argc, argv, 4, 0),
		.file = argc > 8 && std::string_view(argv[8]) != "-" ? argv[8] : "",
	};

	base::InstallThreadSetup(platform::SetUpThread);
	const tools::Clock::time_point begin = tools::Clock::now();
	modules::AirspyControl control(std::make_unique<modules::AirspyLibrary>());
	const std::string serialNumber = tools::FindDevice(control, begin);
	if (serialNumber.empty())
		return 1;
	modules::AirspySource source(control, serialNumber);
	source.SetSettings({
		.gainLevel = static_cast<int>(tools::NumberOr(argc, argv, 6, modules::AirspySettings().gainLevel)),
		.suppressesSpurs = tools::NumberOr(argc, argv, 9, 1) != 0,
		.sampleRate = tools::NumberOr(argc, argv, 2, 10e6),
		.filterWidth = tools::NumberOr(argc, argv, 7, 0),
		.decimation = static_cast<int>(tools::NumberOr(argc, argv, 3, 1)),
	});
	return tools::ReceiveAndReport(source, options);
}
