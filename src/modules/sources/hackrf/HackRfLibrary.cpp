// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfLibrary.hpp"

#include <array>
#include <format>
#include <libhackrf/hackrf.h>

namespace modules
{

constexpr uint16_t kFirstUsbApiWithLosses = 0x0106;

static HackRfResult CheckHackRf(int result, const char* action)
{
	if (result == HACKRF_SUCCESS)
		return {};
	return std::unexpected(std::format("{}: {}", action, hackrf_error_name(static_cast<hackrf_error>(result))));
}

class HackRfDevice final : public IHackRfDevice
{
public:
	explicit HackRfDevice(hackrf_device* device) : _device(device)
	{
		uint16_t usbApi = 0;
		_canReadLosses = hackrf_usb_api_version_read(_device, &usbApi) == HACKRF_SUCCESS &&
			usbApi >= kFirstUsbApiWithLosses;
	}

	~HackRfDevice() override { hackrf_close(_device); }
	HackRfDevice(const HackRfDevice&) = delete;
	HackRfDevice& operator=(const HackRfDevice&) = delete;

	std::expected<std::string, std::string> ReadFirmwareVersion() override
	{
		std::array<char, 256> version = {};
		const int result =
			hackrf_version_string_read(_device, version.data(), static_cast<uint8_t>(version.size() - 1));
		return CheckHackRf(result, "Could not read the firmware version").transform([&version]
		{
			return std::string(version.data());
		});
	}

	std::expected<bool, std::string> HasExternalClock() override
	{
		uint8_t status = 0;
		const int result = hackrf_get_clkin_status(_device, &status);
		return CheckHackRf(result, "Could not read the clock's state").transform([&status] { return status != 0; });
	}

	std::expected<HackRfLosses, std::string> ReadLosses() override
	{
		if (!_canReadLosses)
			return HackRfLosses();
		hackrf_m0_state state = {};
		const int result = hackrf_get_m0_state(_device, &state);
		return CheckHackRf(result, "Could not read the loss counter").transform([&state]
		{
			return HackRfLosses{.gapCount = state.num_shortfalls, .longestGapBytes = state.longest_shortfall};
		});
	}

	HackRfResult SetSampleRate(double hz) override
	{
		return CheckHackRf(hackrf_set_sample_rate(_device, hz), "Could not set the sample rate");
	}

	HackRfResult SetFilterWidth(uint32_t hz) override
	{
		return CheckHackRf(hackrf_set_baseband_filter_bandwidth(_device, hz), "Could not set the filter");
	}

	HackRfResult SetFrequency(uint64_t hz) override
	{
		return CheckHackRf(hackrf_set_freq(_device, hz), "Could not tune");
	}

	HackRfResult SetLnaGain(int db) override
	{
		return CheckHackRf(hackrf_set_lna_gain(_device, static_cast<uint32_t>(db)), "Could not set the LNA gain");
	}

	HackRfResult SetVgaGain(int db) override
	{
		return CheckHackRf(hackrf_set_vga_gain(_device, static_cast<uint32_t>(db)), "Could not set the VGA gain");
	}

	HackRfResult SetPreamp(bool isOn) override
	{
		return CheckHackRf(hackrf_set_amp_enable(_device, isOn ? 1 : 0), "Could not switch the preamp");
	}

	HackRfResult SetBiasTee(bool isOn) override
	{
		return CheckHackRf(hackrf_set_antenna_enable(_device, isOn ? 1 : 0), "Could not switch the Bias-T");
	}

	HackRfResult Start(IHackRfReceiver& receiver) override
	{
		return CheckHackRf(hackrf_start_rx(_device, OnTransfer, &receiver), "Could not start receiving");
	}

	void Stop() override { hackrf_stop_rx(_device); }
	bool IsStreaming() override { return hackrf_is_streaming(_device) == HACKRF_TRUE; }

private:
	static int OnTransfer(hackrf_transfer* transfer)
	{
		IHackRfReceiver& receiver = *static_cast<IHackRfReceiver*>(transfer->rx_ctx);
		receiver.Receive(std::as_bytes(std::span(transfer->buffer, static_cast<size_t>(transfer->valid_length))));
		return 0;
	}

	hackrf_device* _device;
	bool _canReadLosses = false;
};

HackRfLibrary::HackRfLibrary() : _isReady(hackrf_init() == HACKRF_SUCCESS)
{
}

HackRfLibrary::~HackRfLibrary()
{
	if (_isReady)
		hackrf_exit();
}

std::vector<HackRfListing> HackRfLibrary::ListDevices()
{
	std::vector<HackRfListing> devices;
	if (!_isReady)
		return devices;
	hackrf_device_list_t* const list = hackrf_device_list();
	if (list == nullptr)
		return devices;
	for (int index = 0; index < list->devicecount; ++index)
	{
		// Without the rights to open a device, its serial number is missing
		if (list->serial_numbers[index] != nullptr)
			devices.push_back({list->serial_numbers[index], hackrf_usb_board_id_name(list->usb_board_ids[index])});
	}
	hackrf_device_list_free(list);
	return devices;
}

std::expected<std::unique_ptr<IHackRfDevice>, std::string> HackRfLibrary::Open(const std::string& serialNumber)
{
	hackrf_device* device = nullptr;
	const int result = _isReady ? hackrf_open_by_serial(serialNumber.c_str(), &device) : HACKRF_ERROR_NOT_FOUND;
	return CheckHackRf(result, "Could not open the HackRF").transform([device]() -> std::unique_ptr<IHackRfDevice>
	{
		return std::make_unique<HackRfDevice>(device);
	});
}

} // namespace modules
