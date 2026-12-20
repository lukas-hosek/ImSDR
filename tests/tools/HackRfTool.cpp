// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Receives with a real HackRF and reports what was lost on the way. Never switches on the Bias-T.
#include "modules/sources/hackrf/HackRfLibrary.hpp"
#include "modules/sources/hackrf/HackRfSource.hpp"
#include "tools/SdrTool.hpp"

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		std::fprintf(stderr, "usage: %s <seconds> [sample rate] [decimation] [retunes per second]\n", argv[0]);
		return 2;
	}
	const tools::SdrToolOptions options = {
		.seconds = tools::NumberOr(argc, argv, 1, 0),
		.retunesPerSecond = tools::NumberOr(argc, argv, 4, 0),
	};

	base::InstallThreadSetup(platform::SetUpThread);
	const tools::Clock::time_point begin = tools::Clock::now();
	modules::HackRfControl control(std::make_unique<modules::HackRfLibrary>());
	const std::string serialNumber = tools::FindDevice(control, begin);
	if (serialNumber.empty())
		return 1;
	modules::HackRfSource source(control, serialNumber);
	source.SetSettings({
		.sampleRate = tools::NumberOr(argc, argv, 2, 20e6),
		.decimation = static_cast<int>(tools::NumberOr(argc, argv, 3, 1)),
	});
	const int result = tools::ReceiveAndReport(source, options);
	std::printf("external clock: %s\n", source.Report().hasExternalClock ? "yes" : "no");
	return result;
}
