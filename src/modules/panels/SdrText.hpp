// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <string>

namespace modules
{

// What an SDR receives at once: "Span 8 MHz, no decimation", "Span 500 kHz · 500 kS/s to the DSP"
std::string SpanText(double sampleRate, int decimation);
// The end of a serial number, where those of two devices differ: "…457863dc2b5a"
std::string ShortSerialText(const std::string& serialNumber);

} // namespace modules
