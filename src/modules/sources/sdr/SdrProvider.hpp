// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <vector>

namespace modules
{

// Offers every SDR of one kind that is plugged in
template <class Source, class Types>
class SdrProvider final : public ISourceProvider
{
public:
	explicit SdrProvider(std::unique_ptr<typename Types::Library> library) : _control(std::move(library)) {}

	std::string_view TypeId() const override { return Types::kTypeId; }
	std::string_view Name() const override { return Types::kName; }

	std::vector<SourceDevice> Devices() const override
	{
		std::vector<SourceDevice> devices;
		for (const auto& [serial, name] : _control.Devices())
		{
			// Behind a space is what tells devices with the same serial number apart: "00000001 #2"
			const size_t digitCount = std::min(serial.find(' '), serial.size());
			const size_t shownFrom = digitCount - std::min(digitCount, kShownSerialDigits);
			devices.push_back({.id = serial, .label = std::format("{} · {}", name, serial.substr(shownFrom))});
		}
		return devices;
	}

	std::unique_ptr<IIqSource> Create(ModuleContext&, std::string_view deviceId) override
	{
		return std::make_unique<Source>(_control, std::string(deviceId));
	}

private:
	static constexpr size_t kShownSerialDigits = 4;

	typename Types::Control _control;
};

} // namespace modules
