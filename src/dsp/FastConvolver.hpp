// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "dsp/Fft.hpp"

#include <complex>
#include <cstddef>
#include <span>

namespace dsp
{

// Weighs each sample and those before it with a long set of coefficients, by multiplying spectra: many times faster
// than sample by sample. It delays nothing.
class FastConvolver final
{
public:
	explicit FastConvolver(size_t coefficientCount);

	// From the coefficient of the newest sample to that of the oldest one
	void SetCoefficients(std::span<const std::complex<float>> coefficients);
	// In place
	void Process(std::span<std::complex<float>> samples);
	void Reset(); // as if there had been silence before

private:
	static size_t ChooseBlockSamples(size_t coefficientCount);

	std::span<std::complex<float>> Response(size_t part) { return PartOf(_responses, part); }
	// Of the current block and the one before it, for part 0. Of those that are part blocks older, for the others.
	std::span<std::complex<float>> Spectrum(size_t part) { return PartOf(_spectra, (_newest + part) % _partCount); }
	std::span<std::complex<float>> PartOf(base::AlignedBuffer<std::complex<float>>& buffer, size_t index)
	{
		return buffer.Span().subspan(index * _fft.Size(), _fft.Size());
	}
	void FinishBlock();
	void AddUpOlderBlocks();

	// The coefficients are cut into parts as long as a block of samples. A transform is twice as long, as the results
	// for a block also need the samples before it.
	size_t _blockSamples;
	size_t _partCount;
	Fft _fft;
	base::AlignedBuffer<std::complex<float>> _responses; // the spectrum of each part
	base::AlignedBuffer<std::complex<float>> _spectra; // of the last blocks, in a ring
	size_t _newest = 0; // in _spectra
	base::AlignedBuffer<std::complex<float>> _older; // what the older blocks add to the spectrum of the current results
	base::AlignedBuffer<std::complex<float>> _samples; // the last block, and the current one, which ends with zeros
	size_t _position = 0; // in the current block
	base::AlignedBuffer<std::complex<float>> _results;
};

} // namespace dsp
