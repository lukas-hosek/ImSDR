// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/rtlsdr/RtlSdrLibrary.hpp"

#include "base/Thread.hpp"
#include "modules/sources/rtlsdr/RtlSdrSession.hpp"

#include <rtl-sdr.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <thread>

namespace modules
{

// The input of the converter to which the HF antenna is connected
constexpr int kRtlSdrHfInput = 2;

// 0.3 to 1.1 s, depending on the sample rate
constexpr uint32_t kRtlSdrTransferCount = 64;
constexpr uint32_t kRtlSdrTransferBytes = 2 * kRtlSdrTransferSamples;

// After a pause of 0.3 s or more, the first call to the device usually fails. After 0.2 s it never did.
constexpr auto kRtlSdrWakePause = std::chrono::milliseconds(150);

constexpr size_t kUsbStringSize = 256; // librtlsdr takes that for granted

// librtlsdr passes on the numbers of libusb, or returns some of its own that mean nothing in particular
static std::string DescribeRtlSdrError(int result)
{
	switch (result)
	{
	case -3: return "no permission to use it";
	case -4: return "it is no longer there";
	case -6: return "another program is using it";
	default: return std::format("error {}", result);
	}
}

static SdrResult CheckRtlSdr(int result, const char* action)
{
	if (result >= 0)
		return {};
	return std::unexpected(std::format("{}: {}", action, DescribeRtlSdrError(result)));
}

static std::string_view RtlSdrChipName(rtlsdr_tuner type)
{
	switch (type)
	{
	case RTLSDR_TUNER_E4000: return "E4000";
	case RTLSDR_TUNER_FC0012: return "FC0012";
	case RTLSDR_TUNER_FC0013: return "FC0013";
	case RTLSDR_TUNER_FC2580: return "FC2580";
	case RTLSDR_TUNER_R820T: return "R820T"; // also an R820T2
	case RTLSDR_TUNER_R828D: return "R828D";
	case RTLSDR_TUNER_UNKNOWN: break;
	}
	return "";
}

class RtlSdrDevice final : public IRtlSdrDevice
{
public:
	RtlSdrDevice(rtlsdr_dev_t* device, RtlSdrTuner tuner) : _device(device), _tuner(std::move(tuner)) {}
	~RtlSdrDevice() override
	{
		Stop();
		rtlsdr_close(_device);
	}
	RtlSdrDevice(const RtlSdrDevice&) = delete;
	RtlSdrDevice& operator=(const RtlSdrDevice&) = delete;

	const RtlSdrTuner& Tuner() const override { return _tuner; }

	void WakeUp() override
	{
		// One that changes nothing takes the error. Some functions don't report it, and that of the Bias-T would even
		// write something undefined to the chip.
		if (std::chrono::steady_clock::now() - _lastCall > kRtlSdrWakePause)
			static_cast<void>(rtlsdr_set_agc_mode(_device, _isDirectSampling ? 1 : 0));
		_lastCall = std::chrono::steady_clock::now();
	}

	SdrResult SetFrequency(uint32_t hz) override
	{
		return Call("Could not tune", [this, hz] { return rtlsdr_set_center_freq(_device, hz); });
	}

	SdrResult SetSampleRate(uint32_t hz) override
	{
		return Call("Could not set the sample rate", [this, hz] { return rtlsdr_set_sample_rate(_device, hz); });
	}

	SdrResult SetDirectSampling(bool isOn) override
	{
		constexpr const char* kAction = "Could not switch direct sampling";
		return Call(kAction, [this, isOn] { return rtlsdr_set_direct_sampling(_device, isOn ? kRtlSdrHfInput : 0); })
			.and_then([this, isOn]
			{
				_isDirectSampling = isOn;
				// Without it, the samples would have only two different values. For the tuner's signal it is no use.
				return Call(kAction, [this, isOn] { return rtlsdr_set_agc_mode(_device, isOn ? 1 : 0); });
			});
	}

	SdrResult SetFilter(uint32_t hz) override
	{
		return Call("Could not set the filter", [this, hz] { return rtlsdr_set_tuner_bandwidth(_device, hz); });
	}

	SdrResult SetGain(int tenthsOfDb) override
	{
		// It also ends the tuner's automatic gain
		constexpr const char* kAction = "Could not set the gain";
		return Call(kAction, [this, tenthsOfDb] { return rtlsdr_set_tuner_gain(_device, tenthsOfDb); });
	}

	SdrResult SetBiasTee(bool isOn) override
	{
		return Call("Could not switch the Bias-T", [this, isOn] { return rtlsdr_set_bias_tee(_device, isOn ? 1 : 0); });
	}

	SdrResult Start(IRtlSdrReceiver& receiver) override
	{
		const SdrResult result = Call("Could not start receiving", [this] { return rtlsdr_reset_buffer(_device); });
		if (!result)
			return result;
		_receiver = &receiver;
		_isStopping = false;
		_isStreaming = true;
		_thread = std::jthread([this]
		{
			base::SetUpCurrentThread("rtlsdr usb", base::ThreadPriority::Realtime);
			rtlsdr_read_async(_device, OnTransfer, this, kRtlSdrTransferCount, kRtlSdrTransferBytes);
			_isStreaming = false;
		});
		return {};
	}

