// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/DownConverter.hpp"

#include <algorithm>
#include <cmath>

namespace dsp
{

// Of a sample rate: how far a HalfbandCascade keeps the signal intact
constexpr double kUsableShare = 0.45;

DownConverter::DownConverter(double inputRate, double outputRate, double passband, int maxInputSamples)
	: _decimation(ChooseDecimation(inputRate, passband)),
	  // The stages may each hold back a sample that comes with the next call
	  _maxOutputSamples(static_cast<int>(std::ceil(maxInputSamples * outputRate / inputRate)) + 2),
	  _shifter(inputRate), _cascade(_decimation, kPieceSamples),
	  _resampler(inputRate / _decimation, outputRate,
		  std::min(passband, kUsableShare * std::min(inputRate / _decimation, outputRate)), kPieceSamples)
{
}

int DownConverter::ChooseDecimation(double inputRate, double passband)
{
	int decimation = 1;
	while (inputRate / (2 * decimation) * kUsableShare >= passband)
		decimation *= 2;
	return decimation;
}

int DownConverter::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	int outputCount = 0;
	while (!input.empty())
	{
		const size_t count = std::min<size_t>(input.size(), kPieceSamples);
		_shifter.Process(input.first(count), _piece.Data());
		const int decimated = _cascade.Process(_piece.Span().first(count), _piece.Data());
		outputCount += _resampler.Process(_piece.Span().first(static_cast<size_t>(decimated)), output + outputCount);
		input = input.subspan(count);
	}
	return outputCount;
}

} // namespace dsp
