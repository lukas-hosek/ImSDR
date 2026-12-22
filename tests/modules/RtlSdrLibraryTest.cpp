// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrLibrary.hpp"
#include "support/Test.hpp"

#include <rtl-sdr.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <functional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

struct RtlSdrStandInStick
{
	std::string serialNumber;
	bool canBeAsked = true;
};

// What the functions of librtlsdr below do and have done
struct RtlSdrStandIn
{
	std::vector<RtlSdrStandInStick> sticks;
	int openResult = 0;
	bool isDriverDetached = true;
	rtlsdr_tuner tuner = RTLSDR_TUNER_R820T;
	std::vector<std::string> calls;
	std::atomic<bool> isReading = false;
	std::atomic<bool> isCancelled = false;
};

static RtlSdrStandIn rtlSdrStandIn;

static int AddRtlSdrCall(const char* name, int64_t value)
{
	rtlSdrStandIn.calls.push_back(std::format("{} {}", name, value));
	return 0;
}

// The linker takes these instead of those in the real library, so RtlSdrLibrary runs without a device
extern "C"
{

struct rtlsdr_dev
{
};

uint32_t rtlsdr_get_device_count()
{
	return static_cast<uint32_t>(rtlSdrStandIn.sticks.size());
}

int rtlsdr_get_device_usb_strings(uint32_t index, char*, char*, char* serial)
{
	const RtlSdrStandInStick& stick = rtlSdrStandIn.sticks.at(index);
	if (!stick.canBeAsked)
		return -3;
	std::strcpy(serial, stick.serialNumber.c_str());
	return 0;
}

int rtlsdr_open(rtlsdr_dev_t** device, uint32_t index)
{
	AddRtlSdrCall("open", index);
	*device = rtlSdrStandIn.openResult == 0 && rtlSdrStandIn.isDriverDetached ? new rtlsdr_dev : nullptr;
	return rtlSdrStandIn.openResult;
}

int rtlsdr_close(rtlsdr_dev_t* device)
{
	delete device;
	return AddRtlSdrCall("close", 0);
}

int rtlsdr_get_usb_strings(rtlsdr_dev_t*, char* manufacturer, char* product, char*)
{
	std::strcpy(manufacturer, "Realtek");
	std::strcpy(product, "RTL2838UHIDIR");
	return 0;
}

rtlsdr_tuner rtlsdr_get_tuner_type(rtlsdr_dev_t*) { return rtlSdrStandIn.tuner; }
int rtlsdr_set_agc_mode(rtlsdr_dev_t*, int isOn) { return AddRtlSdrCall("agc", isOn); }
int rtlsdr_set_center_freq(rtlsdr_dev_t*, uint32_t hz) { return AddRtlSdrCall("frequency", hz); }
int rtlsdr_set_sample_rate(rtlsdr_dev_t*, uint32_t hz) { return AddRtlSdrCall("rate", hz); }
int rtlsdr_set_direct_sampling(rtlsdr_dev_t*, int input) { return AddRtlSdrCall("direct-sampling", input); }
int rtlsdr_set_tuner_bandwidth(rtlsdr_dev_t*, uint32_t hz) { return AddRtlSdrCall("filter", hz); }
int rtlsdr_set_tuner_gain(rtlsdr_dev_t*, int gain) { return AddRtlSdrCall("gain", gain); }
int rtlsdr_set_bias_tee(rtlsdr_dev_t*, int isOn) { return AddRtlSdrCall("bias-t", isOn); }
int rtlsdr_reset_buffer(rtlsdr_dev_t*) { return AddRtlSdrCall("reset", 0); }

// Sends transfers full of ones, and full of twos once it is cancelled
int rtlsdr_read_async(rtlsdr_dev_t*, rtlsdr_read_async_cb_t receive, void* context, uint32_t, uint32_t size)
{
	std::this_thread::sleep_for(20ms);
	rtlSdrStandIn.isReading = true;
	std::vector<unsigned char> samples(size, 1);
	while (!rtlSdrStandIn.isCancelled)
	{
		receive(samples.data(), size, context);
		std::this_thread::sleep_for(1ms);
	}
	std::ranges::fill(samples, static_cast<unsigned char>(2));
	receive(samples.data(), size, context);
	rtlSdrStandIn.isReading = false;
	return 0;
}

int rtlsdr_cancel_async(rtlsdr_dev_t*)
{
	if (!rtlSdrStandIn.isReading)
		return -2;
	rtlSdrStandIn.isCancelled = true;
	return 0;
}

}

struct RtlSdrLibraryTester
{
	explicit RtlSdrLibraryTester(std::vector<RtlSdrStandInStick> sticks = {{"00000001"}})
	{
		rtlSdrStandIn.sticks = std::move(sticks);
		rtlSdrStandIn.openResult = 0;
		rtlSdrStandIn.isDriverDetached = true;
		rtlSdrStandIn.tuner = RTLSDR_TUNER_R820T;
		rtlSdrStandIn.isReading = false;
		rtlSdrStandIn.isCancelled = false;
		TakeCalls();
	}

	static std::vector<std::string> TakeCalls() { return std::exchange(rtlSdrStandIn.calls, {}); }