	void Stop() override
	{
		if (!_thread.joinable())
			return;
		_isStopping = true;
		// It fails as long as the thread hasn't begun to read
		while (rtlsdr_cancel_async(_device) != 0 && _isStreaming)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		_thread.join();
	}

	bool IsStreaming() override { return _isStreaming; }

private:
	static void OnTransfer(unsigned char* data, uint32_t size, void* context)
	{
		const RtlSdrDevice& device = *static_cast<const RtlSdrDevice*>(context);
		// Samples are missing between the transfers that still arrive while they are cancelled
		if (!device._isStopping)
			device._receiver->Receive({data, size}, std::chrono::steady_clock::now());
	}

	template <class Function>
	SdrResult Call(const char* action, const Function& call)
	{
		WakeUp();
		const int result = call();
		_lastCall = std::chrono::steady_clock::now();
		return CheckRtlSdr(result, action);
	}

	rtlsdr_dev_t* _device;
	const RtlSdrTuner _tuner;
	bool _isDirectSampling = false;
	std::chrono::steady_clock::time_point _lastCall;
	IRtlSdrReceiver* _receiver = nullptr;
	std::atomic<bool> _isStopping = false;
	std::atomic<bool> _isStreaming = false;
	std::jthread _thread;
};

std::vector<std::string> DistinctRtlSdrSerialNumbers(std::vector<std::string> serialNumbers)
{
	const std::vector<std::string> original = serialNumbers;
	for (size_t i = 0; i < original.size(); ++i)
	{
		if (original[i].empty())
			continue;
		const auto end = original.begin() + static_cast<ptrdiff_t>(i);
		if (const ptrdiff_t earlierCount = std::count(original.begin(), end, original[i]); earlierCount > 0)
			serialNumbers[i] += std::format(" #{}", earlierCount + 1);
	}
	return serialNumbers;
}

std::expected<RtlSdrTuner, std::string> IdentifyRtlSdrTuner(
	std::string_view chip, std::string_view manufacturer, std::string_view product)
{
	if (chip == "R820T")
		return RtlSdrTuner{.name = std::string(chip)};
	// librtlsdr knows the V4 by the same strings, and treats every other device with this tuner differently
	if (chip == "R828D" && manufacturer == "RTLSDRBlog" && product == "Blog V4")
		return RtlSdrTuner{.name = std::string(chip), .hasUpconverter = true};
	if (chip.empty())
		return std::unexpected("This RTL-SDR has a tuner that ImSDR doesn't know");
	return std::unexpected(std::format("This RTL-SDR has a tuner that ImSDR doesn't support: {}", chip));
}

// By the index that librtlsdr gives them. Empty for one that can't be asked, as the user isn't allowed to open it.
static std::vector<std::string> RtlSdrSerialNumbers()
{
	std::vector<std::string> serialNumbers(rtlsdr_get_device_count());
	for (uint32_t index = 0; index < serialNumbers.size(); ++index)
	{
		std::array<char, kUsbStringSize> serialNumber = {};
		if (rtlsdr_get_device_usb_strings(index, nullptr, nullptr, serialNumber.data()) == 0)
			serialNumbers[index] = serialNumber[0] != '\0' ? serialNumber.data() : "0000";
	}
	return DistinctRtlSdrSerialNumbers(std::move(serialNumbers));
}

std::vector<SdrListing> RtlSdrLibrary::ListDevices()
{
	std::vector<SdrListing> devices;
	for (const std::string& serialNumber : RtlSdrSerialNumbers())
	{
		if (!serialNumber.empty())
			devices.push_back({serialNumber, std::string(RtlSdrTypes::kName)});
	}
	return devices;
}

std::expected<std::unique_ptr<IRtlSdrDevice>, std::string> RtlSdrLibrary::Open(const std::string& serialNumber)
{
	const std::vector<std::string> serialNumbers = RtlSdrSerialNumbers();
	const auto found = std::ranges::find(serialNumbers, serialNumber);
	if (found == serialNumbers.end())
		return std::unexpected("The RTL-SDR isn't connected");
	rtlsdr_dev_t* device = nullptr;
	const uint32_t index = static_cast<uint32_t>(found - serialNumbers.begin());
	constexpr const char* kAction = "Could not open the RTL-SDR";
	if (const SdrResult result = CheckRtlSdr(rtlsdr_open(&device, index), kAction); !result)
		return std::unexpected(result.error());
	// librtlsdr reports success if the kernel's driver doesn't give the device away
	if (device == nullptr)
		return std::unexpected(std::format("{}: the kernel's driver is using it", kAction));

	std::array<char, kUsbStringSize> manufacturer = {};
	std::array<char, kUsbStringSize> product = {};
	rtlsdr_get_usb_strings(device, manufacturer.data(), product.data(), nullptr);
	std::expected<RtlSdrTuner, std::string> tuner =
		IdentifyRtlSdrTuner(RtlSdrChipName(rtlsdr_get_tuner_type(device)), manufacturer.data(), product.data());
	if (!tuner)
	{
		rtlsdr_close(device);
		return std::unexpected(tuner.error());
	}
	return std::make_unique<RtlSdrDevice>(device, std::move(*tuner));
}

} // namespace modules
