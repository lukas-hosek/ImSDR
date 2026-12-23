// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// The app's own radio modules on their threads, with the real Airspy R2, whose Bias-T stays off:
// LiveRadios <seconds> <sample rate> <mode>[,<mode>...]
#include "Harness.hpp"
#include "base/Thread.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "modules/sources/airspy/AirspyLibrary.hpp"
#include "modules/sources/airspy/AirspySource.hpp"
#include "platform/Threads.hpp"
#include "support/TestContext.hpp"
#include "tools/SdrTool.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <sstream>

struct ThreadCost
{
	std::string name;
	double seconds = 0;
	double cycles = 0;
	int file = -1;
};

static double CpuSeconds(const std::filesystem::path& task)
{
	double nanoseconds = 0;
	std::ifstream(task / "schedstat") >> nanoseconds;
	return nanoseconds / 1e9;
}

static uint64_t ReadCounter(int file)
{
	uint64_t value = 0;
	return read(file, &value, sizeof(value)) == sizeof(value) ? value : 0;
}

int main(int argc, char** argv)
{
	const double seconds = argc > 1 ? std::atof(argv[1]) : 10;
	const double sampleRate = argc > 2 ? std::atof(argv[2]) : 10e6;
	std::stringstream modeNames(argc > 3 ? argv[3] : "WFM,WFM,WFM,WFM");
	// Stereo with RDS, stereo with RDS, mono, mono
	const std::vector<double> stations = {94.6e6, 95.7e6, 96.6e6, 92.6e6};

	base::InstallThreadSetup(platform::SetUpThread);
	modules::AirspyControl control(std::make_unique<modules::AirspyLibrary>());
	const std::string serialNumber = tools::FindDevice(control, tools::Clock::now());
	if (serialNumber.empty())
		return 1;
	modules::AirspySource source(control, serialNumber);
	source.SetSettings({.gainLevel = 8, .sampleRate = sampleRate});
	source.Tune(95.5e6, {});

	test::TestContext app;
	std::vector<std::unique_ptr<modules::RadioModule>> radios;
	for (std::string name; std::getline(modeNames, name, ',');)
	{
		const auto mode = std::ranges::find_if(modules::kRadioModes,
			[&](modules::RadioMode each) { return modules::ModeName(each) == name; });
		radios.push_back(std::make_unique<modules::RadioModule>(app.context, static_cast<int>(radios.size()) + 1));
		radios.back()->SetSettings({.mode = *mode});
		radios.back()->SetCenter(stations[(radios.size() - 1) % stations.size()], {});
		radios.back()->SetInput(&source.DspStream());
	}
	source.Start();
	const auto update = [&](double duration)
	{
		tools::UpdateUntil(source, tools::FromSeconds(duration), [&]
		{
			for (const auto& radio : radios)
				radio->Update();
			app.audioOut.Play(240);
			return false;
		});
	};
	update(3);

	std::map<std::string, ThreadCost> threads;
	for (const auto& task : std::filesystem::directory_iterator("/proc/self/task"))
	{
		ThreadCost cost;
		std::getline(std::ifstream(task.path() / "comm"), cost.name);
		cost.seconds = CpuSeconds(task.path());
		perf_event_attr attributes = {};
		attributes.type = PERF_TYPE_HARDWARE;
		attributes.size = sizeof(attributes);
		attributes.config = PERF_COUNT_HW_CPU_CYCLES;
		cost.file = static_cast<int>(
			syscall(SYS_perf_event_open, &attributes, std::stoi(task.path().filename()), -1, -1, 0));
		threads[task.path().string()] = cost;
	}
	const auto start = tools::Clock::now();
	update(seconds);
	const double measured = tools::Seconds(tools::Clock::now() - start);
	std::printf("%-16s %11s %14s %8s\n", "thread", "% of core", "cycles/sample", "GHz");
	for (const auto& [path, cost] : threads)
	{
		const double cpu = CpuSeconds(path) - cost.seconds;
		const double cycles = static_cast<double>(ReadCounter(cost.file));
		if (cpu > 1e-3 * measured)
			std::printf("%-16s %11.2f %14.2f %8.2f\n", cost.name.c_str(), 100 * cpu / measured,
				cycles / (measured * sampleRate), cycles / cpu / 1e9);
	}
	for (const auto& radio : radios)
	{
		const dsp::QueueHealth health = radio->Health();
		std::printf("%s %s: %s, \"%s\" \"%s\", gaps %u\n", radio->Label().c_str(),
			modules::ModeName(radio->Settings().mode), radio->Status().isStereo ? "stereo" : "mono",
			radio->StationName().c_str(), radio->RadioText().c_str(), health.gaps);
	}
	source.Stop();
	tools::UpdateUntil(source, std::chrono::seconds(5),
		[&] { return source.GetStatus().state == modules::SourceState::Stopped; });
	for (const auto& radio : radios)
		radio->SetInput(nullptr);
	source.Close();
	for (const auto& radio : radios)
		radio->Close();
	tools::UpdateUntil(source, std::chrono::seconds(5), [&] { return source.IsClosed(); });
}