	modules::RtlSdrLibrary library;
};

using RtlSdrCalls = std::vector<std::string>;

TEST(RtlSdrLibraryListsOnlySticksThatCanBeUsed)
{
	RtlSdrLibraryTester tester({{"00000001"}, {"", false}, {"00000001"}, {"", false}, {""}, {""}});
	std::vector<std::string> serialNumbers;
	for (const modules::SdrListing& device : tester.library.ListDevices())
		serialNumbers.push_back(device.serialNumber);
	CHECK((serialNumbers == std::vector<std::string>{"00000001", "00000001 #2", "0000", "0000 #2"}));
	CHECK(RtlSdrLibraryTester({}).library.ListDevices().empty());
}

TEST(RtlSdrLibraryOpensTheRightStick)
{
	RtlSdrLibraryTester tester({{"77"}, {"00000001"}, {"", false}, {"00000001"}});
	CHECK(tester.library.Open("00000001 #2").has_value());
	CHECK((tester.TakeCalls() == RtlSdrCalls{"open 3", "close 0"}));
	CHECK_EQUAL(tester.library.Open("00000001 #3").error(), "The RTL-SDR isn't connected");
	CHECK(tester.TakeCalls().empty());
}

TEST(RtlSdrLibraryTellsWhyAStickCantBeOpened)
{
	RtlSdrLibraryTester tester;
	rtlSdrStandIn.openResult = -6;
	CHECK_EQUAL(tester.library.Open("00000001").error(), "Could not open the RTL-SDR: another program is using it");
	rtlSdrStandIn.openResult = 0;
	rtlSdrStandIn.isDriverDetached = false;
	CHECK_EQUAL(
		tester.library.Open("00000001").error(), "Could not open the RTL-SDR: the kernel's driver is using it");
	rtlSdrStandIn.isDriverDetached = true;
	rtlSdrStandIn.tuner = RTLSDR_TUNER_E4000;
	tester.TakeCalls();
	CHECK_EQUAL(
		tester.library.Open("00000001").error(), "This RTL-SDR has a tuner that ImSDR doesn't support: E4000");
	CHECK((tester.TakeCalls() == RtlSdrCalls{"open 0", "close 0"}));
}

TEST(RtlSdrDeviceWakesUpBeforeEveryCallAfterAPause)
{
	RtlSdrLibraryTester tester;
	const std::unique_ptr<modules::IRtlSdrDevice> device = std::move(*tester.library.Open("00000001"));
	tester.TakeCalls();
	const std::pair<std::function<modules::SdrResult()>, std::string> calls[] = {
		{[&] { return device->SetFrequency(100'000'000); }, "frequency 100000000"},
		{[&] { return device->SetSampleRate(2'400'000); }, "rate 2400000"},
		{[&] { return device->SetFilter(2'430'000); }, "filter 2430000"},
		{[&] { return device->SetGain(207); }, "gain 207"},
		{[&] { return device->SetBiasTee(true); }, "bias-t 1"},
	};
	for (const auto& [call, name] : calls)
	{
		std::this_thread::sleep_for(160ms);
		CHECK(call().has_value());
		CHECK((tester.TakeCalls() == RtlSdrCalls{"agc 0", name}));
		CHECK(call().has_value());
		CHECK((tester.TakeCalls() == RtlSdrCalls{name}));
	}
	// The harmless call sets what is set already
	CHECK(device->SetDirectSampling(true).has_value());
	CHECK((tester.TakeCalls() == RtlSdrCalls{"direct-sampling 2", "agc 1"}));
	std::this_thread::sleep_for(160ms);
	device->WakeUp();
	CHECK((tester.TakeCalls() == RtlSdrCalls{"agc 1"}));
	CHECK(device->SetBiasTee(false).has_value());
	CHECK((tester.TakeCalls() == RtlSdrCalls{"bias-t 0"}));
}

class RtlSdrTransferCounter final : public modules::IRtlSdrReceiver
{
public:
	void Receive(std::span<const uint8_t> samples, std::chrono::steady_clock::time_point) override
	{
		++(samples.front() == 1 ? goodCount : lateCount);
	}

	std::atomic<int> goodCount = 0;
	std::atomic<int> lateCount = 0; // from after the end
};

TEST(RtlSdrDeviceDeliversNothingOnceItIsToldToStop)
{
	RtlSdrLibraryTester tester;
	const std::unique_ptr<modules::IRtlSdrDevice> device = std::move(*tester.library.Open("00000001"));
	RtlSdrTransferCounter counter;
	for (const bool isStoppedAtOnce : {false, true})
	{
		rtlSdrStandIn.isCancelled = false;
		counter.goodCount = 0;
		CHECK(device->Start(counter).has_value());
		CHECK(device->IsStreaming());
		while (!isStoppedAtOnce && counter.goodCount < 5)
			std::this_thread::sleep_for(1ms);
		device->Stop();
		CHECK(!device->IsStreaming());
		CHECK_EQUAL(counter.goodCount > 0, !isStoppedAtOnce);
		CHECK_EQUAL(counter.lateCount, 0);
	}
}
