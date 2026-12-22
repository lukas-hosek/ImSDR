// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/SdrText.hpp"

#include "base/FrequencyText.hpp"

#include <format>

namespace modules
{

constexpr size_t kShownSerialLength = 12;

std::string SpanText(double sampleRate, int decimation)
{
	const double span = sampleRate / decimation;
	const std::string width = span < 1e6 ? std::format("{:g} kHz", span / 1e3) : base::MegahertzText(span);
	if (decimation == 1)
		return std::format("Span {}, no decimation", width);
	return std::format("Span {} · {:g} kS/s to the DSP", width, span / 1e3);
}

std::string ShortSerialText(const std::string& serialNumber)
{
	if (serialNumber.size() <= kShownSerialLength)
		return serialNumber;
	return "…" + serialNumber.substr(serialNumber.size() - kShownSerialLength);
}

std::string FirmwareText(std::string_view version)
{
	return version.empty() ? std::string() : std::format("fw {}", version);
}

} // namespace modules
