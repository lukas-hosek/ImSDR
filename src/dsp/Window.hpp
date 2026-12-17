// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <vector>

namespace dsp
{

// What a spectrum's samples are multiplied by before the transform, so that a strong signal stays a narrow peak
enum class WindowFunction
{
	Hann,           // the narrowest peaks, but a strong signal has visible skirts
	BlackmanHarris, // skirts below -92 dB
	FlatTop         // the exact level of every signal, but wide peaks
};

// Periodic, as a Fourier transform needs it: the value after the last one would be the first one again
std::vector<float> MakeWindow(WindowFunction function, int length);

} // namespace dsp
