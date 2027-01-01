// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/RecordingWriter.hpp"
#include "modules/demods/metop_ahrpt/MetopAhrptModule.hpp"
#include "modules/demods/radio/RadioModule.hpp"
#include "modules/recorder/BasebandRecorder.hpp"
#include "support/Test.hpp"
#include "support/TestContext.hpp"

#include <algorithm>
#include <chrono>

using namespace std::chrono_literals;

// 3 January 2027, 08:05:09.75 UTC, in a file of ci8 at 2.5 MS/s
static const modules::RecordingStart kMacroStart = {
	.format = dsp::SampleFormat::Ci8,
	.sampleRate = 2.5e6,
	.centerFrequency = 446'006'250,
	.time = std::chrono::sys_days(std::chrono::year_month_day(2027y, std::chrono::January, 3d)) + 8h + 5min + 9750ms,
};

// Each as "name=value", sorted by nothing but their own order
static std::string DescribeMacros(const std::vector<modules::RecordingMacro>& macros)
{
	std::string text;
	for (const modules::RecordingMacro& macro : macros)
	{
		CHECK(!macro.help.empty());
		text += macro.name + "=" + macro.value(kMacroStart) + ";";
	}
	return text;
}

constexpr const char* kCommonMacroValues =
	"date=2027-01-03;time=08-05-09 UTC;year=2027;month=01;day=03;freq=446.00625 MHz;";

TEST(EveryModuleHasItsOwnMacros)
{
	test::TestContext app;
	modules::RadioModule radio(app.context, 2);
	radio.SetSettings({.mode = modules::RadioMode::Nfm});
	CHECK_EQUAL(DescribeMacros(radio.RecordingMacros()),
		std::string(kCommonMacroValues) + "rate=2.5M;mode=NFM;label=Radio 2;");

	modules::MetopAhrptModule decoder(app.context, 1);
	decoder.SetSettings({.label = "Sat"});
	CHECK_EQUAL(DescribeMacros(decoder.RecordingMacros()), std::string(kCommonMacroValues) + "label=Sat;");

	const modules::BasebandRecorder recorder(app.context);
	CHECK_EQUAL(DescribeMacros(recorder.RecordingMacros()),
		std::string(kCommonMacroValues) + "rate=2.5M;format=ci8;");
}

TEST(RateAndFrequencyHaveOnlyTheDigitsTheyNeed)
{
	const auto rate = [](double value)
	{
		return modules::MakeRateMacro("").value({.sampleRate = value});
	};
	CHECK_EQUAL(rate(20e6), "20M");
	CHECK_EQUAL(rate(2.5e6), "2.5M");
	CHECK_EQUAL(rate(500e3), "500k");
	CHECK_EQUAL(rate(500), "500");
	CHECK_EQUAL(rate(427.25), "427.25");

	const std::vector<modules::RecordingMacro> macros = modules::CommonRecordingMacros();
	const auto frequency = std::ranges::find(macros, "freq", &modules::RecordingMacro::name);
	CHECK(frequency != macros.end());
	CHECK_EQUAL(frequency->value({.centerFrequency = 1'703e6}), "1703 MHz");
	CHECK_EQUAL(frequency->value({.centerFrequency = 10'489'550'001}), "10489.550001 MHz");
}
