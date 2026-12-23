// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/airspy/AirspyLibrary.hpp"

#include "modules/sources/airspy/AirspySession.hpp"

#include <airspy.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <format>

namespace modules
{

constexpr size_t kMostAirspyDevices = 16;

static SdrResult CheckAirspy(int result, const char* action)
{
	if (result == AIRSPY_SUCCESS)
		return {};
	return std::unexpected(std::format("{}: {}", action, airspy_error_name(static_cast<airspy_error>(result))));
}

class AirspyDevice final : public IAirspyDevice
{
public:
	explicit AirspyDevice(airspy_device* device) : _device(device)
	{
		// 12 bits per sample instead of 16. Very old firmware can't do it, but the samples are the same without it.
		const bool isPacking = airspy_set_packing(_device, 1) == AIRSPY_SUCCESS;
		// libairspy's own conversion to IQ leaves mirror images near the edges of the span, and its unpacking takes
		// several times as long as ours. The type also decides what SetSampleRate() has to ask for.
		airspy_set_sample_type(_device, isPacking ? AIRSPY_SAMPLE_RAW : AIRSPY_SAMPLE_INT16_REAL);
	}
	~AirspyDevice() override { airspy_close(_device); }
	AirspyDevice(const AirspyDevice&) = delete;
	AirspyDevice& operator=(const AirspyDevice&) = delete;

	std::expected<std::string, std::string> ReadFirmwareVersion() override
	{
		std::array<char, 256> description = {};
		const int result =
			airspy_version_string_read(_device, description.data(), static_cast<uint8_t>(description.size() - 1));
		return CheckAirspy(result, "Could not read the firmware version").transform([&description]
		{
			return std::string(AirspyFirmwareVersion(description.data()));
		});
	}

	SdrResult SetSampleRate(uint32_t hz) override
	{
		// One that the firmware doesn't list counts as the rate of the real samples
		const uint32_t rate = IsListedAirspyRate(hz) ? hz : 2 * hz;
		return CheckAirspy(airspy_set_samplerate(_device, rate), "Could not set the sample rate");
	}

	SdrResult SetFrequency(uint32_t hz) override
	{
		return CheckAirspy(airspy_set_freq(_device, hz), "Could not tune");
	}

	SdrResult SetLnaGain(int step) override
	{
		return CheckAirspy(airspy_set_lna_gain(_device, static_cast<uint8_t>(step)), "Could not set the LNA gain");
	}

	SdrResult SetMixerGain(int step) override
	{
		return CheckAirspy(airspy_set_mixer_gain(_device, static_cast<uint8_t>(step)), "Could not set the mixer gain");
	}

	SdrResult SetVgaGain(int step) override
	{
		return CheckAirspy(airspy_set_vga_gain(_device, static_cast<uint8_t>(step)), "Could not set the VGA gain");
	}

	SdrResult SetLnaAutomatic(bool isOn) override
	{
		return CheckAirspy(airspy_set_lna_agc(_device, isOn ? 1 : 0), "Could not switch the automatic LNA gain");
	}

	SdrResult SetMixerAutomatic(bool isOn) override
	{
		return CheckAirspy(airspy_set_mixer_agc(_device, isOn ? 1 : 0), "Could not switch the automatic mixer gain");
	}

	SdrResult SetBiasTee(bool isOn) override
	{
		return CheckAirspy(airspy_set_rf_bias(_device, isOn ? 1 : 0), "Could not switch the Bias-T");
	}

	SdrResult Start(IAirspyReceiver& receiver) override
	{
		return CheckAirspy(airspy_start_rx(_device, OnTransfer, &receiver), "Could not start receiving");
	}

	SdrResult SetFilter(int step) override
	{
		const std::array<uint8_t, 2> values = AirspyFilterRegisters(step);
		return WriteTuner(10, values[0], "Could not set the filter").and_then([this, &values]
		{
			return WriteTuner(11, values[1], "Could not set the filter");
		});
	}

	void Stop() override { airspy_stop_rx(_device); }
	bool IsStreaming() override { return airspy_is_streaming(_device) == AIRSPY_TRUE; }

private:
	static int OnTransfer(airspy_transfer* transfer)
	{
		IAirspyReceiver& receiver = *static_cast<IAirspyReceiver*>(transfer->ctx);
		const size_t count = static_cast<size_t>(transfer->sample_count);
		if (transfer->sample_type == AIRSPY_SAMPLE_RAW)
			receiver.ReceivePacked({static_cast<const std::byte*>(transfer->samples), count / 2 * 3},
				transfer->dropped_samples);
		else
			receiver.Receive({static_cast<const int16_t*>(transfer->samples), count}, transfer->dropped_samples);
		return 0;
	}

	SdrResult WriteTuner(uint8_t number, uint8_t value, const char* action)
	{
		return CheckAirspy(airspy_r820t_write(_device, number, value), action);
	}

	airspy_device* _device;
};

std::string_view AirspyFirmwareVersion(std::string_view description)
{
	const size_t mark = description.find(" v");
	if (mark == std::string_view::npos)
		return description;
	const std::string_view version = description.substr(mark + 2, description.find(' ', mark + 2) - mark - 2);
	// Between releases, the number of changes and the latest one's hash follow. The hash says nothing to the user.
	return version.substr(0, version.find("-g"));
}

std::array<uint8_t, 2> AirspyFilterRegisters(int step)
{
	// Four coarse ranges with 16 steps each, whose numbers count down. The other bits are as the firmware sets them.
	constexpr std::array<uint8_t, 4> kRanges = {0xe0, 0x80, 0x60, 0x00};
	return {static_cast<uint8_t>(0xb0 | (15 - step % 16)),
		static_cast<uint8_t>(kRanges[static_cast<size_t>(step / 16)] | 0x0f)};
}

std::vector<SdrListing> AirspyLibrary::ListDevices()
{
	std::array<uint64_t, kMostAirspyDevices> serialNumbers = {};
	const int count = airspy_list_devices(serialNumbers.data(), static_cast<int>(serialNumbers.size()));
	std::vector<SdrListing> devices;
	for (int index = 0; index < count; ++index)
	{
		// Without the rights to open a device, its serial number is missing
		if (const uint64_t serialNumber = serialNumbers[static_cast<size_t>(index)]; serialNumber != 0)
			devices.push_back({std::format("{:016x}", serialNumber), std::string(AirspyTypes::kName)});
	}
	return devices;
}

std::expected<std::unique_ptr<IAirspyDevice>, std::string> AirspyLibrary::Open(const std::string& serialNumber)
{
	uint64_t number = 0;
	std::from_chars(serialNumber.data(), serialNumber.data() + serialNumber.size(), number, 16);
	airspy_device* device = nullptr;
	return CheckAirspy(airspy_open_sn(&device, number), "Could not open the Airspy")
		.transform([&device]() -> std::unique_ptr<IAirspyDevice> { return std::make_unique<AirspyDevice>(device); });
}

} // namespace modules
