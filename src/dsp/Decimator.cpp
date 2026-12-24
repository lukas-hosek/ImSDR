// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Decimator.hpp"

#include <algorithm>
#include <cassert>

namespace dsp
{

constexpr int kLargestStep = 8;
// Of the rate after a step. A wider band would need a long filter, and half-band filters are faster then.
constexpr double kPassbandOfShortFilter = 0.15;

static int ChooseStep(int factor, double passband)
{
	int step = 1;
	while (step < kLargestStep && factor % (2 * step) == 0 && passband * 2 * step <= kPassbandOfShortFilter)
		step *= 2;
	return step;
}

static int FirstStep(double inputRate, int factor, double passband)
{
	return ChooseStep(factor, passband / inputRate);
}

Decimator::Decimator(double inputRate, int factor, double passband)
	: _inputRate(inputRate), _shifter(inputRate / FirstStep(inputRate, factor, passband)), _piece(kPieceSamples)
{
	int divided = 1;
	const auto passbandNow = [&] { return passband / inputRate * divided; };
	for (int step = ChooseStep(factor, passbandNow()); step > 1; step = ChooseStep(factor / divided, passbandNow()))
	{
		_filters.emplace_back(step, passbandNow(), kPieceSamples / divided + 1);
		divided *= step;
	}
	for (; divided < factor; divided *= 2)
	{
		assert((factor / divided) % 2 == 0);
		_halfbands.emplace_back(passbandNow());
	}
}

void Decimator::SetShift(double hz)
{
	// Once it was shifted, it goes on with the same phase
	_isShifted = _isShifted || hz != 0;
	_shifter.SetShift(hz);
	if (!_filters.empty())
		_filters.front().SetShift(hz / _inputRate);
}

int Decimator::Process(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	int count = 0;
	while (!input.empty())
	{
		const size_t inputCount = std::min<size_t>(input.size(), kPieceSamples);
		count += ProcessPiece(input.first(inputCount), output + count);
		input = input.subspan(inputCount);
	}
	return count;
}

int Decimator::ProcessPiece(std::span<const std::complex<float>> input, std::complex<float>* output)
{
	std::span<const std::complex<float>> samples = input;
	if (!_filters.empty())
		samples = _filters.front().Process(samples);
	if (_isShifted)
	{
		_shifter.Process(samples, _piece.Data());
		samples = _piece.Span().first(samples.size());
	}
	for (size_t i = 1; i < _filters.size(); ++i)
		samples = _filters[i].Process(samples);
	for (HalfbandDecimator& halfband : _halfbands)
	{
		std::complex<float>* const results = &halfband == &_halfbands.back() ? output : _piece.Data();
		samples = std::span(results, static_cast<size_t>(halfband.Process(samples, results)));
	}
	if (_halfbands.empty())
		std::copy_n(samples.data(), samples.size(), output);
	return static_cast<int>(samples.size());
}

void Decimator::Reset()
{
	for (DecimationFilter& filter : _filters)
		filter.Reset();
	for (HalfbandDecimator& halfband : _halfbands)
		halfband.Reset();
}

} // namespace dsp
