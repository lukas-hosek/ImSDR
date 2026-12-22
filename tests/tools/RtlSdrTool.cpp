// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Receives with a real RTL-SDR and reports what was lost on the way. Never switches on the Bias-T.
#include "modules/sources/rtlsdr/RtlSdrLibrary.hpp"
#include "modules/sources/rtlsdr/RtlSdrSource.hpp"
#include "tools/SdrTool.hpp"

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: %s <seconds> [sample rate] [decimation] [retunes per second] "
			"[frequency] [gain in dB] [filter width] [file for the first second, as cf32]\n", argv[0]);
		return 2;
	}
	const tools::SdrToolOptions options = {
		.seconds = tools::NumberOr(argc, argv, 1, 0),
		.frequency = tools::NumberOr(argc, argv, 5, 96.6e6),
		.retunesPerSecond = tools::NumberOr(argc, argv, 4, 0),
		.file = argc > 8 ? argv[8] : "",
	};

	base::InstallThreadSetup(platform::SetUpThread);
	const tools::Clock::time_point begin = tools::Clock::now();
	modules::RtlSdrControl control(std::make_unique<modules::RtlSdrLibrary>());
	const std::string serialNumber = tools::FindDevice(control, begin);
	if (serialNumber.empty())
		return 1;
	modules::RtlSdrSource source(control, serialNumber);
	const modules::RtlSdrSettings defaults;
	source.SetSettings({
		.gain = static_cast<int>(std::lround(tools::NumberOr(argc, argv, 6, defaults.gain / 10.0) * 10)),
		.sampleRate = tools::NumberOr(argc, argv, 2, defaults.sampleRate),
		.filterWidth = tools::NumberOr(argc, argv, 7, defaults.filterWidth),
		.decimation = static_cast<int>(tools::NumberOr(argc, argv, 3, 1)),
	});
	return tools::ReceiveAndReport(source, options);
}
