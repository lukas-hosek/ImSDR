// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/DownConverter.hpp"

#include <algorithm>
#include <cmath>

namespace dsp
{

// Of a sample rate: how far a Decimator can keep the signal intact
constexpr double kUsableShare = 0.45;

DownConverter::DownConverter(double inputRate, double outputRate, double passband, int maxInputSamples)
	: DownConverter(inputRate, outputRate, passband, passband, maxInputSamples)
{
}

DownConverter::DownConverter(double inputRate, double outputRate, double passband, double cleanBand,
	int maxInputSamples, double suppression)
	: _decimation(ChooseDecimation(inputRate, outputRate, passband)),
	  // The steps may each hold back samples that come with the next call
	  _maxOutputSamples(static_cast<int>(std::ceil(maxInputSamples * outputRate / inputRate)) + 2),
	  _decimator(inputRate, _decimation, std::min(cleanBand, kUsableShare * inputRate / _decimation)),
	  _resampler(inputRate / _decimation, outputRate,
		  ResamplerPassband(inputRate, outputRate, passband),
		  std::min(inputRate / _decimation, outputRate) - ResamplerPassband(inputRate, outputRate, passband),
		  kPieceSamples / _decimation + 1, suppression),
	  _decimated(static_cast<size_t>(kPieceSamples / _decimation + 1))
{
}

double DownConverter::ResamplerPassband(double inputRate, double outputRate, double passband) const
{
	return std::min(passband, kUsableShare * std::min(inputRate / _decimation, outputRate));
}

// Not below the output's rate, even if the passband would fit: the last step would have to be steep, and the resampler
// too, which takes longer than what the lower rate saves
int DownConverter::ChooseDecimation(double inputRate, double outputRate, double passband)
{
	int decimation = 1;
	while (inputRate / (2 * decimation) >= std::max(outputRate, passband / kUsableShare))
		decimation *= 2;
	return decimation;
}

int DownConverter::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	int outputCount = 0;
	while (!input.empty())
	{
		const size_t count = std::min<size_t>(input.size(), kPieceSamples);
		const int decimated = _decimator.Process(input.first(count), _decimated.Data());
		outputCount +=
			_resampler.Process(_decimated.Span().first(static_cast<size_t>(decimated)), output + outputCount);
		input = input.subspan(count);
	}
	return outputCount;
}

} // namespace dsp
