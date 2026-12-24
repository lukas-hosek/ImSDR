// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/FastConvolver.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <bit>
#include <cassert>

namespace dsp
{

// Long blocks need fewer parts. With short ones, less is calculated again when only a part of a block is there.
constexpr size_t kPartsAtMost = 12;

// sum + spectrum * response, bin by bin. result may be the same memory as sum.
static void AddProduct(std::span<const std::complex<float>> sum, std::span<const std::complex<float>> spectrum,
	std::span<const std::complex<float>> response, std::complex<float>* result)
{
	for (size_t i = 0; i < sum.size(); i += base::Float8::kComplexSize)
	{
		const base::Float8 product =
			ComplexMultiply(base::Float8::Load(&spectrum[i]), base::Float8::Load(&response[i]));
		(base::Float8::Load(&sum[i]) + product).Store(result + i);
	}
}

FastConvolver::FastConvolver(size_t coefficientCount)
	: _blockSamples(ChooseBlockSamples(coefficientCount)),
	  _partCount((coefficientCount + _blockSamples - 1) / _blockSamples), _fft(2 * _blockSamples),
	  _responses(_partCount * _fft.Size()), _spectra(_partCount * _fft.Size()), _older(_fft.Size()),
	  _samples(_fft.Size()), _results(_fft.Size())
{
}

size_t FastConvolver::ChooseBlockSamples(size_t coefficientCount)
{
	return std::max<size_t>(16, std::bit_ceil((coefficientCount + kPartsAtMost - 1) / kPartsAtMost));
}

void FastConvolver::SetCoefficients(std::span<const std::complex<float>> coefficients)
{
	assert(coefficients.size() <= _partCount * _blockSamples);
	_responses.Clear();
	// Together, both transforms multiply by their size
	const float scale = 1 / static_cast<float>(_fft.Size());
	for (size_t part = 0; part < _partCount; ++part)
	{
		const std::span<const std::complex<float>> own =
			coefficients.subspan(std::min(part * _blockSamples, coefficients.size()));
		std::ranges::transform(own.first(std::min(own.size(), _blockSamples)), Response(part).begin(),
			[scale](std::complex<float> coefficient) { return scale * coefficient; });
		_fft.Forward(Response(part));
	}
	AddUpOlderBlocks();
}

void FastConvolver::Process(std::span<std::complex<float>> samples)
{
	while (!samples.empty())
	{
		const size_t count = std::min(samples.size(), _blockSamples - _position);
		std::copy_n(samples.data(), count, &_samples[_blockSamples + _position]);
		std::copy_n(_samples.Data(), _samples.Size(), Spectrum(0).data());
		_fft.Forward(Spectrum(0));
		AddProduct(_older.Span(), Spectrum(0), Response(0), _results.Data());
		_fft.Inverse(_results.Span());
		// The first half would need samples from before the last block
		std::copy_n(&_results[_blockSamples + _position], count, samples.data());
		_position += count;
		if (_position == _blockSamples)
			FinishBlock();
		samples = samples.subspan(count);
	}
}

void FastConvolver::FinishBlock()
{
	std::copy_n(&_samples[_blockSamples], _blockSamples, _samples.Data());
	std::fill_n(&_samples[_blockSamples], _blockSamples, 0.0f);
	_position = 0;
	_newest = (_newest + _partCount - 1) % _partCount;
	AddUpOlderBlocks();
}

void FastConvolver::AddUpOlderBlocks()
{
	_older.Clear();
	for (size_t part = 1; part < _partCount; ++part)
		AddProduct(_older.Span(), Spectrum(part), Response(part), _older.Data());
}

void FastConvolver::Reset()
{
	_spectra.Clear();
	_older.Clear();
	_samples.Clear();
	_position = 0;
}

} // namespace dsp
